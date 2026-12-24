#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "item_list_page.hpp"
#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/battle/battle_renderer.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/ui/cheat_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "test_support.hpp"

namespace openlegend::app {

struct LegacyGameRuntimeTestAccess {
    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256 &&
             runtime.title_startup_phase_ != LegacyGameRuntime::TitleStartupPhase::none;
             ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
        OL_CHECK(runtime.view_ == LegacyGameView::name_entry);
        OL_CHECK(runtime.game_state_.ranger() != nullptr);
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static bool start_scene(LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        return runtime.start_scene(scene_id, LegacyGameView::title);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
        runtime.world_scene_transition_pending_ = false;
        runtime.world_scene_return_pending_ = false;
        runtime.load_transition_phase_ = LegacyGameRuntime::LoadTransitionPhase::none;
        if (runtime.scene_session_ != nullptr) {
            for (int tries = 0; tries < 16 &&
                 runtime.scene_session_->pending().kind != scene::SceneStepKind::stay;
                 ++tries) {
                const auto kind = runtime.scene_session_->pending().kind;
                if (kind == scene::SceneStepKind::fade_from_black ||
                    kind == scene::SceneStepKind::scene_title ||
                    kind == scene::SceneStepKind::present) {
                    static_cast<void>(
                        runtime.scene_session_->resume(scene::SceneResponse::acknowledge));
                } else {
                    break;
                }
            }
        }
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::TitleMenuController& title_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_;
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.view_ = view;
    }

    static void set_game_menu_items_presented(
        LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.game_menu_items_presented_ = presented;
    }

    static void set_world_minimap_open(
        LegacyGameRuntime& runtime, const bool open) noexcept {
        runtime.world_minimap_open_ = open;
    }

    static void set_pending_menu_item_dispatch(
        LegacyGameRuntime& runtime,
        const std::optional<ui::GameMenuResult> dispatch) noexcept {
        runtime.pending_menu_item_dispatch_ = dispatch;
    }
};

}  // namespace openlegend::app

namespace {

using namespace openlegend;
using namespace openlegend::input::legacy_key;
using Access = app::LegacyGameRuntimeTestAccess;

void write_rgba_ppm(
    const std::filesystem::path& path,
    const render::RgbaFramebuffer& fb) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    OL_CHECK(static_cast<bool>(out));
    const int w = fb.pixel_width();
    const int h = fb.pixel_height();
    out << "P6\n" << w << ' ' << h << "\n255\n";
    const auto pixels = fb.pixels();
    std::vector<std::uint8_t> rgb(
        static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3U);
    for (int i = 0; i < w * h; ++i) {
        const auto s = static_cast<std::size_t>(i) * 4U;
        const auto d = static_cast<std::size_t>(i) * 3U;
        rgb[d + 0U] = pixels[s + 0U];
        rgb[d + 1U] = pixels[s + 1U];
        rgb[d + 2U] = pixels[s + 2U];
    }
    out.write(
        reinterpret_cast<const char*>(rgb.data()),
        static_cast<std::streamsize>(rgb.size()));
}

void make_temp_save_root(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    std::filesystem::create_directories(path, ec);
}

ui::GameMenuController make_menu_with_items(const bool quick_opened) {
    ui::GameMenuController menu{};
    // 25 items total: 25 in category 0 (全部), 25 in category 1 (藥品), 2 in category 3 (防具),
    // categories 2, 4, 5, 6, 7 empty.
    std::array<std::int16_t, 27U> slots{};
    std::array<std::uint8_t, 27U> cats{};
    for (std::size_t i = 0U; i < 25U; ++i) {
        slots[i] = static_cast<std::int16_t>(i);
        cats[i] = 1U;
    }
    slots[25U] = 25;
    cats[25U] = 3U;
    slots[26U] = 26;
    cats[26U] = 3U;
    menu.set_inventory_slots(slots);
    menu.set_inventory_categories(cats);
    if (quick_opened) {
        menu.open_items(true);
    } else {
        // Enter items via main menu (index 2).
        static_cast<void>(menu.handle_key(down));
        static_cast<void>(menu.handle_key(down));
        static_cast<void>(menu.handle_key(enter));
    }
    return menu;
}

void test_category_cycling_and_cursor_reset() {
    for (const bool quick_opened : {false, true}) {
        auto menu = make_menu_with_items(quick_opened);
        OL_CHECK(menu.screen() == ui::GameMenuScreen::items);
        OL_CHECK(menu.item_category_selection() == 0U);
        OL_CHECK(menu.inventory_slots().size() == 27U);

        // Move cursor & scroll into page 2 first.
        static_cast<void>(menu.handle_key(right));
        OL_CHECK(menu.item_cursor() == ui::kItemListVisibleRows);
        static_cast<void>(menu.handle_key(down));
        OL_CHECK(menu.item_cursor() == ui::kItemListVisibleRows + 1U);
        OL_CHECK(menu.item_scroll() > 0U);

        // R1 (page_down) cycles 0 -> 1 -> ... -> 7 -> 0 and resets cursor & scroll.
        static_cast<void>(menu.handle_key(page_down));
        OL_CHECK(menu.item_category_selection() == 1U);
        OL_CHECK(menu.item_cursor() == 0U);
        OL_CHECK(menu.item_scroll() == 0U);

        for (std::uint8_t expected = 2U; expected < ui::kItemCategoryCount; ++expected) {
            static_cast<void>(menu.handle_key(page_down));
            OL_CHECK(menu.item_category_selection() == expected);
            OL_CHECK(menu.item_cursor() == 0U);
            OL_CHECK(menu.item_scroll() == 0U);
        }
        static_cast<void>(menu.handle_key(page_down));
        OL_CHECK(menu.item_category_selection() == 0U);
        OL_CHECK(menu.item_cursor() == 0U);
        OL_CHECK(menu.item_scroll() == 0U);

        // Move down into page 2 again, then test L1 (page_up) wrap 0 -> 7 -> ... -> 0.
        static_cast<void>(menu.handle_key(right));
        OL_CHECK(menu.item_cursor() == ui::kItemListVisibleRows);
        for (int expected = static_cast<int>(ui::kItemCategoryCount) - 1; expected >= 0; --expected) {
            static_cast<void>(menu.handle_key(page_up));
            OL_CHECK(menu.item_category_selection() == static_cast<std::uint8_t>(expected));
            OL_CHECK(menu.item_cursor() == 0U);
            OL_CHECK(menu.item_scroll() == 0U);
        }
    }
}

void test_left_right_paging_clamps_and_other_keys_unchanged() {
    auto menu = make_menu_with_items(false);
    // Category 0 has 27 items; visible rows = 11 -> pages start at 0, 11, 22, last = 26.
    OL_CHECK(menu.inventory_slots().size() == 27U);
    OL_CHECK(menu.item_cursor() == 0U);

    static_cast<void>(menu.handle_key(right));
    OL_CHECK(menu.item_category_selection() == 0U);
    OL_CHECK(menu.item_cursor() == 11U);

    static_cast<void>(menu.handle_key(right));
    OL_CHECK(menu.item_cursor() == 22U);

    static_cast<void>(menu.handle_key(right));
    OL_CHECK(menu.item_cursor() == 26U);

    // Clamps at end; does not wrap.
    static_cast<void>(menu.handle_key(right));
    OL_CHECK(menu.item_cursor() == 26U);
    OL_CHECK(menu.item_category_selection() == 0U);

    // Page left clamps at 0; does not wrap.
    static_cast<void>(menu.handle_key(left));
    OL_CHECK(menu.item_cursor() == 15U);
    static_cast<void>(menu.handle_key(left));
    OL_CHECK(menu.item_cursor() == 4U);
    static_cast<void>(menu.handle_key(left));
    OL_CHECK(menu.item_cursor() == 0U);
    static_cast<void>(menu.handle_key(left));
    OL_CHECK(menu.item_cursor() == 0U);
    OL_CHECK(menu.item_category_selection() == 0U);

    // Home/End/Up/Down/Enter/Escape unchanged.
    static_cast<void>(menu.handle_key(end));
    OL_CHECK(menu.item_cursor() == 26U);
    static_cast<void>(menu.handle_key(down));
    OL_CHECK(menu.item_cursor() == 0U);
    static_cast<void>(menu.handle_key(up));
    OL_CHECK(menu.item_cursor() == 26U);
    static_cast<void>(menu.handle_key(home));
    OL_CHECK(menu.item_cursor() == 0U);

    const auto confirm = menu.handle_key(enter);
    OL_CHECK(confirm.command == ui::GameMenuCommand::items);
    OL_CHECK(confirm.index == 0U);
    OL_CHECK(menu.screen() == ui::GameMenuScreen::main);
}

void test_empty_category_safe() {
    for (const bool quick_opened : {false, true}) {
        auto menu = make_menu_with_items(quick_opened);
        // Move to category 2 (empty).
        static_cast<void>(menu.handle_key(page_down));
        static_cast<void>(menu.handle_key(page_down));
        OL_CHECK(menu.item_category_selection() == 2U);
        OL_CHECK(menu.inventory_slots().empty());
        OL_CHECK(menu.item_cursor() == 0U);
        OL_CHECK(menu.item_scroll() == 0U);

        for (const auto key : {left, right, up, down, home, end, enter}) {
            const auto result = menu.handle_key(key);
            OL_CHECK(result.command == ui::GameMenuCommand::none);
            OL_CHECK(menu.screen() == ui::GameMenuScreen::items);
            OL_CHECK(menu.item_category_selection() == 2U);
            OL_CHECK(menu.item_cursor() == 0U);
            OL_CHECK(menu.item_scroll() == 0U);
        }

        // L1/R1 can leave the empty category normally.
        static_cast<void>(menu.handle_key(page_down));
        OL_CHECK(menu.item_category_selection() == 3U);
        OL_CHECK(menu.inventory_slots().size() == 2U);
        static_cast<void>(menu.handle_key(page_up));
        OL_CHECK(menu.item_category_selection() == 2U);

        // Escape exits empty category properly.
        const auto exit_res = menu.handle_key(escape);
        if (quick_opened) {
            OL_CHECK(exit_res.command == ui::GameMenuCommand::resume);
        } else {
            OL_CHECK(exit_res.command == ui::GameMenuCommand::none);
            OL_CHECK(menu.screen() == ui::GameMenuScreen::main);
        }
    }
}

void test_return_from_target_effect_and_notice_preserves_state() {
    auto menu = make_menu_with_items(false);
    // Switch to category 1 (藥品), move to cursor 14.
    static_cast<void>(menu.handle_key(page_down));
    static_cast<void>(menu.handle_key(right));
    static_cast<void>(menu.handle_key(down));
    static_cast<void>(menu.handle_key(down));
    static_cast<void>(menu.handle_key(down));
    const auto saved_cat = menu.item_category_selection();
    const auto saved_cursor = menu.item_cursor();
    const auto saved_scroll = menu.item_scroll();
    OL_CHECK(saved_cat == 1U);
    OL_CHECK(saved_cursor == 14U);

    // Cancel target selection -> back to items with exact category/cursor/scroll.
    menu.set_party_count(2U);
    menu.begin_item_target_selection(ui::GameMenuItemTargetKind::consumable);
    OL_CHECK(menu.screen() == ui::GameMenuScreen::party_select);
    static_cast<void>(menu.handle_key(escape));
    OL_CHECK(menu.screen() == ui::GameMenuScreen::items);
    OL_CHECK(menu.item_category_selection() == saved_cat);
    OL_CHECK(menu.item_cursor() == saved_cursor);
    OL_CHECK(menu.item_scroll() == saved_scroll);

    // Dismiss item_effect -> back to items with exact category/cursor/scroll.
    menu.show_item_effect();
    OL_CHECK(menu.screen() == ui::GameMenuScreen::item_effect);
    static_cast<void>(menu.handle_key(enter));
    OL_CHECK(menu.screen() == ui::GameMenuScreen::items);
    OL_CHECK(menu.item_category_selection() == saved_cat);
    OL_CHECK(menu.item_cursor() == saved_cursor);
    OL_CHECK(menu.item_scroll() == saved_scroll);

    // Dismiss item notice -> back to items with exact category/cursor/scroll.
    menu.show_notice(ui::GameMenuNotice::practice_unsuitable);
    OL_CHECK(menu.screen() == ui::GameMenuScreen::notice);
    static_cast<void>(menu.handle_key(enter));
    OL_CHECK(menu.screen() == ui::GameMenuScreen::items);
    OL_CHECK(menu.item_category_selection() == saved_cat);
    OL_CHECK(menu.item_cursor() == saved_cursor);
    OL_CHECK(menu.item_scroll() == saved_scroll);
}

void test_runtime_integration_and_non_regression(const resource::DataRoot& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_menu_item_controls_test";
    make_temp_save_root(save_root);
    app::LegacyGameRuntime runtime{data_root.path(), save_root, 0U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);

    // World map -> open items via main menu.
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.item_category_paging_active());

    // World minimap open -> item_category_paging_active() must be false.
    Access::set_world_minimap_open(runtime, true);
    OL_CHECK(!runtime.item_category_paging_active());
    Access::set_world_minimap_open(runtime, false);

    // World -> main menu -> items.
    static_cast<void>(runtime.handle_key(escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::game_menu);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.item_category_paging_active());
    static_cast<void>(runtime.handle_key(down, false, false));
    static_cast<void>(runtime.handle_key(down, false, false));
    static_cast<void>(runtime.handle_key(enter, false, false));
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::items);
    OL_CHECK(runtime.menu_item_selection_active());
    OL_CHECK(runtime.item_category_paging_active());
    Access::set_game_menu_items_presented(runtime, true);
    OL_CHECK(runtime.gamepad_paging_active());

    // While pending_menu_item_dispatch_ is active, paging flags are false.
    Access::set_pending_menu_item_dispatch(runtime, ui::GameMenuResult{});
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.item_category_paging_active());
    OL_CHECK(!runtime.gamepad_paging_active());
    Access::set_pending_menu_item_dispatch(runtime, std::nullopt);

    // L1/R1 switches categories in runtime items screen.
    OL_CHECK(Access::game_menu(runtime).item_category_selection() == 0U);
    static_cast<void>(runtime.handle_key(page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).item_category_selection() == 1U);
    static_cast<void>(runtime.handle_key(page_up, false, false));
    OL_CHECK(Access::game_menu(runtime).item_category_selection() == 0U);

    // Target selection / confirmation / effect / notice: menu_item_selection_active() and
    // gamepad_paging_active() must be false (L1/R1 keeps existing behavior).
    Access::game_menu(runtime).begin_item_target_selection(ui::GameMenuItemTargetKind::consumable);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.item_category_paging_active());
    OL_CHECK(!runtime.gamepad_paging_active());
    Access::game_menu(runtime).show_item_confirmation(ui::GameMenuItemConfirmation::practice_reassign);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.gamepad_paging_active());
    Access::game_menu(runtime).show_item_effect();
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.gamepad_paging_active());
    Access::game_menu(runtime).show_notice(ui::GameMenuNotice::practice_unsuitable);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.gamepad_paging_active());

    // World -> X shortcut -> items (status_panel -> X -> items).
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::status_panel);
    OL_CHECK(!runtime.menu_item_selection_active());
    OL_CHECK(!runtime.item_category_paging_active());
    // Non-regression: status_panel L1/R1 and Left/Right still switch status pages.
    OL_CHECK(Access::game_menu(runtime).status_page() == 0U);
    static_cast<void>(runtime.handle_key(right, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 1U);
    static_cast<void>(runtime.handle_key(page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 2U);
    static_cast<void>(runtime.handle_key(left, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 1U);
    static_cast<void>(runtime.handle_key(page_up, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 0U);

    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::items);
    Access::set_game_menu_items_presented(runtime, true);
    OL_CHECK(runtime.menu_item_selection_active());
    OL_CHECK(runtime.item_category_paging_active());
    OL_CHECK(runtime.gamepad_paging_active());

    // Gamepad repeat suppression when entering items via main menu or X shortcut.
    {
        using namespace std::chrono_literals;
        input::GamepadYesNoController gamepad{};
        input::KeyRepeatController repeat{200ms, 200ms, 50ms};
        const auto t0 = std::chrono::steady_clock::now();
        repeat.set_context(input::DirectionRepeatContext::menu, t0);
        gamepad.set_paging_active(runtime.gamepad_paging_active());
        gamepad.set_paging_repeat_enabled(!runtime.item_category_paging_active());

        // Hold R1 -> single press, allow_repeat == false, no repeat emitted.
        const auto down_r = gamepad.handle_button(compat::GamepadButton::right_shoulder, true, false, t0);
        OL_CHECK(down_r.size() == 1U && down_r[0U].key == compat::HostKey::page_down && !down_r[0U].allow_repeat);
        OL_CHECK(gamepad.handle_button(compat::GamepadButton::right_shoulder, true, true, t0 + 250ms).empty());
        OL_CHECK(!repeat.take_menu_repeat(t0 + 300ms).has_value());
        static_cast<void>(gamepad.handle_button(compat::GamepadButton::right_shoulder, false, false, t0 + 350ms));

        // Enter items while L1 is already held -> must release before it fires again.
        gamepad.set_paging_repeat_enabled(true);
        const auto held = gamepad.handle_button(compat::GamepadButton::left_shoulder, true, false, t0 + 400ms);
        OL_CHECK(held.size() == 1U && held[0U].allow_repeat);
        gamepad.set_paging_repeat_enabled(!runtime.item_category_paging_active());
        OL_CHECK(gamepad.handle_button(compat::GamepadButton::left_shoulder, true, true, t0 + 650ms).empty());
        OL_CHECK(gamepad.handle_button(compat::GamepadButton::left_shoulder, false, false, t0 + 700ms).size() == 1U);
        const auto repress = gamepad.handle_button(compat::GamepadButton::left_shoulder, true, false, t0 + 750ms);
        OL_CHECK(repress.size() == 1U && repress[0U].key == compat::HostKey::page_up && !repress[0U].allow_repeat);
        static_cast<void>(gamepad.handle_button(compat::GamepadButton::left_shoulder, false, false, t0 + 800ms));

        // D-pad Left/Right still repeats for paging.
        const auto d_right = gamepad.handle_button(compat::GamepadButton::dpad_right, true, false, t0 + 850ms);
        OL_CHECK(d_right.size() == 1U && d_right[0U].key == compat::HostKey::right && d_right[0U].allow_repeat);
        OL_CHECK(repeat.handle_key_down(d_right[0U].key, false, t0 + 850ms));
        repeat.begin_frame();
        OL_CHECK(repeat.take_menu_repeat(t0 + 1100ms) == compat::HostKey::right);
    }

    // Scene -> X shortcut -> items -> L1/R1 switches category, X toggles status, B returns to scene.
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::clear_effects(runtime);
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(runtime.view() == app::LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::status_panel);
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::items);
    Access::set_game_menu_items_presented(runtime, true);
    OL_CHECK(runtime.menu_item_selection_active());
    OL_CHECK(runtime.item_category_paging_active());
    static_cast<void>(runtime.handle_key(page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).item_category_selection() == 1U);
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::status_panel);
    static_cast<void>(runtime.handle_key(escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::scene);

    // Non-regression: save/load slots keep paging repeat enabled (item_category_paging_active() == false).
    Access::set_view(runtime, app::LegacyGameView::title);
    Access::title_menu(runtime) = ui::TitleMenuController{};
    static_cast<void>(Access::title_menu(runtime).handle_key(down));
    static_cast<void>(Access::title_menu(runtime).handle_key(enter));
    OL_CHECK(Access::title_menu(runtime).screen() == ui::TitleScreen::load_slots);
    OL_CHECK(runtime.gamepad_paging_active());
    OL_CHECK(!runtime.item_category_paging_active());
    const auto before_slot = Access::title_menu(runtime).slot_selection();
    static_cast<void>(runtime.handle_key(page_down, false, false));
    OL_CHECK(Access::title_menu(runtime).slot_selection() != before_slot);
    static_cast<void>(runtime.handle_key(page_up, false, false));
    OL_CHECK(Access::title_menu(runtime).slot_selection() == before_slot);

    // Non-regression: game_menu save_slots & load_slots also keep item_category_paging_active() == false.
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    Access::game_menu(runtime).show_main();
    Access::set_view(runtime, app::LegacyGameView::game_menu);
    static_cast<void>(Access::game_menu(runtime).handle_key(up)); // system
    static_cast<void>(Access::game_menu(runtime).handle_key(enter)); // system screen
    static_cast<void>(Access::game_menu(runtime).handle_key(enter)); // load_slots
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::load_slots);
    OL_CHECK(runtime.gamepad_paging_active());
    OL_CHECK(!runtime.item_category_paging_active());
    static_cast<void>(Access::game_menu(runtime).handle_key(escape));
    static_cast<void>(Access::game_menu(runtime).handle_key(down)); // save_slots
    static_cast<void>(Access::game_menu(runtime).handle_key(enter));
    OL_CHECK(Access::game_menu(runtime).screen() == ui::GameMenuScreen::save_slots);
    OL_CHECK(runtime.gamepad_paging_active());
    OL_CHECK(!runtime.item_category_paging_active());

    // Non-regression: cheat_menu keeps item_category_paging_active() == false and L1/R1 switches tabs.
    Access::set_view(runtime, app::LegacyGameView::cheat_menu);
    OL_CHECK(!runtime.item_category_paging_active());
    ui::CheatMenuController cheat{};
    OL_CHECK(cheat.tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(cheat.handle_key(page_down));
    OL_CHECK(cheat.tab() == ui::CheatMenuTab::silver);

    std::error_code ec;
    std::filesystem::remove_all(save_root, ec);
}

void test_render_hint_across_resolutions(const resource::DataRoot& data_root) {
    const auto loaded = persistence::load_baseline_ranger(data_root.path());
    OL_CHECK(static_cast<bool>(loaded));
    auto decoded = model::decode_legacy_ranger(*loaded.ranger);
    OL_CHECK(decoded.has_value());
    auto& ranger = *decoded;

    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }
    // Populate 14 real items starting with a 6-requirement manual (item 57) to test worst-case density.
    const std::array<std::int16_t, 14U> kItemIds{
        57, 59, 61, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    std::vector<std::int16_t> slots;
    for (std::size_t i = 0U; i < kItemIds.size(); ++i) {
        ranger.header.set_inventory(i, model::ItemId{kItemIds[i]}, static_cast<std::int64_t>(i + 1U));
        slots.push_back(static_cast<std::int16_t>(i));
    }

    battle::BattleRenderer data{data_root, 0};
    OL_CHECK(data.valid());
    ui::ModernUiRenderer ui_renderer{data_root};
    OL_CHECK(ui_renderer.valid());
    const auto palette_file = data_root.read("MMAP.COL");
    OL_CHECK(static_cast<bool>(palette_file));
    const auto palette_parsed = resource::parse_vga_palette(palette_file.bytes);
    OL_CHECK(static_cast<bool>(palette_parsed));
    const auto& palette = palette_parsed.palette;

    static constexpr std::array<std::uint8_t, ui::kItemCategoryCount> kAllTabs{
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U};

    const auto render_page = [&](
                                 const int lw,
                                 const int lh,
                                 const int scale,
                                 const std::span<const std::int16_t> inv_slots,
                                 const std::span<const std::uint8_t> tabs,
                                 const std::size_t visible_rows,
                                 const std::u8string_view hint) {
        render::RgbaFramebuffer fb;
        OL_CHECK(fb.set_dimensions(lw, lh, scale));
        fb.clear({0x18U, 0x20U, 0x28U, 0xFFU});
        OL_CHECK(app::render_item_list_page(
            data,
            ui_renderer,
            palette,
            ranger,
            app::ItemListPageView{
                .inventory_slots = inv_slots,
                .cursor = 0U,
                .scroll = 0U,
                .visible_rows = visible_rows,
                .tabs = tabs,
                .active_tab = 0U,
                .coordinate_text = {},
                .hp_percent_base = 0,
                .mp_percent_base = 0,
                .playthrough = 1,
                .tab_hint = hint,
            },
            fb));
        return fb;
    };

    const auto diff_exists = [](const render::RgbaFramebuffer& a, const render::RgbaFramebuffer& b) {
        OL_CHECK(a.pixels().size() == b.pixels().size());
        for (std::size_t i = 0U; i < a.pixels().size(); ++i) {
            if (a.pixels()[i] != b.pixels()[i]) {
                return true;
            }
        }
        return false;
    };

    struct Resolution {
        int lw;
        int lh;
        int scale;
        const char* name;
    };
    const std::array<Resolution, 4U> kResolutions{{
        {640, 360, 3, "1920x1080_menu_items.ppm"},
        {640, 480, 2, "640x480_menu_items.ppm"},
        {640, 360, 2, "640x360_menu_items.ppm"},
        {426, 320, 3, "426x320_menu_items.ppm"},
    }};

    const char* screenshot_dir = std::getenv("OPENLEGEND_MENU_ITEM_SCREENSHOT_DIR");
    const bool dump = screenshot_dir != nullptr && screenshot_dir[0] != '\0';

    for (const auto& r : kResolutions) {
        const auto with_hint = render_page(
            r.lw, r.lh, r.scale, slots, kAllTabs, ui::kItemListVisibleRows, app::kItemCategoryTabHint);
        const auto without_hint = render_page(
            r.lw, r.lh, r.scale, slots, kAllTabs, ui::kItemListVisibleRows, {});
        OL_CHECK(diff_exists(with_hint, without_hint));
        if (dump) {
            write_rgba_ppm(std::filesystem::path{screenshot_dir} / r.name, with_hint);
        }
    }

    // Empty category must also draw footer hint cleanly.
    const auto empty_with_hint = render_page(
        426, 320, 3, {}, kAllTabs, ui::kItemListVisibleRows, app::kItemCategoryTabHint);
    const auto empty_without_hint = render_page(
        426, 320, 3, {}, kAllTabs, ui::kItemListVisibleRows, {});
    OL_CHECK(diff_exists(empty_with_hint, empty_without_hint));
    if (dump) {
        write_rgba_ppm(
            std::filesystem::path{screenshot_dir} / "426x320_menu_items_empty.ppm",
            empty_with_hint);
        const auto battle_check = render_page(
            640, 360, 2, slots, battle::kBattleItemTabs, battle::kBattleItemListVisibleRows,
            app::kBattleItemTabHint);
        write_rgba_ppm(
            std::filesystem::path{screenshot_dir} / "640x360_battle_items_check.ppm",
            battle_check);
    }
}

}  // namespace

int main() {
    const auto data_root = resource::DataRoot{openlegend::test::game_data_root()};

    test_category_cycling_and_cursor_reset();
    test_left_right_paging_clamps_and_other_keys_unchanged();
    test_empty_category_safe();
    test_return_from_target_effect_and_notice_preserves_state();
    test_runtime_integration_and_non_regression(data_root);
    test_render_hint_across_resolutions(data_root);

    return openlegend::test::failures == 0 ? 0 : 1;
}
