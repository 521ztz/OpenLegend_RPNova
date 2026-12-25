#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "openlegend/world/world_map.hpp"
#include "name_text_input_sync.hpp"
#include "sdl_poll_event_filter.hpp"
#include "system_back_dispatcher.hpp"
#include "test_support.hpp"

namespace openlegend::app {

struct LegacyGameRuntimeTestAccess {
    static void finish_title_startup(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256 &&
             runtime.title_startup_phase_ != LegacyGameRuntime::TitleStartupPhase::none;
             ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        finish_title_startup(runtime);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection direction) {
        return runtime.start_world_motion(direction);
    }

    static void start_scene_motion(
        LegacyGameRuntime& runtime, const scene::SceneDirection direction) {
        runtime.start_scene_motion(direction);
    }

    static std::optional<std::pair<int, int>> enter_scene_at_walkable(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const scene::SceneDirection dir) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return std::nullopt;
        }
        const int dx = dir == scene::SceneDirection::right ? 1
            : dir == scene::SceneDirection::left ? -1 : 0;
        const int dy = dir == scene::SceneDirection::down ? 1
            : dir == scene::SceneDirection::up ? -1 : 0;
        constexpr std::size_t kExtent = static_cast<std::size_t>(scene::kSceneExtent);
        for (int y = 2; y < scene::kSceneExtent - 2; ++y) {
            for (int x = 2; x < scene::kSceneExtent - 2; ++x) {
                const auto tile = static_cast<std::size_t>(y) * kExtent +
                    static_cast<std::size_t>(x);
                const auto next_tile = static_cast<std::size_t>(y + dy) * kExtent +
                    static_cast<std::size_t>(x + dx);
                const auto scene_index = static_cast<std::size_t>(scene_id);
                if (snapshot->scene_value(scene_index, model::SceneLayer::building, tile).value_or(0) != 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::event_index, tile).value_or(-1) >= 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::building, next_tile).value_or(0) != 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::event_index, next_tile).value_or(-1) >= 0) {
                    continue;
                }
                scene::SceneEntryOverride entry{};
                entry.x = static_cast<std::int16_t>(x);
                entry.y = static_cast<std::int16_t>(y);
                entry.direction = dir;
                if (!runtime.start_scene(scene_id, LegacyGameView::title, entry) ||
                    runtime.scene_session_ == nullptr) {
                    continue;
                }
                for (int i = 0; i < 64 &&
                     runtime.scene_session_->pending().kind != scene::SceneStepKind::stay;
                     ++i) {
                    if (runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::fade_from_black ||
                        runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::scene_title ||
                        runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::present) {
                        static_cast<void>(
                            runtime.scene_session_->resume(scene::SceneResponse::acknowledge));
                    } else {
                        break;
                    }
                }
                clear_effects(runtime);
                if (runtime.scene_session_->pending().kind == scene::SceneStepKind::stay &&
                    runtime.scene_session_->probe_step(dir) == scene::SceneStepProbe::walkable) {
                    return std::pair{x, y};
                }
            }
        }
        return std::nullopt;
    }

    static std::unique_ptr<scene::SceneSession> make_script_session(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const std::int16_t script_id,
        const bool advance_to_question) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return nullptr;
        }
        auto session = std::make_unique<scene::SceneSession>(
            runtime.data_root_,
            *snapshot,
            runtime.random_,
            scene_id,
            false,
            std::nullopt,
            runtime.periodic_counter_,
            std::nullopt,
            scene::SceneSessionContext::scene,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        if (!session->valid()) {
            return nullptr;
        }
        auto step = session->begin_event(script_id, -1);
        if (advance_to_question) {
            for (int tries = 0; tries < 8 &&
                 (step.kind == scene::SceneStepKind::dialogue ||
                  step.kind == scene::SceneStepKind::present);
                 ++tries) {
                step = session->resume(scene::SceneResponse::acknowledge);
            }
        }
        return session;
    }

    static void set_scene_session(
        LegacyGameRuntime& runtime, std::unique_ptr<scene::SceneSession> session) {
        runtime.scene_session_ = std::move(session);
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static void set_scene_scripted_motion(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_motion_scripted_ = value;
    }

    static void set_scene_camera_pan(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_motion_camera_pan_ = value;
    }

    static void set_scene_question_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_question_presented_ = value;
    }

    static void set_scene_shop_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_shop_presented_ = value;
    }

    static void set_death_menu_active(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_death_menu_active_ = value;
    }

    static void set_death_menu_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_death_menu_presented_ = value;
    }

    static ui::DeathMenuController& death_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.death_menu_;
    }

    static void set_game_menu_items_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.game_menu_items_presented_ = value;
    }

    static void set_game_menu_item_stage_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.game_menu_item_stage_presented_ = value;
    }

    static void set_menu_return_view(
        LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.menu_return_view_ = view;
    }

    static void set_settings_return_view(
        LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.settings_return_view_ = view;
    }

    static ui::SettingsMenuController& settings_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.settings_menu_;
    }

    static ui::CheatMenuController& cheat_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.cheat_menu_;
    }

    static ui::NewGameNameEditor* name_editor(LegacyGameRuntime& runtime) noexcept {
        return runtime.name_editor_ ? &(*runtime.name_editor_) : nullptr;
    }

    static ui::NewGameAttributeController* attribute_controller(
        LegacyGameRuntime& runtime) noexcept {
        return runtime.attribute_controller_.get();
    }

    static bool pending_new_game_wait_present(
        const LegacyGameRuntime& runtime) noexcept {
        return runtime.pending_new_game_wait_present_;
    }

    static bool pending_new_game_scene_start(
        const LegacyGameRuntime& runtime) noexcept {
        return runtime.pending_new_game_scene_start_;
    }

    static void set_world_menu_event(
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session,
        const bool running) noexcept {
        runtime.world_menu_event_session_ = std::move(session);
        runtime.world_menu_event_phase_ = running
            ? LegacyGameRuntime::WorldMenuEventPhase::running
            : LegacyGameRuntime::WorldMenuEventPhase::none;
    }

    static std::unique_ptr<scene::SceneSession> make_death_menu_session(
        LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        auto* live_snapshot = runtime.game_state_.snapshot();
        if (live_snapshot == nullptr) {
            return nullptr;
        }
        auto session = std::make_unique<scene::SceneSession>(
            runtime.data_root_,
            *live_snapshot,
            runtime.random_,
            scene_id,
            false,
            std::nullopt,
            runtime.periodic_counter_,
            std::nullopt,
            scene::SceneSessionContext::scene,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        if (!session->valid()) {
            return nullptr;
        }
        auto step = session->begin_event(190, 0, 0, 0);
        for (int tries = 0; tries < 8 && step.kind != scene::SceneStepKind::battle; ++tries) {
            step = session->resume(scene::SceneResponse::acknowledge);
        }
        if (step.kind != scene::SceneStepKind::battle) {
            return nullptr;
        }
        step = session->resume(scene::SceneResponse::battle_defeat);
        if (step.kind == scene::SceneStepKind::fade_from_black) {
            step = session->resume(scene::SceneResponse::acknowledge);
        }
        if (step.kind != scene::SceneStepKind::death_menu) {
            return nullptr;
        }
        session->set_yes_no_prompt_style(runtime.yes_no_prompt_style_);
        return session;
    }

    static bool start_battle(LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
    }

    static battle::BattleSession* battle_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.battle_session_.get();
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) {
        runtime.set_view(view, "test set view");
    }

    static ui::TitleMenuController& title_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_;
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static void begin_fade_effect(LegacyGameRuntime& runtime) {
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::fade_to_black, 1U);
    }

    static void begin_fade_from_black_effect(LegacyGameRuntime& runtime) {
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::fade_from_black, 1U);
    }

    static void set_exit_confirm_selection(
        LegacyGameRuntime& runtime, const std::uint8_t selection) noexcept {
        runtime.exit_confirm_selection_ = selection;
    }
};

}  // namespace openlegend::app

namespace {

using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
using openlegend::compat::GamepadButton;
using openlegend::compat::HostKey;
using openlegend::input::GamepadSpecialAction;
using openlegend::input::GamepadYesNoController;
using openlegend::input::YesNoPromptMode;
using namespace openlegend::input;

NODISCARD std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path) {
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

NODISCARD std::vector<std::pair<std::string, std::vector<std::uint8_t>>> snapshot_save_dir(
    const std::filesystem::path& dir) {
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> entries;
    if (!std::filesystem::exists(dir)) {
        return entries;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            entries.emplace_back(
                entry.path().filename().string(),
                read_binary_file(entry.path()));
        }
    }
    std::ranges::sort(entries, {}, &std::pair<std::string, std::vector<std::uint8_t>>::first);
    return entries;
}

void write_composited_ppm(
    const std::filesystem::path& path,
    const openlegend::render::IndexedFramebuffer& base,
    const openlegend::render::RgbaFramebuffer& overlay,
    const int scale) {
    std::filesystem::create_directories(path.parent_path());
    const int w = base.pixel_width();
    const int h = base.pixel_height();
    const int ow = w * scale;
    const int oh = h * scale;
    std::ofstream out{path, std::ios::binary};
    out << "P6\n" << ow << " " << oh << "\n255\n";
    const auto& pal = base.palette();
    const auto idx_px = base.pixels();
    const auto ov_px = overlay.pixels();
    for (int y = 0; y < oh; ++y) {
        const int sy = y / scale;
        for (int x = 0; x < ow; ++x) {
            const int sx = x / scale;
            const auto& c = pal[idx_px[static_cast<std::size_t>(sy * w + sx)]];
            const unsigned br = (static_cast<unsigned>(c.red) * 255U) / 63U;
            const unsigned bg = (static_cast<unsigned>(c.green) * 255U) / 63U;
            const unsigned bb = (static_cast<unsigned>(c.blue) * 255U) / 63U;
            const auto off = static_cast<std::size_t>((sy * w + sx) * 4);
            const unsigned or_ = ov_px[off + 0U];
            const unsigned og = ov_px[off + 1U];
            const unsigned ob = ov_px[off + 2U];
            const unsigned oa = ov_px[off + 3U];
            const unsigned r = (or_ * oa + br * (255U - oa)) / 255U;
            const unsigned g = (og * oa + bg * (255U - oa)) / 255U;
            const unsigned b = (ob * oa + bb * (255U - oa)) / 255U;
            out.put(static_cast<char>(r));
            out.put(static_cast<char>(g));
            out.put(static_cast<char>(b));
        }
    }
}

void test_gamepad_exit_confirm_mode() {
    GamepadYesNoController pad;
    const auto t0 = std::chrono::steady_clock::time_point{};

    // Hold A, D-pad left, Start, and Select BEFORE entering exit_confirm.
    static_cast<void>(pad.handle_button(GamepadButton::south, true, false, t0));
    static_cast<void>(pad.handle_button(GamepadButton::dpad_left, true, false, t0));
    static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
    static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0));

    pad.set_exit_confirm_open(true);
    OL_CHECK(pad.exit_confirm_open());

    // Pre-held buttons & holds MUST NOT trigger while inside exit_confirm.
    OL_CHECK(pad.handle_button(GamepadButton::south, true, true, t0 + std::chrono::milliseconds{10}).empty());
    OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{1000}).empty());
    OL_CHECK(pad.take_special_actions().empty());
    OL_CHECK(!pad.time_until_hold_complete(t0 + std::chrono::milliseconds{100}).has_value());

    // Release pre-held buttons.
    static_cast<void>(pad.handle_button(GamepadButton::south, false, false, t0 + std::chrono::milliseconds{1100}));
    static_cast<void>(pad.handle_button(GamepadButton::dpad_left, false, false, t0 + std::chrono::milliseconds{1110}));
    static_cast<void>(pad.handle_button(GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1120}));
    static_cast<void>(pad.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1130}));
    OL_CHECK(pad.take_special_actions().empty());

    // Fresh D-pad left -> HostKey::left, allow_repeat == false; repeat ignored.
    auto actions = pad.handle_button(GamepadButton::dpad_left, true, false, t0 + std::chrono::milliseconds{1200});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::left &&
        actions[0].pressed && !actions[0].allow_repeat);
    OL_CHECK(pad.handle_button(GamepadButton::dpad_left, true, true, t0 + std::chrono::milliseconds{1300}).empty());
    actions = pad.handle_button(GamepadButton::dpad_left, false, false, t0 + std::chrono::milliseconds{1350});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::left && !actions[0].pressed);

    // Other buttons (X, Y, L1, R1, Start, Select) produce nothing and no timers.
    for (const auto btn : {
             GamepadButton::west,
             GamepadButton::north,
             GamepadButton::left_shoulder,
             GamepadButton::right_shoulder,
             GamepadButton::start,
             GamepadButton::back,
         }) {
        OL_CHECK(pad.handle_button(btn, true, false, t0 + std::chrono::milliseconds{1400}).empty());
        OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{2200}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(btn, false, false, t0 + std::chrono::milliseconds{2300}).empty());
        OL_CHECK(pad.take_special_actions().empty());
    }

    // Confirm (A) -> enter, cancel (B) -> escape, both allow_repeat == false.
    actions = pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{2400});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && !actions[0].allow_repeat);
    static_cast<void>(pad.handle_button(GamepadButton::south, false, false, t0 + std::chrono::milliseconds{2450}));
    actions = pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{2500});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && !actions[0].allow_repeat);
    static_cast<void>(pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{2550}));

    // A/B swap flips confirm/cancel inside exit_confirm.
    pad.set_swap_ab(true);
    actions = pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{2600});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && !actions[0].allow_repeat);
    static_cast<void>(pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{2650}));
    actions = pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{2700});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && !actions[0].allow_repeat);
    static_cast<void>(pad.handle_button(GamepadButton::south, false, false, t0 + std::chrono::milliseconds{2750}));

    // Exit confirm closed.
    pad.set_exit_confirm_open(false);
    OL_CHECK(!pad.exit_confirm_open());
}

void test_runtime_system_back_flows_and_guards(const std::filesystem::path& data_root) {
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_system_back_exit_test";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    // Seed a save slot and verify bytes never change on cancel or confirm.
    auto rr = openlegend::persistence::load_baseline_ranger(data_root);
    OL_CHECK(rr);
    auto base = openlegend::persistence::load_baseline_scenes(data_root, *rr.ranger);
    OL_CHECK(base);
    OL_CHECK(openlegend::persistence::write_numbered_slot(
        save_root, openlegend::persistence::SaveSlot::one, *base.snapshot));
    const auto saves_before = snapshot_save_dir(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::finish_title_startup(runtime);

    // 1. Title main: no warning, default Cancel (1), cancel via Confirm, Esc, and Back again.
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    OL_CHECK(!runtime.exit_confirm_shows_warning());
    OL_CHECK(runtime.exit_confirm_selection() == 1U);
    OL_CHECK(runtime.direction_repeat_context() == DirectionRepeatContext::none);
    OL_CHECK(!runtime.awaiting_yes_no());
    OL_CHECK(!runtime.gamepad_paging_active());
    OL_CHECK(!runtime.world_minimap_accepts_key());
    OL_CHECK(!runtime.can_open_settings_menu());
    OL_CHECK(!runtime.can_open_cheat_menu());
    OL_CHECK(!runtime.toggle_quick_status_items());

    // Ignored keys & repeat direction keys.
    for (const auto key : {
             static_cast<std::uint8_t>('M'),
             static_cast<std::uint8_t>('Y'),
             static_cast<std::uint8_t>('N'),
             legacy_key::delete_save,
             legacy_key::page_up,
             legacy_key::page_down,
         }) {
        static_cast<void>(runtime.handle_key(key, false, false));
        OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
        OL_CHECK(runtime.exit_confirm_selection() == 1U);
    }
    static_cast<void>(runtime.handle_key(legacy_key::left, false, false, std::nullopt, true));
    OL_CHECK(runtime.exit_confirm_selection() == 1U);

    // Pressing confirm on default Cancel closes dialog without exiting.
    static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
    OL_CHECK(runtime.running());
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());

    // Open again and close via B (escape) and via Back again.
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::title);

    // 2. World free: shows warning, default Cancel, selection toggle, cancel restores world.
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    OL_CHECK(runtime.exit_confirm_shows_warning());
    OL_CHECK(runtime.exit_confirm_selection() == 1U);
    static_cast<void>(runtime.handle_key(legacy_key::left, false, false));
    OL_CHECK(runtime.exit_confirm_selection() == 0U);
    static_cast<void>(runtime.handle_key(legacy_key::right, false, false));
    OL_CHECK(runtime.exit_confirm_selection() == 1U);
    static_cast<void>(runtime.handle_key(legacy_key::up, false, false));
    OL_CHECK(runtime.exit_confirm_selection() == 0U);
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    OL_CHECK(runtime.exit_confirm_selection() == 1U);
    static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());

    // 3. Scene free: uses SceneSession::tick(ui_requested) -> cancel resumes to stay.
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    OL_CHECK(runtime.exit_confirm_shows_warning());
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::open_ui);
    }
    static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());
    for (int i = 0; i < 4; ++i) {
        runtime.advance();
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        if (auto* ss = Access::scene_session(runtime);
            ss != nullptr && ss->pending().kind == openlegend::scene::SceneStepKind::stay) {
            break;
        }
    }
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::stay);
    }

    // 4. Non-exit-confirm states: can_open_exit_confirm() / handle_system_back()
    // still return false (never open exit_confirm directly), while unified
    // dispatch_system_back() performs the exact B-equivalent cancel action.
    const auto now = std::chrono::steady_clock::time_point{std::chrono::seconds{10}};
    auto sync_pad = [&](LegacyGameRuntime& rt, GamepadYesNoController& pad, const std::chrono::steady_clock::time_point t) {
        const auto mode = rt.awaiting_delete_confirmation()
            ? YesNoPromptMode::delete_confirmation
            : rt.awaiting_yes_no()
                ? YesNoPromptMode::standard
                : YesNoPromptMode::none;
        pad.set_save_list_active(rt.save_list_active());
        pad.set_attributes_roll_active(rt.awaiting_new_game_attributes());
        pad.set_paging_active(rt.gamepad_paging_active());
        pad.set_minimap_open(rt.world_minimap_open());
        pad.set_cheat_menu_open(rt.view() == LegacyGameView::cheat_menu);
        pad.set_settings_menu_open(rt.view() == LegacyGameView::settings);
        pad.set_exit_confirm_open(
            rt.view() == LegacyGameView::exit_confirm || rt.world_minimap_teleport_confirm_open());
        pad.set_start_allowed(rt.can_open_settings_menu());
        pad.set_game_menu_close_allowed(rt.can_close_game_menu_from_start());
        pad.set_walking_cancel_suppressed(rt.gamepad_cancel_suppressed_in_walking());
        pad.sync_prompt_mode(mode, t);
    };
    GamepadYesNoController pad;
    LegacyKeyboard kb;
    bool pending_battle_esc = false;
    using openlegend::platform::sdl3::SystemBackOutcome;
    using openlegend::platform::sdl3::dispatch_system_back;

    Access::begin_fade_effect(runtime);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::noop);
    Access::clear_effects(runtime);

    runtime.toggle_world_minimap();
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(!runtime.world_minimap_open());

    Access::set_scene_scripted_motion(runtime, true);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    Access::set_scene_scripted_motion(runtime, false);

    auto dlg = Access::make_script_session(runtime, 0, 2, false);
    if (dlg != nullptr) {
        Access::set_scene_session(runtime, std::move(dlg));
        Access::set_view(runtime, LegacyGameView::scene);
        OL_CHECK(!runtime.can_open_exit_confirm());
        OL_CHECK(!runtime.handle_system_back());
        sync_pad(runtime, pad, now);
        OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
    }
    auto q = Access::make_script_session(runtime, 0, 931, true);
    if (q != nullptr) {
        Access::set_scene_session(runtime, std::move(q));
        Access::set_scene_question_presented(runtime, true);
        OL_CHECK(!runtime.can_open_exit_confirm());
        OL_CHECK(!runtime.handle_system_back());
        sync_pad(runtime, pad, now);
        OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now + std::chrono::milliseconds{100}, 1U) == SystemBackOutcome::noop);
        OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now + std::chrono::milliseconds{350}, 1U) == SystemBackOutcome::equivalent_to_b);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
        Access::set_scene_question_presented(runtime, false);
    }
    Access::set_death_menu_active(runtime, true);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    Access::set_death_menu_active(runtime, false);

    Access::set_view(runtime, LegacyGameView::settings);
    Access::set_settings_return_view(runtime, LegacyGameView::world);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    Access::set_view(runtime, LegacyGameView::cheat_menu);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    Access::set_view(runtime, LegacyGameView::game_menu);
    Access::set_menu_return_view(runtime, LegacyGameView::world);
    Access::game_menu(runtime).show_main();
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    Access::set_view(runtime, LegacyGameView::name_entry);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::return_to_title);
    OL_CHECK(runtime.view() == LegacyGameView::title);

    Access::load_new_game_snapshot(runtime);
    runtime.set_name_input_method(NameInputMethod::modern);
    runtime.handle_text_input(u8"A");
    static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
    for (int i = 0; i < 64 && runtime.view() != LegacyGameView::attributes; ++i) {
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
    }
    OL_CHECK(runtime.view() == LegacyGameView::attributes);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::return_to_name_entry);
    OL_CHECK(runtime.view() == LegacyGameView::name_entry);

    Access::set_view(runtime, LegacyGameView::error);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(runtime.view() != LegacyGameView::error);

    Access::set_view(runtime, LegacyGameView::title);
    auto& tm = Access::title_menu(runtime);
    tm.reset_to_main();
    static_cast<void>(tm.handle_key(legacy_key::down));
    static_cast<void>(tm.handle_key(legacy_key::enter));
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::load_slots);
    OL_CHECK(!runtime.can_open_exit_confirm());
    OL_CHECK(!runtime.handle_system_back());
    sync_pad(runtime, pad, now);
    OL_CHECK(dispatch_system_back(runtime, pad, kb, pending_battle_esc, now, 1U) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::main);
    tm.reset_to_main();

    if (Access::start_battle(runtime, 0)) {
        OL_CHECK(!runtime.can_open_exit_confirm());
        OL_CHECK(!runtime.handle_system_back());
    }

    // 5. Mid-step walking deferral (world & scene).
    {
        LegacyGameRuntime walk_rt{
            data_root,
            save_root,
            12345U,
            openlegend::app::GameResolution{426, 320},
            NameInputMethod::legacy,
            std::chrono::milliseconds{100}};
        Access::load_new_game_snapshot(walk_rt);
        OL_CHECK(Access::start_world(walk_rt));
        Access::clear_effects(walk_rt);
        const bool started = Access::start_world_motion(walk_rt, openlegend::world::WorldDirection::down) ||
            Access::start_world_motion(walk_rt, openlegend::world::WorldDirection::left) ||
            Access::start_world_motion(walk_rt, openlegend::world::WorldDirection::right) ||
            Access::start_world_motion(walk_rt, openlegend::world::WorldDirection::up);
        if (started && walk_rt.motion_active()) {
            OL_CHECK(walk_rt.handle_system_back());
            OL_CHECK(walk_rt.view() == LegacyGameView::world);
            walk_rt.advance_motion(std::chrono::milliseconds{150});
            for (int i = 0; i < 8 && walk_rt.view() == LegacyGameView::world; ++i) {
                walk_rt.advance();
                static_cast<void>(walk_rt.render());
                walk_rt.finish_presented_tick();
            }
            OL_CHECK(walk_rt.view() == LegacyGameView::exit_confirm);
            static_cast<void>(walk_rt.handle_key(legacy_key::escape, false, false));
            OL_CHECK(walk_rt.view() == LegacyGameView::world);
        }

        const auto sp = Access::enter_scene_at_walkable(
            walk_rt, 70, openlegend::scene::SceneDirection::down);
        OL_CHECK(sp.has_value());
        Access::start_scene_motion(walk_rt, openlegend::scene::SceneDirection::down);
        OL_CHECK(walk_rt.motion_active());
        OL_CHECK(walk_rt.handle_system_back());
        OL_CHECK(walk_rt.view() == LegacyGameView::scene);
        walk_rt.advance_motion(std::chrono::milliseconds{150});
        for (int i = 0; i < 16 && walk_rt.view() == LegacyGameView::scene; ++i) {
            walk_rt.advance();
            static_cast<void>(walk_rt.render());
            walk_rt.finish_presented_tick();
        }
        OL_CHECK(walk_rt.view() == LegacyGameView::exit_confirm);
        static_cast<void>(walk_rt.handle_key(legacy_key::left, false, false));
        OL_CHECK(walk_rt.exit_confirm_selection() == 0U);
        static_cast<void>(walk_rt.handle_key(legacy_key::enter, false, false));
        OL_CHECK(!walk_rt.running());
        OL_CHECK(walk_rt.view() == LegacyGameView::exited);
        OL_CHECK(walk_rt.fade_music_on_exit());
    }

    OL_CHECK(snapshot_save_dir(save_root) == saves_before);
    std::filesystem::remove_all(save_root);
}

void test_exit_confirm_rendering_and_screenshots(const std::filesystem::path& data_root) {
    namespace gs = openlegend::text::game_strings;
    for (const auto s : {
             gs::kExitProgramTitle,
             gs::kUnsavedProgressLossWarning,
             gs::kExitProgramConfirmLabel,
             gs::kExitProgramCancelLabel,
             gs::kExitProgramHintAb,
             gs::kExitProgramHintBa,
             gs::kExitProgramHintKeyboard,
         }) {
        OL_CHECK(openlegend::text::encode_big5(s).has_value());
    }

    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_system_back_render";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);
    const std::filesystem::path out_dir =
        std::filesystem::temp_directory_path() / "openlegend_exit_confirm_screenshots";

    for (const auto& [w, h, scale, export_png] : {
             std::tuple{320, 200, 1, false},
             std::tuple{426, 320, 3, true},
             std::tuple{640, 480, 2, false},
             std::tuple{640, 360, 3, true},
         }) {
        LegacyGameRuntime runtime{
            data_root, save_root, 12345U, openlegend::app::GameResolution{w, h}};
        OL_CHECK(runtime.valid());
        Access::finish_title_startup(runtime);

        // Title exit confirm (no warning).
        runtime.set_yes_no_prompt_style(openlegend::text::YesNoPromptStyle::gamepad_ab);
        OL_CHECK(runtime.handle_system_back());
        OL_CHECK(!runtime.exit_confirm_shows_warning());
        OL_CHECK(runtime.render());
        openlegend::render::RgbaFramebuffer overlay;
        OL_CHECK(overlay.set_dimensions(w, h, 1));
        OL_CHECK(runtime.render_modern_ui(overlay));
        if (export_png && w == 640 && h == 360) {
            write_composited_ppm(
                out_dir / "1920x1080_back_exit_title_ab.ppm",
                runtime.framebuffer(),
                overlay,
                scale);
        }
        static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));

        // World exit confirm (with warning).
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        Access::clear_effects(runtime);
        OL_CHECK(runtime.handle_system_back());
        OL_CHECK(runtime.exit_confirm_shows_warning());
        OL_CHECK(runtime.render());
        openlegend::render::RgbaFramebuffer world_overlay;
        OL_CHECK(world_overlay.set_dimensions(w, h, 1));
        OL_CHECK(runtime.render_modern_ui(world_overlay));
        if (export_png) {
            const std::string name =
                (w == 640 && h == 360)
                    ? "1920x1080_back_exit_world_ab.ppm"
                    : "426x320_back_exit_world_ab.ppm";
            write_composited_ppm(out_dir / name, runtime.framebuffer(), world_overlay, scale);
        }

        if (export_png && w == 640 && h == 360) {
            runtime.set_yes_no_prompt_style(openlegend::text::YesNoPromptStyle::gamepad_ba);
            Access::set_exit_confirm_selection(runtime, 0U);
            OL_CHECK(runtime.render());
            openlegend::render::RgbaFramebuffer ba_overlay;
            OL_CHECK(ba_overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render_modern_ui(ba_overlay));
            write_composited_ppm(
                out_dir / "1920x1080_back_exit_world_confirm_ba.ppm",
                runtime.framebuffer(),
                ba_overlay,
                scale);
        }
    }

    std::filesystem::remove_all(save_root);
}

void test_sdl_poll_event_sentinel_does_not_loop() {
    struct FakeEvent {
        std::uint32_t type{};
    };
    constexpr std::uint32_t kPollSentinel = 0x7F00U;
    constexpr std::uint32_t kWakeupType = 0x8000U;
    constexpr std::uint32_t kRealKeyDown = 0x0300U;

    const auto get_type = [](const FakeEvent& ev) noexcept { return ev.type; };

    // Case 1: Empty queue writes SDL_EVENT_POLL_SENTINEL and returns false.
    {
        auto poll_fn = [](FakeEvent& ev) noexcept {
            ev.type = kPollSentinel;
            return false;
        };
        FakeEvent ev{};
        int calls = 0;
        while (calls < 16 &&
               openlegend::platform::sdl3::poll_next_non_wakeup_event(
                   poll_fn, get_type, kWakeupType, ev)) {
            ++calls;
        }
        OL_CHECK(calls == 0);
    }

    // Case 2: Wakeup event followed by empty queue (sentinel + false).
    {
        std::size_t idx = 0U;
        const std::array<FakeEvent, 1U> queue{{{kWakeupType}}};
        auto poll_fn = [&](FakeEvent& ev) noexcept {
            if (idx < queue.size()) {
                ev = queue[idx++];
                return true;
            }
            ev.type = kPollSentinel;
            return false;
        };
        FakeEvent ev{};
        int calls = 0;
        while (calls < 16 &&
               openlegend::platform::sdl3::poll_next_non_wakeup_event(
                   poll_fn, get_type, kWakeupType, ev)) {
            ++calls;
        }
        OL_CHECK(calls == 0);
    }

    // Case 3: wakeup -> real event -> wakeup -> empty queue (sentinel + false).
    {
        std::size_t idx = 0U;
        const std::array<FakeEvent, 3U> queue{{{kWakeupType}, {kRealKeyDown}, {kWakeupType}}};
        auto poll_fn = [&](FakeEvent& ev) noexcept {
            if (idx < queue.size()) {
                ev = queue[idx++];
                return true;
            }
            ev.type = kPollSentinel;
            return false;
        };
        FakeEvent ev{};
        std::vector<std::uint32_t> received;
        while (received.size() < 16U &&
               openlegend::platform::sdl3::poll_next_non_wakeup_event(
                   poll_fn, get_type, kWakeupType, ev)) {
            received.push_back(ev.type);
        }
        OL_CHECK(received.size() == 1U && received[0] == kRealKeyDown);
    }
}

struct CoordinatorHarness {
    LegacyGameRuntime& game;
    GamepadYesNoController pad;
    LegacyKeyboard kb;
    bool pending_system_back_battle_escape{};

    explicit CoordinatorHarness(LegacyGameRuntime& rt, const bool swap_ab)
        : game(rt) {
        pad.set_swap_ab(swap_ab);
    }

    void sync_state(const std::chrono::steady_clock::time_point now) {
        const auto mode = game.awaiting_delete_confirmation()
            ? YesNoPromptMode::delete_confirmation
            : game.awaiting_yes_no()
                ? YesNoPromptMode::standard
                : YesNoPromptMode::none;
        pad.set_save_list_active(game.save_list_active());
        pad.set_attributes_roll_active(game.awaiting_new_game_attributes());
        pad.set_name_entry_state(
            game.name_entry_active(),
            game.name_entry_modern_active(),
            game.wants_text_input());
        pad.set_paging_active(game.gamepad_paging_active());
        pad.set_paging_repeat_enabled(!game.item_category_paging_active());
        pad.set_minimap_open(game.world_minimap_open());
        pad.set_cheat_menu_open(game.view() == LegacyGameView::cheat_menu);
        pad.set_settings_menu_open(game.view() == LegacyGameView::settings);
        pad.set_exit_confirm_open(
            game.view() == LegacyGameView::exit_confirm ||
            game.world_minimap_teleport_confirm_open());
        pad.set_start_allowed(game.can_open_settings_menu());
        pad.set_game_menu_close_allowed(game.can_close_game_menu_from_start());
        pad.set_walking_cancel_suppressed(game.gamepad_cancel_suppressed_in_walking());
        pad.sync_prompt_mode(mode, now);
    }

    void sync_battle_states() {
        if (game.take_clear_battle_confirmation_states_request()) {
            kb.clear_confirmation_states();
        }
        const auto dir = game.take_clear_battle_menu_direction_request();
        if (dir != 0U) {
            kb.clear_state(dir);
        }
        const auto cursor_key = game.take_clear_battle_cursor_key_request();
        if (cursor_key == legacy_key::down) {
            kb.consume_world_direction(LegacyWorldDirectionInput::down);
        } else if (cursor_key == legacy_key::right) {
            kb.consume_world_direction(LegacyWorldDirectionInput::right);
        } else if (cursor_key == legacy_key::left) {
            kb.consume_world_direction(LegacyWorldDirectionInput::left);
        } else if (cursor_key == legacy_key::up) {
            kb.consume_world_direction(LegacyWorldDirectionInput::up);
        } else if (cursor_key == legacy_key::escape) {
            if (pending_system_back_battle_escape) {
                pending_system_back_battle_escape = false;
            } else {
                kb.clear_state(cursor_key);
            }
        } else if (cursor_key != 0U) {
            kb.clear_state(cursor_key);
        }
        if (!game.battle_escape_uses_cursor_state()) {
            pending_system_back_battle_escape = false;
        }
        const auto any_down = [this](const auto& keys) {
            return kb.down(keys[0]) || kb.down(keys[1]);
        };
        game.set_battle_confirmation_state(
            kb.down(legacy_key::enter) || kb.down(legacy_key::space) ||
            kb.down(legacy_key::keypad_insert));
        game.set_battle_menu_direction_states(
            kb.down(legacy_key::down),
            kb.down(legacy_key::up),
            kb.down(legacy_key::left),
            kb.down(legacy_key::right));
        game.set_battle_cursor_input_states(
            any_down(legacy_key::world_down),
            any_down(legacy_key::world_right),
            any_down(legacy_key::world_left),
            any_down(legacy_key::world_up),
            kb.down(legacy_key::escape) || pending_system_back_battle_escape);
    }

    void dispatch_key(const HostKey key, const bool repeat_flag, const std::uint32_t tick) {
        kb.handle_host_key(key, true);
        sync_battle_states();
        const auto translated = kb.last_key();
        if (translated == 0U) {
            return;
        }
        const bool minimap_open = game.world_minimap_open();
        const bool defer_world_menu = !minimap_open &&
            translated == legacy_key::escape &&
            game.view() == LegacyGameView::world;
        const bool defer_scene_input = !minimap_open &&
            game.scene_loop_uses_key_states() &&
            translated == legacy_key::escape;
        if (!defer_world_menu && !defer_scene_input &&
            !game.battle_menu_uses_key_states()) {
            const auto reset = game.handle_key(
                translated,
                kb.down(legacy_key::left_control),
                kb.down(legacy_key::left_shift) || kb.down(legacy_key::right_shift),
                tick,
                repeat_flag);
            if (reset == openlegend::app::LegacyKeyStateReset::edge) {
                kb.consume_edge(translated);
            } else if (reset == openlegend::app::LegacyKeyStateReset::translated) {
                kb.clear_state(translated);
            } else if (reset == openlegend::app::LegacyKeyStateReset::confirmation_group) {
                kb.clear_confirmation_states();
            } else if (translated == legacy_key::escape) {
                kb.consume_edge(legacy_key::escape);
            }
        }
        kb.clear_last_key();
    }

    void press_physical_b(const std::chrono::steady_clock::time_point now, const bool release = true, const std::uint32_t tick = 1U) {
        sync_state(now);
        const auto btn = pad.cancel_button();
        const auto down_actions = pad.handle_button(btn, true, false, now);
        for (const auto& a : down_actions) {
            if (a.pressed) {
                dispatch_key(a.key, false, tick);
            } else {
                kb.handle_host_key(a.key, false);
            }
        }
        sync_battle_states();
        if (release) {
            const auto up_actions = pad.handle_button(btn, false, false, now + std::chrono::milliseconds{10});
            for (const auto& a : up_actions) {
                if (!a.pressed) {
                    kb.handle_host_key(a.key, false);
                }
            }
            sync_battle_states();
        }
    }

    openlegend::platform::sdl3::SystemBackOutcome press_system_back(
        const std::chrono::steady_clock::time_point now,
        const std::uint32_t tick = 1U) {
        sync_state(now);
        const auto outcome = openlegend::platform::sdl3::dispatch_system_back(
            game, pad, kb, pending_system_back_battle_escape, now, tick);
        sync_battle_states();
        return outcome;
    }
};

struct ScreenParitySnapshot {
    LegacyGameView view{};
    bool minimap_open{};
    bool teleport_confirm_open{};
    openlegend::ui::TitleScreen title_screen{};
    openlegend::ui::GameMenuScreen game_menu_screen{};
    openlegend::ui::DeathMenuScreen death_menu_screen{};
    openlegend::ui::CheatMenuModal cheat_modal{};
    int cheat_focus{};
    openlegend::scene::SceneStepKind scene_kind{};
    std::optional<openlegend::battle::BattleSessionPhase> battle_phase{};
    bool battle_auto{};
    bool name_has_composition{};
    bool attributes_accepted{};
    bool exit_confirm_open{};

    bool operator==(const ScreenParitySnapshot&) const = default;
};

ScreenParitySnapshot capture_snapshot(LegacyGameRuntime& rt) {
    ScreenParitySnapshot s{};
    s.view = rt.view();
    s.minimap_open = rt.world_minimap_open();
    s.teleport_confirm_open = rt.world_minimap_teleport_confirm_open();
    s.title_screen = Access::title_menu(rt).screen();
    s.game_menu_screen = Access::game_menu(rt).screen();
    s.death_menu_screen = Access::death_menu(rt).screen();
    s.cheat_modal = Access::cheat_menu(rt).modal();
    s.cheat_focus = static_cast<int>(Access::cheat_menu(rt).focus());
    if (auto* ss = Access::scene_session(rt); ss != nullptr) {
        s.scene_kind = ss->pending().kind;
    }
    if (auto* bs = Access::battle_session(rt); bs != nullptr) {
        s.battle_phase = bs->phase();
        s.battle_auto = bs->setup().automatic_enabled();
    }
    if (auto* ne = Access::name_editor(rt); ne != nullptr) {
        s.name_has_composition =
            ne->initial() != 0 || ne->medial() != 0 || ne->final() != 0 || ne->tone() != 0;
    }
    s.exit_confirm_open = rt.view() == LegacyGameView::exit_confirm;
    return s;
}

void advance_battle_to_player_action(LegacyGameRuntime& rt) {
    auto* bs = Access::battle_session(rt);
    OL_CHECK(bs != nullptr);
    if (bs == nullptr) {
        return;
    }
    if (bs->phase() == openlegend::battle::BattleSessionPhase::initial_fade_to_black) {
        OL_CHECK(bs->finish_initial_fade_to_black());
    }
    for (int i = 0; i < 200 &&
         bs->phase() != openlegend::battle::BattleSessionPhase::player_action;
         ++i) {
        static_cast<void>(rt.render());
        rt.finish_presented_tick(static_cast<std::uint32_t>(100 + i * 2));
        rt.advance();
    }
}

void move_battle_action(
    openlegend::battle::BattleSession& bs,
    const openlegend::battle::BattlePlayerAction target) {
    using openlegend::battle::kBattleActionMenuColumns;
    const auto target_idx = static_cast<std::size_t>(target);
    const auto& menu = bs.player_action_menu();
    if (target_idx >= menu.available.size() || menu.available[target_idx] != 1) {
        return;
    }
    const auto target_ord = static_cast<std::size_t>(std::count(
        menu.available.begin(),
        menu.available.begin() + static_cast<std::ptrdiff_t>(target_idx),
        std::int16_t{1}));
    for (int step = 0; step < 24 && bs.player_action_menu().cursor != target_ord; ++step) {
        static_cast<void>(bs.handle_key(legacy_key::right));
        if (bs.player_action_menu().cursor == target_ord) {
            break;
        }
        static_cast<void>(bs.handle_key(legacy_key::down));
    }
}

void finish_battle_cursor_present(LegacyGameRuntime& rt) {
    auto* bs = Access::battle_session(rt);
    if (bs == nullptr) {
        return;
    }
    for (int i = 0; i < 8; ++i) {
        static_cast<void>(rt.render());
        rt.finish_presented_tick(static_cast<std::uint32_t>(500 + i * 2));
        if (bs->cursor_presentations_before_input() == 0U &&
            bs->phase() != openlegend::battle::BattleSessionPhase::player_action_return_present) {
            break;
        }
    }
}

void test_system_back_matches_b_on_all_screens(const std::filesystem::path& data_root) {
    using openlegend::platform::sdl3::SystemBackOutcome;
    const auto t0 = std::chrono::steady_clock::time_point{std::chrono::seconds{20}};
    const auto after_guard = t0 + std::chrono::milliseconds{350};

    const auto verify_parity = [&](
        const std::string& label,
        const auto& setup_fn,
        const bool use_guard_delay,
        const bool allow_exit_confirm = false) {
        for (const bool swap_ab : {false, true}) {
            const auto save_root_b =
                std::filesystem::temp_directory_path() / "openlegend_sysback_parity_b";
            const auto save_root_k =
                std::filesystem::temp_directory_path() / "openlegend_sysback_parity_k";
            std::filesystem::remove_all(save_root_b);
            std::filesystem::remove_all(save_root_k);
            std::filesystem::create_directories(save_root_b);
            std::filesystem::create_directories(save_root_k);

            LegacyGameRuntime rt_b{
                data_root, save_root_b, 12345U, openlegend::app::GameResolution{426, 320}};
            LegacyGameRuntime rt_k{
                data_root, save_root_k, 12345U, openlegend::app::GameResolution{426, 320}};
            OL_CHECK(rt_b.valid() && rt_k.valid());

            CoordinatorHarness hb{rt_b, swap_ab};
            CoordinatorHarness hk{rt_k, swap_ab};

            const bool ready_b = setup_fn(rt_b, hb);
            const bool ready_k = setup_fn(rt_k, hk);
            OL_CHECK(ready_b == ready_k);
            if (!ready_b || !ready_k) {
                std::filesystem::remove_all(save_root_b);
                std::filesystem::remove_all(save_root_k);
                continue;
            }

            hb.sync_state(t0);
            hk.sync_state(t0);
            const auto act_time = use_guard_delay ? after_guard : t0;

            hb.press_physical_b(act_time, true, 1U);
            const auto outcome = hk.press_system_back(act_time, 1U);
            if (!allow_exit_confirm) {
                OL_CHECK(outcome != SystemBackOutcome::open_exit_confirm);
            }

            // Pump one frame so deferred battle cursor-escape states take effect identically.
            if (rt_b.view() == LegacyGameView::battle || rt_k.view() == LegacyGameView::battle) {
                for (int i = 0; i < 3; ++i) {
                    static_cast<void>(rt_b.render());
                    rt_b.finish_presented_tick(static_cast<std::uint32_t>(700 + i * 2));
                    hb.sync_battle_states();
                    static_cast<void>(rt_k.render());
                    rt_k.finish_presented_tick(static_cast<std::uint32_t>(700 + i * 2));
                    hk.sync_battle_states();
                }
            }

            const auto snap_b = capture_snapshot(rt_b);
            const auto snap_k = capture_snapshot(rt_k);
            if (!(snap_b == snap_k)) {
                std::cerr << "Parity mismatch [" << label << "] swap_ab=" << swap_ab
                          << " view=" << static_cast<int>(snap_b.view) << " vs " << static_cast<int>(snap_k.view)
                          << " gm=" << static_cast<int>(snap_b.game_menu_screen) << " vs " << static_cast<int>(snap_k.game_menu_screen)
                          << " dm=" << static_cast<int>(snap_b.death_menu_screen) << " vs " << static_cast<int>(snap_k.death_menu_screen)
                          << " title=" << static_cast<int>(snap_b.title_screen) << " vs " << static_cast<int>(snap_k.title_screen)
                          << " minimap=" << snap_b.minimap_open << " vs " << snap_k.minimap_open
                          << " tele=" << snap_b.teleport_confirm_open << " vs " << snap_k.teleport_confirm_open
                          << " cheat_modal=" << static_cast<int>(snap_b.cheat_modal) << " vs " << static_cast<int>(snap_k.cheat_modal)
                          << " cheat_focus=" << snap_b.cheat_focus << " vs " << snap_k.cheat_focus
                          << " scene=" << static_cast<int>(snap_b.scene_kind) << " vs " << static_cast<int>(snap_k.scene_kind)
                          << " bauto=" << snap_b.battle_auto << " vs " << snap_k.battle_auto
                          << "\n";
            }
            OL_CHECK(snap_b == snap_k);

            std::filesystem::remove_all(save_root_b);
            std::filesystem::remove_all(save_root_k);
        }
    };

    const auto enter_world = [](LegacyGameRuntime& rt) {
        Access::load_new_game_snapshot(rt);
        OL_CHECK(Access::start_world(rt));
        Access::clear_effects(rt);
    };

    // game_menu screens
    verify_parity("game_menu::main", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_main();
        return true;
    }, false);
    verify_parity("game_menu::items_normal", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).open_items(false);
        Access::set_game_menu_items_presented(rt, true);
        return true;
    }, false);
    verify_parity("game_menu::items_quick", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).open_items(true);
        Access::set_game_menu_items_presented(rt, true);
        return true;
    }, false);
    verify_parity("game_menu::party_select", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return true;
    }, false);
    verify_parity("game_menu::item_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_item_confirmation(
            openlegend::ui::GameMenuItemConfirmation::practice_reassign);
        Access::set_game_menu_item_stage_presented(rt, true);
        return true;
    }, false);
    verify_parity("game_menu::item_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_item_confirmation(
            openlegend::ui::GameMenuItemConfirmation::practice_reassign);
        Access::set_game_menu_item_stage_presented(rt, true);
        return true;
    }, true);
    verify_parity("game_menu::item_effect", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_item_effect();
        Access::set_game_menu_item_stage_presented(rt, true);
        return true;
    }, false);
    verify_parity("game_menu::status_normal", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).open_status_panel(false);
        return true;
    }, false);
    verify_parity("game_menu::status_quick", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).open_status_panel(true);
        return true;
    }, false);
    verify_parity("game_menu::system", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::system;
    }, false);
    verify_parity("game_menu::load_slots", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::load_slots;
    }, false);
    verify_parity("game_menu::save_slots", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::down));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::save_slots;
    }, false);
    verify_parity("game_menu::quit_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::quit_confirmation;
    }, false);
    verify_parity("game_menu::quit_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::quit_confirmation;
    }, true);
    verify_parity("game_menu::delete_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::delete_save));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::delete_confirmation;
    }, false);
    verify_parity("game_menu::delete_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(rt).show_main();
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::delete_save));
        return Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::delete_confirmation;
    }, true);
    verify_parity("game_menu::notice", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        Access::set_view(rt, LegacyGameView::game_menu);
        Access::set_menu_return_view(rt, LegacyGameView::world);
        Access::game_menu(rt).show_notice(openlegend::ui::GameMenuNotice::leave_protagonist);
        return true;
    }, false);

    // settings (from title, world, scene)
    verify_parity("settings_from_title", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        Access::finish_title_startup(rt);
        return rt.open_settings_menu();
    }, false);
    verify_parity("settings_from_world", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        return rt.open_settings_menu();
    }, false);
    verify_parity("settings_from_scene", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        OL_CHECK(Access::enter_scene_at_walkable(rt, 70, openlegend::scene::SceneDirection::down).has_value());
        return rt.open_settings_menu();
    }, false);

    // cheat_menu (main tab, sub-focus, modal)
    verify_parity("cheat_menu::tabs", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        return rt.open_cheat_menu();
    }, false);
    verify_parity("cheat_menu::sub_focus", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!rt.open_cheat_menu()) {
            return false;
        }
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        return Access::cheat_menu(rt).focus() != openlegend::ui::CheatMenuFocus::tab;
    }, false);
    verify_parity("cheat_menu::modal", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!rt.open_cheat_menu()) {
            return false;
        }
        // Select Money / Attributes edit modal via Enter on sub-focus.
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        return Access::cheat_menu(rt).modal() != openlegend::ui::CheatMenuModal::none;
    }, false);

    // title load_slots & delete_confirmation
    verify_parity("title::load_slots", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        Access::finish_title_startup(rt);
        auto& tm = Access::title_menu(rt);
        tm.reset_to_main();
        static_cast<void>(tm.handle_key(legacy_key::down));
        static_cast<void>(tm.handle_key(legacy_key::enter));
        return tm.screen() == openlegend::ui::TitleScreen::load_slots;
    }, false);
    verify_parity("title::delete_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        Access::finish_title_startup(rt);
        auto& tm = Access::title_menu(rt);
        tm.reset_to_main();
        static_cast<void>(tm.handle_key(legacy_key::down));
        static_cast<void>(tm.handle_key(legacy_key::enter));
        static_cast<void>(tm.handle_key(legacy_key::delete_save));
        return tm.screen() == openlegend::ui::TitleScreen::delete_confirmation;
    }, false);
    verify_parity("title::delete_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        Access::finish_title_startup(rt);
        auto& tm = Access::title_menu(rt);
        tm.reset_to_main();
        static_cast<void>(tm.handle_key(legacy_key::down));
        static_cast<void>(tm.handle_key(legacy_key::enter));
        static_cast<void>(tm.handle_key(legacy_key::delete_save));
        return tm.screen() == openlegend::ui::TitleScreen::delete_confirmation;
    }, true);

    // world_minimap (world & scene) + teleport confirm
    verify_parity("world_minimap_world", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        rt.toggle_world_minimap();
        return rt.world_minimap_open();
    }, false);
    verify_parity("world_minimap_scene", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        OL_CHECK(Access::enter_scene_at_walkable(rt, 70, openlegend::scene::SceneDirection::down).has_value());
        rt.toggle_world_minimap();
        return rt.world_minimap_open();
    }, false);
    verify_parity("world_minimap_teleport_confirm", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        OL_CHECK(Access::enter_scene_at_walkable(rt, 70, openlegend::scene::SceneDirection::down).has_value());
        rt.toggle_world_minimap();
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        return rt.world_minimap_teleport_confirm_open();
    }, false);

    // scene shop
    verify_parity("scene::shop", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::enter_scene_at_walkable(rt, 1, openlegend::scene::SceneDirection::down).has_value()) {
            return false;
        }
        auto* ss = Access::scene_session(rt);
        if (ss == nullptr) {
            return false;
        }
        auto step = ss->begin_event(938, 16);
        for (int i = 0; i < 16 && step.kind != openlegend::scene::SceneStepKind::shop; ++i) {
            step = ss->resume(openlegend::scene::SceneResponse::acknowledge);
        }
        Access::clear_effects(rt);
        Access::set_scene_shop_presented(rt, true);
        return ss->pending().kind == openlegend::scene::SceneStepKind::shop;
    }, false);

    // Yes/No prompts (scene question & world menu event question)
    verify_parity("scene::question_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        auto q = Access::make_script_session(rt, 0, 931, true);
        if (q == nullptr || q->pending().kind != openlegend::scene::SceneStepKind::question) {
            return false;
        }
        Access::set_scene_session(rt, std::move(q));
        Access::set_view(rt, LegacyGameView::scene);
        Access::clear_effects(rt);
        Access::set_scene_question_presented(rt, true);
        return true;
    }, false);
    verify_parity("scene::question_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        auto q = Access::make_script_session(rt, 0, 931, true);
        if (q == nullptr || q->pending().kind != openlegend::scene::SceneStepKind::question) {
            return false;
        }
        Access::set_scene_session(rt, std::move(q));
        Access::set_view(rt, LegacyGameView::scene);
        Access::clear_effects(rt);
        Access::set_scene_question_presented(rt, true);
        return true;
    }, true);
    verify_parity("world_menu_event::question_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        auto q = Access::make_script_session(rt, 0, 931, true);
        if (q == nullptr || q->pending().kind != openlegend::scene::SceneStepKind::question) {
            return false;
        }
        Access::set_world_menu_event(rt, std::move(q), true);
        Access::set_scene_question_presented(rt, true);
        return true;
    }, true);

    // death_menu (main, load_slots, quit_confirmation, delete_confirmation)
    const auto setup_death_menu = [&](LegacyGameRuntime& rt) {
        enter_world(rt);
        auto session = Access::make_death_menu_session(rt, 0);
        if (session == nullptr) {
            return false;
        }
        Access::set_scene_session(rt, std::move(session));
        Access::clear_effects(rt);
        Access::set_view(rt, LegacyGameView::scene);
        Access::set_death_menu_active(rt, true);
        Access::set_death_menu_presented(rt, true);
        Access::death_menu(rt).reset();
        return rt.death_menu_accepts_input();
    };
    verify_parity("death_menu::main", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        return setup_death_menu(rt);
    }, false);
    verify_parity("death_menu::load_slots", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        if (!setup_death_menu(rt)) {
            return false;
        }
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::enter));
        return Access::death_menu(rt).screen() == openlegend::ui::DeathMenuScreen::load_slots;
    }, false);
    verify_parity("death_menu::quit_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        if (!setup_death_menu(rt)) {
            return false;
        }
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::down));
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::enter));
        return Access::death_menu(rt).screen() == openlegend::ui::DeathMenuScreen::quit_confirmation;
    }, false);
    verify_parity("death_menu::quit_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        if (!setup_death_menu(rt)) {
            return false;
        }
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::down));
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::enter));
        return Access::death_menu(rt).screen() == openlegend::ui::DeathMenuScreen::quit_confirmation;
    }, true);
    verify_parity("death_menu::delete_confirmation_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        if (!setup_death_menu(rt)) {
            return false;
        }
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::delete_save));
        return Access::death_menu(rt).screen() == openlegend::ui::DeathMenuScreen::delete_confirmation;
    }, false);
    verify_parity("death_menu::delete_confirmation_after_guard", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        if (!setup_death_menu(rt)) {
            return false;
        }
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::enter));
        static_cast<void>(Access::death_menu(rt).handle_key(legacy_key::delete_save));
        return Access::death_menu(rt).screen() == openlegend::ui::DeathMenuScreen::delete_confirmation;
    }, true);

    // Note: name_entry and attributes intentionally diverge from B on hardware Back
    // and are tested exhaustively in test_new_game_name_entry_and_attributes_flows().

    // battle phases
    verify_parity("battle::party_selection", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        return Access::start_battle(rt, 0);
    }, false);
    verify_parity("battle::player_action", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        return Access::battle_session(rt)->phase() == openlegend::battle::BattleSessionPhase::player_action;
    }, false);
    verify_parity("battle::player_movement_select", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::movement);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        finish_battle_cursor_present(rt);
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_movement_select;
    }, false);
    verify_parity("battle::player_status_selection", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::status);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_status_selection;
    }, false);
    verify_parity("battle::player_status_page_wait", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::status);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        static_cast<void>(bs->handle_key(legacy_key::enter));
        for (int i = 0; i < 8 && bs->phase() != openlegend::battle::BattleSessionPhase::player_status_page_wait; ++i) {
            static_cast<void>(rt.render());
            rt.finish_presented_tick(static_cast<std::uint32_t>(300 + i * 2));
        }
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_status_page_wait;
    }, false);
    verify_parity("battle::player_item_selection", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::item);
        if (bs->handle_key(legacy_key::enter) != openlegend::battle::BattleSessionInputResult::action_selected) {
            return false;
        }
        for (int i = 0; i < 4 && bs->phase() == openlegend::battle::BattleSessionPhase::player_item_selection; ++i) {
            static_cast<void>(rt.render());
            rt.finish_presented_tick(static_cast<std::uint32_t>(300 + i * 2));
        }
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_item_selection;
    }, false);
    verify_parity("battle::player_magic_selection", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::attack);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        finish_battle_cursor_present(rt);
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_magic_selection;
    }, false);
    verify_parity("battle::player_targeting_select", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::attack);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        finish_battle_cursor_present(rt);
        if (bs->phase() != openlegend::battle::BattleSessionPhase::player_magic_selection) {
            return false;
        }
        static_cast<void>(bs->handle_key(legacy_key::enter));
        finish_battle_cursor_present(rt);
        return bs->phase() == openlegend::battle::BattleSessionPhase::player_targeting_select ||
            bs->phase() == openlegend::battle::BattleSessionPhase::player_attack_direction;
    }, false);
    verify_parity("battle::automatic_cancel", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        bs->setup().enable_automatic_mode();
        return bs->setup().automatic_enabled();
    }, false);
    verify_parity("battle::non_input_initial_fade", [&](LegacyGameRuntime& rt, CoordinatorHarness&) {
        enter_world(rt);
        if (!Access::start_battle(rt, 0)) {
            return false;
        }
        auto* bs = Access::battle_session(rt);
        if (bs->phase() == openlegend::battle::BattleSessionPhase::initial_fade_to_black) {
            static_cast<void>(bs->finish_initial_fade_to_black());
        }
        return bs->phase() == openlegend::battle::BattleSessionPhase::initial_present ||
            bs->phase() == openlegend::battle::BattleSessionPhase::initial_fade;
    }, false);
}

void test_system_back_special_cases_and_held_b(const std::filesystem::path& data_root) {
    using openlegend::platform::sdl3::SystemBackOutcome;
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_sysback_special";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);
    const auto t0 = std::chrono::steady_clock::time_point{std::chrono::seconds{50}};

    LegacyGameRuntime rt{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(rt.valid());
    CoordinatorHarness h{rt, false};
    Access::finish_title_startup(rt);

    // 1. Title main -> opens exit_confirm -> back closes it.
    OL_CHECK(h.press_system_back(t0) == SystemBackOutcome::open_exit_confirm);
    OL_CHECK(rt.view() == LegacyGameView::exit_confirm);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{50}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(rt.view() == LegacyGameView::title);

    // 2. Physical B on free world/scene STILL does nothing (never opens main menu or exit_confirm).
    Access::load_new_game_snapshot(rt);
    OL_CHECK(Access::start_world(rt));
    Access::clear_effects(rt);
    h.press_physical_b(t0 + std::chrono::milliseconds{100}, true, 1U);
    OL_CHECK(rt.view() == LegacyGameView::world);

    // 3. Rapid consecutive Back presses: closing last menu layer returns to world;
    // ONLY the next distinct Back press opens exit_confirm; next closes it.
    Access::set_view(rt, LegacyGameView::game_menu);
    Access::set_menu_return_view(rt, LegacyGameView::world);
    Access::game_menu(rt).show_main();
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
    OL_CHECK(Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::system);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{200}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(rt.view() == LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::main);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{250}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(rt.view() == LegacyGameView::world);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{300}) == SystemBackOutcome::open_exit_confirm);
    OL_CHECK(rt.view() == LegacyGameView::exit_confirm);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{350}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(rt.view() == LegacyGameView::world);

    // 4. Fade-to-black & fade-from-black & camera_pan MUST be noop (never open exit_confirm).
    Access::begin_fade_effect(rt);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{400}) == SystemBackOutcome::noop);
    OL_CHECK(rt.view() == LegacyGameView::world);
    Access::begin_fade_from_black_effect(rt);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{420}) == SystemBackOutcome::noop);
    OL_CHECK(rt.view() == LegacyGameView::world);
    Access::clear_effects(rt);

    OL_CHECK(Access::enter_scene_at_walkable(rt, 70, openlegend::scene::SceneDirection::down).has_value());
    h.press_physical_b(t0 + std::chrono::milliseconds{450}, true, 1U);
    OL_CHECK(rt.view() == LegacyGameView::scene);
    Access::set_scene_camera_pan(rt, true);
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{460}) == SystemBackOutcome::noop);
    OL_CHECK(rt.view() == LegacyGameView::scene);
    Access::set_scene_camera_pan(rt, false);

    // 5. Holding physical B while pressing system_back MUST NOT clear physical B's state!
    // 5a. In game_menu
    Access::set_view(rt, LegacyGameView::game_menu);
    Access::set_menu_return_view(rt, LegacyGameView::world);
    Access::game_menu(rt).show_main();
    h.sync_state(t0 + std::chrono::milliseconds{500});
    h.kb.handle_host_key(HostKey::escape, true);
    static_cast<void>(h.pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{500}));
    OL_CHECK(h.pad.any_button_held());
    OL_CHECK(h.kb.down(legacy_key::escape));
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{520}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(rt.view() == LegacyGameView::world);
    OL_CHECK(h.pad.any_button_held());
    OL_CHECK(h.kb.down(legacy_key::escape));
    const auto rel = h.pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{540});
    OL_CHECK(rel.size() == 1U && rel[0].key == HostKey::escape && !rel[0].pressed);
    h.kb.handle_host_key(HostKey::escape, false);
    OL_CHECK(!h.pad.any_button_held());
    OL_CHECK(!h.kb.down(legacy_key::escape));

    // 5b. In awaiting_yes_no (game_menu quit_confirmation)
    Access::set_view(rt, LegacyGameView::game_menu);
    Access::set_menu_return_view(rt, LegacyGameView::world);
    Access::game_menu(rt).set_context(openlegend::ui::GameMenuContext::world);
    Access::game_menu(rt).show_main();
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::up));
    static_cast<void>(Access::game_menu(rt).handle_key(legacy_key::enter));
    h.sync_state(t0 + std::chrono::milliseconds{600});
    static_cast<void>(h.pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{650}));
    OL_CHECK(h.pad.any_button_held());
    OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{950}) == SystemBackOutcome::equivalent_to_b);
    OL_CHECK(Access::game_menu(rt).screen() == openlegend::ui::GameMenuScreen::system);
    OL_CHECK(h.pad.any_button_held());
    static_cast<void>(h.pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{980}));
    OL_CHECK(!h.pad.any_button_held());

    // 5c. In battle cursor escape phase (player_magic_selection)
    Access::set_view(rt, LegacyGameView::world);
    if (Access::start_battle(rt, 0)) {
        advance_battle_to_player_action(rt);
        auto* bs = Access::battle_session(rt);
        move_battle_action(*bs, openlegend::battle::BattlePlayerAction::attack);
        static_cast<void>(bs->handle_key(legacy_key::enter));
        finish_battle_cursor_present(rt);
        if (bs->phase() == openlegend::battle::BattleSessionPhase::player_magic_selection) {
            h.kb.handle_host_key(HostKey::escape, true);
            static_cast<void>(h.pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{1100}));
            OL_CHECK(h.kb.down(legacy_key::escape));
            OL_CHECK(h.pad.any_button_held());
            OL_CHECK(h.press_system_back(t0 + std::chrono::milliseconds{1120}) == SystemBackOutcome::equivalent_to_b);
            OL_CHECK(h.pending_system_back_battle_escape);
            static_cast<void>(rt.render());
            rt.finish_presented_tick(900U);
            h.sync_battle_states();
            OL_CHECK(!h.pending_system_back_battle_escape);
            OL_CHECK(h.kb.down(legacy_key::escape));
            OL_CHECK(h.pad.any_button_held());
            static_cast<void>(h.pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{1140}));
            h.kb.handle_host_key(HostKey::escape, false);
        }
    }

    std::filesystem::remove_all(save_root);
}

void test_name_text_input_single_call_sync_plan() {
    using openlegend::platform::sdl3::plan_name_text_input_sync;
    for (const bool enabled : {false, true}) {
        for (const bool force_reopen : {false, true}) {
            for (const bool force_hide : {false, true}) {
                for (const bool text_active : {false, true}) {
                    for (const bool screen_shown : {false, true}) {
                        const auto p = plan_name_text_input_sync(
                            enabled, force_reopen, force_hide, text_active, screen_shown);
                        // At most one effective show or hide per call, never both.
                        const int effective_shows =
                            (p.call_start_text_input ? 1 : 0) +
                            (p.android_fallback_show ? 1 : 0);
                        const int effective_hides =
                            (p.call_stop_text_input ? 1 : 0) +
                            (p.android_fallback_hide ? 1 : 0);
                        OL_CHECK(effective_shows <= 1);
                        OL_CHECK(effective_hides <= 1);
                        OL_CHECK(!(effective_shows > 0 && effective_hides > 0));
                        // Passive OS hide (force_hide=false) must emit ZERO hide calls even if SDL still reports active/shown.
                        if (!enabled && !force_hide) {
                            OL_CHECK(!p.call_stop_text_input && !p.android_fallback_hide &&
                                     !p.call_start_text_input && !p.call_android_reopen_notify &&
                                     !p.android_fallback_show);
                        }
                        // Explicit hide emits strictly 1 hide call if SDL still reports active or shown.
                        if (!enabled && force_hide) {
                            if (text_active) {
                                OL_CHECK(p.call_stop_text_input && !p.android_fallback_hide);
                            } else if (screen_shown) {
                                OL_CHECK(!p.call_stop_text_input && p.android_fallback_hide);
                            } else {
                                OL_CHECK(!p.call_stop_text_input && !p.android_fallback_hide);
                            }
                        }
                        // Non-forced enabled state must NEVER auto-reopen SDL text input (prevents double-flicker race).
                        if (enabled && !force_reopen) {
                            OL_CHECK(!p.call_start_text_input && !p.call_android_reopen_notify &&
                                     !p.android_fallback_show && !p.call_stop_text_input &&
                                     !p.android_fallback_hide);
                        }
                        // Explicit reopen emits strictly 1 show call (never both start_text_input and fallback_show).
                        if (enabled && force_reopen) {
                            OL_CHECK(p.call_android_reopen_notify);
                            OL_CHECK(effective_shows == 1);
                        }
                    }
                }
            }
        }
    }
}

void test_new_game_name_entry_and_attributes_flows(
    const std::filesystem::path& data_root) {
    using openlegend::input::GamepadSpecialAction;
    using openlegend::platform::sdl3::SystemBackOutcome;
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_new_game_back_flows";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);
    const auto t0 = std::chrono::steady_clock::time_point{std::chrono::seconds{90}};

    const auto advance_to_attributes = [](LegacyGameRuntime& rt) {
        for (int i = 0; i < 64 && rt.view() != LegacyGameView::attributes; ++i) {
            static_cast<void>(rt.render());
            rt.finish_presented_tick();
            rt.advance();
        }
    };
    const auto count_save_files = [&save_root]() {
        std::size_t count = 0U;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(save_root)) {
            if (entry.is_regular_file()) {
                ++count;
            }
        }
        return count;
    };
    const auto copy_pixels = [](LegacyGameRuntime& rt) {
        OL_CHECK(rt.render());
        const auto px = rt.framebuffer().pixels();
        return std::vector<std::uint8_t>{px.begin(), px.end()};
    };
    const auto region_differs = [](const std::vector<std::uint8_t>& a,
                                   const std::vector<std::uint8_t>& b,
                                   const int x0,
                                   const int y0,
                                   const int x1,
                                   const int y1) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const auto idx = static_cast<std::size_t>(y * 320 + x);
                if (a[idx] != b[idx]) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto handle_special = [](LegacyGameRuntime& rt,
                                   const std::vector<GamepadSpecialAction>& actions) {
        for (const auto action : actions) {
            switch (action) {
            case GamepadSpecialAction::open_name_keyboard:
                OL_CHECK(rt.request_name_text_input());
                break;
            case GamepadSpecialAction::dismiss_name_keyboard:
                OL_CHECK(rt.dismiss_name_text_input());
                break;
            case GamepadSpecialAction::backspace_or_cancel_name_entry:
                static_cast<void>(rt.handle_gamepad_name_entry_b());
                break;
            case GamepadSpecialAction::confirm_name_entry:
                static_cast<void>(rt.confirm_name_entry());
                break;
            case GamepadSpecialAction::return_to_name_entry:
                OL_CHECK(rt.return_to_name_entry_from_attributes());
                break;
            case GamepadSpecialAction::apply_baberuth_attributes:
                OL_CHECK(rt.apply_new_game_baberuth_cheat());
                break;
            default:
                break;
            }
        }
    };

    for (const bool swap_ab : {false, true}) {
        LegacyGameRuntime rt{
            data_root,
            save_root,
            12345U,
            openlegend::app::GameResolution{320, 200},
            NameInputMethod::modern};
        OL_CHECK(rt.valid());
        CoordinatorHarness h{rt, swap_ab};
        rt.set_gamepad_prompt_mode(true, swap_ab);
        const auto confirm_btn = h.pad.confirm_button();
        const auto cancel_btn = h.pad.cancel_button();
        auto now = t0;

        // 1. Entering modern name_entry MUST NOT auto-open keyboard.
        Access::load_new_game_snapshot(rt);
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        OL_CHECK(rt.name_entry_modern_active());
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.name_text_input_hidden());
        OL_CHECK(!rt.take_name_text_input_reopen_request());
        // Stray SHOWN callback while hidden MUST NOT flip wants_text_input back to true.
        rt.notify_name_text_input_shown();
        OL_CHECK(!rt.wants_text_input());

        // Hint visible when hidden (empty name), differs between ab/ba, untouched name box.
        const auto px_empty_hidden = copy_pixels(rt);
        rt.set_gamepad_prompt_mode(true, !swap_ab);
        const auto px_empty_other_swap = copy_pixels(rt);
        OL_CHECK(region_differs(px_empty_hidden, px_empty_other_swap, 80, 170, 240, 185));
        rt.set_gamepad_prompt_mode(true, swap_ab);

        // X, Y, and Start with empty name do nothing.
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(GamepadButton::west, true, false, now).empty());
        OL_CHECK(h.pad.take_special_actions().empty());
        static_cast<void>(h.pad.handle_button(GamepadButton::west, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(h.pad.handle_button(GamepadButton::north, true, false, now + std::chrono::milliseconds{20}).empty());
        OL_CHECK(h.pad.take_special_actions().empty());
        static_cast<void>(h.pad.handle_button(GamepadButton::north, false, false, now + std::chrono::milliseconds{30}));
        OL_CHECK(h.pad.handle_button(GamepadButton::start, true, false, now + std::chrono::milliseconds{40}).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(GamepadButton::start, false, false, now + std::chrono::milliseconds{50}));
        OL_CHECK(rt.view() == LegacyGameView::name_entry);

        // 2. A toggles keyboard open -> close -> open (never confirms), including closing while composing.
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(confirm_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(confirm_btn, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(rt.wants_text_input());
        OL_CHECK(rt.take_name_text_input_reopen_request());
        rt.notify_name_text_input_hidden(false);
        OL_CHECK(rt.wants_text_input());
        rt.notify_name_text_input_shown();
        const auto px_visible = copy_pixels(rt);
        OL_CHECK(region_differs(px_empty_hidden, px_visible, 80, 170, 240, 185));
        OL_CHECK(!region_differs(px_empty_hidden, px_visible, 113, 141, 162, 156));

        // 3. While keyboard visible: A dismisses keyboard (even while composing), sets single hide request, keeps name.
        rt.handle_text_editing(u8"comp");
        OL_CHECK(rt.name_entry_has_composition());
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(confirm_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(confirm_btn, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(!rt.name_entry_has_composition());
        OL_CHECK(rt.take_name_text_input_hide_request());
        OL_CHECK(!rt.take_name_text_input_hide_request());
        rt.notify_name_text_input_shown();
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.view() == LegacyGameView::name_entry);

        // 4. Reopen via A, type mixed CJK+ASCII name, verify Option 2 rules:
        //    B ALWAYS deletes last character even while modern_composition_active_,
        //    and Start confirms directly unless the name contains unfinished Zhuyin symbols.
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(confirm_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(confirm_btn, false, false, now + std::chrono::milliseconds{10}));
        rt.notify_name_text_input_shown();
        OL_CHECK(!rt.handle_text_input(u8"張A無"));
        OL_CHECK(rt.name_input_cursor_bytes() == 5U);
        rt.handle_text_editing(u8"comp");
        OL_CHECK(rt.name_entry_has_composition());
        // While composing is active, B still deletes full 2-byte CJK "無" (5->3), keyboard stays visible.
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        OL_CHECK(h.pad.handle_button(cancel_btn, true, true, now + std::chrono::milliseconds{10}).empty());
        OL_CHECK(h.pad.take_special_actions().empty());
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{20}));
        OL_CHECK(rt.name_input_cursor_bytes() == 3U);
        OL_CHECK(rt.name_utf8() == u8"張A");
        OL_CHECK(rt.wants_text_input());

        // Over 6-byte limit: handle_text_input() reports clamped=true for ASCII & mixed CJK+ASCII.
        OL_CHECK(!rt.handle_text_input(u8"B"));
        OL_CHECK(rt.name_input_cursor_bytes() == 4U);
        OL_CHECK(rt.name_utf8() == u8"張AB");
        OL_CHECK(rt.handle_text_input(u8"1!X"));
        OL_CHECK(rt.name_input_cursor_bytes() == 6U);
        OL_CHECK(rt.name_utf8() == u8"張AB1!");
        for (const auto& [expected_bytes, expected_utf8] : {
                 std::pair{std::size_t{5U}, std::u8string_view{u8"張AB1"}},
                 std::pair{std::size_t{4U}, std::u8string_view{u8"張AB"}},
                 std::pair{std::size_t{3U}, std::u8string_view{u8"張A"}},
             }) {
            now += std::chrono::milliseconds{100};
            h.sync_state(now);
            OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
            handle_special(rt, h.pad.take_special_actions());
            OL_CHECK(h.pad.handle_button(cancel_btn, true, true, now + std::chrono::milliseconds{10}).empty());
            OL_CHECK(h.pad.take_special_actions().empty());
            static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{20}));
            OL_CHECK(rt.name_input_cursor_bytes() == expected_bytes);
            OL_CHECK(rt.name_utf8() == expected_utf8);
            OL_CHECK(rt.wants_text_input());
        }
        // Delete 'A' then Chinese '張' (2 bytes), then verify over-limit ASCII ("abcdefg" -> "abcdef").
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{20}));
        OL_CHECK(rt.name_utf8() == u8"張");
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{20}));
        OL_CHECK(rt.name_entry_empty());
        OL_CHECK(rt.handle_text_input(u8"abcdefg"));
        OL_CHECK(rt.name_utf8() == u8"abcdef");
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        OL_CHECK(rt.name_utf8() == u8"abcde");
        OL_CHECK(!rt.handle_text_input(u8"z"));
        OL_CHECK(rt.name_utf8() == u8"abcdez");
        // Verify CJK over-limit clamping ("張無忌a" -> "張無忌", then B -> "張無").
        while (!rt.name_entry_empty()) {
            OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        }
        OL_CHECK(rt.handle_text_input(u8"張無忌a"));
        OL_CHECK(rt.name_utf8() == u8"張無忌");
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        OL_CHECK(rt.name_utf8() == u8"張無");
        // Unfinished Zhuyin symbols block Start until deleted.
        OL_CHECK(!rt.handle_text_input(u8"ㄅ"));
        OL_CHECK(rt.name_entry_contains_unfinished_zhuyin());
        OL_CHECK(!rt.confirm_name_entry());
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        OL_CHECK(!rt.name_entry_contains_unfinished_zhuyin());
        // Tone mark also blocks Start.
        OL_CHECK(!rt.handle_text_input(u8"ˊ"));
        OL_CHECK(rt.name_entry_contains_unfinished_zhuyin());
        OL_CHECK(!rt.confirm_name_entry());
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        // Clear and test English "ab12" with active modern_composition confirmed directly by Start.
        while (!rt.name_entry_empty()) {
            OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        }
        OL_CHECK(!rt.handle_text_input(u8"ab12"));
        rt.handle_text_editing(u8"ab12");
        OL_CHECK(rt.name_entry_has_composition());
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(GamepadButton::start, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(GamepadButton::start, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(Access::name_editor(rt)->accepted());
        OL_CHECK(rt.take_name_text_input_hide_request());
        advance_to_attributes(rt);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        OL_CHECK(rt.game_state().ranger()->roles[0].name == u8"ab12");
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::return_to_name_entry);
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        OL_CHECK(rt.name_utf8() == u8"ab12");
        OL_CHECK(!rt.wants_text_input());
        // Restore "張AB" for the downstream filled-hint check (return to title first so load_new_game_snapshot starts cleanly).
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::return_to_title);
        OL_CHECK(rt.view() == LegacyGameView::title);
        Access::load_new_game_snapshot(rt);
        h.sync_state(now);
        OL_CHECK(!rt.handle_text_input(u8"張AB"));
        OL_CHECK(rt.name_input_cursor_bytes() == 4U);

        // Dismiss via system down-triangle -> name preserved -> filled hint differs between ab/ba.
        rt.notify_name_text_input_hidden(false);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.name_input_cursor_bytes() == 4U);
        const auto px_filled_ab = copy_pixels(rt);
        rt.set_gamepad_prompt_mode(true, !swap_ab);
        const auto px_filled_other = copy_pixels(rt);
        OL_CHECK(region_differs(px_filled_ab, px_filled_other, 28, 170, 292, 185));
        rt.set_gamepad_prompt_mode(true, swap_ab);

        // Hardware Back while keyboard hidden returns to Title EVEN WHEN name is non-empty!
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::return_to_title);
        OL_CHECK(rt.view() == LegacyGameView::title);
        OL_CHECK(count_save_files() == 0U);

        // Empty-name protection with keyboard open:
        // Type "AB" -> B deletes 'B' -> B deletes 'A' (stays on name_entry, keyboard stays open!)
        // -> empty + keyboard open + B dismisses keyboard ONLY (stays on name_entry, long-press repeat
        // does NOT cascade to title!) -> fresh release + B (empty + keyboard hidden) returns to title.
        Access::load_new_game_snapshot(rt);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.name_entry_empty());
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(confirm_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(confirm_btn, false, false, now + std::chrono::milliseconds{10}));
        rt.notify_name_text_input_shown();
        OL_CHECK(!rt.handle_text_input(u8"AB"));
        for (const auto expected : {std::size_t{1U}, std::size_t{0U}}) {
            now += std::chrono::milliseconds{100};
            h.sync_state(now);
            OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
            handle_special(rt, h.pad.take_special_actions());
            OL_CHECK(h.pad.handle_button(cancel_btn, true, true, now + std::chrono::milliseconds{10}).empty());
            OL_CHECK(h.pad.take_special_actions().empty());
            static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{20}));
            OL_CHECK(rt.view() == LegacyGameView::name_entry);
            OL_CHECK(rt.name_input_cursor_bytes() == expected);
            OL_CHECK(rt.wants_text_input());
        }
        // First B on empty name with keyboard open -> dismisses keyboard ONLY.
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        const auto sp_dismiss = h.pad.take_special_actions();
        OL_CHECK(sp_dismiss.size() == 1U && sp_dismiss[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::dismissed_keyboard);
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.take_name_text_input_hide_request());
        OL_CHECK(!rt.take_name_text_input_hide_request());
        // Long-press repeat MUST NOT return to title.
        h.sync_state(now + std::chrono::milliseconds{10});
        OL_CHECK(h.pad.handle_button(cancel_btn, true, true, now + std::chrono::milliseconds{20}).empty());
        OL_CHECK(h.pad.take_special_actions().empty());
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{30}));
        // Second fresh B on empty name with keyboard hidden -> returns to title.
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        const auto sp_return = h.pad.take_special_actions();
        OL_CHECK(sp_return.size() == 1U && sp_return[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::returned_to_title);
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(rt.view() == LegacyGameView::title);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(count_save_files() == 0U);

        // Legacy desktop mode (via F12 toggle): B cancels Zhuyin/candidates without erasing committed name.
        Access::load_new_game_snapshot(rt);
        OL_CHECK(!rt.handle_text_input(u8"A"));
        rt.toggle_name_input_method();
        OL_CHECK(rt.name_input_method() == NameInputMethod::legacy);
        static_cast<void>(rt.handle_key('R', false, false));
        static_cast<void>(rt.handle_key('U', false, false));
        OL_CHECK(Access::name_editor(rt)->initial() != 0);
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::cancelled_legacy_composition);
        OL_CHECK(Access::name_editor(rt)->initial() == 0);
        OL_CHECK(rt.name_utf8() == u8"A");
        // Candidate list cancellation: R + U + P + Space -> candidates non-empty.
        static_cast<void>(rt.handle_key('R', false, false));
        static_cast<void>(rt.handle_key('U', false, false));
        static_cast<void>(rt.handle_key('P', false, false));
        static_cast<void>(rt.handle_key(0x20U, false, false));
        OL_CHECK(!Access::name_editor(rt)->candidates().empty());
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::cancelled_legacy_composition);
        OL_CHECK(Access::name_editor(rt)->candidates().empty());
        OL_CHECK(rt.name_utf8() == u8"A");
        // No composition left -> B erases 'A', next B returns to title.
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::erased_character);
        OL_CHECK(rt.name_entry_empty());
        OL_CHECK(rt.handle_gamepad_name_entry_b() == openlegend::app::NameEntryBResult::returned_to_title);
        OL_CHECK(rt.view() == LegacyGameView::title);

        // Re-enter new game -> empty, no auto-open -> open via A -> type -> confirm via Start while keyboard visible!
        Access::load_new_game_snapshot(rt);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(rt.name_entry_empty());
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(confirm_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(confirm_btn, false, false, now + std::chrono::milliseconds{10}));
        rt.notify_name_text_input_shown();
        OL_CHECK(!rt.handle_text_input(u8"AB"));
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(GamepadButton::start, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        OL_CHECK(rt.take_name_text_input_hide_request());
        OL_CHECK(!rt.wants_text_input());
        // Keep Start held across transition into attributes!
        advance_to_attributes(rt);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        now += std::chrono::milliseconds{100};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(GamepadButton::start, true, true, now + std::chrono::milliseconds{400}).empty());
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        static_cast<void>(h.pad.handle_button(GamepadButton::start, false, false, now + std::chrono::milliseconds{420}));

        // 5. On attributes: X applies BABERUTH; Y rerolls once; B returns to name_entry WITHOUT rerolling or auto-opening keyboard.
        OL_CHECK(rt.apply_new_game_baberuth_cheat());
        OL_CHECK(Access::attribute_controller(rt)->cheat_active());
        const auto y_reroll = h.pad.handle_button(GamepadButton::north, true, false, now + std::chrono::milliseconds{450});
        OL_CHECK(y_reroll.size() == 2U && y_reroll[0].key == HostKey::n);
        static_cast<void>(rt.handle_key(static_cast<std::uint8_t>('N'), false, false));
        OL_CHECK(!Access::attribute_controller(rt)->cheat_active());
        static_cast<void>(h.pad.handle_button(GamepadButton::north, false, false, now + std::chrono::milliseconds{470}));

        // Re-apply BABERUTH + partial keyboard history, then return via B -> MUST release B before deleting!
        OL_CHECK(rt.apply_new_game_baberuth_cheat());
        for (const char ch : std::string_view{"BABERUT"}) {
            static_cast<void>(rt.handle_key(static_cast<std::uint8_t>(ch), false, false));
        }
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now + std::chrono::milliseconds{500}).empty());
        handle_special(rt, h.pad.take_special_actions());
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        h.sync_state(now + std::chrono::milliseconds{505});
        OL_CHECK(h.pad.handle_button(cancel_btn, true, true, now + std::chrono::milliseconds{510}).empty());
        OL_CHECK(h.pad.take_special_actions().empty());
        OL_CHECK(rt.name_input_cursor_bytes() == 2U);
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{520}));
        OL_CHECK(Access::attribute_controller(rt) == nullptr);
        OL_CHECK(!Access::name_editor(rt)->accepted());
        OL_CHECK(rt.name_input_cursor_bytes() == 2U);
        OL_CHECK(!rt.wants_text_input());
        OL_CHECK(!rt.take_name_text_input_reopen_request());

        // Edit name (B deletes 'B' + 'C') and re-confirm via Start (keyboard hidden) -> fresh roll, no leftover cheat.
        now += std::chrono::milliseconds{550};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(cancel_btn, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(cancel_btn, false, false, now + std::chrono::milliseconds{10}));
        OL_CHECK(rt.name_utf8() == u8"A");
        OL_CHECK(!rt.handle_text_input(u8"C"));
        now += std::chrono::milliseconds{600};
        h.sync_state(now);
        OL_CHECK(h.pad.handle_button(GamepadButton::start, true, false, now).empty());
        handle_special(rt, h.pad.take_special_actions());
        static_cast<void>(h.pad.handle_button(GamepadButton::start, false, false, now + std::chrono::milliseconds{10}));
        advance_to_attributes(rt);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        OL_CHECK(!Access::attribute_controller(rt)->cheat_active());
        OL_CHECK(rt.game_state().ranger()->roles[0].name == u8"AC");
        static_cast<void>(rt.handle_key(static_cast<std::uint8_t>('H'), false, false));
        OL_CHECK(!Access::attribute_controller(rt)->cheat_active());

        // 6. Consecutive Back steps 1 layer per press (attributes -> name_entry -> title -> exit_confirm).
        now += std::chrono::milliseconds{100};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::return_to_name_entry);
        OL_CHECK(rt.view() == LegacyGameView::name_entry);
        OL_CHECK(!rt.wants_text_input());
        now += std::chrono::milliseconds{50};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::return_to_title);
        OL_CHECK(rt.view() == LegacyGameView::title);
        now += std::chrono::milliseconds{50};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::open_exit_confirm);
        OL_CHECK(rt.view() == LegacyGameView::exit_confirm);
        now += std::chrono::milliseconds{50};
        OL_CHECK(h.press_system_back(now) == SystemBackOutcome::equivalent_to_b);
        OL_CHECK(rt.view() == LegacyGameView::title);

        // 7. Physical/soft keyboard Enter confirms; post-accept wait & fade block all keys.
        Access::load_new_game_snapshot(rt);
        OL_CHECK(rt.request_name_text_input());
        OL_CHECK(!rt.handle_text_input(u8"A"));
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        OL_CHECK(rt.take_name_text_input_hide_request());
        advance_to_attributes(rt);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        // Keyboard 'Y' accepts immediately.
        static_cast<void>(rt.handle_key(static_cast<std::uint8_t>('Y'), false, false));
        OL_CHECK(Access::pending_new_game_wait_present(rt));
        OL_CHECK(h.press_system_back(now + std::chrono::milliseconds{100}) == SystemBackOutcome::noop);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        static_cast<void>(rt.render());
        rt.finish_presented_tick();
        rt.advance();
        OL_CHECK(Access::pending_new_game_scene_start(rt));
        OL_CHECK(h.press_system_back(now + std::chrono::milliseconds{150}) == SystemBackOutcome::noop);
        OL_CHECK(rt.view() == LegacyGameView::attributes);
    }

    std::filesystem::remove_all(save_root);
}

void test_new_game_prompt_rendering_and_screenshots(
    const std::filesystem::path& data_root) {
    namespace gs = openlegend::text::game_strings;
    for (const auto s : {
             gs::kNameEmptyHintAb,
             gs::kNameEmptyHintBa,
             gs::kNameFilledHintAb,
             gs::kNameFilledHintBa,
             gs::kAttributeQuestionGamepad,
             gs::kAttributeHintAb,
             gs::kAttributeHintBa,
         }) {
        OL_CHECK(openlegend::text::encode_big5(s).has_value());
    }

    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_new_game_prompt_render";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);
    const auto out_dir =
        std::filesystem::temp_directory_path() / "openlegend_new_game_prompt_screenshots";
    std::filesystem::remove_all(out_dir);
    std::filesystem::create_directories(out_dir);

    for (const auto& [w, h, scale, tag] : {
             std::tuple{320, 200, 1, "320x200"},
             std::tuple{426, 320, 3, "426x320"},
             std::tuple{640, 480, 2, "640x480"},
             std::tuple{640, 360, 2, "640x360"},
         }) {
        LegacyGameRuntime rt{
            data_root,
            save_root,
            12345U,
            openlegend::app::GameResolution{w, h},
            NameInputMethod::modern};
        OL_CHECK(rt.valid());
        openlegend::render::RgbaFramebuffer empty_overlay;
        OL_CHECK(empty_overlay.set_dimensions(w, h, 1));

        Access::load_new_game_snapshot(rt);
        rt.set_gamepad_prompt_mode(true, false);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"name_entry_empty_ab_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        rt.set_gamepad_prompt_mode(true, true);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"name_entry_empty_ba_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        OL_CHECK(!rt.handle_text_input(u8"張無忌"));
        rt.set_gamepad_prompt_mode(true, false);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"name_entry_filled_ab_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        rt.set_gamepad_prompt_mode(true, true);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"name_entry_filled_ba_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        for (int i = 0; i < 64 && rt.view() != LegacyGameView::attributes; ++i) {
            static_cast<void>(rt.render());
            rt.finish_presented_tick();
            rt.advance();
        }
        OL_CHECK(rt.view() == LegacyGameView::attributes);
        rt.set_gamepad_prompt_mode(true, false);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"attributes_ab_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        rt.set_gamepad_prompt_mode(true, true);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"attributes_ba_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);

        OL_CHECK(rt.apply_new_game_baberuth_cheat());
        rt.set_gamepad_prompt_mode(true, false);
        OL_CHECK(rt.render());
        write_composited_ppm(
            out_dir / (std::string{"attributes_baberuth_ab_"} + tag + ".ppm"),
            rt.framebuffer(),
            empty_overlay,
            scale);
    }

    std::filesystem::remove_all(save_root);
}

}  // namespace

int main() {
    test_sdl_poll_event_sentinel_does_not_loop();
    test_name_text_input_single_call_sync_plan();
    test_gamepad_exit_confirm_mode();
    const auto data_root = openlegend::test::game_data_root();
    test_runtime_system_back_flows_and_guards(data_root);
    test_new_game_name_entry_and_attributes_flows(data_root);
    test_new_game_prompt_rendering_and_screenshots(data_root);
    test_system_back_matches_b_on_all_screens(data_root);
    test_system_back_special_cases_and_held_b(data_root);
    test_exit_confirm_rendering_and_screenshots(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
