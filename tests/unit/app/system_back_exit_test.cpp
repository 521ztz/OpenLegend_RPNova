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
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "openlegend/world/world_map.hpp"
#include "sdl_poll_event_filter.hpp"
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

    static void set_scene_question_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_question_presented_ = value;
    }

    static void set_death_menu_active(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_death_menu_active_ = value;
    }

    static bool start_battle(LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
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

    // 4. Forbidden states return false and do NOT defer.
    Access::begin_fade_effect(runtime);
    OL_CHECK(!runtime.handle_system_back());
    Access::clear_effects(runtime);

    runtime.toggle_world_minimap();
    OL_CHECK(!runtime.handle_system_back());
    runtime.toggle_world_minimap();

    Access::set_scene_scripted_motion(runtime, true);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_scene_scripted_motion(runtime, false);

    auto dlg = Access::make_script_session(runtime, 0, 2, false);
    if (dlg != nullptr) {
        Access::set_scene_session(runtime, std::move(dlg));
        Access::set_view(runtime, LegacyGameView::scene);
        OL_CHECK(!runtime.handle_system_back());
    }
    auto q = Access::make_script_session(runtime, 0, 931, true);
    if (q != nullptr) {
        Access::set_scene_session(runtime, std::move(q));
        Access::set_scene_question_presented(runtime, true);
        OL_CHECK(!runtime.handle_system_back());
        Access::set_scene_question_presented(runtime, false);
    }
    Access::set_death_menu_active(runtime, true);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_death_menu_active(runtime, false);

    Access::set_view(runtime, LegacyGameView::settings);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_view(runtime, LegacyGameView::cheat_menu);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_view(runtime, LegacyGameView::game_menu);
    Access::game_menu(runtime).show_main();
    OL_CHECK(!runtime.handle_system_back());
    Access::set_view(runtime, LegacyGameView::name_entry);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_view(runtime, LegacyGameView::attributes);
    OL_CHECK(!runtime.handle_system_back());
    Access::set_view(runtime, LegacyGameView::error);
    OL_CHECK(!runtime.handle_system_back());

    Access::set_view(runtime, LegacyGameView::title);
    auto& tm = Access::title_menu(runtime);
    tm.reset_to_main();
    static_cast<void>(tm.handle_key(legacy_key::down));
    static_cast<void>(tm.handle_key(legacy_key::enter));
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::load_slots);
    OL_CHECK(!runtime.handle_system_back());
    tm.reset_to_main();

    if (Access::start_battle(runtime, 0)) {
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
        "/Users/macminim4/.gemini/antigravity/brain/4404aa2c-ae78-45c7-85f1-834405ac20b2/scratch/exit-confirm-screenshots";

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

}  // namespace

int main() {
    test_sdl_poll_event_sentinel_does_not_loop();
    test_gamepad_exit_confirm_mode();
    const auto data_root = openlegend::test::game_data_root();
    test_runtime_system_back_flows_and_guards(data_root);
    test_exit_confirm_rendering_and_screenshots(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
