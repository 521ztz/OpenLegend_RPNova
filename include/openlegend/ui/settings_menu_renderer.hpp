#pragma once

#include <string_view>

#include "openlegend/attributes.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/settings_menu.hpp"

namespace openlegend::ui {

class ModernUiRenderer;

namespace settings_strings {
inline constexpr std::u8string_view title = u8"設定";
inline constexpr std::u8string_view hint_ab = u8"左右／Ａ更改　Ｂ返回";
inline constexpr std::u8string_view hint_ba = u8"左右／Ｂ更改　Ａ返回";
inline constexpr std::u8string_view display_resolution_label = u8"畫面大小";
inline constexpr std::u8string_view wall_slide_label = u8"撞牆滑行";
inline constexpr std::u8string_view dpad_mode_label = u8"十字鍵";
inline constexpr std::u8string_view swap_ab_label = u8"Ａ／Ｂ對調";
inline constexpr std::u8string_view speed_multiplier_label = u8"L2 加速";
inline constexpr std::u8string_view value_on = u8"開";
inline constexpr std::u8string_view value_off = u8"關";
inline constexpr std::u8string_view dpad_legacy = u8"原版四方向";
inline constexpr std::u8string_view dpad_8way = u8"八方向";
inline constexpr std::u8string_view speed_2x = u8"2 倍";
inline constexpr std::u8string_view speed_3x = u8"3 倍";
inline constexpr std::u8string_view speed_4x = u8"4 倍";
inline constexpr std::u8string_view locked_suffix = u8"（由設定檔固定）";
inline constexpr std::u8string_view locked_display_suffix = u8"（由設定檔指定）";
inline constexpr std::u8string_view save_error_notice = u8"設定檔寫入失敗，本次設定仍生效";
inline constexpr std::u8string_view resolution_error_notice = u8"畫面大小切換失敗，已還原舊設定";
inline constexpr std::u8string_view version_prefix = u8"版本：";
inline constexpr std::u8string_view left_arrow = u8"＜ ";
inline constexpr std::u8string_view right_arrow = u8" ＞";
}  // namespace settings_strings

class SettingsMenuRenderer {
public:
    NODISCARD bool render(
        const SettingsMenuController& menu,
        std::string_view build_version_label,
        text::YesNoPromptStyle prompt_style,
        const compat::LegacyPalette& palette,
        ModernUiRenderer& ui_renderer,
        render::RgbaFramebuffer& framebuffer) const;
};

}  // namespace openlegend::ui
