#include "openlegend/input/gamepad_yes_no_controller.hpp"

#include <algorithm>

namespace openlegend::input {

void GamepadYesNoController::set_swap_ab(const bool swapped) noexcept {
    if (swap_ab_ == swapped) {
        return;
    }
    swap_ab_ = swapped;
    delete_hold_active_ = false;
}

std::uint32_t GamepadYesNoController::button_bit(
    const compat::GamepadButton button) noexcept {
    const auto index = static_cast<std::size_t>(button);
    if (button == compat::GamepadButton::none || index >= kButtonCount) {
        return 0U;
    }
    return std::uint32_t{1U} << index;
}

compat::HostKey GamepadYesNoController::normal_key_for_button(
    const compat::GamepadButton button) const noexcept {
    using enum compat::GamepadButton;
    switch (button) {
    case dpad_up: return compat::HostKey::up;
    case dpad_down: return compat::HostKey::down;
    case dpad_left: return compat::HostKey::left;
    case dpad_right: return compat::HostKey::right;
    case north: return compat::HostKey::m;
    case south:
    case east:
        if (button == confirm_button()) {
            return compat::HostKey::enter;
        }
        return compat::HostKey::escape;
    default:
        return compat::HostKey::unknown;
    }
}

void GamepadYesNoController::sync_prompt_mode(
    const YesNoPromptMode mode,
    const std::chrono::steady_clock::time_point now) noexcept {
    if (mode_ == mode) {
        return;
    }
    mode_ = mode;
    prompt_started_at_ = now;
    require_release_mask_ = held_buttons_mask_;
    delete_hold_active_ = false;
}

std::vector<GamepadKeyAction> GamepadYesNoController::handle_button(
    const compat::GamepadButton button,
    const bool pressed,
    const bool repeat,
    const std::chrono::steady_clock::time_point now) {
    std::vector<GamepadKeyAction> actions;
    const auto bit = button_bit(button);
    const auto index = static_cast<std::size_t>(button);
    if (bit == 0U) {
        return actions;
    }

    if (!pressed) {
        held_buttons_mask_ &= ~bit;
        require_release_mask_ &= ~bit;
        if (button == confirm_button()) {
            delete_hold_active_ = false;
        }
        if (const auto tracked = active_normal_keys_[index];
            tracked != compat::HostKey::unknown) {
            active_normal_keys_[index] = compat::HostKey::unknown;
            actions.push_back(GamepadKeyAction{tracked, false, true});
        }
        return actions;
    }

    const bool was_held = (held_buttons_mask_ & bit) != 0U;
    held_buttons_mask_ |= bit;

    if (mode_ == YesNoPromptMode::none) {
        if (repeat) {
            return actions;
        }
        if (save_list_active_ && button == compat::GamepadButton::west) {
            actions.push_back(GamepadKeyAction{compat::HostKey::d, true, false});
            actions.push_back(GamepadKeyAction{compat::HostKey::d, false, false});
            return actions;
        }
        const auto key = normal_key_for_button(button);
        if (key != compat::HostKey::unknown) {
            active_normal_keys_[index] = key;
            actions.push_back(GamepadKeyAction{key, true, true});
        }
        return actions;
    }

    // Y/N prompts never accept key repeat, held-across-transition buttons, or
    // presses inside the initial guard window.
    if (repeat || was_held || (require_release_mask_ & bit) != 0U) {
        return actions;
    }
    if (now - prompt_started_at_ < kPromptGuardDuration) {
        require_release_mask_ |= bit;
        return actions;
    }

    if (mode_ == YesNoPromptMode::standard) {
        if (button == confirm_button()) {
            actions.push_back(GamepadKeyAction{compat::HostKey::y, true, false});
            actions.push_back(GamepadKeyAction{compat::HostKey::y, false, false});
        } else if (button == cancel_button()) {
            actions.push_back(GamepadKeyAction{compat::HostKey::n, true, false});
            actions.push_back(GamepadKeyAction{compat::HostKey::n, false, false});
        }
        return actions;
    }

    // delete_confirmation: hold confirm button for 1s to confirm yes; any other
    // button (including cancel) immediately cancels with no.
    if (button == confirm_button()) {
        delete_hold_active_ = true;
        delete_hold_started_at_ = now;
        return actions;
    }

    delete_hold_active_ = false;
    actions.push_back(GamepadKeyAction{compat::HostKey::n, true, false});
    actions.push_back(GamepadKeyAction{compat::HostKey::n, false, false});
    return actions;
}

std::vector<GamepadKeyAction> GamepadYesNoController::poll_hold(
    const std::chrono::steady_clock::time_point now) {
    std::vector<GamepadKeyAction> actions;
    if (mode_ != YesNoPromptMode::delete_confirmation || !delete_hold_active_) {
        return actions;
    }
    const auto bit = button_bit(confirm_button());
    if ((held_buttons_mask_ & bit) == 0U) {
        delete_hold_active_ = false;
        return actions;
    }
    if (now - delete_hold_started_at_ < kDeleteConfirmHoldDuration) {
        return actions;
    }
    delete_hold_active_ = false;
    require_release_mask_ |= bit;
    actions.push_back(GamepadKeyAction{compat::HostKey::y, true, false});
    actions.push_back(GamepadKeyAction{compat::HostKey::y, false, false});
    return actions;
}

std::optional<std::chrono::nanoseconds> GamepadYesNoController::time_until_hold_complete(
    const std::chrono::steady_clock::time_point now) const noexcept {
    if (mode_ != YesNoPromptMode::delete_confirmation || !delete_hold_active_) {
        return std::nullopt;
    }
    const auto elapsed = now - delete_hold_started_at_;
    if (elapsed >= kDeleteConfirmHoldDuration) {
        return std::chrono::nanoseconds::zero();
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        kDeleteConfirmHoldDuration - elapsed);
}

void GamepadYesNoController::reset() noexcept {
    save_list_active_ = false;
    mode_ = YesNoPromptMode::none;
    prompt_started_at_ = {};
    held_buttons_mask_ = 0U;
    require_release_mask_ = 0U;
    active_normal_keys_.fill(compat::HostKey::unknown);
    delete_hold_active_ = false;
    delete_hold_started_at_ = {};
}

}  // namespace openlegend::input
