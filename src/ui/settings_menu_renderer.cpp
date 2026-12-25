#include "openlegend/ui/settings_menu_renderer.hpp"

#include <algorithm>
#include <array>
#include <string>

#include "openlegend/render/display_resolution_presets.hpp"
#include "openlegend/render/legacy_color.hpp"
#include "openlegend/render/reference_layout.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"

namespace openlegend::ui {
namespace {

namespace text_colors = render::legacy_color::text;

NODISCARD int measure_utf8_width(
    const std::u8string_view text,
    const render::rgba::FontMetrics metrics) noexcept {
    int width = 0;
    for (std::size_t index = 0U; index < text.size();) {
        const auto byte = static_cast<std::uint8_t>(text[index]);
        if (byte < 0x80U) {
            width += static_cast<int>(metrics.ascii_width);
            ++index;
        } else if ((byte & 0xE0U) == 0xC0U) {
            width += static_cast<int>(metrics.big5_width);
            index += 2U;
        } else if ((byte & 0xF0U) == 0xE0U) {
            width += static_cast<int>(metrics.big5_width);
            index += 3U;
        } else {
            width += static_cast<int>(metrics.big5_width);
            index += 4U;
        }
    }
    return width;
}

NODISCARD std::u8string sanitize_ascii_utf8(const std::string_view input) {
    std::u8string result;
    result.reserve(input.size());
    for (const char ch : input) {
        const auto value = static_cast<unsigned char>(ch);
        result.push_back(static_cast<char8_t>(value < 0x80U ? value : '?'));
    }
    return result;
}

NODISCARD std::u8string format_resolution_value(const int width, const int height) {
    if (const auto preset = render::find_display_resolution_preset(width, height);
        preset.has_value()) {
        return std::u8string{render::display_resolution_presets()[*preset].label};
    }
    std::u8string text = sanitize_ascii_utf8(std::to_string(width));
    text.append(u8"×");
    text.append(sanitize_ascii_utf8(std::to_string(height)));
    return text;
}

NODISCARD std::u8string_view item_label(const SettingsMenuItem item) noexcept {
    switch (item) {
    case SettingsMenuItem::display_resolution:
        return settings_strings::display_resolution_label;
    case SettingsMenuItem::wall_slide:
        return settings_strings::wall_slide_label;
    case SettingsMenuItem::dpad_mode:
        return settings_strings::dpad_mode_label;
    case SettingsMenuItem::swap_ab:
        return settings_strings::swap_ab_label;
    case SettingsMenuItem::speed_multiplier:
        return settings_strings::speed_multiplier_label;
    case SettingsMenuItem::count:
        return {};
    }
    return {};
}

NODISCARD std::u8string item_value_text(
    const SettingsMenuItem item,
    const SettingsMenuController& menu) {
    switch (item) {
    case SettingsMenuItem::display_resolution:
        return format_resolution_value(menu.display_width(), menu.display_height());
    case SettingsMenuItem::wall_slide:
        return std::u8string{
            menu.values().wall_slide_enabled
                ? settings_strings::value_on
                : settings_strings::value_off};
    case SettingsMenuItem::dpad_mode:
        return std::u8string{
            menu.values().dpad_mode == input::DpadMode::isometric_8way
                ? settings_strings::dpad_8way
                : settings_strings::dpad_legacy};
    case SettingsMenuItem::swap_ab:
        return std::u8string{
            menu.values().swap_ab
                ? settings_strings::value_on
                : settings_strings::value_off};
    case SettingsMenuItem::speed_multiplier:
        switch (menu.values().speed_multiplier) {
        case 2U: return std::u8string{settings_strings::speed_2x};
        case 4U: return std::u8string{settings_strings::speed_4x};
        case 3U:
        default: return std::u8string{settings_strings::speed_3x};
        }
    case SettingsMenuItem::count:
        return {};
    }
    return {};
}

NODISCARD render::rgba::FontSize fit_value_font(
    const std::u8string_view text,
    const int available_width,
    const ModernUiRenderer& ui_renderer,
    const render::RgbaFramebuffer& framebuffer) noexcept {
    constexpr std::array<std::uint16_t, 4U> kCandidates{12U, 10U, 9U, 8U};
    for (const auto candidate : kCandidates) {
        const render::rgba::FontSize size{candidate};
        if (measure_utf8_width(text, ui_renderer.font_metrics(framebuffer, size)) <=
            available_width) {
            return size;
        }
    }
    return render::rgba::FontSize{kCandidates.back()};
}

}  // namespace

bool SettingsMenuRenderer::render(
    const SettingsMenuController& menu,
    const std::string_view build_version_label,
    const text::YesNoPromptStyle prompt_style,
    const compat::LegacyPalette& palette,
    ModernUiRenderer& ui_renderer,
    render::RgbaFramebuffer& framebuffer) const {
    if (!ui_renderer.valid()) {
        return false;
    }

    const int fb_width = framebuffer.logical_width();
    const int fb_height = framebuffer.logical_height();
    const auto scale = [fb_width, fb_height](const int value) {
        return render::scale_legacy_reference_length(value, fb_width, fb_height);
    };

    const int box_width = std::min(fb_width - 2, scale(308));
    const int box_height = std::min(fb_height - 2, scale(186));
    const int box_x = (fb_width - box_width) / 2;
    const int box_y = (fb_height - box_height) / 2;

    // Dim the underlying view so title artwork and menus do not bleed through text.
    if (!framebuffer.blend_rectangle(
            0,
            0,
            static_cast<std::uint16_t>(fb_width),
            static_cast<std::uint16_t>(fb_height),
            compat::Rgba8{0U, 0U, 0U, 215U})) {
        return false;
    }

    if (!ui_renderer.draw_box(
            framebuffer,
            box_x,
            box_y,
            static_cast<std::uint16_t>(box_width),
            static_cast<std::uint16_t>(box_height),
            palette)) {
        return false;
    }

    const int pad_x = scale(12);
    const int title_y = box_y + scale(9);
    constexpr render::rgba::FontSize kTitleFont{13U};
    constexpr render::rgba::FontSize kHintFont{10U};
    constexpr render::rgba::FontSize kRowFont{12U};
    constexpr render::rgba::FontSize kNoticeFont{10U};
    constexpr render::rgba::FontSize kVersionFont{8U};

    if (!ui_renderer.draw_text_utf8(
            framebuffer,
            box_x + pad_x,
            title_y,
            settings_strings::title,
            text_colors::notice,
            palette,
            kTitleFont)) {
        return false;
    }

    const auto hint = prompt_style == text::YesNoPromptStyle::gamepad_ba
        ? settings_strings::hint_ba
        : settings_strings::hint_ab;
    const auto hint_metrics = ui_renderer.font_metrics(framebuffer, kHintFont);
    const int hint_width = measure_utf8_width(hint, hint_metrics);
    const int hint_x = std::max(box_x + pad_x, box_x + box_width - pad_x - hint_width);
    const int hint_y = title_y + scale(2);
    if (!ui_renderer.draw_text_utf8(
            framebuffer,
            hint_x,
            hint_y,
            hint,
            text_colors::normal,
            palette,
            kHintFont)) {
        return false;
    }

    const int cursor_x = box_x + pad_x;
    const int label_x = box_x + pad_x + scale(12);
    const int value_x = box_x + scale(92);
    const int value_available_width = std::max(1, box_x + box_width - pad_x - value_x);
    const int first_row_y = box_y + scale(31);
    const int row_step = scale(21);
    const auto row_metrics = ui_renderer.font_metrics(framebuffer, kRowFont);
    constexpr std::array<SettingsMenuItem, 5U> kItems{
        SettingsMenuItem::display_resolution,
        SettingsMenuItem::wall_slide,
        SettingsMenuItem::dpad_mode,
        SettingsMenuItem::swap_ab,
        SettingsMenuItem::speed_multiplier,
    };

    for (std::size_t index = 0U; index < kItems.size(); ++index) {
        const auto item = kItems[index];
        const bool selected = menu.selection() == static_cast<std::uint8_t>(index);
        const bool locked = menu.item_locked(item);
        const int row_y = first_row_y + static_cast<int>(index) * row_step;

        if (selected &&
            !ui_renderer.draw_text_utf8(
                framebuffer,
                cursor_x,
                row_y,
                u8">",
                locked ? text_colors::disabled : text_colors::selected,
                palette,
                kRowFont)) {
            return false;
        }

        const auto label_colors = locked
            ? text_colors::disabled
            : (selected ? text_colors::selected : text_colors::menu_normal);
        const auto value_colors = locked
            ? text_colors::disabled
            : (selected ? text_colors::selected : text_colors::notice);

        std::u8string value_text;
        const auto raw_value = item_value_text(item, menu);
        if (locked) {
            value_text.append(raw_value);
            value_text.append(
                item == SettingsMenuItem::display_resolution
                    ? settings_strings::locked_display_suffix
                    : settings_strings::locked_suffix);
        } else {
            value_text.append(settings_strings::left_arrow);
            value_text.append(raw_value);
            value_text.append(settings_strings::right_arrow);
        }

        const auto value_font = fit_value_font(
            value_text, value_available_width, ui_renderer, framebuffer);
        const auto value_metrics = ui_renderer.font_metrics(framebuffer, value_font);
        const int value_y = row_y +
            (static_cast<int>(row_metrics.line_height) -
             static_cast<int>(value_metrics.line_height)) / 2;

        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                row_y,
                item_label(item),
                label_colors,
                palette,
                kRowFont) ||
            !ui_renderer.draw_text_utf8(
                framebuffer,
                value_x,
                value_y,
                value_text,
                value_colors,
                palette,
                value_font)) {
            return false;
        }
    }

    if (menu.resolution_error() || menu.save_error()) {
        const auto notice = menu.resolution_error()
            ? settings_strings::resolution_error_notice
            : settings_strings::save_error_notice;
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                box_x + pad_x,
                box_y + scale(140),
                notice,
                text_colors::severe_injury,
                palette,
                kNoticeFont)) {
            return false;
        }
    }

    if (!build_version_label.empty()) {
        std::u8string footer{settings_strings::version_prefix};
        footer.append(sanitize_ascii_utf8(build_version_label));
        const int footer_y = box_y + box_height - scale(18);
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                box_x + pad_x,
                footer_y,
                footer,
                text_colors::normal,
                palette,
                kVersionFont)) {
            return false;
        }
    }

    return true;
}

}  // namespace openlegend::ui
