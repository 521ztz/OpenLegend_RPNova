#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/settings_menu.hpp"
#include "openlegend/ui/settings_menu_renderer.hpp"
#include "openlegend/ui/title_menu.hpp"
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

    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        finish_title_startup(runtime);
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
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session) noexcept {
        runtime.scene_session_ = std::move(session);
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static ui::TitleMenuController& title_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_;
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::DeathMenuController& death_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.death_menu_;
    }

    static ui::SettingsMenuController& settings_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.settings_menu_;
    }

    static ui::ModernUiRenderer& modern_ui(LegacyGameRuntime& runtime) noexcept {
        return runtime.modern_ui_renderer_;
    }

    static const compat::LegacyPalette& palette(const LegacyGameRuntime& runtime) noexcept {
        return runtime.startup_resources_.palette();
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.view_ = view;
    }

    static void set_scene_question_presented(
        LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.scene_question_presented_ = presented;
    }

    static void set_death_menu_active(
        LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.scene_death_menu_active_ = active;
    }

    static void set_scene_scripted_motion(
        LegacyGameRuntime& runtime, const bool scripted) noexcept {
        runtime.scene_motion_scripted_ = scripted;
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection dir) {
        return runtime.start_world_motion(dir);
    }

    static void start_scene_motion(
        LegacyGameRuntime& runtime, const scene::SceneDirection dir) {
        runtime.start_scene_motion(dir);
    }

    static void begin_fade_effect(LegacyGameRuntime& runtime) {
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::fade_to_black, 1U);
    }

    static bool start_battle(
        LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
    }

    static void set_pending_io(LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.pending_io_ = active
            ? LegacyGameRuntime::PendingIo::save
            : LegacyGameRuntime::PendingIo::none;
    }

    static void set_pending_menu_item_dispatch(
        LegacyGameRuntime& runtime, const bool active) {
        if (active) {
            runtime.pending_menu_item_dispatch_ = ui::GameMenuResult{
                ui::GameMenuCommand::items, 0U, 0U};
        } else {
            runtime.pending_menu_item_dispatch_.reset();
        }
    }

    static void set_menu_item_temp_state(
        LegacyGameRuntime& runtime,
        const bool stage_presented,
        const bool seed_pending_slot) noexcept {
        runtime.game_menu_item_stage_presented_ = stage_presented;
        if (seed_pending_slot) {
            runtime.pending_menu_item_slot_ = 0U;
            runtime.pending_menu_item_id_ = 1;
            runtime.pending_menu_item_role_ = 0;
        } else {
            runtime.pending_menu_item_slot_.reset();
            runtime.pending_menu_item_id_.reset();
            runtime.pending_menu_item_role_.reset();
        }
    }

    static bool menu_item_temp_cleared(const LegacyGameRuntime& runtime) noexcept {
        return !runtime.pending_menu_item_slot_.has_value() &&
            !runtime.pending_menu_item_id_.has_value() &&
            !runtime.pending_menu_item_role_.has_value() &&
            !runtime.pending_menu_item_effect_.has_value() &&
            !runtime.pending_menu_item_dispatch_.has_value() &&
            !runtime.game_menu_items_presented_ &&
            !runtime.game_menu_item_stage_presented_;
    }

    static void set_world_menu_item_event_active(
        LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.world_menu_item_event_active_ = active;
    }

    static void set_scene_leave_event_active(
        LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.scene_leave_event_phase_ = active
            ? LegacyGameRuntime::SceneLeaveEventPhase::pre_script_present
            : LegacyGameRuntime::SceneLeaveEventPhase::none;
    }

    static void set_scene_shop_presented(
        LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.scene_shop_presented_ = presented;
    }
};

}  // namespace openlegend::app

namespace {

using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::compat::GamepadButton;
using openlegend::compat::HostKey;
using openlegend::input::DpadMode;
using openlegend::input::GamepadSettings;
using openlegend::input::GamepadSettingsLocks;
using openlegend::input::GamepadSpecialAction;
using openlegend::input::GamepadYesNoController;
using openlegend::input::IsometricMoveController;
using openlegend::input::LegacyKeyboard;
using namespace openlegend::input;

NODISCARD std::string read_file_text(const std::filesystem::path& path) {
    std::ifstream input{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

struct TestPipeline {
    LegacyGameRuntime& game;
    GamepadYesNoController gamepad;
    IsometricMoveController iso_move;
    LegacyKeyboard keyboard;
    std::chrono::steady_clock::time_point now{};

    explicit TestPipeline(LegacyGameRuntime& runtime) : game(runtime) {
        sync();
    }

    void sync() noexcept {
        const auto& s = game.gamepad_settings();
        iso_move.set_wall_slide_enabled(s.wall_slide_enabled);
        iso_move.set_dpad_mode(s.dpad_mode);
        gamepad.set_swap_ab(s.swap_ab);
        gamepad.set_settings_menu_open(game.view() == LegacyGameView::settings);
        gamepad.set_start_allowed(game.can_open_settings_menu());
        gamepad.set_game_menu_close_allowed(game.can_close_game_menu_from_start());
        gamepad.set_walking_cancel_suppressed(game.gamepad_cancel_suppressed_in_walking());
        const auto prompt = game.awaiting_delete_confirmation()
            ? YesNoPromptMode::delete_confirmation
            : game.awaiting_yes_no()
                ? YesNoPromptMode::standard
                : YesNoPromptMode::none;
        gamepad.sync_prompt_mode(prompt, now);
        game.set_gamepad_prompt_mode(true, gamepad.swap_ab());
    }

    void dispatch_special_actions() {
        for (const auto special : gamepad.take_special_actions()) {
            if (special == GamepadSpecialAction::open_settings_menu) {
                static_cast<void>(game.open_settings_menu());
            } else if (special == GamepadSpecialAction::close_settings_menu) {
                static_cast<void>(game.close_settings_menu_action());
            } else if (special == GamepadSpecialAction::open_game_menu) {
                static_cast<void>(game.open_game_menu_from_start());
            } else if (special == GamepadSpecialAction::close_game_menu) {
                static_cast<void>(game.close_game_menu_from_start());
            } else if (special == GamepadSpecialAction::toggle_status_items) {
                static_cast<void>(game.toggle_quick_status_items());
            }
        }
    }

    void step_runtime_frame(const std::chrono::milliseconds dt = std::chrono::milliseconds{27}) {
        now += dt;
        if (game.motion_active()) {
            game.advance_motion(dt);
        }
        const auto hold_actions = gamepad.poll_hold(now);
        for (const auto& action : hold_actions) {
            if (action.pressed) {
                keyboard.handle_host_key(action.key, true);
                keyboard.clear_last_key();
            } else {
                keyboard.handle_host_key(action.key, false);
            }
        }
        dispatch_special_actions();
        sync();
        game.set_scene_input_states(
            keyboard.down(legacy_key::enter) || keyboard.down(legacy_key::space) ||
                keyboard.down(legacy_key::keypad_insert),
            keyboard.edge(legacy_key::escape),
            keyboard.edge(legacy_key::weather_toggle));
        if (!game.motion_active()) {
            game.advance();
        }
        // Mirror LegacyRuntimeLoop: after_advance() syncs start_allowed BEFORE present/finish.
        sync();
        static_cast<void>(game.render());
        game.finish_presented_tick();
        switch (game.take_scene_input_reset_request()) {
        case openlegend::scene::SceneInputReset::confirmation_group:
            keyboard.clear_confirmation_states();
            break;
        case openlegend::scene::SceneInputReset::main_ui_edge:
            keyboard.consume_edge(legacy_key::escape);
            break;
        case openlegend::scene::SceneInputReset::weather_disable_edge:
            keyboard.consume_edge(legacy_key::weather_toggle);
            break;
        case openlegend::scene::SceneInputReset::none:
            break;
        }
        sync();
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
        case openlegend::scene::SceneInputReset::confirmation_group:
            keyboard.clear_confirmation_states();
            break;
        case openlegend::scene::SceneInputReset::main_ui_edge:
            keyboard.consume_edge(legacy_key::escape);
            break;
        case openlegend::scene::SceneInputReset::weather_disable_edge:
            keyboard.consume_edge(legacy_key::weather_toggle);
            break;
        case openlegend::scene::SceneInputReset::none:
            break;
        }
        now += std::chrono::milliseconds{16};
        sync();
    }

    void press_button_down(const GamepadButton button) {
        sync();
        const auto actions = gamepad.handle_button(button, true, false, now);
        for (const auto& action : actions) {
            if (action.pressed) {
                keyboard.handle_host_key(action.key, true);
                const auto translated = keyboard.last_key();
                const bool defer_world =
                    translated == legacy_key::escape && game.view() == LegacyGameView::world;
                const bool defer_scene = game.scene_loop_uses_key_states() &&
                    (translated == legacy_key::escape ||
                     translated == legacy_key::enter ||
                     translated == legacy_key::space ||
                     translated == legacy_key::keypad_insert);
                if (translated != 0U && !defer_world && !defer_scene &&
                    !game.battle_menu_uses_key_states()) {
                    const auto reset = game.handle_key(translated, false, false);
                    if (reset == openlegend::app::LegacyKeyStateReset::edge) {
                        keyboard.consume_edge(translated);
                    } else if (reset == openlegend::app::LegacyKeyStateReset::translated) {
                        keyboard.clear_state(translated);
                    } else if (translated == legacy_key::escape) {
                        keyboard.consume_edge(legacy_key::escape);
                    }
                }
                keyboard.clear_last_key();
            } else {
                keyboard.handle_host_key(action.key, false);
            }
        }
        for (const auto special : gamepad.take_special_actions()) {
            if (special == GamepadSpecialAction::open_settings_menu) {
                static_cast<void>(game.open_settings_menu());
            } else if (special == GamepadSpecialAction::close_settings_menu) {
                static_cast<void>(game.close_settings_menu_action());
            } else if (special == GamepadSpecialAction::open_game_menu) {
                static_cast<void>(game.open_game_menu_from_start());
            } else if (special == GamepadSpecialAction::close_game_menu) {
                static_cast<void>(game.close_game_menu_from_start());
            } else if (special == GamepadSpecialAction::toggle_status_items) {
                static_cast<void>(game.toggle_quick_status_items());
            }
        }
        sync();
    }

    void release_button(const GamepadButton button) {
        now += std::chrono::milliseconds{10};
        const auto actions = gamepad.handle_button(button, false, false, now);
        for (const auto& action : actions) {
            keyboard.handle_host_key(action.key, false);
        }
        for (const auto special : gamepad.take_special_actions()) {
            if (special == GamepadSpecialAction::open_settings_menu) {
                static_cast<void>(game.open_settings_menu());
            } else if (special == GamepadSpecialAction::close_settings_menu) {
                static_cast<void>(game.close_settings_menu_action());
            } else if (special == GamepadSpecialAction::open_game_menu) {
                static_cast<void>(game.open_game_menu_from_start());
            } else if (special == GamepadSpecialAction::close_game_menu) {
                static_cast<void>(game.close_game_menu_from_start());
            } else if (special == GamepadSpecialAction::toggle_status_items) {
                static_cast<void>(game.toggle_quick_status_items());
            }
        }
        sync();
    }

    void hold_button(const GamepadButton button, const std::chrono::milliseconds duration) {
        press_button_down(button);
        now += duration;
        const auto hold_actions = gamepad.poll_hold(now);
        for (const auto& action : hold_actions) {
            if (action.pressed) {
                keyboard.handle_host_key(action.key, true);
                keyboard.clear_last_key();
            } else {
                keyboard.handle_host_key(action.key, false);
            }
        }
        for (const auto special : gamepad.take_special_actions()) {
            if (special == GamepadSpecialAction::open_settings_menu) {
                static_cast<void>(game.open_settings_menu());
            } else if (special == GamepadSpecialAction::close_settings_menu) {
                static_cast<void>(game.close_settings_menu_action());
            } else if (special == GamepadSpecialAction::open_game_menu) {
                static_cast<void>(game.open_game_menu_from_start());
            } else if (special == GamepadSpecialAction::close_game_menu) {
                static_cast<void>(game.close_game_menu_from_start());
            } else if (special == GamepadSpecialAction::toggle_status_items) {
                static_cast<void>(game.toggle_quick_status_items());
            }
        }
        sync();
        release_button(button);
        tick_frame();
    }

    void press(const GamepadButton button) {
        press_button_down(button);
        release_button(button);
        tick_frame();
    }
};

void test_open_close_title_world_scene(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_settings_open_close";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::finish_title_startup(runtime);
    TestPipeline pipe{runtime};

    // 1. Title main: short Start -> no reaction; long Start -> settings -> B / short Start closes.
    OL_CHECK(runtime.view() == LegacyGameView::title);
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::title);
    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::title);
    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::title);

    // 2. World: long Start -> B, long Start -> short Start, short Start -> game menu, gamepad B -> no menu!
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(!pipe.keyboard.edge(legacy_key::escape));
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::main);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    if (auto* ws = Access::world_session(runtime); ws != nullptr) {
        const int before_x = ws->world_x();
        const int before_y = ws->world_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        if (ws->world_x() == before_x && ws->world_y() == before_y) {
            static_cast<void>(runtime.handle_world_input(true, false, false, false, false));
            pipe.tick_frame();
        }
        OL_CHECK(ws->world_x() != before_x || ws->world_y() != before_y);
        OL_CHECK(runtime.view() == LegacyGameView::world);
    }

    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    pipe.tick_frame();
    OL_CHECK(runtime.view() == LegacyGameView::world);

    // External keyboard Esc still opens world main menu.
    OL_CHECK(runtime.handle_world_input(false, false, false, false, true));
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    // 3. Scene: Start uses SceneSession::tick(ui_requested), B and Start resume cleanly to stay;
    //    gamepad B while free in scene does NOT open menu or leave Esc edge.
    constexpr std::int16_t kHomeScene = 70;
    const auto pos = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    OL_CHECK(!pipe.keyboard.edge(legacy_key::escape));
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::main);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::open_ui);
    }
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::stay);
    }

    // External keyboard Esc still opens scene main menu.
    pipe.keyboard.handle_host_key(HostKey::escape, true);
    pipe.tick_frame();
    pipe.keyboard.handle_host_key(HostKey::escape, false);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::open_ui);
    }
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::stay);
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        OL_CHECK(ss->scene_y() != before_y);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
    }

    // Also long Start -> short Start in scene
    const auto pos2 = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos2.has_value());
    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::stay);
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.tick_frame();
        OL_CHECK(ss->scene_y() != before_y);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
    }

    std::filesystem::remove_all(save_root);
}

void test_mid_step_deferral(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_settings_defer";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root,
        save_root,
        12345U,
        openlegend::app::GameResolution{426, 320},
        NameInputMethod::legacy,
        std::chrono::milliseconds{100}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);

    // World mid-step deferral
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    const bool started = Access::start_world_motion(
        runtime, openlegend::world::WorldDirection::down) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::left) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::right) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::up);
    if (started && runtime.motion_active()) {
        OL_CHECK(runtime.toggle_settings_menu());
        OL_CHECK(runtime.view() == LegacyGameView::world);
        runtime.advance_motion(std::chrono::milliseconds{150});
        for (int i = 0; i < 8 && runtime.view() == LegacyGameView::world; ++i) {
            runtime.advance();
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
        }
        OL_CHECK(runtime.view() == LegacyGameView::settings);
        OL_CHECK(runtime.toggle_settings_menu());
        OL_CHECK(runtime.view() == LegacyGameView::world);
    }

    // Scene mid-step deferral
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    Access::start_scene_motion(runtime, openlegend::scene::SceneDirection::down);
    OL_CHECK(runtime.motion_active());
    OL_CHECK(runtime.toggle_settings_menu());
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    runtime.advance_motion(std::chrono::milliseconds{150});
    for (int i = 0; i < 16 && runtime.view() == LegacyGameView::scene; ++i) {
        runtime.advance();
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
    }
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    OL_CHECK(runtime.toggle_settings_menu());
    OL_CHECK(runtime.view() == LegacyGameView::scene);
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

    // Scene mid-step deferral for Start short-press (open_game_menu_from_start)
    const auto pos_menu = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos_menu.has_value());
    Access::start_scene_motion(runtime, openlegend::scene::SceneDirection::down);
    OL_CHECK(runtime.motion_active());
    OL_CHECK(runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    runtime.advance_motion(std::chrono::milliseconds{150});
    for (int i = 0; i < 16 && runtime.view() == LegacyGameView::scene; ++i) {
        runtime.advance();
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
    }
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::main);
    static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    // World mid-step deferral for Start short-press (open_game_menu_from_start)
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    const bool started_menu = Access::start_world_motion(
        runtime, openlegend::world::WorldDirection::down) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::left) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::right) ||
        Access::start_world_motion(runtime, openlegend::world::WorldDirection::up);
    if (started_menu && runtime.motion_active()) {
        OL_CHECK(runtime.open_game_menu_from_start());
        OL_CHECK(runtime.view() == LegacyGameView::world);
        runtime.advance_motion(std::chrono::milliseconds{150});
        for (int i = 0; i < 8 && runtime.view() == LegacyGameView::world; ++i) {
            runtime.advance();
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
        }
        OL_CHECK(runtime.view() == LegacyGameView::game_menu);
        static_cast<void>(runtime.handle_key(legacy_key::escape, false, false));
        OL_CHECK(runtime.view() == LegacyGameView::world);
    }

    std::filesystem::remove_all(save_root);
}

void test_forbidden_states_ignore_start(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_settings_forbidden";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::finish_title_startup(runtime);

    // Title load_slots & delete_confirmation
    auto& tm = Access::title_menu(runtime);
    (void)tm.handle_key(legacy_key::down);
    (void)tm.handle_key(legacy_key::enter);
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::load_slots);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::title);
    (void)tm.handle_key(legacy_key::delete_save);
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::delete_confirmation);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::title);

    // Name entry
    (void)tm.handle_key(legacy_key::no);
    (void)tm.handle_key(legacy_key::escape);
    OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::main);
    OL_CHECK(!runtime.open_game_menu_from_start());
    (void)tm.handle_key(legacy_key::up);
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::name_entry);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::name_entry);

    // Attributes (Y/N)
    Access::set_view(runtime, LegacyGameView::attributes);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::attributes);

    // World minimap open
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    OL_CHECK(runtime.gamepad_cancel_suppressed_in_walking());
    runtime.toggle_world_minimap();
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.gamepad_cancel_suppressed_in_walking());
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(runtime.view() == LegacyGameView::world);
    runtime.toggle_world_minimap();

    // Game menu screens (main, status, items, system, save/load)
    auto& gm = Access::game_menu(runtime);
    Access::set_view(runtime, LegacyGameView::game_menu);
    gm.set_context(openlegend::ui::GameMenuContext::world);
    gm.show_main();
    OL_CHECK(!runtime.toggle_settings_menu());
    gm.open_status_panel(false);
    OL_CHECK(!runtime.toggle_settings_menu());
    gm.open_items(false);
    OL_CHECK(!runtime.toggle_settings_menu());
    gm.show_main();
    (void)gm.handle_key(legacy_key::up);
    (void)gm.handle_key(legacy_key::enter);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);

    // Scene minimap open
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    runtime.toggle_world_minimap();
    OL_CHECK(!runtime.toggle_settings_menu());
    runtime.toggle_world_minimap();

    // Scene scripted motion
    Access::set_scene_scripted_motion(runtime, true);
    OL_CHECK(!runtime.toggle_settings_menu());
    Access::set_scene_scripted_motion(runtime, false);

    // Scene dialogue (script 2 starts with dialogue)
    auto dlg_session = Access::make_script_session(runtime, 0, 2, false);
    OL_CHECK(dlg_session != nullptr);
    if (dlg_session != nullptr) {
        OL_CHECK(dlg_session->pending().kind == openlegend::scene::SceneStepKind::dialogue);
        Access::set_scene_session(runtime, std::move(dlg_session));
        Access::set_view(runtime, LegacyGameView::scene);
        OL_CHECK(!runtime.toggle_settings_menu());
        OL_CHECK(!runtime.open_game_menu_from_start());
        OL_CHECK(!runtime.gamepad_cancel_suppressed_in_walking());
        OL_CHECK(runtime.view() == LegacyGameView::scene);
    }

    // Scene question (Y/N, script 931)
    auto q_session = Access::make_script_session(runtime, 0, 931, true);
    OL_CHECK(q_session != nullptr);
    if (q_session != nullptr) {
        OL_CHECK(q_session->pending().kind == openlegend::scene::SceneStepKind::question);
        Access::set_scene_session(runtime, std::move(q_session));
        Access::set_scene_question_presented(runtime, true);
        OL_CHECK(!runtime.toggle_settings_menu());
        OL_CHECK(!runtime.open_game_menu_from_start());
        OL_CHECK(!runtime.gamepad_cancel_suppressed_in_walking());
        OL_CHECK(runtime.view() == LegacyGameView::scene);
        Access::set_scene_question_presented(runtime, false);
    }

    // Scene death menu
    Access::set_death_menu_active(runtime, true);
    OL_CHECK(!runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_game_menu_from_start());
    OL_CHECK(!runtime.gamepad_cancel_suppressed_in_walking());
    Access::set_death_menu_active(runtime, false);

    // Battle
    if (Access::start_battle(runtime, 0)) {
        OL_CHECK(runtime.view() == LegacyGameView::battle);
        OL_CHECK(!runtime.toggle_settings_menu());
        OL_CHECK(!runtime.open_game_menu_from_start());
        OL_CHECK(!runtime.gamepad_cancel_suppressed_in_walking());
        OL_CHECK(runtime.view() == LegacyGameView::battle);
    }

    std::filesystem::remove_all(save_root);
}

void test_switches_persistence_locks_swap_release_and_error(
    const std::filesystem::path& data_root) {
    using namespace openlegend::app;
    const auto dir = std::filesystem::temp_directory_path() / "openlegend_settings_persist";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto user_toml = dir / kConfigurationFilename;
    const auto default_toml = dir / kDefaultConfigurationFilename;
    const std::string user_content = "# keep me\n[window]\nwidth = 960\n";
    {
        std::ofstream out{user_toml, std::ios::binary};
        out << user_content;
    }
    {
        std::ofstream out{default_toml, std::ios::binary};
        out << "[window]\nwidth = 1280\nheight = 960\nmaximized = false\n"
            << "[mods.'mods/original.toml']\nlast_slot = 7\n";
    }

    LegacyGameRuntime runtime{
        data_root, dir, 12345U, GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    runtime.configure_gamepad_settings({}, {}, default_toml);
    Access::finish_title_startup(runtime);

    TestPipeline pipe{runtime};
    pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
    OL_CHECK(runtime.view() == LegacyGameView::settings);

    // Toggle wall_slide (row 1) via Down + Right
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(legacy_key::right, false, false));
    OL_CHECK(!runtime.gamepad_settings().wall_slide_enabled);
    OL_CHECK(!runtime.settings_save_failed());
    pipe.sync();
    OL_CHECK(!pipe.iso_move.wall_slide_enabled());

    // Toggle dpad_mode (row 2) via Down + Left
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(legacy_key::left, false, false));
    OL_CHECK(runtime.gamepad_settings().dpad_mode == DpadMode::isometric_8way);
    pipe.sync();
    OL_CHECK(pipe.iso_move.dpad_mode() == DpadMode::isometric_8way);

    // Move to row 3 (A/B swap) and hold physical A (south) while toggling!
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    pipe.press_button_down(GamepadButton::south);
    // Value toggled in settings, but active swap_ab MUST stay false until all buttons released!
    OL_CHECK(runtime.gamepad_settings().swap_ab);
    OL_CHECK(!pipe.gamepad.swap_ab());
    OL_CHECK(pipe.gamepad.has_pending_swap_ab());
    OL_CHECK(runtime.yes_no_prompt_style() == openlegend::text::YesNoPromptStyle::gamepad_ab);

    // Press physical B (east) while A still held: still acts as old B (close)!
    // Just check confirm/cancel mapping directly without closing settings:
    OL_CHECK(pipe.gamepad.confirm_button() == GamepadButton::south);
    OL_CHECK(pipe.gamepad.cancel_button() == GamepadButton::east);

    // Release A: now swap_ab becomes active and Y/N prompt text flips to B=yes/A=no!
    pipe.release_button(GamepadButton::south);
    OL_CHECK(pipe.gamepad.swap_ab());
    OL_CHECK(!pipe.gamepad.has_pending_swap_ab());
    OL_CHECK(pipe.gamepad.confirm_button() == GamepadButton::east);
    OL_CHECK(pipe.gamepad.cancel_button() == GamepadButton::south);
    OL_CHECK(runtime.yes_no_prompt_style() == openlegend::text::YesNoPromptStyle::gamepad_ba);

    // Move to row 4 (L2 speed multiplier): default 3 -> right 4 -> right 2 -> left 4 -> enter 2 -> right 3.
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 3U);
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    OL_CHECK(Access::settings_menu(runtime).selection() == 4U);
    static_cast<void>(runtime.handle_key(legacy_key::right, false, false));
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 4U);
    static_cast<void>(runtime.handle_key(legacy_key::right, false, false));
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 2U);
    static_cast<void>(runtime.handle_key(legacy_key::left, false, false));
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 4U);
    static_cast<void>(runtime.handle_key(legacy_key::enter, false, false));
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 2U);
    // Wrap down -> row 0 and up -> row 4.
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    OL_CHECK(Access::settings_menu(runtime).selection() == 0U);
    static_cast<void>(runtime.handle_key(legacy_key::up, false, false));
    OL_CHECK(Access::settings_menu(runtime).selection() == 4U);

    // Verify openlegend.default.toml retained all 4 switches + last_slot + window,
    // and openlegend.toml was untouched.
    OL_CHECK(read_file_text(user_toml) == user_content);
    const auto reloaded = load_runtime_configuration(
        {},
        user_toml,
        dir,
        dir,
        RuntimeConfigurationDefaults{
            dir / "logs" / "test.log",
            openlegend::diagnostics::LogLevel::info,
            WindowSize{960, 600},
            std::chrono::milliseconds{500},
            std::chrono::milliseconds{500},
            std::chrono::milliseconds{55},
            std::chrono::milliseconds{14},
            GameResolution{426, 320}});
    OL_CHECK(!reloaded.gamepad.values.wall_slide_enabled);
    OL_CHECK(reloaded.gamepad.values.dpad_mode == DpadMode::isometric_8way);
    OL_CHECK(reloaded.gamepad.values.swap_ab);
    OL_CHECK(reloaded.gamepad.values.speed_multiplier == 2U);
    OL_CHECK(reloaded.window.size.height == 960);

    const auto loaded_default = load_gamepad_configuration(default_toml);
    OL_CHECK(!loaded_default.values.wall_slide_enabled);
    OL_CHECK(loaded_default.values.dpad_mode == DpadMode::isometric_8way);
    OL_CHECK(loaded_default.values.swap_ab);
    OL_CHECK(loaded_default.values.speed_multiplier == 2U);
    OL_CHECK(read_file_text(default_toml).find("last_slot = 7") != std::string::npos);

    // Locked item cannot be changed.
    GamepadSettingsLocks locks{};
    locks.wall_slide = true;
    locks.speed_multiplier = true;
    runtime.configure_gamepad_settings(
        GamepadSettings{true, DpadMode::legacy_4way, false, 3U}, locks, default_toml);
    Access::settings_menu(runtime).open();
    static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::down));
    OL_CHECK(Access::settings_menu(runtime).handle_key(legacy_key::enter) ==
        openlegend::ui::SettingsMenuCommand::locked_attempt);
    OL_CHECK(runtime.gamepad_settings().wall_slide_enabled);
    static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::down));
    static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::down));
    static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::down));
    OL_CHECK(Access::settings_menu(runtime).selection() == 4U);
    OL_CHECK(Access::settings_menu(runtime).handle_key(legacy_key::right) ==
        openlegend::ui::SettingsMenuCommand::locked_attempt);
    OL_CHECK(runtime.gamepad_settings().speed_multiplier == 3U);

    // Locked display resolution cannot be changed.
    runtime.configure_display_settings(GameResolution{426, 320}, true, default_toml);
    Access::settings_menu(runtime).open();
    OL_CHECK(Access::settings_menu(runtime).handle_key(legacy_key::right) ==
        openlegend::ui::SettingsMenuCommand::locked_attempt);
    OL_CHECK(Access::settings_menu(runtime).display_width() == 426);
    OL_CHECK(Access::settings_menu(runtime).display_height() == 320);

    // Write failure keeps in-memory setting active, flags save_error, and does not crash.
    runtime.configure_gamepad_settings({}, {}, dir);
    Access::settings_menu(runtime).open();
    static_cast<void>(runtime.handle_key(legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(legacy_key::right, false, false));
    OL_CHECK(!runtime.gamepad_settings().wall_slide_enabled);
    OL_CHECK(runtime.settings_save_failed());

    std::filesystem::remove_all(dir);
}

void test_big5_encoding_and_rendering(const std::filesystem::path& data_root) {
    namespace ss = openlegend::ui::settings_strings;
    for (const auto text : {
             ss::title,
             ss::hint_ab,
             ss::hint_ba,
             ss::display_resolution_label,
             ss::wall_slide_label,
             ss::dpad_mode_label,
             ss::swap_ab_label,
             ss::speed_multiplier_label,
             ss::value_on,
             ss::value_off,
             ss::dpad_legacy,
             ss::dpad_8way,
             ss::speed_2x,
             ss::speed_3x,
             ss::speed_4x,
             ss::locked_suffix,
             ss::locked_display_suffix,
             ss::save_error_notice,
             ss::resolution_error_notice,
             ss::version_prefix,
             ss::left_arrow,
             ss::right_arrow,
         }) {
        const auto encoded = openlegend::text::encode_big5(text);
        OL_CHECK(encoded.has_value());
    }

    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_settings_render";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    for (const auto res : {
             openlegend::app::GameResolution{426, 320},
             openlegend::app::GameResolution{640, 480},
             openlegend::app::GameResolution{640, 360},
             openlegend::app::GameResolution{320, 200},
         }) {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, res};
        OL_CHECK(runtime.valid());
        runtime.set_build_version_label("0617435 2026-12-23 11:00");
        GamepadSettingsLocks locks{};
        locks.swap_ab = true;
        runtime.configure_gamepad_settings(
            GamepadSettings{true, DpadMode::isometric_8way, false, 3U}, locks, {});
        Access::finish_title_startup(runtime);
        OL_CHECK(runtime.toggle_settings_menu());
        Access::settings_menu(runtime).set_save_error(true);
        OL_CHECK(runtime.render());
        openlegend::render::RgbaFramebuffer rgba_fb;
        OL_CHECK(rgba_fb.set_dimensions(res.width, res.height, 1));
        OL_CHECK(runtime.render_modern_ui(rgba_fb));
    }

    if (const char* out_env = std::getenv("OPENLEGEND_SETTINGS_L2_SCREENSHOT_DIR");
        out_env != nullptr && out_env[0] != '\0') {
        const std::filesystem::path out_dir{out_env};
        std::filesystem::create_directories(out_dir);
        const auto write_ppm = [&](const std::filesystem::path& path,
                                   LegacyGameRuntime& runtime,
                                   const openlegend::app::GameResolution res) {
            OL_CHECK(runtime.render());
            const auto nova_vp = openlegend::compat::proportional_viewport(
                1280, 960, res.width, res.height);
            const int scale = nova_vp.presentation_scale;
            openlegend::render::RgbaFramebuffer ui;
            OL_CHECK(ui.set_dimensions(res.width, res.height, scale));
            ui.clear({0U, 0U, 0U, 0U});
            OL_CHECK(runtime.render_modern_ui(ui));
            const auto& indexed = runtime.framebuffer();
            const auto& pal = indexed.palette();
            const int out_w = res.width * scale;
            const int out_h = res.height * scale;
            std::ofstream out{path, std::ios::binary};
            OL_CHECK(out.good());
            out << "P6\n" << out_w << ' ' << out_h << "\n255\n";
            for (int y = 0; y < out_h; ++y) {
                const int src_y = std::min(res.height - 1, y / scale);
                const auto* ui_row = ui.row(y);
                for (int x = 0; x < out_w; ++x) {
                    const int src_x = std::min(res.width - 1, x / scale);
                    const auto idx = indexed.pixels()[
                        static_cast<std::size_t>(src_y) * static_cast<std::size_t>(res.width) +
                        static_cast<std::size_t>(src_x)];
                    const auto base = pal[idx];
                    const std::size_t ui_i = static_cast<std::size_t>(x) * 4U;
                    const int ur = ui_row[ui_i + 0U];
                    const int ug = ui_row[ui_i + 1U];
                    const int ub = ui_row[ui_i + 2U];
                    const int ua = ui_row[ui_i + 3U];
                    // Premultiplied alpha over opaque base frame.
                    const int inv = 255 - ua;
                    const auto r = static_cast<unsigned char>(
                        std::min(255, ur + (static_cast<int>(base.red) * inv) / 255));
                    const auto g = static_cast<unsigned char>(
                        std::min(255, ug + (static_cast<int>(base.green) * inv) / 255));
                    const auto b = static_cast<unsigned char>(
                        std::min(255, ub + (static_cast<int>(base.blue) * inv) / 255));
                    out.put(static_cast<char>(r));
                    out.put(static_cast<char>(g));
                    out.put(static_cast<char>(b));
                }
            }
        };
        for (const auto res : {
                 openlegend::app::GameResolution{426, 320},
                 openlegend::app::GameResolution{640, 480},
                 openlegend::app::GameResolution{640, 360},
             }) {
            const std::string tag =
                std::to_string(res.width) + "x" + std::to_string(res.height);
            {
                LegacyGameRuntime runtime{data_root, save_root, 12345U, res};
                OL_CHECK(runtime.valid());
                runtime.set_gamepad_prompt_mode(true, false);
                runtime.set_build_version_label("");
                Access::finish_title_startup(runtime);
                OL_CHECK(runtime.toggle_settings_menu());
                static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::up));
                write_ppm(out_dir / ("settings_" + tag + "_normal.ppm"), runtime, res);
            }
            {
                LegacyGameRuntime runtime{data_root, save_root, 12345U, res};
                OL_CHECK(runtime.valid());
                runtime.set_gamepad_prompt_mode(true, false);
                runtime.set_build_version_label("l2-preview 2026-12-25");
                GamepadSettingsLocks locks{};
                locks.speed_multiplier = true;
                runtime.configure_gamepad_settings(
                    GamepadSettings{true, DpadMode::isometric_8way, false, 4U}, locks, {});
                Access::finish_title_startup(runtime);
                OL_CHECK(runtime.toggle_settings_menu());
                Access::settings_menu(runtime).set_save_error(true);
                static_cast<void>(Access::settings_menu(runtime).handle_key(legacy_key::up));
                write_ppm(out_dir / ("settings_" + tag + "_locked_error.ppm"), runtime, res);
            }
        }
    }

    std::filesystem::remove_all(save_root);
}

}  // namespace

void test_scene_start_survives_idle_loop_frames(const std::filesystem::path& data_root) {
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_scene_start_idle";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root,
        save_root,
        12345U,
        openlegend::app::GameResolution{426, 320},
        NameInputMethod::legacy,
        std::chrono::milliseconds{100}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    TestPipeline pipe{runtime};

    constexpr std::int16_t kHomeScene = 70;
    const auto pos = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    // Let the scene run through real stay -> present -> stay idle loop cycles.
    for (int i = 0; i < 6; ++i) {
        pipe.step_runtime_frame();
    }

    // 1. Short press Start across multiple stay<->present frames opens game_menu.
    pipe.press_button_down(GamepadButton::start);
    for (int i = 0; i < 4; ++i) {
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
    }
    pipe.release_button(GamepadButton::start);
    pipe.step_runtime_frame(std::chrono::milliseconds{27});
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    OL_CHECK(Access::game_menu(runtime).screen() == openlegend::ui::GameMenuScreen::main);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::open_ui);
    }
    pipe.press(GamepadButton::east);
    pipe.step_runtime_frame(std::chrono::milliseconds{27});
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        const int before_x = ss->scene_x();
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
        pipe.step_runtime_frame(std::chrono::milliseconds{150});
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
        OL_CHECK(ss->scene_x() != before_x || ss->scene_y() != before_y);
    }

    // 2. Long press Start 0.6s across stay<->present frames opens settings.
    const auto pos2 = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos2.has_value());
    for (int i = 0; i < 4; ++i) {
        pipe.step_runtime_frame();
    }
    pipe.press_button_down(GamepadButton::start);
    for (int i = 0; i < 25; ++i) {
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
    }
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::open_ui);
    }
    // Releasing Start after settings opened must NOT close settings or reopen menu.
    pipe.release_button(GamepadButton::start);
    pipe.step_runtime_frame(std::chrono::milliseconds{27});
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::east);
    pipe.step_runtime_frame(std::chrono::milliseconds{27});
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        const int before_x = ss->scene_x();
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
        pipe.step_runtime_frame(std::chrono::milliseconds{150});
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
        OL_CHECK(ss->scene_x() != before_x || ss->scene_y() != before_y);
    }

    // 3. Walking in scene: short press & long press defer until step finishes.
    const auto pos3 = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos3.has_value());
    Access::start_scene_motion(runtime, openlegend::scene::SceneDirection::down);
    OL_CHECK(runtime.motion_active());
    pipe.press_button_down(GamepadButton::start);
    pipe.step_runtime_frame(std::chrono::milliseconds{30});
    pipe.release_button(GamepadButton::start);
    for (int i = 0; i < 12 && runtime.view() == LegacyGameView::scene; ++i) {
        pipe.step_runtime_frame(std::chrono::milliseconds{30});
    }
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    pipe.press(GamepadButton::east);
    pipe.step_runtime_frame(std::chrono::milliseconds{27});
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    const auto pos4 = Access::enter_scene_at_walkable(
        runtime, kHomeScene, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos4.has_value());
    Access::start_scene_motion(runtime, openlegend::scene::SceneDirection::down);
    OL_CHECK(runtime.motion_active());
    pipe.press_button_down(GamepadButton::start);
    for (int i = 0; i < 25; ++i) {
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
    }
    pipe.release_button(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::settings);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    // 4. Dialogue, question, fade transition, and battle still ignore Start.
    Access::begin_fade_effect(runtime);
    pipe.press_button_down(GamepadButton::start);
    for (int i = 0; i < 25; ++i) {
        pipe.step_runtime_frame(std::chrono::milliseconds{27});
    }
    pipe.release_button(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    Access::clear_effects(runtime);

    auto dlg = Access::make_script_session(runtime, 0, 2, false);
    if (dlg != nullptr) {
        Access::set_scene_session(runtime, std::move(dlg));
        Access::set_view(runtime, LegacyGameView::scene);
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
        pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
        OL_CHECK(runtime.view() == LegacyGameView::scene);
    }
    auto q = Access::make_script_session(runtime, 0, 931, true);
    if (q != nullptr) {
        Access::set_scene_session(runtime, std::move(q));
        Access::set_scene_question_presented(runtime, true);
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == LegacyGameView::scene);
        Access::set_scene_question_presented(runtime, false);
    }
    if (Access::start_battle(runtime, 0)) {
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == LegacyGameView::battle);
        pipe.hold_button(GamepadButton::start, std::chrono::milliseconds{600});
        OL_CHECK(runtime.view() == LegacyGameView::battle);
    }

    std::filesystem::remove_all(save_root);
}

void test_start_closes_all_game_menu_layers(const std::filesystem::path& data_root) {
    using openlegend::ui::GameMenuItemConfirmation;
    using openlegend::ui::GameMenuItemTargetKind;
    using openlegend::ui::GameMenuNotice;
    using openlegend::ui::GameMenuScreen;

    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_start_close_all_layers";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    TestPipeline pipe{runtime};

    const auto verify_close_from = [&](const LegacyGameView origin,
                                       const auto& setup_fn) {
        if (origin == LegacyGameView::scene) {
            const auto pos = Access::enter_scene_at_walkable(
                runtime, 70, openlegend::scene::SceneDirection::down);
            OL_CHECK(pos.has_value());
            pipe.step_runtime_frame(std::chrono::milliseconds{27});
        } else {
            OL_CHECK(runtime.view() == LegacyGameView::world);
        }
        // Open menu via short press Start.
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == LegacyGameView::game_menu);
        setup_fn();
        pipe.sync();
        OL_CHECK(runtime.can_close_game_menu_from_start());

        // Single Start press closes ALL layers immediately.
        pipe.press_button_down(GamepadButton::start);
        OL_CHECK(runtime.view() == origin);
        OL_CHECK(runtime.running());
        OL_CHECK(Access::game_menu(runtime).screen() == GameMenuScreen::main);
        OL_CHECK(Access::game_menu(runtime).selection() == 0U);
        OL_CHECK(!Access::game_menu(runtime).quick_opened());
        OL_CHECK(Access::menu_item_temp_cleared(runtime));
        if (origin == LegacyGameView::scene) {
            pipe.step_runtime_frame(std::chrono::milliseconds{27});
            if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
                OL_CHECK(ss->pending().kind == openlegend::scene::SceneStepKind::stay);
            }
        }
        // Holding past 0.6s must NOT open settings; releasing must NOT reopen menu.
        pipe.now += std::chrono::milliseconds{700};
        OL_CHECK(pipe.gamepad.poll_hold(pipe.now).empty());
        OL_CHECK(pipe.gamepad.take_special_actions().empty());
        OL_CHECK(runtime.view() == origin);
        pipe.release_button(GamepadButton::start);
        pipe.tick_frame();
        OL_CHECK(runtime.view() == origin);

        // Next open starts cleanly at main.
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == LegacyGameView::game_menu);
        OL_CHECK(Access::game_menu(runtime).screen() == GameMenuScreen::main);
        pipe.press(GamepadButton::start);
        OL_CHECK(runtime.view() == origin);
    };

    auto& gm = Access::game_menu(runtime);
    // Test EVERY sub-screen in world (and representative full set in scene).
    verify_close_from(LegacyGameView::world, [&] { gm.show_main(); });
    verify_close_from(LegacyGameView::world, [&] { gm.open_items(false); });
    verify_close_from(LegacyGameView::world, [&] { gm.open_items(true); });
    verify_close_from(LegacyGameView::world, [&] { gm.open_status_panel(false); });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::enter));  // medicine source
    });
    verify_close_from(LegacyGameView::world, [&] {
        gm.begin_item_target_selection(GameMenuItemTargetKind::consumable);
        Access::set_menu_item_temp_state(runtime, true, true);
    });
    verify_close_from(LegacyGameView::world, [&] {
        gm.set_party_count(2U);
        gm.set_party_abilities({20, 20, 0, 0, 0, 0}, {20, 20, 0, 0, 0, 0});
        static_cast<void>(gm.handle_key(legacy_key::enter));  // medicine source
        static_cast<void>(gm.handle_key(legacy_key::enter));  // medicine target
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::down));   // detox
        static_cast<void>(gm.handle_key(legacy_key::enter));  // detox source
        static_cast<void>(gm.handle_key(legacy_key::enter));  // detox target
        static_cast<void>(gm.handle_key(legacy_key::enter));  // party_notice
        OL_CHECK(gm.screen() == GameMenuScreen::party_notice);
    });
    verify_close_from(LegacyGameView::world, [&] {
        gm.show_item_confirmation(GameMenuItemConfirmation::practice_reassign);
        Access::set_menu_item_temp_state(runtime, true, true);
    });
    verify_close_from(LegacyGameView::world, [&] {
        gm.show_item_effect();
        Access::set_menu_item_temp_state(runtime, true, true);
    });
    verify_close_from(LegacyGameView::world, [&] {
        gm.show_notice(GameMenuNotice::equipment_unsuitable);
        Access::set_menu_item_temp_state(runtime, true, true);
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::up));     // system
        static_cast<void>(gm.handle_key(legacy_key::enter));
        OL_CHECK(gm.screen() == GameMenuScreen::system);
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::up));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        OL_CHECK(gm.screen() == GameMenuScreen::load_slots);
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::up));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        static_cast<void>(gm.handle_key(legacy_key::down));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        OL_CHECK(gm.screen() == GameMenuScreen::save_slots);
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::up));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        static_cast<void>(gm.handle_key(legacy_key::delete_save));
        OL_CHECK(gm.screen() == GameMenuScreen::delete_confirmation);
    });
    verify_close_from(LegacyGameView::world, [&] {
        static_cast<void>(gm.handle_key(legacy_key::up));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        static_cast<void>(gm.handle_key(legacy_key::up));
        static_cast<void>(gm.handle_key(legacy_key::enter));
        OL_CHECK(gm.screen() == GameMenuScreen::quit_confirmation);
    });
    // Also test in-scene Start close from deep layer & with swap_ab = true.
    Access::settings_menu(runtime).set_values(GamepadSettings{true, DpadMode::legacy_4way, true});
    verify_close_from(LegacyGameView::scene, [&] {
        gm.open_items(false);
        gm.begin_item_target_selection(GameMenuItemTargetKind::equipment);
        Access::set_menu_item_temp_state(runtime, true, true);
    });
    verify_close_from(LegacyGameView::scene, [&] { gm.open_status_panel(true); });
    Access::settings_menu(runtime).set_values(GamepadSettings{true, DpadMode::legacy_4way, false});

    // Return to world and verify B key still pops only one layer at a time.
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);
    pipe.sync();
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    static_cast<void>(gm.handle_key(legacy_key::up));
    static_cast<void>(gm.handle_key(legacy_key::enter));
    static_cast<void>(gm.handle_key(legacy_key::enter));
    OL_CHECK(gm.screen() == GameMenuScreen::load_slots);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu && gm.screen() == GameMenuScreen::system);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu && gm.screen() == GameMenuScreen::main);
    pipe.press(GamepadButton::east);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    // In-flight operations MUST NOT be interrupted by Start.
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    Access::set_pending_io(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    Access::set_pending_io(runtime, false);

    Access::set_pending_menu_item_dispatch(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    Access::set_pending_menu_item_dispatch(runtime, false);

    gm.show_item_effect();
    Access::set_menu_item_temp_state(runtime, false, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::game_menu);
    Access::set_menu_item_temp_state(runtime, false, false);

    Access::set_world_menu_item_event_active(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_world_menu_item_event_active(runtime, false);

    Access::set_scene_leave_event_active(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_scene_leave_event_active(runtime, false);

    gm.reset_all_layers();
    pipe.sync();
    pipe.press(GamepadButton::start);
    OL_CHECK(runtime.view() == LegacyGameView::world);

    // Unchanged screens: title load/delete, death menu, cheat_menu, name_entry, shop.
    Access::set_view(runtime, LegacyGameView::title);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_view(runtime, LegacyGameView::cheat_menu);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_view(runtime, LegacyGameView::name_entry);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_view(runtime, LegacyGameView::scene);
    Access::set_death_menu_active(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_death_menu_active(runtime, false);
    Access::set_scene_shop_presented(runtime, true);
    pipe.sync();
    OL_CHECK(!runtime.can_close_game_menu_from_start());
    Access::set_scene_shop_presented(runtime, false);

    std::filesystem::remove_all(save_root);
}

void test_release_version_label_fits_all_presets(const std::filesystem::path& data_root) {
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_version_label_fit";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    const std::string version_label = "1.0.0 4925ad9 2026-12-25 22:30";
    for (const auto res : {
             openlegend::app::GameResolution{426, 320},
             openlegend::app::GameResolution{640, 480},
             openlegend::app::GameResolution{640, 360},
         }) {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, res};
        OL_CHECK(runtime.valid());
        runtime.set_build_version_label(version_label);
        Access::finish_title_startup(runtime);

        // Title screen: right-aligned footer must fit inside [4, width - 4] with margin.
        constexpr openlegend::render::rgba::FontSize kTitleVersionFont{7U};
        const auto title_metrics = openlegend::render::rgba::font_metrics(
            openlegend::render::rgba::FontSize{static_cast<std::uint16_t>(
                openlegend::render::scale_legacy_reference_length(
                    kTitleVersionFont.pixel_height, res.width, res.height))});
        const int title_text_w = static_cast<int>(version_label.size()) *
            static_cast<int>(title_metrics.ascii_width);
        OL_CHECK(title_text_w <= res.width - 8);

        openlegend::render::RgbaFramebuffer title_fb;
        OL_CHECK(title_fb.set_dimensions(res.width, res.height, 1));
        OL_CHECK(runtime.render());
        OL_CHECK(runtime.render_modern_ui(title_fb));

        // Settings menu: footer "版本：" + label must fit inside box inner width.
        const auto scale = [res](const int value) {
            return openlegend::render::scale_legacy_reference_length(
                value, res.width, res.height);
        };
        const int box_width = std::min(res.width - 2, scale(308));
        const int pad_x = scale(12);
        const int inner_width = box_width - 2 * pad_x;
        constexpr openlegend::render::rgba::FontSize kSettingsVersionFont{8U};
        const auto settings_metrics = openlegend::render::rgba::font_metrics(
            openlegend::render::rgba::FontSize{static_cast<std::uint16_t>(
                scale(kSettingsVersionFont.pixel_height))});
        // "版本：" is 3 full-width glyphs (3 * big5_width).
        const int settings_text_w = 3 * static_cast<int>(settings_metrics.big5_width) +
            static_cast<int>(version_label.size()) *
                static_cast<int>(settings_metrics.ascii_width);
        OL_CHECK(settings_text_w <= inner_width);

        OL_CHECK(runtime.toggle_settings_menu());
        openlegend::render::RgbaFramebuffer settings_fb;
        OL_CHECK(settings_fb.set_dimensions(res.width, res.height, 1));
        OL_CHECK(runtime.render());
        OL_CHECK(runtime.render_modern_ui(settings_fb));
    }

    std::filesystem::remove_all(save_root);
}

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_scene_start_survives_idle_loop_frames(data_root);
    test_start_closes_all_game_menu_layers(data_root);
    test_open_close_title_world_scene(data_root);
    test_mid_step_deferral(data_root);
    test_forbidden_states_ignore_start(data_root);
    test_switches_persistence_locks_swap_release_and_error(data_root);
    test_big5_encoding_and_rendering(data_root);
    test_release_version_label_fits_all_presets(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
