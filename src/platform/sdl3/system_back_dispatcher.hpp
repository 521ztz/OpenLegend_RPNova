#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"

namespace openlegend::platform::sdl3 {

enum class SystemBackOutcome : std::uint8_t {
    open_exit_confirm,
    equivalent_to_b,
    return_to_title,
    return_to_name_entry,
    noop,
};

NODISCARD inline std::string_view system_back_outcome_name(
    const SystemBackOutcome outcome) noexcept {
    switch (outcome) {
    case SystemBackOutcome::open_exit_confirm: return "open_exit_confirm";
    case SystemBackOutcome::equivalent_to_b: return "equivalent_to_b";
    case SystemBackOutcome::return_to_title: return "return_to_title";
    case SystemBackOutcome::return_to_name_entry: return "return_to_name_entry";
    case SystemBackOutcome::noop: return "noop";
    }
    return "noop";
}

// Unified handler for Android hardware back (HostEventType::system_back).
// Takes LegacyKeyboard by const reference so dispatching back can never mutate
// the physical B button's held/edge state.
inline SystemBackOutcome dispatch_system_back(
    app::LegacyGameRuntime& game,
    input::GamepadYesNoController& gamepad_yes_no,
    const input::LegacyKeyboard& keyboard,
    bool& pending_system_back_battle_escape,
    const std::chrono::steady_clock::time_point now,
    const std::uint32_t frame_tick) {
    if (game.can_open_exit_confirm()) {
        return game.handle_system_back()
            ? SystemBackOutcome::open_exit_confirm
            : SystemBackOutcome::noop;
    }
    if (game.translated_key_input_blocked() || game.uses_fade_frame_clock()) {
        return SystemBackOutcome::noop;
    }

    if (game.view() == app::LegacyGameView::attributes) {
        return game.return_to_name_entry_from_attributes()
            ? SystemBackOutcome::return_to_name_entry
            : SystemBackOutcome::noop;
    }
    if (game.view() == app::LegacyGameView::name_entry) {
        return game.cancel_name_entry_to_title()
            ? SystemBackOutcome::return_to_title
            : SystemBackOutcome::noop;
    }

    const auto cancel_key = gamepad_yes_no.resolve_system_back_cancel_key(now);
    if (!cancel_key.has_value()) {
        return SystemBackOutcome::noop;
    }

    const std::uint8_t translated_key =
        *cancel_key == compat::HostKey::n
            ? input::legacy_key::no
            : input::legacy_key::escape;

    // Never send Esc directly to free world/scene (Esc opens the main menu).
    const bool minimap_open = game.world_minimap_open();
    const bool defer_world_menu = !minimap_open &&
        translated_key == input::legacy_key::escape &&
        game.view() == app::LegacyGameView::world;
    const bool defer_scene_input = !minimap_open &&
        game.scene_loop_uses_key_states() &&
        translated_key == input::legacy_key::escape;
    if (defer_world_menu || defer_scene_input) {
        return SystemBackOutcome::noop;
    }

    if (game.view() == app::LegacyGameView::battle) {
        if (translated_key != input::legacy_key::escape) {
            return SystemBackOutcome::noop;
        }
        if (game.cancel_battle_automatic_mode_by_system_back()) {
            return SystemBackOutcome::equivalent_to_b;
        }
        if (game.battle_menu_uses_key_states()) {
            if (game.battle_escape_uses_cursor_state()) {
                pending_system_back_battle_escape = true;
                return SystemBackOutcome::equivalent_to_b;
            }
            return SystemBackOutcome::noop;
        }
        if (!game.battle_direct_escape_active()) {
            return SystemBackOutcome::noop;
        }
        const bool control_down = keyboard.down(input::legacy_key::left_control);
        const bool shift_down = keyboard.down(input::legacy_key::left_shift) ||
            keyboard.down(input::legacy_key::right_shift);
        static_cast<void>(game.handle_key(
            translated_key, control_down, shift_down, frame_tick, false));
        return SystemBackOutcome::equivalent_to_b;
    }

    const bool control_down = keyboard.down(input::legacy_key::left_control);
    const bool shift_down = keyboard.down(input::legacy_key::left_shift) ||
        keyboard.down(input::legacy_key::right_shift);
    static_cast<void>(game.handle_key(
        translated_key, control_down, shift_down, frame_tick, false));
    return SystemBackOutcome::equivalent_to_b;
}

}  // namespace openlegend::platform::sdl3
