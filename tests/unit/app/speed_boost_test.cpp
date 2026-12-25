#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/input/gamepad_settings.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/speed_boost_controller.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/motion/authoritative_motion.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/time/legacy_clock.hpp"
#include "openlegend/world/world_map.hpp"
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

    static void enter_new_game_name_entry(LegacyGameRuntime& runtime) {
        finish_title_startup(runtime);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void enter_new_game_attributes(LegacyGameRuntime& runtime) {
        enter_new_game_name_entry(runtime);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 128 && runtime.view_ != LegacyGameView::attributes; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static bool start_scene(LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        runtime.clear_scene_effect();
        return runtime.start_scene(scene_id, LegacyGameView::world);
    }

    static bool start_battle(LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, true);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
    }

    static void begin_fade_to_black(LegacyGameRuntime& runtime) {
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::fade_to_black, 1U);
    }

    static void set_death_menu_active(LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.scene_death_menu_active_ = active;
    }

    static void start_event_on_scene(
        LegacyGameRuntime& runtime,
        const std::int16_t script_id,
        const std::int16_t event_index = 0) {
        OL_CHECK(runtime.scene_session_ != nullptr);
        if (runtime.scene_session_ == nullptr) {
            return;
        }
        runtime.handle_scene_result(runtime.scene_session_->begin_event(script_id, event_index));
    }

    static void finish_scene_entry(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
            if (runtime.view_ == LegacyGameView::scene &&
                runtime.scene_session_ != nullptr &&
                runtime.scene_effect_kind_ == LegacyGameRuntime::SceneEffectKind::none &&
                runtime.scene_session_->pending().kind == scene::SceneStepKind::stay) {
                break;
            }
        }
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) {
        runtime.set_view(view, "speed_boost_test");
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static battle::BattleSession* battle_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.battle_session_.get();
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static void open_exit_confirm(LegacyGameRuntime& runtime) {
        OL_CHECK(runtime.handle_system_back());
    }

    static void open_settings(LegacyGameRuntime& runtime) {
        OL_CHECK(runtime.open_settings_menu());
    }

    static void open_cheat(LegacyGameRuntime& runtime) {
        OL_CHECK(runtime.open_cheat_menu());
    }

    static const random::LegacyRandom& random_state(const LegacyGameRuntime& runtime) noexcept {
        return runtime.random_;
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection dir) {
        return runtime.start_world_motion(dir);
    }

    static void set_world_position(
        LegacyGameRuntime& runtime,
        const int x,
        const int y,
        const world::WorldDirection dir) {
        auto* r = runtime.game_state_.ranger();
        OL_CHECK(r != nullptr);
        if (r == nullptr) {
            return;
        }
        r->header.set_word(model::header_word::in_ship, 0);
        r->header.set_word(model::header_word::main_map_x, static_cast<std::int16_t>(x));
        r->header.set_word(model::header_word::main_map_y, static_cast<std::int16_t>(y));
        r->header.set_word(model::header_word::face_towards, static_cast<std::int16_t>(dir));
        OL_CHECK(runtime.start_world(LegacyGameView::title));
        runtime.clear_scene_effect();
    }
};

}  // namespace openlegend::app

namespace {

using namespace std::chrono_literals;
using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::GameResolution;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
namespace legacy_key = openlegend::input::legacy_key;
using openlegend::input::SpeedBoostController;
using openlegend::timing::kBiosTickDuration;
using openlegend::timing::ScaledGameClock;
using openlegend::timing::SteadyBiosTickSource;
using openlegend::timing::SteadyFadeFrameSource;

void test_scaled_game_clock_and_tick_sources() {
    const auto t0 = std::chrono::steady_clock::time_point{};
    ScaledGameClock clock{t0};
    SteadyBiosTickSource bios{clock};
    SteadyFadeFrameSource fade{clock, 16ms};

    // 1x baseline
    OL_CHECK(clock.multiplier() == 1U);
    OL_CHECK(clock.elapsed_at(t0 + 100ms) == 100ms);
    const auto first_bios_wait = bios.time_until_next_tick_at(t0);
    OL_CHECK(first_bios_wait == std::chrono::nanoseconds{54'925'402});
    OL_CHECK(bios.tick_at(t0 + first_bios_wait - 1ns) == 0U);
    OL_CHECK(bios.tick_at(t0 + first_bios_wait) == 1U);
    OL_CHECK(fade.tick_at(t0 + 32ms) == 2U);
    OL_CHECK(fade.time_until_next_tick_at(t0) == 16ms);

    // 2x, 3x, 4x exact scaling and monotonic transitions without jumps or regressions
    auto now = t0 + 100ms;
    clock.set_multiplier(2U, now);
    OL_CHECK(clock.elapsed() == 100ms);
    OL_CHECK(clock.elapsed_at(now + 100ms) == 300ms);

    now += 100ms;
    const auto before_3x = clock.elapsed_at(now);
    clock.set_multiplier(3U, now);
    OL_CHECK(clock.elapsed() == before_3x);
    OL_CHECK(clock.elapsed_at(now + 100ms) == 600ms);

    now += 100ms;
    const auto before_4x = clock.elapsed_at(now);
    clock.set_multiplier(4U, now);
    OL_CHECK(clock.elapsed() == before_4x);
    OL_CHECK(clock.elapsed_at(now + 50ms) == 800ms);
    OL_CHECK(fade.tick_at(now + 50ms) == 50U);

    // Remaining real time scales inversely with multiplier:
    // at elapsed 600ms, next 16ms fade frame is at 608ms (8ms game -> 2ms real at 4x);
    // at elapsed 608ms, next frame is 16ms game -> 4ms real at 4x.
    OL_CHECK(fade.time_until_next_tick_at(now) == 2ms);
    OL_CHECK(fade.time_until_next_tick_at(now + 2ms) == 4ms);

    // Switching back down never regresses or jumps
    auto prev_elapsed = clock.elapsed_at(now);
    for (const std::uint32_t m : {1U, 3U, 4U, 2U, 1U, 4U}) {
        now += 7ms;
        const auto at_switch = clock.elapsed_at(now);
        OL_CHECK(at_switch >= prev_elapsed);
        clock.set_multiplier(m, now);
        OL_CHECK(clock.elapsed() == at_switch);
        prev_elapsed = at_switch;
    }

    // Long pause (1 hour) freezes game time and resumes cleanly
    const auto before_pause = clock.elapsed_at(now);
    clock.pause(now);
    OL_CHECK(clock.paused());
    OL_CHECK(clock.elapsed() == before_pause);
    OL_CHECK(clock.elapsed_at(now + 1h) == before_pause);
    clock.resume(now + 1h);
    OL_CHECK(!clock.paused());
    OL_CHECK(clock.elapsed() == before_pause);
    now += 1h;
    OL_CHECK(clock.elapsed_at(now + 25ms) == before_pause + 100ms);
}

void test_speed_boost_controller_and_real_time_holds() {
    SpeedBoostController ctrl;
    OL_CHECK(!ctrl.active());
    OL_CHECK(ctrl.effective_multiplier(true, 3U) == 1U);

    // Analog trigger hysteresis: ~50% press (16384), ~35% release (11468)
    ctrl.update_axis(16383);
    OL_CHECK(!ctrl.active());
    ctrl.update_axis(16384);
    OL_CHECK(ctrl.active());
    OL_CHECK(ctrl.active_source_name() == "axis");
    OL_CHECK(ctrl.effective_multiplier(true, 3U) == 3U);
    OL_CHECK(ctrl.effective_multiplier(false, 3U) == 1U);
    ctrl.update_axis(11469);
    OL_CHECK(ctrl.active());
    ctrl.update_axis(11468);
    OL_CHECK(!ctrl.active());
    ctrl.update_axis(14000);
    OL_CHECK(!ctrl.active());

    // Raw joystick button 15 path
    ctrl.update_button(true);
    OL_CHECK(ctrl.active());
    OL_CHECK(ctrl.active_source_name() == "button");
    OL_CHECK(ctrl.effective_multiplier(true, 4U) == 4U);
    ctrl.update_axis(25000);
    OL_CHECK(ctrl.active_source_name() == "axis+button");
    ctrl.update_button(false);
    OL_CHECK(ctrl.active());
    OL_CHECK(ctrl.active_source_name() == "axis");
    ctrl.update_axis(0);
    OL_CHECK(!ctrl.active());

    // Disconnect / background clear & resync
    ctrl.update_button(true);
    ctrl.update_axis(32767);
    ctrl.clear();
    OL_CHECK(!ctrl.active());
    ctrl.resync_from_hardware(0, false);
    OL_CHECK(!ctrl.active());
    ctrl.resync_from_hardware(20000, false);
    OL_CHECK(ctrl.active());
    OL_CHECK(ctrl.active_source_name() == "axis");

    // Hold timers (Start/Select) stay on real steady_clock, unaffected by 4x clock
    const auto t0 = std::chrono::steady_clock::time_point{};
    ScaledGameClock clock{t0};
    clock.set_multiplier(4U, t0);
    openlegend::input::GamepadYesNoController gamepad;
    gamepad.set_settings_menu_open(false);
    gamepad.set_start_allowed(true);
    static_cast<void>(gamepad.handle_button(
        openlegend::compat::GamepadButton::start, true, false, t0));
    static_cast<void>(gamepad.poll_hold(t0 + 200ms));
    OL_CHECK(gamepad.take_special_actions().empty());
    static_cast<void>(gamepad.poll_hold(t0 + 600ms));
    const auto actions = gamepad.take_special_actions();
    OL_CHECK(actions.size() == 1U);
    OL_CHECK(actions[0] == openlegend::input::GamepadSpecialAction::open_settings_menu);
}

void test_weather_and_motion_and_fade_scaling(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_speed_motion";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    const auto run_world_motion_real_ns = [&](const std::uint32_t multiplier) {
        LegacyGameRuntime runtime{
            data_root, save_root, 12345U, GameResolution{426, 320},
            openlegend::input::NameInputMethod::legacy, kBiosTickDuration};
        OL_CHECK(runtime.valid());
        Access::enter_new_game_name_entry(runtime);
        Access::set_world_position(runtime, 357, 235, openlegend::world::WorldDirection::down);
        OL_CHECK(runtime.allows_speed_boost());
        const bool started =
            Access::start_world_motion(runtime, openlegend::world::WorldDirection::down) ||
            Access::start_world_motion(runtime, openlegend::world::WorldDirection::up) ||
            Access::start_world_motion(runtime, openlegend::world::WorldDirection::left) ||
            Access::start_world_motion(runtime, openlegend::world::WorldDirection::right);
        OL_CHECK(started);
        const auto t0 = std::chrono::steady_clock::time_point{};
        ScaledGameClock clock{t0};
        clock.set_multiplier(multiplier, t0);
        auto now = t0;
        auto prev_game = clock.elapsed();
        int steps = 0;
        while (runtime.motion_active() && steps < 1000) {
            now += 1ms;
            const auto g = clock.elapsed_at(now);
            runtime.advance_motion(g - prev_game);
            prev_game = g;
            ++steps;
        }
        OL_CHECK(!runtime.motion_active());
        return now - t0;
    };

    const auto real_1x = run_world_motion_real_ns(1U);
    const auto real_3x = run_world_motion_real_ns(3U);
    OL_CHECK(real_3x < real_1x);
    OL_CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(real_1x).count() >= 50);
    OL_CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(real_3x).count() * 2 <
        std::chrono::duration_cast<std::chrono::milliseconds>(real_1x).count() + 10);

    // Weather presentation clock & position revisions scale 3x over identical real duration
    const auto run_weather_ticks = [&](const std::uint32_t multiplier) {
        LegacyGameRuntime runtime{
            data_root, save_root, 12345U, GameResolution{426, 320}};
        OL_CHECK(runtime.valid());
        runtime.set_weather_presentation_enabled(true);
        Access::enter_new_game_name_entry(runtime);
        Access::set_world_position(runtime, 357, 235, openlegend::world::WorldDirection::down);
        OL_CHECK(runtime.allows_speed_boost());
        const auto start_pos_rev = runtime.weather_position_revision();
        const auto t0 = std::chrono::steady_clock::time_point{};
        ScaledGameClock clock{t0};
        clock.set_multiplier(multiplier, t0);
        SteadyBiosTickSource bios{clock};
        auto now = t0;
        std::uint32_t last_tick = bios.tick_at(now);
        std::int64_t weather_offset_total = 0;
        std::int64_t subpixel = 0;
        auto prev_weather_game = clock.elapsed();
        for (int ms = 0; ms < 300; ++ms) {
            now += 1ms;
            const auto cur_weather_game = clock.elapsed_at(now);
            const auto elapsed = std::clamp(
                cur_weather_game - prev_weather_game,
                std::chrono::nanoseconds::zero(),
                kBiosTickDuration);
            subpixel += openlegend::motion::kFixedUnitsPerGridUnit * elapsed.count();
            weather_offset_total += subpixel / kBiosTickDuration.count();
            subpixel %= kBiosTickDuration.count();
            prev_weather_game = cur_weather_game;
            const auto tick = bios.tick_at(now);
            if (tick != last_tick) {
                last_tick = tick;
                runtime.advance(tick);
            }
        }
        return std::tuple{
            clock.elapsed_at(now),
            weather_offset_total,
            runtime.weather_position_revision() - start_pos_rev};
    };
    const auto [w_time_1x, w_off_1x, w_rev_1x] = run_weather_ticks(1U);
    const auto [w_time_3x, w_off_3x, w_rev_3x] = run_weather_ticks(3U);
    OL_CHECK(w_time_3x == w_time_1x * 3);
    OL_CHECK(w_off_3x >= w_off_1x * 2 + w_off_1x / 2);
    OL_CHECK(w_off_3x <= w_off_1x * 3 + 10);
    if (w_rev_1x > 0U) {
        OL_CHECK(w_rev_3x >= w_rev_1x * 2U);
    }

    // Fade-to-black clock accelerates with multiplier
    const auto t0 = std::chrono::steady_clock::time_point{};
    ScaledGameClock fade_clock_1x{t0};
    ScaledGameClock fade_clock_4x{t0};
    fade_clock_4x.set_multiplier(4U, t0);
    SteadyFadeFrameSource f1{fade_clock_1x, 14ms};
    SteadyFadeFrameSource f4{fade_clock_4x, 14ms};
    OL_CHECK(f4.tick_at(t0 + 14ms) == 4U * f1.tick_at(t0 + 14ms));

    std::filesystem::remove_all(save_root);
}

void test_allowed_and_forbidden_states(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_speed_states";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, GameResolution{426, 320}};
    OL_CHECK(runtime.valid());

    OL_CHECK(!runtime.allows_speed_boost());
    Access::finish_title_startup(runtime);
    OL_CHECK(!runtime.allows_speed_boost());

    Access::enter_new_game_name_entry(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::name_entry);
    OL_CHECK(!runtime.allows_speed_boost());
    Access::set_view(runtime, LegacyGameView::attributes);
    OL_CHECK(runtime.view() == LegacyGameView::attributes);
    OL_CHECK(!runtime.allows_speed_boost());

    Access::set_world_position(runtime, 357, 235, openlegend::world::WorldDirection::down);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(runtime.allows_speed_boost());

    runtime.toggle_world_minimap();
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.allows_speed_boost());
    runtime.toggle_world_minimap();
    OL_CHECK(runtime.allows_speed_boost());

    OL_CHECK(runtime.open_game_menu_from_start());
    OL_CHECK(!runtime.allows_speed_boost());
    OL_CHECK(runtime.close_game_menu_from_start());
    OL_CHECK(runtime.allows_speed_boost());

    Access::open_settings(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    OL_CHECK(!runtime.allows_speed_boost());
    OL_CHECK(runtime.close_settings_menu_action());

    Access::open_cheat(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::cheat_menu);
    OL_CHECK(!runtime.allows_speed_boost());
    OL_CHECK(runtime.close_cheat_menu_immediate());

    Access::open_exit_confirm(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
    OL_CHECK(!runtime.allows_speed_boost());
    static_cast<void>(runtime.handle_system_back());
    OL_CHECK(runtime.view() == LegacyGameView::world);

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    OL_CHECK(runtime.allows_speed_boost());

    Access::begin_fade_to_black(runtime);
    OL_CHECK(runtime.allows_speed_boost());
    Access::clear_effects(runtime);

    OL_CHECK(Access::start_scene(runtime, 0));
    Access::finish_scene_entry(runtime);
    Access::start_event_on_scene(runtime, 2, 0);
    if (auto* ss = Access::scene_session(runtime);
        ss != nullptr && ss->pending().kind == openlegend::scene::SceneStepKind::dialogue) {
        OL_CHECK(!runtime.allows_speed_boost());
    }

    OL_CHECK(Access::start_scene(runtime, 0));
    Access::finish_scene_entry(runtime);
    Access::start_event_on_scene(runtime, 931, 8);
    if (auto* ss = Access::scene_session(runtime);
        ss != nullptr && ss->pending().kind == openlegend::scene::SceneStepKind::question) {
        OL_CHECK(!runtime.allows_speed_boost());
    }

    OL_CHECK(Access::start_scene(runtime, 1));
    Access::finish_scene_entry(runtime);
    Access::start_event_on_scene(runtime, 938, 16);
    for (int i = 0; i < 16; ++i) {
        auto* ss = Access::scene_session(runtime);
        if (ss == nullptr || ss->pending().kind == openlegend::scene::SceneStepKind::shop) {
            break;
        }
        static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
    }
    if (auto* ss = Access::scene_session(runtime);
        ss != nullptr && ss->pending().kind == openlegend::scene::SceneStepKind::shop) {
        OL_CHECK(!runtime.allows_speed_boost());
    }

    Access::set_death_menu_active(runtime, true);
    OL_CHECK(!runtime.allows_speed_boost());
    Access::set_death_menu_active(runtime, false);

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    OL_CHECK(Access::start_battle(runtime, 0));
    OL_CHECK(runtime.view() == LegacyGameView::battle);
    const auto confirm_battle_party = [](LegacyGameRuntime& rt) {
        auto* bs = Access::battle_session(rt);
        if (bs == nullptr ||
            bs->phase() != openlegend::battle::BattleSessionPhase::party_selection) {
            return;
        }
        static_cast<void>(rt.render());
        rt.finish_presented_tick();
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
        static_cast<void>(rt.render());
        rt.finish_presented_tick();
        static_cast<void>(rt.handle_key(legacy_key::up, false, false));
        static_cast<void>(rt.render());
        rt.finish_presented_tick();
        static_cast<void>(rt.handle_key(legacy_key::enter, false, false));
    };
    if (auto* bs = Access::battle_session(runtime); bs != nullptr) {
        if (bs->phase() == openlegend::battle::BattleSessionPhase::party_selection) {
            OL_CHECK(!bs->allows_speed_boost());
            OL_CHECK(!runtime.allows_speed_boost());
            confirm_battle_party(runtime);
        }
        // Advance through initial fade until player_action menu is active.
        bool saw_boosted_fade_or_wait = false;
        bool saw_player_action = false;
        for (int i = 0; i < 2000; ++i) {
            bs = Access::battle_session(runtime);
            if (bs == nullptr) {
                break;
            }
            if (bs->allows_speed_boost()) {
                saw_boosted_fade_or_wait = true;
            }
            if (bs->phase() == openlegend::battle::BattleSessionPhase::player_action) {
                saw_player_action = true;
                OL_CHECK(!bs->allows_speed_boost());
                OL_CHECK(!runtime.allows_speed_boost());
                // Check movement, magic, item, status sub-menus forbid boost.
                for (const auto action : {
                         openlegend::battle::BattlePlayerAction::movement,
                         openlegend::battle::BattlePlayerAction::attack,
                         openlegend::battle::BattlePlayerAction::item,
                         openlegend::battle::BattlePlayerAction::status,
                     }) {
                    if (bs->phase() != openlegend::battle::BattleSessionPhase::player_action) {
                        break;
                    }
                    const auto& menu = bs->player_action_menu();
                    for (std::size_t k = 0U; k < menu.available_count; ++k) {
                        if (menu.available[k] == static_cast<std::int16_t>(action)) {
                            OL_CHECK(bs->request_player_action_shortcut(k));
                            static_cast<void>(runtime.render());
                            runtime.finish_presented_tick();
                            runtime.advance();
                            OL_CHECK(!bs->allows_speed_boost());
                            OL_CHECK(!runtime.allows_speed_boost());
                            static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
                            static_cast<void>(runtime.render());
                            runtime.finish_presented_tick();
                            runtime.advance();
                            break;
                        }
                    }
                }
                break;
            }
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick(static_cast<std::uint32_t>(i));
            runtime.advance(static_cast<std::uint32_t>(i));
        }
        OL_CHECK(saw_boosted_fade_or_wait);
        OL_CHECK(saw_player_action);
    }

    std::filesystem::remove_all(save_root);
}

struct BattleResultSnapshot {
    int outcome{};
    std::int64_t player_hp{};
    std::int64_t player_mp{};
    std::int64_t player_exp{};
    std::int64_t player_level{};
    std::uint32_t random_seed{};
    std::chrono::steady_clock::duration real_elapsed{};
    int tick_advances{};
    int boosted_ticks{};
};

BattleResultSnapshot run_auto_battle_with_multiplier(
    const std::filesystem::path& data_root,
    const std::uint32_t multiplier,
    const std::uint32_t seed) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_speed_battle";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, seed, GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::enter_new_game_name_entry(runtime);
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    OL_CHECK(Access::start_battle(runtime, 0));

    if (auto* bs = Access::battle_session(runtime);
        bs != nullptr &&
        bs->phase() == openlegend::battle::BattleSessionPhase::party_selection) {
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        static_cast<void>(runtime.handle_key(legacy_key::up, false, false));
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
    }

    const auto t0 = std::chrono::steady_clock::time_point{};
    ScaledGameClock clock{t0};
    SteadyBiosTickSource bios{clock};
    SteadyFadeFrameSource fade{clock, 14ms};
    auto now = t0;
    std::uint32_t last_tick = bios.tick_at(now);
    bool auto_selected = false;
    BattleResultSnapshot snap{};

    for (int iter = 0; iter < 50000; ++iter) {
        if (runtime.view() != LegacyGameView::battle) {
            break;
        }
        auto* bs = Access::battle_session(runtime);
        if (bs == nullptr) {
            break;
        }
        if (!auto_selected &&
            bs->phase() == openlegend::battle::BattleSessionPhase::player_action) {
            const auto& menu = bs->player_action_menu();
            for (std::size_t k = 0U; k < menu.available_count; ++k) {
                if (menu.available[k] ==
                    static_cast<std::int16_t>(openlegend::battle::BattlePlayerAction::automatic)) {
                    OL_CHECK(bs->request_player_action_shortcut(k));
                    auto_selected = true;
                    break;
                }
            }
        }
        if (bs->phase() == openlegend::battle::BattleSessionPhase::battle_outcome_wait ||
            bs->phase() == openlegend::battle::BattleSessionPhase::post_battle_message_wait) {
            snap.outcome = static_cast<int>(bs->outcome());
            static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
        }

        const bool boost_allowed = runtime.allows_speed_boost();
        const auto eff = boost_allowed ? multiplier : 1U;
        if (boost_allowed) {
            ++snap.boosted_ticks;
        }
        clock.set_multiplier(eff, now);
        const bool is_fade = runtime.uses_fade_frame_clock();
        if (is_fade) {
            const auto wait_ns = fade.time_until_next_tick_at(now);
            now += std::max<std::chrono::nanoseconds>(wait_ns, 1us);
        } else {
            const auto wait_ns = bios.time_until_next_tick_at(now);
            now += std::max<std::chrono::nanoseconds>(wait_ns, 1us);
        }
        const auto cur_tick = bios.tick_at(now);
        if (!is_fade && cur_tick == last_tick) {
            continue;
        }
        last_tick = cur_tick;
        runtime.advance(cur_tick);
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick(cur_tick);
        ++snap.tick_advances;
    }

    if (const auto* r = runtime.game_state().ranger(); r != nullptr && !r->roles.empty()) {
        snap.player_hp = r->roles[0].hp;
        snap.player_mp = r->roles[0].mp;
        snap.player_exp = r->roles[0].experience;
        snap.player_level = r->roles[0].level;
    }
    snap.random_seed = Access::random_state(runtime).state();
    snap.real_elapsed = now - t0;
    std::filesystem::remove_all(save_root);
    return snap;
}

void test_battle_and_scene_determinism_1x_vs_4x(const std::filesystem::path& data_root) {
    const auto b1 = run_auto_battle_with_multiplier(data_root, 1U, 0x1234ABCDU);
    const auto b4 = run_auto_battle_with_multiplier(data_root, 4U, 0x1234ABCDU);
    OL_CHECK(b1.tick_advances > 10);
    OL_CHECK(b1.boosted_ticks > 0);
    OL_CHECK(b1.tick_advances == b4.tick_advances);
    OL_CHECK(b1.boosted_ticks == b4.boosted_ticks);
    OL_CHECK(b1.outcome == b4.outcome);
    OL_CHECK(b1.player_hp == b4.player_hp);
    OL_CHECK(b1.player_mp == b4.player_mp);
    OL_CHECK(b1.player_exp == b4.player_exp);
    OL_CHECK(b1.player_level == b4.player_level);
    OL_CHECK(b1.random_seed == b4.random_seed);
    OL_CHECK(b4.real_elapsed < b1.real_elapsed);

    const auto run_scene_script = [&](const std::uint32_t multiplier) {
        const auto save_root = std::filesystem::temp_directory_path() / "openlegend_speed_scene";
        std::filesystem::remove_all(save_root);
        std::filesystem::create_directories(save_root);
        LegacyGameRuntime runtime{
            data_root, save_root, 0x55AA1234U, GameResolution{426, 320}};
        OL_CHECK(runtime.valid());
        Access::enter_new_game_name_entry(runtime);
        OL_CHECK(Access::start_scene(runtime, 0));

        const auto t0 = std::chrono::steady_clock::time_point{};
        ScaledGameClock clock{t0};
        SteadyBiosTickSource bios{clock};
        SteadyFadeFrameSource fade{clock, 14ms};
        auto now = t0;
        std::uint32_t last_tick = bios.tick_at(now);
        int ticks = 0;
        int boosted_ticks = 0;
        int dialog_acks = 0;
        bool event_started = false;
        for (int iter = 0; iter < 5000; ++iter) {
            auto* ss = Access::scene_session(runtime);
            if (ss == nullptr) {
                break;
            }
            if (!event_started &&
                ss->pending().kind == openlegend::scene::SceneStepKind::stay &&
                !runtime.uses_fade_frame_clock()) {
                event_started = true;
                Access::start_event_on_scene(runtime, 2, 0);
                continue;
            }
            if (event_started &&
                ss->pending().kind == openlegend::scene::SceneStepKind::stay &&
                !runtime.uses_fade_frame_clock()) {
                break;
            }
            if (ss->pending().kind == openlegend::scene::SceneStepKind::dialogue ||
                ss->pending().kind == openlegend::scene::SceneStepKind::notice ||
                ss->pending().kind == openlegend::scene::SceneStepKind::wait_key) {
                OL_CHECK(!runtime.allows_speed_boost());
                static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
                ++dialog_acks;
            } else if (ss->pending().kind == openlegend::scene::SceneStepKind::question) {
                OL_CHECK(!runtime.allows_speed_boost());
                static_cast<void>(runtime.handle_key(static_cast<std::uint8_t>('N'), false, false));
                ++dialog_acks;
            }
            const bool boost_allowed = runtime.allows_speed_boost();
            const auto eff = boost_allowed ? multiplier : 1U;
            if (boost_allowed) {
                ++boosted_ticks;
            }
            clock.set_multiplier(eff, now);
            const bool is_fade = runtime.uses_fade_frame_clock();
            if (is_fade) {
                const auto wait_ns = fade.time_until_next_tick_at(now);
                now += std::max<std::chrono::nanoseconds>(wait_ns, 1us);
            } else {
                const auto wait_ns = bios.time_until_next_tick_at(now);
                now += std::max<std::chrono::nanoseconds>(wait_ns, 1us);
            }
            const auto cur_tick = bios.tick_at(now);
            if (!is_fade && cur_tick == last_tick) {
                continue;
            }
            last_tick = cur_tick;
            runtime.advance(cur_tick);
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick(cur_tick);
            ++ticks;
        }
        const auto pos = runtime.current_map_position();
        const auto dir = runtime.current_facing_direction();
        const auto seed = Access::random_state(runtime).state();
        std::filesystem::remove_all(save_root);
        return std::tuple{pos, dir, seed, ticks, boosted_ticks, dialog_acks, now - t0};
    };

    const auto [p1, d1, s1, t1, bt1, a1, r1] = run_scene_script(1U);
    const auto [p4, d4, s4, t4, bt4, a4, r4] = run_scene_script(4U);
    OL_CHECK(bt1 > 0);
    OL_CHECK(p1 == p4);
    OL_CHECK(d1 == d4);
    OL_CHECK(s1 == s4);
    OL_CHECK(t1 == t4);
    OL_CHECK(bt1 == bt4);
    OL_CHECK(a1 == a4);
    OL_CHECK(r4 < r1);
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_scaled_game_clock_and_tick_sources();
    test_speed_boost_controller_and_real_time_holds();
    test_weather_and_motion_and_fade_scaling(data_root);
    test_allowed_and_forbidden_states(data_root);
    test_battle_and_scene_determinism_1x_vs_4x(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
