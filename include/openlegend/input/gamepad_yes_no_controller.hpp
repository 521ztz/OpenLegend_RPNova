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

enum class GamepadSpecialAction : std::uint8_t {
    none,
    toggle_status_items,
    open_settings_menu,
    open_cheat_menu,
    close_cheat_menu,
    apply_baberuth_attributes,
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
    static constexpr std::chrono::milliseconds kSelectHoldDuration{600};

    void set_swap_ab(bool swapped) noexcept;

    NODISCARD bool swap_ab() const noexcept { return swap_ab_; }

    NODISCARD bool has_pending_swap_ab() const noexcept {
        return pending_swap_ab_.has_value();
    }

    NODISCARD bool any_button_held() const noexcept {
        return held_buttons_mask_ != 0U;
    }

    void set_save_list_active(bool active) noexcept { save_list_active_ = active; }

    NODISCARD bool save_list_active() const noexcept { return save_list_active_; }

    void set_attributes_roll_active(bool active) noexcept;

    NODISCARD bool attributes_roll_active() const noexcept { return attributes_roll_active_; }

    void set_paging_active(bool active) noexcept { paging_active_ = active; }

    NODISCARD bool paging_active() const noexcept { return paging_active_; }

    void set_paging_repeat_enabled(bool enabled) noexcept;

    NODISCARD bool paging_repeat_enabled() const noexcept {
        return paging_repeat_enabled_;
    }

    void set_minimap_open(bool open) noexcept { minimap_open_ = open; }

    NODISCARD bool minimap_open() const noexcept { return minimap_open_; }

    void set_cheat_menu_open(bool open) noexcept;

    NODISCARD bool cheat_menu_open() const noexcept { return cheat_menu_open_; }

    void set_dpad_8way_walking(bool active) noexcept { dpad_8way_walking_ = active; }

    NODISCARD bool dpad_8way_walking() const noexcept { return dpad_8way_walking_; }

    NODISCARD std::vector<GamepadSpecialAction> take_special_actions();

    NODISCARD std::vector<GamepadKeyAction> release_active_dpad_keys();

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
    std::optional<bool> pending_swap_ab_;
    bool save_list_active_{};
    bool attributes_roll_active_{};
    bool paging_active_{};
    bool paging_repeat_enabled_{true};
    bool minimap_open_{};
    bool cheat_menu_open_{};
    bool dpad_8way_walking_{};
    YesNoPromptMode mode_{YesNoPromptMode::none};
    std::chrono::steady_clock::time_point prompt_started_at_{};
    std::uint32_t held_buttons_mask_{};
    std::uint32_t require_release_mask_{};
    std::array<compat::HostKey, kButtonCount> active_normal_keys_{};
    bool delete_hold_active_{};
    std::chrono::steady_clock::time_point delete_hold_started_at_{};
    bool select_hold_active_{};
    std::chrono::steady_clock::time_point select_hold_started_at_{};
    std::vector<GamepadSpecialAction> special_actions_;
};

}  // namespace openlegend::input
