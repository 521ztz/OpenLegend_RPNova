#include "openlegend/input/gamepad_yes_no_controller.hpp"

#include <algorithm>

namespace openlegend::input {

void GamepadYesNoController::set_swap_ab(const bool swapped) noexcept {
    if (held_buttons_mask_ != 0U) {
        if (swapped == swap_ab_) {
            pending_swap_ab_.reset();
        } else {
            pending_swap_ab_ = swapped;
        }
        return;
    }
    pending_swap_ab_.reset();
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
    case dpad_up: return dpad_8way_walking_ ? compat::HostKey::unknown : compat::HostKey::up;
    case dpad_down: return dpad_8way_walking_ ? compat::HostKey::unknown : compat::HostKey::down;
    case dpad_left: return dpad_8way_walking_ ? compat::HostKey::unknown : compat::HostKey::left;
    case dpad_right: return dpad_8way_walking_ ? compat::HostKey::unknown : compat::HostKey::right;
    case north: return compat::HostKey::m;
    case left_shoulder:
        if (minimap_open_) {
            return compat::HostKey::unknown;
        }
        return paging_active_ ? compat::HostKey::page_up : compat::HostKey::unknown;
    case right_shoulder:
        if (minimap_open_) {
            return compat::HostKey::unknown;
        }
        return paging_active_ ? compat::HostKey::page_down : compat::HostKey::unknown;
    case south:
    case east:
        if (button == confirm_button()) {
            return compat::HostKey::enter;
        }
        return walking_cancel_suppressed_ ? compat::HostKey::unknown : compat::HostKey::escape;
    default:
        return compat::HostKey::unknown;
    }
}

void GamepadYesNoController::set_paging_repeat_enabled(const bool enabled) noexcept {
    if (paging_repeat_enabled_ && !enabled) {
        const auto shoulder_mask =
            button_bit(compat::GamepadButton::left_shoulder) |
            button_bit(compat::GamepadButton::right_shoulder);
        require_release_mask_ |= (held_buttons_mask_ & shoulder_mask);
    }
    paging_repeat_enabled_ = enabled;
}

void GamepadYesNoController::set_attributes_roll_active(const bool active) noexcept {
    if (active && !attributes_roll_active_) {
        require_release_mask_ |= held_buttons_mask_;
    }
    attributes_roll_active_ = active;
}

void GamepadYesNoController::set_name_entry_state(
    const bool active,
    const bool modern_active,
    const bool soft_keyboard_visible) noexcept {
    if (active &&
        (!name_entry_active_ ||
         name_entry_modern_active_ != modern_active ||
         name_entry_keyboard_visible_ != soft_keyboard_visible)) {
        require_release_mask_ |= held_buttons_mask_;
        start_hold_active_ = false;
        start_close_pending_ = false;
    }
    name_entry_active_ = active;
    name_entry_modern_active_ = active && modern_active;
    name_entry_keyboard_visible_ = active && modern_active && soft_keyboard_visible;
}

void GamepadYesNoController::set_cheat_menu_open(const bool open) noexcept {
    if (cheat_menu_open_ == open) {
        return;
    }
    cheat_menu_open_ = open;
    select_hold_active_ = false;
    const auto back_bit = button_bit(compat::GamepadButton::back);
    if ((held_buttons_mask_ & back_bit) != 0U) {
        require_release_mask_ |= back_bit;
    }
}

void GamepadYesNoController::set_settings_menu_open(const bool open) noexcept {
    if (settings_menu_open_ == open) {
        return;
    }
    settings_menu_open_ = open;
    start_hold_active_ = false;
    start_close_pending_ = false;
    const auto start_bit = button_bit(compat::GamepadButton::start);
    if ((held_buttons_mask_ & start_bit) != 0U) {
        require_release_mask_ |= start_bit;
    }
}

void GamepadYesNoController::set_exit_confirm_open(const bool open) noexcept {
    if (exit_confirm_open_ == open) {
        return;
    }
    exit_confirm_open_ = open;
    if (open) {
        require_release_mask_ |= held_buttons_mask_;
        start_hold_active_ = false;
        start_close_pending_ = false;
        select_hold_active_ = false;
        delete_hold_active_ = false;
    }
}

void GamepadYesNoController::set_start_allowed(const bool allowed) noexcept {
    if (start_allowed_ == allowed) {
        return;
    }
    start_allowed_ = allowed;
    if (!allowed) {
        start_hold_active_ = false;
        start_close_pending_ = false;
        const auto start_bit = button_bit(compat::GamepadButton::start);
        if ((held_buttons_mask_ & start_bit) != 0U) {
            require_release_mask_ |= start_bit;
        }
    }
}

void GamepadYesNoController::set_game_menu_close_allowed(const bool allowed) noexcept {
    if (game_menu_close_allowed_ == allowed) {
        return;
    }
    game_menu_close_allowed_ = allowed;
    start_hold_active_ = false;
    start_close_pending_ = false;
    const auto start_bit = button_bit(compat::GamepadButton::start);
    if ((held_buttons_mask_ & start_bit) != 0U) {
        require_release_mask_ |= start_bit;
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
    select_hold_active_ = false;
    start_hold_active_ = false;
    start_close_pending_ = false;
}

std::vector<GamepadSpecialAction> GamepadYesNoController::take_special_actions() {
    std::vector<GamepadSpecialAction> drained;
    drained.swap(special_actions_);
    return drained;
}

std::vector<GamepadKeyAction> GamepadYesNoController::release_active_dpad_keys() {
    std::vector<GamepadKeyAction> actions;
    using enum compat::GamepadButton;
    for (const auto button : {dpad_up, dpad_down, dpad_left, dpad_right}) {
        const auto index = static_cast<std::size_t>(button);
        if (const auto tracked = active_normal_keys_[index];
            tracked != compat::HostKey::unknown) {
            active_normal_keys_[index] = compat::HostKey::unknown;
            actions.push_back(GamepadKeyAction{tracked, false, true});
        }
    }
    return actions;
}

std::optional<compat::HostKey> GamepadYesNoController::resolve_system_back_cancel_key(
    const std::chrono::steady_clock::time_point now) noexcept {
    // Hardware back always means Cancel regardless of swap_ab, and never
    // mutates held button bits, require_release_mask_, or long-press timers.
    if (exit_confirm_open_) {
        return compat::HostKey::escape;
    }
    if (mode_ == YesNoPromptMode::none) {
        if (walking_cancel_suppressed_) {
            return std::nullopt;
        }
        return compat::HostKey::escape;
    }
    if (now - prompt_started_at_ < kPromptGuardDuration) {
        return std::nullopt;
    }
    if (mode_ == YesNoPromptMode::delete_confirmation) {
        delete_hold_active_ = false;
    }
    return compat::HostKey::n;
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
        if (button == compat::GamepadButton::back) {
            select_hold_active_ = false;
        }
        if (button == compat::GamepadButton::start) {
            if (start_close_pending_) {
                start_close_pending_ = false;
                if (mode_ == YesNoPromptMode::none && settings_menu_open_ &&
                    (now - start_hold_started_at_ < kLongPressHoldDuration)) {
                    special_actions_.push_back(GamepadSpecialAction::close_settings_menu);
                }
            } else if (start_hold_active_) {
                start_hold_active_ = false;
                if (mode_ == YesNoPromptMode::none && start_allowed_ &&
                    !settings_menu_open_) {
                    const auto start_elapsed = now - start_hold_started_at_;
                    if (start_elapsed < kLongPressHoldDuration) {
                        special_actions_.push_back(GamepadSpecialAction::open_game_menu);
                    } else {
                        const auto back_bit = button_bit(compat::GamepadButton::back);
                        const bool select_ready =
                            !cheat_menu_open_ && select_hold_active_ &&
                            (held_buttons_mask_ & back_bit) != 0U &&
                            (now - select_hold_started_at_ >= kLongPressHoldDuration);
                        const bool select_earlier =
                            select_ready &&
                            (select_hold_started_at_ < start_hold_started_at_ ||
                             (select_hold_started_at_ == start_hold_started_at_ &&
                              select_hold_order_ < start_hold_order_));
                        if (select_earlier) {
                            select_hold_active_ = false;
                            require_release_mask_ |= back_bit;
                            special_actions_.push_back(
                                GamepadSpecialAction::open_cheat_menu);
                        } else {
                            if (select_hold_active_) {
                                select_hold_active_ = false;
                                if ((held_buttons_mask_ & back_bit) != 0U) {
                                    require_release_mask_ |= back_bit;
                                }
                            }
                            special_actions_.push_back(
                                GamepadSpecialAction::open_settings_menu);
                        }
                    }
                }
            }
        }
        if (const auto tracked = active_normal_keys_[index];
            tracked != compat::HostKey::unknown) {
            active_normal_keys_[index] = compat::HostKey::unknown;
            actions.push_back(GamepadKeyAction{tracked, false, true});
        }
        if (held_buttons_mask_ == 0U && pending_swap_ab_.has_value()) {
            swap_ab_ = *pending_swap_ab_;
            pending_swap_ab_.reset();
            delete_hold_active_ = false;
        }
        return actions;
    }

    const bool was_held = (held_buttons_mask_ & bit) != 0U;
    held_buttons_mask_ |= bit;

    if (exit_confirm_open_) {
        if (repeat || was_held || (require_release_mask_ & bit) != 0U) {
            return actions;
        }
        compat::HostKey mapped = compat::HostKey::unknown;
        switch (button) {
        case compat::GamepadButton::dpad_up: mapped = compat::HostKey::up; break;
        case compat::GamepadButton::dpad_down: mapped = compat::HostKey::down; break;
        case compat::GamepadButton::dpad_left: mapped = compat::HostKey::left; break;
        case compat::GamepadButton::dpad_right: mapped = compat::HostKey::right; break;
        case compat::GamepadButton::south:
        case compat::GamepadButton::east:
            mapped = button == confirm_button()
                ? compat::HostKey::enter
                : compat::HostKey::escape;
            break;
        default:
            break;
        }
        if (mapped != compat::HostKey::unknown) {
            active_normal_keys_[index] = mapped;
            actions.push_back(GamepadKeyAction{mapped, true, false});
        }
        return actions;
    }

    if (button == compat::GamepadButton::start && game_menu_close_allowed_) {
        if (!repeat && !was_held && (require_release_mask_ & bit) == 0U) {
            require_release_mask_ |= bit;
            start_hold_active_ = false;
            start_close_pending_ = false;
            delete_hold_active_ = false;
            special_actions_.push_back(GamepadSpecialAction::close_game_menu);
        }
        return actions;
    }

    if (mode_ == YesNoPromptMode::none) {
        if (repeat) {
            return actions;
        }
        if (name_entry_active_ && button == cancel_button()) {
            if (!was_held && (require_release_mask_ & bit) == 0U) {
                require_release_mask_ |= bit;
                special_actions_.push_back(
                    GamepadSpecialAction::backspace_or_cancel_name_entry);
            }
            return actions;
        }
        if (name_entry_modern_active_) {
            if (button == compat::GamepadButton::west ||
                button == compat::GamepadButton::north) {
                return actions;
            }
            if (button == compat::GamepadButton::start) {
                if (!was_held && (require_release_mask_ & bit) == 0U) {
                    require_release_mask_ |= bit;
                    start_hold_active_ = false;
                    start_close_pending_ = false;
                    special_actions_.push_back(
                        GamepadSpecialAction::confirm_name_entry);
                }
                return actions;
            }
            if (button == confirm_button()) {
                if (!was_held && (require_release_mask_ & bit) == 0U) {
                    require_release_mask_ |= bit;
                    special_actions_.push_back(
                        name_entry_keyboard_visible_
                            ? GamepadSpecialAction::dismiss_name_keyboard
                            : GamepadSpecialAction::open_name_keyboard);
                }
                return actions;
            }
        }
        if (button == compat::GamepadButton::west) {
            if (save_list_active_) {
                actions.push_back(GamepadKeyAction{compat::HostKey::d, true, false});
                actions.push_back(GamepadKeyAction{compat::HostKey::d, false, false});
            } else if (!was_held && (require_release_mask_ & bit) == 0U) {
                special_actions_.push_back(GamepadSpecialAction::toggle_status_items);
            }
            return actions;
        }
        if (button == compat::GamepadButton::start) {
            if (!was_held && (require_release_mask_ & bit) == 0U) {
                if (!start_allowed_) {
                    require_release_mask_ |= bit;
                } else if (settings_menu_open_) {
                    start_close_pending_ = true;
                    start_hold_started_at_ = now;
                } else {
                    start_hold_active_ = true;
                    start_hold_started_at_ = now;
                    start_hold_order_ = ++hold_sequence_;
                }
            }
            return actions;
        }
        if (button == compat::GamepadButton::back) {
            if (!was_held && (require_release_mask_ & bit) == 0U) {
                if (cheat_menu_open_) {
                    select_hold_active_ = false;
                    require_release_mask_ |= bit;
                    special_actions_.push_back(GamepadSpecialAction::close_cheat_menu);
                } else {
                    select_hold_active_ = true;
                    select_hold_started_at_ = now;
                    select_hold_order_ = ++hold_sequence_;
                }
            }
            return actions;
        }
        if (!paging_repeat_enabled_ &&
            (button == compat::GamepadButton::left_shoulder ||
             button == compat::GamepadButton::right_shoulder)) {
            if (was_held || (require_release_mask_ & bit) != 0U) {
                return actions;
            }
            const auto key = normal_key_for_button(button);
            if (key != compat::HostKey::unknown) {
                active_normal_keys_[index] = key;
                actions.push_back(GamepadKeyAction{key, true, false});
            }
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
        if (attributes_roll_active_) {
            if (button == compat::GamepadButton::west) {
                special_actions_.push_back(GamepadSpecialAction::apply_baberuth_attributes);
            } else if (button == compat::GamepadButton::north) {
                require_release_mask_ |= bit;
                actions.push_back(GamepadKeyAction{compat::HostKey::n, true, false});
                actions.push_back(GamepadKeyAction{compat::HostKey::n, false, false});
            } else if (button == confirm_button() || button == compat::GamepadButton::start) {
                require_release_mask_ |= bit;
                actions.push_back(GamepadKeyAction{compat::HostKey::y, true, false});
                actions.push_back(GamepadKeyAction{compat::HostKey::y, false, false});
            } else if (button == cancel_button()) {
                require_release_mask_ |= bit;
                special_actions_.push_back(GamepadSpecialAction::return_to_name_entry);
            }
            return actions;
        }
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
    if (mode_ == YesNoPromptMode::none && !exit_confirm_open_) {
        const auto start_bit = button_bit(compat::GamepadButton::start);
        const auto back_bit = button_bit(compat::GamepadButton::back);
        if (start_close_pending_) {
            if ((held_buttons_mask_ & start_bit) == 0U) {
                start_close_pending_ = false;
            } else if (now - start_hold_started_at_ >= kLongPressHoldDuration) {
                start_close_pending_ = false;
                require_release_mask_ |= start_bit;
            }
        }
        if (start_hold_active_ && ((held_buttons_mask_ & start_bit) == 0U ||
                                   !start_allowed_ || settings_menu_open_)) {
            start_hold_active_ = false;
        }
        if (select_hold_active_ && ((held_buttons_mask_ & back_bit) == 0U ||
                                    cheat_menu_open_)) {
            select_hold_active_ = false;
        }
        const bool start_ready = start_hold_active_ &&
            (now - start_hold_started_at_ >= kLongPressHoldDuration);
        const bool select_ready = select_hold_active_ &&
            (now - select_hold_started_at_ >= kLongPressHoldDuration);
        if (start_ready || select_ready) {
            const bool pick_start = start_ready &&
                (!select_ready ||
                 start_hold_started_at_ < select_hold_started_at_ ||
                 (start_hold_started_at_ == select_hold_started_at_ &&
                  start_hold_order_ < select_hold_order_));
            if (pick_start) {
                start_hold_active_ = false;
                require_release_mask_ |= start_bit;
                if (select_hold_active_) {
                    select_hold_active_ = false;
                    if ((held_buttons_mask_ & back_bit) != 0U) {
                        require_release_mask_ |= back_bit;
                    }
                }
                special_actions_.push_back(GamepadSpecialAction::open_settings_menu);
            } else {
                select_hold_active_ = false;
                require_release_mask_ |= back_bit;
                if (start_hold_active_) {
                    start_hold_active_ = false;
                    if ((held_buttons_mask_ & start_bit) != 0U) {
                        require_release_mask_ |= start_bit;
                    }
                }
                special_actions_.push_back(GamepadSpecialAction::open_cheat_menu);
            }
        }
    }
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
    std::optional<std::chrono::nanoseconds> soonest;
    const auto consider = [&](const std::chrono::steady_clock::time_point started_at,
                              const std::chrono::milliseconds duration) {
        const auto elapsed = now - started_at;
        const auto remaining = elapsed >= duration
            ? std::chrono::nanoseconds::zero()
            : std::chrono::duration_cast<std::chrono::nanoseconds>(duration - elapsed);
        if (!soonest.has_value() || remaining < *soonest) {
            soonest = remaining;
        }
    };
    if (mode_ == YesNoPromptMode::delete_confirmation && delete_hold_active_) {
        consider(delete_hold_started_at_, kDeleteConfirmHoldDuration);
    }
    if (mode_ == YesNoPromptMode::none && !exit_confirm_open_ &&
        !cheat_menu_open_ && select_hold_active_) {
        consider(select_hold_started_at_, kLongPressHoldDuration);
    }
    if (mode_ == YesNoPromptMode::none && !exit_confirm_open_ &&
        start_allowed_ && !settings_menu_open_ && start_hold_active_) {
        consider(start_hold_started_at_, kLongPressHoldDuration);
    }
    return soonest;
}

void GamepadYesNoController::reset() noexcept {
    save_list_active_ = false;
    attributes_roll_active_ = false;
    name_entry_active_ = false;
    name_entry_modern_active_ = false;
    name_entry_keyboard_visible_ = false;
    paging_active_ = false;
    paging_repeat_enabled_ = true;
    minimap_open_ = false;
    cheat_menu_open_ = false;
    settings_menu_open_ = false;
    exit_confirm_open_ = false;
    start_allowed_ = true;
    game_menu_close_allowed_ = false;
    walking_cancel_suppressed_ = false;
    dpad_8way_walking_ = false;
    mode_ = YesNoPromptMode::none;
    prompt_started_at_ = {};
    held_buttons_mask_ = 0U;
    require_release_mask_ = 0U;
    if (pending_swap_ab_.has_value()) {
        swap_ab_ = *pending_swap_ab_;
        pending_swap_ab_.reset();
    }
    active_normal_keys_.fill(compat::HostKey::unknown);
    delete_hold_active_ = false;
    delete_hold_started_at_ = {};
    select_hold_active_ = false;
    select_hold_started_at_ = {};
    select_hold_order_ = 0U;
    start_hold_active_ = false;
    start_close_pending_ = false;
    start_hold_started_at_ = {};
    start_hold_order_ = 0U;
    hold_sequence_ = 0U;
    special_actions_.clear();
}

}  // namespace openlegend::input
