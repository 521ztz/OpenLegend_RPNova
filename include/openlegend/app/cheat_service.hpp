#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/model/battle_assist.hpp"
#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/model/practice.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/asset_fingerprints.hpp"

namespace openlegend::app {

enum class CheatBackupStatus : std::uint8_t {
    created,
    no_saves_found,
    failed,
};

struct CheatBackupOptions {
    std::filesystem::path backup_root;
    std::size_t retention_count{model::kCheatBackupRetentionCount};
    std::function<std::chrono::system_clock::time_point()> clock;
    std::function<bool(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string& error)>
        copy_file_override;
    std::function<bool(
        const std::filesystem::path& directory,
        std::uint64_t required_bytes,
        std::string& error)>
        space_check_override;
};

struct CheatBackupResult {
    CheatBackupStatus status{CheatBackupStatus::failed};
    std::filesystem::path backup_dir;
    std::size_t file_count{};
    std::string detail;
};

struct CheatValidationContext {
    const model::RangerState* baseline{};
    const persistence::AssetFingerprints* fingerprints{};
};

struct CheatRoleEdit {
    model::CheatAttribute attribute{model::CheatAttribute::level};
    std::int64_t value{};

    NODISCARD bool operator==(const CheatRoleEdit&) const = default;
};

struct CheatItemUsage {
    std::size_t role_index{};
    std::u8string role_name;
    bool equipped{};
    bool practicing{};
};

struct CheatItemCatalogEntry {
    std::int16_t item_id{};
    model::CheatItemCategory category{model::CheatItemCategory::other};
    std::u8string name;
    std::int64_t quantity{};
    std::optional<CheatItemUsage> usage;
};

struct CheatMagicCatalogEntry {
    std::int16_t magic_id{};
    std::u8string name;
};

enum class CheatPracticeFillStatus : std::uint8_t {
    ready,
    no_manual,
    already_full,
    cannot_calculate,
    exceeds_legacy_limit,
};

struct CheatPracticeFillInfo {
    CheatPracticeFillStatus status{CheatPracticeFillStatus::no_manual};
    std::u8string manual_name;
    std::int64_t current_experience{};
    std::int64_t required_experience{};
    std::u8string reason;
};

struct CheatApplyResult {
    bool ok{};
    bool changed{};
    std::string error;
};

inline constexpr std::string_view kCheatBackupManifestFileName = "backup_manifest.txt";

NODISCARD std::filesystem::path default_cheat_backup_root(
    const std::filesystem::path& save_root);

NODISCARD CheatBackupResult create_cheat_backup(
    const std::filesystem::path& save_root,
    const CheatBackupOptions& options = {});

NODISCARD std::int64_t current_item_count(
    const model::RuntimeRangerHeader& header,
    std::int16_t item_id) noexcept;

NODISCARD std::int64_t current_silver(const model::RuntimeRangerHeader& header) noexcept;

NODISCARD std::optional<CheatItemUsage> find_item_usage(
    const model::RuntimeRangerState& ranger,
    std::int16_t item_id);

NODISCARD std::u8string format_item_in_use_reason(const CheatItemUsage& usage);

NODISCARD std::vector<CheatItemCatalogEntry> build_cheat_item_catalog(
    const model::RuntimeRangerState& ranger);

NODISCARD bool is_valid_cheat_magic(
    const model::RuntimeRangerState& ranger,
    std::int16_t magic_id);

NODISCARD std::vector<CheatMagicCatalogEntry> build_cheat_magic_catalog(
    const model::RuntimeRangerState& ranger);

NODISCARD std::size_t learned_magic_count(const model::RoleState& role) noexcept;

NODISCARD bool role_has_magic(
    const model::RoleState& role,
    std::int16_t magic_id) noexcept;

NODISCARD std::optional<std::size_t> first_empty_magic_slot(
    const model::RoleState& role) noexcept;

NODISCARD CheatPracticeFillInfo evaluate_practice_fill(
    const model::RuntimeRangerState& ranger,
    std::size_t role_index,
    const model::PracticeRules& practice_rules,
    bool new_game_plus);

NODISCARD CheatApplyResult apply_fill_practice_experience(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    const model::PracticeRules& practice_rules,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_upgrade_all_magics_to_10(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_magic_slot_level(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::size_t slot_index,
    std::int64_t target_level,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_add_magic(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::int16_t magic_id,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_replace_magic(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::size_t slot_index,
    std::int16_t magic_id,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_remove_magic(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::size_t slot_index,
    const CheatValidationContext& context);

NODISCARD bool is_party_member(
    const model::RuntimeRangerHeader& header,
    std::size_t role_index) noexcept;

NODISCARD bool validate_snapshot_for_current_format(
    const model::RuntimeGameSnapshot& candidate,
    const CheatValidationContext& context,
    std::string& error);

NODISCARD CheatApplyResult apply_party_full_heal(
    model::RuntimeGameSnapshot& snapshot,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_battle_assist_party_fill(
    model::RuntimeGameSnapshot& snapshot,
    const model::BattleAssistConfig& locks_to_apply,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_silver(
    model::RuntimeGameSnapshot& snapshot,
    std::int64_t target_amount,
    bool fill_to_max_mode,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_item_quantity(
    model::RuntimeGameSnapshot& snapshot,
    std::int16_t item_id,
    std::int64_t target_amount,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_role_edits(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::span<const CheatRoleEdit> edits,
    const CheatValidationContext& context);

}  // namespace openlegend::app
