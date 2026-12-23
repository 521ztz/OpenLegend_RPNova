#pragma once

#include "openlegend/attributes.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/cheat_menu.hpp"

namespace openlegend::ui {

class ModernUiRenderer;

class CheatMenuRenderer {
public:
    NODISCARD bool render(
        const CheatMenuController& menu,
        text::YesNoPromptStyle prompt_style,
        const compat::LegacyPalette& palette,
        ModernUiRenderer& ui_renderer,
        render::RgbaFramebuffer& framebuffer) const;
};

}  // namespace openlegend::ui
