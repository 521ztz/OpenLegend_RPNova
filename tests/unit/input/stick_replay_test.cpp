#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/world/world_map.hpp"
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

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
        runtime.world_scene_transition_pending_ = false;
        runtime.world_scene_return_pending_ = false;
        runtime.load_transition_phase_ = LegacyGameRuntime::LoadTransitionPhase::none;
    }

    static std::optional<std::pair<int, int>> enter_open_scene_area(
        LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return std::nullopt;
        }
        constexpr std::size_t kExtent = static_cast<std::size_t>(scene::kSceneExtent);
        const auto scene_idx = static_cast<std::size_t>(scene_id);
        for (int y = 4; y < scene::kSceneExtent - 4; ++y) {
            for (int x = 4; x < scene::kSceneExtent - 4; ++x) {
                bool clear = true;
                for (int dy = -2; dy <= 2 && clear; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        const auto tile = static_cast<std::size_t>(y + dy) * kExtent +
                            static_cast<std::size_t>(x + dx);
                        if (snapshot->scene_value(scene_idx, model::SceneLayer::building, tile).value_or(0) != 0 ||
                            snapshot->scene_value(scene_idx, model::SceneLayer::event_index, tile).value_or(-1) >= 0) {
                            clear = false;
                            break;
                        }
                    }
                }
                if (!clear) {
                    continue;
                }
                scene::SceneEntryOverride entry{};
                entry.x = static_cast<std::int16_t>(x);
                entry.y = static_cast<std::int16_t>(y);
                entry.direction = scene::SceneDirection::down;
                if (!runtime.start_scene(scene_id, LegacyGameView::title, entry) ||
                    runtime.scene_session_ == nullptr) {
                    continue;
                }
                for (int i = 0; i < 64 &&
                     runtime.scene_session_->pending().kind != scene::SceneStepKind::stay;
                     ++i) {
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
                clear_effects(runtime);
                if (runtime.scene_session_->pending().kind == scene::SceneStepKind::stay) {
                    return std::pair{x, y};
                }
            }
        }
        return std::nullopt;
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }
};

}  // namespace openlegend::app

namespace {

using namespace openlegend::input;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using Clock = std::chrono::steady_clock;

struct StickVec {
    float x;
    float y;
};

NODISCARD StickVec polar(const float radius, const float degrees) noexcept {
    const float rad = degrees * (std::numbers::pi_v<float> / 180.0f);
    return {radius * std::cos(rad), radius * std::sin(rad)};
}

NODISCARD std::string_view sector_name(const ScreenSector sector) noexcept {
    switch (sector) {
    case ScreenSector::none: return "none";
    case ScreenSector::east: return "east";
    case ScreenSector::south_east: return "SE";
    case ScreenSector::south: return "south";
    case ScreenSector::south_west: return "SW";
    case ScreenSector::west: return "west";
    case ScreenSector::north_west: return "NW";
    case ScreenSector::north: return "north";
    case ScreenSector::north_east: return "NE";
    }
    return "?";
}

NODISCARD float lerp_angle(const float a, const float b, const float t) noexcept {
    return a + (b - a) * t;
}

void replay_trajectory(
    IsometricMoveController& ctrl,
    const std::vector<StickVec>& points,
    Clock::time_point& now) {
    for (const auto& pt : points) {
        static_cast<void>(ctrl.update_stick(pt.x, pt.y, now));
        now += std::chrono::milliseconds{16};
    }
}

void hold_final(
    IsometricMoveController& ctrl,
    const StickVec final_pt,
    const int frames,
    Clock::time_point& now) {
    for (int i = 0; i < frames; ++i) {
        static_cast<void>(ctrl.update_stick(final_pt.x, final_pt.y, now));
        now += std::chrono::milliseconds{16};
    }
}

void check_settled_sector(
    const std::string_view label,
    const float start_deg,
    const float end_deg,
    const bool via_deadzone,
    const ScreenSector expected) {
    IsometricMoveController ctrl;
    Clock::time_point now{};
    const auto start = polar(1.0f, start_deg);
    static_cast<void>(ctrl.update_stick(start.x, start.y, now));
    now += std::chrono::milliseconds{16};

    std::vector<StickVec> traj;
    if (via_deadzone) {
        traj.push_back(polar(0.10f, start_deg));
        traj.push_back({0.0f, 0.0f});
        traj.push_back(polar(0.50f, end_deg));
    } else {
        for (int i = 1; i <= 6; ++i) {
            traj.push_back(polar(1.0f, lerp_angle(start_deg, end_deg, i / 6.0f)));
        }
    }
    replay_trajectory(ctrl, traj, now);
    // Hold steady at final angle for 160ms (10 frames) so any settle finishes.
    hold_final(ctrl, polar(1.0f, end_deg), 10, now);

    if (ctrl.active_sector() != expected) {
        std::cerr << "REPLAY FAIL [" << label << "] start=" << start_deg
                  << " end=" << end_deg << " dz=" << via_deadzone
                  << " got=" << sector_name(ctrl.active_sector())
                  << " expected=" << sector_name(expected) << '\n';
    }
    OL_CHECK(ctrl.active_sector() == expected);
}

void test_continuous_trajectories_and_final_offsets() {
    // Up (-90) -> Right (0), ending at offsets 0, 10, 17, 20, 22, 26.6 deg from east.
    for (const bool dz : {false, true}) {
        for (const float offset : {0.0f, 10.0f, 17.0f, 20.0f, 22.0f}) {
            check_settled_sector("up->right", -90.0f, -offset, dz, ScreenSector::east);
        }
        check_settled_sector("up->right+26.6", -90.0f, 26.6f, dz, ScreenSector::south_east);

        // Right (0) -> Left (180), approaching from south side.
        for (const float offset : {0.0f, 10.0f, 17.0f, 20.0f, 22.0f}) {
            check_settled_sector("right->left", 0.0f, 180.0f - offset, dz, ScreenSector::west);
        }
        check_settled_sector("right->left+26.6", 0.0f, 180.0f - 26.6f, dz, ScreenSector::south_west);

        // NE (-45) -> SW (+135).
        check_settled_sector("NE->SW", -45.0f, 135.0f, dz, ScreenSector::south_west);
        check_settled_sector("NE->SW_17", -45.0f, 112.0f, dz, ScreenSector::south);
    }

    // Fast 360+ circle sweep stopping at 0, 10, 17, 20, 22, 26.6 deg off east.
    for (const float offset : {0.0f, 10.0f, 17.0f, 20.0f, 22.0f, 26.6f}) {
        IsometricMoveController ctrl;
        Clock::time_point now{};
        const float target_deg = offset == 26.6f ? 26.6f : -offset;
        const auto expected = offset == 26.6f ? ScreenSector::south_east : ScreenSector::east;
        for (int deg = 0; deg >= -360; deg -= 18) {
            const auto pt = polar(1.0f, static_cast<float>(deg));
            static_cast<void>(ctrl.update_stick(pt.x, pt.y, now));
            now += std::chrono::milliseconds{16};
        }
        // Approach target from NE (-45) side for 0..22, or pass through east for 26.6.
        const auto final_pt = polar(1.0f, target_deg);
        hold_final(ctrl, final_pt, 10, now);
        if (ctrl.active_sector() != expected) {
            std::cerr << "REPLAY FAIL [fast_circle] end=" << target_deg
                      << " got=" << sector_name(ctrl.active_sector())
                      << " expected=" << sector_name(expected) << '\n';
        }
        OL_CHECK(ctrl.active_sector() == expected);
    }
}

void test_split_xy_axis_updates() {
    // Start east (+1.0, 0.0), move to north (+0.40, -1.0) => angle -68.2 deg (21.8 deg off north).
    // Split axis updates send Y=-1.0 first while X is still +1.0 => passes through NE (-45 deg)!
    IsometricMoveController ctrl;
    Clock::time_point now{};
    static_cast<void>(ctrl.update_stick(1.0f, 0.0f, now));
    now += std::chrono::milliseconds{16};
    // Axis Y arrives first (still X=1.0 -> -45 deg = NE).
    static_cast<void>(ctrl.update_stick(1.0f, -1.0f, now));
    now += std::chrono::milliseconds{2};
    // Axis X arrives second (+0.40, -1.0 -> -68.2 deg, inside NE's 6 deg hysteresis band!).
    static_cast<void>(ctrl.update_stick(0.40f, -1.0f, now));
    now += std::chrono::milliseconds{16};
    // Hold steady for 160ms.
    hold_final(ctrl, {0.40f, -1.0f}, 10, now);
    if (ctrl.active_sector() != ScreenSector::north) {
        std::cerr << "REPLAY FAIL [split_xy] got=" << sector_name(ctrl.active_sector())
                  << " expected=north\n";
    }
    OL_CHECK(ctrl.active_sector() == ScreenSector::north);
}

void test_first_step_diagonal_selection() {
    auto all_walkable = [](GridDirection) { return MoveProbeResult::walkable; };
    const struct Case {
        std::string_view name;
        float deg;
        GridDirection first;
        GridDirection second;
    } cases[] = {
        {"east+15(SE)", 15.0f, GridDirection::right, GridDirection::up},
        {"east-15(NE)", -15.0f, GridDirection::up, GridDirection::right},
        {"north-105(NW)", -105.0f, GridDirection::left, GridDirection::up},
        {"south+105(SW)", 105.0f, GridDirection::down, GridDirection::right},
        {"west-165(NW)", -165.0f, GridDirection::left, GridDirection::down},
    };
    for (const auto& c : cases) {
        IsometricMoveController ctrl;
        const auto pt = polar(1.0f, c.deg);
        static_cast<void>(ctrl.update_stick(pt.x, pt.y));
        const auto d1 = ctrl.resolve_step(all_walkable);
        const auto d2 = ctrl.resolve_step(all_walkable);
        if (d1.direction != c.first || d2.direction != c.second) {
            std::cerr << "REPLAY FAIL [first_diag:" << c.name
                      << "] d1=" << static_cast<int>(d1.direction)
                      << " expected=" << static_cast<int>(c.first)
                      << " d2=" << static_cast<int>(d2.direction)
                      << " expected2=" << static_cast<int>(c.second) << '\n';
        }
        OL_CHECK(d1.direction == c.first);
        OL_CHECK(d2.direction == c.second);
    }
}

void test_boundary_jitter_stability() {
    for (const float base : {22.5f, -22.5f}) {
        IsometricMoveController ctrl;
        Clock::time_point now{};
        const auto init = polar(1.0f, 0.0f);
        static_cast<void>(ctrl.update_stick(init.x, init.y, now));
        now += std::chrono::milliseconds{16};
        const float inside = base > 0 ? 21.0f : -21.0f;
        const float outside = base > 0 ? 24.0f : -24.0f;
        for (int i = 0; i < 20; ++i) {
            const auto pt = polar(1.0f, (i % 2 == 0) ? outside : inside);
            OL_CHECK(ctrl.update_stick(pt.x, pt.y, now) == ScreenSector::east);
            now += std::chrono::milliseconds{16};
        }
    }
}

void test_world_and_scene_release_and_mid_step_sweep(
    const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_stick_replay_saves";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root,
        save_root,
        12345U,
        openlegend::app::GameResolution{426, 320},
        NameInputMethod::legacy,
        std::chrono::milliseconds{55}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);

    // 1. World: release mid-step must finish at most current 1 step and move 0 extra tiles.
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    if (auto* ws = Access::world_session(runtime); ws != nullptr) {
        IsometricMoveController ctrl;
        const auto start_pos = runtime.current_map_position();
        const auto pt = polar(1.0f, 135.0f);  // south_west = GridDirection::down
        static_cast<void>(ctrl.update_stick(pt.x, pt.y));
        const auto dec = ctrl.resolve_step([&](const GridDirection d) {
            return runtime.probe_movement_step(d);
        });
        OL_CHECK(dec.action == MoveAction::step);
        static_cast<void>(runtime.handle_world_input(
            dec.direction == GridDirection::left,
            dec.direction == GridDirection::up,
            dec.direction == GridDirection::down,
            dec.direction == GridDirection::right,
            false));
        OL_CHECK(runtime.motion_active());
        // Queue a second direction mid-step (like old buggy flow), then release stick!
        static_cast<void>(runtime.handle_world_input(true, false, false, false, false));
        OL_CHECK(runtime.queued_movement_direction().has_value());
        // Release stick (matching LegacyInputCoordinator::apply_game_input):
        static_cast<void>(ctrl.update_stick(0.0f, 0.0f));
        if (ctrl.active_sector() == ScreenSector::none) {
            runtime.clear_queued_movement_direction();
        }
        runtime.advance_motion(std::chrono::milliseconds{70});
        for (int i = 0; i < 6; ++i) {
            runtime.advance();
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
        }
        if (runtime.motion_active()) {
            runtime.advance_motion(std::chrono::milliseconds{70});
            runtime.advance();
        }
        const auto end_pos = runtime.current_map_position();
        const int manhattan =
            std::abs(end_pos.first - start_pos.first) +
            std::abs(end_pos.second - start_pos.second);
        if (manhattan > 1) {
            std::cerr << "REPLAY FAIL [world_release_mid_step] moved " << manhattan
                      << " tiles (expected <= 1) start=" << start_pos.first << "," << start_pos.second
                      << " end=" << end_pos.first << "," << end_pos.second << '\n';
        }
        OL_CHECK(manhattan <= 1);
    }

    // 2. Scene: mid-step sweep north (-90) -> east (-20) must settle east on next step.
    const auto open_pos = Access::enter_open_scene_area(runtime, 70);
    OL_CHECK(open_pos.has_value());
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        IsometricMoveController ctrl;
        Clock::time_point now{};
        const auto north = polar(1.0f, -90.0f);
        static_cast<void>(ctrl.update_stick(north.x, north.y));
        const auto first = ctrl.resolve_step([&](const GridDirection d) {
            return runtime.probe_movement_step(d);
        });
        OL_CHECK(first.action == MoveAction::step);
        static_cast<void>(runtime.handle_world_input(
            first.direction == GridDirection::left,
            first.direction == GridDirection::up,
            first.direction == GridDirection::down,
            first.direction == GridDirection::right,
            false));
        runtime.advance();
        OL_CHECK(runtime.motion_active());
        // Sweep through NE (-45) to -20 deg (east) during the step:
        for (const float deg : {-65.0f, -45.0f, -30.0f, -20.0f}) {
            const auto pt = polar(1.0f, deg);
            ctrl.observe_stick_during_motion(pt.x, pt.y, now);
            now += std::chrono::milliseconds{16};
        }
        runtime.advance_motion(std::chrono::milliseconds{70});
        for (int i = 0; i < 6; ++i) {
            runtime.advance();
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            now += std::chrono::milliseconds{16};
            const auto pt = polar(1.0f, -20.0f);
            if (runtime.ready_for_movement_step()) {
                static_cast<void>(ctrl.update_stick(pt.x, pt.y, now));
            } else {
                ctrl.observe_stick_during_motion(pt.x, pt.y, now);
            }
        }
        if (ctrl.active_sector() != ScreenSector::east) {
            std::cerr << "REPLAY FAIL [scene_mid_step_sweep] got="
                      << sector_name(ctrl.active_sector()) << " expected=east\n";
        }
        OL_CHECK(ctrl.active_sector() == ScreenSector::east);
    }

    std::filesystem::remove_all(save_root);
}

void test_existing_rules_preserved() {
    IsometricMoveController ctrl;
    // Alternation on east.
    auto all_walk = [](GridDirection) { return MoveProbeResult::walkable; };
    const auto east = polar(1.0f, 0.0f);
    static_cast<void>(ctrl.update_stick(east.x, east.y));
    OL_CHECK((ctrl.resolve_step(all_walk) == MoveDecision{MoveAction::step, GridDirection::up, false}));
    OL_CHECK((ctrl.resolve_step(all_walk) == MoveDecision{MoveAction::step, GridDirection::right, false}));

    // Wall slide & corner recovery.
    bool wall_blocks_up = true;
    auto wall_probe = [&](GridDirection d) {
        return (wall_blocks_up && d == GridDirection::up)
            ? MoveProbeResult::blocked_wall
            : MoveProbeResult::walkable;
    };
    OL_CHECK((ctrl.resolve_step(wall_probe) == MoveDecision{MoveAction::step, GridDirection::right, true}));
    wall_blocks_up = false;
    OL_CHECK((ctrl.resolve_step(wall_probe) == MoveDecision{MoveAction::step, GridDirection::up, false}));

    // NPC stop & face.
    auto npc_probe = [](GridDirection d) {
        return d == GridDirection::right ? MoveProbeResult::blocked_object : MoveProbeResult::walkable;
    };
    OL_CHECK((ctrl.resolve_step(npc_probe) == MoveDecision{MoveAction::face_only, GridDirection::right, false}));

    // Diagonal strict stop.
    ctrl.reset();
    const auto ne = polar(1.0f, -45.0f);
    static_cast<void>(ctrl.update_stick(ne.x, ne.y));
    auto ne_wall = [](GridDirection d) {
        return d == GridDirection::up ? MoveProbeResult::blocked_wall : MoveProbeResult::walkable;
    };
    OL_CHECK((ctrl.resolve_step(ne_wall) == MoveDecision{MoveAction::face_only, GridDirection::up, false}));
}

}  // namespace

int main() {
    test_continuous_trajectories_and_final_offsets();
    test_split_xy_axis_updates();
    test_first_step_diagonal_selection();
    test_boundary_jitter_stability();
    test_existing_rules_preserved();
    test_world_and_scene_release_and_mid_step_sweep(openlegend::test::game_data_root());
    std::cout << "stick_replay failures=" << openlegend::test::failures << '\n';
    return openlegend::test::failures == 0 ? 0 : 1;
}
