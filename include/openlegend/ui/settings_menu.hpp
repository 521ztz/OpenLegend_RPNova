#pragma once

#include <cstdint>

#include "openlegend/attributes.hpp"
#include "openlegend/input/gamepad_settings.hpp"

namespace openlegend::ui {

enum class SettingsMenuItem : std::uint8_t {
    wall_slide,
    dpad_mode,
    swap_ab,
    count,
};

enum class SettingsMenuCommand : std::uint8_t {
    none,
    changed,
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

    void set_save_error(const bool failed) noexcept {
        save_error_ = failed;
    }

    NODISCARD const input::GamepadSettings& values() const noexcept {
        return values_;
    }

    NODISCARD const input::GamepadSettingsLocks& locks() const noexcept {
        return locks_;
    }

    NODISCARD bool save_error() const noexcept {
        return save_error_;
    }

    NODISCARD std::uint8_t selection() const noexcept {
        return selection_;
    }

    NODISCARD bool item_locked(SettingsMenuItem item) const noexcept;

    NODISCARD SettingsMenuCommand handle_key(std::uint8_t translated_key) noexcept;

private:
    input::GamepadSettings values_{};
    input::GamepadSettingsLocks locks_{};
    std::uint8_t selection_{};
    bool save_error_{};
};

}  // namespace openlegend::ui
