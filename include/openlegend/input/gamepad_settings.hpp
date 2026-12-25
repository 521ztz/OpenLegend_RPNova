#pragma once

#include <cstdint>

#include "openlegend/attributes.hpp"
#include "openlegend/input/isometric_move_controller.hpp"

namespace openlegend::input {

inline constexpr std::uint8_t kMinSpeedMultiplier = 2U;
inline constexpr std::uint8_t kMaxSpeedMultiplier = 4U;
inline constexpr std::uint8_t kDefaultSpeedMultiplier = 3U;

struct GamepadSettings {
    bool wall_slide_enabled{true};
    DpadMode dpad_mode{DpadMode::legacy_4way};
    bool swap_ab{false};
    std::uint8_t speed_multiplier{kDefaultSpeedMultiplier};

    NODISCARD bool operator==(const GamepadSettings&) const = default;
};

struct GamepadSettingsLocks {
    bool wall_slide{};
    bool dpad_mode{};
    bool swap_ab{};
    bool speed_multiplier{};

    NODISCARD bool operator==(const GamepadSettingsLocks&) const = default;
};

}  // namespace openlegend::input
