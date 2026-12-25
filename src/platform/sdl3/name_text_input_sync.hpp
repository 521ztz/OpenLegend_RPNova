#pragma once

#include "openlegend/attributes.hpp"

namespace openlegend::platform::sdl3 {

struct NameTextInputSyncPlan {
    bool call_start_text_input{};
    bool call_stop_text_input{};
    bool call_android_reopen_notify{};
    bool android_fallback_show{};
    bool android_fallback_hide{};
};

// Guarantees at most one effective show call per open and one effective hide
// call per close, and avoids posting COMMAND_TEXTEDIT_HIDE when the system
// down-triangle has already hidden the keyboard.
NODISCARD constexpr NameTextInputSyncPlan plan_name_text_input_sync(
    const bool enabled,
    const bool force_reopen,
    const bool force_hide,
    const bool text_input_active,
    const bool screen_keyboard_shown) noexcept {
    NameTextInputSyncPlan plan{};
    if (!enabled) {
        if (text_input_active || screen_keyboard_shown) {
            plan.call_stop_text_input = true;
        } else if (force_hide) {
            plan.android_fallback_hide = true;
        }
        return plan;
    }
    if (!text_input_active || force_reopen) {
        plan.call_start_text_input = true;
    }
    if (force_reopen) {
        plan.call_android_reopen_notify = true;
        plan.android_fallback_show = screen_keyboard_shown;
    }
    return plan;
}

}  // namespace openlegend::platform::sdl3
