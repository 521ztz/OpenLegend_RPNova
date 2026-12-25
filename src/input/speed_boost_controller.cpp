#include "openlegend/input/speed_boost_controller.hpp"

#include <algorithm>

#include "openlegend/input/gamepad_settings.hpp"

namespace openlegend::input {

void SpeedBoostController::update_axis(const std::int16_t raw_value) noexcept {
    if (!axis_active_ && raw_value >= kAxisPressThreshold) {
        axis_active_ = true;
    } else if (axis_active_ && raw_value <= kAxisReleaseThreshold) {
        axis_active_ = false;
    }
}

void SpeedBoostController::update_button(const bool pressed) noexcept {
    button_active_ = pressed;
}

void SpeedBoostController::clear() noexcept {
    axis_active_ = false;
    button_active_ = false;
}

void SpeedBoostController::resync_from_hardware(
    const std::int16_t raw_axis_value,
    const bool raw_button_pressed) noexcept {
    clear();
    update_axis(raw_axis_value);
    update_button(raw_button_pressed);
}

std::uint32_t SpeedBoostController::effective_multiplier(
    const bool allowed,
    const std::uint8_t configured_multiplier) const noexcept {
    if (!allowed || !active()) {
        return 1U;
    }
    return static_cast<std::uint32_t>(std::clamp<std::uint8_t>(
        configured_multiplier, kMinSpeedMultiplier, kMaxSpeedMultiplier));
}

std::string_view SpeedBoostController::active_source_name() const noexcept {
    if (axis_active_ && button_active_) {
        return "axis+button";
    }
    if (axis_active_) {
        return "axis";
    }
    if (button_active_) {
        return "button";
    }
    return "none";
}

}  // namespace openlegend::input
