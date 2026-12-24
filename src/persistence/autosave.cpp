#include "openlegend/persistence/autosave.hpp"

#include <atomic>
#include <exception>
#include <system_error>
#include <utility>

#include "openlegend/diagnostics/log.hpp"
#include "save_file_operations.hpp"

namespace openlegend::persistence {
namespace {

std::atomic<AutosaveFailureStep> g_injected_failure_step{AutosaveFailureStep::none};

NODISCARD bool failure_injected(const AutosaveFailureStep step) noexcept {
    return g_injected_failure_step.load(std::memory_order_acquire) == step;
}

NODISCARD bool path_exists(const std::filesystem::path& path, std::error_code& error) noexcept {
    error.clear();
    const auto status = std::filesystem::symlink_status(path, error);
    if (error == std::errc::no_such_file_or_directory) {
        error.clear();
        return false;
    }
    if (error) {
        return false;
    }
    return std::filesystem::exists(status);
}

NODISCARD bool directory_has_files(const std::filesystem::path& directory) {
    std::error_code error;
    if (!path_exists(directory, error) || error) {
        return static_cast<bool>(error);
    }
    if (!std::filesystem::is_directory(directory, error) || error) {
        return true;
    }
    for (std::filesystem::recursive_directory_iterator it(
             directory, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         it != end && !error;
         it.increment(error)) {
        std::error_code entry_error;
        if (!it->is_directory(entry_error)) {
            return true;
        }
    }
    return static_cast<bool>(error);
}

void remove_tree_best_effort(const std::filesystem::path& path) noexcept {
    std::error_code error;
    static_cast<void>(std::filesystem::remove_all(path, error));
}

void sync_directory_best_effort(const std::filesystem::path& path) noexcept {
    try {
        detail::native_save_file_operations().sync_directory(path);
    } catch (const std::exception& error) {
        diagnostics::log_warning(
            "autosave directory sync skipped path=" + path.string() +
            " reason=" + error.what());
    } catch (...) {
        diagnostics::log_warning(
            "autosave directory sync skipped path=" + path.string() + " reason=unknown");
    }
}

NODISCARD SnapshotWriteResult make_write_error(
    const PersistenceStatus status,
    std::filesystem::path path,
    std::string detail) {
    SnapshotWriteResult result;
    result.status = status;
    result.path = std::move(path);
    result.detail = std::move(detail);
    return result;
}

}  // namespace

ScopedAutosaveStepFailure::ScopedAutosaveStepFailure(
    const AutosaveFailureStep step) noexcept
    : previous_(g_injected_failure_step.exchange(step, std::memory_order_acq_rel)) {}

ScopedAutosaveStepFailure::~ScopedAutosaveStepFailure() {
    g_injected_failure_step.store(previous_, std::memory_order_release);
}

std::filesystem::path autosave_directory(const std::filesystem::path& save_root) {
    return save_root / "autosave";
}

std::filesystem::path autosave_current_directory(const std::filesystem::path& save_root) {
    return autosave_directory(save_root) / "current";
}

std::filesystem::path autosave_previous_directory(const std::filesystem::path& save_root) {
    return autosave_directory(save_root) / "previous";
}

SnapshotWriteResult write_autosave(
    const std::filesystem::path& save_root,
    const model::RuntimeGameSnapshot& snapshot,
    const OrdinarySlotContext& context,
    std::string timestamp_utc) {
    const auto base = autosave_directory(save_root);
    const auto current = base / "current";
    const auto previous = base / "previous";
    const auto staging = base / "staging";
    const auto previous_old = base / "previous.old";

    std::error_code error;
    static_cast<void>(std::filesystem::create_directories(base, error));
    if (error) {
        return make_write_error(
            PersistenceStatus::write_failed, base, "create autosave directory: " + error.message());
    }

    // Recover leftover staging/backup directories from an interrupted write.
    remove_tree_best_effort(staging);
    remove_tree_best_effort(previous_old);

    error.clear();
    if (!std::filesystem::create_directory(staging, error) || error) {
        return make_write_error(
            PersistenceStatus::write_failed,
            staging,
            "create autosave staging directory: " + (error ? error.message() : "already exists"));
    }

    if (failure_injected(AutosaveFailureStep::write_staging)) {
        remove_tree_best_effort(staging);
        return make_write_error(
            PersistenceStatus::write_failed, staging, "injected write_staging failure");
    }

    auto written = write_ordinary_slot(
        staging, SaveSlot::one, snapshot, context, std::move(timestamp_utc));
    if (!written) {
        remove_tree_best_effort(staging);
        return written;
    }

    if (failure_injected(AutosaveFailureStep::verify_staging)) {
        remove_tree_best_effort(staging);
        return make_write_error(
            PersistenceStatus::read_failed, staging, "injected verify_staging failure");
    }

    const auto expected_format = context.configuration.enabled
        ? OrdinarySaveFormat::toml
        : OrdinarySaveFormat::legacy;
    const auto verified = load_ordinary_slot(staging, SaveSlot::one, context);
    if (!verified || verified.format != expected_format ||
        !verified.snapshot.has_value() || verified.snapshot->ranger.roles.empty()) {
        remove_tree_best_effort(staging);
        return make_write_error(
            verified.status == PersistenceStatus::ready
                ? PersistenceStatus::invalid_snapshot
                : verified.status,
            staging,
            verified.detail.empty() ? "autosave read-back verification failed" : verified.detail);
    }

    const bool has_current = path_exists(current, error);
    if (error) {
        remove_tree_best_effort(staging);
        return make_write_error(
            PersistenceStatus::write_failed, current, "inspect autosave current: " + error.message());
    }
    const bool has_previous = path_exists(previous, error);
    if (error) {
        remove_tree_best_effort(staging);
        return make_write_error(
            PersistenceStatus::write_failed, previous, "inspect autosave previous: " + error.message());
    }

    bool moved_previous = false;
    bool moved_current = false;

    if (has_current) {
        if (has_previous) {
            if (failure_injected(AutosaveFailureStep::backup_previous)) {
                remove_tree_best_effort(staging);
                return make_write_error(
                    PersistenceStatus::write_failed,
                    previous_old,
                    "injected backup_previous failure");
            }
            error.clear();
            std::filesystem::rename(previous, previous_old, error);
            if (error) {
                remove_tree_best_effort(staging);
                return make_write_error(
                    PersistenceStatus::write_failed,
                    previous_old,
                    "backup autosave previous: " + error.message());
            }
            moved_previous = true;
        }

        if (failure_injected(AutosaveFailureStep::rotate_current_to_previous)) {
            if (moved_previous) {
                std::error_code restore_error;
                std::filesystem::rename(previous_old, previous, restore_error);
            }
            remove_tree_best_effort(staging);
            return make_write_error(
                PersistenceStatus::write_failed,
                previous,
                "injected rotate_current_to_previous failure");
        }
        error.clear();
        std::filesystem::rename(current, previous, error);
        if (error) {
            if (moved_previous) {
                std::error_code restore_error;
                std::filesystem::rename(previous_old, previous, restore_error);
            }
            remove_tree_best_effort(staging);
            return make_write_error(
                PersistenceStatus::write_failed,
                previous,
                "rotate autosave current to previous: " + error.message());
        }
        moved_current = true;
    }

    if (failure_injected(AutosaveFailureStep::promote_staging_to_current)) {
        std::string rollback_detail;
        PersistenceStatus status = PersistenceStatus::write_failed;
        if (moved_current) {
            std::error_code restore_error;
            std::filesystem::rename(previous, current, restore_error);
            if (restore_error) {
                status = PersistenceStatus::rollback_failed;
                rollback_detail = "; restore current failed: " + restore_error.message();
            }
        }
        if (moved_previous) {
            std::error_code restore_error;
            std::filesystem::rename(previous_old, previous, restore_error);
            if (restore_error) {
                status = PersistenceStatus::rollback_failed;
                rollback_detail += "; restore previous failed: " + restore_error.message();
            }
        }
        remove_tree_best_effort(staging);
        return make_write_error(
            status, current, "injected promote_staging_to_current failure" + rollback_detail);
    }

    error.clear();
    std::filesystem::rename(staging, current, error);
    if (error) {
        const auto rename_message = error.message();
        std::string rollback_detail;
        PersistenceStatus status = PersistenceStatus::write_failed;
        if (moved_current) {
            std::error_code restore_error;
            std::filesystem::rename(previous, current, restore_error);
            if (restore_error) {
                status = PersistenceStatus::rollback_failed;
                rollback_detail = "; restore current failed: " + restore_error.message();
            }
        }
        if (moved_previous) {
            std::error_code restore_error;
            std::filesystem::rename(previous_old, previous, restore_error);
            if (restore_error) {
                status = PersistenceStatus::rollback_failed;
                rollback_detail += "; restore previous failed: " + restore_error.message();
            }
        }
        remove_tree_best_effort(staging);
        return make_write_error(
            status,
            current,
            "promote autosave staging to current: " + rename_message + rollback_detail);
    }

    if (moved_previous) {
        remove_tree_best_effort(previous_old);
    }
    sync_directory_best_effort(base);

    SnapshotWriteResult result;
    result.path = current;
    return result;
}

AutosaveLoadResult load_autosave(
    const std::filesystem::path& save_root,
    const OrdinarySlotContext& context) {
    const auto current = autosave_current_directory(save_root);
    const auto previous = autosave_previous_directory(save_root);
    const bool has_current_files = directory_has_files(current);
    const bool has_previous_files = directory_has_files(previous);

    AutosaveLoadResult result;
    result.has_any_files = has_current_files || has_previous_files;

    PersistenceStatus current_status = PersistenceStatus::read_failed;
    std::filesystem::path current_path = current;
    std::string current_detail;

    if (has_current_files) {
        auto loaded = load_ordinary_slot(current, SaveSlot::one, context);
        if (loaded && loaded.snapshot.has_value() && !loaded.snapshot->ranger.roles.empty()) {
            result.status = PersistenceStatus::ready;
            result.source = AutosaveSource::current;
            result.format = loaded.format;
            result.snapshot = std::move(loaded.snapshot);
            result.metadata = std::move(loaded.metadata);
            result.path = std::move(loaded.path);
            result.detail = std::move(loaded.detail);
            result.fell_back_to_previous = false;
            return result;
        }
        current_status = loaded.status == PersistenceStatus::ready
            ? PersistenceStatus::invalid_snapshot
            : loaded.status;
        current_path = std::move(loaded.path);
        current_detail = std::move(loaded.detail);
        diagnostics::log_warning(
            "autosave current invalid; trying previous path=" + current_path.string() +
            " detail=" + current_detail);
    }

    if (has_previous_files) {
        auto loaded = load_ordinary_slot(previous, SaveSlot::one, context);
        if (loaded && loaded.snapshot.has_value() && !loaded.snapshot->ranger.roles.empty()) {
            result.status = PersistenceStatus::ready;
            result.source = AutosaveSource::previous;
            result.format = loaded.format;
            result.snapshot = std::move(loaded.snapshot);
            result.metadata = std::move(loaded.metadata);
            result.path = std::move(loaded.path);
            result.detail = std::move(loaded.detail);
            result.fell_back_to_previous = true;
            return result;
        }
        result.status = has_current_files
            ? current_status
            : (loaded.status == PersistenceStatus::ready
                   ? PersistenceStatus::invalid_snapshot
                   : loaded.status);
        result.path = has_current_files ? std::move(current_path) : std::move(loaded.path);
        result.detail = has_current_files
            ? (current_detail + "; previous: " + loaded.detail)
            : std::move(loaded.detail);
        return result;
    }

    result.status = has_current_files ? current_status : PersistenceStatus::read_failed;
    result.path = std::move(current_path);
    result.detail = has_current_files ? std::move(current_detail) : "no autosave files found";
    return result;
}

SnapshotWriteResult delete_autosave(const std::filesystem::path& save_root) {
    const auto base = autosave_directory(save_root);
    const std::filesystem::path targets[]{
        base / "current",
        base / "previous",
        base / "staging",
        base / "previous.old",
    };
    std::filesystem::path failed_path;
    std::string failure_detail;
    for (const auto& target : targets) {
        std::error_code error;
        static_cast<void>(std::filesystem::remove_all(target, error));
        if (error && failed_path.empty()) {
            failed_path = target;
            failure_detail = error.message();
        }
    }
    if (!failed_path.empty()) {
        return make_write_error(
            PersistenceStatus::delete_failed, std::move(failed_path), std::move(failure_detail));
    }
    // Remove autosave root directory only if empty; unrelated files stay untouched.
    std::error_code error;
    static_cast<void>(std::filesystem::remove(base, error));
    return {};
}

}  // namespace openlegend::persistence
