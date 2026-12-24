#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/text/game_text.hpp"

namespace openlegend::ui {

inline constexpr std::uint16_t kSaveSlotCount =
    static_cast<std::uint16_t>(persistence::kNumberedSaveSlotCount);
inline constexpr std::uint16_t kSaveListPageSize = 8U;
inline constexpr std::uint16_t kSaveListPageCount =
    (kSaveSlotCount + kSaveListPageSize - 1U) / kSaveListPageSize;

enum class SaveListMode {
    load,
    save,
    inherit,
    save_completion,
};

enum class SaveListEntryState {
    hidden,
    empty,
    ready,
    damaged,
};

struct SaveListEntry {
    std::uint16_t slot{};
    SaveListEntryState state{SaveListEntryState::empty};
    std::vector<std::uint8_t> protagonist_name;
    std::int64_t level{};
    // 存档所在周目；原版格式存档为1。
    std::int64_t playthrough{1};
    text::GameText location;
    std::string saved_at;
};

NODISCARD constexpr std::uint16_t save_list_page(
    const std::uint16_t selection) noexcept {
    return static_cast<std::uint16_t>(selection / kSaveListPageSize);
}

constexpr void move_load_list_down(
    bool& autosave_selected, std::uint16_t& selection) noexcept {
    if (autosave_selected) {
        autosave_selected = false;
        selection = static_cast<std::uint16_t>(save_list_page(selection) * kSaveListPageSize);
        return;
    }
    selection = selection + 1U == kSaveSlotCount
        ? 0U
        : static_cast<std::uint16_t>(selection + 1U);
}

constexpr void move_load_list_up(
    bool& autosave_selected, std::uint16_t& selection) noexcept {
    if (autosave_selected) {
        autosave_selected = false;
        selection = static_cast<std::uint16_t>(kSaveSlotCount - 1U);
        return;
    }
    if (selection == 0U) {
        autosave_selected = true;
        return;
    }
    selection = static_cast<std::uint16_t>(selection - 1U);
}

constexpr void move_load_list_page_down(
    const bool autosave_selected, std::uint16_t& selection) noexcept {
    if (autosave_selected) {
        const auto page = save_list_page(selection);
        if (page + 1U < kSaveListPageCount) {
            selection = static_cast<std::uint16_t>((page + 1U) * kSaveListPageSize);
        }
        return;
    }
    const auto next = static_cast<std::uint32_t>(selection) + kSaveListPageSize;
    selection = static_cast<std::uint16_t>(
        next < kSaveSlotCount ? next : static_cast<std::uint32_t>(kSaveSlotCount - 1U));
}

constexpr void move_load_list_page_up(
    const bool autosave_selected, std::uint16_t& selection) noexcept {
    if (autosave_selected) {
        const auto page = save_list_page(selection);
        if (page > 0U) {
            selection = static_cast<std::uint16_t>((page - 1U) * kSaveListPageSize);
        }
        return;
    }
    selection = selection < kSaveListPageSize
        ? 0U
        : static_cast<std::uint16_t>(selection - kSaveListPageSize);
}

}  // namespace openlegend::ui
