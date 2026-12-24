#include "openlegend/ui/cheat_menu_renderer.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/render/legacy_color.hpp"
#include "openlegend/render/reference_layout.hpp"
#include "openlegend/text/game_strings.hpp"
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

NODISCARD std::u8string to_utf8_decimal(const std::int64_t value) {
    const auto text = std::to_string(value);
    return std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size());
}

NODISCARD std::u8string format_item_id(const std::int16_t item_id) {
    std::u8string out = u8"#";
    if (item_id >= 0 && item_id < 10) {
        out.append(u8"00");
    } else if (item_id >= 10 && item_id < 100) {
        out.push_back(u8'0');
    }
    out.append(to_utf8_decimal(item_id));
    return out;
}

NODISCARD std::u8string_view attribute_label(const model::CheatAttribute attr) noexcept {
    using model::CheatAttribute;
    switch (attr) {
    case CheatAttribute::level: return u8"等級";
    case CheatAttribute::experience: return u8"經驗";
    case CheatAttribute::hp: return u8"生命";
    case CheatAttribute::maximum_hp: return u8"生命上限";
    case CheatAttribute::mp: return u8"內力";
    case CheatAttribute::maximum_mp: return u8"內力上限";
    case CheatAttribute::mp_type: return u8"內力性質";
    case CheatAttribute::attack: return u8"攻擊";
    case CheatAttribute::defence: return u8"防禦";
    case CheatAttribute::speed: return u8"輕功";
    case CheatAttribute::fist: return u8"拳掌";
    case CheatAttribute::sword: return u8"御劍";
    case CheatAttribute::knife: return u8"耍刀";
    case CheatAttribute::unusual: return u8"特殊兵器";
    case CheatAttribute::hidden_weapon: return u8"暗器";
    case CheatAttribute::medicine: return u8"醫療";
    case CheatAttribute::use_poison: return u8"用毒";
    case CheatAttribute::detoxification: return u8"解毒";
    case CheatAttribute::anti_poison: return u8"抗毒";
    case CheatAttribute::iq: return u8"資質";
    case CheatAttribute::morality: return u8"品德";
    case CheatAttribute::fame: return u8"聲望";
    case CheatAttribute::attack_twice: return u8"左右互搏";
    case CheatAttribute::count: return {};
    }
    return {};
}

NODISCARD std::u8string format_attribute_value(
    const model::CheatAttribute attr,
    const std::int64_t value) {
    if (attr == model::CheatAttribute::mp_type) {
        if (value == 0) return u8"陰(0)";
        if (value == 1) return u8"陽(1)";
        if (value == 2) return u8"調和(2)";
    }
    if (attr == model::CheatAttribute::attack_twice) {
        if (value == 0) return u8"無(0)";
        if (value == 1) return u8"有(1)";
    }
    return to_utf8_decimal(value);
}

NODISCARD render::rgba::FontSize fit_font(
    const std::u8string_view text,
    const int available_width,
    const ModernUiRenderer& ui_renderer,
    const render::RgbaFramebuffer& framebuffer,
    const std::uint16_t max_height) noexcept {
    constexpr std::array<std::uint16_t, 6U> kCandidates{12U, 10U, 9U, 8U, 7U, 6U};
    for (const auto candidate : kCandidates) {
        if (candidate > max_height) {
            continue;
        }
        const render::rgba::FontSize size{candidate};
        if (measure_utf8_width(text, ui_renderer.font_metrics(framebuffer, size)) <=
            available_width) {
            return size;
        }
    }
    return render::rgba::FontSize{6U};
}

}  // namespace

bool CheatMenuRenderer::render(
    const CheatMenuController& menu,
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

    const int box_width = std::min(fb_width - 2, scale(312));
    const int box_height = std::min(fb_height - 2, scale(194));
    const int box_x = (fb_width - box_width) / 2;
    const int box_y = (fb_height - box_height) / 2;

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

    const int pad_x = scale(8);
    const int inner_right = box_x + box_width - pad_x;
    const int inner_width = std::max(1, inner_right - (box_x + pad_x));
    const bool swapped = prompt_style == text::YesNoPromptStyle::gamepad_ba;

    // Header row: title + four tabs + active L1/R1 or Select hint.
    const int header_y = box_y + scale(6);
    const bool tab_focused = menu.focus() == CheatMenuFocus::tab;
    const bool sub_focused = menu.focus() == CheatMenuFocus::sub_bar;
    const bool content_focused = menu.focus() == CheatMenuFocus::content;
    const bool l1r1_tabs = menu.l1r1_controls_tabs();
    const bool l1r1_sub = menu.l1r1_controls_sub_bar();
    const compat::Rgba8 kLayerHighlight{220U, 190U, 90U, 42U};
    const compat::Rgba8 kRowHighlight{220U, 190U, 90U, 36U};

    constexpr render::rgba::FontSize kHeaderFont{10U};
    const auto title_metrics = ui_renderer.font_metrics(framebuffer, kHeaderFont);
    const int title_w = measure_utf8_width(u8"金手指", title_metrics);
    const int tab_cursor_x = box_x + pad_x + title_w + scale(5);
    const int tabs_x = tab_cursor_x + scale(7);
    if (tab_focused) {
        static_cast<void>(framebuffer.blend_rectangle(
            tab_cursor_x - scale(2),
            header_y - scale(1),
            static_cast<std::uint16_t>(std::max(1, inner_right - (tab_cursor_x - scale(2)))),
            static_cast<std::uint16_t>(scale(13)),
            kLayerHighlight));
    }
    if (!ui_renderer.draw_text_utf8(
            framebuffer,
            box_x + pad_x,
            header_y,
            u8"金手指",
            text_colors::notice,
            palette,
            kHeaderFont)) {
        return false;
    }
    if (tab_focused &&
        !ui_renderer.draw_text_utf8(
            framebuffer,
            tab_cursor_x,
            header_y,
            u8">",
            text_colors::selected,
            palette,
            render::rgba::FontSize{9U})) {
        return false;
    }

    const auto tab_color_for = [&](const CheatMenuTab tab) {
        if (menu.tab() == tab) {
            return tab_focused ? text_colors::selected : text_colors::notice;
        }
        return tab_focused ? text_colors::notice : text_colors::menu_normal;
    };
    const std::array<CheatMenuTab, 5U> tab_ids{{
        CheatMenuTab::attributes,
        CheatMenuTab::silver,
        CheatMenuTab::items,
        CheatMenuTab::magics,
        CheatMenuTab::assist,
    }};
    const std::array<std::u8string, 5U> tab_texts{{
        menu.tab() == CheatMenuTab::attributes ? u8"[人物屬性]" : u8" 人物屬性 ",
        menu.tab() == CheatMenuTab::silver ? u8"[銀兩]" : u8" 銀兩 ",
        menu.tab() == CheatMenuTab::items ? u8"[物品]" : u8" 物品 ",
        menu.tab() == CheatMenuTab::magics ? u8"[武功]" : u8" 武功 ",
        menu.tab() == CheatMenuTab::assist ? u8"[輔助]" : u8" 輔助 ",
    }};
    std::u8string all_tabs_joined;
    for (std::size_t i = 0U; i < tab_texts.size(); ++i) {
        all_tabs_joined.append(tab_texts[i]);
    }

    const std::u8string_view top_hint = l1r1_tabs ? u8"L1/R1 切大類" : u8"Select 退出";
    const auto top_hint_color = l1r1_tabs
        ? (tab_focused ? text_colors::selected : text_colors::notice)
        : text_colors::menu_normal;
    const render::rgba::FontSize kPreferredHintFont{8U};
    const int preferred_hint_w = measure_utf8_width(
        top_hint, ui_renderer.font_metrics(framebuffer, kPreferredHintFont));
    const int hint_min_font_w = measure_utf8_width(
        top_hint, ui_renderer.font_metrics(framebuffer, render::rgba::FontSize{6U}));
    const int tab_gap = scale(1);
    const int total_tab_gaps = tab_gap * static_cast<int>(tab_texts.size() - 1U);
    int hint_reserve = preferred_hint_w + scale(4);
    auto tab_font = fit_font(
        all_tabs_joined,
        std::max(1, inner_right - tabs_x - total_tab_gaps - hint_reserve),
        ui_renderer,
        framebuffer,
        9U);
    auto header_metrics = ui_renderer.font_metrics(framebuffer, tab_font);
    if (measure_utf8_width(all_tabs_joined, header_metrics) + total_tab_gaps + hint_reserve >
        inner_right - tabs_x) {
        hint_reserve = hint_min_font_w + scale(3);
        tab_font = fit_font(
            all_tabs_joined,
            std::max(1, inner_right - tabs_x - total_tab_gaps - hint_reserve),
            ui_renderer,
            framebuffer,
            9U);
        header_metrics = ui_renderer.font_metrics(framebuffer, tab_font);
    }
    int tx = tabs_x;
    for (std::size_t i = 0U; i < tab_texts.size(); ++i) {
        if (!ui_renderer.draw_text_utf8(
                framebuffer, tx, header_y + scale(1), tab_texts[i], tab_color_for(tab_ids[i]), palette, tab_font)) {
            return false;
        }
        tx += measure_utf8_width(tab_texts[i], header_metrics) + tab_gap;
    }

    const int hint_space = std::max(1, inner_right - tx - scale(2));
    const auto hint_font = fit_font(top_hint, hint_space, ui_renderer, framebuffer, 8U);
    const int hint_width = measure_utf8_width(top_hint, ui_renderer.font_metrics(framebuffer, hint_font));
    const int hint_x = std::max(tx + scale(1), inner_right - hint_width);
    const int hint_y = header_y + scale(1);
    if (!ui_renderer.draw_text_utf8(
            framebuffer, hint_x, hint_y, top_hint, top_hint_color, palette, hint_font)) {
        return false;
    }

    // Divider line under header.
    const int header_sep_y = box_y + scale(21);
    static_cast<void>(framebuffer.blend_rectangle(
        box_x + pad_x,
        header_sep_y,
        static_cast<std::uint16_t>(inner_width),
        1U,
        compat::Rgba8{180U, 180U, 150U, 120U}));

    // Body area.
    const int row_font_h = 9;
    const render::rgba::FontSize kRowFont{static_cast<std::uint16_t>(row_font_h)};
    const int row_step = scale(14);
    const int cursor_x = box_x + pad_x;
    const int label_x = cursor_x + scale(10);
    const int value_right_x = inner_right - scale(2);

    if (menu.tab() == CheatMenuTab::attributes) {
        // Party member top row (sub-bar layer).
        const int party_y = box_y + scale(25);
        const bool party_focused = sub_focused;
        if (party_focused) {
            static_cast<void>(framebuffer.blend_rectangle(
                box_x + pad_x,
                party_y - scale(1),
                static_cast<std::uint16_t>(inner_width),
                static_cast<std::uint16_t>(scale(13)),
                kLayerHighlight));
        }
        if (party_focused &&
            !ui_renderer.draw_text_utf8(
                framebuffer, cursor_x, party_y, u8">", text_colors::selected, palette, kRowFont)) {
            return false;
        }
        int sub_hint_reserved = 0;
        if (l1r1_sub) {
            const std::u8string_view sub_hint = u8"L1/R1 切隊員";
            const auto sub_font = render::rgba::FontSize{8U};
            const int sub_w = measure_utf8_width(
                sub_hint, ui_renderer.font_metrics(framebuffer, sub_font));
            const auto sub_color = menu.party_member_count() <= 1U
                ? text_colors::disabled
                : (party_focused ? text_colors::selected : text_colors::notice);
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer,
                std::max(label_x, inner_right - sub_w),
                party_y + scale(1),
                sub_hint,
                sub_color,
                palette,
                sub_font));
            sub_hint_reserved = sub_w + scale(6);
        }
        std::u8string party_line = u8"隊員:";
        for (std::size_t i = 0U; i < menu.party_members().size(); ++i) {
            party_line.push_back(u8' ');
            const bool active = i == menu.selected_member_index();
            if (active) {
                party_line.push_back(u8'[');
            }
            party_line.append(menu.party_members()[i].name);
            if (active) {
                party_line.push_back(u8']');
            }
        }
        const auto party_font = fit_font(
            party_line,
            std::max(1, inner_right - label_x - sub_hint_reserved),
            ui_renderer,
            framebuffer,
            9U);
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                party_y,
                party_line,
                party_focused ? text_colors::selected : text_colors::notice,
                palette,
                party_font)) {
            return false;
        }

        // Subtle separator below party row.
        const int party_sep_y = box_y + scale(39);
        static_cast<void>(framebuffer.blend_rectangle(
            box_x + pad_x,
            party_sep_y,
            static_cast<std::uint16_t>(inner_width),
            1U,
            compat::Rgba8{150U, 150U, 130U, 90U}));

        // Scrollable list (8 rows: full heal + 23 attributes).
        const int list_top_y = box_y + scale(43);
        const auto scroll = menu.attr_scroll();
        for (std::size_t vis = 0U; vis < CheatMenuController::kVisibleAttributeRows; ++vis) {
            const auto list_index = scroll + vis;
            if (list_index >= CheatMenuController::kAttributeRowCount) {
                break;
            }
            const bool selected = content_focused && menu.attr_cursor() == list_index;
            const int row_y = list_top_y + static_cast<int>(vis) * row_step;

            if (selected) {
                static_cast<void>(framebuffer.blend_rectangle(
                    box_x + pad_x,
                    row_y - scale(1),
                    static_cast<std::uint16_t>(inner_width),
                    static_cast<std::uint16_t>(scale(12)),
                    kRowHighlight));
            }
            if (selected &&
                !ui_renderer.draw_text_utf8(
                    framebuffer, cursor_x, row_y, u8">", text_colors::selected, palette, kRowFont)) {
                return false;
            }

            if (list_index == 0U) {
                const auto color = selected ? text_colors::selected : text_colors::notice;
                if (!ui_renderer.draw_text_utf8(
                        framebuffer, label_x, row_y, u8"全隊回滿", color, palette, kRowFont)) {
                    return false;
                }
                const std::u8string_view summary = u8"生命內力體力滿 內傷中毒清零";
                const int sum_max_w = std::max(1, value_right_x - (box_x + scale(78)));
                const auto sum_font = fit_font(summary, sum_max_w, ui_renderer, framebuffer, 8U);
                const int sum_w = measure_utf8_width(
                    summary, ui_renderer.font_metrics(framebuffer, sum_font));
                if (!ui_renderer.draw_text_utf8(
                        framebuffer,
                        std::max(box_x + scale(78), value_right_x - sum_w),
                        row_y + scale(1),
                        summary,
                        selected ? text_colors::selected : text_colors::menu_normal,
                        palette,
                        sum_font)) {
                    return false;
                }
                continue;
            }

            const auto attr = model::kCheatAttributes[list_index - 1U];
            const auto before = model::role_attribute_value(menu.original_role(), attr);
            const auto after = model::role_attribute_value(menu.draft_role(), attr);
            const auto bounds = model::cheat_attribute_bounds(
                attr, menu.new_game_plus(), menu.draft_role().maximum_hp, menu.draft_role().maximum_mp);
            const bool modified = after != before;
            const bool over_max = !modified && before > bounds.maximum;

            const auto label_color = selected ? text_colors::selected : text_colors::menu_normal;
            std::u8string label_text{attribute_label(attr)};
            if (!ui_renderer.draw_text_utf8(
                    framebuffer, label_x, row_y, label_text, label_color, palette, kRowFont)) {
                return false;
            }

            // Bounds tag in middle column.
            std::u8string range_text = u8"(";
            range_text.append(to_utf8_decimal(bounds.minimum));
            range_text.push_back(u8'-');
            range_text.append(to_utf8_decimal(bounds.maximum));
            range_text.push_back(u8')');
            const int range_x = box_x + scale(72);
            const render::rgba::FontSize kRangeFont{7U};
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer, range_x, row_y + scale(1), range_text, text_colors::disabled, palette, kRangeFont));

            // Value text right-aligned: "before" or "before -> after" or "before(超過上限)"
            std::u8string value_text = format_attribute_value(attr, before);
            if (modified) {
                value_text.append(u8" -> ");
                value_text.append(format_attribute_value(attr, after));
            } else if (over_max) {
                value_text.append(u8"(超上限)");
            }
            const auto val_color = modified
                ? text_colors::selected
                : (over_max ? text_colors::moderate_injury
                            : (selected ? text_colors::selected : text_colors::notice));
            const int val_space = std::max(1, value_right_x - (box_x + scale(142)));
            const auto val_font = fit_font(value_text, val_space, ui_renderer, framebuffer, 9U);
            const int val_w = measure_utf8_width(
                value_text, ui_renderer.font_metrics(framebuffer, val_font));
            if (!ui_renderer.draw_text_utf8(
                    framebuffer,
                    std::max(box_x + scale(142), value_right_x - val_w),
                    row_y,
                    value_text,
                    val_color,
                    palette,
                    val_font)) {
                return false;
            }
        }

        // Scroll indicator right above footer.
        std::u8string mode_text = menu.new_game_plus() ? u8"多周目" : u8"原版存檔";
        mode_text.append(u8"  ");
        if (content_focused) {
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(menu.attr_cursor() + 1U)));
            mode_text.push_back(u8'/');
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(CheatMenuController::kAttributeRowCount)));
        } else {
            mode_text.append(u8"共");
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(CheatMenuController::kAttributeRowCount)));
            mode_text.append(u8"項");
        }
        if (scroll > 0U) {
            mode_text.append(u8" ↑");
        }
        if (scroll + CheatMenuController::kVisibleAttributeRows < CheatMenuController::kAttributeRowCount) {
            mode_text.append(u8" ↓");
        }
        const render::rgba::FontSize kSmallFont{7U};
        const int mode_w = measure_utf8_width(
            mode_text, ui_renderer.font_metrics(framebuffer, kSmallFont));
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer,
            std::max(box_x + pad_x, inner_right - mode_w),
            box_y + scale(156),
            mode_text,
            text_colors::menu_normal,
            palette,
            kSmallFont));
    } else if (menu.tab() == CheatMenuTab::items) {
        // Category selector row at top of items tab (sub-bar layer).
        const int cat_y = box_y + scale(25);
        const bool cat_focused = sub_focused;
        if (cat_focused) {
            static_cast<void>(framebuffer.blend_rectangle(
                box_x + pad_x,
                cat_y - scale(1),
                static_cast<std::uint16_t>(inner_width),
                static_cast<std::uint16_t>(scale(13)),
                kLayerHighlight));
        }
        if (cat_focused &&
            !ui_renderer.draw_text_utf8(
                framebuffer, cursor_x, cat_y, u8">", text_colors::selected, palette, kRowFont)) {
            return false;
        }
        int sub_hint_reserved = 0;
        if (l1r1_sub) {
            const std::u8string_view sub_hint = u8"L1/R1 切類別";
            const auto sub_font = render::rgba::FontSize{8U};
            const int sub_w = measure_utf8_width(
                sub_hint, ui_renderer.font_metrics(framebuffer, sub_font));
            const auto sub_color = cat_focused ? text_colors::selected : text_colors::notice;
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer,
                std::max(label_x, inner_right - sub_w),
                cat_y + scale(1),
                sub_hint,
                sub_color,
                palette,
                sub_font));
            sub_hint_reserved = sub_w + scale(6);
        }
        std::u8string full_cat_line;
        for (std::size_t i = 0U; i < text::game_strings::item_category_labels.size(); ++i) {
            if (i > 0U) {
                full_cat_line.push_back(u8' ');
            }
            const bool active = static_cast<std::size_t>(menu.item_category()) == i;
            if (active) {
                full_cat_line.push_back(u8'[');
            }
            full_cat_line.append(text::game_strings::item_category_labels[i]);
            if (active) {
                full_cat_line.push_back(u8']');
            }
        }
        const int cat_avail_w = std::max(1, inner_right - label_x - sub_hint_reserved);
        const auto cat_font = fit_font(full_cat_line, cat_avail_w, ui_renderer, framebuffer, 9U);
        const auto cat_metrics = ui_renderer.font_metrics(framebuffer, cat_font);
        int cx = label_x;
        for (std::size_t i = 0U; i < text::game_strings::item_category_labels.size(); ++i) {
            const bool active = static_cast<std::size_t>(menu.item_category()) == i;
            std::u8string segment;
            if (active) {
                segment.push_back(u8'[');
            }
            segment.append(text::game_strings::item_category_labels[i]);
            if (active) {
                segment.push_back(u8']');
            }
            const auto seg_color = active
                ? (cat_focused ? text_colors::selected : text_colors::notice)
                : (cat_focused ? text_colors::notice : text_colors::menu_normal);
            if (!ui_renderer.draw_text_utf8(
                    framebuffer, cx, cat_y, segment, seg_color, palette, cat_font)) {
                return false;
            }
            cx += measure_utf8_width(segment, cat_metrics) + static_cast<int>(cat_metrics.ascii_width);
        }

        // Subtle separator below category row.
        const int cat_sep_y = box_y + scale(39);
        static_cast<void>(framebuffer.blend_rectangle(
            box_x + pad_x,
            cat_sep_y,
            static_cast<std::uint16_t>(inner_width),
            1U,
            compat::Rgba8{150U, 150U, 130U, 90U}));

        // Paged item list (8 rows per page).
        const int list_top_y = box_y + scale(43);
        const auto filtered_count = menu.filtered_item_count();
        if (filtered_count == 0U) {
            const std::u8string_view empty_text = u8"此分類沒有可用物品";
            const auto empty_font = fit_font(empty_text, inner_width, ui_renderer, framebuffer, 9U);
            const int empty_w = measure_utf8_width(
                empty_text, ui_renderer.font_metrics(framebuffer, empty_font));
            if (!ui_renderer.draw_text_utf8(
                    framebuffer,
                    box_x + (box_width - empty_w) / 2,
                    list_top_y + scale(44),
                    empty_text,
                    text_colors::menu_normal,
                    palette,
                    empty_font)) {
                return false;
            }
        } else {
            const auto page = menu.item_current_page();
            const auto page_start = page * CheatMenuController::kItemsPerPage;
            const int name_x = box_x + scale(44);
            const int name_max_w = std::max(1, scale(112));
            const int tag_x = box_x + scale(158);
            const int qty_left_min = box_x + scale(198);

            for (std::size_t vis = 0U; vis < CheatMenuController::kItemsPerPage; ++vis) {
                const auto idx = page_start + vis;
                if (idx >= filtered_count) {
                    break;
                }
                const auto* entry = menu.filtered_item_at(idx);
                if (entry == nullptr) {
                    continue;
                }
                const bool selected = content_focused && menu.item_index() == idx;
                const int row_y = list_top_y + static_cast<int>(vis) * row_step;

                if (selected) {
                    static_cast<void>(framebuffer.blend_rectangle(
                        box_x + pad_x,
                        row_y - scale(1),
                        static_cast<std::uint16_t>(inner_width),
                        static_cast<std::uint16_t>(scale(12)),
                        kRowHighlight));
                }
                if (selected &&
                    !ui_renderer.draw_text_utf8(
                        framebuffer, cursor_x, row_y, u8">", text_colors::selected, palette, kRowFont)) {
                    return false;
                }

                // Item ID (#000..#199).
                const auto id_text = format_item_id(entry->item_id);
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer,
                    label_x,
                    row_y + scale(1),
                    id_text,
                    selected ? text_colors::selected : text_colors::disabled,
                    palette,
                    render::rgba::FontSize{8U}));

                // Item name.
                const auto name_font = fit_font(entry->name, name_max_w, ui_renderer, framebuffer, 9U);
                if (!ui_renderer.draw_text_utf8(
                        framebuffer,
                        name_x,
                        row_y,
                        entry->name,
                        selected ? text_colors::selected : text_colors::notice,
                        palette,
                        name_font)) {
                    return false;
                }

                // Status / warning compact tag.
                std::u8string_view tag;
                if (entry->equipped) {
                    tag = u8"[裝備]";
                } else if (entry->practicing) {
                    tag = u8"[修煉]";
                } else if (entry->in_use) {
                    tag = u8"[使用]";
                } else if (entry->category == model::CheatItemCategory::heavenly_book) {
                    tag = u8"[天書]";
                } else if (entry->category == model::CheatItemCategory::other) {
                    tag = u8"[劇情]";
                }
                if (!tag.empty()) {
                    static_cast<void>(ui_renderer.draw_text_utf8(
                        framebuffer,
                        tag_x,
                        row_y + scale(1),
                        tag,
                        text_colors::moderate_injury,
                        palette,
                        render::rgba::FontSize{8U}));
                }

                // Quantity right-aligned.
                std::u8string qty_text = u8"數量:";
                qty_text.append(to_utf8_decimal(entry->quantity));
                const bool over_max = entry->quantity > model::kCheatItemMax;
                if (over_max) {
                    qty_text.append(u8"(超上限)");
                }
                const auto qty_color = over_max
                    ? text_colors::moderate_injury
                    : (selected ? text_colors::selected
                                : (entry->quantity > 0 ? text_colors::notice
                                                       : text_colors::menu_normal));
                const int qty_space = std::max(1, value_right_x - qty_left_min);
                const auto qty_font = fit_font(qty_text, qty_space, ui_renderer, framebuffer, 9U);
                const int qty_w = measure_utf8_width(
                    qty_text, ui_renderer.font_metrics(framebuffer, qty_font));
                if (!ui_renderer.draw_text_utf8(
                        framebuffer,
                        std::max(qty_left_min, value_right_x - qty_w),
                        row_y,
                        qty_text,
                        qty_color,
                        palette,
                        qty_font)) {
                    return false;
                }
            }
        }

        // Page indicator row right above footer.
        const render::rgba::FontSize kSmallFont{7U};
        const auto cat_idx = static_cast<std::size_t>(menu.item_category());
        std::u8string cat_summary = u8"分類：";
        if (cat_idx < text::game_strings::item_category_labels.size()) {
            cat_summary.append(text::game_strings::item_category_labels[cat_idx]);
        }
        cat_summary.append(u8" (");
        cat_summary.append(to_utf8_decimal(static_cast<std::int64_t>(filtered_count)));
        cat_summary.append(u8"項)");
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer,
            box_x + pad_x,
            box_y + scale(156),
            cat_summary,
            text_colors::menu_normal,
            palette,
            kSmallFont));

        const auto total_pages = menu.item_page_count();
        std::u8string page_text = u8"第 ";
        page_text.append(to_utf8_decimal(total_pages == 0U ? 0 : static_cast<std::int64_t>(menu.item_current_page() + 1U)));
        page_text.push_back(u8'/');
        page_text.append(to_utf8_decimal(static_cast<std::int64_t>(total_pages)));
        page_text.append(u8" 頁");
        if (total_pages > 1U) {
            page_text.append(u8"  左右翻頁");
        }
        const int page_w = measure_utf8_width(
            page_text, ui_renderer.font_metrics(framebuffer, kSmallFont));
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer,
            std::max(box_x + pad_x, inner_right - page_w),
            box_y + scale(156),
            page_text,
            text_colors::menu_normal,
            palette,
            kSmallFont));
    } else if (menu.tab() == CheatMenuTab::magics) {
        // Party member top row (sub-bar layer).
        const int party_y = box_y + scale(25);
        const bool party_focused = sub_focused;
        if (party_focused) {
            static_cast<void>(framebuffer.blend_rectangle(
                box_x + pad_x,
                party_y - scale(1),
                static_cast<std::uint16_t>(inner_width),
                static_cast<std::uint16_t>(scale(13)),
                kLayerHighlight));
        }
        if (party_focused &&
            !ui_renderer.draw_text_utf8(
                framebuffer, cursor_x, party_y, u8">", text_colors::selected, palette, kRowFont)) {
            return false;
        }
        int sub_hint_reserved = 0;
        if (l1r1_sub) {
            const std::u8string_view sub_hint = u8"L1/R1 切隊員";
            const auto sub_font = render::rgba::FontSize{8U};
            const int sub_w = measure_utf8_width(
                sub_hint, ui_renderer.font_metrics(framebuffer, sub_font));
            const auto sub_color = menu.party_member_count() <= 1U
                ? text_colors::disabled
                : (party_focused ? text_colors::selected : text_colors::notice);
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer,
                std::max(label_x, inner_right - sub_w),
                party_y + scale(1),
                sub_hint,
                sub_color,
                palette,
                sub_font));
            sub_hint_reserved = sub_w + scale(6);
        }
        std::u8string party_line = u8"隊員:";
        for (std::size_t i = 0U; i < menu.party_members().size(); ++i) {
            party_line.push_back(u8' ');
            const bool active = i == menu.selected_member_index();
            if (active) {
                party_line.push_back(u8'[');
            }
            party_line.append(menu.party_members()[i].name);
            if (active) {
                party_line.push_back(u8']');
            }
        }
        const auto party_font = fit_font(
            party_line,
            std::max(1, inner_right - label_x - sub_hint_reserved),
            ui_renderer,
            framebuffer,
            9U);
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                party_y,
                party_line,
                party_focused ? text_colors::selected : text_colors::notice,
                palette,
                party_font)) {
            return false;
        }

        const int party_sep_y = box_y + scale(39);
        static_cast<void>(framebuffer.blend_rectangle(
            box_x + pad_x,
            party_sep_y,
            static_cast<std::uint16_t>(inner_width),
            1U,
            compat::Rgba8{150U, 150U, 130U, 90U}));

        // Scrollable list (8 rows: fill practice + upgrade all 10 + 10 magic slots).
        const int list_top_y = box_y + scale(43);
        const auto scroll = menu.magic_scroll();
        const auto max_level = model::cheat_magic_level_max(menu.new_game_plus());
        const auto& role = menu.original_role();
        for (std::size_t vis = 0U; vis < CheatMenuController::kVisibleMagicRows; ++vis) {
            const auto list_index = scroll + vis;
            if (list_index >= CheatMenuController::kMagicRowCount) {
                break;
            }
            const bool selected = content_focused && menu.magic_cursor() == list_index;
            const int row_y = list_top_y + static_cast<int>(vis) * row_step;

            if (selected) {
                static_cast<void>(framebuffer.blend_rectangle(
                    box_x + pad_x,
                    row_y - scale(1),
                    static_cast<std::uint16_t>(inner_width),
                    static_cast<std::uint16_t>(scale(12)),
                    kRowHighlight));
            }
            if (selected &&
                !ui_renderer.draw_text_utf8(
                    framebuffer, cursor_x, row_y, u8">", text_colors::selected, palette, kRowFont)) {
                return false;
            }

            if (list_index == 0U) {
                const auto& pstatus = menu.practice_status();
                const auto color = selected ? text_colors::selected : text_colors::notice;
                if (!ui_renderer.draw_text_utf8(
                        framebuffer, label_x, row_y, u8"補滿修煉經驗", color, palette, kRowFont)) {
                    return false;
                }
                std::u8string summary;
                auto sum_color = selected ? text_colors::selected : text_colors::menu_normal;
                if (pstatus.ready) {
                    summary = pstatus.manual_name;
                    summary.push_back(u8' ');
                    summary.append(to_utf8_decimal(pstatus.current_experience));
                    summary.push_back(u8'/');
                    summary.append(to_utf8_decimal(pstatus.required_experience));
                } else {
                    summary = pstatus.reason;
                    sum_color = text_colors::disabled;
                }
                const int sum_min_x = box_x + scale(92);
                const int sum_max_w = std::max(1, value_right_x - sum_min_x);
                const auto sum_font = fit_font(summary, sum_max_w, ui_renderer, framebuffer, 8U);
                const int sum_w = measure_utf8_width(
                    summary, ui_renderer.font_metrics(framebuffer, sum_font));
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer,
                    std::max(sum_min_x, value_right_x - sum_w),
                    row_y + scale(1),
                    summary,
                    sum_color,
                    palette,
                    sum_font));
                continue;
            }

            if (list_index == 1U) {
                const auto color = selected ? text_colors::selected : text_colors::notice;
                if (!ui_renderer.draw_text_utf8(
                        framebuffer, label_x, row_y, u8"全部升至 10 級", color, palette, kRowFont)) {
                    return false;
                }
                const std::u8string_view summary = u8"未滿10級者升至10級";
                const int sum_min_x = box_x + scale(104);
                const int sum_max_w = std::max(1, value_right_x - sum_min_x);
                const auto sum_font = fit_font(summary, sum_max_w, ui_renderer, framebuffer, 8U);
                const int sum_w = measure_utf8_width(
                    summary, ui_renderer.font_metrics(framebuffer, sum_font));
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer,
                    std::max(sum_min_x, value_right_x - sum_w),
                    row_y + scale(1),
                    summary,
                    selected ? text_colors::selected : text_colors::menu_normal,
                    palette,
                    sum_font));
                continue;
            }

            const auto slot = list_index - 2U;
            std::u8string slot_label = slot + 1U < 10U ? u8"0" : u8"";
            slot_label.append(to_utf8_decimal(static_cast<std::int64_t>(slot + 1U)));
            slot_label.push_back(u8'.');
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                row_y + scale(1),
                slot_label,
                selected ? text_colors::selected : text_colors::disabled,
                palette,
                render::rgba::FontSize{8U}));

            const auto magic_id = role.magic_ids[slot].value;
            const int name_x = box_x + scale(38);
            if (magic_id <= 0) {
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer,
                    name_x,
                    row_y,
                    u8"（空位）",
                    selected ? text_colors::selected : text_colors::disabled,
                    palette,
                    kRowFont));
            } else {
                const auto mname = menu.magic_name_for_id(magic_id);
                const auto name_font = fit_font(
                    mname, std::max(1, scale(140)), ui_renderer, framebuffer, 9U);
                if (!ui_renderer.draw_text_utf8(
                        framebuffer,
                        name_x,
                        row_y,
                        mname,
                        selected ? text_colors::selected : text_colors::notice,
                        palette,
                        name_font)) {
                    return false;
                }
                const auto prof = role.magic_levels[slot];
                const auto level = model::cheat_magic_level_from_proficiency(prof);
                const bool over_cap = level > max_level;
                std::u8string lv_text = u8"第";
                lv_text.append(to_utf8_decimal(level));
                lv_text.append(u8"級");
                if (over_cap) {
                    lv_text.append(u8"(超上限)");
                }
                const auto lv_color = over_cap
                    ? text_colors::moderate_injury
                    : (selected ? text_colors::selected : text_colors::notice);
                const int lv_min_x = box_x + scale(182);
                const auto lv_font = fit_font(
                    lv_text, std::max(1, value_right_x - lv_min_x), ui_renderer, framebuffer, 9U);
                const int lv_w = measure_utf8_width(
                    lv_text, ui_renderer.font_metrics(framebuffer, lv_font));
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer,
                    std::max(lv_min_x, value_right_x - lv_w),
                    row_y,
                    lv_text,
                    lv_color,
                    palette,
                    lv_font));
            }
        }

        const render::rgba::FontSize kSmallFont{7U};
        std::u8string slot_summary = u8"已學 ";
        slot_summary.append(to_utf8_decimal(static_cast<std::int64_t>(menu.role_learned_magic_count())));
        slot_summary.append(u8"/10 格");
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer, box_x + pad_x, box_y + scale(156), slot_summary, text_colors::menu_normal, palette, kSmallFont));

        std::u8string mode_text = menu.new_game_plus() ? u8"多周目上限100級  " : u8"原版上限10級  ";
        if (content_focused) {
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(menu.magic_cursor() + 1U)));
            mode_text.push_back(u8'/');
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(CheatMenuController::kMagicRowCount)));
        } else {
            mode_text.append(u8"共");
            mode_text.append(to_utf8_decimal(static_cast<std::int64_t>(CheatMenuController::kMagicRowCount)));
            mode_text.append(u8"項");
        }
        if (scroll > 0U) {
            mode_text.append(u8" ↑");
        }
        if (scroll + CheatMenuController::kVisibleMagicRows < CheatMenuController::kMagicRowCount) {
            mode_text.append(u8" ↓");
        }
        const int mode_w = measure_utf8_width(
            mode_text, ui_renderer.font_metrics(framebuffer, kSmallFont));
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer,
            std::max(box_x + pad_x, inner_right - mode_w),
            box_y + scale(156),
            mode_text,
            text_colors::menu_normal,
            palette,
            kSmallFont));
    } else if (menu.tab() == CheatMenuTab::assist) {
        // Battle assist tab (2-layer: tab -> content).
        const auto& assist = menu.battle_assist();
        const std::array<std::u8string_view, CheatMenuController::kAssistRowCount> labels{{
            u8"無敵",
            u8"鎖內力",
            u8"鎖體力",
            u8"一擊必殺",
            u8"戰後經驗",
        }};
        const std::array<bool, 4U> bool_vals{{
            assist.invincible,
            assist.lock_mp,
            assist.lock_physical_power,
            assist.one_hit_kill,
        }};

        const int list_top_y = box_y + scale(34);
        const int assist_step = scale(20);
        for (std::size_t i = 0U; i < labels.size(); ++i) {
            const bool selected = content_focused && menu.assist_cursor() == i;
            const int row_y = list_top_y + static_cast<int>(i) * assist_step;
            if (selected) {
                static_cast<void>(framebuffer.blend_rectangle(
                    box_x + pad_x,
                    row_y - scale(2),
                    static_cast<std::uint16_t>(inner_width),
                    static_cast<std::uint16_t>(scale(14)),
                    kRowHighlight));
            }
            if (selected &&
                !ui_renderer.draw_text_utf8(
                    framebuffer, cursor_x, row_y, u8">", text_colors::selected, palette, kRowFont)) {
                return false;
            }
            if (!ui_renderer.draw_text_utf8(
                    framebuffer,
                    label_x,
                    row_y,
                    labels[i],
                    selected ? text_colors::selected : text_colors::menu_normal,
                    palette,
                    render::rgba::FontSize{10U})) {
                return false;
            }

            std::u8string val_text;
            bool enabled = false;
            if (i < 4U) {
                enabled = bool_vals[i];
                val_text = enabled ? u8"開" : u8"關";
            } else {
                const auto mult = assist.normalized_exp_multiplier();
                enabled = mult > 1;
                val_text = to_utf8_decimal(mult) + u8" 倍";
            }
            const auto val_color = selected
                ? text_colors::selected
                : (enabled ? text_colors::notice : text_colors::disabled);
            const auto val_font = render::rgba::FontSize{10U};
            const int val_w = measure_utf8_width(
                val_text, ui_renderer.font_metrics(framebuffer, val_font));
            if (!ui_renderer.draw_text_utf8(
                    framebuffer,
                    std::max(box_x + scale(140), value_right_x - val_w),
                    row_y,
                    val_text,
                    val_color,
                    palette,
                    val_font)) {
                return false;
            }
        }

        // Key hint or status notice above footer separator (hide content-layer hint while tab bar has focus).
        const bool show_assist_hint = !menu.status_notice().empty() || content_focused;
        if (show_assist_hint) {
            const std::u8string_view assist_hint = !menu.status_notice().empty()
                ? std::u8string_view{menu.status_notice()}
                : (swapped
                       ? std::u8string_view{u8"右開左關／左右調整  B切換  A回大類  L1/R1切大類"}
                       : std::u8string_view{u8"右開左關／左右調整  A切換  B回大類  L1/R1切大類"});
            const auto assist_hint_color = !menu.status_notice().empty()
                ? (menu.status_is_error() ? text_colors::severe_injury : text_colors::selected)
                : text_colors::menu_normal;
            const auto ah_font = fit_font(assist_hint, inner_width, ui_renderer, framebuffer, 8U);
            if (!ui_renderer.draw_text_utf8(
                    framebuffer,
                    box_x + pad_x,
                    box_y + scale(148),
                    assist_hint,
                    assist_hint_color,
                    palette,
                    ah_font)) {
                return false;
            }
        }
    } else {
        // Silver tab.
        const int top_y = box_y + scale(32);
        std::u8string current_line = u8"目前銀兩（物品174）：";
        current_line.append(to_utf8_decimal(menu.original_silver()));
        if (menu.original_silver() > model::kCheatSilverMax) {
            current_line.append(u8"（超過30000上限）");
        }
        const auto cur_font = fit_font(current_line, inner_width, ui_renderer, framebuffer, 10U);
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                box_x + pad_x,
                top_y,
                current_line,
                menu.original_silver() > model::kCheatSilverMax
                    ? text_colors::moderate_injury
                    : text_colors::notice,
                palette,
                cur_font)) {
            return false;
        }

        // Row 0: adjust silver.
        const int row0_y = box_y + scale(62);
        const bool sel0 = content_focused && menu.silver_cursor() == 0U;
        if (sel0) {
            static_cast<void>(framebuffer.blend_rectangle(
                box_x + pad_x,
                row0_y - scale(1),
                static_cast<std::uint16_t>(inner_width),
                static_cast<std::uint16_t>(scale(13)),
                kRowHighlight));
        }
        if (sel0 &&
            !ui_renderer.draw_text_utf8(
                framebuffer, cursor_x, row0_y, u8">", text_colors::selected, palette, kRowFont)) {
            return false;
        }
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                row0_y,
                u8"調整銀兩 (0-30000)",
                sel0 ? text_colors::selected : text_colors::menu_normal,
                palette,
                kRowFont)) {
            return false;
        }
        std::u8string silver_val = to_utf8_decimal(menu.original_silver());
        if (menu.has_silver_changes()) {
            silver_val.append(u8" -> ");
            silver_val.append(to_utf8_decimal(menu.draft_silver()));
        }
        const auto sv_font = fit_font(
            silver_val, std::max(1, value_right_x - (box_x + scale(150))), ui_renderer, framebuffer, 10U);
        const int sv_w = measure_utf8_width(
            silver_val, ui_renderer.font_metrics(framebuffer, sv_font));
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                std::max(box_x + scale(150), value_right_x - sv_w),
                row0_y,
                silver_val,
                menu.has_silver_changes()
                    ? text_colors::selected
                    : (sel0 ? text_colors::selected : text_colors::notice),
                palette,
                sv_font)) {
            return false;
        }

        // Row 1: fill silver to 30000.
        const int row1_y = box_y + scale(88);
        const bool sel1 = content_focused && menu.silver_cursor() == 1U;
        if (sel1) {
            static_cast<void>(framebuffer.blend_rectangle(
                box_x + pad_x,
                row1_y - scale(1),
                static_cast<std::uint16_t>(inner_width),
                static_cast<std::uint16_t>(scale(13)),
                kRowHighlight));
        }
        if (sel1 &&
            !ui_renderer.draw_text_utf8(
                framebuffer, cursor_x, row1_y, u8">", text_colors::selected, palette, kRowFont)) {
            return false;
        }
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                label_x,
                row1_y,
                u8"一鍵補滿至 30000",
                sel1 ? text_colors::selected : text_colors::menu_normal,
                palette,
                kRowFont)) {
            return false;
        }
        std::u8string fill_preview = menu.original_silver() >= model::kCheatSilverMax
            ? u8"已達30000以上(不減少)"
            : (to_utf8_decimal(menu.original_silver()) + u8" -> 30000");
        const auto fp_font = fit_font(
            fill_preview, std::max(1, value_right_x - (box_x + scale(150))), ui_renderer, framebuffer, 9U);
        const int fp_w = measure_utf8_width(
            fill_preview, ui_renderer.font_metrics(framebuffer, fp_font));
        if (!ui_renderer.draw_text_utf8(
                framebuffer,
                std::max(box_x + scale(150), value_right_x - fp_w),
                row1_y,
                fill_preview,
                sel1 ? text_colors::selected : text_colors::menu_normal,
                palette,
                fp_font)) {
            return false;
        }
    }

    // Footer separator + 2 compact lines.
    const int footer_sep_y = box_y + scale(165);
    static_cast<void>(framebuffer.blend_rectangle(
        box_x + pad_x,
        footer_sep_y,
        static_cast<std::uint16_t>(inner_width),
        1U,
        compat::Rgba8{180U, 180U, 150U, 120U}));

    std::u8string line1;
    auto line1_color = text_colors::menu_normal;
    if (menu.tab() == CheatMenuTab::assist && !tab_focused) {
        switch (menu.assist_cursor()) {
        case 0U: line1 = u8"無敵：全隊生命補滿、清除內傷中毒，戰鬥中保持"; break;
        case 1U: line1 = u8"鎖內力：全隊內力補滿，戰鬥中保持"; break;
        case 2U: line1 = u8"鎖體力：全隊體力補滿，戰鬥中保持"; break;
        case 3U: line1 = u8"一擊必殺：我方武功、暗器或用毒命中即擊倒敵人"; break;
        case 4U: line1 = u8"戰後經驗：我方戰後所得經驗倍數"; break;
        default: break;
        }
        line1_color = text_colors::notice;
    } else if (!menu.status_notice().empty()) {
        line1 = menu.status_notice();
        line1_color = menu.status_is_error()
            ? text_colors::severe_injury
            : text_colors::selected;
    } else if (tab_focused) {
        line1 = swapped ? u8"L1/R1切大類  下/B進入  A退出  Select直接退出"
                        : u8"L1/R1切大類  下/A進入  B退出  Select直接退出";
    } else if (sub_focused) {
        if (menu.tab() == CheatMenuTab::items) {
            line1 = swapped ? u8"L1/R1切類別  下/B進入  上/A回大類  Select退出"
                            : u8"L1/R1切類別  下/A進入  上/B回大類  Select退出";
        } else {
            line1 = swapped ? u8"L1/R1切隊員  下/B進入  上/A回大類  Select退出"
                            : u8"L1/R1切隊員  下/A進入  上/B回大類  Select退出";
        }
    } else if (menu.tab() == CheatMenuTab::attributes && menu.attr_cursor() == 1U) {
        line1 = u8"調整等級只改數字，不自動增加其他屬性";
        line1_color = text_colors::moderate_injury;
    } else if (menu.tab() == CheatMenuTab::items) {
        if (menu.filtered_item_count() == 0U) {
            line1 = u8"此分類無物品，按 L1/R1 切換其他類別";
        } else if (menu.filtered_item_count() == 1U) {
            line1 = swapped ? u8"L1/R1切類別  上/A回類別  B調整數量"
                            : u8"L1/R1切類別  上/B回類別  A調整數量";
        } else {
            const auto total_pages = menu.item_page_count();
            if (menu.item_index() == 0U) {
                if (total_pages > 1U) {
                    line1 = swapped ? u8"左回類別 右翻頁 L1/R1切類 B調數量"
                                    : u8"左回類別 右翻頁 L1/R1切類 A調數量";
                } else {
                    line1 = swapped ? u8"左回類別 右跳尾項 L1/R1切類 B調數量"
                                    : u8"左回類別 右跳尾項 L1/R1切類 A調數量";
                }
            } else if (menu.item_current_page() == 0U) {
                if (total_pages > 1U) {
                    line1 = swapped ? u8"左跳首行 右翻頁 L1/R1切類 B調數量"
                                    : u8"左跳首行 右翻頁 L1/R1切類 A調數量";
                } else {
                    line1 = swapped ? u8"左跳首行 右跳尾項 L1/R1切類 B調數量"
                                    : u8"左跳首行 右跳尾項 L1/R1切類 A調數量";
                }
            } else if (menu.item_current_page() + 1U == total_pages) {
                if (menu.item_index() + 1U < menu.filtered_item_count()) {
                    line1 = swapped ? u8"左翻頁 右跳尾項 L1/R1切類 B調數量"
                                    : u8"左翻頁 右跳尾項 L1/R1切類 A調數量";
                } else {
                    line1 = swapped ? u8"左翻頁 L1/R1切類別 A回類別 B調數量"
                                    : u8"左翻頁 L1/R1切類別 B回類別 A調數量";
                }
            } else {
                line1 = swapped ? u8"左右翻頁 L1/R1切類別 A回類別 B調數量"
                                : u8"左右翻頁 L1/R1切類別 B回類別 A調數量";
            }
        }
    } else if (menu.tab() == CheatMenuTab::magics) {
        if (menu.magic_cursor() == 0U) {
            line1 = swapped ? u8"B補滿修煉經驗  L1/R1切隊員  A回隊員行"
                            : u8"A補滿修煉經驗  L1/R1切隊員  B回隊員行";
        } else if (menu.magic_cursor() == 1U) {
            line1 = swapped ? u8"B全部升至10級（高於10級不降低）  A回隊員行"
                            : u8"A全部升至10級（高於10級不降低）  B回隊員行";
        } else {
            const auto slot = menu.magic_cursor() - 2U;
            const bool occupied = slot < model::role_word::magic_count &&
                menu.original_role().magic_ids[slot].value > 0;
            if (occupied) {
                line1 = swapped ? u8"B操作：調等級／替換／移除  A回隊員行"
                                : u8"A操作：調等級／替換／移除  B回隊員行";
            } else {
                line1 = swapped ? u8"B開啟武功清單（加入第1級）  A回隊員行"
                                : u8"A開啟武功清單（加入第1級）  B回隊員行";
            }
        }
    } else if (menu.has_pending_changes()) {
        line1 = swapped ? u8"尚有未套用修改：B套用  A放棄詢問  Select直接放棄"
                        : u8"尚有未套用修改：A套用  B放棄詢問  Select直接放棄";
        line1_color = text_colors::selected;
    } else if (menu.tab() == CheatMenuTab::silver) {
        line1 = swapped ? u8"左右調銀兩  B套用/補滿  A回大類  L1/R1切大類"
                        : u8"左右調銀兩  A套用/補滿  B回大類  L1/R1切大類";
    } else {
        line1 = swapped ? u8"左右調數值  B套用  A回隊員行  L1/R1切隊員"
                        : u8"左右調數值  A套用  B回隊員行  L1/R1切隊員";
    }
    const auto l1_font = fit_font(line1, inner_width, ui_renderer, framebuffer, 8U);
    if (!ui_renderer.draw_text_utf8(
            framebuffer, box_x + pad_x, box_y + scale(168), line1, line1_color, palette, l1_font)) {
        return false;
    }

    const std::u8string_view line2 = menu.tab() == CheatMenuTab::assist
        ? std::u8string_view{u8"開戰前設定，關閉遊戲後還原"}
        : std::u8string_view{u8"僅改目前遊戲，返回大地圖存檔後才會永久保留"};
    const auto l2_font = fit_font(line2, inner_width, ui_renderer, framebuffer, 8U);
    if (!ui_renderer.draw_text_utf8(
            framebuffer,
            box_x + pad_x,
            box_y + scale(180),
            line2,
            text_colors::menu_normal,
            palette,
            l2_font)) {
        return false;
    }

    // Modal overlay confirmation box with opaque interior so underlying text never bleeds through.
    if (menu.modal() == CheatMenuModal::magic_slot_actions) {
        const int mw = std::min(fb_width - 8, scale(210));
        const int mh = std::min(fb_height - 8, scale(96));
        const int mx = (fb_width - mw) / 2;
        const int my = (fb_height - mh) / 2;
        if (!framebuffer.blend_rectangle(
                0, 0, static_cast<std::uint16_t>(fb_width), static_cast<std::uint16_t>(fb_height),
                compat::Rgba8{0U, 0U, 0U, 200U}) ||
            !framebuffer.blend_rectangle(
                mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh),
                compat::Rgba8{12U, 14U, 22U, 250U}) ||
            !ui_renderer.draw_box(
                framebuffer, mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh), palette)) {
            return false;
        }
        const int m_pad = scale(10);
        const int m_inner = std::max(1, mw - 2 * m_pad);
        std::u8string title = menu.editing_magic_name();
        title.append(u8"  第");
        title.append(to_utf8_decimal(menu.editing_magic_original_level()));
        title.append(u8"級");
        const auto title_font = fit_font(title, m_inner, ui_renderer, framebuffer, 10U);
        if (!ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(9), title, text_colors::selected, palette, title_font)) {
            return false;
        }
        const std::array<std::u8string_view, 3U> labels{u8"調整等級", u8"替換", u8"移除"};
        const bool is_last_magic = menu.role_learned_magic_count() <= 1U;
        for (std::size_t i = 0U; i < labels.size(); ++i) {
            const bool sel = menu.magic_action_cursor() == i;
            const int ry = my + scale(28) + static_cast<int>(i) * scale(16);
            if (sel &&
                !ui_renderer.draw_text_utf8(
                    framebuffer, mx + m_pad, ry, u8">", text_colors::selected, palette, kRowFont)) {
                return false;
            }
            const auto color = (i == 2U && is_last_magic)
                ? text_colors::disabled
                : (sel ? text_colors::selected : text_colors::notice);
            std::u8string row_text{labels[i]};
            if (i == 2U && is_last_magic) {
                row_text.append(u8"（最後一種不可移除）");
            }
            const auto row_f = fit_font(row_text, std::max(1, m_inner - scale(10)), ui_renderer, framebuffer, 9U);
            if (!ui_renderer.draw_text_utf8(
                    framebuffer, mx + m_pad + scale(10), ry, row_text, color, palette, row_f)) {
                return false;
            }
        }
        const std::u8string_view mhint = swapped ? u8"B選擇  A取消" : u8"A選擇  B取消";
        const auto mh_font = fit_font(mhint, m_inner, ui_renderer, framebuffer, 8U);
        const int mh_w = measure_utf8_width(mhint, ui_renderer.font_metrics(framebuffer, mh_font));
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer, mx + (mw - mh_w) / 2, my + scale(79), mhint, text_colors::selected, palette, mh_font));
    } else if (menu.modal() == CheatMenuModal::edit_magic_level) {
        const int mw = std::min(fb_width - 8, scale(264));
        const int mh = std::min(fb_height - 8, scale(102));
        const int mx = (fb_width - mw) / 2;
        const int my = (fb_height - mh) / 2;
        if (!framebuffer.blend_rectangle(
                0, 0, static_cast<std::uint16_t>(fb_width), static_cast<std::uint16_t>(fb_height),
                compat::Rgba8{0U, 0U, 0U, 200U}) ||
            !framebuffer.blend_rectangle(
                mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh),
                compat::Rgba8{12U, 14U, 22U, 250U}) ||
            !ui_renderer.draw_box(
                framebuffer, mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh), palette)) {
            return false;
        }
        const int m_pad = scale(10);
        const int m_inner = std::max(1, mw - 2 * m_pad);
        const auto max_level = model::cheat_magic_level_max(menu.new_game_plus());
        const auto orig_lv = menu.editing_magic_original_level();
        const auto draft_lv = menu.editing_magic_draft_level();
        const bool over_cap = orig_lv > max_level;

        std::u8string lv_line;
        auto lv_color = text_colors::notice;
        if (draft_lv != orig_lv) {
            lv_line = u8"等級：";
            lv_line.append(to_utf8_decimal(orig_lv));
            lv_line.append(u8" -> ");
            lv_line.append(to_utf8_decimal(draft_lv));
            lv_line.append(u8"  (熟練度:");
            lv_line.append(to_utf8_decimal(model::cheat_magic_proficiency_for_level(draft_lv)));
            lv_line.push_back(u8')');
            lv_color = text_colors::selected;
        } else if (over_cap) {
            lv_line = u8"目前等級：";
            lv_line.append(to_utf8_decimal(orig_lv));
            lv_line.append(u8" (已高於上限，不可降低)");
            lv_color = text_colors::moderate_injury;
        } else {
            lv_line = u8"目前等級：";
            lv_line.append(to_utf8_decimal(orig_lv));
            lv_line.append(menu.new_game_plus() ? u8" (多周目上限100級)" : u8" (原版上限10級)");
        }
        const std::u8string_view info_line = u8"設定第 L 級寫入 (L-1)*100，未改保留原熟練度";
        const std::u8string_view step_hint = u8"左右 +/-1   上下 +/-10（按住可連續調整）";
        const std::u8string_view modal_hint = swapped ? u8"B套用  A取消" : u8"A套用  B取消";

        const auto title_font = fit_font(menu.editing_magic_name(), m_inner, ui_renderer, framebuffer, 10U);
        const auto lv_font = fit_font(lv_line, m_inner, ui_renderer, framebuffer, 9U);
        const auto info_font = fit_font(info_line, m_inner, ui_renderer, framebuffer, 8U);
        const auto step_font = fit_font(step_hint, m_inner, ui_renderer, framebuffer, 8U);
        const auto mhint_font = fit_font(modal_hint, m_inner, ui_renderer, framebuffer, 9U);
        const int mhint_w = measure_utf8_width(
            modal_hint, ui_renderer.font_metrics(framebuffer, mhint_font));
        if (!ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(10), menu.editing_magic_name(), text_colors::selected, palette, title_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(29), lv_line, lv_color, palette, lv_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(47), info_line, text_colors::menu_normal, palette, info_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(64), step_hint, text_colors::menu_normal, palette, step_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + (mw - mhint_w) / 2, my + scale(82), modal_hint, text_colors::selected, palette, mhint_font)) {
            return false;
        }
    } else if (menu.modal() == CheatMenuModal::select_magic) {
        const int mw = std::min(fb_width - 4, scale(292));
        const int mh = std::min(fb_height - 4, scale(174));
        const int mx = (fb_width - mw) / 2;
        const int my = (fb_height - mh) / 2;
        if (!framebuffer.blend_rectangle(
                0, 0, static_cast<std::uint16_t>(fb_width), static_cast<std::uint16_t>(fb_height),
                compat::Rgba8{0U, 0U, 0U, 200U}) ||
            !framebuffer.blend_rectangle(
                mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh),
                compat::Rgba8{12U, 14U, 22U, 250U}) ||
            !ui_renderer.draw_box(
                framebuffer, mx, my, static_cast<std::uint16_t>(mw), static_cast<std::uint16_t>(mh), palette)) {
            return false;
        }
        const int m_pad = scale(8);
        const int m_inner = std::max(1, mw - 2 * m_pad);
        const std::u8string_view title = menu.magic_picker_replace()
            ? u8"選擇替換的武功（第1級開始）"
            : u8"選擇要加入的武功（第1級開始）";
        if (!ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(6), title, text_colors::selected, palette,
                fit_font(title, m_inner, ui_renderer, framebuffer, 10U))) {
            return false;
        }
        static_cast<void>(framebuffer.blend_rectangle(
            mx + m_pad, my + scale(20), static_cast<std::uint16_t>(m_inner), 1U,
            compat::Rgba8{180U, 180U, 150U, 120U}));

        const auto count = menu.magic_picker_count();
        if (count == 0U) {
            const std::u8string_view empty_text = u8"沒有可用的武功";
            const auto ef = fit_font(empty_text, m_inner, ui_renderer, framebuffer, 9U);
            const int ew = measure_utf8_width(empty_text, ui_renderer.font_metrics(framebuffer, ef));
            static_cast<void>(ui_renderer.draw_text_utf8(
                framebuffer, mx + (mw - ew) / 2, my + scale(72), empty_text, text_colors::menu_normal, palette, ef));
        } else {
            const auto page = menu.magic_picker_current_page();
            const auto start_idx = page * CheatMenuController::kMagicsPerPage;
            for (std::size_t vis = 0U; vis < CheatMenuController::kMagicsPerPage; ++vis) {
                const auto idx = start_idx + vis;
                if (idx >= count) {
                    break;
                }
                const auto* entry = menu.magic_picker_item_at(idx);
                if (entry == nullptr) {
                    continue;
                }
                const bool sel = menu.magic_picker_index() == idx;
                const bool learned = menu.role_knows_magic(entry->magic_id);
                const int ry = my + scale(26) + static_cast<int>(vis) * row_step;
                if (sel &&
                    !ui_renderer.draw_text_utf8(
                        framebuffer, mx + m_pad, ry, u8">", text_colors::selected, palette, kRowFont)) {
                    return false;
                }
                const auto id_text = format_item_id(entry->magic_id);
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer, mx + m_pad + scale(10), ry + scale(1), id_text,
                    sel ? text_colors::selected : text_colors::disabled, palette, render::rgba::FontSize{8U}));
                const auto name_color = sel
                    ? text_colors::selected
                    : (learned ? text_colors::disabled : text_colors::notice);
                const auto nf = fit_font(entry->name, std::max(1, scale(150)), ui_renderer, framebuffer, 9U);
                static_cast<void>(ui_renderer.draw_text_utf8(
                    framebuffer, mx + m_pad + scale(38), ry, entry->name, name_color, palette, nf));
                if (learned) {
                    const std::u8string_view tag = u8"[已學]";
                    const auto tf = render::rgba::FontSize{8U};
                    const int tw = measure_utf8_width(tag, ui_renderer.font_metrics(framebuffer, tf));
                    static_cast<void>(ui_renderer.draw_text_utf8(
                        framebuffer, mx + mw - m_pad - tw, ry + scale(1), tag,
                        text_colors::moderate_injury, palette, tf));
                }
            }
        }

        const render::rgba::FontSize kSmallFont{7U};
        const auto total_pages = menu.magic_picker_page_count();
        std::u8string page_text = u8"第 ";
        page_text.append(to_utf8_decimal(total_pages == 0U ? 0 : static_cast<std::int64_t>(menu.magic_picker_current_page() + 1U)));
        page_text.push_back(u8'/');
        page_text.append(to_utf8_decimal(static_cast<std::int64_t>(total_pages)));
        page_text.append(u8" 頁 (共");
        page_text.append(to_utf8_decimal(static_cast<std::int64_t>(count)));
        page_text.append(u8"項)");
        const int pw = measure_utf8_width(page_text, ui_renderer.font_metrics(framebuffer, kSmallFont));
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer, mx + mw - m_pad - pw, my + scale(141), page_text, text_colors::menu_normal, palette, kSmallFont));

        static_cast<void>(framebuffer.blend_rectangle(
            mx + m_pad, my + scale(152), static_cast<std::uint16_t>(m_inner), 1U,
            compat::Rgba8{180U, 180U, 150U, 120U}));

        std::u8string foot;
        auto foot_color = text_colors::menu_normal;
        if (!menu.magic_picker_error().empty()) {
            foot = menu.magic_picker_error();
            foot_color = text_colors::severe_injury;
        } else if (count <= 1U) {
            foot = swapped ? u8"B選擇  A返回武功格" : u8"A選擇  B返回武功格";
        } else {
            foot = swapped ? u8"上下選武功，左右翻頁，B選擇  A返回武功格"
                           : u8"上下選武功，左右翻頁，A選擇  B返回武功格";
        }
        const auto ff = fit_font(foot, m_inner, ui_renderer, framebuffer, 8U);
        static_cast<void>(ui_renderer.draw_text_utf8(
            framebuffer, mx + m_pad, my + scale(156), foot, foot_color, palette, ff));
    } else if (menu.modal() == CheatMenuModal::edit_item_quantity) {
        const int mw = std::min(fb_width - 8, scale(264));
        const int mh = std::min(fb_height - 8, scale(102));
        const int mx = (fb_width - mw) / 2;
        const int my = (fb_height - mh) / 2;
        if (!framebuffer.blend_rectangle(
                0,
                0,
                static_cast<std::uint16_t>(fb_width),
                static_cast<std::uint16_t>(fb_height),
                compat::Rgba8{0U, 0U, 0U, 200U}) ||
            !framebuffer.blend_rectangle(
                mx,
                my,
                static_cast<std::uint16_t>(mw),
                static_cast<std::uint16_t>(mh),
                compat::Rgba8{12U, 14U, 22U, 250U})) {
            return false;
        }
        if (!ui_renderer.draw_box(
                framebuffer,
                mx,
                my,
                static_cast<std::uint16_t>(mw),
                static_cast<std::uint16_t>(mh),
                palette)) {
            return false;
        }
        const int m_pad = scale(10);
        const int m_inner = std::max(1, mw - 2 * m_pad);

        std::u8string title = format_item_id(menu.editing_item_id());
        title.push_back(u8' ');
        title.append(menu.editing_item_name());
        if (menu.editing_item_category() == model::CheatItemCategory::heavenly_book) {
            title.append(u8" [天書]");
        } else if (menu.editing_item_category() == model::CheatItemCategory::other) {
            title.append(u8" [劇情]");
        }

        const auto orig = menu.editing_item_original();
        const auto draft = menu.editing_item_draft();
        std::u8string qty_line;
        auto qty_color = text_colors::notice;
        if (draft != orig) {
            qty_line = u8"數量：";
            qty_line.append(to_utf8_decimal(orig));
            qty_line.append(u8" -> ");
            qty_line.append(to_utf8_decimal(draft));
            qty_color = text_colors::selected;
        } else if (orig > model::kCheatItemMax) {
            qty_line = u8"目前數量：";
            qty_line.append(to_utf8_decimal(orig));
            qty_line.append(u8" (超過999，未改保留)");
            qty_color = text_colors::moderate_injury;
        } else {
            qty_line = u8"目前數量：";
            qty_line.append(to_utf8_decimal(orig));
            qty_line.append(u8" (範圍 0-999)");
        }

        std::u8string info_line;
        auto info_color = text_colors::menu_normal;
        if (!menu.editing_item_in_use_reason().empty()) {
            info_line = menu.editing_item_in_use_reason();
            info_color = text_colors::moderate_injury;
        } else if (model::cheat_item_requires_story_warning(menu.editing_item_category())) {
            info_line = u8"注意：此類物品可能影響劇情，套用前會再確認";
            info_color = text_colors::moderate_injury;
        } else {
            info_line = u8"設為 0 會移除此物品";
        }

        const std::u8string_view step_hint = u8"左右 +/-1   上下 +/-10（按住可連續調整）";
        const std::u8string_view modal_hint = swapped ? u8"B套用  A取消" : u8"A套用  B取消";

        const auto title_font = fit_font(title, m_inner, ui_renderer, framebuffer, 10U);
        const auto qty_font = fit_font(qty_line, m_inner, ui_renderer, framebuffer, 10U);
        const auto info_font = fit_font(info_line, m_inner, ui_renderer, framebuffer, 8U);
        const auto step_font = fit_font(step_hint, m_inner, ui_renderer, framebuffer, 8U);
        const auto mhint_font = fit_font(modal_hint, m_inner, ui_renderer, framebuffer, 9U);
        const int mhint_w = measure_utf8_width(
            modal_hint, ui_renderer.font_metrics(framebuffer, mhint_font));

        if (!ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(10), title, text_colors::selected, palette, title_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(29), qty_line, qty_color, palette, qty_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(47), info_line, info_color, palette, info_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(64), step_hint, text_colors::menu_normal, palette, step_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer,
                mx + (mw - mhint_w) / 2,
                my + scale(82),
                modal_hint,
                text_colors::selected,
                palette,
                mhint_font)) {
            return false;
        }
    } else if (menu.modal() != CheatMenuModal::none) {
        const int mw = std::min(fb_width - 8, scale(256));
        const int mh = std::min(fb_height - 8, scale(86));
        const int mx = (fb_width - mw) / 2;
        const int my = (fb_height - mh) / 2;
        if (!framebuffer.blend_rectangle(
                0,
                0,
                static_cast<std::uint16_t>(fb_width),
                static_cast<std::uint16_t>(fb_height),
                compat::Rgba8{0U, 0U, 0U, 200U}) ||
            !framebuffer.blend_rectangle(
                mx,
                my,
                static_cast<std::uint16_t>(mw),
                static_cast<std::uint16_t>(mh),
                compat::Rgba8{12U, 14U, 22U, 250U})) {
            return false;
        }
        if (!ui_renderer.draw_box(
                framebuffer,
                mx,
                my,
                static_cast<std::uint16_t>(mw),
                static_cast<std::uint16_t>(mh),
                palette)) {
            return false;
        }
        const int m_pad = scale(10);
        const int m_inner = std::max(1, mw - 2 * m_pad);
        const auto title_font = fit_font(menu.modal_title(), m_inner, ui_renderer, framebuffer, 10U);
        const auto body1_font = fit_font(menu.modal_line1(), m_inner, ui_renderer, framebuffer, 9U);
        const auto body2_font = fit_font(menu.modal_line2(), m_inner, ui_renderer, framebuffer, 9U);

        std::u8string_view modal_hint;
        if (menu.modal() == CheatMenuModal::confirm_discard) {
            modal_hint = swapped ? u8"B放棄  A繼續" : u8"A放棄  B繼續";
        } else {
            modal_hint = swapped ? u8"B確認  A取消" : u8"A確認  B取消";
        }
        const auto mhint_font = fit_font(modal_hint, m_inner, ui_renderer, framebuffer, 9U);
        const int mhint_w = measure_utf8_width(
            modal_hint, ui_renderer.font_metrics(framebuffer, mhint_font));

        const auto title_color = (menu.modal() == CheatMenuModal::confirm_story_item ||
                                  menu.modal() == CheatMenuModal::confirm_magic_full)
            ? text_colors::moderate_injury
            : text_colors::selected;
        if (!ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(10), menu.modal_title(), title_color, palette, title_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(29), menu.modal_line1(), text_colors::notice, palette, body1_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer, mx + m_pad, my + scale(44), menu.modal_line2(), text_colors::notice, palette, body2_font) ||
            !ui_renderer.draw_text_utf8(
                framebuffer,
                mx + (mw - mhint_w) / 2,
                my + scale(64),
                modal_hint,
                text_colors::selected,
                palette,
                mhint_font)) {
            return false;
        }
    }

    return true;
}

}  // namespace openlegend::ui
