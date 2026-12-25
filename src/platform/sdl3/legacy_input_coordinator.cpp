#include "legacy_input_coordinator.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/diagnostics/log.hpp"
#include "openlegend/input/name_input_method.hpp"
#include "openlegend/scene/scene.hpp"
#include "sdl_runtime_platform.hpp"
#include "system_back_dispatcher.hpp"

namespace openlegend::platform::sdl3 {
namespace {

NODISCARD std::optional<std::uint8_t> keypad_digit(const compat::HostKey key) noexcept {
    switch (key) {
    case compat::HostKey::keypad_0: return static_cast<std::uint8_t>('0');
    case compat::HostKey::keypad_1: return static_cast<std::uint8_t>('1');
    case compat::HostKey::keypad_2: return static_cast<std::uint8_t>('2');
    case compat::HostKey::keypad_3: return static_cast<std::uint8_t>('3');
    case compat::HostKey::keypad_4: return static_cast<std::uint8_t>('4');
    case compat::HostKey::keypad_5: return static_cast<std::uint8_t>('5');
    case compat::HostKey::keypad_6: return static_cast<std::uint8_t>('6');
    case compat::HostKey::keypad_7: return static_cast<std::uint8_t>('7');
    case compat::HostKey::keypad_8: return static_cast<std::uint8_t>('8');
    case compat::HostKey::keypad_9: return static_cast<std::uint8_t>('9');
    default: return std::nullopt;
    }
}

}  // namespace

LegacyInputCoordinator::LegacyInputCoordinator(
    app::LegacyGameRuntime& game,
    const bool using_gamepad,
    const bool swap_ab,
    const bool wall_slide_enabled,
    const input::DpadMode dpad_mode)
    : game_(game),
      using_gamepad_(using_gamepad) {
    gamepad_yes_no_.set_swap_ab(swap_ab);
    isometric_move_.set_wall_slide_enabled(wall_slide_enabled);
    isometric_move_.set_dpad_mode(dpad_mode);
    game_.set_gamepad_prompt_mode(using_gamepad_, gamepad_yes_no_.swap_ab());
}

input::YesNoPromptMode LegacyInputCoordinator::current_prompt_mode() const noexcept {
    if (game_.awaiting_delete_confirmation()) {
        return input::YesNoPromptMode::delete_confirmation;
    }
    if (game_.awaiting_yes_no()) {
        return input::YesNoPromptMode::standard;
    }
    return input::YesNoPromptMode::none;
}

void LegacyInputCoordinator::sync_gamepad_settings() noexcept {
    const auto& settings = game_.gamepad_settings();
    isometric_move_.set_wall_slide_enabled(settings.wall_slide_enabled);
    isometric_move_.set_dpad_mode(settings.dpad_mode);
    gamepad_yes_no_.set_swap_ab(settings.swap_ab);
}

void LegacyInputCoordinator::consume_cheat_close_movement_reset(
    const std::chrono::steady_clock::time_point now,
    input::KeyRepeatController* const key_repeat) noexcept {
    if (!game_.take_clear_cheat_close_movement_states_request()) {
        return;
    }
    keyboard_.clear_scene_exit_key_states();
    isometric_move_.reset();
    require_movement_release_ = true;
    if (key_repeat != nullptr) {
        release_stick_menu_key(*key_repeat, now);
        key_repeat->defer_movement_repeat(now);
    }
}

bool LegacyInputCoordinator::movement_neutral() const noexcept {
    return keyboard_.world_direction() == input::LegacyWorldDirectionInput::none &&
        !any_dpad_held() &&
        std::hypot(left_stick_x_, left_stick_y_) <
            input::IsometricMoveController::kExitDeadzone;
}

void LegacyInputCoordinator::sync_gamepad_prompt_state(
    const std::chrono::steady_clock::time_point now,
    input::KeyRepeatController* key_repeat) noexcept {
    sync_gamepad_settings();
    consume_cheat_close_movement_reset(now, key_repeat);
    const auto prompt_mode = current_prompt_mode();
    const bool walking =
        game_.gamepad_walking_context() && prompt_mode == input::YesNoPromptMode::none;
    const bool next_dpad_8way =
        walking && isometric_move_.dpad_mode() == input::DpadMode::isometric_8way;
    const bool entered_dpad_8way = next_dpad_8way && !dpad_8way_active_;
    dpad_8way_active_ = next_dpad_8way;

    gamepad_yes_no_.set_save_list_active(game_.save_list_active());
    gamepad_yes_no_.set_attributes_roll_active(game_.awaiting_new_game_attributes());
    gamepad_yes_no_.set_name_entry_state(
        game_.name_entry_active(),
        game_.name_entry_modern_active(),
        game_.wants_text_input());
    gamepad_yes_no_.set_paging_active(game_.gamepad_paging_active());
    gamepad_yes_no_.set_paging_repeat_enabled(!game_.item_category_paging_active());
    gamepad_yes_no_.set_minimap_open(game_.world_minimap_open());
    gamepad_yes_no_.set_cheat_menu_open(game_.view() == app::LegacyGameView::cheat_menu);
    gamepad_yes_no_.set_settings_menu_open(game_.view() == app::LegacyGameView::settings);
    const bool modal_confirm_open =
        game_.view() == app::LegacyGameView::exit_confirm ||
        game_.world_minimap_teleport_confirm_open();
    gamepad_yes_no_.set_exit_confirm_open(modal_confirm_open);
    if (!exit_confirm_was_open_ && modal_confirm_open) {
        if (key_repeat != nullptr) {
            release_stick_menu_key(*key_repeat, now);
        }
        exit_confirm_stick_require_neutral_ =
            isometric_move_.update_menu_stick(left_stick_x_, left_stick_y_).has_value();
    } else if (!modal_confirm_open) {
        exit_confirm_stick_require_neutral_ = false;
    }
    exit_confirm_was_open_ = modal_confirm_open;
    gamepad_yes_no_.set_start_allowed(game_.can_open_settings_menu());
    gamepad_yes_no_.set_game_menu_close_allowed(game_.can_close_game_menu_from_start());
    gamepad_yes_no_.set_walking_cancel_suppressed(
        game_.gamepad_cancel_suppressed_in_walking());
    gamepad_yes_no_.set_dpad_8way_walking(dpad_8way_active_);
    gamepad_yes_no_.sync_prompt_mode(prompt_mode, now);
    game_.set_gamepad_prompt_mode(using_gamepad_, gamepad_yes_no_.swap_ab());

    if (entered_dpad_8way && key_repeat != nullptr) {
        const auto releases = gamepad_yes_no_.release_active_dpad_keys();
        for (const auto& action : releases) {
            if (action.allow_repeat) {
                key_repeat->handle_key_up(action.key, now);
            }
            keyboard_.handle_host_key(action.key, false);
        }
    }
    if ((walking || (game_.world_minimap_open() && !modal_confirm_open) ||
         prompt_mode != input::YesNoPromptMode::none) &&
        key_repeat != nullptr) {
        release_stick_menu_key(*key_repeat, now);
    }
}

void LegacyInputCoordinator::update_dpad_held(
    const compat::GamepadButton button, const bool pressed) noexcept {
    using enum compat::GamepadButton;
    switch (button) {
    case dpad_left: dpad_left_ = pressed; break;
    case dpad_right: dpad_right_ = pressed; break;
    case dpad_up: dpad_up_ = pressed; break;
    case dpad_down: dpad_down_ = pressed; break;
    default: break;
    }
}

void LegacyInputCoordinator::release_stick_menu_key(
    input::KeyRepeatController& key_repeat,
    const std::chrono::steady_clock::time_point now) noexcept {
    if (active_stick_menu_key_ == compat::HostKey::unknown) {
        return;
    }
    const auto key = active_stick_menu_key_;
    active_stick_menu_key_ = compat::HostKey::unknown;
    if (game_.view() == app::LegacyGameView::cheat_menu &&
        (key == compat::HostKey::left || key == compat::HostKey::right ||
         key == compat::HostKey::up || key == compat::HostKey::down)) {
        game_.reset_cheat_menu_repeat();
    }
    key_repeat.handle_key_up(key, now);
    keyboard_.handle_host_key(key, false);
}

void LegacyInputCoordinator::refresh_walking_sector() noexcept {
    if (dpad_8way_active_ && any_dpad_held()) {
        static_cast<void>(isometric_move_.update_dpad_8way(
            dpad_left_, dpad_right_, dpad_up_, dpad_down_));
    } else {
        static_cast<void>(isometric_move_.update_stick(left_stick_x_, left_stick_y_));
    }
}

void LegacyInputCoordinator::sync_stick_input(
    input::KeyRepeatController& key_repeat,
    const std::chrono::steady_clock::time_point now,
    const std::uint32_t frame_tick) {
    if (game_.gamepad_walking_context() && !game_.awaiting_yes_no()) {
        release_stick_menu_key(key_repeat, now);
        return;
    }
    const bool modal_confirm_open =
        game_.view() == app::LegacyGameView::exit_confirm ||
        game_.world_minimap_teleport_confirm_open();
    if (!waits_for_menu_input() ||
        (game_.world_minimap_open() && !modal_confirm_open) ||
        game_.awaiting_yes_no()) {
        release_stick_menu_key(key_repeat, now);
        return;
    }
    const auto next_dir =
        isometric_move_.update_menu_stick(left_stick_x_, left_stick_y_);
    const auto next_key = next_dir.has_value()
        ? input::host_key_for_grid_direction(*next_dir)
        : compat::HostKey::unknown;
    if (modal_confirm_open) {
        if (exit_confirm_stick_require_neutral_) {
            if (!next_dir.has_value()) {
                exit_confirm_stick_require_neutral_ = false;
            }
            return;
        }
        if (next_key == active_stick_menu_key_) {
            return;
        }
        release_stick_menu_key(key_repeat, now);
        active_stick_menu_key_ = next_key;
        if (active_stick_menu_key_ != compat::HostKey::unknown) {
            dispatch_key_down(active_stick_menu_key_, false, frame_tick);
        }
        return;
    }
    if (next_key == active_stick_menu_key_) {
        return;
    }
    release_stick_menu_key(key_repeat, now);
    active_stick_menu_key_ = next_key;
    if (active_stick_menu_key_ != compat::HostKey::unknown &&
        key_repeat.handle_key_down(active_stick_menu_key_, false, now)) {
        dispatch_key_down(active_stick_menu_key_, false, frame_tick);
    }
}

void LegacyInputCoordinator::log_stick_step_diagnostics(
    const std::chrono::steady_clock::time_point now,
    const std::uint8_t alt_before,
    const bool slid,
    const std::optional<input::GridDirection> queued_before,
    const std::optional<input::GridDirection> dispatched_dir,
    const std::pair<int, int> start_pos,
    const std::pair<int, int> end_pos,
    const input::KeyRepeatController* const key_repeat) const {
    const auto dir_name = [](const std::optional<input::GridDirection> d) -> std::string_view {
        if (!d.has_value()) {
            return "none";
        }
        switch (*d) {
        case input::GridDirection::up: return "up";
        case input::GridDirection::right: return "right";
        case input::GridDirection::left: return "left";
        case input::GridDirection::down: return "down";
        }
        return "unknown";
    };
    const auto t_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
    const auto angle = input::IsometricMoveController::stick_angle_degrees(
        left_stick_x_, left_stick_y_);
    const auto raw_sector = input::IsometricMoveController::raw_sector_for_stick(
        left_stick_x_, left_stick_y_);
    diagnostics::log_info(
        "stick_step t_ms=" + std::to_string(t_ms) +
        " raw=" + std::to_string(raw_left_stick_x_) + "," +
        std::to_string(raw_left_stick_y_) +
        " angle=" + std::to_string(angle) +
        " raw_sector=" + std::to_string(static_cast<int>(raw_sector)) +
        " active_sector=" + std::to_string(static_cast<int>(isometric_move_.active_sector())) +
        " alt=" + std::to_string(alt_before) + "->" +
        std::to_string(isometric_move_.alternation_index()) +
        " slid=" + (slid ? "1" : "0") +
        " queued=" + std::string{dir_name(queued_before)} +
        " repeat_held=" +
        (key_repeat != nullptr ? key_repeat->held_movement_keys_summary() : std::string{"n/a"}) +
        " dir=" + std::string{dir_name(dispatched_dir)} +
        " start=" + std::to_string(start_pos.first) + "," + std::to_string(start_pos.second) +
        " end=" + std::to_string(end_pos.first) + "," + std::to_string(end_pos.second));
}

void LegacyInputCoordinator::dispatch_gamepad_special_actions(
    const std::vector<input::GamepadSpecialAction>& actions,
    const SdlRuntimePlatform* const platform) {
    for (const auto action : actions) {
        switch (action) {
        case input::GamepadSpecialAction::toggle_status_items:
            static_cast<void>(game_.toggle_quick_status_items());
            break;
        case input::GamepadSpecialAction::open_game_menu:
            diagnostics::log_info(
                "gamepad start short-press view=" +
                std::to_string(static_cast<int>(game_.view())) +
                " opened_menu=" + (game_.open_game_menu_from_start() ? "true" : "false"));
            break;
        case input::GamepadSpecialAction::close_game_menu:
            diagnostics::log_info(
                "gamepad start close all game menus closed=" +
                std::string{game_.close_game_menu_from_start() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::open_settings_menu:
            diagnostics::log_info(
                "gamepad start long-press view=" +
                std::to_string(static_cast<int>(game_.view())) +
                " opened_settings=" + (game_.open_settings_menu() ? "true" : "false"));
            break;
        case input::GamepadSpecialAction::close_settings_menu:
            diagnostics::log_info(
                "gamepad start short-press close settings closed=" +
                std::string{game_.close_settings_menu_action() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::open_cheat_menu:
            diagnostics::log_info(
                "gamepad select long-press view=" +
                std::to_string(static_cast<int>(game_.view())) +
                " opened=" + (game_.open_cheat_menu() ? "true" : "false"));
            break;
        case input::GamepadSpecialAction::close_cheat_menu:
            diagnostics::log_info(
                "gamepad select close cheat menu closed=" +
                std::string{game_.close_cheat_menu_immediate() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::apply_baberuth_attributes:
            diagnostics::log_info(
                "gamepad X baberuth attributes applied=" +
                std::string{game_.apply_new_game_baberuth_cheat() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::open_name_keyboard:
            diagnostics::log_info(
                "ime request_show source=gamepad_a requested=" +
                std::string{game_.request_name_text_input() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::dismiss_name_keyboard:
            diagnostics::log_info(
                "ime request_hide source=gamepad_a dismissed=" +
                std::string{game_.dismiss_name_text_input() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::backspace_or_cancel_name_entry: {
            const auto ime_kind =
                (game_.wants_text_input() && platform != nullptr)
                    ? platform->query_ime_composition_kind()
                    : ImeCompositionKind::none;
            const bool blocking_composing =
                ime_kind == ImeCompositionKind::blocking_composing;
            const bool finish_latin =
                ime_kind == ImeCompositionKind::latin_composing;
            const auto result = game_.handle_gamepad_name_entry_b(blocking_composing);
            if (result == app::NameEntryBResult::erased_character &&
                game_.wants_text_input() && platform != nullptr) {
                platform->sync_name_text_input_committed_text(
                    game_.name_utf8(), finish_latin);
            }
            const std::string_view outcome = [&]() {
                switch (result) {
                case app::NameEntryBResult::blocked_composing: return "blocked_composing";
                case app::NameEntryBResult::cancelled_legacy_composition:
                    return "cancelled_legacy_composition";
                case app::NameEntryBResult::erased_character: return "erased_character";
                case app::NameEntryBResult::returned_to_title: return "returned_to_title";
                case app::NameEntryBResult::noop: return "noop";
                }
                return "noop";
            }();
            const std::string_view kind_name = [&]() {
                switch (ime_kind) {
                case ImeCompositionKind::none: return "none";
                case ImeCompositionKind::latin_composing: return "latin_composing";
                case ImeCompositionKind::blocking_composing: return "blocking_composing";
                }
                return "none";
            }();
            diagnostics::log_info(
                "name_entry gamepad_b outcome=" + std::string{outcome} +
                " ime_kind=" + std::string{kind_name} +
                " name_bytes=" + std::to_string(game_.name_input_cursor_bytes()));
            break;
        }
        case input::GamepadSpecialAction::confirm_name_entry: {
            const auto ime_kind =
                (game_.wants_text_input() && platform != nullptr)
                    ? platform->query_ime_composition_kind()
                    : ImeCompositionKind::none;
            const bool blocking_composing =
                ime_kind == ImeCompositionKind::blocking_composing;
            const bool accepted = game_.confirm_name_entry(blocking_composing);
            const std::string_view kind_name = [&]() {
                switch (ime_kind) {
                case ImeCompositionKind::none: return "none";
                case ImeCompositionKind::latin_composing: return "latin_composing";
                case ImeCompositionKind::blocking_composing: return "blocking_composing";
                }
                return "none";
            }();
            diagnostics::log_info(
                "name_entry start confirm accepted=" +
                std::string{accepted ? "true" : "false"} +
                " ime_kind=" + std::string{kind_name});
            break;
        }
        case input::GamepadSpecialAction::return_to_name_entry:
            diagnostics::log_info(
                "attributes return_to_name_entry source=gamepad_b returned=" +
                std::string{game_.return_to_name_entry_from_attributes() ? "true" : "false"});
            break;
        case input::GamepadSpecialAction::none:
            break;
        }
    }
}

void LegacyInputCoordinator::dispatch_gamepad_actions(
    const std::vector<input::GamepadKeyAction>& actions,
    input::KeyRepeatController& key_repeat,
    const std::chrono::steady_clock::time_point now,
    const std::uint32_t frame_tick) {
    for (const auto& action : actions) {
        if (action.pressed) {
            if (!action.allow_repeat) {
                dispatch_key_down(action.key, false, frame_tick);
            } else if (key_repeat.handle_key_down(action.key, false, now)) {
                dispatch_key_down(action.key, false, frame_tick);
            }
        } else {
            if (action.allow_repeat) {
                key_repeat.handle_key_up(action.key, now);
            }
            if (game_.view() == app::LegacyGameView::cheat_menu &&
                (action.key == compat::HostKey::left || action.key == compat::HostKey::right ||
                 action.key == compat::HostKey::up || action.key == compat::HostKey::down ||
                 action.key == compat::HostKey::keypad_4 || action.key == compat::HostKey::keypad_6 ||
                 action.key == compat::HostKey::keypad_8 || action.key == compat::HostKey::keypad_2)) {
                game_.reset_cheat_menu_repeat();
            }
            keyboard_.handle_host_key(action.key, false);
            diagnostics::log_debug(
                "host key_up key=" +
                std::to_string(static_cast<int>(action.key)));
        }
    }
}

bool LegacyInputCoordinator::waits_for_menu_input() const noexcept {
    if (game_.view() == app::LegacyGameView::title ||
        game_.view() == app::LegacyGameView::game_menu ||
        game_.view() == app::LegacyGameView::settings ||
        game_.view() == app::LegacyGameView::cheat_menu ||
        game_.view() == app::LegacyGameView::exit_confirm ||
        game_.world_minimap_teleport_confirm_open() ||
        game_.battle_menu_uses_key_states() ||
        game_.death_menu_accepts_input()) {
        return true;
    }
    const auto context = game_.direction_repeat_context();
    return context == input::DirectionRepeatContext::menu ||
        context == input::DirectionRepeatContext::save_list;
}

void LegacyInputCoordinator::process_host_events(
    SdlRuntimePlatform& platform,
    input::KeyRepeatController& key_repeat,
    const std::uint32_t frame_tick,
    bool& running) {
    compat::HostEvent event{};
    while (platform.poll_event(event)) {
        const auto input_now = std::chrono::steady_clock::now();
        sync_gamepad_prompt_state(input_now, &key_repeat);
        synchronize_repeat_context(key_repeat, input_now);
        if (event.type == compat::HostEventType::quit) {
            diagnostics::log_info("host quit event");
            running = false;
        } else if (event.type == compat::HostEventType::system_back) {
            const auto view_before = game_.view();
            const auto outcome = dispatch_system_back(
                game_,
                gamepad_yes_no_,
                keyboard_,
                pending_system_back_battle_escape_,
                input_now,
                frame_tick);
            diagnostics::log_info(
                "host system_back view=" +
                std::to_string(static_cast<int>(view_before)) +
                " outcome=" + std::string{system_back_outcome_name(outcome)});
        } else if (event.type == compat::HostEventType::gamepad_disconnected) {
            speed_boost_.clear();
            if (!platform.has_gamepad()) {
                left_stick_x_ = 0.0f;
                left_stick_y_ = 0.0f;
                dpad_left_ = false;
                dpad_right_ = false;
                dpad_up_ = false;
                dpad_down_ = false;
                dpad_8way_active_ = false;
                release_stick_menu_key(key_repeat, input_now);
                const auto dpad_releases = gamepad_yes_no_.release_active_dpad_keys();
                dispatch_gamepad_actions(dpad_releases, key_repeat, input_now, frame_tick);
                isometric_move_.reset();
                gamepad_yes_no_.reset();
            } else {
                resync_speed_boost(platform);
            }
        } else if (event.type == compat::HostEventType::gamepad_l2_button) {
            speed_boost_.update_button(event.l2_button_pressed);
        } else if (event.type == compat::HostEventType::gamepad_axis) {
            if (event.gamepad_axis == compat::GamepadAxis::left_trigger) {
                speed_boost_.update_axis(event.axis_value);
            } else if (event.gamepad_axis == compat::GamepadAxis::right_trigger) {
                // R2 is intentionally unused.
            } else {
                const float normalized = std::clamp(
                    static_cast<float>(event.axis_value) / 32767.0f, -1.0f, 1.0f);
                if (event.gamepad_axis == compat::GamepadAxis::left_x) {
                    raw_left_stick_x_ = event.axis_value;
                    left_stick_x_ = normalized;
                } else if (event.gamepad_axis == compat::GamepadAxis::left_y) {
                    raw_left_stick_y_ = event.axis_value;
                    left_stick_y_ = normalized;
                }
                if (std::hypot(left_stick_x_, left_stick_y_) >=
                    input::IsometricMoveController::kEnterDeadzone) {
                    using_gamepad_ = true;
                    game_.set_gamepad_prompt_mode(true, gamepad_yes_no_.swap_ab());
                }
                sync_stick_input(key_repeat, input_now, frame_tick);
            }
        } else if (event.source == compat::HostInputSource::gamepad &&
                   (event.type == compat::HostEventType::key_down ||
                    event.type == compat::HostEventType::key_up)) {
            const bool pressed = event.type == compat::HostEventType::key_down;
            using_gamepad_ = true;
            game_.set_gamepad_prompt_mode(true, gamepad_yes_no_.swap_ab());
            if (pressed && event.gamepad_button == gamepad_yes_no_.cancel_button()) {
                diagnostics::log_info(
                    "gamepad cancel(B) received view=" +
                    std::to_string(static_cast<int>(game_.view())) +
                    " walking=" + (game_.gamepad_walking_context() ? "true" : "false") +
                    " prompt_mode=" +
                    std::to_string(static_cast<int>(gamepad_yes_no_.prompt_mode())) +
                    " button=" +
                    std::to_string(static_cast<int>(event.gamepad_button)));
            }
            update_dpad_held(event.gamepad_button, pressed);
            const auto actions = gamepad_yes_no_.handle_button(
                event.gamepad_button,
                pressed,
                event.repeat,
                input_now);
            dispatch_gamepad_actions(actions, key_repeat, input_now, frame_tick);
            dispatch_gamepad_special_actions(
                gamepad_yes_no_.take_special_actions(), &platform);
            if (dpad_8way_active_) {
                refresh_walking_sector();
            }
        } else if (event.type == compat::HostEventType::key_down) {
#if defined(__ANDROID__)
            const bool allow_keyboard_prompt_switch = !platform.has_gamepad();
#else
            const bool allow_keyboard_prompt_switch = true;
#endif
            if (allow_keyboard_prompt_switch &&
                event.key != compat::HostKey::escape &&
                event.key != compat::HostKey::unknown &&
                game_.view() != app::LegacyGameView::name_entry) {
                using_gamepad_ = false;
                game_.set_gamepad_prompt_mode(false, gamepad_yes_no_.swap_ab());
            }
            if (key_repeat.handle_key_down(
                    event.key, event.repeat, input_now)) {
                dispatch_key_down(event.key, event.repeat, frame_tick);
            }
        } else if (event.type == compat::HostEventType::key_up) {
            key_repeat.handle_key_up(event.key, input_now);
            if (game_.view() == app::LegacyGameView::cheat_menu &&
                (event.key == compat::HostKey::left || event.key == compat::HostKey::right ||
                 event.key == compat::HostKey::up || event.key == compat::HostKey::down ||
                 event.key == compat::HostKey::keypad_4 || event.key == compat::HostKey::keypad_6 ||
                 event.key == compat::HostKey::keypad_8 || event.key == compat::HostKey::keypad_2)) {
                game_.reset_cheat_menu_repeat();
            }
            keyboard_.handle_host_key(event.key, false);
            diagnostics::log_debug(
                "host key_up key=" +
                std::to_string(static_cast<int>(event.key)));
        } else if (event.type == compat::HostEventType::text_editing) {
            game_.handle_text_editing(std::u8string_view{
                reinterpret_cast<const char8_t*>(event.text.data()),
                event.text.size()});
        } else if (event.type == compat::HostEventType::text_input) {
            game_.handle_text_input(std::u8string_view{
                reinterpret_cast<const char8_t*>(event.text.data()),
                event.text.size()});
        } else if (event.type == compat::HostEventType::soft_keyboard_dismiss_requested) {
            diagnostics::log_info(
                "ime request_hide source=android_back dismissed=" +
                std::string{game_.dismiss_name_text_input() ? "true" : "false"});
        } else if (event.type == compat::HostEventType::soft_keyboard_shown) {
            game_.notify_name_text_input_shown();
            diagnostics::log_info(
                "ime observed_shown requested=" +
                std::string{game_.wants_text_input() ? "true" : "false"});
        } else if (event.type == compat::HostEventType::soft_keyboard_hidden) {
            game_.notify_name_text_input_hidden(event.soft_keyboard_user_dismissed);
            diagnostics::log_info(
                "ime observed_hidden user_dismissed=" +
                std::string{event.soft_keyboard_user_dismissed ? "true" : "false"});
        }
        synchronize();
        synchronize_name_text_input(platform);
        const auto after_now = std::chrono::steady_clock::now();
        sync_gamepad_prompt_state(after_now, &key_repeat);
        synchronize_repeat_context(key_repeat, after_now);
    }
    synchronize_name_text_input(platform);
}

void LegacyInputCoordinator::dispatch_repeats(
    input::KeyRepeatController& key_repeat,
    const std::uint32_t frame_tick) {
    const auto input_now = std::chrono::steady_clock::now();
    sync_gamepad_prompt_state(input_now, &key_repeat);
    const auto hold_actions = gamepad_yes_no_.poll_hold(input_now);
    if (!hold_actions.empty()) {
        dispatch_gamepad_actions(hold_actions, key_repeat, input_now, frame_tick);
    }
    dispatch_gamepad_special_actions(gamepad_yes_no_.take_special_actions());
    synchronize_repeat_context(key_repeat, input_now);
    const auto repeated_direction =
        key_repeat.take_movement_repeat(input_now);
    const auto context = game_.direction_repeat_context();
    const bool movement_repeat_active =
        context == input::DirectionRepeatContext::movement ||
        context == input::DirectionRepeatContext::battle_cursor;
    if (!movement_repeat_active) {
        last_movement_repeat_tick_.reset();
    } else if (repeated_direction.has_value() &&
               last_movement_repeat_tick_ != frame_tick) {
        last_movement_repeat_tick_ = frame_tick;
        keyboard_.handle_host_key(*repeated_direction, false);
        dispatch_key_down(*repeated_direction, true, frame_tick);
    }
    if (const auto repeated_key = key_repeat.take_menu_repeat(input_now)) {
        keyboard_.handle_host_key(*repeated_key, false);
        dispatch_key_down(*repeated_key, true, frame_tick);
    }
    synchronize();
    const auto after_now = std::chrono::steady_clock::now();
    sync_gamepad_prompt_state(after_now, &key_repeat);
    synchronize_repeat_context(key_repeat, after_now);
}

void LegacyInputCoordinator::apply_game_input(
    const SdlRuntimePlatform& platform,
    const input::KeyRepeatController& key_repeat) {
    const auto now = std::chrono::steady_clock::now();
    if (platform.has_gamepad()) {
        const auto [rx, ry] = platform.left_stick_raw();
        raw_left_stick_x_ = rx;
        raw_left_stick_y_ = ry;
        left_stick_x_ = std::clamp(
            static_cast<float>(rx) / 32767.0f, -1.0f, 1.0f);
        left_stick_y_ = std::clamp(
            static_cast<float>(ry) / 32767.0f, -1.0f, 1.0f);
        if (std::hypot(left_stick_x_, left_stick_y_) >=
            input::IsometricMoveController::kEnterDeadzone) {
            using_gamepad_ = true;
            game_.set_gamepad_prompt_mode(true, gamepad_yes_no_.swap_ab());
        }
    }
    if (game_.world_minimap_open()) {
        if (game_.world_minimap_teleport_confirm_open()) {
            game_.set_world_minimap_pan_keys(false, false, false, false);
            game_.update_world_minimap_zoom(false, false, now);
        } else {
            const auto any_down = [this](const auto& keys) {
                return keyboard_.down(keys[0]) || keyboard_.down(keys[1]);
            };
            const auto stick_pan =
                isometric_move_.minimap_pan(left_stick_x_, left_stick_y_);
            game_.set_world_minimap_pan_keys(
                any_down(input::legacy_key::world_left) || stick_pan.left,
                any_down(input::legacy_key::world_up) || stick_pan.up,
                any_down(input::legacy_key::world_down) || stick_pan.down,
                any_down(input::legacy_key::world_right) || stick_pan.right);
            const bool l1_held =
                platform.is_gamepad_button_down(compat::GamepadButton::left_shoulder);
            const bool r1_held =
                platform.is_gamepad_button_down(compat::GamepadButton::right_shoulder);
            game_.update_world_minimap_zoom(l1_held, r1_held, now);
        }
    } else {
        game_.update_world_minimap_zoom(false, false, now);
    }
    const bool walking =
        game_.gamepad_walking_context() && !game_.awaiting_yes_no();
    if (require_movement_release_) {
        if (movement_neutral()) {
            require_movement_release_ = false;
        } else {
            const bool directional_input_consumed = game_.handle_world_input(
                false, false, false, false, keyboard_.edge(input::legacy_key::escape));
            if (directional_input_consumed &&
                keyboard_.edge(input::legacy_key::escape)) {
                keyboard_.consume_edge(input::legacy_key::escape);
            }
            game_.set_scene_input_states(
                keyboard_.down(input::legacy_key::enter) ||
                    keyboard_.down(input::legacy_key::space) ||
                    keyboard_.down(input::legacy_key::keypad_insert),
                keyboard_.edge(input::legacy_key::escape),
                keyboard_.edge(input::legacy_key::weather_toggle));
            return;
        }
    }
    if (walking) {
        if (dpad_8way_active_ && any_dpad_held()) {
            static_cast<void>(isometric_move_.update_dpad_8way(
                dpad_left_, dpad_right_, dpad_up_, dpad_down_));
        } else if (game_.ready_for_movement_step()) {
            const auto prev_sector = isometric_move_.active_sector();
            const auto next_sector = isometric_move_.update_stick(
                left_stick_x_, left_stick_y_, now);
            if (next_sector != prev_sector ||
                next_sector == input::ScreenSector::none) {
                game_.clear_queued_movement_direction();
            }
        } else {
            isometric_move_.observe_stick_during_motion(
                left_stick_x_, left_stick_y_, now);
            if (isometric_move_.active_sector() == input::ScreenSector::none) {
                game_.clear_queued_movement_direction();
            }
        }
    }
    const auto world_direction = keyboard_.world_direction();
    using input::LegacyWorldDirectionInput;
    if (world_direction != LegacyWorldDirectionInput::none) {
        const bool directional_input_consumed = game_.handle_world_input(
            world_direction == LegacyWorldDirectionInput::left,
            world_direction == LegacyWorldDirectionInput::up,
            world_direction == LegacyWorldDirectionInput::down,
            world_direction == LegacyWorldDirectionInput::right,
            keyboard_.edge(input::legacy_key::escape));
        if (directional_input_consumed) {
            keyboard_.consume_world_direction(world_direction);
        }
    } else if (walking &&
               isometric_move_.active_sector() != input::ScreenSector::none &&
               game_.ready_for_movement_step()) {
        std::optional<input::GridDirection> iso_direction;
        const auto alt_before = isometric_move_.alternation_index();
        const auto queued_before = game_.queued_movement_direction();
        const auto start_pos = game_.current_map_position();
        const auto decision = isometric_move_.resolve_step(
            [this](const input::GridDirection dir) {
                return game_.probe_movement_step(dir);
            });
        if (decision.action == input::MoveAction::step) {
            iso_direction = decision.direction;
        } else if (decision.action == input::MoveAction::face_only &&
                   game_.current_facing_direction() != decision.direction) {
            iso_direction = decision.direction;
        }
        const bool iso_left = iso_direction == input::GridDirection::left;
        const bool iso_up = iso_direction == input::GridDirection::up;
        const bool iso_down = iso_direction == input::GridDirection::down;
        const bool iso_right = iso_direction == input::GridDirection::right;
        const bool directional_input_consumed = game_.handle_world_input(
            iso_left,
            iso_up,
            iso_down,
            iso_right,
            keyboard_.edge(input::legacy_key::escape));
        if (stick_diagnostics_enabled_ && iso_direction.has_value()) {
            log_stick_step_diagnostics(
                now,
                alt_before,
                decision.slid,
                queued_before,
                iso_direction,
                start_pos,
                game_.current_map_position(),
                &key_repeat);
        }
        if (directional_input_consumed && !iso_direction.has_value() &&
            keyboard_.edge(input::legacy_key::escape)) {
            keyboard_.consume_edge(input::legacy_key::escape);
        }
    } else {
        const bool directional_input_consumed = game_.handle_world_input(
            false,
            false,
            false,
            false,
            keyboard_.edge(input::legacy_key::escape));
        if (directional_input_consumed &&
            keyboard_.edge(input::legacy_key::escape)) {
            keyboard_.consume_edge(input::legacy_key::escape);
        }
    }
    game_.set_scene_input_states(
        keyboard_.down(input::legacy_key::enter) ||
            keyboard_.down(input::legacy_key::space) ||
            keyboard_.down(input::legacy_key::keypad_insert),
        keyboard_.edge(input::legacy_key::escape),
        keyboard_.edge(input::legacy_key::weather_toggle));
}

void LegacyInputCoordinator::after_advance(
    input::KeyRepeatController& key_repeat) {
    synchronize();
    const auto input_now = std::chrono::steady_clock::now();
    consume_cheat_close_movement_reset(input_now, &key_repeat);
    if (game_.take_clear_scene_exit_key_states_request()) {
        keyboard_.clear_scene_exit_key_states();
        isometric_move_.reset();
        key_repeat.defer_movement_repeat(input_now);
    }
    sync_gamepad_prompt_state(input_now, &key_repeat);
    synchronize_repeat_context(key_repeat, input_now);
}

void LegacyInputCoordinator::after_present() {
    sync_scene_input_reset();
    if (game_.take_clear_scene_exit_key_states_request()) {
        keyboard_.clear_scene_exit_key_states();
    }
    sync_battle_confirmation();
}

void LegacyInputCoordinator::synchronize_repeat_context(
    input::KeyRepeatController& key_repeat,
    const std::chrono::steady_clock::time_point now) const noexcept {
    key_repeat.set_context(game_.direction_repeat_context(), now);
}

void LegacyInputCoordinator::synchronize() {
    sync_scene_input_reset();
    sync_battle_confirmation();
}

void LegacyInputCoordinator::sync_battle_confirmation() {
    if (game_.take_clear_battle_confirmation_states_request()) {
        keyboard_.clear_confirmation_states();
    }
    const auto direction = game_.take_clear_battle_menu_direction_request();
    if (direction != 0U) {
        keyboard_.clear_state(direction);
    }
    const auto cursor_key = game_.take_clear_battle_cursor_key_request();
    if (cursor_key == input::legacy_key::down) {
        keyboard_.consume_world_direction(
            input::LegacyWorldDirectionInput::down);
    } else if (cursor_key == input::legacy_key::right) {
        keyboard_.consume_world_direction(
            input::LegacyWorldDirectionInput::right);
    } else if (cursor_key == input::legacy_key::left) {
        keyboard_.consume_world_direction(
            input::LegacyWorldDirectionInput::left);
    } else if (cursor_key == input::legacy_key::up) {
        keyboard_.consume_world_direction(
            input::LegacyWorldDirectionInput::up);
    } else if (cursor_key == input::legacy_key::escape) {
        if (pending_system_back_battle_escape_) {
            pending_system_back_battle_escape_ = false;
        } else {
            keyboard_.clear_state(cursor_key);
        }
    } else if (cursor_key != 0U) {
        keyboard_.clear_state(cursor_key);
    }
    if (!game_.battle_escape_uses_cursor_state()) {
        pending_system_back_battle_escape_ = false;
    }
    const auto any_down = [this](const auto& keys) {
        return keyboard_.down(keys[0]) || keyboard_.down(keys[1]);
    };
    game_.set_battle_confirmation_state(
        keyboard_.down(input::legacy_key::enter) ||
        keyboard_.down(input::legacy_key::space) ||
        keyboard_.down(input::legacy_key::keypad_insert));
    game_.set_battle_menu_direction_states(
        keyboard_.down(input::legacy_key::down),
        keyboard_.down(input::legacy_key::up),
        keyboard_.down(input::legacy_key::left),
        keyboard_.down(input::legacy_key::right));
    game_.set_battle_cursor_input_states(
        any_down(input::legacy_key::world_down),
        any_down(input::legacy_key::world_right),
        any_down(input::legacy_key::world_left),
        any_down(input::legacy_key::world_up),
        keyboard_.down(input::legacy_key::escape) || pending_system_back_battle_escape_);
}

void LegacyInputCoordinator::sync_scene_input_reset() {
    switch (game_.take_scene_input_reset_request()) {
    case scene::SceneInputReset::confirmation_group:
        keyboard_.clear_confirmation_states();
        break;
    case scene::SceneInputReset::main_ui_edge:
        keyboard_.consume_edge(input::legacy_key::escape);
        break;
    case scene::SceneInputReset::weather_disable_edge:
        keyboard_.consume_edge(input::legacy_key::weather_toggle);
        break;
    case scene::SceneInputReset::none:
        break;
    }
}

void LegacyInputCoordinator::synchronize_name_text_input(
    SdlRuntimePlatform& platform) {
    const auto enabled = game_.wants_text_input();
    const auto force_reopen = enabled && game_.take_name_text_input_reopen_request();
    const auto force_hide = !enabled && game_.take_name_text_input_hide_request();
    if (platform.synchronize_name_text_input(
            enabled, game_.name_input_cursor_bytes(), force_reopen, force_hide)) {
        text_input_failure_reported_ = false;
        return;
    }

    if (!text_input_failure_reported_) {
        diagnostics::log_warning(
            std::string{"SDL text input synchronization failed: "} +
            SDL_GetError());
        text_input_failure_reported_ = true;
    }
    if (enabled) {
        game_.set_name_input_method(input::NameInputMethod::legacy);
        static_cast<void>(platform.synchronize_name_text_input(false, 0U, false, true));
    }
}

void LegacyInputCoordinator::dispatch_key_down(
    const compat::HostKey key,
    const bool repeat,
    const std::uint32_t frame_tick) {
    // F12 is outside the original 84-entry translation table and therefore
    // translates to zero. Handle this main-only host shortcut first without
    // changing the legacy keyboard table or state machine.
    if (!repeat && key == compat::HostKey::f12 &&
        game_.view() == app::LegacyGameView::name_entry) {
        game_.toggle_name_input_method();
        diagnostics::log_info(
            "name input method=" +
            std::string{
                game_.name_input_method() == input::NameInputMethod::modern
                    ? "modern"
                    : "legacy"});
        return;
    }

    // 世界小地图打开时长按缩放键连续缩放：原版键盘只在由松开变按下时产生按键，
    // 系统重复事件先按松开处理再重新按下。
    if (repeat && (game_.view() == app::LegacyGameView::exit_confirm ||
                   game_.world_minimap_teleport_confirm_open())) {
        return;
    }
    if (repeat && game_.view() == app::LegacyGameView::settings &&
        (key == compat::HostKey::left || key == compat::HostKey::right ||
         key == compat::HostKey::keypad_4 || key == compat::HostKey::keypad_6)) {
        return;
    }
    if (repeat && game_.view() == app::LegacyGameView::cheat_menu &&
        (key == compat::HostKey::page_up || key == compat::HostKey::page_down ||
         key == compat::HostKey::enter || key == compat::HostKey::keypad_enter ||
         key == compat::HostKey::escape || key == compat::HostKey::space ||
         key == compat::HostKey::keypad_0 || key == compat::HostKey::insert)) {
        return;
    }
    if (repeat && game_.item_category_paging_active() &&
        (key == compat::HostKey::page_up || key == compat::HostKey::page_down ||
         key == compat::HostKey::keypad_9 || key == compat::HostKey::keypad_3)) {
        return;
    }
    if (repeat && game_.world_minimap_open() &&
        (key == compat::HostKey::minus || key == compat::HostKey::equals ||
         key == compat::HostKey::keypad_minus || key == compat::HostKey::keypad_plus)) {
        keyboard_.handle_host_key(key, false);
    }
    // 战斗行动面板与武功列表中，小键盘0～9按数字快捷键处理，不当作方向键。
    if (const auto digit = keypad_digit(key);
        digit.has_value() && game_.battle_shortcut_menu_active()) {
        if (!repeat) {
            static_cast<void>(game_.handle_battle_action_shortcut(*digit));
        }
        return;
    }
    keyboard_.handle_host_key(key, true);
    sync_battle_confirmation();
    const auto translated_key = keyboard_.last_key();
    diagnostics::log_debug(
        "host key_down key=" + std::to_string(static_cast<int>(key)) +
        " repeat=" + (repeat ? std::string{"true"} : std::string{"false"}) +
        " translated=" + std::to_string(translated_key));
    if (translated_key == 0U) {
        return;
    }
    if (game_.is_world_minimap_key(translated_key) &&
        game_.world_minimap_accepts_key() &&
        !game_.world_minimap_teleport_confirm_open()) {
        if (!repeat) {
            game_.toggle_world_minimap();
        }
        return;
    }

    if (!repeat && game_.handle_battle_action_shortcut(translated_key)) {
        keyboard_.clear_last_key();
        return;
    }

    const bool minimap_open = game_.world_minimap_open();
    const bool defer_world_menu = !minimap_open &&
        translated_key == input::legacy_key::escape &&
        game_.view() == app::LegacyGameView::world;
    const bool defer_scene_input = !minimap_open &&
        game_.scene_loop_uses_key_states() &&
        (translated_key == input::legacy_key::escape ||
         translated_key == input::legacy_key::weather_toggle ||
         translated_key == input::legacy_key::enter ||
         translated_key == input::legacy_key::space ||
         translated_key == input::legacy_key::keypad_insert);
    if (translated_key == input::legacy_key::escape ||
        key == compat::HostKey::escape) {
        diagnostics::log_info(
            "dispatch_key_down escape check key=" +
            std::to_string(static_cast<int>(key)) +
            " translated=" + std::to_string(translated_key) +
            " is_escape=" +
            (translated_key == input::legacy_key::escape ? "true" : "false") +
            " view=" + std::to_string(static_cast<int>(game_.view())) +
            " defer_world_menu=" + (defer_world_menu ? "true" : "false") +
            " defer_scene_input=" + (defer_scene_input ? "true" : "false") +
            " battle_uses_keys=" +
            (game_.battle_menu_uses_key_states() ? "true" : "false"));
    }
    if (!defer_world_menu && !defer_scene_input &&
        !game_.battle_menu_uses_key_states()) {
        const auto key_state_reset = game_.handle_key(
            translated_key,
            keyboard_.down(input::legacy_key::left_control),
            keyboard_.down(input::legacy_key::left_shift) ||
                keyboard_.down(input::legacy_key::right_shift),
            frame_tick,
            repeat);
        if (key_state_reset == app::LegacyKeyStateReset::edge) {
            keyboard_.consume_edge(translated_key);
        } else if (key_state_reset == app::LegacyKeyStateReset::translated) {
            keyboard_.clear_state(translated_key);
        } else if (
            key_state_reset == app::LegacyKeyStateReset::down_translated) {
            keyboard_.clear_state(input::legacy_key::down);
        } else if (
            key_state_reset == app::LegacyKeyStateReset::confirmation_group) {
            keyboard_.clear_confirmation_states();
        } else if (translated_key == input::legacy_key::escape) {
            keyboard_.consume_edge(input::legacy_key::escape);
        }
    }
    keyboard_.clear_last_key();
}

void LegacyInputCoordinator::resync_speed_boost(
    const SdlRuntimePlatform& platform) noexcept {
    if (!platform.has_gamepad()) {
        speed_boost_.clear();
        return;
    }
    speed_boost_.resync_from_hardware(
        platform.left_trigger_raw(), platform.is_raw_l2_button_down());
}

void LegacyInputCoordinator::sync_speed_boost(
    const SdlRuntimePlatform& platform) noexcept {
    if (!platform.has_gamepad()) {
        speed_boost_.clear();
        return;
    }
    speed_boost_.update_axis(platform.left_trigger_raw());
    speed_boost_.update_button(platform.is_raw_l2_button_down());
}

std::uint32_t LegacyInputCoordinator::effective_speed_multiplier() const noexcept {
    return speed_boost_.effective_multiplier(
        game_.allows_speed_boost(), game_.gamepad_settings().speed_multiplier);
}

}  // namespace openlegend::platform::sdl3
