#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/model/cheat_limits.hpp"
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

NODISCARD std::int64_t current_silver(const model::RuntimeRangerHeader& header) noexcept;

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

NODISCARD CheatApplyResult apply_silver(
    model::RuntimeGameSnapshot& snapshot,
    std::int64_t target_amount,
    bool fill_to_max_mode,
    const CheatValidationContext& context);

NODISCARD CheatApplyResult apply_role_edits(
    model::RuntimeGameSnapshot& snapshot,
    std::size_t role_index,
    std::span<const CheatRoleEdit> edits,
    const CheatValidationContext& context);

}  // namespace openlegend::app
