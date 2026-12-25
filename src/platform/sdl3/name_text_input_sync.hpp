#pragma once

#include <cstdint>

#include "openlegend/attributes.hpp"

namespace openlegend::platform::sdl3 {

// Android InputType flags matching SDL 3.4.12 default text input (0x3c001).
inline constexpr std::int32_t kAndroidInputTypeClassText = 0x00000001;
inline constexpr std::int32_t kAndroidInputTypeTextVariationNormal = 0x00000000;
inline constexpr std::int32_t kAndroidInputTypeTextFlagCapSentences = 0x00004000;
inline constexpr std::int32_t kAndroidInputTypeTextFlagAutoCorrect = 0x00008000;
inline constexpr std::int32_t kAndroidInputTypeTextFlagAutoComplete = 0x00010000;
inline constexpr std::int32_t kAndroidInputTypeTextFlagMultiLine = 0x00020000;
inline constexpr std::int32_t kAndroidInputTypeTextFlagNoSuggestions = 0x00080000;
inline constexpr std::int32_t kSdlDefaultAndroidTextInputType =
    kAndroidInputTypeClassText |
    kAndroidInputTypeTextVariationNormal |
    kAndroidInputTypeTextFlagCapSentences |
    kAndroidInputTypeTextFlagAutoCorrect |
    kAndroidInputTypeTextFlagAutoComplete |
    kAndroidInputTypeTextFlagMultiLine;

enum class ImeCompositionKind : std::uint8_t {
    none = 0,
    latin_composing = 1,
    blocking_composing = 2,
};

NODISCARD constexpr std::int32_t build_name_entry_android_input_type(
    const std::int32_t sdl_default = kSdlDefaultAndroidTextInputType) noexcept {
    return (sdl_default &
            ~(kAndroidInputTypeTextFlagAutoCorrect | kAndroidInputTypeTextFlagAutoComplete)) |
        kAndroidInputTypeTextFlagNoSuggestions;
}

struct NameTextInputSyncPlan {
    bool call_start_text_input{};
    bool call_stop_text_input{};
    bool call_android_reopen_notify{};
    bool android_fallback_show{};
    bool android_fallback_hide{};
};

// Guarantees at most one effective show call per explicit open and one
// effective hide call per explicit close. Passive OS/down-triangle/Android 13-14
// Back hides (force_hide=false) emit zero hide calls, and non-forced enabled
// frames (force_reopen=false) never auto-reopen SDL text input.
NODISCARD constexpr NameTextInputSyncPlan plan_name_text_input_sync(
    const bool enabled,
    const bool force_reopen,
    const bool force_hide,
    const bool text_input_active,
    const bool screen_keyboard_shown) noexcept {
    NameTextInputSyncPlan plan{};
    if (!enabled) {
        if (!force_hide) {
            return plan;
        }
        if (text_input_active) {
            plan.call_stop_text_input = true;
        } else if (screen_keyboard_shown) {
            plan.android_fallback_hide = true;
        }
        return plan;
    }
    if (!force_reopen) {
        return plan;
    }
    plan.call_android_reopen_notify = true;
    if (!text_input_active) {
        plan.call_start_text_input = true;
    } else {
        plan.android_fallback_show = true;
    }
    return plan;
}

}  // namespace openlegend::platform::sdl3
