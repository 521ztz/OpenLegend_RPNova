#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#endif

#include "openlegend/attributes.hpp"
#include "openlegend/diagnostics/log.hpp"
#include "openlegend/persistence/save_file.hpp"
#include "save_file_operations.hpp"
#include "test_support.hpp"

namespace {

using namespace openlegend;
using namespace openlegend::persistence;
namespace io = openlegend::persistence::detail;

constexpr std::size_t kLimit = 64U * 1024U * 1024U;
const std::vector<std::uint8_t> kOld{0U, 1U, 255U, 13U, 10U, 2U};
const std::vector<std::uint8_t> kNew(131'077U, 73U);

struct Faults {
    std::string operation;
    int occurrence{1};
    std::map<std::string, int> calls;
    std::size_t transfer_limit{65536U};
    int initial_size_delta{};
    bool early_eof{};
    bool nonregular{};
    bool remove_before_publish_failure{};
    bool protect_temporary_before_publish_failure{};
    bool fail_restore{};
    bool fail_cleanup{};
    std::function<void()> before_commit_flush;

    void visit(const std::string& name) {
        const auto count = ++calls[name];
        if ((name == operation && count == occurrence) || (name == "restore" && fail_restore) ||
            (name == "remove" && fail_cleanup)) {
            throw std::system_error(std::make_error_code(std::errc::io_error), "injected " + name);
        }
    }
};

class ObservedFile final : public io::SaveFileHandle {
public:
    ObservedFile(std::unique_ptr<io::SaveFileHandle> file, Faults& faults, std::string kind)
        : file_(std::move(file)), faults_(faults), kind_(std::move(kind)) {}

    NODISCARD io::SaveFileInformation information() override {
        faults_.visit(kind_ + ".information");
        auto result = file_->information();
        if (kind_ == "source" && faults_.nonregular) {
            result.regular = false;
        }
        if (kind_ == "source" && faults_.calls[kind_ + ".information"] == 1) {
            result.size = static_cast<std::uint64_t>(static_cast<std::int64_t>(result.size) + faults_.initial_size_delta);
        }
        return result;
    }

    NODISCARD std::size_t read(const std::span<std::uint8_t> bytes) override {
        faults_.visit(kind_ + ".read");
        if (faults_.early_eof) {
            return 0U;
        }
        return file_->read(bytes.first(std::min(bytes.size(), faults_.transfer_limit)));
    }

    NODISCARD std::size_t write(const std::span<const std::uint8_t> bytes) override {
        faults_.visit(kind_ + ".write");
        return file_->write(bytes.first(std::min(bytes.size(), faults_.transfer_limit)));
    }

    void flush() override {
        faults_.visit(kind_ + ".flush");
        file_->flush();
    }

    void close() override {
        file_->close();
        faults_.visit(kind_ + ".close");
    }

private:
    std::unique_ptr<io::SaveFileHandle> file_;
    Faults& faults_;
    std::string kind_;
};

class ObservedOperations final : public io::SaveFileOperations {
public:
    Faults faults;

    NODISCARD std::unique_ptr<io::SaveFileHandle> open(
        const std::filesystem::path& path, const io::SaveFileAccess access) override {
        const std::string kind = access == io::SaveFileAccess::read ? "source"
            : path.stem().extension() == ".rollback" ? "backup" : "temporary";
        faults.visit(kind + ".open");
        return std::make_unique<ObservedFile>(native_.open(path, access), faults, kind);
    }

    void publish(const std::filesystem::path& temporary,
        const std::filesystem::path& target, const bool replacing) override {
        if (faults.remove_before_publish_failure &&
            faults.calls["publish"] + 1 == faults.occurrence) {
            native_.remove(target);
        }
        if (faults.protect_temporary_before_publish_failure) {
            std::filesystem::permissions(temporary, std::filesystem::perms::owner_read);
        }
        faults.visit("publish");
        native_.publish(temporary, target, replacing);
    }

    void restore(const std::filesystem::path& backup, const std::filesystem::path& target) override {
        faults.visit("restore");
        native_.restore(backup, target);
    }

    void remove(const std::filesystem::path& path) override {
        faults.visit("remove");
        native_.remove(path);
    }

    void sync_directory(const std::filesystem::path& path) override {
        if (faults.calls["sync_directory"] == 1 && faults.before_commit_flush) {
            faults.before_commit_flush();
        }
        faults.visit("sync_directory");
        native_.sync_directory(path);
    }

private:
    io::SaveFileOperations& native_{io::native_save_file_operations()};
};

NODISCARD std::filesystem::path suffixed(std::filesystem::path path, const char* suffix) {
    path += suffix;
    return path;
}

void put(const std::filesystem::path& path, const std::span<const std::uint8_t> bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!bytes.empty()) {
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    output.close();
    OL_CHECK(output.good());
}

void expect_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& expected) {
    const auto read = read_save_file(path, kLimit);
    OL_CHECK(read && read.bytes == expected);
}

void check_native_files(const std::filesystem::path& root) {
    const auto path = root / std::filesystem::path{u8"存檔.bin"};
    OL_CHECK(read_save_file(path, kLimit).status == SaveFileStatus::not_found);
    OL_CHECK(replace_save_file(path, kOld, kLimit));
    expect_bytes(path, kOld);
    OL_CHECK(replace_save_file(path, kNew, kLimit));
    expect_bytes(path, kNew);
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".tmp")));
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".rollback.tmp")));
    OL_CHECK(replace_save_file(path, {}, 0U).status == SaveFileStatus::too_large);
    std::filesystem::remove(path);
    OL_CHECK(replace_save_file(path, {}, 0U));
    OL_CHECK(read_save_file(path, 0U) && read_save_file(path, 0U).bytes->empty());
    OL_CHECK(replace_save_file(path, kOld, kOld.size() - 1U).status == SaveFileStatus::too_large);
    OL_CHECK(read_save_file(path, 0U).bytes->empty());
    put(path, kOld);
    OL_CHECK(read_save_file(path, kOld.size() - 1U).status == SaveFileStatus::too_large);
    OL_CHECK(read_save_file(root, kLimit).status == SaveFileStatus::not_regular);
    OL_CHECK(!replace_save_file(root, kOld, kLimit));
    OL_CHECK(std::filesystem::is_directory(root));
    OL_CHECK(!replace_save_file(root / "missing" / "001.toml", kOld, kLimit));

    for (const auto suffix : {".tmp", ".rollback.tmp"}) {
        const auto collision = suffixed(path, suffix);
        put(collision, kNew);
        OL_CHECK(!replace_save_file(path, kNew, kLimit));
        expect_bytes(path, kOld);
        expect_bytes(collision, kNew);
        std::filesystem::remove(collision);
        std::filesystem::create_directory(collision);
        OL_CHECK(!replace_save_file(path, kNew, kLimit));
        OL_CHECK(std::filesystem::is_directory(collision));
        std::filesystem::remove(collision);
    }

#if defined(_WIN32)
    std::filesystem::permissions(path, std::filesystem::perms::owner_read);
    const auto protected_target = replace_save_file(path, kNew, kLimit);
    OL_CHECK(!protected_target && protected_target.status != SaveFileStatus::rollback_failed);
    expect_bytes(path, kOld);
    OL_CHECK((std::filesystem::status(path).permissions() & std::filesystem::perms::owner_write) == std::filesystem::perms::none);
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".tmp")));
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".rollback.tmp")));
#endif
    const auto link = root / "link.toml";
    std::error_code link_error;
    std::filesystem::create_symlink(path, link, link_error);
    OL_CHECK(!link_error);
    if (!link_error) {
        OL_CHECK(read_save_file(link, kLimit).status == SaveFileStatus::not_regular);
        OL_CHECK(replace_save_file(link, kNew, kLimit).status == SaveFileStatus::not_regular);
        expect_bytes(path, kOld);
        OL_CHECK(std::filesystem::is_symlink(link));
        std::filesystem::remove(path);
        OL_CHECK(read_save_file(link, kLimit).status == SaveFileStatus::not_regular);
        OL_CHECK(!replace_save_file(link, kNew, kLimit));
        OL_CHECK(!std::filesystem::exists(path));
        std::filesystem::remove(link);
    }
    const auto large = root / "large.toml";
    put(large, {});
    std::filesystem::resize_file(large, kLimit + 1U);
    const auto oversized = read_save_file(large, kLimit);
    OL_CHECK(!oversized && !oversized.bytes && oversized.status == SaveFileStatus::too_large);
    std::filesystem::resize_file(large, kLimit);
    const auto exact = read_save_file(large, kLimit);
    OL_CHECK(exact && exact.bytes->size() == kLimit);
    if (exact) {
        OL_CHECK(std::ranges::all_of(*exact.bytes, [](const auto value) { return value == 0U; }));
    }
    std::filesystem::remove(large);
}

void check_read_failures(const std::filesystem::path& root) {
    const auto path = root / "read.toml";
    put(path, kOld);
    for (const auto operation : {"source.open", "source.information", "source.read", "source.close"}) {
        ObservedOperations operations;
        operations.faults.operation = operation;
        const auto result = io::read_save_file(operations, path, kLimit);
        OL_CHECK(!result && !result.bytes && !result.detail.empty());
        expect_bytes(path, kOld);
    }
    for (const auto delta : {-1, 1}) {
        ObservedOperations operations;
        operations.faults.initial_size_delta = delta;
        const auto result = io::read_save_file(operations, path, kLimit);
        OL_CHECK(!result && !result.bytes);
    }
    ObservedOperations nonregular;
    nonregular.faults.nonregular = true;
    OL_CHECK(io::read_save_file(nonregular, path, kLimit).status == SaveFileStatus::not_regular);
    OL_CHECK(io::replace_save_file(nonregular, path, kNew, kLimit).status == SaveFileStatus::not_regular);
    OL_CHECK(nonregular.faults.calls["source.read"] == 0);
    expect_bytes(path, kOld);
    ObservedOperations early;
    early.faults.early_eof = true;
    OL_CHECK(!io::read_save_file(early, path, kLimit));
    ObservedOperations partial;
    partial.faults.transfer_limit = 1U;
    OL_CHECK(io::read_save_file(partial, path, kLimit).bytes == kOld);
}

void check_write_failures(const std::filesystem::path& root) {
    const auto path = root / "write.toml";
    std::size_t failure_cases{};
    for (const bool existing : {false, true}) {
        for (const auto& [operation, occurrence] : std::to_array<std::pair<const char*, int>>({
                {"temporary.open", 1}, {"source.open", 1}, {"source.information", 1},
                {"source.read", 1}, {"source.close", 1}, {"backup.open", 1},
                {"backup.information", 1}, {"backup.write", 1}, {"backup.flush", 1}, {"backup.close", 1},
                {"temporary.information", 1}, {"temporary.write", 1}, {"temporary.write", 2},
                {"temporary.flush", 1}, {"temporary.close", 1}, {"sync_directory", 1},
                {"publish", 1}, {"sync_directory", 2}, {"remove", 1}})) {
            const std::string name{operation};
            if (!existing && ((name.starts_with("source.") && name != "source.open") ||
                    name == "backup.write")) {
                continue;
            }
            ++failure_cases;
            std::filesystem::remove(path);
            if (existing) {
                put(path, kOld);
            }
            ObservedOperations operations;
            operations.faults.operation = name;
            operations.faults.occurrence = occurrence;
            const auto result = io::replace_save_file(operations, path, kNew, kLimit);
            if (result) {
                std::cerr << "fault did not reject: " << name << ' ' << occurrence << '\n';
            }
            OL_CHECK(!result && result.status != SaveFileStatus::rollback_failed && !result.detail.empty());
            OL_CHECK(operations.faults.calls[name] >= occurrence);
            if (name == "publish" && existing) {
                OL_CHECK(operations.faults.calls["restore"] == 0);
            }
            if (existing) {
                expect_bytes(path, kOld);
            } else {
                OL_CHECK(!std::filesystem::exists(path));
            }
            OL_CHECK(!std::filesystem::exists(suffixed(path, ".tmp")));
            OL_CHECK(!std::filesystem::exists(suffixed(path, ".rollback.tmp")));
        }
    }
    put(path, kOld);
    ObservedOperations removed_target;
    removed_target.faults.operation = "publish";
    removed_target.faults.remove_before_publish_failure = true;
    OL_CHECK(!io::replace_save_file(removed_target, path, kNew, kLimit));
    expect_bytes(path, kOld);
    OL_CHECK(removed_target.faults.calls["restore"] == 1);

    ObservedOperations protected_temporary;
    protected_temporary.faults.operation = "publish";
    protected_temporary.faults.protect_temporary_before_publish_failure = true;
    OL_CHECK(!io::replace_save_file(protected_temporary, path, kNew, kLimit));
    expect_bytes(path, kOld);
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".tmp")));
    OL_CHECK(!std::filesystem::exists(suffixed(path, ".rollback.tmp")));

    ObservedOperations partial;
    partial.faults.transfer_limit = 17U;
    OL_CHECK(io::replace_save_file(partial, path, kNew, kLimit));
    expect_bytes(path, kNew);
    ObservedOperations stalled;
    stalled.faults.transfer_limit = 0U;
    OL_CHECK(!io::replace_save_file(stalled, root / "stalled.toml", kNew, kLimit));
    OL_CHECK(!std::filesystem::exists(root / "stalled.toml.tmp"));

    put(path, kOld);
    ObservedOperations rollback;
    rollback.faults.operation = "sync_directory";
    rollback.faults.occurrence = 2;
    rollback.faults.fail_restore = true;
    const auto failed = io::replace_save_file(rollback, path, kNew, kLimit);
    OL_CHECK(!failed && failed.status == SaveFileStatus::rollback_failed);
    OL_CHECK(failed.recovery_path == suffixed(path, ".rollback.tmp"));
    expect_bytes(failed.recovery_path, kOld);
    io::native_save_file_operations().restore(failed.recovery_path, path);
    expect_bytes(path, kOld);

    ObservedOperations cleanup;
    cleanup.faults.operation = "temporary.flush";
    cleanup.faults.fail_cleanup = true;
    const auto unclean = io::replace_save_file(cleanup, path, kNew, kLimit);
    OL_CHECK(!unclean && !unclean.recovery_path.empty());
    OL_CHECK(unclean.detail.find("cleanup failed") != std::string::npos);
    expect_bytes(path, kOld);
    std::filesystem::remove(suffixed(path, ".tmp"));
    std::filesystem::remove(suffixed(path, ".rollback.tmp"));
    std::cout << "Recoverable write failure cases: " << failure_cases + 2U << '\n';
}

void check_overlapping_writes(const std::filesystem::path& root) {
    const auto path = root / "overlapping.toml";
    for (const bool existing : {false, true}) {
        for (const bool fail_commit : {false, true}) {
            std::filesystem::remove(path);
            if (existing) {
                put(path, kOld);
            }
            ObservedOperations operations;
            bool entered{};
            operations.faults.before_commit_flush = [&] {
                entered = true;
                const auto second = replace_save_file(path, kOld, kLimit);
                OL_CHECK(!second);
                expect_bytes(path, kNew);
            };
            if (fail_commit) {
                operations.faults.operation = "sync_directory";
                operations.faults.occurrence = 2;
            }
            const auto first = io::replace_save_file(operations, path, kNew, kLimit);
            OL_CHECK(entered && static_cast<bool>(first) == !fail_commit);
            if (!fail_commit) {
                expect_bytes(path, kNew);
            } else if (existing) {
                expect_bytes(path, kOld);
            } else {
                OL_CHECK(!std::filesystem::exists(path));
            }
            OL_CHECK(!std::filesystem::exists(suffixed(path, ".tmp")));
            OL_CHECK(!std::filesystem::exists(suffixed(path, ".rollback.tmp")));
        }
    }
}

void check_file_groups(const std::filesystem::path& root) {
    const std::array<std::vector<std::uint8_t>, 3> originals{{{1U, 2U}, {3U, 4U, 5U}, {6U}}};
    const std::array<std::vector<std::uint8_t>, 3> replacements{{{11U}, {12U, 13U}, {14U, 15U, 16U}}};
    const std::array<SaveFileReplacement, 3> files{{
        {root / "S9.GRP", replacements[0], kLimit},
        {root / "D9.GRP", replacements[1], kLimit},
        {root / "R9.GRP", replacements[2], kLimit},
    }};
    const auto prepare = [&](const unsigned int mask) {
        for (std::size_t index = 0U; index < files.size(); ++index) {
            std::filesystem::remove(files[index].path);
            std::filesystem::remove(suffixed(files[index].path, ".tmp"));
            std::filesystem::remove(suffixed(files[index].path, ".rollback.tmp"));
            if ((mask & (1U << index)) != 0U) {
                put(files[index].path, originals[index]);
            }
        }
    };
    const auto expect_originals = [&](const unsigned int mask) {
        for (std::size_t index = 0U; index < files.size(); ++index) {
            if ((mask & (1U << index)) != 0U) {
                expect_bytes(files[index].path, originals[index]);
            } else {
                OL_CHECK(!std::filesystem::exists(files[index].path));
            }
        }
    };
    const auto expect_clean = [&] {
        for (const auto& file : files) {
            OL_CHECK(!std::filesystem::exists(suffixed(file.path, ".tmp")));
            OL_CHECK(!std::filesystem::exists(suffixed(file.path, ".rollback.tmp")));
        }
    };
    std::size_t failure_cases{};
    for (unsigned int mask = 0U; mask < 8U; ++mask) {
        prepare(mask);
        ObservedOperations successful;
        const auto saved = io::replace_save_files(successful, files);
        OL_CHECK(saved && saved.committed && saved.recovery_paths.empty());
        for (std::size_t index = 0U; index < files.size(); ++index) {
            expect_bytes(files[index].path, replacements[index]);
        }
        expect_clean();
        for (const auto& [operation, count] : successful.faults.calls) {
            for (int occurrence = 1; occurrence <= count; ++occurrence) {
                prepare(mask);
                ObservedOperations failing;
                failing.faults.operation = operation;
                failing.faults.occurrence = occurrence;
                const auto result = io::replace_save_files(failing, files);
                OL_CHECK(!result && !result.detail.empty());
                OL_CHECK(failing.faults.calls[operation] >= occurrence);
                if (operation == "remove") {
                    OL_CHECK(result.committed && result.recovery_paths.size() == 1U);
                    for (std::size_t index = 0U; index < files.size(); ++index) {
                        expect_bytes(files[index].path, replacements[index]);
                    }
                    if (!result.recovery_paths.empty()) {
                        OL_CHECK(result.recovery_paths[0] == suffixed(files[occurrence - 1].path, ".rollback.tmp"));
                        std::filesystem::remove(result.recovery_paths[0]);
                    }
                } else {
                    OL_CHECK(!result.committed && result.status != SaveFileStatus::rollback_failed);
                    expect_originals(mask);
                    ++failure_cases;
                }
                expect_clean();
            }
        }
        for (const bool fail_commit : {false, true}) {
            prepare(mask);
            ObservedOperations overlapping;
            bool entered{};
            overlapping.faults.before_commit_flush = [&] {
                entered = true;
                const auto second = replace_save_files(files);
                OL_CHECK(!second && !second.committed);
            };
            if (fail_commit) {
                overlapping.faults.operation = "sync_directory";
                overlapping.faults.occurrence = 2;
            }
            const auto result = io::replace_save_files(overlapping, files);
            OL_CHECK(entered && static_cast<bool>(result) == !fail_commit);
            if (fail_commit) {
                expect_originals(mask);
            } else {
                for (std::size_t index = 0U; index < files.size(); ++index) {
                    expect_bytes(files[index].path, replacements[index]);
                }
            }
            expect_clean();
        }
    }
    for (int occurrence = 1; occurrence <= 3; ++occurrence) {
        prepare(7U);
        ObservedOperations partial_publish;
        partial_publish.faults.operation = "publish";
        partial_publish.faults.occurrence = occurrence;
        partial_publish.faults.remove_before_publish_failure = true;
        OL_CHECK(!io::replace_save_files(partial_publish, files));
        expect_originals(7U);
        expect_clean();
    }
    prepare(7U);
    ObservedOperations failed_restore;
    failed_restore.faults.operation = "sync_directory";
    failed_restore.faults.occurrence = 2;
    failed_restore.faults.fail_restore = true;
    const auto unrestored = io::replace_save_files(failed_restore, files);
    OL_CHECK(!unrestored && !unrestored.committed);
    OL_CHECK(unrestored.status == SaveFileStatus::rollback_failed && unrestored.recovery_paths.size() == 3U);
    for (std::size_t index = 0U; index < files.size(); ++index) {
        expect_bytes(suffixed(files[index].path, ".rollback.tmp"), originals[index]);
        expect_bytes(files[index].path, replacements[index]);
    }
    prepare(7U);
    ObservedOperations committed_cleanup;
    committed_cleanup.faults.fail_cleanup = true;
    const auto committed = io::replace_save_files(committed_cleanup, files);
    OL_CHECK(!committed && committed.committed && committed.recovery_paths.size() == 3U);
    for (std::size_t index = 0U; index < files.size(); ++index) {
        expect_bytes(files[index].path, replacements[index]);
        expect_bytes(suffixed(files[index].path, ".rollback.tmp"), originals[index]);
    }
    prepare(7U);
    ObservedOperations partial_transfer;
    partial_transfer.faults.transfer_limit = 1U;
    OL_CHECK(io::replace_save_files(partial_transfer, files));
    for (std::size_t index = 0U; index < files.size(); ++index) {
        expect_bytes(files[index].path, replacements[index]);
    }
    prepare(7U);
    ObservedOperations zero_transfer;
    zero_transfer.faults.transfer_limit = 0U;
    OL_CHECK(!io::replace_save_files(zero_transfer, files));
    expect_originals(7U);
    expect_clean();
    prepare(7U);
    ObservedOperations failed_cleanup;
    failed_cleanup.faults.operation = "temporary.flush";
    failed_cleanup.faults.fail_cleanup = true;
    const auto unclean = io::replace_save_files(failed_cleanup, files);
    OL_CHECK(!unclean && !unclean.committed && unclean.recovery_paths.size() == 6U);
    expect_originals(7U);
    prepare(0U);
    ObservedOperations failed_removal;
    failed_removal.faults.operation = "sync_directory";
    failed_removal.faults.occurrence = 2;
    failed_removal.faults.fail_cleanup = true;
    const auto unremoved = io::replace_save_files(failed_removal, files);
    OL_CHECK(!unremoved && !unremoved.committed && unremoved.status == SaveFileStatus::rollback_failed);
    OL_CHECK(unremoved.recovery_paths.size() == 6U);
    for (std::size_t index = 0U; index < files.size(); ++index) {
        expect_bytes(files[index].path, replacements[index]);
        expect_bytes(suffixed(files[index].path, ".rollback.tmp"), {});
    }
    prepare(7U);
    auto invalid = files;
    invalid[2].maximum_bytes = 0U;
    ObservedOperations preflight;
    OL_CHECK(!io::replace_save_files(preflight, invalid));
    OL_CHECK(preflight.faults.calls.empty());
    invalid = files;
    invalid[2].path += ".TMP";
    OL_CHECK(!io::replace_save_files(preflight, invalid));
    OL_CHECK(preflight.faults.calls.empty());
    invalid = files;
    invalid[2].path = files[0].path;
    OL_CHECK(!io::replace_save_files(preflight, invalid));
    expect_originals(7U);
    expect_clean();
    OL_CHECK(!replace_save_files({}));
    std::cout << "Recoverable group write failure cases: " << failure_cases + 3U << '\n';
}

#if !defined(_WIN32)
struct TimestampCall {
    std::string path;
    long atime_nsec{};
    struct timespec mtime{};
};

struct TimestampSpyState {
    std::vector<TimestampCall> calls;
    int fail_errno{};
    int fail_once_errno{};
};

TimestampSpyState* g_timestamp_spy{};

int spy_utimensat(const char* path, const struct timespec times[2]) {
    if (g_timestamp_spy != nullptr) {
        g_timestamp_spy->calls.push_back({
            path != nullptr ? std::string{path} : std::string{},
            times != nullptr ? times[0].tv_nsec : 0L,
            times != nullptr ? times[1] : timespec{},
        });
        if (g_timestamp_spy->fail_once_errno != 0) {
            errno = g_timestamp_spy->fail_once_errno;
            g_timestamp_spy->fail_once_errno = 0;
            return -1;
        }
        if (g_timestamp_spy->fail_errno != 0) {
            errno = g_timestamp_spy->fail_errno;
            return -1;
        }
    }
    return ::utimensat(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW);
}

struct ScopedTimestampSpy final {
    explicit ScopedTimestampSpy(TimestampSpyState& state)
        : setter_(&spy_utimensat) {
        g_timestamp_spy = &state;
    }

    ~ScopedTimestampSpy() {
        g_timestamp_spy = nullptr;
    }

    ScopedTimestampSpy(const ScopedTimestampSpy&) = delete;
    ScopedTimestampSpy& operator=(const ScopedTimestampSpy&) = delete;

private:
    io::ScopedPublishTimestampSetter setter_;
};

struct ScopedLoggingShutdown final {
    ~ScopedLoggingShutdown() {
        diagnostics::shutdown_logging();
    }
};

NODISCARD struct timespec file_mtime(const std::filesystem::path& path) {
    struct stat info{};
    const int rc = ::lstat(path.c_str(), &info);
    OL_CHECK(rc == 0);
#if defined(__APPLE__)
    return info.st_mtimespec;
#else
    return info.st_mtim;
#endif
}

void set_file_times(
    const std::filesystem::path& path,
    const std::time_t atime_sec,
    const std::time_t mtime_sec) {
    struct timespec atime{};
    atime.tv_sec = atime_sec;
    struct timespec mtime{};
    mtime.tv_sec = mtime_sec;
    const std::array<struct timespec, 2> times{{atime, mtime}};
    OL_CHECK(::utimensat(AT_FDCWD, path.c_str(), times.data(), AT_SYMLINK_NOFOLLOW) == 0);
}

NODISCARD std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void check_publish_mtime_preservation(const std::filesystem::path& root) {
    const auto dir = root / "mtime-tests";
    std::filesystem::create_directories(dir);
    const std::vector<std::uint8_t> bytes_v1{10U, 20U, 30U, 40U};
    const std::vector<std::uint8_t> bytes_v2{50U, 60U, 70U, 80U, 90U};
    const auto now_sec = std::time(nullptr);
    const auto old_atime_sec = now_sec - 1200;
    const auto old_mtime_sec = now_sec - 600;

    // 1. New save (single file and 3-file group)
    {
        TimestampSpyState state;
        ScopedTimestampSpy spy{state};
        const auto single = dir / "new_single.bin";
        OL_CHECK(replace_save_file(single, bytes_v1, kLimit));
        OL_CHECK(state.calls.size() == 1U);
        if (state.calls.size() == 1U) {
            OL_CHECK(state.calls[0].atime_nsec == UTIME_OMIT);
            const auto actual = file_mtime(single);
            OL_CHECK(actual.tv_sec == state.calls[0].mtime.tv_sec);
            OL_CHECK(actual.tv_nsec == state.calls[0].mtime.tv_nsec);
        }
        expect_bytes(single, bytes_v1);

        state.calls.clear();
        const std::array<SaveFileReplacement, 3> group{{
            {dir / "S1.GRP", bytes_v1, kLimit},
            {dir / "D1.GRP", bytes_v1, kLimit},
            {dir / "R1.GRP", bytes_v1, kLimit},
        }};
        OL_CHECK(replace_save_files(group));
        OL_CHECK(state.calls.size() == 3U);
        for (std::size_t index = 0U; index < group.size() && index < state.calls.size(); ++index) {
            OL_CHECK(state.calls[index].atime_nsec == UTIME_OMIT);
            const auto actual = file_mtime(group[index].path);
            OL_CHECK(actual.tv_sec == state.calls[index].mtime.tv_sec);
            OL_CHECK(actual.tv_nsec == state.calls[index].mtime.tv_nsec);
            expect_bytes(group[index].path, bytes_v1);
        }
    }

    // 2. Overwrite backdated existing save (single file and 3-file group)
    {
        const auto single = dir / "overwrite_single.bin";
        put(single, kOld);
        set_file_times(single, old_atime_sec, old_mtime_sec);
        OL_CHECK(file_mtime(single).tv_sec == old_mtime_sec);

        TimestampSpyState state;
        ScopedTimestampSpy spy{state};
        OL_CHECK(replace_save_file(single, bytes_v1, kLimit));
        OL_CHECK(state.calls.size() == 1U);
        if (state.calls.size() == 1U) {
            OL_CHECK(state.calls[0].atime_nsec == UTIME_OMIT);
            OL_CHECK(state.calls[0].mtime.tv_sec > old_mtime_sec);
            const auto actual = file_mtime(single);
            OL_CHECK(actual.tv_sec == state.calls[0].mtime.tv_sec);
            OL_CHECK(actual.tv_nsec == state.calls[0].mtime.tv_nsec);
            OL_CHECK(actual.tv_sec > old_mtime_sec);
        }
        expect_bytes(single, bytes_v1);

        const std::array<SaveFileReplacement, 3> group{{
            {dir / "S2.GRP", bytes_v1, kLimit},
            {dir / "D2.GRP", bytes_v1, kLimit},
            {dir / "R2.GRP", bytes_v1, kLimit},
        }};
        for (const auto& entry : group) {
            put(entry.path, kOld);
            set_file_times(entry.path, old_atime_sec, old_mtime_sec);
        }
        state.calls.clear();
        OL_CHECK(replace_save_files(group));
        OL_CHECK(state.calls.size() == 3U);
        for (std::size_t index = 0U; index < group.size() && index < state.calls.size(); ++index) {
            OL_CHECK(state.calls[index].atime_nsec == UTIME_OMIT);
            OL_CHECK(state.calls[index].mtime.tv_sec > old_mtime_sec);
            const auto actual = file_mtime(group[index].path);
            OL_CHECK(actual.tv_sec == state.calls[index].mtime.tv_sec);
            OL_CHECK(actual.tv_nsec == state.calls[index].mtime.tv_nsec);
            OL_CHECK(actual.tv_sec > old_mtime_sec);
            expect_bytes(group[index].path, bytes_v1);
        }
    }

    // 3. Two consecutive overwrites advance mtime strictly each time
    {
        const auto single = dir / "double_single.bin";
        put(single, kOld);
        set_file_times(single, old_atime_sec, old_mtime_sec);
        const std::array<SaveFileReplacement, 3> group_v1{{
            {dir / "S3.GRP", bytes_v1, kLimit},
            {dir / "D3.GRP", bytes_v1, kLimit},
            {dir / "R3.GRP", bytes_v1, kLimit},
        }};
        const std::array<SaveFileReplacement, 3> group_v2{{
            {dir / "S3.GRP", bytes_v2, kLimit},
            {dir / "D3.GRP", bytes_v2, kLimit},
            {dir / "R3.GRP", bytes_v2, kLimit},
        }};
        for (const auto& entry : group_v1) {
            put(entry.path, kOld);
            set_file_times(entry.path, old_atime_sec, old_mtime_sec);
        }

        TimestampSpyState state;
        ScopedTimestampSpy spy{state};
        OL_CHECK(replace_save_file(single, bytes_v1, kLimit));
        OL_CHECK(replace_save_files(group_v1));
        const auto t1_single = file_mtime(single);
        const auto t1_r3 = file_mtime(group_v1[2].path);
        OL_CHECK(t1_single.tv_sec > old_mtime_sec);
        OL_CHECK(t1_r3.tv_sec > old_mtime_sec);

        std::this_thread::sleep_for(std::chrono::milliseconds(1100));

        OL_CHECK(replace_save_file(single, bytes_v2, kLimit));
        OL_CHECK(replace_save_files(group_v2));
        const auto t2_single = file_mtime(single);
        const auto t2_r3 = file_mtime(group_v2[2].path);
        OL_CHECK(state.calls.size() == 8U);
        for (const auto& call : state.calls) {
            OL_CHECK(call.atime_nsec == UTIME_OMIT);
        }
        OL_CHECK(t2_single.tv_sec > t1_single.tv_sec);
        OL_CHECK(t2_r3.tv_sec > t1_r3.tv_sec);
        expect_bytes(single, bytes_v2);
        for (const auto& entry : group_v2) {
            expect_bytes(entry.path, bytes_v2);
        }
    }

    // 4. Timestamp update failure: EINTR retries, permanent EPERM still succeeds and logs warning
    {
        const auto log_path = dir / "mtime-warning.log";
        const auto init_status = diagnostics::initialize_logging(log_path, diagnostics::LogLevel::debug);
        OL_CHECK(init_status == diagnostics::LoggingInitializationStatus::initialized);
        ScopedLoggingShutdown logging_guard;

        const auto eintr_file = dir / "eintr.bin";
        put(eintr_file, kOld);
        set_file_times(eintr_file, old_atime_sec, old_mtime_sec);
        {
            TimestampSpyState state;
            state.fail_once_errno = EINTR;
            ScopedTimestampSpy spy{state};
            OL_CHECK(replace_save_file(eintr_file, bytes_v1, kLimit));
            OL_CHECK(state.calls.size() == 2U);
            OL_CHECK(file_mtime(eintr_file).tv_sec > old_mtime_sec);
        }

        const auto fail_single = dir / "eperm_single.bin";
        const std::array<SaveFileReplacement, 3> fail_group{{
            {dir / "S4.GRP", bytes_v2, kLimit},
            {dir / "D4.GRP", bytes_v2, kLimit},
            {dir / "R4.GRP", bytes_v2, kLimit},
        }};
        {
            TimestampSpyState state;
            state.fail_errno = EPERM;
            ScopedTimestampSpy spy{state};
            const auto single_result = replace_save_file(fail_single, bytes_v1, kLimit);
            OL_CHECK(single_result && single_result.status == SaveFileStatus::ready);
            expect_bytes(fail_single, bytes_v1);
            OL_CHECK(!std::filesystem::exists(suffixed(fail_single, ".tmp")));
            OL_CHECK(!std::filesystem::exists(suffixed(fail_single, ".rollback.tmp")));

            const auto group_result = replace_save_files(fail_group);
            OL_CHECK(group_result && group_result.committed && group_result.status == SaveFileStatus::ready);
            for (const auto& entry : fail_group) {
                expect_bytes(entry.path, bytes_v2);
                OL_CHECK(!std::filesystem::exists(suffixed(entry.path, ".tmp")));
                OL_CHECK(!std::filesystem::exists(suffixed(entry.path, ".rollback.tmp")));
            }
            OL_CHECK(state.calls.size() == 4U);
        }
        diagnostics::shutdown_logging();
        const auto log_text = read_text_file(log_path);
        OL_CHECK(log_text.find("[WARNING]") != std::string::npos);
        OL_CHECK(log_text.find("failed to update modification time") != std::string::npos);
    }

    // 5. Publish/rename failure leaves old content intact and does not invoke utimensat
    {
        const auto intact = dir / "rename_fail.bin";
        put(intact, kOld);
        set_file_times(intact, old_atime_sec, old_mtime_sec);

        TimestampSpyState state;
        ScopedTimestampSpy spy{state};

        ObservedOperations fail_single_op;
        fail_single_op.faults.operation = "publish";
        fail_single_op.faults.occurrence = 1;
        OL_CHECK(!io::replace_save_file(fail_single_op, intact, bytes_v1, kLimit));
        expect_bytes(intact, kOld);
        OL_CHECK(file_mtime(intact).tv_sec == old_mtime_sec);
        OL_CHECK(!std::filesystem::exists(suffixed(intact, ".tmp")));
        OL_CHECK(!std::filesystem::exists(suffixed(intact, ".rollback.tmp")));
        OL_CHECK(state.calls.empty());

        const std::array<SaveFileReplacement, 3> group{{
            {dir / "S5.GRP", bytes_v1, kLimit},
            {dir / "D5.GRP", bytes_v1, kLimit},
            {dir / "R5.GRP", bytes_v1, kLimit},
        }};
        for (const auto& entry : group) {
            put(entry.path, kOld);
            set_file_times(entry.path, old_atime_sec, old_mtime_sec);
        }
        ObservedOperations fail_group_op;
        fail_group_op.faults.operation = "publish";
        fail_group_op.faults.occurrence = 2;
        OL_CHECK(!io::replace_save_files(fail_group_op, group));
        for (std::size_t index = 0U; index < group.size(); ++index) {
            expect_bytes(group[index].path, kOld);
            if (index >= 1U) {
                OL_CHECK(file_mtime(group[index].path).tv_sec == old_mtime_sec);
            }
            OL_CHECK(!std::filesystem::exists(suffixed(group[index].path, ".tmp")));
            OL_CHECK(!std::filesystem::exists(suffixed(group[index].path, ".rollback.tmp")));
        }
        OL_CHECK(state.calls.size() == 1U);
        if (state.calls.size() == 1U) {
            OL_CHECK(state.calls[0].path == group[0].path.string());
        }

        state.calls.clear();
        bool threw_missing_temp{};
        try {
            io::native_save_file_operations().publish(dir / "does-not-exist.tmp", intact, true);
        } catch (const std::system_error&) {
            threw_missing_temp = true;
        }
        OL_CHECK(threw_missing_temp);
        expect_bytes(intact, kOld);
        OL_CHECK(file_mtime(intact).tv_sec == old_mtime_sec);
        OL_CHECK(state.calls.empty());

        const auto target_dir = dir / "existing-dir";
        std::filesystem::create_directory(target_dir);
        const auto valid_tmp = dir / "dir-replace.tmp";
        put(valid_tmp, bytes_v1);
        bool threw_dir_target{};
        try {
            io::native_save_file_operations().publish(valid_tmp, target_dir, true);
        } catch (const std::system_error&) {
            threw_dir_target = true;
        }
        OL_CHECK(threw_dir_target);
        OL_CHECK(std::filesystem::is_directory(target_dir));
        expect_bytes(valid_tmp, bytes_v1);
        OL_CHECK(state.calls.empty());
    }
}
#endif

}

int main() {
    try {
        const auto root = test::utf8_path(OPENLEGEND_TEST_OUTPUT_ROOT) / "save-files";
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root);
        check_native_files(root);
        check_read_failures(root);
        check_write_failures(root);
        check_overlapping_writes(root);
        check_file_groups(root);
#if !defined(_WIN32)
        check_publish_mtime_preservation(root);
#endif
        std::filesystem::remove_all(root);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return test::failures == 0 ? 0 : 1;
}
