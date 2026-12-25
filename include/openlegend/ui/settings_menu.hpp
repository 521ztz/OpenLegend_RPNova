#pragma once

#include <cstdint>

#include "openlegend/attributes.hpp"
#include "openlegend/input/gamepad_settings.hpp"
#include "openlegend/render/display_resolution_presets.hpp"

namespace openlegend::ui {

enum class SettingsMenuItem : std::uint8_t {
    display_resolution,
    wall_slide,
    dpad_mode,
    swap_ab,
    speed_multiplier,
    count,
};

enum class SettingsMenuCommand : std::uint8_t {
    none,
    changed,
    display_resolution_changed,
    locked_attempt,
    close,
};

class SettingsMenuController {
public:
    void open() noexcept;

    void set_values(const input::GamepadSettings& values) noexcept {
        values_ = values;
    }

    void set_locks(const input::GamepadSettingsLocks& locks) noexcept {
        locks_ = locks;
    }

    void set_display_resolution(const int width, const int height) noexcept {
        display_width_ = width;
        display_height_ = height;
    }

    void set_display_resolution_locked(const bool locked) noexcept {
        display_locked_ = locked;
    }

    void set_save_error(const bool failed) noexcept {
        save_error_ = failed;
    }

    void set_resolution_error(const bool failed) noexcept {
        resolution_error_ = failed;
    }

    NODISCARD const input::GamepadSettings& values() const noexcept {
        return values_;
    }

    NODISCARD const input::GamepadSettingsLocks& locks() const noexcept {
        return locks_;
    }

    NODISCARD int display_width() const noexcept {
        return display_width_;
    }

    NODISCARD int display_height() const noexcept {
        return display_height_;
    }

    NODISCARD bool display_resolution_locked() const noexcept {
        return display_locked_;
    }

    NODISCARD bool save_error() const noexcept {
        return save_error_;
    }

    NODISCARD bool resolution_error() const noexcept {
        return resolution_error_;
    }

    NODISCARD std::uint8_t selection() const noexcept {
        return selection_;
    }

    NODISCARD bool item_locked(SettingsMenuItem item) const noexcept;

    NODISCARD SettingsMenuCommand handle_key(std::uint8_t translated_key) noexcept;

private:
    input::GamepadSettings values_{};
    input::GamepadSettingsLocks locks_{};
    int display_width_{render::default_display_resolution_preset().width};
    int display_height_{render::default_display_resolution_preset().height};
    bool display_locked_{};
    std::uint8_t selection_{};
    bool save_error_{};
    bool resolution_error_{};
};

}  // namespace openlegend::ui
