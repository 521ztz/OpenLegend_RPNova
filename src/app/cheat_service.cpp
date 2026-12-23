#include "openlegend/app/cheat_service.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <system_error>
#include <utility>

#include "openlegend/model/checked_arithmetic.hpp"
#include "openlegend/persistence/toml_snapshot.hpp"
#include "openlegend/text/big5.hpp"

namespace openlegend::app {
namespace {

constexpr std::uint64_t kBackupSpaceMarginBytes = 64U * 1024U;
constexpr std::size_t kCopyBufferBytes = 64U * 1024U;
constexpr std::uint64_t kFnv1aOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnv1aPrime = 1099511628211ULL;

struct SaveFileEntry {
    std::filesystem::path source_path;
    std::filesystem::path relative_path;
    std::uint64_t size{};
};

NODISCARD bool is_ascii_digit(const char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

NODISCARD char to_lower_ascii(const char ch) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}

NODISCARD bool is_legacy_numbered_save_filename(const std::string& filename) {
    if (filename.size() < 6U || filename.size() > 8U) {
        return false;
    }
    const char prefix = to_lower_ascii(filename[0]);
    if (prefix != 'r' && prefix != 's' && prefix != 'd') {
        return false;
    }
    const auto dot = filename.rfind('.');
    if (dot == std::string::npos || dot <= 1U || dot + 4U != filename.size()) {
        return false;
    }
    if (to_lower_ascii(filename[dot + 1U]) != 'g' ||
        to_lower_ascii(filename[dot + 2U]) != 'r' ||
        to_lower_ascii(filename[dot + 3U]) != 'p') {
        return false;
    }
    int slot = 0;
    for (std::size_t i = 1U; i < dot; ++i) {
        if (!is_ascii_digit(filename[i])) {
            return false;
        }
        slot = slot * 10 + (filename[i] - '0');
    }
    return slot >= 1 && slot <= 999;
}

NODISCARD bool is_toml_save_filename(const std::string& filename) {
    if (filename.size() != 8U) {
        return false;
    }
    for (std::size_t i = 0U; i < 3U; ++i) {
        if (!is_ascii_digit(filename[i])) {
            return false;
        }
    }
    return to_lower_ascii(filename[3]) == '.' &&
        to_lower_ascii(filename[4]) == 't' &&
        to_lower_ascii(filename[5]) == 'o' &&
        to_lower_ascii(filename[6]) == 'm' &&
        to_lower_ascii(filename[7]) == 'l';
}

NODISCARD bool is_managed_backup_dir_name(const std::string& name) {
    // Format: cheat_YYYYMMDD_HHMMSS_NN (24 chars) or _NNN (25 chars).
    if (name.size() != 24U && name.size() != 25U) {
        return false;
    }
    if (name.compare(0U, 6U, "cheat_") != 0) {
        return false;
    }
    for (std::size_t i = 6U; i < 14U; ++i) {
        if (!is_ascii_digit(name[i])) {
            return false;
        }
    }
    if (name[14] != '_') {
        return false;
    }
    for (std::size_t i = 15U; i < 21U; ++i) {
        if (!is_ascii_digit(name[i])) {
            return false;
        }
    }
    if (name[21] != '_') {
        return false;
    }
    for (std::size_t i = 22U; i < name.size(); ++i) {
        if (!is_ascii_digit(name[i])) {
            return false;
        }
    }
    return true;
}

NODISCARD std::string format_timestamp(const std::chrono::system_clock::time_point now) {
    const std::time_t raw = std::chrono::system_clock::to_time_t(now);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &raw);
#else
    localtime_r(&raw, &local_tm);
#endif
    std::ostringstream out;
    out << std::put_time(&local_tm, "%Y%m%d_%H%M%S");
    return out.str();
}

NODISCARD std::string format_hex64(const std::uint64_t value) {
    std::ostringstream out;
    out << std::hex << std::setfill('0') << std::setw(16) << value;
    return out.str();
}

void collect_toml_subdir(
    const std::filesystem::path& save_root,
    const std::string_view subdir,
    std::vector<SaveFileEntry>& entries,
    std::string& error) {
    const auto dir = save_root / subdir;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return;
    }
    if (ec || !std::filesystem::is_directory(dir, ec)) {
        if (ec) {
            error = "無法讀取存檔資料夾: " + ec.message();
        }
        return;
    }
    for (const auto& item : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            error = "掃描存檔失敗: " + ec.message();
            return;
        }
        std::error_code item_ec;
        if (!item.is_regular_file(item_ec) || item_ec) {
            continue;
        }
        const auto name = item.path().filename().string();
        if (!is_toml_save_filename(name)) {
            continue;
        }
        const auto size = item.file_size(item_ec);
        if (item_ec) {
            error = "無法取得存檔大小: " + item_ec.message();
            return;
        }
        entries.push_back(SaveFileEntry{
            .source_path = item.path(),
            .relative_path = std::filesystem::path{subdir} / name,
            .size = static_cast<std::uint64_t>(size),
        });
    }
}

NODISCARD bool collect_save_files(
    const std::filesystem::path& save_root,
    std::vector<SaveFileEntry>& entries,
    std::string& error) {
    entries.clear();
    if (save_root.empty()) {
        return true;
    }
    std::error_code ec;
    if (!std::filesystem::exists(save_root, ec)) {
        if (ec) {
            error = "無法存取存檔目錄: " + ec.message();
            return false;
        }
        return true;
    }
    if (!std::filesystem::is_directory(save_root, ec)) {
        error = ec ? ("無法存取存檔目錄: " + ec.message()) : "存檔路徑不是資料夾";
        return false;
    }
    for (const auto& item : std::filesystem::directory_iterator(save_root, ec)) {
        if (ec) {
            error = "掃描存檔失敗: " + ec.message();
            return false;
        }
        std::error_code item_ec;
        if (!item.is_regular_file(item_ec) || item_ec) {
            continue;
        }
        const auto name = item.path().filename().string();
        if (!is_legacy_numbered_save_filename(name)) {
            continue;
        }
        const auto size = item.file_size(item_ec);
        if (item_ec) {
            error = "無法取得存檔大小: " + item_ec.message();
            return false;
        }
        entries.push_back(SaveFileEntry{
            .source_path = item.path(),
            .relative_path = std::filesystem::path{name},
            .size = static_cast<std::uint64_t>(size),
        });
    }
    collect_toml_subdir(save_root, "ngplus", entries, error);
    if (!error.empty()) {
        return false;
    }
    collect_toml_subdir(save_root, "completed", entries, error);
    if (!error.empty()) {
        return false;
    }
    std::ranges::sort(entries, [](const SaveFileEntry& a, const SaveFileEntry& b) {
        return a.relative_path.generic_string() < b.relative_path.generic_string();
    });
    return true;
}

NODISCARD bool copy_file_streaming(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string& error) {
    std::ifstream in(source, std::ios::binary);
    if (!in) {
        error = "無法開啟來源存檔: " + source.filename().string();
        return false;
    }
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "無法建立備份檔案: " + destination.filename().string();
        return false;
    }
    std::vector<char> buffer(kCopyBufferBytes);
    while (in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto read_count = in.gcount();
        if (read_count > 0) {
            out.write(buffer.data(), read_count);
            if (!out) {
                error = "寫入備份檔案失敗: " + destination.filename().string();
                return false;
            }
        }
    }
    if (!in.eof()) {
        error = "讀取來源存檔失敗: " + source.filename().string();
        return false;
    }
    out.flush();
    if (!out) {
        error = "更新備份檔案失敗: " + destination.filename().string();
        return false;
    }
    return true;
}

NODISCARD bool verify_file_identical_and_hash(
    const std::filesystem::path& source,
    const std::filesystem::path& staged,
    const std::uint64_t expected_size,
    std::uint64_t& digest_out,
    std::string& error) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(staged, ec) || ec) {
        error = "備份檔案不完整: " + staged.filename().string();
        return false;
    }
    const auto staged_size = std::filesystem::file_size(staged, ec);
    if (ec || static_cast<std::uint64_t>(staged_size) != expected_size) {
        error = "備份檔案大小不符: " + staged.filename().string();
        return false;
    }
    std::ifstream in_src(source, std::ios::binary);
    std::ifstream in_dst(staged, std::ios::binary);
    if (!in_src || !in_dst) {
        error = "無法核對備份檔案: " + staged.filename().string();
        return false;
    }
    std::vector<char> buf_src(kCopyBufferBytes);
    std::vector<char> buf_dst(kCopyBufferBytes);
    std::uint64_t hash = kFnv1aOffset;
    std::uint64_t total_read = 0U;
    while (true) {
        in_src.read(buf_src.data(), static_cast<std::streamsize>(buf_src.size()));
        in_dst.read(buf_dst.data(), static_cast<std::streamsize>(buf_dst.size()));
        const auto n_src = in_src.gcount();
        const auto n_dst = in_dst.gcount();
        if (n_src != n_dst) {
            error = "備份內容長度不符: " + staged.filename().string();
            return false;
        }
        if (n_src > 0) {
            if (!std::equal(buf_src.data(), buf_src.data() + n_src, buf_dst.data())) {
                error = "備份內容核對失敗: " + staged.filename().string();
                return false;
            }
            for (std::streamsize i = 0; i < n_src; ++i) {
                hash ^= static_cast<std::uint8_t>(buf_dst[static_cast<std::size_t>(i)]);
                hash *= kFnv1aPrime;
            }
            total_read += static_cast<std::uint64_t>(n_src);
        }
        if (in_src.eof() && in_dst.eof()) {
            break;
        }
        if (!in_src || !in_dst) {
            error = "核對備份讀取失敗: " + staged.filename().string();
            return false;
        }
    }
    if (total_read != expected_size) {
        error = "備份讀回長度不符: " + staged.filename().string();
        return false;
    }
    digest_out = hash;
    return true;
}

void prune_old_backups(
    const std::filesystem::path& backup_root,
    const std::size_t retention_count) {
    if (retention_count == 0U) {
        return;
    }
    std::vector<std::filesystem::path> managed_dirs;
    std::error_code ec;
    for (const auto& item : std::filesystem::directory_iterator(backup_root, ec)) {
        if (ec) {
            return;
        }
        std::error_code item_ec;
        if (!item.is_directory(item_ec) || item_ec) {
            continue;
        }
        const auto name = item.path().filename().string();
        if (!is_managed_backup_dir_name(name)) {
            continue;
        }
        const auto manifest = item.path() / kCheatBackupManifestFileName;
        if (!std::filesystem::is_regular_file(manifest, item_ec) || item_ec) {
            continue;
        }
        managed_dirs.push_back(item.path());
    }
    std::ranges::sort(managed_dirs, [](const auto& a, const auto& b) {
        return a.filename().string() < b.filename().string();
    });
    if (managed_dirs.size() <= retention_count) {
        return;
    }
    const auto remove_count = managed_dirs.size() - retention_count;
    for (std::size_t i = 0U; i < remove_count; ++i) {
        std::error_code rm_ec;
        std::filesystem::remove_all(managed_dirs[i], rm_ec);
    }
}

void remove_staging_quietly(const std::filesystem::path& staging_dir) {
    if (staging_dir.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::remove_all(staging_dir, ec);
}

NODISCARD bool has_inventory_slot_for(
    const model::RuntimeRangerHeader& header,
    const model::ItemId item_id) noexcept {
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        if (header.inventory_item(slot) == item_id ||
            header.inventory_item(slot).value == -1) {
            return true;
        }
    }
    return false;
}

NODISCARD std::optional<std::size_t> find_first_inventory_slot(
    const model::RuntimeRangerHeader& header,
    const std::int16_t item_id) noexcept {
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        if (header.inventory_item(slot).value == item_id) {
            return slot;
        }
    }
    return std::nullopt;
}

NODISCARD std::span<const std::uint8_t> raw_item_name_bytes(
    const model::ItemRecord& item) noexcept {
    const std::size_t offset = item.word(model::item_word::show_introduction) == 0
        ? model::item_word::name_byte
        : model::item_word::secondary_name_begin * 2U;
    const std::size_t max_bytes = item.word(model::item_word::show_introduction) == 0
        ? model::item_word::name_bytes
        : model::item_word::secondary_name_count * 2U;
    const auto field = std::span<const std::uint8_t>{item.bytes}.subspan(offset, max_bytes);
    const auto end = std::find(field.begin(), field.end(), std::uint8_t{0U});
    return field.first(static_cast<std::size_t>(end - field.begin()));
}

NODISCARD bool is_ideographic_space_at(
    const std::u8string_view text,
    const std::size_t index) noexcept {
    return index + 2U < text.size() &&
        static_cast<std::uint8_t>(text[index]) == 0xE3U &&
        static_cast<std::uint8_t>(text[index + 1U]) == 0x80U &&
        static_cast<std::uint8_t>(text[index + 2U]) == 0x80U;
}

NODISCARD std::optional<std::u8string> decode_valid_big5_name(
    const std::span<const std::uint8_t> raw) {
    if (raw.empty()) {
        return std::nullopt;
    }
    auto decoded = text::decode_big5(text::Big5TextView{raw});
    if (!decoded.has_value()) {
        return std::nullopt;
    }
    // Trim trailing ASCII whitespace and full-width ideographic space (U+3000).
    while (!decoded->empty()) {
        const auto last = static_cast<std::uint8_t>(decoded->back());
        if (last == ' ' || last == '\t' || last == '\r' || last == '\n') {
            decoded->pop_back();
            continue;
        }
        if (decoded->size() >= 3U && is_ideographic_space_at(*decoded, decoded->size() - 3U)) {
            decoded->resize(decoded->size() - 3U);
            continue;
        }
        break;
    }
    bool has_visible_char = false;
    for (std::size_t i = 0U; i < decoded->size();) {
        const auto byte = static_cast<std::uint8_t>((*decoded)[i]);
        if (byte < 0x20U) {
            return std::nullopt;
        }
        if (byte == ' ') {
            ++i;
            continue;
        }
        if (is_ideographic_space_at(*decoded, i)) {
            i += 3U;
            continue;
        }
        has_visible_char = true;
        if (byte < 0x80U) {
            ++i;
        } else if ((byte & 0xE0U) == 0xC0U) {
            i += 2U;
        } else if ((byte & 0xF0U) == 0xE0U) {
            i += 3U;
        } else {
            i += 4U;
        }
    }
    if (!has_visible_char) {
        return std::nullopt;
    }
    return decoded;
}

NODISCARD std::optional<std::u8string> decode_valid_item_name(
    const model::ItemRecord& item) {
    return decode_valid_big5_name(raw_item_name_bytes(item));
}

NODISCARD std::optional<std::u8string> decode_valid_magic_name(
    const model::MagicRecord& magic) {
    const auto field = std::span<const std::uint8_t>{magic.bytes}.subspan(
        model::magic_word::name_byte, model::magic_word::name_bytes);
    const auto end = std::find(field.begin(), field.end(), std::uint8_t{0U});
    return decode_valid_big5_name(field.first(static_cast<std::size_t>(end - field.begin())));
}

NODISCARD std::string utf8_to_std_string(const std::u8string_view text) {
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

}  // namespace

std::filesystem::path default_cheat_backup_root(
    const std::filesystem::path& save_root) {
    auto normalized = save_root;
    while (normalized.has_filename() && normalized.filename() == ".") {
        normalized = normalized.parent_path();
    }
    if (!normalized.has_filename() && normalized.has_parent_path()) {
        normalized = normalized.parent_path();
    }
    const auto parent = normalized.parent_path();
    if (parent.empty()) {
        return std::filesystem::path{"save_backup"};
    }
    return parent / "save_backup";
}

CheatBackupResult create_cheat_backup(
    const std::filesystem::path& save_root,
    const CheatBackupOptions& options) {
    CheatBackupResult result;
    std::vector<SaveFileEntry> entries;
    std::string error;
    if (!collect_save_files(save_root, entries, error)) {
        result.status = CheatBackupStatus::failed;
        result.detail = std::move(error);
        return result;
    }
    if (entries.empty()) {
        result.status = CheatBackupStatus::no_saves_found;
        result.detail = "no existing saves";
        return result;
    }

    const auto backup_root = options.backup_root.empty()
        ? default_cheat_backup_root(save_root)
        : options.backup_root;
    std::error_code ec;
    std::filesystem::create_directories(backup_root, ec);
    if (ec || !std::filesystem::is_directory(backup_root, ec)) {
        result.status = CheatBackupStatus::failed;
        result.detail = ec ? ("無法建立備份資料夾: " + ec.message()) : "備份路徑不是資料夾";
        return result;
    }

    std::uint64_t total_bytes = kBackupSpaceMarginBytes;
    for (const auto& entry : entries) {
        if (entry.size > std::numeric_limits<std::uint64_t>::max() - total_bytes) {
            result.status = CheatBackupStatus::failed;
            result.detail = "存檔總大小溢位";
            return result;
        }
        total_bytes += entry.size;
    }

    if (options.space_check_override) {
        if (!options.space_check_override(backup_root, total_bytes, error)) {
            result.status = CheatBackupStatus::failed;
            result.detail = error.empty() ? "儲存空間不足，無法備份" : std::move(error);
            return result;
        }
    } else {
        const auto space = std::filesystem::space(backup_root, ec);
        if (!ec && space.available < total_bytes) {
            result.status = CheatBackupStatus::failed;
            result.detail = "儲存空間不足，無法備份";
            return result;
        }
    }

    const auto now = options.clock ? options.clock() : std::chrono::system_clock::now();
    const auto stamp = format_timestamp(now);
    std::string dir_name;
    std::filesystem::path target_dir;
    std::filesystem::path staging_dir;
    for (int seq = 0; seq < 1000; ++seq) {
        std::ostringstream name;
        name << "cheat_" << stamp << '_' << std::setfill('0') << std::setw(2) << seq;
        const auto candidate_name = name.str();
        const auto candidate_target = backup_root / candidate_name;
        const auto candidate_staging = backup_root / (".staging_" + candidate_name);
        std::error_code exists_ec;
        if (!std::filesystem::exists(candidate_target, exists_ec) &&
            !std::filesystem::exists(candidate_staging, exists_ec)) {
            dir_name = candidate_name;
            target_dir = candidate_target;
            staging_dir = candidate_staging;
            break;
        }
    }
    if (dir_name.empty()) {
        result.status = CheatBackupStatus::failed;
        result.detail = "同一秒內備份次數過多";
        return result;
    }

    std::filesystem::create_directory(staging_dir, ec);
    if (ec) {
        result.status = CheatBackupStatus::failed;
        result.detail = "無法建立暫存備份資料夾: " + ec.message();
        return result;
    }

    std::ostringstream manifest;
    manifest << "# OpenLegend Cheat Backup\n";
    manifest << "timestamp=" << stamp << '\n';
    manifest << "file_count=" << entries.size() << '\n';

    std::size_t copied_count = 0U;
    for (const auto& entry : entries) {
        const auto dest = staging_dir / entry.relative_path;
        std::filesystem::create_directories(dest.parent_path(), ec);
        if (ec) {
            remove_staging_quietly(staging_dir);
            result.status = CheatBackupStatus::failed;
            result.detail = "無法建立備份子資料夾: " + ec.message();
            return result;
        }
        const bool copied = options.copy_file_override
            ? options.copy_file_override(entry.source_path, dest, error)
            : copy_file_streaming(entry.source_path, dest, error);
        if (!copied) {
            remove_staging_quietly(staging_dir);
            result.status = CheatBackupStatus::failed;
            result.detail = error.empty() ? "複製存檔失敗" : std::move(error);
            return result;
        }
        std::uint64_t digest = 0U;
        if (!verify_file_identical_and_hash(entry.source_path, dest, entry.size, digest, error)) {
            remove_staging_quietly(staging_dir);
            result.status = CheatBackupStatus::failed;
            result.detail = std::move(error);
            return result;
        }
        manifest << entry.relative_path.generic_string() << '\t'
                 << entry.size << '\t'
                 << format_hex64(digest) << '\n';
        ++copied_count;
    }

    if (copied_count != entries.size()) {
        remove_staging_quietly(staging_dir);
        result.status = CheatBackupStatus::failed;
        result.detail = "備份檔案數量不符";
        return result;
    }

    const auto manifest_text = manifest.str();
    const auto manifest_path = staging_dir / kCheatBackupManifestFileName;
    {
        std::ofstream manifest_out(manifest_path, std::ios::binary | std::ios::trunc);
        if (!manifest_out) {
            remove_staging_quietly(staging_dir);
            result.status = CheatBackupStatus::failed;
            result.detail = "無法寫入備份清單";
            return result;
        }
        manifest_out.write(manifest_text.data(), static_cast<std::streamsize>(manifest_text.size()));
        manifest_out.flush();
        if (!manifest_out) {
            remove_staging_quietly(staging_dir);
            result.status = CheatBackupStatus::failed;
            result.detail = "寫入備份清單失敗";
            return result;
        }
    }
    const auto manifest_size = std::filesystem::file_size(manifest_path, ec);
    if (ec || manifest_size != manifest_text.size()) {
        remove_staging_quietly(staging_dir);
        result.status = CheatBackupStatus::failed;
        result.detail = "備份清單核對失敗";
        return result;
    }

    std::filesystem::rename(staging_dir, target_dir, ec);
    if (ec) {
        remove_staging_quietly(staging_dir);
        result.status = CheatBackupStatus::failed;
        result.detail = "完成備份重新命名失敗: " + ec.message();
        return result;
    }

    // Prune old managed backups ONLY after the new backup is fully verified and renamed.
    prune_old_backups(backup_root, options.retention_count);

    result.status = CheatBackupStatus::created;
    result.backup_dir = std::move(target_dir);
    result.file_count = copied_count;
    return result;
}

std::int64_t current_item_count(
    const model::RuntimeRangerHeader& header,
    const std::int16_t item_id) noexcept {
    std::int64_t total = 0;
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        if (header.inventory_item(slot).value == item_id) {
            const auto sum = model::checked_add(total, header.inventory_count(slot));
            if (!sum.has_value()) {
                return std::numeric_limits<std::int64_t>::max();
            }
            total = *sum;
        }
    }
    return total;
}

std::int64_t current_silver(const model::RuntimeRangerHeader& header) noexcept {
    return current_item_count(header, model::kCheatSilverItemId);
}

std::optional<CheatItemUsage> find_item_usage(
    const model::RuntimeRangerState& ranger,
    const std::int16_t item_id) {
    if (item_id < 0 || static_cast<std::size_t>(item_id) >= ranger.items.size()) {
        return std::nullopt;
    }
    const auto& item = ranger.items[static_cast<std::size_t>(item_id)];
    const auto user_id = item.word(model::item_word::user);
    if (user_id >= 0 && static_cast<std::size_t>(user_id) < ranger.roles.size()) {
        const auto idx = static_cast<std::size_t>(user_id);
        const auto& role = ranger.roles[idx];
        bool equipped = role.equipment[0].value == item_id ||
            role.equipment[1].value == item_id;
        bool practicing = role.practice_item.value == item_id;
        if (!equipped && !practicing) {
            const auto item_type = item.word(model::item_word::item_type);
            if (item_type == 1) {
                equipped = true;
            } else if (item_type == 2) {
                practicing = true;
            }
        }
        return CheatItemUsage{idx, role.name, equipped, practicing};
    }

    // Only check party members and roles that have joined; unjoined NPCs in
    // RANGER.GRP carry default equipment IDs while item_word::user is -1.
    for (std::size_t idx = 0U; idx < ranger.roles.size(); ++idx) {
        const auto& role = ranger.roles[idx];
        if (!is_party_member(ranger.header, idx) && !role.ever_joined) {
            continue;
        }
        if (role.equipment[0].value == item_id || role.equipment[1].value == item_id) {
            return CheatItemUsage{idx, role.name, true, false};
        }
        if (role.practice_item.value == item_id) {
            return CheatItemUsage{idx, role.name, false, true};
        }
    }
    return std::nullopt;
}

std::u8string format_item_in_use_reason(const CheatItemUsage& usage) {
    const std::u8string_view who = usage.role_name.empty()
        ? std::u8string_view{u8"角色"}
        : std::u8string_view{usage.role_name};
    std::u8string reason = u8"此物品正被";
    reason.append(who);
    if (usage.equipped) {
        reason.append(u8"裝備，不可設為0");
    } else if (usage.practicing) {
        reason.append(u8"修煉，不可設為0");
    } else {
        reason.append(u8"使用，不可設為0");
    }
    return reason;
}

std::vector<CheatItemCatalogEntry> build_cheat_item_catalog(
    const model::RuntimeRangerState& ranger) {
    std::vector<CheatItemCatalogEntry> catalog;
    catalog.reserve(ranger.items.size());
    for (std::size_t idx = 0U; idx < ranger.items.size(); ++idx) {
        if (idx > static_cast<std::size_t>(std::numeric_limits<std::int16_t>::max())) {
            break;
        }
        const auto item_id = static_cast<std::int16_t>(idx);
        if (item_id == model::kCheatSilverItemId) {
            continue;
        }
        const auto& item = ranger.items[idx];
        if (item.word(model::item_word::id) != item_id) {
            continue;
        }
        auto name = decode_valid_item_name(item);
        if (!name.has_value()) {
            continue;
        }
        const auto category = model::classify_cheat_item(
            item_id,
            item.word(model::item_word::item_type),
            item.word(model::item_word::equipment_type));
        catalog.push_back(CheatItemCatalogEntry{
            .item_id = item_id,
            .category = category,
            .name = std::move(*name),
            .quantity = current_item_count(ranger.header, item_id),
            .usage = find_item_usage(ranger, item_id),
        });
    }
    return catalog;
}

bool is_valid_cheat_magic(
    const model::RuntimeRangerState& ranger,
    const std::int16_t magic_id) {
    if (magic_id <= 0 || static_cast<std::size_t>(magic_id) >= ranger.magics.size()) {
        return false;
    }
    const auto& magic = ranger.magics[static_cast<std::size_t>(magic_id)];
    if (magic.word(model::magic_word::id) != magic_id) {
        return false;
    }
    const auto magic_type = magic.word(model::magic_word::magic_type);
    const auto effect_id = magic.word(model::magic_word::effect_id);
    if (magic_type < model::kCheatMagicTypeMin || magic_type > model::kCheatMagicTypeMax ||
        effect_id < 0 || static_cast<std::size_t>(effect_id) >= model::kCheatBattleEffectCount) {
        return false;
    }
    return decode_valid_magic_name(magic).has_value();
}

std::vector<CheatMagicCatalogEntry> build_cheat_magic_catalog(
    const model::RuntimeRangerState& ranger) {
    std::vector<CheatMagicCatalogEntry> catalog;
    catalog.reserve(ranger.magics.size());
    for (std::size_t idx = 1U; idx < ranger.magics.size(); ++idx) {
        if (idx > static_cast<std::size_t>(std::numeric_limits<std::int16_t>::max())) {
            break;
        }
        const auto magic_id = static_cast<std::int16_t>(idx);
        if (!is_valid_cheat_magic(ranger, magic_id)) {
            continue;
        }
        auto name = decode_valid_magic_name(ranger.magics[idx]);
        if (!name.has_value()) {
            continue;
        }
        catalog.push_back(CheatMagicCatalogEntry{
            .magic_id = magic_id,
            .name = std::move(*name),
        });
    }
    return catalog;
}

std::size_t learned_magic_count(const model::RoleState& role) noexcept {
    std::size_t count = 0U;
    for (const auto magic_id : role.magic_ids) {
        if (magic_id.value > 0) {
            ++count;
        }
    }
    return count;
}

bool role_has_magic(
    const model::RoleState& role,
    const std::int16_t magic_id) noexcept {
    if (magic_id <= 0) {
        return false;
    }
    for (const auto entry : role.magic_ids) {
        if (entry.value == magic_id) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> first_empty_magic_slot(
    const model::RoleState& role) noexcept {
    for (std::size_t slot = 0U; slot < role.magic_ids.size(); ++slot) {
        if (role.magic_ids[slot].value <= 0) {
            return slot;
        }
    }
    return std::nullopt;
}

CheatPracticeFillInfo evaluate_practice_fill(
    const model::RuntimeRangerState& ranger,
    const std::size_t role_index,
    const model::PracticeRules& practice_rules,
    const bool new_game_plus) {
    CheatPracticeFillInfo info{};
    if (role_index >= ranger.roles.size() || !is_party_member(ranger.header, role_index)) {
        info.status = CheatPracticeFillStatus::no_manual;
        info.reason = u8"目標角色不在目前隊伍中";
        return info;
    }
    const auto& role = ranger.roles[role_index];
    info.current_experience = role.item_experience;
    const auto practice_id = role.practice_item.value;
    if (practice_id < 0 || static_cast<std::size_t>(practice_id) >= ranger.items.size()) {
        info.status = CheatPracticeFillStatus::no_manual;
        info.reason = u8"目前沒有正在修煉的秘笈";
        return info;
    }
    const auto item_idx = static_cast<std::size_t>(practice_id);
    const auto& item = ranger.items[item_idx];
    if (item.word(model::item_word::item_type) != 2) {
        info.status = CheatPracticeFillStatus::no_manual;
        info.reason = u8"目前沒有正在修煉的秘笈";
        return info;
    }
    if (auto name = decode_valid_item_name(item); name.has_value()) {
        info.manual_name = std::move(*name);
    } else {
        const auto id_str = std::to_string(practice_id);
        info.manual_name = u8"#";
        info.manual_name.append(reinterpret_cast<const char8_t*>(id_str.data()), id_str.size());
    }
    const auto cost = model::manual_experience_requirement(role, item, item_idx, practice_rules);
    if (!cost.has_value()) {
        info.status = CheatPracticeFillStatus::cannot_calculate;
        info.reason = u8"無法計算修煉所需經驗";
        return info;
    }
    info.required_experience = cost->experience;
    if (role.item_experience >= cost->experience) {
        info.status = CheatPracticeFillStatus::already_full;
        info.reason = u8"修煉經驗已補滿";
        return info;
    }
    if (!new_game_plus && cost->experience > model::kCheatLegacyItemExperienceMax) {
        info.status = CheatPracticeFillStatus::exceeds_legacy_limit;
        info.reason = u8"原版存檔修煉所需經驗超過 65535，無法寫入";
        return info;
    }
    info.status = CheatPracticeFillStatus::ready;
    return info;
}

CheatApplyResult apply_fill_practice_experience(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const model::PracticeRules& practice_rules,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    const auto info = evaluate_practice_fill(
        snapshot.ranger, role_index, practice_rules, snapshot.configuration.enabled);
    if (info.status != CheatPracticeFillStatus::ready) {
        return {false, false, utf8_to_std_string(info.reason)};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    if (role.item_experience >= info.required_experience) {
        return {false, false, "修煉經驗已補滿"};
    }
    role.item_experience = info.required_experience;
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_upgrade_all_magics_to_10(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    constexpr auto kTargetProf =
        model::cheat_magic_proficiency_for_level(model::kCheatMagicUpgradeAllLevel);
    bool changed = false;
    for (std::size_t slot = 0U; slot < role.magic_ids.size(); ++slot) {
        if (role.magic_ids[slot].value <= 0) {
            continue;
        }
        const auto current_level =
            model::cheat_magic_level_from_proficiency(role.magic_levels[slot]);
        if (current_level < model::kCheatMagicUpgradeAllLevel) {
            role.magic_levels[slot] = kTargetProf;
            changed = true;
        }
    }
    if (!changed) {
        return {true, false, {}};
    }
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_magic_slot_level(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const std::size_t slot_index,
    const std::int64_t target_level,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    if (slot_index >= model::role_word::magic_count) {
        return {false, false, "無效的武功欄位"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    if (role.magic_ids[slot_index].value <= 0) {
        return {false, false, "此欄位沒有武功"};
    }
    const auto current_level =
        model::cheat_magic_level_from_proficiency(role.magic_levels[slot_index]);
    const auto max_level = model::cheat_magic_level_max(candidate.configuration.enabled);
    if (target_level == current_level) {
        return {true, false, {}};
    }
    if (current_level > max_level) {
        return {false, false, "目前等級已高於上限，不可降低"};
    }
    if (target_level < model::kCheatMagicLevelMin || target_level > max_level) {
        return {false, false, "武功等級超出允許範圍"};
    }
    role.magic_levels[slot_index] = model::cheat_magic_proficiency_for_level(target_level);
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_add_magic(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const std::int16_t magic_id,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    if (!is_valid_cheat_magic(snapshot.ranger, magic_id)) {
        return {false, false, "無效的武功編號"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    if (role_has_magic(role, magic_id)) {
        return {false, false, "該武功已學會，不可重複"};
    }
    const auto empty_slot = first_empty_magic_slot(role);
    if (!empty_slot.has_value()) {
        return {false, false, "武功格已滿（10格），請先替換或移除"};
    }
    role.magic_ids[*empty_slot] = model::MagicId{magic_id};
    role.magic_levels[*empty_slot] = 0;
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_replace_magic(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const std::size_t slot_index,
    const std::int16_t magic_id,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    if (slot_index >= model::role_word::magic_count) {
        return {false, false, "無效的武功欄位"};
    }
    if (!is_valid_cheat_magic(snapshot.ranger, magic_id)) {
        return {false, false, "無效的武功編號"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    if (role.magic_ids[slot_index].value <= 0) {
        return {false, false, "此欄位沒有武功"};
    }
    if (role_has_magic(role, magic_id)) {
        return {false, false, "該武功已學會，不可重複"};
    }
    role.magic_ids[slot_index] = model::MagicId{magic_id};
    role.magic_levels[slot_index] = 0;
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_remove_magic(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const std::size_t slot_index,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    if (slot_index >= model::role_word::magic_count) {
        return {false, false, "無效的武功欄位"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    if (role.magic_ids[slot_index].value <= 0) {
        return {false, false, "此欄位沒有武功"};
    }
    if (learned_magic_count(role) <= 1U) {
        return {false, false, "最後一種武功不可移除"};
    }
    std::array<model::MagicId, model::role_word::magic_count> new_ids{};
    std::array<std::int64_t, model::role_word::magic_level_count> new_levels{};
    std::size_t out_slot = 0U;
    for (std::size_t i = 0U; i < model::role_word::magic_count; ++i) {
        if (i == slot_index || role.magic_ids[i].value <= 0) {
            continue;
        }
        new_ids[out_slot] = role.magic_ids[i];
        new_levels[out_slot] = role.magic_levels[i];
        ++out_slot;
    }
    for (std::size_t i = out_slot; i < model::role_word::magic_count; ++i) {
        new_ids[i] = model::MagicId{0};
        new_levels[i] = 0;
    }
    role.magic_ids = new_ids;
    role.magic_levels = new_levels;
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

bool is_party_member(
    const model::RuntimeRangerHeader& header,
    const std::size_t role_index) noexcept {
    for (std::size_t slot = 0U; slot < model::kTeamMemberCount; ++slot) {
        const auto role_id = header.team_member(slot).value;
        if (role_id >= 0 && static_cast<std::size_t>(role_id) == role_index) {
            return true;
        }
    }
    return false;
}

bool validate_snapshot_for_current_format(
    const model::RuntimeGameSnapshot& candidate,
    const CheatValidationContext& context,
    std::string& error) {
    if (!candidate.valid_for_persistence()) {
        error = "數值不符合存檔規則，已拒絕套用";
        return false;
    }
    for (std::size_t slot = 0U; slot < model::kTeamMemberCount; ++slot) {
        const auto role_id = candidate.ranger.header.team_member(slot).value;
        if (role_id < 0) {
            continue;
        }
        const auto idx = static_cast<std::size_t>(role_id);
        if (idx >= candidate.ranger.roles.size()) {
            error = "隊員索引無效";
            return false;
        }
        const auto& role = candidate.ranger.roles[idx];
        if (role.physical_power < model::kCheatPhysicalPowerMin ||
            role.physical_power > model::kCheatPhysicalPowerMax ||
            role.iq < 0 || role.iq > 100 ||
            role.mp_type < model::kCheatMpTypeMin ||
            role.mp_type > model::kCheatMpTypeMax ||
            role.attack_twice < model::kCheatAttackTwiceMin ||
            role.attack_twice > model::kCheatAttackTwiceMax ||
            role.hp < 0 || role.hp > role.maximum_hp ||
            role.mp < 0 || role.mp > role.maximum_mp) {
            error = "隊員屬性超出允許範圍";
            return false;
        }
    }
    if (!candidate.configuration.enabled) {
        std::string problem;
        if (!model::encode_legacy_snapshot(candidate, &problem).has_value()) {
            error = problem.empty() ? "無法編碼為原版存檔格式" : problem;
            return false;
        }
        return true;
    }
    if (context.baseline == nullptr || context.fingerprints == nullptr) {
        error = "多周目存檔驗證資料不足";
        return false;
    }
    const persistence::TomlSnapshotContext toml_context{
        *context.baseline,
        *context.fingerprints,
        candidate.configuration,
    };
    const auto encoded = persistence::encode_toml_snapshot(
        candidate,
        {persistence::TomlSaveKind::ordinary,
         persistence::SaveSlot::one,
         "2026-01-01T00:00:00Z"},
        toml_context);
    if (!encoded) {
        error = encoded.detail.empty() ? "無法編碼為多周目存檔格式" : encoded.detail;
        return false;
    }
    return true;
}

CheatApplyResult apply_party_full_heal(
    model::RuntimeGameSnapshot& snapshot,
    const CheatValidationContext& context) {
    auto candidate = snapshot;
    bool changed = false;
    for (std::size_t slot = 0U; slot < model::kTeamMemberCount; ++slot) {
        const auto role_id = candidate.ranger.header.team_member(slot).value;
        if (role_id < 0 || static_cast<std::size_t>(role_id) >= candidate.ranger.roles.size()) {
            continue;
        }
        auto& role = candidate.ranger.roles[static_cast<std::size_t>(role_id)];
        if (role.hp != role.maximum_hp ||
            role.mp != role.maximum_mp ||
            role.physical_power != model::kCheatPhysicalPowerMax ||
            role.hurt != 0 ||
            role.poison != 0) {
            role.hp = role.maximum_hp;
            role.mp = role.maximum_mp;
            role.physical_power = model::kCheatPhysicalPowerMax;
            role.hurt = 0;
            role.poison = 0;
            changed = true;
        }
    }
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    // Commit in-place so WorldSession/SceneSession references remain valid.
    snapshot = std::move(candidate);
    return {true, changed, {}};
}

CheatApplyResult apply_silver(
    model::RuntimeGameSnapshot& snapshot,
    std::int64_t target_amount,
    const bool fill_to_max_mode,
    const CheatValidationContext& context) {
    auto candidate = snapshot;
    const auto existing = current_silver(candidate.ranger.header);
    if (fill_to_max_mode) {
        if (existing >= model::kCheatSilverMax) {
            return {true, false, {}};
        }
        target_amount = model::kCheatSilverMax;
    } else {
        if (target_amount == existing) {
            return {true, false, {}};
        }
        if (target_amount < model::kCheatSilverMin ||
            target_amount > model::kCheatSilverMax) {
            return {false, false, "銀兩數值超出 0 至 30000 範圍"};
        }
    }

    const model::ItemId silver_id{model::kCheatSilverItemId};
    if (target_amount == 0) {
        for (std::size_t guard = 0U; guard < model::kInventoryCount; ++guard) {
            const auto remaining = current_silver(candidate.ranger.header);
            if (remaining <= 0) {
                break;
            }
            if (!candidate.ranger.header.change_first_inventory(silver_id, -remaining)) {
                return {false, false, "扣除銀兩時發生溢位"};
            }
        }
    } else if (existing > 0) {
        const auto delta = model::checked_subtract(target_amount, existing);
        if (!delta.has_value() ||
            !candidate.ranger.header.change_first_inventory(silver_id, *delta)) {
            return {false, false, "調整銀兩時發生溢位"};
        }
    } else {
        if (!has_inventory_slot_for(candidate.ranger.header, silver_id)) {
            return {false, false, "物品欄已滿，無法新增銀兩"};
        }
        if (!candidate.ranger.header.add_inventory(silver_id, target_amount)) {
            return {false, false, "新增銀兩時發生溢位"};
        }
    }

    // Do NOT trust RuntimeRangerHeader::add_inventory() return value alone:
    // verify the actual resulting silver count matches the requested target.
    const auto actual = current_silver(candidate.ranger.header);
    if (actual != target_amount) {
        return {false, false, "物品欄已滿或數量不符，未作任何修改"};
    }

    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_item_quantity(
    model::RuntimeGameSnapshot& snapshot,
    const std::int16_t item_id,
    const std::int64_t target_amount,
    const CheatValidationContext& context) {
    if (item_id < 0 || static_cast<std::size_t>(item_id) >= snapshot.ranger.items.size() ||
        item_id == model::kCheatSilverItemId ||
        snapshot.ranger.items[static_cast<std::size_t>(item_id)].word(model::item_word::id) != item_id) {
        return {false, false, "無效的物品編號"};
    }

    auto candidate = snapshot;
    const auto existing = current_item_count(candidate.ranger.header, item_id);
    if (target_amount == existing) {
        return {true, false, {}};
    }
    if (target_amount < model::kCheatItemMin || target_amount > model::kCheatItemMax) {
        return {false, false, "物品數量超出 0 至 999 範圍"};
    }

    const model::ItemId id{item_id};
    if (target_amount == 0) {
        if (const auto usage = find_item_usage(candidate.ranger, item_id); usage.has_value()) {
            return {false, false, utf8_to_std_string(format_item_in_use_reason(*usage))};
        }
        for (std::size_t guard = 0U; guard < model::kInventoryCount; ++guard) {
            const auto slot = find_first_inventory_slot(candidate.ranger.header, item_id);
            if (!slot.has_value()) {
                break;
            }
            const auto count = candidate.ranger.header.inventory_count(*slot);
            if (count <= 0) {
                return {false, false, "物品欄位數量異常，未作任何修改"};
            }
            if (!candidate.ranger.header.change_first_inventory(id, -count)) {
                return {false, false, "移除物品時發生溢位"};
            }
        }
    } else if (existing > 0 && target_amount > existing) {
        // Never call add_inventory() on an existing item: upstream adds to every duplicate slot.
        const auto delta = model::checked_subtract(target_amount, existing);
        if (!delta.has_value() || !candidate.ranger.header.change_first_inventory(id, *delta)) {
            return {false, false, "調整物品數量時發生溢位"};
        }
    } else if (existing > 0 && target_amount < existing) {
        std::int64_t remaining_to_remove = existing - target_amount;
        for (std::size_t guard = 0U; guard < model::kInventoryCount && remaining_to_remove > 0; ++guard) {
            const auto slot = find_first_inventory_slot(candidate.ranger.header, item_id);
            if (!slot.has_value()) {
                break;
            }
            const auto count = candidate.ranger.header.inventory_count(*slot);
            if (count <= 0) {
                return {false, false, "物品欄位數量異常，未作任何修改"};
            }
            const auto step = std::min(count, remaining_to_remove);
            if (!candidate.ranger.header.change_first_inventory(id, -step)) {
                return {false, false, "調整物品數量時發生溢位"};
            }
            remaining_to_remove -= step;
        }
    } else {
        if (!has_inventory_slot_for(candidate.ranger.header, id)) {
            return {false, false, "物品欄已滿（200格），無法新增物品"};
        }
        static_cast<void>(candidate.ranger.header.add_inventory(id, target_amount));
    }

    // Do NOT trust RuntimeRangerHeader::add_inventory() return value alone:
    // verify the actual resulting total matches the requested target.
    const auto actual = current_item_count(candidate.ranger.header, item_id);
    if (actual != target_amount) {
        return {false, false, "物品欄已滿或數量不符，未作任何修改"};
    }

    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_role_edits(
    model::RuntimeGameSnapshot& snapshot,
    const std::size_t role_index,
    const std::span<const CheatRoleEdit> edits,
    const CheatValidationContext& context) {
    if (role_index >= snapshot.ranger.roles.size() ||
        !is_party_member(snapshot.ranger.header, role_index)) {
        return {false, false, "目標角色不在目前隊伍中"};
    }
    auto candidate = snapshot;
    auto& role = candidate.ranger.roles[role_index];
    const auto original_role = role;
    const bool new_game_plus = candidate.configuration.enabled;

    bool changed = false;
    bool max_hp_edited = false;
    bool max_mp_edited = false;
    bool hp_explicitly_edited = false;
    bool mp_explicitly_edited = false;

    // Phase 1: apply maximum_hp / maximum_mp first so dynamic hp/mp bounds use updated caps.
    for (const auto& edit : edits) {
        if (edit.attribute != model::CheatAttribute::maximum_hp &&
            edit.attribute != model::CheatAttribute::maximum_mp) {
            continue;
        }
        const auto current_val = model::role_attribute_value(original_role, edit.attribute);
        if (edit.value == current_val) {
            continue;
        }
        const auto bounds = model::cheat_attribute_bounds(
            edit.attribute, new_game_plus, role.maximum_hp, role.maximum_mp);
        if (!bounds.contains(edit.value)) {
            return {false, false, "上限屬性數值超出允許範圍"};
        }
        model::set_role_attribute_value(role, edit.attribute, edit.value);
        if (edit.attribute == model::CheatAttribute::maximum_hp) {
            max_hp_edited = true;
        } else {
            max_mp_edited = true;
        }
        changed = true;
    }

    if (max_hp_edited && role.hp > role.maximum_hp) {
        role.hp = role.maximum_hp;
    }
    if (max_mp_edited && role.mp > role.maximum_mp) {
        role.mp = role.maximum_mp;
    }

    // Phase 2: apply remaining edited attributes; leave untouched attributes as-is
    // even if they already exceed menu maximums.
    for (const auto& edit : edits) {
        if (edit.attribute == model::CheatAttribute::maximum_hp ||
            edit.attribute == model::CheatAttribute::maximum_mp) {
            continue;
        }
        if (edit.attribute == model::CheatAttribute::count) {
            return {false, false, "無效的屬性欄位"};
        }
        const auto original_val = model::role_attribute_value(original_role, edit.attribute);
        if (edit.value == original_val) {
            continue;
        }
        const auto bounds = model::cheat_attribute_bounds(
            edit.attribute, new_game_plus, role.maximum_hp, role.maximum_mp);
        if (!bounds.contains(edit.value)) {
            return {false, false, "屬性數值超出允許範圍"};
        }
        model::set_role_attribute_value(role, edit.attribute, edit.value);
        if (edit.attribute == model::CheatAttribute::hp) {
            hp_explicitly_edited = true;
        } else if (edit.attribute == model::CheatAttribute::mp) {
            mp_explicitly_edited = true;
        }
        changed = true;
    }

    if (!hp_explicitly_edited && role.hp > role.maximum_hp && max_hp_edited) {
        role.hp = role.maximum_hp;
    }
    if (!mp_explicitly_edited && role.mp > role.maximum_mp && max_mp_edited) {
        role.mp = role.maximum_mp;
    }

    if (!changed) {
        return {true, false, {}};
    }

    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, true, {}};
}

CheatApplyResult apply_battle_assist_party_fill(
    model::RuntimeGameSnapshot& snapshot,
    const model::BattleAssistConfig& locks_to_apply,
    const CheatValidationContext& context) {
    if (!locks_to_apply.any_stat_lock_enabled()) {
        return {true, false, {}};
    }
    auto candidate = snapshot;
    bool changed = false;
    for (std::size_t slot = 0U; slot < model::kTeamMemberCount; ++slot) {
        const auto role_id = candidate.ranger.header.team_member(slot).value;
        if (role_id < 0 || static_cast<std::size_t>(role_id) >= candidate.ranger.roles.size()) {
            continue;
        }
        auto& role = candidate.ranger.roles[static_cast<std::size_t>(role_id)];
        if (model::enforce_battle_assist_locks(role, locks_to_apply)) {
            changed = true;
        }
    }
    std::string error;
    if (!validate_snapshot_for_current_format(candidate, context, error)) {
        return {false, false, std::move(error)};
    }
    snapshot = std::move(candidate);
    return {true, changed, {}};
}

}  // namespace openlegend::app
