#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "openlegend/attributes.hpp"

namespace openlegend::render {

struct DisplayResolutionPreset {
    int width{};
    int height{};
    std::u8string_view label;
};

// Single source of truth for selectable in-game display resolutions.
// Add or remove device presets here only.
inline constexpr std::array<DisplayResolutionPreset, 3U> kDisplayResolutionPresets{{
    {426, 320, u8"426×320 大畫面"},
    {640, 480, u8"640×480 廣視野"},
    {640, 360, u8"640×360 16:9 闊螢幕"},
}};

inline constexpr std::size_t kDefaultDisplayResolutionPresetIndex = 0U;

NODISCARD constexpr std::span<const DisplayResolutionPreset>
display_resolution_presets() noexcept {
    return kDisplayResolutionPresets;
}

NODISCARD constexpr const DisplayResolutionPreset&
default_display_resolution_preset() noexcept {
    return kDisplayResolutionPresets[kDefaultDisplayResolutionPresetIndex];
}

NODISCARD constexpr std::optional<std::size_t>
find_display_resolution_preset(const int width, const int height) noexcept {
    for (std::size_t index = 0U; index < kDisplayResolutionPresets.size(); ++index) {
        if (kDisplayResolutionPresets[index].width == width &&
            kDisplayResolutionPresets[index].height == height) {
            return index;
        }
    }
    return std::nullopt;
}

}  // namespace openlegend::render
