#pragma once

#include <cstdint>
#include <string_view>

#include "openlegend/attributes.hpp"

namespace openlegend::input {

class SpeedBoostController {
public:
    static constexpr std::int16_t kAxisPressThreshold = 16384;    // ~50% of 32767
    static constexpr std::int16_t kAxisReleaseThreshold = 11468;  // ~35% of 32767

    void update_axis(std::int16_t raw_value) noexcept;

    void update_button(bool pressed) noexcept;

    void clear() noexcept;

    void resync_from_hardware(
        std::int16_t raw_axis_value, bool raw_button_pressed) noexcept;

    NODISCARD bool active() const noexcept { return axis_active_ || button_active_; }

    NODISCARD bool axis_active() const noexcept { return axis_active_; }

    NODISCARD bool button_active() const noexcept { return button_active_; }

    NODISCARD std::uint32_t effective_multiplier(
        bool allowed, std::uint8_t configured_multiplier) const noexcept;

    NODISCARD std::string_view active_source_name() const noexcept;

private:
    bool axis_active_{};
    bool button_active_{};
};

}  // namespace openlegend::input
