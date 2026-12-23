#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/model/battle_assist.hpp"
#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/model/role_state.hpp"

namespace openlegend::ui {

enum class CheatMenuTab : std::uint8_t {
    attributes = 0,
    silver = 1,
    items = 2,
    magics = 3,
    assist = 4,
    count = 5,
};

enum class CheatMenuFocus : std::uint8_t {
    tab = 0,
    sub_bar = 1,
    content = 2,
};

enum class CheatMenuModal : std::uint8_t {
    none = 0,
    confirm_discard,
    confirm_action,
    confirm_no_save_backup,
    edit_item_quantity,
    confirm_story_item,
    magic_slot_actions,
    edit_magic_level,
    select_magic,
    confirm_magic_full,
};

enum class CheatMenuAction : std::uint8_t {
    none = 0,
    full_heal,
    fill_silver,
    apply_role_edits,
    apply_silver_edit,
    apply_item_edit,
    fill_practice_exp,
    upgrade_all_magics_10,
    apply_magic_level,
    add_magic,
    replace_magic,
    remove_magic,
    apply_battle_assist,
};

enum class CheatMenuCommand : std::uint8_t {
    none = 0,
    close,
    select_member,
    apply_full_heal,
    apply_role_edits,
    apply_silver_edit,
    apply_fill_silver,
    apply_item_edit,
    apply_fill_practice_exp,
    apply_upgrade_all_magics_10,
    apply_magic_level,
    apply_add_magic,
    apply_replace_magic,
    apply_remove_magic,
    apply_battle_assist,
    confirm_without_backup,
};

struct CheatPartyMemberEntry {
    std::size_t role_index{};
    std::u8string name;
};

struct CheatItemEntry {
    std::int16_t item_id{};
    model::CheatItemCategory category{model::CheatItemCategory::other};
    std::u8string name;
    std::int64_t quantity{};
    bool in_use{};
    bool equipped{};
    bool practicing{};
    std::u8string in_use_reason;
};

struct CheatRoleEditEntry {
    model::CheatAttribute attribute{model::CheatAttribute::level};
    std::int64_t value{};

    NODISCARD bool operator==(const CheatRoleEditEntry&) const = default;
};

struct CheatMagicCatalogItem {
    std::int16_t magic_id{};
    std::u8string name;
};

struct CheatPracticeStatusView {
    bool ready{};
    std::u8string manual_name;
    std::int64_t current_experience{};
    std::int64_t required_experience{};
    std::u8string reason;
};

class CheatMenuController {
public:
    static constexpr std::size_t kVisibleAttributeRows = 8U;
    static constexpr std::size_t kAttributeRowCount = 1U + model::kCheatAttributeCount;  // full heal + 23 attrs
    static constexpr std::size_t kItemsPerPage = 8U;
    static constexpr std::size_t kVisibleMagicRows = 8U;
    static constexpr std::size_t kMagicRowCount = 2U + model::role_word::magic_count;  // fill practice + upgrade all 10 + 10 slots
    static constexpr std::size_t kMagicsPerPage = 8U;
    static constexpr std::size_t kAssistRowCount = 5U;

    void open(
        std::vector<CheatPartyMemberEntry> party_members,
        std::size_t selected_member_index,
        const model::RoleState& role,
        std::int64_t silver,
        bool new_game_plus,
        std::vector<CheatItemEntry> items = {},
        std::vector<CheatMagicCatalogItem> magics = {},
        CheatPracticeStatusView practice_status = {},
        model::BattleAssistConfig battle_assist = {});

    void set_member_role(
        std::size_t selected_member_index,
        const model::RoleState& role,
        CheatPracticeStatusView practice_status = {});

    void sync_after_apply(
        const model::RoleState& role,
        std::int64_t silver,
        std::vector<CheatItemEntry> items = {},
        std::vector<CheatMagicCatalogItem> magics = {},
        CheatPracticeStatusView practice_status = {},
        model::BattleAssistConfig battle_assist = {});

    void set_battle_assist(const model::BattleAssistConfig& battle_assist) noexcept {
        battle_assist_ = battle_assist.normalized();
        requested_battle_assist_ = battle_assist_;
    }

    NODISCARD const model::BattleAssistConfig& battle_assist() const noexcept {
        return battle_assist_;
    }

    NODISCARD const model::BattleAssistConfig& requested_battle_assist() const noexcept {
        return requested_battle_assist_;
    }

    NODISCARD std::size_t assist_cursor() const noexcept { return assist_cursor_; }

    void show_notice(std::u8string text, bool is_error = false);

    void clear_notice() noexcept;

    void request_no_save_backup_confirmation(CheatMenuAction pending_action);

    void reset_repeat() noexcept;

    void discard_for_immediate_close() noexcept;

    NODISCARD CheatMenuCommand handle_key(
        std::uint8_t translated_key,
        bool is_repeat = false);

    NODISCARD static bool tab_has_sub_bar(CheatMenuTab tab) noexcept {
        return tab != CheatMenuTab::silver && tab != CheatMenuTab::assist;
    }

    NODISCARD bool has_sub_bar() const noexcept {
        return tab_has_sub_bar(tab_);
    }

    NODISCARD CheatMenuTab tab() const noexcept { return tab_; }

    NODISCARD CheatMenuFocus focus() const noexcept { return focus_; }

    NODISCARD bool l1r1_controls_tabs() const noexcept {
        return focus_ == CheatMenuFocus::tab ||
            (!tab_has_sub_bar(tab_) && focus_ == CheatMenuFocus::content);
    }

    NODISCARD bool l1r1_controls_sub_bar() const noexcept {
        return tab_has_sub_bar(tab_) && focus_ != CheatMenuFocus::tab;
    }

    NODISCARD CheatMenuModal modal() const noexcept { return modal_; }

    NODISCARD CheatMenuAction pending_action() const noexcept { return pending_action_; }

    NODISCARD const std::vector<CheatPartyMemberEntry>& party_members() const noexcept {
        return party_members_;
    }

    NODISCARD std::size_t selected_member_index() const noexcept {
        return selected_member_index_;
    }

    NODISCARD std::size_t requested_member_index() const noexcept {
        return requested_member_index_;
    }

    NODISCARD bool new_game_plus() const noexcept { return new_game_plus_; }

    NODISCARD const model::RoleState& original_role() const noexcept { return original_role_; }

    NODISCARD const model::RoleState& draft_role() const noexcept { return draft_role_; }

    NODISCARD std::int64_t original_silver() const noexcept { return original_silver_; }

    NODISCARD std::int64_t draft_silver() const noexcept { return draft_silver_; }

    // 0 = full heal, 1..23 = attributes (0-based content row index)
    NODISCARD std::size_t attr_cursor() const noexcept { return attr_cursor_; }

    NODISCARD std::size_t attr_scroll() const noexcept { return attr_scroll_; }

    // 0 = adjust silver, 1 = fill silver to 30000
    NODISCARD std::size_t silver_cursor() const noexcept { return silver_cursor_; }

    NODISCARD model::CheatItemCategory item_category() const noexcept { return item_category_; }

    NODISCARD bool item_on_category_row() const noexcept {
        return tab_ == CheatMenuTab::items && focus_ == CheatMenuFocus::sub_bar;
    }

    NODISCARD std::size_t item_index() const noexcept { return item_index_; }

    NODISCARD std::size_t filtered_item_count() const noexcept {
        return filtered_item_indices_.size();
    }

    NODISCARD const CheatItemEntry* filtered_item_at(
        std::size_t filtered_idx) const noexcept;

    NODISCARD std::size_t item_page_count() const noexcept;

    NODISCARD std::size_t item_current_page() const noexcept;

    NODISCARD std::int16_t editing_item_id() const noexcept { return editing_item_id_; }

    NODISCARD const std::u8string& editing_item_name() const noexcept {
        return editing_item_name_;
    }

    NODISCARD model::CheatItemCategory editing_item_category() const noexcept {
        return editing_item_category_;
    }

    NODISCARD std::int64_t editing_item_original() const noexcept {
        return editing_item_original_;
    }

    NODISCARD std::int64_t editing_item_draft() const noexcept {
        return editing_item_draft_;
    }

    NODISCARD const std::u8string& editing_item_in_use_reason() const noexcept {
        return editing_item_in_use_reason_;
    }

    // 0 = fill practice exp, 1 = upgrade all to 10, 2..11 = magic slots 0..9 (0-based content row index)
    NODISCARD std::size_t magic_cursor() const noexcept { return magic_cursor_; }

    NODISCARD std::size_t magic_scroll() const noexcept { return magic_scroll_; }

    NODISCARD std::size_t magic_action_cursor() const noexcept { return magic_action_cursor_; }

    NODISCARD std::size_t editing_magic_slot() const noexcept { return editing_magic_slot_; }

    NODISCARD std::int16_t editing_magic_id() const noexcept { return editing_magic_id_; }

    NODISCARD const std::u8string& editing_magic_name() const noexcept {
        return editing_magic_name_;
    }

    NODISCARD std::int64_t editing_magic_original_level() const noexcept {
        return editing_magic_original_level_;
    }

    NODISCARD std::int64_t editing_magic_draft_level() const noexcept {
        return editing_magic_draft_level_;
    }

    NODISCARD std::int64_t editing_magic_original_proficiency() const noexcept {
        return editing_magic_original_proficiency_;
    }

    NODISCARD bool magic_picker_replace() const noexcept { return magic_picker_replace_; }

    NODISCARD std::size_t magic_picker_slot() const noexcept { return magic_picker_slot_; }

    NODISCARD std::size_t magic_picker_index() const noexcept { return magic_picker_index_; }

    NODISCARD std::size_t magic_picker_count() const noexcept { return all_magics_.size(); }

    NODISCARD std::size_t magic_picker_page_count() const noexcept;

    NODISCARD std::size_t magic_picker_current_page() const noexcept;

    NODISCARD const CheatMagicCatalogItem* magic_picker_item_at(
        std::size_t idx) const noexcept;

    NODISCARD std::int16_t selected_picker_magic_id() const noexcept {
        return selected_picker_magic_id_;
    }

    NODISCARD const std::u8string& magic_picker_error() const noexcept {
        return magic_picker_error_;
    }

    NODISCARD const CheatPracticeStatusView& practice_status() const noexcept {
        return practice_status_;
    }

    NODISCARD std::u8string magic_name_for_id(std::int16_t magic_id) const;

    NODISCARD bool role_knows_magic(std::int16_t magic_id) const noexcept;

    NODISCARD std::size_t role_learned_magic_count() const noexcept;

    NODISCARD std::uint32_t hold_repeat_count() const noexcept { return hold_repeat_count_; }

    NODISCARD bool has_role_changes() const noexcept;

    NODISCARD bool has_silver_changes() const noexcept {
        return draft_silver_ != original_silver_;
    }

    NODISCARD bool has_pending_changes() const noexcept;

    NODISCARD std::vector<CheatRoleEditEntry> collect_role_edits() const;

    NODISCARD const std::u8string& status_notice() const noexcept { return status_notice_; }

    NODISCARD bool status_is_error() const noexcept { return status_is_error_; }

    NODISCARD const std::u8string& modal_title() const noexcept { return modal_title_; }

    NODISCARD const std::u8string& modal_line1() const noexcept { return modal_line1_; }

    NODISCARD const std::u8string& modal_line2() const noexcept { return modal_line2_; }

    NODISCARD std::size_t party_member_count() const noexcept { return party_members_.size(); }

    NODISCARD static std::int64_t repeat_step_for_span(
        std::int64_t span,
        bool is_repeat,
        std::uint32_t repeat_count) noexcept;

private:
    enum class DiscardTarget : std::uint8_t {
        none = 0,
        close,
        focus_tab,
        focus_sub_bar,
        switch_tab,
        switch_member,
        full_heal_action,
    };

    void ensure_attr_scroll_visible() noexcept;

    void ensure_magic_scroll_visible() noexcept;

    void discard_draft() noexcept;

    bool enter_content_first_row() noexcept;

    CheatMenuCommand handle_l1_r1(bool is_next);

    CheatMenuCommand handle_back();

    CheatMenuCommand handle_tab_layer_key(std::uint8_t translated_key, bool is_repeat);

    CheatMenuCommand handle_sub_bar_layer_key(std::uint8_t translated_key, bool is_repeat);

    void begin_discard_confirmation(
        DiscardTarget target,
        CheatMenuTab target_tab = CheatMenuTab::attributes,
        std::size_t target_member = 0U);

    void begin_action_confirmation(
        CheatMenuAction action,
        std::u8string title,
        std::u8string line1,
        std::u8string line2);

    CheatMenuCommand execute_discard_target();

    void adjust_current_attribute(std::uint8_t translated_key, bool is_repeat) noexcept;

    void adjust_silver(std::uint8_t translated_key, bool is_repeat) noexcept;

    void rebuild_filtered_items(bool reset_cursor) noexcept;

    void adjust_item_quantity(std::uint8_t translated_key) noexcept;

    void adjust_magic_level(std::uint8_t translated_key) noexcept;

    void open_magic_picker(bool replace, std::size_t slot_index);

    CheatMenuCommand handle_magic_tab_key(std::uint8_t translated_key, bool is_repeat);

    CheatMenuCommand handle_magic_modal_key(std::uint8_t translated_key, bool is_repeat);

    CheatMenuCommand handle_assist_tab_key(std::uint8_t translated_key, bool is_repeat);

    CheatMenuTab tab_{CheatMenuTab::attributes};
    CheatMenuFocus focus_{CheatMenuFocus::tab};
    CheatMenuModal modal_{CheatMenuModal::none};
    CheatMenuAction pending_action_{CheatMenuAction::none};
    DiscardTarget discard_target_{DiscardTarget::none};
    CheatMenuTab discard_tab_{CheatMenuTab::attributes};
    std::size_t discard_member_{};

    std::vector<CheatPartyMemberEntry> party_members_;
    std::size_t selected_member_index_{};
    std::size_t requested_member_index_{};
    model::RoleState original_role_{};
    model::RoleState draft_role_{};
    std::int64_t original_silver_{};
    std::int64_t draft_silver_{};
    bool new_game_plus_{};

    std::vector<CheatItemEntry> all_items_;
    std::vector<std::size_t> filtered_item_indices_;
    model::CheatItemCategory item_category_{model::CheatItemCategory::all};
    std::size_t item_index_{};

    std::int16_t editing_item_id_{};
    std::u8string editing_item_name_;
    model::CheatItemCategory editing_item_category_{model::CheatItemCategory::other};
    std::int64_t editing_item_original_{};
    std::int64_t editing_item_draft_{};
    std::u8string editing_item_in_use_reason_;

    std::size_t attr_cursor_{};
    std::size_t attr_scroll_{};
    std::size_t silver_cursor_{};
    std::size_t assist_cursor_{};
    model::BattleAssistConfig battle_assist_{};
    model::BattleAssistConfig requested_battle_assist_{};

    std::vector<CheatMagicCatalogItem> all_magics_;
    CheatPracticeStatusView practice_status_{};
    std::size_t magic_cursor_{};
    std::size_t magic_scroll_{};
    std::size_t magic_action_cursor_{};
    std::size_t editing_magic_slot_{};
    std::int16_t editing_magic_id_{};
    std::u8string editing_magic_name_;
    std::int64_t editing_magic_original_level_{1};
    std::int64_t editing_magic_draft_level_{1};
    std::int64_t editing_magic_original_proficiency_{};
    bool magic_picker_replace_{};
    std::size_t magic_picker_slot_{};
    std::size_t magic_picker_index_{};
    std::int16_t selected_picker_magic_id_{};
    std::u8string magic_picker_error_;

    std::uint8_t last_adjust_key_{};
    std::uint32_t hold_repeat_count_{};

    std::u8string status_notice_;
    bool status_is_error_{};
    std::u8string modal_title_;
    std::u8string modal_line1_;
    std::u8string modal_line2_;
};

}  // namespace openlegend::ui
