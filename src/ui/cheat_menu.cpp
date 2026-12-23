#include "openlegend/ui/cheat_menu.hpp"

#include <algorithm>
#include <string>

#include "openlegend/input/legacy_key.hpp"

namespace openlegend::ui {
namespace {

NODISCARD std::u8string to_utf8_decimal(const std::int64_t value) {
    const auto text = std::to_string(value);
    return std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size());
}

NODISCARD bool is_confirm_key(const std::uint8_t key) noexcept {
    return key == input::legacy_key::enter ||
        key == input::legacy_key::space ||
        key == input::legacy_key::keypad_insert;
}

}  // namespace

std::int64_t CheatMenuController::repeat_step_for_span(
    const std::int64_t span,
    const bool is_repeat,
    const std::uint32_t repeat_count) noexcept {
    if (!is_repeat) {
        return 1;
    }
    if (span <= 2) {
        return 0;
    }
    if (span <= 100) {
        if (repeat_count >= 10U) return 10;
        if (repeat_count >= 4U) return 5;
        return 1;
    }
    if (span <= 1'000) {
        if (repeat_count >= 18U) return 100;
        if (repeat_count >= 10U) return 50;
        if (repeat_count >= 4U) return 10;
        return 1;
    }
    if (span <= 70'000) {
        if (repeat_count >= 24U) return 5'000;
        if (repeat_count >= 16U) return 2'000;
        if (repeat_count >= 10U) return 500;
        if (repeat_count >= 4U) return 100;
        return 10;
    }
    if (repeat_count >= 24U) return 500'000;
    if (repeat_count >= 16U) return 100'000;
    if (repeat_count >= 10U) return 10'000;
    if (repeat_count >= 4U) return 1'000;
    return 100;
}

void CheatMenuController::open(
    std::vector<CheatPartyMemberEntry> party_members,
    const std::size_t selected_member_index,
    const model::RoleState& role,
    const std::int64_t silver,
    const bool new_game_plus,
    std::vector<CheatItemEntry> items,
    std::vector<CheatMagicCatalogItem> magics,
    CheatPracticeStatusView practice_status,
    const model::BattleAssistConfig battle_assist) {
    tab_ = CheatMenuTab::attributes;
    focus_ = CheatMenuFocus::tab;
    modal_ = CheatMenuModal::none;
    pending_action_ = CheatMenuAction::none;
    discard_target_ = DiscardTarget::none;
    party_members_ = std::move(party_members);
    selected_member_index_ = party_members_.empty()
        ? 0U
        : std::min(selected_member_index, party_members_.size() - 1U);
    requested_member_index_ = selected_member_index_;
    original_role_ = role;
    draft_role_ = role;
    original_silver_ = silver;
    draft_silver_ = silver;
    new_game_plus_ = new_game_plus;
    all_items_ = std::move(items);
    item_category_ = model::CheatItemCategory::all;
    item_index_ = 0U;
    rebuild_filtered_items(true);
    editing_item_id_ = 0;
    editing_item_name_.clear();
    editing_item_category_ = model::CheatItemCategory::other;
    editing_item_original_ = 0;
    editing_item_draft_ = 0;
    editing_item_in_use_reason_.clear();
    all_magics_ = std::move(magics);
    practice_status_ = std::move(practice_status);
    magic_cursor_ = 0U;
    magic_scroll_ = 0U;
    magic_action_cursor_ = 0U;
    editing_magic_slot_ = 0U;
    editing_magic_id_ = 0;
    editing_magic_name_.clear();
    editing_magic_original_level_ = 1;
    editing_magic_draft_level_ = 1;
    editing_magic_original_proficiency_ = 0;
    magic_picker_replace_ = false;
    magic_picker_slot_ = 0U;
    magic_picker_index_ = 0U;
    selected_picker_magic_id_ = 0;
    magic_picker_error_.clear();
    attr_cursor_ = 0U;
    attr_scroll_ = 0U;
    silver_cursor_ = 0U;
    assist_cursor_ = 0U;
    battle_assist_ = battle_assist.normalized();
    requested_battle_assist_ = battle_assist_;
    reset_repeat();
    clear_notice();
    modal_title_.clear();
    modal_line1_.clear();
    modal_line2_.clear();
}

void CheatMenuController::set_member_role(
    const std::size_t selected_member_index,
    const model::RoleState& role,
    CheatPracticeStatusView practice_status) {
    selected_member_index_ = party_members_.empty()
        ? 0U
        : std::min(selected_member_index, party_members_.size() - 1U);
    requested_member_index_ = selected_member_index_;
    original_role_ = role;
    draft_role_ = role;
    practice_status_ = std::move(practice_status);
    reset_repeat();
}

void CheatMenuController::sync_after_apply(
    const model::RoleState& role,
    const std::int64_t silver,
    std::vector<CheatItemEntry> items,
    std::vector<CheatMagicCatalogItem> magics,
    CheatPracticeStatusView practice_status,
    const model::BattleAssistConfig battle_assist) {
    original_role_ = role;
    draft_role_ = role;
    original_silver_ = silver;
    draft_silver_ = silver;
    all_items_ = std::move(items);
    rebuild_filtered_items(false);
    all_magics_ = std::move(magics);
    practice_status_ = std::move(practice_status);
    battle_assist_ = battle_assist.normalized();
    requested_battle_assist_ = battle_assist_;
    if (!all_magics_.empty()) {
        magic_picker_index_ = std::min(magic_picker_index_, all_magics_.size() - 1U);
    } else {
        magic_picker_index_ = 0U;
    }
    reset_repeat();
}

const CheatItemEntry* CheatMenuController::filtered_item_at(
    const std::size_t filtered_idx) const noexcept {
    if (filtered_idx >= filtered_item_indices_.size()) {
        return nullptr;
    }
    const auto raw_idx = filtered_item_indices_[filtered_idx];
    return raw_idx < all_items_.size() ? &all_items_[raw_idx] : nullptr;
}

std::size_t CheatMenuController::item_page_count() const noexcept {
    if (filtered_item_indices_.empty()) {
        return 0U;
    }
    return (filtered_item_indices_.size() + kItemsPerPage - 1U) / kItemsPerPage;
}

std::size_t CheatMenuController::item_current_page() const noexcept {
    if (filtered_item_indices_.empty()) {
        return 0U;
    }
    return std::min(item_index_, filtered_item_indices_.size() - 1U) / kItemsPerPage;
}

std::size_t CheatMenuController::magic_picker_page_count() const noexcept {
    if (all_magics_.empty()) {
        return 0U;
    }
    return (all_magics_.size() + kMagicsPerPage - 1U) / kMagicsPerPage;
}

std::size_t CheatMenuController::magic_picker_current_page() const noexcept {
    if (all_magics_.empty()) {
        return 0U;
    }
    return std::min(magic_picker_index_, all_magics_.size() - 1U) / kMagicsPerPage;
}

const CheatMagicCatalogItem* CheatMenuController::magic_picker_item_at(
    const std::size_t idx) const noexcept {
    return idx < all_magics_.size() ? &all_magics_[idx] : nullptr;
}

std::u8string CheatMenuController::magic_name_for_id(const std::int16_t magic_id) const {
    for (const auto& entry : all_magics_) {
        if (entry.magic_id == magic_id) {
            return entry.name;
        }
    }
    std::u8string fallback = u8"#";
    fallback.append(to_utf8_decimal(magic_id));
    return fallback;
}

bool CheatMenuController::role_knows_magic(const std::int16_t magic_id) const noexcept {
    if (magic_id <= 0) {
        return false;
    }
    for (const auto id : original_role_.magic_ids) {
        if (id.value == magic_id) {
            return true;
        }
    }
    return false;
}

std::size_t CheatMenuController::role_learned_magic_count() const noexcept {
    std::size_t count = 0U;
    for (const auto id : original_role_.magic_ids) {
        if (id.value > 0) {
            ++count;
        }
    }
    return count;
}

void CheatMenuController::ensure_magic_scroll_visible() noexcept {
    if (magic_cursor_ < magic_scroll_) {
        magic_scroll_ = magic_cursor_;
    } else if (magic_cursor_ >= magic_scroll_ + kVisibleMagicRows) {
        magic_scroll_ = magic_cursor_ - kVisibleMagicRows + 1U;
    }
    const auto max_scroll = kMagicRowCount > kVisibleMagicRows
        ? kMagicRowCount - kVisibleMagicRows
        : 0U;
    magic_scroll_ = std::min(magic_scroll_, max_scroll);
}

void CheatMenuController::adjust_magic_level(const std::uint8_t translated_key) noexcept {
    using namespace input::legacy_key;
    const auto max_level = model::cheat_magic_level_max(new_game_plus_);
    if (editing_magic_original_level_ > max_level) {
        // Values above current cap cannot be lowered or edited.
        return;
    }
    std::int64_t delta = 0;
    if (translated_key == right) {
        delta = 1;
    } else if (translated_key == left) {
        delta = -1;
    } else if (translated_key == up) {
        delta = 10;
    } else if (translated_key == down) {
        delta = -10;
    } else {
        return;
    }
    editing_magic_draft_level_ = std::clamp<std::int64_t>(
        editing_magic_draft_level_ + delta, model::kCheatMagicLevelMin, max_level);
}

void CheatMenuController::open_magic_picker(const bool replace, const std::size_t slot_index) {
    magic_picker_replace_ = replace;
    magic_picker_slot_ = slot_index;
    magic_picker_index_ = 0U;
    magic_picker_error_.clear();
    modal_ = CheatMenuModal::select_magic;
    reset_repeat();
}

CheatMenuCommand CheatMenuController::handle_magic_modal_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (modal_ == CheatMenuModal::edit_magic_level) {
        if (translated_key == left || translated_key == right ||
            translated_key == up || translated_key == down) {
            adjust_magic_level(translated_key);
            return CheatMenuCommand::none;
        }
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        if (translated_key == escape) {
            modal_ = CheatMenuModal::none;
            reset_repeat();
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key)) {
            modal_ = CheatMenuModal::none;
            reset_repeat();
            if (editing_magic_draft_level_ == editing_magic_original_level_) {
                return CheatMenuCommand::none;
            }
            return CheatMenuCommand::apply_magic_level;
        }
        return CheatMenuCommand::none;
    }

    if (modal_ == CheatMenuModal::magic_slot_actions) {
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        if (translated_key == up) {
            magic_action_cursor_ = magic_action_cursor_ == 0U ? 2U : (magic_action_cursor_ - 1U);
            return CheatMenuCommand::none;
        }
        if (translated_key == down) {
            magic_action_cursor_ = (magic_action_cursor_ + 1U) % 3U;
            return CheatMenuCommand::none;
        }
        if (translated_key == escape) {
            modal_ = CheatMenuModal::none;
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key)) {
            if (magic_action_cursor_ == 0U) {
                editing_magic_original_proficiency_ =
                    original_role_.magic_levels[editing_magic_slot_];
                editing_magic_original_level_ =
                    model::cheat_magic_level_from_proficiency(editing_magic_original_proficiency_);
                editing_magic_draft_level_ = editing_magic_original_level_;
                modal_ = CheatMenuModal::edit_magic_level;
                reset_repeat();
                return CheatMenuCommand::none;
            }
            if (magic_action_cursor_ == 1U) {
                open_magic_picker(true, editing_magic_slot_);
                return CheatMenuCommand::none;
            }
            if (role_learned_magic_count() <= 1U) {
                modal_ = CheatMenuModal::none;
                show_notice(u8"最後一種武功不可移除", true);
                return CheatMenuCommand::none;
            }
            begin_action_confirmation(
                CheatMenuAction::remove_magic,
                u8"確認移除武功",
                editing_magic_name_,
                u8"移除後由後面武功往前補位。");
            return CheatMenuCommand::none;
        }
        return CheatMenuCommand::none;
    }

    if (modal_ == CheatMenuModal::select_magic) {
        if (translated_key == escape) {
            if (!is_repeat) {
                modal_ = CheatMenuModal::none;
                magic_picker_error_.clear();
                reset_repeat();
            }
            return CheatMenuCommand::none;
        }
        if (all_magics_.empty()) {
            return CheatMenuCommand::none;
        }
        if (translated_key == up) {
            magic_picker_error_.clear();
            if (magic_picker_index_ > 0U) {
                --magic_picker_index_;
            }
            return CheatMenuCommand::none;
        }
        if (translated_key == down) {
            magic_picker_error_.clear();
            if (magic_picker_index_ + 1U < all_magics_.size()) {
                ++magic_picker_index_;
            }
            return CheatMenuCommand::none;
        }
        if (translated_key == left) {
            magic_picker_error_.clear();
            if (all_magics_.size() <= 1U) {
                return CheatMenuCommand::none;
            }
            const auto page = magic_picker_index_ / kMagicsPerPage;
            const auto row = magic_picker_index_ % kMagicsPerPage;
            if (page > 0U) {
                magic_picker_index_ = (page - 1U) * kMagicsPerPage + row;
            } else if (!is_repeat && magic_picker_index_ > 0U) {
                magic_picker_index_ = 0U;
            }
            // Row 0 on page 0 is intentionally a no-op.
            return CheatMenuCommand::none;
        }
        if (translated_key == right) {
            magic_picker_error_.clear();
            if (all_magics_.size() <= 1U) {
                return CheatMenuCommand::none;
            }
            const auto page = magic_picker_index_ / kMagicsPerPage;
            const auto row = magic_picker_index_ % kMagicsPerPage;
            const auto total_pages = magic_picker_page_count();
            if (page + 1U < total_pages) {
                magic_picker_index_ = std::min(
                    (page + 1U) * kMagicsPerPage + row,
                    all_magics_.size() - 1U);
            } else if (magic_picker_index_ + 1U < all_magics_.size()) {
                magic_picker_index_ = all_magics_.size() - 1U;
            }
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key) && !is_repeat) {
            const auto& chosen = all_magics_[magic_picker_index_];
            if (role_knows_magic(chosen.magic_id)) {
                magic_picker_error_ = u8"該武功已學會，不可重複";
                return CheatMenuCommand::none;
            }
            selected_picker_magic_id_ = chosen.magic_id;
            magic_picker_error_.clear();
            if (magic_picker_replace_) {
                modal_ = CheatMenuModal::none;
                reset_repeat();
                return CheatMenuCommand::apply_replace_magic;
            }
            if (role_learned_magic_count() == model::role_word::magic_count - 1U) {
                modal_ = CheatMenuModal::confirm_magic_full;
                pending_action_ = CheatMenuAction::add_magic;
                modal_title_ = u8"武功格將全滿";
                modal_line1_ = u8"劇情再教新武功會覆蓋第一格；";
                modal_line2_ = u8"正在修煉但未學會的武功也不會學到。";
                reset_repeat();
                return CheatMenuCommand::none;
            }
            modal_ = CheatMenuModal::none;
            reset_repeat();
            return CheatMenuCommand::apply_add_magic;
        }
        return CheatMenuCommand::none;
    }

    if (modal_ == CheatMenuModal::confirm_magic_full) {
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        if (translated_key == escape) {
            modal_ = CheatMenuModal::none;
            pending_action_ = CheatMenuAction::none;
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key)) {
            modal_ = CheatMenuModal::none;
            pending_action_ = CheatMenuAction::none;
            return CheatMenuCommand::apply_add_magic;
        }
        return CheatMenuCommand::none;
    }

    return CheatMenuCommand::none;
}

CheatMenuCommand CheatMenuController::handle_magic_tab_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (translated_key == up) {
        if (magic_cursor_ > 0U) {
            --magic_cursor_;
            ensure_magic_scroll_visible();
        } else if (!is_repeat) {
            focus_ = CheatMenuFocus::sub_bar;
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (translated_key == down) {
        if (magic_cursor_ + 1U < kMagicRowCount) {
            ++magic_cursor_;
            ensure_magic_scroll_visible();
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (is_confirm_key(translated_key) && !is_repeat) {
        if (magic_cursor_ == 0U) {
            if (!practice_status_.ready) {
                show_notice(
                    practice_status_.reason.empty()
                        ? u8"目前無法補滿修煉經驗"
                        : practice_status_.reason,
                    true);
                return CheatMenuCommand::none;
            }
            std::u8string preview = practice_status_.manual_name;
            preview.append(u8"：");
            preview.append(to_utf8_decimal(practice_status_.current_experience));
            preview.append(u8" -> ");
            preview.append(to_utf8_decimal(practice_status_.required_experience));
            begin_action_confirmation(
                CheatMenuAction::fill_practice_exp,
                u8"確認補滿修煉經驗",
                std::move(preview),
                u8"只補滿修煉經驗，不會直接升級。");
            return CheatMenuCommand::none;
        }
        if (magic_cursor_ == 1U) {
            bool any_below_10 = false;
            for (std::size_t slot = 0U; slot < original_role_.magic_ids.size(); ++slot) {
                if (original_role_.magic_ids[slot].value > 0 &&
                    model::cheat_magic_level_from_proficiency(original_role_.magic_levels[slot]) <
                        model::kCheatMagicUpgradeAllLevel) {
                    any_below_10 = true;
                    break;
                }
            }
            if (!any_below_10) {
                show_notice(u8"所有已學武功皆已達 10 級以上", false);
                return CheatMenuCommand::none;
            }
            begin_action_confirmation(
                CheatMenuAction::upgrade_all_magics_10,
                u8"確認全部升至 10 級",
                u8"所有已學武功未滿10級者升至10級",
                u8"（高於10級者不會降低）。");
            return CheatMenuCommand::none;
        }
        const auto slot = magic_cursor_ - 2U;
        if (slot < model::role_word::magic_count) {
            const auto magic_id = original_role_.magic_ids[slot].value;
            if (magic_id > 0) {
                editing_magic_slot_ = slot;
                editing_magic_id_ = magic_id;
                editing_magic_name_ = magic_name_for_id(magic_id);
                editing_magic_original_proficiency_ = original_role_.magic_levels[slot];
                editing_magic_original_level_ =
                    model::cheat_magic_level_from_proficiency(editing_magic_original_proficiency_);
                editing_magic_draft_level_ = editing_magic_original_level_;
                magic_action_cursor_ = 0U;
                modal_ = CheatMenuModal::magic_slot_actions;
                clear_notice();
                reset_repeat();
            } else {
                open_magic_picker(false, slot);
                clear_notice();
            }
        }
        return CheatMenuCommand::none;
    }
    return CheatMenuCommand::none;
}

void CheatMenuController::rebuild_filtered_items(const bool reset_cursor) noexcept {
    filtered_item_indices_.clear();
    filtered_item_indices_.reserve(all_items_.size());
    for (std::size_t i = 0U; i < all_items_.size(); ++i) {
        if (item_category_ == model::CheatItemCategory::all ||
            all_items_[i].category == item_category_) {
            filtered_item_indices_.push_back(i);
        }
    }
    if (filtered_item_indices_.empty()) {
        item_index_ = 0U;
        if (tab_ == CheatMenuTab::items && focus_ == CheatMenuFocus::content) {
            focus_ = CheatMenuFocus::sub_bar;
        }
    } else if (reset_cursor) {
        item_index_ = 0U;
    } else {
        item_index_ = std::min(item_index_, filtered_item_indices_.size() - 1U);
    }
}

void CheatMenuController::adjust_item_quantity(
    const std::uint8_t translated_key) noexcept {
    using namespace input::legacy_key;
    std::int64_t delta = 0;
    if (translated_key == right) {
        delta = 1;
    } else if (translated_key == left) {
        delta = -1;
    } else if (translated_key == up) {
        delta = 10;
    } else if (translated_key == down) {
        delta = -10;
    } else {
        return;
    }

    if (delta > 0) {
        if (editing_item_draft_ >= model::kCheatItemMax) {
            // Preserve untouched values above 999 and cap edits at 999.
            return;
        }
        if (editing_item_draft_ < model::kCheatItemMin) {
            editing_item_draft_ = model::kCheatItemMin;
        } else {
            editing_item_draft_ = std::min<std::int64_t>(
                model::kCheatItemMax, editing_item_draft_ + delta);
        }
    } else {
        if (editing_item_draft_ <= model::kCheatItemMin) {
            return;
        }
        if (editing_item_draft_ > model::kCheatItemMax) {
            editing_item_draft_ = model::kCheatItemMax;
        } else {
            editing_item_draft_ = std::max<std::int64_t>(
                model::kCheatItemMin, editing_item_draft_ + delta);
        }
    }
}

void CheatMenuController::show_notice(std::u8string text, const bool is_error) {
    status_notice_ = std::move(text);
    status_is_error_ = is_error;
}

void CheatMenuController::clear_notice() noexcept {
    status_notice_.clear();
    status_is_error_ = false;
}

void CheatMenuController::request_no_save_backup_confirmation(
    const CheatMenuAction pending_action) {
    modal_ = CheatMenuModal::confirm_no_save_backup;
    pending_action_ = pending_action;
    modal_title_ = u8"未有存檔可備份";
    modal_line1_ = u8"目前未有任何存檔可供自動備份。";
    modal_line2_ = u8"仍要套用此次修改嗎？";
    reset_repeat();
}

void CheatMenuController::reset_repeat() noexcept {
    last_adjust_key_ = 0U;
    hold_repeat_count_ = 0U;
}

void CheatMenuController::discard_for_immediate_close() noexcept {
    modal_ = CheatMenuModal::none;
    pending_action_ = CheatMenuAction::none;
    discard_target_ = DiscardTarget::none;
    editing_item_draft_ = editing_item_original_;
    editing_magic_draft_level_ = editing_magic_original_level_;
    requested_battle_assist_ = battle_assist_;
    magic_picker_error_.clear();
    discard_draft();
    clear_notice();
}

bool CheatMenuController::has_role_changes() const noexcept {
    for (const auto attr : model::kCheatAttributes) {
        if (model::role_attribute_value(draft_role_, attr) !=
            model::role_attribute_value(original_role_, attr)) {
            return true;
        }
    }
    return false;
}

bool CheatMenuController::has_pending_changes() const noexcept {
    return has_role_changes() || has_silver_changes();
}

std::vector<CheatRoleEditEntry> CheatMenuController::collect_role_edits() const {
    std::vector<CheatRoleEditEntry> edits;
    for (const auto attr : model::kCheatAttributes) {
        const auto after = model::role_attribute_value(draft_role_, attr);
        const auto before = model::role_attribute_value(original_role_, attr);
        if (after != before) {
            edits.push_back(CheatRoleEditEntry{attr, after});
        }
    }
    return edits;
}

void CheatMenuController::ensure_attr_scroll_visible() noexcept {
    if (attr_cursor_ < attr_scroll_) {
        attr_scroll_ = attr_cursor_;
    } else if (attr_cursor_ >= attr_scroll_ + kVisibleAttributeRows) {
        attr_scroll_ = attr_cursor_ - kVisibleAttributeRows + 1U;
    }
    const auto max_scroll = kAttributeRowCount > kVisibleAttributeRows
        ? kAttributeRowCount - kVisibleAttributeRows
        : 0U;
    attr_scroll_ = std::min(attr_scroll_, max_scroll);
}

void CheatMenuController::discard_draft() noexcept {
    draft_role_ = original_role_;
    draft_silver_ = original_silver_;
    reset_repeat();
}

bool CheatMenuController::enter_content_first_row() noexcept {
    clear_notice();
    reset_repeat();
    if (tab_ == CheatMenuTab::attributes) {
        attr_cursor_ = 0U;
        attr_scroll_ = 0U;
        focus_ = CheatMenuFocus::content;
        return true;
    }
    if (tab_ == CheatMenuTab::silver) {
        silver_cursor_ = 0U;
        focus_ = CheatMenuFocus::content;
        return true;
    }
    if (tab_ == CheatMenuTab::items) {
        if (filtered_item_indices_.empty()) {
            item_index_ = 0U;
            focus_ = CheatMenuFocus::sub_bar;
            return false;
        }
        item_index_ = 0U;
        focus_ = CheatMenuFocus::content;
        return true;
    }
    if (tab_ == CheatMenuTab::magics) {
        magic_cursor_ = 0U;
        magic_scroll_ = 0U;
        focus_ = CheatMenuFocus::content;
        return true;
    }
    if (tab_ == CheatMenuTab::assist) {
        assist_cursor_ = 0U;
        focus_ = CheatMenuFocus::content;
        return true;
    }
    return false;
}

CheatMenuCommand CheatMenuController::handle_l1_r1(const bool is_next) {
    if (l1r1_controls_tabs()) {
        constexpr std::size_t kTabCount = static_cast<std::size_t>(CheatMenuTab::count);
        const auto current = static_cast<std::size_t>(tab_);
        const auto next_idx = is_next
            ? ((current + 1U) % kTabCount)
            : ((current + kTabCount - 1U) % kTabCount);
        const auto next_tab = static_cast<CheatMenuTab>(next_idx);
        if (has_pending_changes()) {
            begin_discard_confirmation(DiscardTarget::switch_tab, next_tab);
            return CheatMenuCommand::none;
        }
        tab_ = next_tab;
        focus_ = CheatMenuFocus::tab;
        reset_repeat();
        clear_notice();
        return CheatMenuCommand::none;
    }

    if (tab_ == CheatMenuTab::items) {
        const auto current = static_cast<std::size_t>(item_category_);
        const auto next_cat = is_next
            ? ((current + 1U) % model::kCheatItemCategoryCount)
            : ((current + model::kCheatItemCategoryCount - 1U) %
               model::kCheatItemCategoryCount);
        item_category_ = static_cast<model::CheatItemCategory>(next_cat);
        rebuild_filtered_items(true);
        reset_repeat();
        clear_notice();
        return CheatMenuCommand::none;
    }

    if (party_members_.size() <= 1U) {
        return CheatMenuCommand::none;
    }
    const auto next_member = is_next
        ? ((selected_member_index_ + 1U) % party_members_.size())
        : (selected_member_index_ == 0U
               ? party_members_.size() - 1U
               : selected_member_index_ - 1U);
    if (has_pending_changes()) {
        begin_discard_confirmation(DiscardTarget::switch_member, tab_, next_member);
        return CheatMenuCommand::none;
    }
    requested_member_index_ = next_member;
    reset_repeat();
    clear_notice();
    return CheatMenuCommand::select_member;
}

CheatMenuCommand CheatMenuController::handle_back() {
    if (focus_ == CheatMenuFocus::content) {
        const auto target = tab_has_sub_bar(tab_)
            ? DiscardTarget::focus_sub_bar
            : DiscardTarget::focus_tab;
        if (has_pending_changes()) {
            begin_discard_confirmation(target);
            return CheatMenuCommand::none;
        }
        focus_ = tab_has_sub_bar(tab_) ? CheatMenuFocus::sub_bar : CheatMenuFocus::tab;
        reset_repeat();
        clear_notice();
        return CheatMenuCommand::none;
    }
    if (focus_ == CheatMenuFocus::sub_bar) {
        if (has_pending_changes()) {
            begin_discard_confirmation(DiscardTarget::focus_tab);
            return CheatMenuCommand::none;
        }
        focus_ = CheatMenuFocus::tab;
        reset_repeat();
        clear_notice();
        return CheatMenuCommand::none;
    }
    if (has_pending_changes()) {
        begin_discard_confirmation(DiscardTarget::close);
        return CheatMenuCommand::none;
    }
    return CheatMenuCommand::close;
}

CheatMenuCommand CheatMenuController::handle_tab_layer_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (is_repeat) {
        return CheatMenuCommand::none;
    }
    if (translated_key == down || is_confirm_key(translated_key)) {
        if (tab_has_sub_bar(tab_)) {
            focus_ = CheatMenuFocus::sub_bar;
            reset_repeat();
            clear_notice();
        } else {
            static_cast<void>(enter_content_first_row());
        }
        return CheatMenuCommand::none;
    }
    return CheatMenuCommand::none;
}

CheatMenuCommand CheatMenuController::handle_sub_bar_layer_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (is_repeat) {
        return CheatMenuCommand::none;
    }
    if (translated_key == up) {
        focus_ = CheatMenuFocus::tab;
        reset_repeat();
        clear_notice();
        return CheatMenuCommand::none;
    }
    if (translated_key == down || is_confirm_key(translated_key)) {
        static_cast<void>(enter_content_first_row());
        return CheatMenuCommand::none;
    }
    return CheatMenuCommand::none;
}

void CheatMenuController::begin_discard_confirmation(
    const DiscardTarget target,
    const CheatMenuTab target_tab,
    const std::size_t target_member) {
    modal_ = CheatMenuModal::confirm_discard;
    discard_target_ = target;
    discard_tab_ = target_tab;
    discard_member_ = target_member;
    modal_title_ = u8"尚有未套用修改";
    modal_line1_ = u8"目前尚有未套用的修改。";
    modal_line2_ = u8"是否放棄這些修改？";
    reset_repeat();
}

void CheatMenuController::begin_action_confirmation(
    const CheatMenuAction action,
    std::u8string title,
    std::u8string line1,
    std::u8string line2) {
    modal_ = CheatMenuModal::confirm_action;
    pending_action_ = action;
    modal_title_ = std::move(title);
    modal_line1_ = std::move(line1);
    modal_line2_ = std::move(line2);
    reset_repeat();
}

CheatMenuCommand CheatMenuController::execute_discard_target() {
    const auto target = discard_target_;
    const auto next_tab = discard_tab_;
    const auto next_member = discard_member_;
    discard_target_ = DiscardTarget::none;
    modal_ = CheatMenuModal::none;
    discard_draft();
    clear_notice();
    switch (target) {
    case DiscardTarget::close:
        return CheatMenuCommand::close;
    case DiscardTarget::focus_tab:
        focus_ = CheatMenuFocus::tab;
        return CheatMenuCommand::none;
    case DiscardTarget::focus_sub_bar:
        focus_ = CheatMenuFocus::sub_bar;
        return CheatMenuCommand::none;
    case DiscardTarget::switch_tab:
        tab_ = next_tab;
        focus_ = CheatMenuFocus::tab;
        return CheatMenuCommand::none;
    case DiscardTarget::switch_member:
        requested_member_index_ = next_member;
        return CheatMenuCommand::select_member;
    case DiscardTarget::full_heal_action:
        begin_action_confirmation(
            CheatMenuAction::full_heal,
            u8"確認全隊回滿",
            u8"僅處理現時隊員：生命、內力、體力回滿，",
            u8"內傷及中毒清零。");
        return CheatMenuCommand::none;
    case DiscardTarget::none:
        return CheatMenuCommand::none;
    }
    return CheatMenuCommand::none;
}

void CheatMenuController::adjust_current_attribute(
    const std::uint8_t translated_key,
    const bool is_repeat) noexcept {
    if (attr_cursor_ < 1U) {
        return;
    }
    const auto attr = model::kCheatAttributes[attr_cursor_ - 1U];
    const auto bounds = model::cheat_attribute_bounds(
        attr, new_game_plus_, draft_role_.maximum_hp, draft_role_.maximum_mp);
    if (is_repeat && last_adjust_key_ == translated_key) {
        ++hold_repeat_count_;
    } else {
        last_adjust_key_ = translated_key;
        hold_repeat_count_ = 0U;
    }
    const auto step = repeat_step_for_span(bounds.span(), is_repeat, hold_repeat_count_);
    if (step <= 0) {
        return;
    }
    const auto current = model::role_attribute_value(draft_role_, attr);
    const bool increase = translated_key == input::legacy_key::right;
    std::int64_t next = current;
    if (increase) {
        if (current >= bounds.maximum) {
            // Preserve untouched values above menu maximum; never push further up.
            return;
        }
        if (current < bounds.minimum) {
            next = bounds.minimum;
        } else {
            const auto room = bounds.maximum - current;
            next = step >= room ? bounds.maximum : current + step;
        }
    } else {
        if (current <= bounds.minimum) {
            return;
        }
        if (current > bounds.maximum) {
            next = bounds.maximum;
        } else {
            const auto room = current - bounds.minimum;
            next = step >= room ? bounds.minimum : current - step;
        }
    }
    model::set_role_attribute_value(draft_role_, attr, next);
    if (attr == model::CheatAttribute::maximum_hp && draft_role_.hp > draft_role_.maximum_hp) {
        draft_role_.hp = draft_role_.maximum_hp;
    } else if (attr == model::CheatAttribute::maximum_mp && draft_role_.mp > draft_role_.maximum_mp) {
        draft_role_.mp = draft_role_.maximum_mp;
    }
    clear_notice();
}

void CheatMenuController::adjust_silver(
    const std::uint8_t translated_key,
    const bool is_repeat) noexcept {
    const model::CheatValueBounds bounds{model::kCheatSilverMin, model::kCheatSilverMax};
    if (is_repeat && last_adjust_key_ == translated_key) {
        ++hold_repeat_count_;
    } else {
        last_adjust_key_ = translated_key;
        hold_repeat_count_ = 0U;
    }
    const auto step = repeat_step_for_span(bounds.span(), is_repeat, hold_repeat_count_);
    if (step <= 0) {
        return;
    }
    const bool increase = translated_key == input::legacy_key::right;
    if (increase) {
        if (draft_silver_ >= bounds.maximum) {
            return;
        }
        if (draft_silver_ < bounds.minimum) {
            draft_silver_ = bounds.minimum;
        } else {
            const auto room = bounds.maximum - draft_silver_;
            draft_silver_ = step >= room ? bounds.maximum : draft_silver_ + step;
        }
    } else {
        if (draft_silver_ <= bounds.minimum) {
            return;
        }
        if (draft_silver_ > bounds.maximum) {
            draft_silver_ = bounds.maximum;
        } else {
            const auto room = draft_silver_ - bounds.minimum;
            draft_silver_ = step >= room ? bounds.minimum : draft_silver_ - step;
        }
    }
    clear_notice();
}

CheatMenuCommand CheatMenuController::handle_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;

    if (modal_ != CheatMenuModal::none) {
        if (translated_key == page_up || translated_key == page_down) {
            return CheatMenuCommand::none;
        }
        if (modal_ == CheatMenuModal::magic_slot_actions ||
            modal_ == CheatMenuModal::edit_magic_level ||
            modal_ == CheatMenuModal::select_magic ||
            modal_ == CheatMenuModal::confirm_magic_full) {
            return handle_magic_modal_key(translated_key, is_repeat);
        }
        if (modal_ == CheatMenuModal::edit_item_quantity) {
            if (translated_key == left || translated_key == right ||
                translated_key == up || translated_key == down) {
                adjust_item_quantity(translated_key);
                return CheatMenuCommand::none;
            }
            if (is_repeat) {
                return CheatMenuCommand::none;
            }
            if (translated_key == escape) {
                modal_ = CheatMenuModal::none;
                reset_repeat();
                return CheatMenuCommand::none;
            }
            if (is_confirm_key(translated_key)) {
                if (editing_item_draft_ == editing_item_original_) {
                    modal_ = CheatMenuModal::none;
                    reset_repeat();
                    return CheatMenuCommand::none;
                }
                if (editing_item_draft_ == 0 && !editing_item_in_use_reason_.empty()) {
                    modal_ = CheatMenuModal::none;
                    show_notice(editing_item_in_use_reason_, true);
                    reset_repeat();
                    return CheatMenuCommand::none;
                }
                if (model::cheat_item_requires_story_warning(editing_item_category_)) {
                    modal_ = CheatMenuModal::confirm_story_item;
                    pending_action_ = CheatMenuAction::apply_item_edit;
                    modal_title_ = editing_item_category_ == model::CheatItemCategory::heavenly_book
                        ? u8"天書劇情警告"
                        : u8"劇情物品警告";
                    modal_line1_ = editing_item_category_ == model::CheatItemCategory::heavenly_book
                        ? u8"增減天書可能影響劇情進度，確定要修改嗎？"
                        : u8"「其他」含劇情物品，增減可能影響劇情。";
                    std::u8string preview = editing_item_name_;
                    preview.append(u8"：");
                    preview.append(to_utf8_decimal(editing_item_original_));
                    preview.append(u8" -> ");
                    preview.append(to_utf8_decimal(editing_item_draft_));
                    modal_line2_ = std::move(preview);
                    reset_repeat();
                    return CheatMenuCommand::none;
                }
                modal_ = CheatMenuModal::none;
                reset_repeat();
                return CheatMenuCommand::apply_item_edit;
            }
            return CheatMenuCommand::none;
        }
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        if (translated_key == escape) {
            modal_ = CheatMenuModal::none;
            pending_action_ = CheatMenuAction::none;
            discard_target_ = DiscardTarget::none;
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key)) {
            if (modal_ == CheatMenuModal::confirm_discard) {
                return execute_discard_target();
            }
            if (modal_ == CheatMenuModal::confirm_story_item) {
                modal_ = CheatMenuModal::none;
                pending_action_ = CheatMenuAction::none;
                return CheatMenuCommand::apply_item_edit;
            }
            if (modal_ == CheatMenuModal::confirm_action) {
                const auto action = pending_action_;
                modal_ = CheatMenuModal::none;
                pending_action_ = CheatMenuAction::none;
                switch (action) {
                case CheatMenuAction::full_heal:
                    return CheatMenuCommand::apply_full_heal;
                case CheatMenuAction::fill_silver:
                    return CheatMenuCommand::apply_fill_silver;
                case CheatMenuAction::apply_role_edits:
                    return CheatMenuCommand::apply_role_edits;
                case CheatMenuAction::apply_silver_edit:
                    return CheatMenuCommand::apply_silver_edit;
                case CheatMenuAction::apply_item_edit:
                    return CheatMenuCommand::apply_item_edit;
                case CheatMenuAction::fill_practice_exp:
                    return CheatMenuCommand::apply_fill_practice_exp;
                case CheatMenuAction::upgrade_all_magics_10:
                    return CheatMenuCommand::apply_upgrade_all_magics_10;
                case CheatMenuAction::apply_magic_level:
                    return CheatMenuCommand::apply_magic_level;
                case CheatMenuAction::add_magic:
                    return CheatMenuCommand::apply_add_magic;
                case CheatMenuAction::replace_magic:
                    return CheatMenuCommand::apply_replace_magic;
                case CheatMenuAction::remove_magic:
                    return CheatMenuCommand::apply_remove_magic;
                case CheatMenuAction::apply_battle_assist:
                    return CheatMenuCommand::apply_battle_assist;
                case CheatMenuAction::none:
                    return CheatMenuCommand::none;
                }
            }
            if (modal_ == CheatMenuModal::confirm_no_save_backup) {
                modal_ = CheatMenuModal::none;
                return CheatMenuCommand::confirm_without_backup;
            }
        }
        return CheatMenuCommand::none;
    }

    if (page_up == translated_key || page_down == translated_key) {
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        return handle_l1_r1(translated_key == page_down);
    }

    if (translated_key == escape) {
        if (is_repeat) {
            return CheatMenuCommand::none;
        }
        return handle_back();
    }

    if (focus_ == CheatMenuFocus::tab) {
        return handle_tab_layer_key(translated_key, is_repeat);
    }

    if (focus_ == CheatMenuFocus::sub_bar) {
        return handle_sub_bar_layer_key(translated_key, is_repeat);
    }

    if (tab_ == CheatMenuTab::attributes) {
        if (translated_key == up) {
            if (attr_cursor_ > 0U) {
                --attr_cursor_;
                ensure_attr_scroll_visible();
            } else if (!is_repeat) {
                focus_ = CheatMenuFocus::sub_bar;
            }
            reset_repeat();
            return CheatMenuCommand::none;
        }
        if (translated_key == down) {
            if (attr_cursor_ + 1U < kAttributeRowCount) {
                ++attr_cursor_;
                ensure_attr_scroll_visible();
            }
            reset_repeat();
            return CheatMenuCommand::none;
        }
        if (translated_key == left || translated_key == right) {
            if (attr_cursor_ >= 1U) {
                adjust_current_attribute(translated_key, is_repeat);
            }
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key) && !is_repeat) {
            if (attr_cursor_ == 0U) {
                if (has_role_changes()) {
                    begin_discard_confirmation(DiscardTarget::full_heal_action);
                    return CheatMenuCommand::none;
                }
                begin_action_confirmation(
                    CheatMenuAction::full_heal,
                    u8"確認全隊回滿",
                    u8"僅處理現時隊員：生命、內力、體力回滿，",
                    u8"內傷及中毒清零。");
                return CheatMenuCommand::none;
            }
            if (has_role_changes()) {
                return CheatMenuCommand::apply_role_edits;
            }
            return CheatMenuCommand::none;
        }
        return CheatMenuCommand::none;
    }

    if (tab_ == CheatMenuTab::items) {
        if (filtered_item_indices_.empty()) {
            focus_ = CheatMenuFocus::sub_bar;
            item_index_ = 0U;
            return CheatMenuCommand::none;
        }

        if (translated_key == up) {
            if (item_index_ > 0U) {
                --item_index_;
            } else if (!is_repeat) {
                focus_ = CheatMenuFocus::sub_bar;
            }
            return CheatMenuCommand::none;
        }
        if (translated_key == down) {
            if (item_index_ + 1U < filtered_item_indices_.size()) {
                ++item_index_;
            }
            return CheatMenuCommand::none;
        }
        if (translated_key == left) {
            if (filtered_item_indices_.size() <= 1U) {
                return CheatMenuCommand::none;
            }
            const auto page = item_index_ / kItemsPerPage;
            const auto row = item_index_ % kItemsPerPage;
            if (page > 0U) {
                item_index_ = (page - 1U) * kItemsPerPage + row;
            } else if (!is_repeat) {
                if (item_index_ > 0U) {
                    item_index_ = 0U;
                } else {
                    focus_ = CheatMenuFocus::sub_bar;
                }
            }
            return CheatMenuCommand::none;
        }
        if (translated_key == right) {
            if (filtered_item_indices_.size() <= 1U) {
                return CheatMenuCommand::none;
            }
            const auto page = item_index_ / kItemsPerPage;
            const auto row = item_index_ % kItemsPerPage;
            const auto total_pages = item_page_count();
            if (page + 1U < total_pages) {
                item_index_ = std::min(
                    (page + 1U) * kItemsPerPage + row,
                    filtered_item_indices_.size() - 1U);
            } else if (item_index_ + 1U < filtered_item_indices_.size()) {
                item_index_ = filtered_item_indices_.size() - 1U;
            }
            return CheatMenuCommand::none;
        }
        if (is_confirm_key(translated_key) && !is_repeat) {
            const auto* entry = filtered_item_at(item_index_);
            if (entry == nullptr) {
                return CheatMenuCommand::none;
            }
            editing_item_id_ = entry->item_id;
            editing_item_name_ = entry->name;
            editing_item_category_ = entry->category;
            editing_item_original_ = entry->quantity;
            editing_item_draft_ = entry->quantity;
            editing_item_in_use_reason_ = entry->in_use_reason;
            modal_ = CheatMenuModal::edit_item_quantity;
            clear_notice();
            reset_repeat();
            return CheatMenuCommand::none;
        }
        return CheatMenuCommand::none;
    }

    if (tab_ == CheatMenuTab::magics) {
        return handle_magic_tab_key(translated_key, is_repeat);
    }

    if (tab_ == CheatMenuTab::assist) {
        return handle_assist_tab_key(translated_key, is_repeat);
    }

    // Silver tab (content layer)
    if (translated_key == up) {
        if (silver_cursor_ > 0U) {
            --silver_cursor_;
        } else if (!is_repeat) {
            if (has_pending_changes()) {
                begin_discard_confirmation(DiscardTarget::focus_tab);
                return CheatMenuCommand::none;
            }
            focus_ = CheatMenuFocus::tab;
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (translated_key == down) {
        if (silver_cursor_ == 0U) {
            silver_cursor_ = 1U;
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (translated_key == left || translated_key == right) {
        if (silver_cursor_ == 0U) {
            adjust_silver(translated_key, is_repeat);
        }
        return CheatMenuCommand::none;
    }
    if (is_confirm_key(translated_key) && !is_repeat) {
        if (silver_cursor_ == 1U) {
            if (original_silver_ >= model::kCheatSilverMax) {
                show_notice(u8"目前銀兩已達30000以上，不會減少", false);
                return CheatMenuCommand::none;
            }
            std::u8string preview = u8"銀兩：";
            preview.append(to_utf8_decimal(original_silver_));
            preview.append(u8" -> ");
            preview.append(to_utf8_decimal(model::kCheatSilverMax));
            begin_action_confirmation(
                CheatMenuAction::fill_silver,
                u8"確認一鍵補滿銀兩",
                std::move(preview),
                u8"按確認後套用至目前遊戲。");
            return CheatMenuCommand::none;
        }
        if (has_silver_changes()) {
            return CheatMenuCommand::apply_silver_edit;
        }
    }
    return CheatMenuCommand::none;
}

CheatMenuCommand CheatMenuController::handle_assist_tab_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (translated_key == up) {
        if (assist_cursor_ > 0U) {
            --assist_cursor_;
        } else if (!is_repeat) {
            focus_ = CheatMenuFocus::tab;
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (translated_key == down) {
        if (assist_cursor_ + 1U < kAssistRowCount) {
            ++assist_cursor_;
        }
        reset_repeat();
        return CheatMenuCommand::none;
    }
    if (is_repeat) {
        return CheatMenuCommand::none;
    }
    const bool is_left = translated_key == left;
    const bool is_right = translated_key == right;
    const bool is_confirm = is_confirm_key(translated_key);
    if (!is_left && !is_right && !is_confirm) {
        return CheatMenuCommand::none;
    }

    auto next = battle_assist_.normalized();
    auto toggle_bool = [&](bool& field) {
        if (is_right) {
            field = true;
        } else if (is_left) {
            field = false;
        } else {
            field = !field;
        }
    };
    switch (assist_cursor_) {
    case 0U: toggle_bool(next.invincible); break;
    case 1U: toggle_bool(next.lock_mp); break;
    case 2U: toggle_bool(next.lock_physical_power); break;
    case 3U: toggle_bool(next.one_hit_kill); break;
    case 4U:
        if (is_right) {
            next.exp_multiplier = model::BattleAssistConfig::step_exp_multiplier(
                next.exp_multiplier, 1);
        } else if (is_left) {
            next.exp_multiplier = model::BattleAssistConfig::step_exp_multiplier(
                next.exp_multiplier, -1);
        } else {
            next.exp_multiplier = model::BattleAssistConfig::cycle_exp_multiplier(
                next.exp_multiplier);
        }
        break;
    default:
        return CheatMenuCommand::none;
    }
    if (next == battle_assist_.normalized()) {
        return CheatMenuCommand::none;
    }
    requested_battle_assist_ = next;
    clear_notice();
    reset_repeat();
    return CheatMenuCommand::apply_battle_assist;
}

}  // namespace openlegend::ui
