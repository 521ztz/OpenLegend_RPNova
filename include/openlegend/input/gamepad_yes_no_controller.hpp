#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/compat/runtime_platform.hpp"

namespace openlegend::input {

enum class YesNoPromptMode : std::uint8_t {
    none,
    standard,
    delete_confirmation,
};

struct GamepadKeyAction {
    compat::HostKey key{compat::HostKey::unknown};
    bool pressed{};
    bool allow_repeat{true};
};

class GamepadYesNoController {
public:
    static constexpr std::chrono::milliseconds kPromptGuardDuration{300};
    static constexpr std::chrono::milliseconds kDeleteConfirmHoldDuration{1000};

    void set_swap_ab(bool swapped) noexcept;

    NODISCARD bool swap_ab() const noexcept { return swap_ab_; }

    void set_save_list_active(bool active) noexcept { save_list_active_ = active; }

    NODISCARD bool save_list_active() const noexcept { return save_list_active_; }

    NODISCARD YesNoPromptMode prompt_mode() const noexcept { return mode_; }

    NODISCARD compat::GamepadButton confirm_button() const noexcept {
        return swap_ab_ ? compat::GamepadButton::east : compat::GamepadButton::south;
    }

    NODISCARD compat::GamepadButton cancel_button() const noexcept {
        return swap_ab_ ? compat::GamepadButton::south : compat::GamepadButton::east;
    }

    void sync_prompt_mode(
        YesNoPromptMode mode, std::chrono::steady_clock::time_point now) noexcept;

    NODISCARD std::vector<GamepadKeyAction> handle_button(
        compat::GamepadButton button,
        bool pressed,
        bool repeat,
        std::chrono::steady_clock::time_point now);

    NODISCARD std::vector<GamepadKeyAction> poll_hold(
        std::chrono::steady_clock::time_point now);

    NODISCARD std::optional<std::chrono::nanoseconds> time_until_hold_complete(
        std::chrono::steady_clock::time_point now) const noexcept;

    void reset() noexcept;

private:
    static constexpr std::size_t kButtonCount = 16U;

    NODISCARD static std::uint32_t button_bit(compat::GamepadButton button) noexcept;

    NODISCARD compat::HostKey normal_key_for_button(
        compat::GamepadButton button) const noexcept;

    bool swap_ab_{};
    bool save_list_active_{};
    YesNoPromptMode mode_{YesNoPromptMode::none};
    std::chrono::steady_clock::time_point prompt_started_at_{};
    std::uint32_t held_buttons_mask_{};
    std::uint32_t require_release_mask_{};
    std::array<compat::HostKey, kButtonCount> active_normal_keys_{};
    bool delete_hold_active_{};
    std::chrono::steady_clock::time_point delete_hold_started_at_{};
};

}  // namespace openlegend::input
