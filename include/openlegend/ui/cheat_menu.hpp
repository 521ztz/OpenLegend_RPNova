#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/model/role_state.hpp"

namespace openlegend::ui {

enum class CheatMenuTab : std::uint8_t {
    attributes = 0,
    silver = 1,
    count = 2,
};

enum class CheatMenuModal : std::uint8_t {
    none = 0,
    confirm_discard,
    confirm_action,
    confirm_no_save_backup,
};

enum class CheatMenuAction : std::uint8_t {
    none = 0,
    full_heal,
    fill_silver,
    apply_role_edits,
    apply_silver_edit,
};

enum class CheatMenuCommand : std::uint8_t {
    none = 0,
    close,
    select_member,
    apply_full_heal,
    apply_role_edits,
    apply_silver_edit,
    apply_fill_silver,
    confirm_without_backup,
};

struct CheatPartyMemberEntry {
    std::size_t role_index{};
    std::u8string name;
};

struct CheatRoleEditEntry {
    model::CheatAttribute attribute{model::CheatAttribute::level};
    std::int64_t value{};

    NODISCARD bool operator==(const CheatRoleEditEntry&) const = default;
};

class CheatMenuController {
public:
    static constexpr std::size_t kVisibleAttributeRows = 8U;
    static constexpr std::size_t kAttributeRowCount = 1U + model::kCheatAttributeCount;  // full heal + 23 attrs

    void open(
        std::vector<CheatPartyMemberEntry> party_members,
        std::size_t selected_member_index,
        const model::RoleState& role,
        std::int64_t silver,
        bool new_game_plus);

    void set_member_role(
        std::size_t selected_member_index,
        const model::RoleState& role);

    void sync_after_apply(
        const model::RoleState& role,
        std::int64_t silver);

    void show_notice(std::u8string text, bool is_error = false);

    void clear_notice() noexcept;

    void request_no_save_backup_confirmation(CheatMenuAction pending_action);

    void reset_repeat() noexcept;

    NODISCARD CheatMenuCommand handle_key(
        std::uint8_t translated_key,
        bool is_repeat = false);

    NODISCARD CheatMenuTab tab() const noexcept { return tab_; }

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

    // 0 = party selector row at top, 1 = full heal, 2..24 = attributes
    NODISCARD std::size_t attr_cursor() const noexcept { return attr_cursor_; }

    NODISCARD std::size_t attr_scroll() const noexcept { return attr_scroll_; }

    // 0 = adjust silver, 1 = fill silver to 30000
    NODISCARD std::size_t silver_cursor() const noexcept { return silver_cursor_; }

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
        switch_tab,
        switch_member,
        full_heal_action,
    };

    void ensure_attr_scroll_visible() noexcept;

    void discard_draft() noexcept;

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

    CheatMenuTab tab_{CheatMenuTab::attributes};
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

    std::size_t attr_cursor_{};
    std::size_t attr_scroll_{};
    std::size_t silver_cursor_{};

    std::uint8_t last_adjust_key_{};
    std::uint32_t hold_repeat_count_{};

    std::u8string status_notice_;
    bool status_is_error_{};
    std::u8string modal_title_;
    std::u8string modal_line1_;
    std::u8string modal_line2_;
};

}  // namespace openlegend::ui
