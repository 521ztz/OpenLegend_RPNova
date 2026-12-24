#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "openlegend/attributes.hpp"
#include "openlegend/persistence/ordinary_slot.hpp"

namespace openlegend::persistence {

enum class AutosaveSource {
    none,
    current,
    previous,
};

enum class AutosaveFailureStep {
    none,
    write_staging,
    verify_staging,
    backup_previous,
    rotate_current_to_previous,
    promote_staging_to_current,
};

class ScopedAutosaveStepFailure final {
public:
    explicit ScopedAutosaveStepFailure(AutosaveFailureStep step) noexcept;
    ~ScopedAutosaveStepFailure();

    ScopedAutosaveStepFailure(const ScopedAutosaveStepFailure&) = delete;
    ScopedAutosaveStepFailure& operator=(const ScopedAutosaveStepFailure&) = delete;

private:
    AutosaveFailureStep previous_{AutosaveFailureStep::none};
};

struct AutosaveLoadResult {
    PersistenceStatus status{PersistenceStatus::ready};
    AutosaveSource source{AutosaveSource::none};
    OrdinarySaveFormat format{OrdinarySaveFormat::legacy};
    std::optional<model::RuntimeGameSnapshot> snapshot;
    std::optional<TomlSaveMetadata> metadata;
    std::filesystem::path path;
    std::string detail;
    bool fell_back_to_previous{};
    bool has_any_files{};

    NODISCARD explicit operator bool() const noexcept {
        return status == PersistenceStatus::ready && snapshot.has_value();
    }
};

NODISCARD std::filesystem::path autosave_directory(const std::filesystem::path& save_root);

NODISCARD std::filesystem::path autosave_current_directory(const std::filesystem::path& save_root);

NODISCARD std::filesystem::path autosave_previous_directory(const std::filesystem::path& save_root);

NODISCARD SnapshotWriteResult write_autosave(
    const std::filesystem::path& save_root,
    const model::RuntimeGameSnapshot& snapshot,
    const OrdinarySlotContext& context,
    std::string timestamp_utc);

NODISCARD AutosaveLoadResult load_autosave(
    const std::filesystem::path& save_root,
    const OrdinarySlotContext& context);

NODISCARD SnapshotWriteResult delete_autosave(const std::filesystem::path& save_root);

}  // namespace openlegend::persistence
