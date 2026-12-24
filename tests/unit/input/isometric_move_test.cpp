#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/diagnostics/log.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "openlegend/world/world_map.hpp"
#include "test_support.hpp"
#include "../../../src/app/world_minimap.hpp"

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

    static bool start_scene(LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        return runtime.start_scene(scene_id, LegacyGameView::title);
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::TitleMenuController& title_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_;
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static LegacyGameView menu_return_view(const LegacyGameRuntime& runtime) noexcept {
        return runtime.menu_return_view_;
    }

    static void set_world_minimap_zoom(
        LegacyGameRuntime& runtime, const double zoom) noexcept {
        if (runtime.world_minimap_ != nullptr) {
            runtime.world_minimap_->set_zoom(zoom);
        }
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.view_ = view;
    }

    static void set_game_menu_items_presented(
        LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.game_menu_items_presented_ = presented;
    }

    static void set_scene_effect_none(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
        runtime.world_scene_transition_pending_ = false;
        runtime.load_transition_phase_ = LegacyGameRuntime::LoadTransitionPhase::none;
    }

    static std::optional<std::pair<int, int>> find_adjacent_scene_tile(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const scene::SceneStepProbe desired_probe,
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
        for (int y = 1; y < scene::kSceneExtent - 1; ++y) {
            for (int x = 1; x < scene::kSceneExtent - 1; ++x) {
                const auto tile = static_cast<std::size_t>(y) * kExtent +
                    static_cast<std::size_t>(x);
                const auto b = snapshot->scene_value(
                    static_cast<std::size_t>(scene_id),
                    model::SceneLayer::building,
                    tile).value_or(0);
                const auto ev = snapshot->scene_value(
                    static_cast<std::size_t>(scene_id),
                    model::SceneLayer::event_index,
                    tile).value_or(-1);
                if (b != 0 || ev >= 0) {
                    continue;
                }
                const int tx = x + dx;
                const int ty = y + dy;
                const auto target_tile = static_cast<std::size_t>(ty) * kExtent +
                    static_cast<std::size_t>(tx);
                const auto tev = snapshot->scene_value(
                    static_cast<std::size_t>(scene_id),
                    model::SceneLayer::event_index,
                    target_tile).value_or(-1);
                const auto tb = snapshot->scene_value(
                    static_cast<std::size_t>(scene_id),
                    model::SceneLayer::building,
                    target_tile).value_or(0);
                if (desired_probe == scene::SceneStepProbe::blocked_object && tev < 0) {
                    continue;
                }
                if (desired_probe == scene::SceneStepProbe::blocked_wall &&
                    (tb == 0 || tev >= 0)) {
                    continue;
                }
                if (desired_probe == scene::SceneStepProbe::walkable &&
                    (tb != 0 || tev >= 0)) {
                    continue;
                }
                if (!runtime.start_scene(
                        scene_id,
                        LegacyGameView::title,
                        scene::SceneEntryOverride{
                            static_cast<std::int16_t>(x),
                            static_cast<std::int16_t>(y),
                            dir,
                            -1,
                            -1})) {
                    return std::nullopt;
                }
                if (runtime.scene_session_ != nullptr) {
                    for (int tries = 0; tries < 8 &&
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
                if (runtime.scene_session_ != nullptr &&
                    runtime.scene_session_->pending().kind == scene::SceneStepKind::stay &&
                    runtime.scene_session_->probe_step(dir) == desired_probe) {
                    return std::pair<int, int>{x, y};
                }
            }
        }
        return std::nullopt;
    }
};

}  // namespace openlegend::app

namespace {

using namespace openlegend::input;
using openlegend::compat::GamepadButton;
using openlegend::compat::HostKey;

struct StickVec {
    float x;
    float y;
};

StickVec polar(const float radius, const float degrees) {
    const float rad = degrees * (std::numbers::pi_v<float> / 180.0f);
    return {radius * std::cos(rad), radius * std::sin(rad)};
}

void test_deadzone_and_radial_hysteresis() {
    IsometricMoveController ctrl;
    OL_CHECK(ctrl.update_stick(0.20f, 0.0f) == ScreenSector::none);
    OL_CHECK(ctrl.update_stick(0.26f, 0.0f) == ScreenSector::east);
    OL_CHECK(ctrl.update_stick(0.21f, 0.0f) == ScreenSector::east);
    OL_CHECK(ctrl.update_stick(0.18f, 0.0f) == ScreenSector::none);
}

void test_eight_sectors_and_angular_hysteresis() {
    IsometricMoveController ctrl;
    const std::pair<float, ScreenSector> cases[] = {
        {0.0f, ScreenSector::east},
        {45.0f, ScreenSector::south_east},
        {90.0f, ScreenSector::south},
        {135.0f, ScreenSector::south_west},
        {180.0f, ScreenSector::west},
        {-135.0f, ScreenSector::north_west},
        {-90.0f, ScreenSector::north},
        {-45.0f, ScreenSector::north_east},
    };
    for (const auto& [deg, expected] : cases) {
        ctrl.reset();
        const auto v = polar(1.0f, deg);
        OL_CHECK(ctrl.update_stick(v.x, v.y) == expected);
    }

    // Angular hysteresis check (22.5 + 6 = 28.5 deg band around east=0 deg).
    ctrl.reset();
    auto v = polar(1.0f, 0.0f);
    OL_CHECK(ctrl.update_stick(v.x, v.y) == ScreenSector::east);
    v = polar(1.0f, 25.0f);
    OL_CHECK(ctrl.update_stick(v.x, v.y) == ScreenSector::east);
    v = polar(1.0f, 30.0f);
    OL_CHECK(ctrl.update_stick(v.x, v.y) == ScreenSector::south_east);
    v = polar(1.0f, 20.0f);
    OL_CHECK(ctrl.update_stick(v.x, v.y) == ScreenSector::south_east);
    v = polar(1.0f, 15.0f);
    OL_CHECK(ctrl.update_stick(v.x, v.y) == ScreenSector::east);
}

void test_cardinal_alternations() {
    IsometricMoveController ctrl;
    auto all_walkable = [](GridDirection) { return MoveProbeResult::walkable; };

    const struct Case {
        float deg;
        GridDirection first;
        GridDirection second;
    } cases[] = {
        {0.0f, GridDirection::up, GridDirection::right},
        {-90.0f, GridDirection::up, GridDirection::left},
        {90.0f, GridDirection::right, GridDirection::down},
        {180.0f, GridDirection::down, GridDirection::left},
    };
    for (const auto& c : cases) {
        ctrl.reset();
        const auto v = polar(1.0f, c.deg);
        static_cast<void>(ctrl.update_stick(v.x, v.y));
        OL_CHECK((ctrl.resolve_step(all_walkable) == MoveDecision{MoveAction::step, c.first, false}));
        OL_CHECK((ctrl.resolve_step(all_walkable) == MoveDecision{MoveAction::step, c.second, false}));
        OL_CHECK((ctrl.resolve_step(all_walkable) == MoveDecision{MoveAction::step, c.first, false}));
        OL_CHECK((ctrl.resolve_step(all_walkable) == MoveDecision{MoveAction::step, c.second, false}));
    }
}

void test_diagonal_strict_stop() {
    IsometricMoveController ctrl;
    const struct Case {
        float deg;
        GridDirection expected;
    } cases[] = {
        {-45.0f, GridDirection::up},
        {45.0f, GridDirection::right},
        {135.0f, GridDirection::down},
        {-135.0f, GridDirection::left},
    };
    for (const auto& c : cases) {
        ctrl.reset();
        const auto v = polar(1.0f, c.deg);
        static_cast<void>(ctrl.update_stick(v.x, v.y));
        const auto step_ok = ctrl.resolve_step(
            [](GridDirection) { return MoveProbeResult::walkable; });
        OL_CHECK((step_ok == MoveDecision{MoveAction::step, c.expected, false}));

        // Blocked on target diagonal even though adjacent axes are walkable.
        const auto blocked = ctrl.resolve_step([&](GridDirection d) {
            return d == c.expected ? MoveProbeResult::blocked_wall
                                   : MoveProbeResult::walkable;
        });
        OL_CHECK((blocked == MoveDecision{MoveAction::face_only, c.expected, false}));
    }
}

void test_wall_slide_and_corner_recovery() {
    IsometricMoveController ctrl;
    const auto v = polar(1.0f, 0.0f);  // east: {up, right}
    static_cast<void>(ctrl.update_stick(v.x, v.y));

    auto wall_up = [](GridDirection d) {
        return d == GridDirection::up ? MoveProbeResult::blocked_wall
                                      : MoveProbeResult::walkable;
    };
    OL_CHECK((ctrl.resolve_step(wall_up) == MoveDecision{MoveAction::step, GridDirection::right, true}));
    OL_CHECK((ctrl.resolve_step(wall_up) == MoveDecision{MoveAction::step, GridDirection::right, true}));

    // Past corner: primary=up is walkable again -> retries primary first and resumes alternation.
    auto all_ok = [](GridDirection) { return MoveProbeResult::walkable; };
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::up, false}));
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::right, false}));
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::up, false}));
}

void test_object_stop_both_blocked_and_slide_disabled() {
    IsometricMoveController ctrl;
    const auto v = polar(1.0f, 0.0f);  // east: {up, right}
    static_cast<void>(ctrl.update_stick(v.x, v.y));

    auto npc_primary = [](GridDirection d) {
        return d == GridDirection::up ? MoveProbeResult::blocked_object
                                      : MoveProbeResult::walkable;
    };
    OL_CHECK((ctrl.resolve_step(npc_primary) == MoveDecision{MoveAction::face_only, GridDirection::up, false}));
    OL_CHECK((ctrl.resolve_step(npc_primary) == MoveDecision{MoveAction::face_only, GridDirection::up, false}));

    // Primary blocked by wall, secondary blocked by object -> stops and faces secondary.
    OL_CHECK((ctrl.resolve_step([](GridDirection d) {
        return d == GridDirection::up ? MoveProbeResult::blocked_wall
                                      : MoveProbeResult::blocked_object;
    }) == MoveDecision{MoveAction::face_only, GridDirection::right, false}));

    // Both axes blocked by wall -> stops and faces primary.
    OL_CHECK((ctrl.resolve_step([](GridDirection) {
        return MoveProbeResult::blocked_wall;
    }) == MoveDecision{MoveAction::face_only, GridDirection::up, false}));

    // Wall slide disabled -> stops strictly on wall even when secondary is walkable.
    ctrl.set_wall_slide_enabled(false);
    OL_CHECK((ctrl.resolve_step([](GridDirection d) {
        return d == GridDirection::up ? MoveProbeResult::blocked_wall
                                      : MoveProbeResult::walkable;
    }) == MoveDecision{MoveAction::face_only, GridDirection::up, false}));
}

void test_menu_stick_minimap_pan_and_dpad_8way() {
    IsometricMoveController ctrl;

    OL_CHECK(!ctrl.update_menu_stick(0.20f, 0.0f).has_value());
    auto v = polar(1.0f, 0.0f);
    OL_CHECK(ctrl.update_menu_stick(v.x, v.y) == GridDirection::right);
    v = polar(1.0f, 50.0f);
    OL_CHECK(ctrl.update_menu_stick(v.x, v.y) == GridDirection::right);
    v = polar(1.0f, 60.0f);
    OL_CHECK(ctrl.update_menu_stick(v.x, v.y) == GridDirection::down);
    v = polar(1.0f, -90.0f);
    OL_CHECK(ctrl.update_menu_stick(v.x, v.y) == GridDirection::up);
    v = polar(1.0f, 180.0f);
    OL_CHECK(ctrl.update_menu_stick(v.x, v.y) == GridDirection::left);
    OL_CHECK(!ctrl.update_menu_stick(0.10f, 0.0f).has_value());

    OL_CHECK((ctrl.minimap_pan(0.10f, 0.0f) == MinimapPanState{}));
    v = polar(1.0f, 45.0f);
    OL_CHECK((ctrl.minimap_pan(v.x, v.y) == MinimapPanState{false, false, true, true}));
    v = polar(1.0f, -135.0f);
    OL_CHECK((ctrl.minimap_pan(v.x, v.y) == MinimapPanState{true, true, false, false}));

    ctrl.reset();
    OL_CHECK(ctrl.update_dpad_8way(false, true, false, false) == ScreenSector::east);
    auto all_ok = [](GridDirection) { return MoveProbeResult::walkable; };
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::up, false}));
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::right, false}));
    OL_CHECK(ctrl.update_dpad_8way(false, true, true, false) == ScreenSector::north_east);
    OL_CHECK((ctrl.resolve_step(all_ok) == MoveDecision{MoveAction::step, GridDirection::up, false}));
    OL_CHECK(ctrl.update_dpad_8way(false, false, false, false) == ScreenSector::none);
}

void test_gamepad_buttons_paging_select_start_and_swap() {
    using TimePoint = std::chrono::steady_clock::time_point;
    const auto t0 = TimePoint{};
    GamepadYesNoController ctrl;

    // L1/R1 suppressed when neither paging nor minimap is active.
    OL_CHECK(ctrl.handle_button(GamepadButton::left_shoulder, true, false, t0).empty());
    OL_CHECK(ctrl.handle_button(GamepadButton::right_shoulder, true, false, t0).empty());
    static_cast<void>(ctrl.handle_button(GamepadButton::left_shoulder, false, false, t0));
    static_cast<void>(ctrl.handle_button(GamepadButton::right_shoulder, false, false, t0));

    // L1/R1 emit PageUp/PageDown when paging is active.
    ctrl.set_paging_active(true);
    auto a = ctrl.handle_button(GamepadButton::left_shoulder, true, false, t0);
    OL_CHECK(a.size() == 1U && a[0].key == HostKey::page_up && a[0].pressed);
    a = ctrl.handle_button(GamepadButton::right_shoulder, true, false, t0);
    OL_CHECK(a.size() == 1U && a[0].key == HostKey::page_down && a[0].pressed);
    static_cast<void>(ctrl.handle_button(GamepadButton::left_shoulder, false, false, t0));
    static_cast<void>(ctrl.handle_button(GamepadButton::right_shoulder, false, false, t0));

    // L1/R1 return no key event when minimap is open (per-frame button polling handles zoom).
    ctrl.set_minimap_open(true);
    a = ctrl.handle_button(GamepadButton::left_shoulder, true, false, t0);
    OL_CHECK(a.empty());
    a = ctrl.handle_button(GamepadButton::right_shoulder, true, false, t0);
    OL_CHECK(a.empty());
    static_cast<void>(ctrl.handle_button(GamepadButton::left_shoulder, false, false, t0));
    static_cast<void>(ctrl.handle_button(GamepadButton::right_shoulder, false, false, t0));
    ctrl.set_minimap_open(false);
    ctrl.set_paging_active(false);

    // X triggers toggle_status_items outside save list, HostKey::d on save list.
    ctrl.set_save_list_active(false);
    a = ctrl.handle_button(GamepadButton::west, true, false, t0);
    auto specials = ctrl.take_special_actions();
    OL_CHECK(a.empty() && specials.size() == 1U &&
        specials[0] == GamepadSpecialAction::toggle_status_items);
    static_cast<void>(ctrl.handle_button(GamepadButton::west, false, false, t0));

    ctrl.set_save_list_active(true);
    a = ctrl.handle_button(GamepadButton::west, true, false, t0);
    specials = ctrl.take_special_actions();
    OL_CHECK(a.size() == 2U && a[0].key == HostKey::d && specials.empty());
    static_cast<void>(ctrl.handle_button(GamepadButton::west, false, false, t0));
    ctrl.set_save_list_active(false);

    // Start short-press emits open_game_menu on release; long-press emits open_settings_menu.
    static_cast<void>(ctrl.handle_button(GamepadButton::start, true, false, t0));
    OL_CHECK(ctrl.take_special_actions().empty());
    static_cast<void>(ctrl.handle_button(
        GamepadButton::start, false, false, t0 + std::chrono::milliseconds{200}));
    specials = ctrl.take_special_actions();
    OL_CHECK(specials.size() == 1U &&
        specials[0] == GamepadSpecialAction::open_game_menu);

    static_cast<void>(ctrl.handle_button(
        GamepadButton::start, true, false, t0 + std::chrono::milliseconds{300}));
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{900}));
    specials = ctrl.take_special_actions();
    OL_CHECK(specials.size() == 1U &&
        specials[0] == GamepadSpecialAction::open_settings_menu);
    static_cast<void>(ctrl.handle_button(
        GamepadButton::start, false, false, t0 + std::chrono::milliseconds{950}));
    OL_CHECK(ctrl.take_special_actions().empty());

    // Select 600ms long-press timer.
    static_cast<void>(ctrl.handle_button(GamepadButton::back, true, false, t0));
    const auto rem = ctrl.time_until_hold_complete(t0 + std::chrono::milliseconds{200});
    OL_CHECK(rem.has_value() && *rem == std::chrono::milliseconds{400});
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{599}));
    OL_CHECK(ctrl.take_special_actions().empty());
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{600}));
    specials = ctrl.take_special_actions();
    OL_CHECK(specials.size() == 1U &&
        specials[0] == GamepadSpecialAction::open_cheat_menu);
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{1000}));
    OL_CHECK(ctrl.take_special_actions().empty());
    static_cast<void>(ctrl.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1100}));

    // Release at 400ms cancels Select hold.
    static_cast<void>(ctrl.handle_button(GamepadButton::back, true, false, t0));
    static_cast<void>(ctrl.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{400}));
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{1000}));
    OL_CHECK(ctrl.take_special_actions().empty());

    // Inside Y/N prompt, Start and Select are suppressed.
    ctrl.sync_prompt_mode(YesNoPromptMode::standard, t0);
    static_cast<void>(ctrl.handle_button(GamepadButton::start, true, false, t0 + std::chrono::milliseconds{400}));
    static_cast<void>(ctrl.handle_button(GamepadButton::back, true, false, t0 + std::chrono::milliseconds{400}));
    static_cast<void>(ctrl.poll_hold(t0 + std::chrono::milliseconds{1200}));
    OL_CHECK(ctrl.take_special_actions().empty());
    static_cast<void>(ctrl.handle_button(GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1300}));
    static_cast<void>(ctrl.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1300}));
    ctrl.sync_prompt_mode(YesNoPromptMode::none, t0 + std::chrono::milliseconds{1400});

    // A/B swap toggles confirm/cancel buttons.
    OL_CHECK(ctrl.confirm_button() == GamepadButton::south &&
        ctrl.cancel_button() == GamepadButton::east);
    ctrl.set_swap_ab(true);
    OL_CHECK(ctrl.confirm_button() == GamepadButton::east &&
        ctrl.cancel_button() == GamepadButton::south);
    a = ctrl.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{1500});
    OL_CHECK(a.size() == 1U && a[0].key == HostKey::enter);
    static_cast<void>(ctrl.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{1550}));
    a = ctrl.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{1600});
    OL_CHECK(a.size() == 1U && a[0].key == HostKey::escape);
}

void test_runtime_probes_quick_menu_and_paging() {
    const auto root = openlegend::test::game_data_root();
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_iso_move_test";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    openlegend::app::LegacyGameRuntime runtime{
        root, save_root, 12345U, openlegend::app::GameResolution{}};
    OL_CHECK(runtime.valid());
    if (!runtime.valid()) {
        std::filesystem::remove_all(save_root);
        return;
    }

    using Access = openlegend::app::LegacyGameRuntimeTestAccess;
    namespace scene = openlegend::scene;
    Access::load_new_game_snapshot(runtime);

    // Scene 70 (protagonist's home): verify walkable, blocked_wall, blocked_object probes.
    constexpr std::int16_t kHomeScene = 70;
    const auto walkable_pos = Access::find_adjacent_scene_tile(
        runtime, kHomeScene, scene::SceneStepProbe::walkable, scene::SceneDirection::down);
    OL_CHECK(walkable_pos.has_value());
    if (walkable_pos.has_value()) {
        OL_CHECK(runtime.probe_movement_step(GridDirection::down) == MoveProbeResult::walkable);
    }
    const auto wall_pos = Access::find_adjacent_scene_tile(
        runtime, kHomeScene, scene::SceneStepProbe::blocked_wall, scene::SceneDirection::up);
    OL_CHECK(wall_pos.has_value());
    if (wall_pos.has_value()) {
        OL_CHECK(runtime.probe_movement_step(GridDirection::up) == MoveProbeResult::blocked_wall);
    }
    const auto obj_pos = Access::find_adjacent_scene_tile(
        runtime, kHomeScene, scene::SceneStepProbe::blocked_object, scene::SceneDirection::up);
    OL_CHECK(obj_pos.has_value());
    if (obj_pos.has_value()) {
        OL_CHECK(runtime.probe_movement_step(GridDirection::up) == MoveProbeResult::blocked_object);
    }

    // Quick status/items toggle from world.
    OL_CHECK(Access::start_world(runtime));
    Access::set_scene_effect_none(runtime);
    OL_CHECK(runtime.gamepad_walking_context());
    OL_CHECK(!runtime.gamepad_paging_active());

    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(runtime.view() == openlegend::app::LegacyGameView::game_menu &&
        Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::status_panel);
    OL_CHECK(runtime.gamepad_paging_active());

    // L1/R1 (page_up / page_down) cycles status_panel pages 0 -> 1 -> 2 -> 0.
    OL_CHECK(Access::game_menu(runtime).status_page() == 0U);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 1U);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 2U);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_down, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 0U);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_up, false, false));
    OL_CHECK(Access::game_menu(runtime).status_page() == 2U);

    // Toggle status_panel -> items -> status_panel.
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::items);
    Access::set_game_menu_items_presented(runtime, true);
    OL_CHECK(runtime.gamepad_paging_active());
    OL_CHECK(runtime.toggle_quick_status_items());
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::status_panel);

    // Save slots paging via L1/R1.
    Access::set_view(runtime, openlegend::app::LegacyGameView::title);
    Access::title_menu(runtime) = openlegend::ui::TitleMenuController{};
    static_cast<void>(Access::title_menu(runtime).handle_key(openlegend::input::legacy_key::down));
    static_cast<void>(Access::title_menu(runtime).handle_key(openlegend::input::legacy_key::enter));
    OL_CHECK(Access::title_menu(runtime).screen() == openlegend::ui::TitleScreen::load_slots);
    OL_CHECK(runtime.gamepad_paging_active());
    OL_CHECK(!runtime.toggle_quick_status_items());
    const auto before_slot = Access::title_menu(runtime).slot_selection();
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_down, false, false));
    OL_CHECK(Access::title_menu(runtime).slot_selection() != before_slot);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::page_up, false, false));
    OL_CHECK(Access::title_menu(runtime).slot_selection() == before_slot);

    std::filesystem::remove_all(save_root);
}

void test_scene_quick_menu_x_to_b_and_return_paths() {
    namespace scene = openlegend::scene;
    using Access = openlegend::app::LegacyGameRuntimeTestAccess;
    using View = openlegend::app::LegacyGameView;
    using Screen = openlegend::ui::GameMenuScreen;

    struct Pipeline {
        openlegend::app::LegacyGameRuntime& game;
        GamepadYesNoController gamepad;
        LegacyKeyboard keyboard;
        std::chrono::steady_clock::time_point now{};

        void sync() {
            gamepad.set_save_list_active(game.save_list_active());
            gamepad.set_paging_active(game.gamepad_paging_active());
            gamepad.set_minimap_open(game.world_minimap_open());
            const auto mode = game.awaiting_delete_confirmation()
                ? YesNoPromptMode::delete_confirmation
                : game.awaiting_yes_no() ? YesNoPromptMode::standard : YesNoPromptMode::none;
            gamepad.sync_prompt_mode(mode, now);
        }

        void tick_frame() {
            game.set_scene_input_states(
                keyboard.down(legacy_key::enter) || keyboard.down(legacy_key::space) ||
                    keyboard.down(legacy_key::keypad_insert),
                keyboard.edge(legacy_key::escape),
                keyboard.edge(legacy_key::weather_toggle));
            game.advance();
            static_cast<void>(game.render());
            game.finish_presented_tick();
            switch (game.take_scene_input_reset_request()) {
            case scene::SceneInputReset::confirmation_group:
                keyboard.clear_confirmation_states();
                break;
            case scene::SceneInputReset::main_ui_edge:
                keyboard.consume_edge(legacy_key::escape);
                break;
            case scene::SceneInputReset::weather_disable_edge:
                keyboard.consume_edge(legacy_key::weather_toggle);
                break;
            case scene::SceneInputReset::none:
                break;
            }
            now += std::chrono::milliseconds{16};
            sync();
        }

        void press(const GamepadButton button) {
            sync();
            if (button == gamepad.cancel_button()) {
                openlegend::diagnostics::log_info(
                    "repro[1] gamepad B received view=" +
                    std::to_string(static_cast<int>(game.view())) +
                    " walking=" + (game.gamepad_walking_context() ? "true" : "false") +
                    " prompt_mode=" + std::to_string(static_cast<int>(gamepad.prompt_mode())));
            }
            const auto actions = gamepad.handle_button(button, true, false, now);
            for (const auto& action : actions) {
                if (action.pressed) {
                    keyboard.handle_host_key(action.key, true);
                    const auto translated = keyboard.last_key();
                    if (translated == legacy_key::escape) {
                        const bool defer_world = game.view() == View::world;
                        const bool defer_scene = game.scene_loop_uses_key_states();
                        openlegend::diagnostics::log_info(
                            "repro[2] translated=escape(27) view=" +
                            std::to_string(static_cast<int>(game.view())) +
                            " defer_world=" + (defer_world ? "true" : "false") +
                            " defer_scene=" + (defer_scene ? "true" : "false"));
                        if (!defer_world && !defer_scene && !game.battle_menu_uses_key_states()) {
                            const auto reset = game.handle_key(translated, false, false);
                            if (reset == openlegend::app::LegacyKeyStateReset::edge) {
                                keyboard.consume_edge(translated);
                            } else if (reset == openlegend::app::LegacyKeyStateReset::translated) {
                                keyboard.clear_state(translated);
                            } else {
                                keyboard.consume_edge(legacy_key::escape);
                            }
                        }
                    }
                    keyboard.clear_last_key();
                } else {
                    keyboard.handle_host_key(action.key, false);
                }
            }
            for (const auto special : gamepad.take_special_actions()) {
                if (special == GamepadSpecialAction::toggle_status_items) {
                    static_cast<void>(game.toggle_quick_status_items());
                }
            }
            static_cast<void>(gamepad.handle_button(button, false, false, now + std::chrono::milliseconds{10}));
            for (const auto& action : actions) {
                if (action.pressed) {
                    keyboard.handle_host_key(action.key, false);
                }
            }
            tick_frame();
        }

        void step_world_menu_via_b() {
            press(GamepadButton::east);
            // World menu defer handles escape inside handle_world_input.
            const bool consumed = game.handle_world_input(
                false, false, false, false, true);
            if (consumed) {
                keyboard.consume_edge(legacy_key::escape);
            }
            tick_frame();
        }
    };

    const auto root = openlegend::test::game_data_root();
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_p1_repro_test";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    const std::filesystem::path log_path = save_root / "p1-repro.log";
    static_cast<void>(openlegend::diagnostics::initialize_logging(
        log_path, openlegend::diagnostics::LogLevel::info));

    openlegend::app::LegacyGameRuntime runtime{
        root, save_root, 12345U, openlegend::app::GameResolution{}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);

    constexpr std::int16_t kHomeScene = 70;
    const auto pos = Access::find_adjacent_scene_tile(
        runtime, kHomeScene, scene::SceneStepProbe::walkable, scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    Access::set_scene_effect_none(runtime);

    Pipeline pipe{runtime};
    // 1. Scene X -> B
    openlegend::diagnostics::log_info("=== CASE 1: Scene X -> B ===");
    pipe.press(GamepadButton::west);
    OL_CHECK(runtime.view() == View::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == Screen::status_panel);
    pipe.press(GamepadButton::east);
    openlegend::diagnostics::log_info(
        "after 1st B: view=" + std::to_string(static_cast<int>(runtime.view())) +
        " screen=" + std::to_string(static_cast<int>(Access::game_menu(runtime).screen())));
    OL_CHECK(runtime.view() == View::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == scene::SceneStepKind::stay);
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        OL_CHECK(ss->scene_y() != before_y);
    }

    // 2. Scene X -> X (items) -> B
    openlegend::diagnostics::log_info("=== CASE 2: Scene X -> X -> B ===");
    pipe.press(GamepadButton::west);
    OL_CHECK(runtime.view() == View::game_menu &&
        Access::game_menu(runtime).screen() == Screen::status_panel);
    pipe.press(GamepadButton::west);
    OL_CHECK(runtime.view() == View::game_menu &&
        Access::game_menu(runtime).screen() == Screen::items);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == View::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == scene::SceneStepKind::stay);
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        if (ss->scene_y() == before_y) {
            static_cast<void>(runtime.handle_world_input(false, true, false, false, false));
            pipe.tick_frame();
        }
        OL_CHECK(ss->scene_y() != before_y);
    }

    // 3. World menu open/close first, then Scene X -> B
    openlegend::diagnostics::log_info("=== CASE 3: World menu -> Scene X -> B ===");
    OL_CHECK(Access::start_world(runtime));
    Access::set_scene_effect_none(runtime);
    OL_CHECK(runtime.view() == View::world);
    pipe.press(GamepadButton::west);
    OL_CHECK(runtime.view() == View::game_menu &&
        Access::game_menu(runtime).screen() == Screen::status_panel);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == View::world);
    OL_CHECK(Access::menu_return_view(runtime) == View::world);

    const auto pos3 = Access::find_adjacent_scene_tile(
        runtime, kHomeScene, scene::SceneStepProbe::walkable, scene::SceneDirection::down);
    OL_CHECK(pos3.has_value());
    Access::set_scene_effect_none(runtime);
    pipe.press(GamepadButton::west);
    OL_CHECK(runtime.view() == View::game_menu);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == View::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == scene::SceneStepKind::stay);
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        OL_CHECK(ss->scene_y() != before_y);
    }

    // 4. Scene B -> B and World X -> B unaffected
    openlegend::diagnostics::log_info("=== CASE 4: Scene B -> B ===");
    runtime.set_scene_input_states(false, true, false);
    runtime.advance();
    static_cast<void>(runtime.render());
    runtime.finish_presented_tick();
    OL_CHECK(runtime.view() == View::game_menu &&
        Access::game_menu(runtime).screen() == Screen::main);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == View::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == scene::SceneStepKind::stay);
    }

    openlegend::diagnostics::shutdown_logging();
    std::filesystem::remove_all(save_root);
}

void test_world_minimap_continuous_zoom() {
    using Access = openlegend::app::LegacyGameRuntimeTestAccess;
    const auto root = openlegend::test::game_data_root();
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_minimap_zoom_test";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    openlegend::app::LegacyGameRuntime runtime{
        root, save_root, 12345U, openlegend::app::GameResolution{}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    Access::set_scene_effect_none(runtime);

    runtime.toggle_world_minimap();
    OL_CHECK(runtime.world_minimap_open());

    const auto simulate_hold = [&](const bool zoom_in, const int fps, const double seconds) {
        const auto start = std::chrono::steady_clock::time_point{};
        const int frames = static_cast<int>(std::lround(seconds * fps));
        const auto step_ns = std::chrono::nanoseconds{1'000'000'000 / fps};
        for (int i = 0; i <= frames; ++i) {
            const auto t = start + step_ns * i;
            runtime.update_world_minimap_zoom(!zoom_in, zoom_in, t);
        }
        return start + step_ns * frames;
    };

    // 1. Short press (100ms, then release) -> single 5% step only.
    Access::set_world_minimap_zoom(runtime, 1000.0);
    const auto after_short = simulate_hold(true, 60, 0.10);
    OL_CHECK(std::fabs(runtime.world_minimap_zoom() - 1050.0) < 1e-6);
    runtime.update_world_minimap_zoom(false, false, after_short + std::chrono::milliseconds{16});
    runtime.update_world_minimap_zoom(false, false, after_short + std::chrono::milliseconds{500});
    OL_CHECK(std::fabs(runtime.world_minimap_zoom() - 1050.0) < 1e-6);

    // 2. Continuous hold for 2.0s sweeps min (1000) -> max (8000) and back max -> min.
    Access::set_world_minimap_zoom(runtime, 1000.0);
    const auto after_in = simulate_hold(true, 60, 2.0);
    OL_CHECK(std::fabs(runtime.world_minimap_zoom() - 8000.0) < 1e-6);
    runtime.update_world_minimap_zoom(false, false, after_in + std::chrono::milliseconds{16});
    const auto after_out = simulate_hold(false, 60, 2.0);
    OL_CHECK(std::fabs(runtime.world_minimap_zoom() - 1000.0) < 1e-6);

    // Releasing mid-hold stops zoom immediately.
    runtime.update_world_minimap_zoom(false, false, after_out + std::chrono::milliseconds{16});
    const auto mid_t = simulate_hold(true, 60, 0.8);
    const double mid_zoom = runtime.world_minimap_zoom();
    OL_CHECK(mid_zoom > 1050.0 && mid_zoom < 8000.0);
    runtime.update_world_minimap_zoom(false, false, mid_t + std::chrono::milliseconds{16});
    runtime.update_world_minimap_zoom(false, false, mid_t + std::chrono::milliseconds{500});
    OL_CHECK(std::fabs(runtime.world_minimap_zoom() - mid_zoom) < 1e-9);

    // 3. 60fps vs 120fps yield identical zoom speed at every intermediate checkpoint.
    for (const double checkpoint : {0.5, 1.0, 1.5}) {
        Access::set_world_minimap_zoom(runtime, 1000.0);
        runtime.update_world_minimap_zoom(false, false, std::chrono::steady_clock::time_point{});
        static_cast<void>(simulate_hold(true, 60, checkpoint));
        const double z60 = runtime.world_minimap_zoom();

        Access::set_world_minimap_zoom(runtime, 1000.0);
        runtime.update_world_minimap_zoom(false, false, std::chrono::steady_clock::time_point{});
        static_cast<void>(simulate_hold(true, 120, checkpoint));
        const double z120 = runtime.world_minimap_zoom();

        OL_CHECK(z60 > 1050.0 && z60 < 8000.0);
        OL_CHECK(std::fabs(z60 - z120) < 1e-6);
    }

    std::filesystem::remove_all(save_root);
}

}  // namespace

int main() {
    test_deadzone_and_radial_hysteresis();
    test_eight_sectors_and_angular_hysteresis();
    test_cardinal_alternations();
    test_diagonal_strict_stop();
    test_wall_slide_and_corner_recovery();
    test_object_stop_both_blocked_and_slide_disabled();
    test_menu_stick_minimap_pan_and_dpad_8way();
    test_gamepad_buttons_paging_select_start_and_swap();
    test_runtime_probes_quick_menu_and_paging();
    test_scene_quick_menu_x_to_b_and_return_paths();
    test_world_minimap_continuous_zoom();
    return openlegend::test::failures == 0 ? 0 : 1;
}
