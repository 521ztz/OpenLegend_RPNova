#pragma once

#include "openlegend/attributes.hpp"
#include "openlegend/input/isometric_move_controller.hpp"

namespace openlegend::input {

struct GamepadSettings {
    bool wall_slide_enabled{true};
    DpadMode dpad_mode{DpadMode::legacy_4way};
    bool swap_ab{false};

    NODISCARD bool operator==(const GamepadSettings&) const = default;
};

struct GamepadSettingsLocks {
    bool wall_slide{};
    bool dpad_mode{};
    bool swap_ab{};

    NODISCARD bool operator==(const GamepadSettingsLocks&) const = default;
};

}  // namespace openlegend::input
