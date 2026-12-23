#pragma once

#include "openlegend/attributes.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "openlegend/render/display_resolution_presets.hpp"

namespace openlegend::app {

inline constexpr GameResolution kDefaultSelectableGameResolution{
    render::default_display_resolution_preset().width,
    render::default_display_resolution_preset().height};

struct DisplayResolutionResult {
    DisplayConfigurationStatus status{DisplayConfigurationStatus::ready};
    GameResolution resolution;
};

NODISCARD DisplayResolutionResult resolve_display_game_resolution(
    const DisplayConfigurationLoadResult& configuration,
    GameResolution fallback) noexcept;

NODISCARD DisplayResolutionResult resolve_selectable_display_resolution(
    const DisplayConfigurationLoadResult& configuration,
    bool* fell_back = nullptr) noexcept;

}  // namespace openlegend::app
