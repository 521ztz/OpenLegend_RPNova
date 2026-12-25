#include "openlegend/attributes.hpp"
#include "openlegend/app/display_resolution.hpp"
#include "openlegend/app/legacy_game_runtime.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <limits>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>

#include "openlegend/diagnostics/log.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/new_game.hpp"
#include "openlegend/model/playthrough_transition.hpp"
#include "openlegend/persistence/autosave.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/legacy_color.hpp"
#include "openlegend/render/legacy_effects.hpp"
#include "openlegend/render/rgba_fade.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/time/legacy_clock.hpp"
#include "battle_hud.hpp"
#include "battle_merge_rules.hpp"
#include "character_status_page.hpp"
#include "item_list_page.hpp"
#include "mod_configuration.hpp"
#include "world_minimap.hpp"

namespace openlegend::app {
namespace {

constexpr std::array<std::int16_t, 25> kLeavePartyRoles{
    1, 2, 9, 16, 17, 25, 28, 29, 35, 36, 37, 38, 44,
    45, 47, 48, 49, 51, 53, 54, 58, 59, 61, 63, 76};

void preview_legacy_palette_cycle(render::IndexedFramebuffer& framebuffer) {
    auto palette = framebuffer.palette();
    render::cycle_legacy_palette(palette);
    framebuffer.set_palette(palette);
}

NODISCARD persistence::SaveSlot save_slot(const std::uint16_t slot) noexcept {
    return static_cast<persistence::SaveSlot>(slot);
}

NODISCARD std::vector<std::uint8_t> legacy_field(
    const std::span<const std::uint8_t> bytes,
    const std::size_t begin,
    const std::size_t maximum) {
    const auto field = bytes.subspan(begin, maximum);
    const auto end = std::find(field.begin(), field.end(), std::uint8_t{0U});
    return std::vector<std::uint8_t>(field.begin(), end);
}

// 罗盘显示韦小宝当前所在客栈：五家客栈中挂着初见或商店脚本的那一家。
NODISCARD std::optional<std::u8string> wei_xiaobao_location_text(
    const model::RuntimeGameSnapshot& snapshot) {
    for (const auto [scene_id, event_id] : scene::kWeiXiaobaoShopEvents) {
        const auto script = snapshot.event_value(
            static_cast<std::size_t>(scene_id), static_cast<std::size_t>(event_id),
            model::SceneEventField::event_1);
        if (!script.has_value() || (*script != scene::kWeiXiaobaoShopScript &&
                                    *script != scene::kWeiXiaobaoGreetingScript)) {
            continue;
        }
        if (static_cast<std::size_t>(scene_id) >= snapshot.ranger.scenes.size()) {
            return std::nullopt;
        }
        const auto name = text::decode_big5(text::Big5TextView{legacy_field(
            snapshot.ranger.scenes[static_cast<std::size_t>(scene_id)].bytes,
            model::scene_metadata_word::name_byte,
            model::scene_metadata_word::name_bytes)});
        if (!name.has_value()) {
            return std::nullopt;
        }
        return std::u8string{text::game_strings::kWeiXiaobaoLocationPrefix} + *name;
    }
    return std::nullopt;
}

NODISCARD std::string local_save_time(const std::string& timestamp_utc) {
    const auto utc_fallback = [&timestamp_utc] {
        auto text = timestamp_utc.size() >= 16U ? timestamp_utc.substr(5U, 11U) : timestamp_utc;
        if (text.size() >= 6U) {
            text[5U] = ' ';
        }
        return text + 'Z';
    };
    const auto field = [&timestamp_utc](const std::size_t begin, const std::size_t count) {
        int value = 0;
        for (std::size_t offset = 0U; offset < count; ++offset) {
            const auto digit = timestamp_utc[begin + offset];
            if (digit < '0' || digit > '9') {
                return -1;
            }
            value = value * 10 + (digit - '0');
        }
        return value;
    };
    if (timestamp_utc.size() < 20U || timestamp_utc[4U] != '-' || timestamp_utc[7U] != '-' ||
        timestamp_utc[10U] != 'T' || timestamp_utc[13U] != ':' || timestamp_utc[16U] != ':' ||
        timestamp_utc[19U] != 'Z') {
        return utc_fallback();
    }
    std::tm utc{};
    utc.tm_year = field(0U, 4U) - 1900;
    utc.tm_mon = field(5U, 2U) - 1;
    utc.tm_mday = field(8U, 2U);
    utc.tm_hour = field(11U, 2U);
    utc.tm_min = field(14U, 2U);
    utc.tm_sec = field(17U, 2U);
    if (utc.tm_year < 0 || utc.tm_mon < 0 || utc.tm_mday <= 0 || utc.tm_hour < 0 ||
        utc.tm_min < 0 || utc.tm_sec < 0) {
        return utc_fallback();
    }
#if defined(_WIN32)
    const auto stamp = _mkgmtime(&utc);
#else
    const auto stamp = timegm(&utc);
#endif
    if (stamp == static_cast<std::time_t>(-1)) {
        return utc_fallback();
    }
    std::tm local{};
#if defined(_WIN32)
    if (localtime_s(&local, &stamp) != 0) {
        return utc_fallback();
    }
#else
    if (localtime_r(&stamp, &local) == nullptr) {
        return utc_fallback();
    }
#endif
    std::array<char, 16U> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%02d-%02d %02d:%02d",
        local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
    return buffer.data();
}

// 基线快照导入失败时定位是哪一步没有通过，写入日志。
NODISCARD std::string baseline_import_failure_stage(
    const model::GameSnapshot& snapshot, const model::NewGamePlusConfiguration& configuration,
    const model::RangerState* const baseline) {
    if (!snapshot.ranger.valid()) {
        return "ranger record counts";
    }
    if (!static_cast<const model::SceneArchives&>(snapshot).valid()) {
        return "scene archives";
    }
    auto ranger = model::decode_legacy_ranger(snapshot.ranger);
    if (!ranger.has_value()) {
        for (std::size_t index = 0U; index < snapshot.ranger.roles.size(); ++index) {
            if (!model::decode_legacy_role(snapshot.ranger.roles[index]).has_value()) {
                return "role decode id=" + std::to_string(index);
            }
        }
        return "ranger decode";
    }
    if (!ranger->valid()) {
        return "runtime ranger names";
    }
    if (baseline != nullptr && !ranger->matches_legacy_definitions(*baseline)) {
        return "baseline definitions";
    }
    model::RuntimeGameSnapshot runtime;
    runtime.configuration = configuration;
    runtime.ranger = std::move(*ranger);
    static_cast<model::SceneArchives&>(runtime) = static_cast<const model::SceneArchives&>(snapshot);
    if (!runtime.valid()) {
        return "runtime snapshot";
    }
    if (!runtime.valid_for_persistence()) {
        return "persistent values";
    }
    return "unknown";
}

NODISCARD bool scene_has_world_entrance(
    const model::RuntimeRangerState& ranger,
    const std::int16_t scene_id) noexcept {
    if (scene_id < 0 || static_cast<std::size_t>(scene_id) >= ranger.scenes.size()) {
        return false;
    }
    const auto& scene = ranger.scenes[static_cast<std::size_t>(scene_id)];
    const auto in_bounds = [](const int x, const int y) noexcept {
        return x > 0 && x < world::kWorldExtent && y > 0 && y < world::kWorldExtent;
    };
    return in_bounds(
               scene.word(model::scene_metadata_word::main_entrance_x_1),
               scene.word(model::scene_metadata_word::main_entrance_y_1)) ||
        in_bounds(
            scene.word(model::scene_metadata_word::main_entrance_x_2),
            scene.word(model::scene_metadata_word::main_entrance_y_2));
}

NODISCARD int measure_utf8_for_metrics(
    const std::u8string_view text,
    const render::rgba::FontMetrics metrics) noexcept {
    int width = 0;
    for (std::size_t index = 0U; index < text.size();) {
        const auto byte = static_cast<std::uint8_t>(text[index]);
        if (byte < 0x80U) {
            width += static_cast<int>(metrics.ascii_width);
            ++index;
        } else if ((byte & 0xE0U) == 0xC0U && index + 1U < text.size()) {
            width += static_cast<int>(metrics.big5_width);
            index += 2U;
        } else if ((byte & 0xF0U) == 0xE0U && index + 2U < text.size()) {
            width += static_cast<int>(metrics.big5_width);
            index += 3U;
        } else if ((byte & 0xF8U) == 0xF0U && index + 3U < text.size()) {
            width += static_cast<int>(metrics.big5_width);
            index += 4U;
        } else {
            ++index;
        }
    }
    return width;
}

template<class Ranger>
NODISCARD text::GameText save_location(const Ranger& ranger) {
    const auto world_x = ranger.header.word(model::header_word::main_map_x);
    const auto world_y = ranger.header.word(model::header_word::main_map_y);
    const model::SceneMetadataRecord* closest_scene = nullptr;
    std::int64_t closest_distance = std::numeric_limits<std::int64_t>::max();
    for (const auto& scene : ranger.scenes) {
        if (scene.bytes[model::scene_metadata_word::name_byte] == 0U) {
            continue;
        }
        for (const auto [x_word, y_word] : {
                 std::pair{
                     model::scene_metadata_word::main_entrance_x_1,
                     model::scene_metadata_word::main_entrance_y_1},
                 std::pair{
                     model::scene_metadata_word::main_entrance_x_2,
                     model::scene_metadata_word::main_entrance_y_2},
             }) {
            const auto entrance_x = scene.word(x_word);
            const auto entrance_y = scene.word(y_word);
            if (entrance_x < 0 || entrance_y < 0) {
                continue;
            }
            const auto delta_x = static_cast<std::int64_t>(entrance_x) - world_x;
            const auto delta_y = static_cast<std::int64_t>(entrance_y) - world_y;
            const auto distance = delta_x * delta_x + delta_y * delta_y;
            if (distance < closest_distance) {
                closest_distance = distance;
                closest_scene = &scene;
            }
        }
    }
    text::GameText location;
    if (closest_scene != nullptr) {
        const auto name = legacy_field(
            closest_scene->bytes,
            model::scene_metadata_word::name_byte,
            model::scene_metadata_word::name_bytes);
        location.append_legacy(text::Big5TextView{name});
    } else {
        location.append_utf8(text::game_strings::kUnknown);
    }
    return location;
}

NODISCARD std::string save_timestamp(const std::filesystem::path& path) {
    std::error_code error;
    const auto file_time = std::filesystem::last_write_time(path, error);
    if (error) {
        return "--";
    }
    const auto system_time = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        file_time - std::filesystem::file_time_type::clock::now() +
        std::chrono::system_clock::now());
    const std::time_t value = std::chrono::system_clock::to_time_t(system_time);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &value) != 0) {
        return "--";
    }
#else
    if (localtime_r(&value, &local) == nullptr) {
        return "--";
    }
#endif
    std::array<char, 16> text{};
    if (std::strftime(text.data(), text.size(), "%m-%d %H:%M", &local) == 0U) {
        return "--";
    }
    return text.data();
}

NODISCARD std::string current_save_timestamp() {
    const auto value = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &value) != 0) {
        return {};
    }
#else
    if (gmtime_r(&value, &utc) == nullptr) {
        return {};
    }
#endif
    std::array<char, 21> text{};
    if (std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0U) {
        return {};
    }
    return text.data();
}

NODISCARD std::string_view view_name(const LegacyGameView view) noexcept {
    switch (view) {
    case LegacyGameView::title: return "title";
    case LegacyGameView::name_entry: return "name_entry";
    case LegacyGameView::attributes: return "attributes";
    case LegacyGameView::world: return "world";
    case LegacyGameView::scene: return "scene";
    case LegacyGameView::battle: return "battle";
    case LegacyGameView::game_menu: return "game_menu";
    case LegacyGameView::settings: return "settings";
    case LegacyGameView::cheat_menu: return "cheat_menu";
    case LegacyGameView::exit_confirm: return "exit_confirm";
    case LegacyGameView::error: return "error";
    case LegacyGameView::exited: return "exited";
    }
    return "unknown";
}

NODISCARD std::string_view game_menu_screen_name(
    const ui::GameMenuScreen screen) noexcept {
    switch (screen) {
    case ui::GameMenuScreen::main: return "main";
    case ui::GameMenuScreen::party_select: return "party_select";
    case ui::GameMenuScreen::party_notice: return "party_notice";
    case ui::GameMenuScreen::status_panel: return "status_panel";
    case ui::GameMenuScreen::items: return "items";
    case ui::GameMenuScreen::item_confirmation: return "item_confirmation";
    case ui::GameMenuScreen::item_effect: return "item_effect";
    case ui::GameMenuScreen::notice: return "notice";
    case ui::GameMenuScreen::system: return "system";
    case ui::GameMenuScreen::load_slots: return "load_slots";
    case ui::GameMenuScreen::save_slots: return "save_slots";
    case ui::GameMenuScreen::delete_confirmation: return "delete_confirmation";
    case ui::GameMenuScreen::quit_confirmation: return "quit_confirmation";
    }
    return "unknown";
}

NODISCARD std::string_view game_menu_command_name(
    const ui::GameMenuCommand command) noexcept {
    switch (command) {
    case ui::GameMenuCommand::none: return "none";
    case ui::GameMenuCommand::resume: return "resume";
    case ui::GameMenuCommand::medicine: return "medicine";
    case ui::GameMenuCommand::detoxification: return "detoxification";
    case ui::GameMenuCommand::items: return "items";
    case ui::GameMenuCommand::status: return "status";
    case ui::GameMenuCommand::leave_party: return "leave_party";
    case ui::GameMenuCommand::load_slot: return "load_slot";
    case ui::GameMenuCommand::save_slot: return "save_slot";
    case ui::GameMenuCommand::delete_slot: return "delete_slot";
    case ui::GameMenuCommand::exit_game: return "exit_game";
    }
    return "unknown";
}

NODISCARD std::string_view world_direction_name(
    const world::WorldDirection direction) noexcept {
    switch (direction) {
    case world::WorldDirection::up: return "up";
    case world::WorldDirection::right: return "right";
    case world::WorldDirection::left: return "left";
    case world::WorldDirection::down: return "down";
    }
    return "unknown";
}

NODISCARD world::WorldDirection opposite_world_direction(
    const world::WorldDirection direction) noexcept {
    switch (direction) {
    case world::WorldDirection::up: return world::WorldDirection::down;
    case world::WorldDirection::right: return world::WorldDirection::left;
    case world::WorldDirection::left: return world::WorldDirection::right;
    case world::WorldDirection::down: return world::WorldDirection::up;
    }
    return world::WorldDirection::down;
}

NODISCARD std::string_view world_step_name(const world::WorldStepKind kind) noexcept {
    switch (kind) {
    case world::WorldStepKind::stay: return "stay";
    case world::WorldStepKind::moved: return "moved";
    case world::WorldStepKind::enter_scene: return "enter_scene";
    case world::WorldStepKind::open_ui: return "open_ui";
    }
    return "unknown";
}

// 对话只接受空格、Esc与回车（小键盘回车翻译后同为回车）推进。
NODISCARD bool dialogue_advance_key(const std::uint8_t translated_key) noexcept {
    return translated_key == input::legacy_key::space ||
        translated_key == input::legacy_key::escape ||
        translated_key == input::legacy_key::enter;
}

// Y/N 确认界面只接受 Y 与 N，其余按键一律忽略。
NODISCARD bool is_yes_no_key(const std::uint8_t translated_key) noexcept {
    return translated_key == input::legacy_key::yes || translated_key == input::legacy_key::no;
}

NODISCARD constexpr bool scene_step_allows_speed_boost(
    const scene::SceneStepKind kind) noexcept {
    switch (kind) {
    case scene::SceneStepKind::stay:
    case scene::SceneStepKind::moved:
    case scene::SceneStepKind::scripted_move:
    case scene::SceneStepKind::camera_pan:
    case scene::SceneStepKind::present:
    case scene::SceneStepKind::fade_from_black:
    case scene::SceneStepKind::fade_to_black:
    case scene::SceneStepKind::scene_title:
    case scene::SceneStepKind::battle:
    case scene::SceneStepKind::return_world:
        return true;
    case scene::SceneStepKind::dialogue:
    case scene::SceneStepKind::notice:
    case scene::SceneStepKind::question:
    case scene::SceneStepKind::wait_key:
    case scene::SceneStepKind::load_menu:
    case scene::SceneStepKind::death_menu:
    case scene::SceneStepKind::load_slot:
    case scene::SceneStepKind::shop:
    case scene::SceneStepKind::open_ui:
    case scene::SceneStepKind::quit:
        return false;
    }
    return false;
}

NODISCARD std::string_view scene_step_name(const scene::SceneStepKind kind) noexcept {
    switch (kind) {
    case scene::SceneStepKind::stay: return "stay";
    case scene::SceneStepKind::moved: return "moved";
    case scene::SceneStepKind::scripted_move: return "scripted_move";
    case scene::SceneStepKind::camera_pan: return "camera_pan";
    case scene::SceneStepKind::present: return "present";
    case scene::SceneStepKind::fade_from_black: return "fade_from_black";
    case scene::SceneStepKind::fade_to_black: return "fade_to_black";
    case scene::SceneStepKind::scene_title: return "scene_title";
    case scene::SceneStepKind::dialogue: return "dialogue";
    case scene::SceneStepKind::notice: return "notice";
    case scene::SceneStepKind::question: return "question";
    case scene::SceneStepKind::wait_key: return "wait_key";
    case scene::SceneStepKind::load_menu: return "load_menu";
    case scene::SceneStepKind::death_menu: return "death_menu";
    case scene::SceneStepKind::load_slot: return "load_slot";
    case scene::SceneStepKind::battle: return "battle";
    case scene::SceneStepKind::shop: return "shop";
    case scene::SceneStepKind::open_ui: return "open_ui";
    case scene::SceneStepKind::return_world: return "return_world";
    case scene::SceneStepKind::quit: return "quit";
    }
    return "unknown";
}

NODISCARD std::vector<std::uint8_t> legacy_ascii(const std::string_view text) {
    std::vector<std::uint8_t> result;
    result.reserve(text.size());
    for (const auto character : text) {
        const auto value = static_cast<unsigned char>(character);
        result.push_back(value < 0x80U ? value : static_cast<std::uint8_t>('?'));
    }
    return result;
}

NODISCARD constexpr LegacyKeyStateReset menu_key_state_reset(
    const std::uint8_t translated_key) noexcept {
    if (translated_key == input::legacy_key::enter ||
        translated_key == input::legacy_key::space ||
        translated_key == input::legacy_key::keypad_insert) {
        return LegacyKeyStateReset::confirmation_group;
    }
    if (translated_key == input::legacy_key::down ||
        translated_key == input::legacy_key::up ||
        translated_key == input::legacy_key::escape) {
        return LegacyKeyStateReset::translated;
    }
    return LegacyKeyStateReset::none;
}

NODISCARD constexpr LegacyKeyStateReset main_game_menu_key_state_reset(
    const std::uint8_t translated_key) noexcept {
    if (translated_key == input::legacy_key::down ||
        translated_key == input::legacy_key::up) {
        return LegacyKeyStateReset::down_translated;
    }
    return menu_key_state_reset(translated_key);
}

NODISCARD constexpr bool is_item_party_navigation_key(
    const std::uint8_t translated_key) noexcept {
    return translated_key == input::legacy_key::down ||
        translated_key == input::legacy_key::up;
}

NODISCARD bool save_slot_deletable(
    const std::span<const ui::SaveListEntry> entries,
    const std::uint16_t selection) noexcept {
    const auto row = static_cast<std::size_t>(selection % ui::kSaveListPageSize);
    if (row >= entries.size() || entries[row].slot != selection) {
        return false;
    }
    return entries[row].state == ui::SaveListEntryState::ready ||
        entries[row].state == ui::SaveListEntryState::damaged;
}

}  // namespace

LegacyStartupResources::LegacyStartupResources(const resource::DataRoot& data_root) {
    const auto fixed_shadow_file = data_root.read("3_shadow.msk");
    if (!fixed_shadow_file) {
        error_ = fixed_shadow_file.error;
        return;
    }
    auto fixed_shadow = render::parse_legacy_shadow_mask(fixed_shadow_file.bytes);
    if (!fixed_shadow.has_value()) {
        error_ = "3_shadow.msk is not a valid legacy shadow mask";
        return;
    }
    fixed_shadow_mask_ = std::move(*fixed_shadow);

    const auto shifted_shadow_file = data_root.read("4_shadow.msk");
    if (!shifted_shadow_file) {
        error_ = shifted_shadow_file.error;
        return;
    }
    auto shifted_shadow = render::parse_legacy_shadow_mask(shifted_shadow_file.bytes);
    if (!shifted_shadow.has_value()) {
        error_ = "4_shadow.msk is not a valid legacy shadow mask";
        return;
    }
    shifted_shadow_mask_ = std::move(*shifted_shadow);

    auto cloud_group = data_root.read("CLOUD.GRP");
    if (!cloud_group) {
        error_ = cloud_group.error;
        return;
    }
    const auto cloud_index = data_root.read("CLOUD.IDX");
    if (!cloud_index) {
        error_ = cloud_index.error;
        return;
    }
    weather_sprites_ = resource::PackedArchive::parse(
        cloud_index.bytes, std::move(cloud_group.bytes));
    if (!weather_sprites_.valid()) {
        error_ = weather_sprites_.error();
        return;
    }

    const auto palette_file = data_root.read("MMAP.COL");
    if (!palette_file) {
        error_ = palette_file.error;
        return;
    }
    const auto palette = resource::parse_vga_palette(palette_file.bytes);
    if (!palette) {
        error_ = palette.error;
        return;
    }
    palette_ = palette.palette;

    const auto progression = battle::load_progression_data(data_root);
    if (!progression.error.empty()) {
        error_ = progression.error;
        return;
    }
    original_maximum_hp_ = progression.original_maximum_hp;
    original_maximum_mp_ = progression.original_maximum_mp;
    practice_rules_ = progression.practice_rules;

    ranger_ = persistence::load_baseline_ranger(data_root.path());
    if (!ranger_) {
        error_ = ranger_.detail.empty()
            ? std::string{persistence::persistence_status_message(ranger_.status)}
            : ranger_.detail;
    }
}

std::string_view ending_terminal_message() noexcept {
    return " Thanks for playing this game ! \n Oriental Software Studio 1996  \n";
}

LegacyGameRuntime::LegacyGameRuntime(
    std::filesystem::path data_root, const std::uint32_t random_seed)
    : LegacyGameRuntime(data_root, data_root, random_seed) {}

LegacyGameRuntime::LegacyGameRuntime(
    std::filesystem::path data_root,
    std::filesystem::path save_root,
    const std::uint32_t random_seed)
    : LegacyGameRuntime(
          std::move(data_root),
          std::move(save_root),
          random_seed,
          GameResolution{}) {}

LegacyGameRuntime::LegacyGameRuntime(
    std::filesystem::path data_root,
    std::filesystem::path save_root,
    const std::uint32_t random_seed,
    const GameResolution game_resolution,
    const input::NameInputMethod name_input_method,
    const std::chrono::nanoseconds movement_step_duration,
    const model::NewGamePlusConfiguration new_game_plus_configuration)
    : data_root_path_(std::move(data_root)),
      save_root_path_(std::move(save_root)),
      data_root_(data_root_path_),
      new_game_plus_configuration_(new_game_plus_configuration),
      default_name_input_method_(name_input_method),
      movement_step_duration_(
          std::max(movement_step_duration, std::chrono::nanoseconds::zero())),
      weather_presentation_enabled_(
          movement_step_duration_ > std::chrono::nanoseconds::zero()),
      basic_renderer_(data_root_),
      modern_ui_renderer_(data_root_),
      startup_resources_(data_root_),
      random_(random_seed),
      framebuffer_(game_resolution.width, game_resolution.height) {
    settings_menu_.set_display_resolution(game_resolution.width, game_resolution.height);
    if (!model::calculate_playthrough_limits(new_game_plus_configuration_, 1).has_value() ||
        !model::calculate_playthrough_limits(
            new_game_plus_configuration_,
            new_game_plus_configuration_.maximum_playthroughs).has_value()) {
        startup_error_ = "Invalid new game plus configuration";
    } else if (!basic_renderer_.valid()) {
        startup_error_ = basic_renderer_.error();
    } else if (!modern_ui_renderer_.valid()) {
        startup_error_ = modern_ui_renderer_.error();
    } else if (!startup_resources_.valid()) {
        startup_error_ = startup_resources_.error();
    }
    title_menu_.enable_new_game_plus(new_game_plus_configuration_.enabled);
    if (startup_error_.empty() && new_game_plus_configuration_.enabled) {
        auto fingerprints = persistence::fingerprint_new_game_plus_assets(data_root_path_);
        if (!fingerprints) {
            startup_error_ = "Unable to fingerprint NG+ game assets: " + fingerprints.error;
        } else {
            save_asset_fingerprints_ = std::move(fingerprints.fingerprints);
        }
    }
    if (startup_error_.empty()) {
        world_map_ = std::make_unique<world::WorldMapData>(data_root_);
        if (!world_map_->valid()) {
            startup_error_ = world_map_->error();
        }
    }
    if (startup_error_.empty()) {
        title_renderer_ = std::make_unique<ui::TitleMenuRenderer>(
            data_root_, startup_resources_.palette());
        if (!title_renderer_->valid()) {
            startup_error_ = title_renderer_->error();
        }
    }
    if (startup_error_.empty()) {
        const auto legacy_ui_coordinates =
            framebuffer_.use_legacy_ui_coordinates();
        if (!title_renderer_->render_background(framebuffer_)) {
            startup_error_ = "Unable to render title background";
        }
    }
    if (startup_error_.empty()) {
        framebuffer_.clear(render::legacy_color::black);
        title_startup_phase_ = TitleStartupPhase::fade_to_black;
        begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
        diagnostics::log_info("LegacyGameRuntime initialized view=title");
    } else {
        diagnostics::log_error("LegacyGameRuntime initialization failed: " + startup_error_);
    }
}

void LegacyGameRuntime::advance_motion(
    const std::chrono::nanoseconds elapsed) {
    if (!authoritative_motion_.active() ||
        elapsed <= std::chrono::nanoseconds::zero()) {
        return;
    }

    auto remaining = elapsed;
    while (authoritative_motion_.active() &&
           remaining > std::chrono::nanoseconds::zero()) {
        const auto advanced = authoritative_motion_.advance(remaining);
        if (!advanced.reached_destination) {
            return;
        }
        remaining = advanced.remaining;
        complete_authoritative_motion();
        if (!authoritative_motion_.active() || !scene_motion_scripted_) {
            return;
        }
    }
}

bool LegacyGameRuntime::resume_motion_after_endpoint_presented(
    const std::chrono::nanoseconds presentation_elapsed) {
    if (!motion_tick_completed_ || !scene_motion_endpoint_waiting_ ||
        view_ != LegacyGameView::scene || scene_session_ == nullptr ||
        scene_effect_kind_ != SceneEffectKind::none ||
        scene_session_->pending().kind != scene::SceneStepKind::stay) {
        return false;
    }

    finish_completed_motion_tick();
    if (!authoritative_motion_.active()) {
        return false;
    }

    const auto remaining = time_until_motion_completion();
    if (!remaining.has_value() ||
        *remaining <= std::chrono::nanoseconds{1}) {
        return true;
    }
    const auto catch_up = std::min(
        std::max(presentation_elapsed, std::chrono::nanoseconds::zero()),
        *remaining - std::chrono::nanoseconds{1});
    advance_motion(catch_up);
    diagnostics::log_debug(
        "scene motion resumed after endpoint present sequence=" +
        std::to_string(motion_sequence()) +
        " catch_up_us=" +
        std::to_string(
            std::chrono::duration_cast<std::chrono::microseconds>(catch_up)
                .count()));
    return authoritative_motion_.active();
}

bool LegacyGameRuntime::continue_scene_endpoint_after_present() {
    if (!motion_tick_completed_ || !scene_motion_endpoint_waiting_ ||
        view_ != LegacyGameView::scene || scene_session_ == nullptr) {
        return false;
    }
    // 只快进每步一拍的终点重绘，或在场景回到空闲后接续行走；
    // 多拍等待与淡变仍按tick推进，保持剧情节奏。
    const bool single_tick_present = scene_effect_kind_ == SceneEffectKind::present &&
        scene_effect_presented_ && scene_effect_wait_ticks_ == 1U &&
        scene_endpoint_present_fast_forwards_ < 2U;
    const bool idle = scene_effect_kind_ == SceneEffectKind::none &&
        scene_session_->pending().kind == scene::SceneStepKind::stay;
    if (!single_tick_present && !idle) {
        return false;
    }
    finish_completed_motion_tick();
    return authoritative_motion_.active();
}

bool LegacyGameRuntime::motion_destination_depth_phase() const noexcept {
    if (!authoritative_motion_.active()) {
        return false;
    }
    const auto elapsed = authoritative_motion_.elapsed();
    return elapsed >= authoritative_motion_.duration() - elapsed;
}

NativeMotionPresentation LegacyGameRuntime::motion_presentation() const {
    if (!authoritative_motion_.active()) {
        return {};
    }

    const auto to_fixed = [](const motion::GridPosition grid) {
        return motion::FixedPosition{
            static_cast<std::int64_t>(grid.x) *
                motion::kFixedUnitsPerGridUnit,
            static_cast<std::int64_t>(grid.y) *
                motion::kFixedUnitsPerGridUnit,
            static_cast<std::int64_t>(grid.height) *
                motion::kFixedUnitsPerGridUnit};
    };
    const auto position = authoritative_motion_.position();
    const auto source = to_fixed(authoritative_motion_.source());
    const auto destination = to_fixed(authoritative_motion_.destination());
    if (motion_domain_ == NativeMotionDomain::world &&
        world_session_ != nullptr) {
        return NativeMotionPresentation{
            motion_domain_,
            native_motion_sequence_,
            world_session_->palette_revision(),
            world_motion_endpoint_present_pending_ &&
                static_cast<std::int16_t>((periodic_counter_ + 1) % 5) == 1,
            motion_destination_depth_phase(),
            position,
            source,
            destination,
            position,
            world_session_->rendered_player_sprite(),
            &world_session_->palette()};
    }
    if (motion_domain_ == NativeMotionDomain::scene &&
        scene_session_ != nullptr) {
        // 镜头平移时玩家精灵固定在世界位置，只有相机随插值移动。
        const auto actor_position = scene_motion_camera_pan_
            ? motion::FixedPosition{
                  static_cast<std::int64_t>(scene_session_->scene_x()) *
                      motion::kFixedUnitsPerGridUnit,
                  static_cast<std::int64_t>(scene_session_->scene_y()) *
                      motion::kFixedUnitsPerGridUnit,
                  static_cast<std::int64_t>(scene_session_->player_height()) *
                      motion::kFixedUnitsPerGridUnit}
            : position;
        return NativeMotionPresentation{
            motion_domain_,
            native_motion_sequence_,
            scene_session_->palette_revision(),
            false,
            motion_destination_depth_phase(),
            position,
            source,
            destination,
            actor_position,
            scene_session_->rendered_player_sprite(),
            &scene_session_->palette()};
    }
    return NativeMotionPresentation{
        motion_domain_,
        native_motion_sequence_,
        0U,
        false,
        false,
        position,
        source,
        destination,
        position};
}

bool LegacyGameRuntime::render_motion_layers(
    render::IndexedFramebuffer& underlay,
    render::IndexedLayer& overlay,
    render::IndexedLayer& screen_effect) const {
    if (!authoritative_motion_.active()) {
        return false;
    }
    const auto actor = motion_destination_depth_phase()
        ? authoritative_motion_.destination()
        : authoritative_motion_.source();
    if (motion_domain_ == NativeMotionDomain::world &&
        world_session_ != nullptr) {
        return world_session_->render_motion_layers(
            underlay, overlay, screen_effect, actor.x, actor.y);
    }
    if (motion_domain_ == NativeMotionDomain::scene &&
        scene_session_ != nullptr) {
        // 镜头平移时图层以玩家实际位置做前后层分割。
        return scene_motion_camera_pan_
            ? scene_session_->render_motion_layers(underlay, overlay, screen_effect)
            : scene_session_->render_motion_layers(
                  underlay, overlay, screen_effect, actor.x, actor.y);
    }
    return false;
}

bool LegacyGameRuntime::render_motion_weather(
    render::RgbaFramebuffer& screen_effect,
    const compat::LegacyPalette& palette) const {
    if (world_session_ != nullptr &&
        (motion_domain_ == NativeMotionDomain::world ||
         weather_presentation_active())) {
        return world_session_->render_motion_weather(screen_effect, palette);
    }
    return authoritative_motion_.active() &&
        motion_domain_ == NativeMotionDomain::scene &&
        scene_session_ != nullptr;
}

void LegacyGameRuntime::set_weather_presentation_enabled(
    const bool enabled) noexcept {
    weather_presentation_enabled_ = enabled;
}

void LegacyGameRuntime::set_save_slot_memory(
    const std::optional<std::uint16_t> last_slot,
    std::filesystem::path configuration_path,
    std::string mod_key,
    const bool last_was_autosave) {
    last_save_slot_ = last_slot;
    last_save_was_autosave_ = last_was_autosave;
    save_slot_configuration_path_ = std::move(configuration_path);
    save_slot_mod_key_ = std::move(mod_key);
}

std::string LegacyGameRuntime::load_mod_configuration(const std::filesystem::path& path) {
    auto loaded = app::load_mod_configuration(path);
    if (!loaded.error.empty()) {
        return path.string() + ": " + loaded.error;
    }
    std::vector<scene::BattleMergeRule> rules;
    if (loaded.configuration.merges.has_value()) {
        auto merges = app::parse_battle_merge_rules(*loaded.configuration.merges, data_root_path_);
        if (!merges.error.empty()) {
            return path.string() + ": " + merges.error;
        }
        for (const auto& skipped : merges.skipped) {
            diagnostics::log_warning("battle merge rule disabled path=" + path.string() +
                " reason=" + skipped);
        }
        rules = std::move(merges.rules);
    }
    diagnostics::log_info("mod configuration loaded path=" + path.string() +
        " name=" + loaded.configuration.name +
        " battle_merges=" + std::to_string(rules.size()));
    battle_merge_rules_ =
        std::make_shared<const std::vector<scene::BattleMergeRule>>(std::move(rules));
    data_root_.set_asset_names(std::move(loaded.configuration.files));
    return {};
}

void LegacyGameRuntime::remember_save_slot(const std::uint16_t slot) {
    if (last_save_slot_ == slot && !last_save_was_autosave_) {
        return;
    }
    last_save_slot_ = slot;
    last_save_was_autosave_ = false;
    if (save_slot_configuration_path_.empty() || save_slot_mod_key_.empty()) {
        return;
    }
    std::string detail;
    if (!save_last_save_slot(save_slot_configuration_path_, save_slot_mod_key_, slot, detail)) {
        diagnostics::log_warning("unable to remember save slot: " + detail);
    }
}

void LegacyGameRuntime::remember_autosave_used(const bool used_autosave) {
    last_save_was_autosave_ = used_autosave;
    if (save_slot_configuration_path_.empty() || save_slot_mod_key_.empty()) {
        return;
    }
    std::string detail;
    if (!save_last_save_was_autosave(
            save_slot_configuration_path_, save_slot_mod_key_, used_autosave, detail)) {
        diagnostics::log_warning("unable to remember autosave state: " + detail);
    }
}

bool LegacyGameRuntime::can_autosave_now() const noexcept {
    if (!valid() || exit_in_progress_ || autosave_in_progress_ ||
        world_session_ == nullptr || scene_session_ != nullptr ||
        battle_session_ != nullptr || game_state_.ranger() == nullptr ||
        pending_io_ != PendingIo::none ||
        load_transition_phase_ != LoadTransitionPhase::none ||
        title_startup_phase_ != TitleStartupPhase::none ||
        battle_transition_phase_ != BattleTransitionPhase::none ||
        world_menu_event_phase_ != WorldMenuEventPhase::none ||
        world_menu_event_session_ != nullptr ||
        world_menu_item_event_active_ ||
        leave_protagonist_notice_pending_ ||
        pending_world_exit_ ||
        world_scene_return_pending_ ||
        scene_effect_kind_ != SceneEffectKind::none) {
        return false;
    }
    switch (view_) {
    case LegacyGameView::world:
        return !world_scene_transition_pending_;
    case LegacyGameView::game_menu:
        return menu_return_view_ == LegacyGameView::world &&
            !pending_menu_item_dispatch_.has_value();
    case LegacyGameView::settings:
        return settings_return_view_ == LegacyGameView::world;
    case LegacyGameView::cheat_menu:
        return cheat_return_view_ == LegacyGameView::world;
    case LegacyGameView::exit_confirm:
        return exit_confirm_return_view_ == LegacyGameView::world;
    default:
        return false;
    }
}

bool LegacyGameRuntime::write_autosave(const std::string_view trigger_reason) {
    if (!can_autosave_now()) {
        return false;
    }
    autosave_in_progress_ = true;
    struct Guard {
        bool& active;
        ~Guard() { active = false; }
    } guard{autosave_in_progress_};

    const auto started_at = std::chrono::steady_clock::now();
    world_session_->sync_persistent_state(true);
    const auto snapshot = game_state_.export_snapshot();
    if (!snapshot.has_value()) {
        diagnostics::log_warning(
            "autosave failed trigger=" + std::string{trigger_reason} +
            " reason=no snapshot");
        return false;
    }
    const auto written = persistence::write_autosave(
        save_root_path_,
        *snapshot,
        ordinary_slot_context(),
        new_game_plus_configuration_.enabled ? current_save_timestamp() : std::string{});
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started_at).count();
    if (!written) {
        diagnostics::log_warning(
            "autosave failed trigger=" + std::string{trigger_reason} +
            " elapsed_ms=" + std::to_string(elapsed_ms) +
            " detail=" + written.detail);
        return false;
    }
    remember_autosave_used(true);
    diagnostics::log_info(
        "autosave written trigger=" + std::string{trigger_reason} +
        " elapsed_ms=" + std::to_string(elapsed_ms) +
        " x=" + std::to_string(world_session_->world_x()) +
        " y=" + std::to_string(world_session_->world_y()));
    return true;
}

bool LegacyGameRuntime::handle_will_enter_background() noexcept {
    try {
        return write_autosave("background");
    } catch (const std::exception& error) {
        diagnostics::log_warning(
            std::string{"autosave background exception: "} + error.what());
        return false;
    } catch (...) {
        diagnostics::log_warning("autosave background exception: unknown");
        return false;
    }
}

bool LegacyGameRuntime::weather_presentation_active() const noexcept {
    return weather_presentation_enabled_ &&
        view_ == LegacyGameView::world && world_session_ != nullptr &&
        world_session_->weather_active() && world_or_scene_input_active() &&
        scene_effect_kind_ == SceneEffectKind::none;
}

std::uint64_t LegacyGameRuntime::weather_revision() const noexcept {
    return world_session_ != nullptr ? world_session_->weather_revision() : 0U;
}

std::uint64_t LegacyGameRuntime::weather_position_revision() const noexcept {
    return world_session_ != nullptr
        ? world_session_->weather_position_revision()
        : 0U;
}

bool LegacyGameRuntime::motion_layers_available() const noexcept {
    if (!authoritative_motion_.active()) {
        return false;
    }
    if (motion_domain_ == NativeMotionDomain::world &&
        world_session_ != nullptr) {
        return world_session_->motion_layers_available();
    }
    if (motion_domain_ == NativeMotionDomain::scene &&
        scene_session_ != nullptr) {
        return scene_session_->motion_layers_available();
    }
    return false;
}

std::optional<std::chrono::nanoseconds>
LegacyGameRuntime::time_until_motion_completion() const noexcept {
    if (!authoritative_motion_.active()) {
        return std::nullopt;
    }
    return authoritative_motion_.duration() - authoritative_motion_.elapsed();
}

bool LegacyGameRuntime::start_world_motion(
    const world::WorldDirection direction) {
    if (world_session_ == nullptr) {
        return false;
    }

    world_step_processed_ = true;
    const auto plan = world_session_->start_move(direction);
    if (!plan.valid) {
        return true;
    }
    const bool changes_position =
        plan.source_x != plan.target_x || plan.source_y != plan.target_y;
    if (plan.kind == world::WorldStepKind::moved && changes_position &&
        movement_step_duration_ > std::chrono::nanoseconds::zero() &&
        authoritative_motion_.begin(
            motion::GridPosition{plan.source_x, plan.source_y, 0},
            motion::GridPosition{plan.target_x, plan.target_y, 0},
            movement_step_duration_)) {
        ++native_motion_sequence_;
        world_motion_plan_ = plan;
        scene_motion_plan_.reset();
        scene_motion_scripted_ = false;
        scene_motion_endpoint_waiting_ = false;
        motion_domain_ = NativeMotionDomain::world;
        return true;
    }

    handle_world_step_result(direction, world_session_->commit_move(plan));
    return true;
}

void LegacyGameRuntime::start_scene_motion(
    const scene::SceneDirection direction) {
    if (scene_session_ == nullptr) {
        return;
    }

    const auto plan = scene_session_->start_tick_move(direction);
    if (!plan.valid) {
        return;
    }
    const bool changes_position =
        plan.source_x != plan.target_x || plan.source_y != plan.target_y ||
        plan.source_height != plan.target_height;
    if (plan.can_move && changes_position &&
        movement_step_duration_ > std::chrono::nanoseconds::zero() &&
        authoritative_motion_.begin(
            motion::GridPosition{
                plan.source_x, plan.source_y, plan.source_height},
            motion::GridPosition{
                plan.target_x, plan.target_y, plan.target_height},
            movement_step_duration_)) {
        ++native_motion_sequence_;
        scene_motion_plan_ = plan;
        scene_motion_scripted_ = false;
        scene_motion_endpoint_waiting_ = false;
        world_motion_plan_.reset();
        motion_domain_ = NativeMotionDomain::scene;
        return;
    }

    handle_scene_result(scene_session_->finish_tick_move(plan));
    if (deferred_motion_command_ == DeferredMotionCommand::settings_menu &&
        view_ == LegacyGameView::scene && scene_loop_uses_key_states()) {
        static_cast<void>(apply_deferred_motion_input());
    }
}

bool LegacyGameRuntime::start_camera_pan_motion() {
    if (scene_session_ == nullptr) {
        return false;
    }
    const auto plan = scene_session_->pending_camera_pan();
    if (!plan.has_value() || !plan->valid) {
        return false;
    }
    const auto duration = timing::kBiosTickDuration * 2;
    if (!authoritative_motion_.begin(
            motion::GridPosition{plan->source_x, plan->source_y, 0},
            motion::GridPosition{plan->target_x, plan->target_y, 0},
            duration)) {
        return false;
    }
    ++native_motion_sequence_;
    scene_motion_plan_ = *plan;
    scene_motion_scripted_ = false;
    scene_motion_camera_pan_ = true;
    scene_motion_endpoint_waiting_ = false;
    world_motion_plan_.reset();
    motion_domain_ = NativeMotionDomain::scene;
    motion_tick_completed_ = false;
    return true;
}

bool LegacyGameRuntime::start_scripted_scene_motion() {
    if (scene_session_ == nullptr) {
        return false;
    }
    const auto plan = scene_session_->pending_scripted_move();
    if (!plan.has_value() || !plan->valid || !plan->can_move) {
        return false;
    }
    const bool changes_position =
        plan->source_x != plan->target_x || plan->source_y != plan->target_y ||
        plan->source_height != plan->target_height;
    const auto duration = timing::kBiosTickDuration * 3;
    if (!changes_position ||
        !authoritative_motion_.begin(
            motion::GridPosition{
                plan->source_x, plan->source_y, plan->source_height},
            motion::GridPosition{
                plan->target_x, plan->target_y, plan->target_height},
            duration)) {
        return false;
    }

    ++native_motion_sequence_;
    scene_motion_plan_ = *plan;
    scene_motion_scripted_ = true;
    scene_motion_endpoint_waiting_ = false;
    world_motion_plan_.reset();
    motion_domain_ = NativeMotionDomain::scene;
    motion_tick_completed_ = false;
    return true;
}

void LegacyGameRuntime::complete_authoritative_motion() {
    const auto completed_domain = motion_domain_;
    const bool completed_scripted_scene_motion = scene_motion_scripted_;
    const bool completed_camera_pan = scene_motion_camera_pan_;
    scene_endpoint_present_fast_forwards_ = 0U;
    motion_domain_ = NativeMotionDomain::none;
    scene_motion_scripted_ = false;
    scene_motion_camera_pan_ = false;
    authoritative_motion_.clear();
    motion_tick_completed_ = true;

    if (completed_domain == NativeMotionDomain::world &&
        world_session_ != nullptr && world_motion_plan_.has_value()) {
        const auto plan = *world_motion_plan_;
        world_motion_plan_.reset();
        const auto result = world_session_->commit_move(plan);
        world_session_->periodic_tick();
        world_session_->idle_animation_tick();
        world_motion_endpoint_present_pending_ = true;
        handle_world_step_result(plan.direction, result);
        return;
    }
    if (completed_domain == NativeMotionDomain::scene &&
        scene_session_ != nullptr && scene_motion_plan_.has_value()) {
        const auto plan = *scene_motion_plan_;
        scene_motion_plan_.reset();
        if (completed_camera_pan) {
            handle_scene_result(scene_session_->finish_camera_pan(plan));
        } else if (completed_scripted_scene_motion) {
            handle_scene_result(scene_session_->finish_scripted_move(plan));
        } else {
            scene_motion_endpoint_waiting_ = true;
            handle_scene_result(scene_session_->finish_tick_move(plan));
        }
    }
}

void LegacyGameRuntime::finish_completed_motion_tick() {
    if (scene_motion_endpoint_waiting_) {
        if (view_ != LegacyGameView::scene || scene_session_ == nullptr) {
            scene_motion_endpoint_waiting_ = false;
            deferred_motion_command_ = DeferredMotionCommand::none;
            queued_motion_direction_.reset();
        } else if (scene_effect_kind_ == SceneEffectKind::present &&
                   scene_effect_presented_ &&
                   scene_endpoint_present_fast_forwards_ < 2U) {
            // 平滑行走每帧都在真实渲染：端点的画面驻留最多快进两轮，
            // 完成回调按原顺序消化场景挂起；更多驻留按原节奏等待，
            // 保持场景动画速度。
            ++scene_endpoint_present_fast_forwards_;
            scene_effect_wait_ticks_ = 1U;
            static_cast<void>(advance_scene_effect());
            if (scene_effect_kind_ != SceneEffectKind::none ||
                scene_session_->pending().kind != scene::SceneStepKind::stay ||
                !world_or_scene_input_active()) {
                world_step_processed_ = false;
                return;
            }
            scene_motion_endpoint_waiting_ = false;
        } else if (scene_effect_kind_ != SceneEffectKind::none) {
            static_cast<void>(advance_scene_effect());
            world_step_processed_ = false;
            return;
        } else if (
            scene_session_->pending().kind != scene::SceneStepKind::stay ||
            !world_or_scene_input_active()) {
            if ((deferred_motion_command_ == DeferredMotionCommand::settings_menu ||
                 deferred_motion_command_ == DeferredMotionCommand::exit_confirm ||
                 deferred_motion_command_ == DeferredMotionCommand::world_menu ||
                 deferred_motion_command_ == DeferredMotionCommand::scene_ui) &&
                !scene_session_->loop_present_pending()) {
                deferred_motion_command_ = DeferredMotionCommand::none;
            }
            world_step_processed_ = false;
            return;
        } else {
            scene_motion_endpoint_waiting_ = false;
        }
    }
    motion_tick_completed_ = false;
    world_step_processed_ = false;
    if (apply_deferred_motion_input()) {
        queued_motion_direction_.reset();
        return;
    }

    const auto queued_direction = queued_motion_direction_;
    queued_motion_direction_.reset();
    if (!queued_direction.has_value() || !world_or_scene_input_active()) {
        return;
    }
    if (view_ == LegacyGameView::world) {
        static_cast<void>(start_world_motion(*queued_direction));
    } else if (view_ == LegacyGameView::scene) {
        start_scene_motion(static_cast<scene::SceneDirection>(
            static_cast<std::int16_t>(*queued_direction)));
    }
}

bool LegacyGameRuntime::apply_deferred_motion_input() {
    const auto command = std::exchange(
        deferred_motion_command_, DeferredMotionCommand::none);
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    switch (command) {
    case DeferredMotionCommand::none:
        return false;
    case DeferredMotionCommand::world_menu:
        if (view_ == LegacyGameView::world && world_or_scene_input_active() &&
            !world_minimap_open_ && !awaiting_yes_no() &&
            scene_effect_kind_ == SceneEffectKind::none) {
            open_world_menu();
        }
        return true;
    case DeferredMotionCommand::scene_interact:
        if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
            handle_scene_result(scene_session_->tick(
                std::nullopt, true, false, false));
        }
        return true;
    case DeferredMotionCommand::scene_ui:
        if (view_ == LegacyGameView::scene && scene_session_ != nullptr &&
            world_or_scene_input_active() && !world_minimap_open_ &&
            !awaiting_yes_no() && scene_effect_kind_ == SceneEffectKind::none &&
            scene_loop_uses_key_states()) {
            handle_scene_result(scene_session_->tick(
                std::nullopt, false, true, false));
        }
        return true;
    case DeferredMotionCommand::scene_weather_disable:
        if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
            handle_scene_result(scene_session_->tick(
                std::nullopt, false, false, true));
        }
        return true;
    case DeferredMotionCommand::quick_status_items:
        return toggle_quick_status_items();
    case DeferredMotionCommand::settings_menu:
        return toggle_settings_menu();
    case DeferredMotionCommand::exit_confirm:
        return handle_system_back();
    }
    return false;
}

void LegacyGameRuntime::handle_world_step_result(
    const world::WorldDirection direction,
    const world::WorldStepResult& result) {
    diagnostics::log_info(
        "world input direction=" + std::string{world_direction_name(direction)} +
        " result=" + std::string{world_step_name(result.kind)} +
        " x=" + std::to_string(result.world_x) +
        " y=" + std::to_string(result.world_y) +
        " frame=" + std::to_string(world_session_->player_frame()));
    if (result.kind == world::WorldStepKind::enter_scene) {
        if (const auto* ranger = game_state_.ranger();
            ranger != nullptr && result.scene_id >= 0 &&
            static_cast<std::size_t>(result.scene_id) < ranger->scenes.size()) {
            const auto music = ranger->scenes[static_cast<std::size_t>(
                result.scene_id)].word(model::scene_metadata_word::entrance_music);
            if (music >= 0) {
                scene_audio_commands_.push_back(scene::SceneAudioCommand{
                    scene::SceneAudioCommand::Kind::prepare_music, music});
            }
        }
        scene_request_ = result.scene_id;
        world_move_continuation_ = result.continuation;
        world_scene_transition_pending_ = true;
        world_scene_transition_presented_ = false;
        clear_scene_effect();
    }
}

void LegacyGameRuntime::open_world_menu() {
    world_step_processed_ = true;
    world_session_->prepare_game_menu_frame();
    update_menu_counts();
    game_menu_.set_context(ui::GameMenuContext::world);
    game_menu_.show_main();
    menu_return_view_ = LegacyGameView::world;
    set_view(LegacyGameView::game_menu, "open world menu");
}

void LegacyGameRuntime::set_battle_confirmation_state(const bool active) noexcept {
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        battle_session_->set_confirmation_state(active);
    }
}

void LegacyGameRuntime::set_battle_menu_direction_states(
    const bool down, const bool up, const bool left, const bool right) noexcept {
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        battle_session_->set_player_menu_direction_states(down, up, left, right);
    }
}

void LegacyGameRuntime::set_battle_cursor_input_states(
    const bool down,
    const bool right,
    const bool left,
    const bool up,
    const bool escape) noexcept {
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        battle_session_->set_cursor_selection_input_states(
            down, right, left, up, escape);
    }
}

bool LegacyGameRuntime::battle_menu_uses_key_states() const noexcept {
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        (battle_session_->player_menu_uses_key_states() ||
         battle_session_->cursor_selection_uses_key_states());
}

bool LegacyGameRuntime::battle_escape_uses_cursor_state() const noexcept {
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        battle_session_->escape_uses_cursor_state();
}

bool LegacyGameRuntime::battle_direct_escape_active() const noexcept {
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        battle_session_->direct_escape_accepts_input();
}

bool LegacyGameRuntime::cancel_battle_automatic_mode_by_system_back() noexcept {
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        battle_session_->cancel_automatic_mode_by_system_back();
}

bool LegacyGameRuntime::handle_battle_action_shortcut(const std::uint8_t translated_key) noexcept {
    if (view_ != LegacyGameView::battle || battle_session_ == nullptr ||
        translated_key < static_cast<std::uint8_t>('0') ||
        translated_key > static_cast<std::uint8_t>('9')) {
        return false;
    }
    const auto index = translated_key == static_cast<std::uint8_t>('0')
        ? std::size_t{9U}
        : static_cast<std::size_t>(translated_key - static_cast<std::uint8_t>('1'));
    return battle_session_->request_player_magic_shortcut(index) ||
        battle_session_->request_player_action_shortcut(index);
}

bool LegacyGameRuntime::death_menu_accepts_input() const noexcept {
    return view_ == LegacyGameView::scene && scene_death_menu_active_ &&
        pending_io_ == PendingIo::none &&
        load_transition_phase_ == LoadTransitionPhase::none &&
        scene_effect_kind_ == SceneEffectKind::none &&
        scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::death_menu;
}

bool LegacyGameRuntime::awaiting_delete_confirmation() const noexcept {
    if (translated_key_input_blocked()) {
        return false;
    }
    if (view_ == LegacyGameView::title &&
        title_menu_.screen() == ui::TitleScreen::delete_confirmation) {
        return true;
    }
    if (view_ == LegacyGameView::game_menu &&
        !pending_menu_item_dispatch_.has_value() &&
        game_menu_.screen() == ui::GameMenuScreen::delete_confirmation) {
        return true;
    }
    if (death_menu_accepts_input() &&
        death_menu_.screen() == ui::DeathMenuScreen::delete_confirmation) {
        return true;
    }
    return false;
}

bool LegacyGameRuntime::awaiting_yes_no() const noexcept {
    if (translated_key_input_blocked()) {
        return false;
    }
    if (awaiting_delete_confirmation()) {
        return true;
    }
    if (view_ == LegacyGameView::attributes && attribute_controller_ != nullptr) {
        return true;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::question &&
        scene_question_presented_) {
        return true;
    }
    if (view_ == LegacyGameView::world &&
        world_menu_event_phase_ == WorldMenuEventPhase::running &&
        world_menu_event_session_ != nullptr &&
        world_menu_event_session_->pending().kind == scene::SceneStepKind::question &&
        scene_question_presented_) {
        return true;
    }
    if (view_ == LegacyGameView::game_menu &&
        !pending_menu_item_dispatch_.has_value()) {
        const auto screen = game_menu_.screen();
        if (screen == ui::GameMenuScreen::item_confirmation ||
            screen == ui::GameMenuScreen::quit_confirmation) {
            return true;
        }
    }
    if (death_menu_accepts_input() &&
        death_menu_.screen() == ui::DeathMenuScreen::quit_confirmation) {
        return true;
    }
    return false;
}

bool LegacyGameRuntime::awaiting_new_game_attributes() const noexcept {
    return !translated_key_input_blocked() &&
        view_ == LegacyGameView::attributes &&
        attribute_controller_ != nullptr;
}

bool LegacyGameRuntime::apply_new_game_baberuth_cheat() {
    if (!awaiting_new_game_attributes()) {
        return false;
    }
    attribute_controller_->apply_baberuth_cheat();
    return true;
}

input::MoveProbeResult LegacyGameRuntime::probe_movement_step(
    const input::GridDirection direction) const noexcept {
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        const auto probe = scene_session_->probe_step(
            static_cast<scene::SceneDirection>(static_cast<std::uint8_t>(direction)));
        switch (probe) {
        case scene::SceneStepProbe::walkable:
            return input::MoveProbeResult::walkable;
        case scene::SceneStepProbe::blocked_object:
            return input::MoveProbeResult::blocked_object;
        case scene::SceneStepProbe::blocked_wall:
            return input::MoveProbeResult::blocked_wall;
        }
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        const bool walkable = world_session_->can_step(
            static_cast<world::WorldDirection>(static_cast<std::uint8_t>(direction)));
        return walkable
            ? input::MoveProbeResult::walkable
            : input::MoveProbeResult::blocked_wall;
    }
    return input::MoveProbeResult::blocked_wall;
}

std::optional<input::GridDirection>
LegacyGameRuntime::current_facing_direction() const noexcept {
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        return static_cast<input::GridDirection>(
            static_cast<std::uint8_t>(scene_session_->direction()));
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        return static_cast<input::GridDirection>(
            static_cast<std::uint8_t>(world_session_->effective_direction()));
    }
    return std::nullopt;
}

bool LegacyGameRuntime::ready_for_movement_step() const noexcept {
    if (!world_or_scene_input_active() || world_minimap_open_ ||
        authoritative_motion_.active() || queued_motion_direction_.has_value()) {
        return false;
    }
    if (motion_tick_completed_ &&
        deferred_motion_command_ != DeferredMotionCommand::none) {
        return false;
    }
    if (view_ == LegacyGameView::scene) {
        return scene_session_ != nullptr &&
            scene_session_->pending().kind == scene::SceneStepKind::stay &&
            !scene_direction_input_.has_value();
    }
    if (view_ == LegacyGameView::world) {
        return movement_step_duration_ > std::chrono::nanoseconds::zero() ||
            !world_step_processed_ || motion_tick_completed_;
    }
    return false;
}

std::optional<input::GridDirection>
LegacyGameRuntime::queued_movement_direction() const noexcept {
    if (!queued_motion_direction_.has_value()) {
        return std::nullopt;
    }
    return static_cast<input::GridDirection>(
        static_cast<std::uint8_t>(*queued_motion_direction_));
}

std::pair<int, int> LegacyGameRuntime::current_map_position() const noexcept {
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        return {world_session_->world_x(), world_session_->world_y()};
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        return {scene_session_->scene_x(), scene_session_->scene_y()};
    }
    return {0, 0};
}

bool LegacyGameRuntime::gamepad_walking_context() const noexcept {
    if (!world_or_scene_input_active() || world_minimap_open_) {
        return false;
    }
    if (view_ == LegacyGameView::world) {
        return true;
    }
    return view_ == LegacyGameView::scene && scene_session_ != nullptr &&
        (scene_session_->pending().kind == scene::SceneStepKind::stay ||
         scene_session_->loop_present_pending() ||
         (motion_tick_completed_ && scene_motion_endpoint_waiting_));
}

bool LegacyGameRuntime::gamepad_cancel_suppressed_in_walking() const noexcept {
    if (world_minimap_open_ || awaiting_yes_no()) {
        return false;
    }
    if (view_ == LegacyGameView::world) {
        return world_menu_event_phase_ == WorldMenuEventPhase::none;
    }
    if (view_ == LegacyGameView::scene && !scene_death_menu_active_ &&
        scene_session_ != nullptr) {
        if (scene_session_->loop_present_pending()) {
            return true;
        }
        using scene::SceneStepKind;
        switch (scene_session_->pending().kind) {
        case SceneStepKind::stay:
        case SceneStepKind::moved:
        case SceneStepKind::scripted_move:
        case SceneStepKind::camera_pan:
        case SceneStepKind::present:
        case SceneStepKind::fade_from_black:
        case SceneStepKind::fade_to_black:
        case SceneStepKind::return_world:
            return true;
        default:
            return false;
        }
    }
    return false;
}

bool LegacyGameRuntime::gamepad_paging_active() const noexcept {
    if (translated_key_input_blocked()) {
        return false;
    }
    if (view_ == LegacyGameView::title) {
        const auto screen = title_menu_.screen();
        return screen == ui::TitleScreen::load_slots ||
            screen == ui::TitleScreen::inheritance_slots ||
            screen == ui::TitleScreen::completion_save_slots;
    }
    if (death_menu_accepts_input() &&
        death_menu_.screen() == ui::DeathMenuScreen::load_slots) {
        return true;
    }
    if (view_ == LegacyGameView::cheat_menu) {
        return cheat_menu_.modal() == ui::CheatMenuModal::none;
    }
    if (view_ == LegacyGameView::game_menu &&
        !pending_menu_item_dispatch_.has_value()) {
        const auto screen = game_menu_.screen();
        return screen == ui::GameMenuScreen::load_slots ||
            screen == ui::GameMenuScreen::save_slots ||
            (screen == ui::GameMenuScreen::items && game_menu_items_presented_) ||
            screen == ui::GameMenuScreen::status_panel;
    }
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        return battle_session_->player_item_selection_active() ||
            battle_session_->player_status_page_active();
    }
    return false;
}

bool LegacyGameRuntime::battle_item_selection_active() const noexcept {
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        battle_session_->player_item_selection_active();
}

bool LegacyGameRuntime::menu_item_selection_active() const noexcept {
    return view_ == LegacyGameView::game_menu &&
        !pending_menu_item_dispatch_.has_value() &&
        game_menu_.screen() == ui::GameMenuScreen::items;
}

bool LegacyGameRuntime::item_category_paging_active() const noexcept {
    return battle_item_selection_active() || menu_item_selection_active();
}

bool LegacyGameRuntime::toggle_quick_status_items() {
    if (pending_io_ != PendingIo::none ||
        pending_menu_item_dispatch_.has_value() ||
        awaiting_yes_no() || save_list_active()) {
        return false;
    }
    if (view_ == LegacyGameView::game_menu) {
        const auto screen = game_menu_.screen();
        if (screen == ui::GameMenuScreen::status_panel) {
            update_menu_counts();
            game_menu_.open_items(game_menu_.quick_opened());
            game_menu_items_presented_ = false;
            return true;
        }
        if (screen == ui::GameMenuScreen::items) {
            if (!game_menu_items_presented_) {
                return false;
            }
            update_menu_counts();
            game_menu_.open_status_panel(game_menu_.quick_opened());
            game_menu_items_presented_ = false;
            return true;
        }
        if (screen == ui::GameMenuScreen::main) {
            update_menu_counts();
            game_menu_.open_status_panel(false);
            return true;
        }
        return false;
    }
    if (world_or_scene_input_active() && !world_minimap_open_) {
        if (authoritative_motion_.active() || motion_tick_completed_) {
            deferred_motion_command_ = DeferredMotionCommand::quick_status_items;
            queued_motion_direction_.reset();
            return true;
        }
        if (view_ == LegacyGameView::world && world_session_ != nullptr) {
            open_world_menu();
            game_menu_.open_status_panel(true);
            return true;
        }
        if (view_ == LegacyGameView::scene && scene_loop_uses_key_states() &&
            !scene_direction_input_.has_value()) {
            // Route through SceneSession::tick(..., ui_requested=true) so
            // tick_continuation_ is set to after_action, matching pressing B.
            handle_scene_result(scene_session_->tick(
                std::nullopt, false, true, false));
            if (view_ == LegacyGameView::game_menu) {
                game_menu_.open_status_panel(true);
            }
            return true;
        }
    }
    return false;
}

void LegacyGameRuntime::configure_gamepad_settings(
    const input::GamepadSettings& settings,
    const input::GamepadSettingsLocks& locks,
    std::filesystem::path program_configuration_path) {
    settings_menu_.set_values(settings);
    settings_menu_.set_locks(locks);
    settings_menu_.set_save_error(false);
    settings_configuration_path_ = std::move(program_configuration_path);
}

void LegacyGameRuntime::configure_display_settings(
    const GameResolution resolution,
    const bool locked,
    std::filesystem::path program_configuration_path) {
    settings_menu_.set_display_resolution(resolution.width, resolution.height);
    settings_menu_.set_display_resolution_locked(locked);
    settings_menu_.set_resolution_error(false);
    display_configuration_path_ = std::move(program_configuration_path);
    pending_display_resolution_.reset();
}

bool LegacyGameRuntime::can_apply_display_resolution_now() const noexcept {
    if (!valid() || authoritative_motion_.active() || motion_tick_completed_ ||
        scene_effect_kind_ != SceneEffectKind::none ||
        load_transition_phase_ != LoadTransitionPhase::none ||
        title_startup_phase_ != TitleStartupPhase::none ||
        battle_transition_phase_ != BattleTransitionPhase::none ||
        world_scene_transition_pending_ || world_scene_return_pending_ ||
        world_menu_event_phase_ != WorldMenuEventPhase::none ||
        scene_leave_event_phase_ != SceneLeaveEventPhase::none ||
        pending_io_ != PendingIo::none ||
        scene_motion_scripted_ || scene_motion_camera_pan_) {
        return false;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        const auto kind = scene_session_->pending().kind;
        if (kind == scene::SceneStepKind::fade_to_black ||
            kind == scene::SceneStepKind::fade_from_black ||
            kind == scene::SceneStepKind::present ||
            kind == scene::SceneStepKind::moved ||
            kind == scene::SceneStepKind::battle) {
            return false;
        }
    }
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        !battle_session_->can_resize_safely()) {
        return false;
    }
    return true;
}

void LegacyGameRuntime::request_display_resolution(
    const GameResolution resolution) noexcept {
    if (display_resolution_locked()) {
        return;
    }
    pending_display_resolution_ = resolution;
}

bool LegacyGameRuntime::apply_game_resolution(const GameResolution target) noexcept {
    if (target.width < kMinimumGameWidth || target.width > kMaximumGameWidth ||
        target.height < kMinimumGameHeight || target.height > kMaximumGameHeight) {
        return false;
    }
    if (!framebuffer_.resize(target.width, target.height)) {
        return false;
    }
    if (scene_session_ != nullptr) {
        scene_session_->invalidate_cached_framebuffers();
    }
    if (world_menu_event_session_ != nullptr) {
        world_menu_event_session_->invalidate_cached_framebuffers();
    }
    if (battle_session_ != nullptr) {
        battle_session_->invalidate_cached_framebuffers();
    }
    settings_menu_.set_display_resolution(target.width, target.height);
    return true;
}

bool LegacyGameRuntime::apply_pending_display_resolution(
    const std::function<bool(GameResolution)>& apply_platform_resolution) {
    if (!pending_display_resolution_.has_value()) {
        return true;
    }
    if (!can_apply_display_resolution_now()) {
        return true;
    }
    const auto target = *pending_display_resolution_;
    pending_display_resolution_.reset();
    const auto previous = game_resolution();
    if (display_resolution_locked()) {
        settings_menu_.set_display_resolution(previous.width, previous.height);
        return false;
    }
    if (!render::find_display_resolution_preset(target.width, target.height).has_value()) {
        settings_menu_.set_display_resolution(previous.width, previous.height);
        settings_menu_.set_resolution_error(true);
        diagnostics::log_warning(
            "rejected unlisted display resolution " +
            std::to_string(target.width) + "x" + std::to_string(target.height));
        return false;
    }
    if (target == previous) {
        settings_menu_.set_display_resolution(target.width, target.height);
        settings_menu_.set_resolution_error(false);
        return true;
    }
    if (!apply_game_resolution(target)) {
        settings_menu_.set_display_resolution(previous.width, previous.height);
        settings_menu_.set_resolution_error(true);
        diagnostics::log_error(
            "failed to resize game framebuffer to " +
            std::to_string(target.width) + "x" + std::to_string(target.height));
        return false;
    }
    if (apply_platform_resolution && !apply_platform_resolution(target)) {
        static_cast<void>(apply_game_resolution(previous));
        settings_menu_.set_display_resolution(previous.width, previous.height);
        settings_menu_.set_resolution_error(true);
        diagnostics::log_error(
            "failed to resize platform textures to " +
            std::to_string(target.width) + "x" + std::to_string(target.height) +
            "; rolled back to " + std::to_string(previous.width) + "x" +
            std::to_string(previous.height));
        return false;
    }
    if (!display_configuration_path_.empty()) {
        std::string detail;
        if (!save_display_resolution_configuration(
                display_configuration_path_, target, false, detail)) {
            if (apply_platform_resolution) {
                static_cast<void>(apply_platform_resolution(previous));
            }
            static_cast<void>(apply_game_resolution(previous));
            settings_menu_.set_display_resolution(previous.width, previous.height);
            settings_menu_.set_resolution_error(true);
            diagnostics::log_warning(
                "unable to save display resolution: " + detail +
                "; rolled back to " + std::to_string(previous.width) + "x" +
                std::to_string(previous.height));
            return false;
        }
    }
    settings_menu_.set_resolution_error(false);
    diagnostics::log_info(
        "display resolution switched " +
        std::to_string(previous.width) + "x" + std::to_string(previous.height) +
        " -> " + std::to_string(target.width) + "x" + std::to_string(target.height));
    return true;
}

bool LegacyGameRuntime::can_open_settings_menu_from_current_state() const noexcept {
    if (translated_key_input_blocked() || pending_io_ != PendingIo::none ||
        world_minimap_open_ || awaiting_yes_no() || scene_death_menu_active_ ||
        world_menu_item_event_active_ || scene_motion_scripted_ ||
        scene_motion_camera_pan_) {
        return false;
    }
    if (view_ == LegacyGameView::title) {
        return title_menu_.screen() == ui::TitleScreen::main &&
            scene_effect_kind_ == SceneEffectKind::none;
    }
    if (view_ == LegacyGameView::world) {
        return world_or_scene_input_active() &&
            scene_effect_kind_ == SceneEffectKind::none;
    }
    if (view_ == LegacyGameView::scene && world_or_scene_input_active()) {
        if (authoritative_motion_.active() || motion_tick_completed_) {
            return scene_session_->pending().kind == scene::SceneStepKind::stay ||
                scene_session_->loop_present_pending() ||
                scene_motion_endpoint_waiting_;
        }
        const bool scene_idle_loop_present =
            scene_session_->loop_present_pending() &&
            scene_effect_kind_ == SceneEffectKind::present &&
            scene_effect_wait_ticks_ == 1U;
        return (scene_effect_kind_ == SceneEffectKind::none &&
                scene_loop_uses_key_states()) ||
            scene_idle_loop_present;
    }
    return false;
}

bool LegacyGameRuntime::can_open_settings_menu() const noexcept {
    return view_ == LegacyGameView::settings || can_open_settings_menu_from_current_state();
}

bool LegacyGameRuntime::prepare_scene_for_ui_open() {
    if (view_ != LegacyGameView::scene || scene_session_ == nullptr) {
        return false;
    }
    if (scene_session_->loop_present_pending() &&
        scene_effect_kind_ == SceneEffectKind::present &&
        scene_effect_wait_ticks_ == 1U) {
        clear_scene_effect();
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
    return view_ == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_effect_kind_ == SceneEffectKind::none &&
        scene_loop_uses_key_states();
}

void LegacyGameRuntime::close_settings_menu() {
    const auto target = settings_return_view_;
    set_view(target, "close settings menu");
    if (target == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::open_ui) {
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
}

bool LegacyGameRuntime::open_settings_menu() {
    if (view_ == LegacyGameView::settings || !can_open_settings_menu_from_current_state()) {
        return false;
    }
    if ((view_ == LegacyGameView::world || view_ == LegacyGameView::scene) &&
        (authoritative_motion_.active() || motion_tick_completed_ ||
         (view_ == LegacyGameView::scene && scene_direction_input_.has_value()))) {
        deferred_motion_command_ = DeferredMotionCommand::settings_menu;
        queued_motion_direction_.reset();
        return true;
    }
    if (view_ == LegacyGameView::title) {
        settings_return_view_ = LegacyGameView::title;
        settings_menu_.open();
        set_view(LegacyGameView::settings, "open settings from title");
        return true;
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        world_step_processed_ = true;
        world_session_->prepare_game_menu_frame();
        settings_return_view_ = LegacyGameView::world;
        settings_menu_.open();
        set_view(LegacyGameView::settings, "open settings from world");
        return true;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        if (!prepare_scene_for_ui_open()) {
            return false;
        }
        opening_settings_from_scene_ = true;
        handle_scene_result(scene_session_->tick(
            std::nullopt, false, true, false));
        opening_settings_from_scene_ = false;
        return view_ == LegacyGameView::settings;
    }
    return false;
}

bool LegacyGameRuntime::close_settings_menu_action() {
    if (view_ != LegacyGameView::settings) {
        return false;
    }
    close_settings_menu();
    return true;
}

bool LegacyGameRuntime::toggle_settings_menu() {
    if (view_ == LegacyGameView::settings) {
        return close_settings_menu_action();
    }
    return open_settings_menu();
}

bool LegacyGameRuntime::can_open_game_menu_from_start() const noexcept {
    if (view_ != LegacyGameView::world && view_ != LegacyGameView::scene) {
        return false;
    }
    return can_open_settings_menu_from_current_state();
}

bool LegacyGameRuntime::can_open_exit_confirm() const noexcept {
    return can_open_settings_menu_from_current_state();
}

void LegacyGameRuntime::close_exit_confirm() {
    exit_confirm_mode_ = ExitConfirmMode::exit_program;
    const auto target = exit_confirm_return_view_;
    set_view(target, "close exit confirm");
    if (target == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::open_ui) {
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
    clear_cheat_close_movement_states_requested_ = true;
}

bool LegacyGameRuntime::handle_system_back() {
    if (world_minimap_open_ && world_minimap_teleport_confirm_.has_value()) {
        world_minimap_teleport_confirm_.reset();
        world_minimap_refresh_frames_ = 2;
        return true;
    }
    if (view_ == LegacyGameView::exit_confirm) {
        close_exit_confirm();
        return true;
    }
    if (!can_open_settings_menu_from_current_state()) {
        return false;
    }
    if ((view_ == LegacyGameView::world || view_ == LegacyGameView::scene) &&
        (authoritative_motion_.active() || motion_tick_completed_ ||
         (view_ == LegacyGameView::scene && scene_direction_input_.has_value()))) {
        deferred_motion_command_ = DeferredMotionCommand::exit_confirm;
        queued_motion_direction_.reset();
        return true;
    }
    if (view_ == LegacyGameView::title) {
        exit_confirm_return_view_ = LegacyGameView::title;
        exit_confirm_selection_ = 1U;
        set_view(LegacyGameView::exit_confirm, "open exit confirm from title");
        return true;
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        world_step_processed_ = true;
        world_session_->prepare_game_menu_frame();
        exit_confirm_return_view_ = LegacyGameView::world;
        exit_confirm_selection_ = 1U;
        set_view(LegacyGameView::exit_confirm, "open exit confirm from world");
        return true;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        if (!prepare_scene_for_ui_open()) {
            return false;
        }
        opening_exit_confirm_from_scene_ = true;
        handle_scene_result(scene_session_->tick(
            std::nullopt, false, true, false));
        opening_exit_confirm_from_scene_ = false;
        return view_ == LegacyGameView::exit_confirm;
    }
    return false;
}

bool LegacyGameRuntime::open_game_menu_from_start() {
    if (!can_open_game_menu_from_start()) {
        return false;
    }
    if (authoritative_motion_.active() || motion_tick_completed_ ||
        (view_ == LegacyGameView::scene && scene_direction_input_.has_value())) {
        deferred_motion_command_ = view_ == LegacyGameView::world
            ? DeferredMotionCommand::world_menu
            : DeferredMotionCommand::scene_ui;
        queued_motion_direction_.reset();
        return true;
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        open_world_menu();
        return true;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        if (!prepare_scene_for_ui_open()) {
            return false;
        }
        handle_scene_result(scene_session_->tick(
            std::nullopt, false, true, false));
        return view_ == LegacyGameView::game_menu;
    }
    return false;
}

bool LegacyGameRuntime::can_close_game_menu_from_start() const noexcept {
    if (view_ != LegacyGameView::game_menu) {
        return false;
    }
    if (menu_return_view_ != LegacyGameView::world &&
        menu_return_view_ != LegacyGameView::scene) {
        return false;
    }
    if (translated_key_input_blocked() || pending_io_ != PendingIo::none ||
        pending_menu_item_dispatch_.has_value() ||
        scene_effect_kind_ != SceneEffectKind::none ||
        world_menu_event_phase_ != WorldMenuEventPhase::none ||
        scene_leave_event_phase_ != SceneLeaveEventPhase::none ||
        world_menu_item_event_active_ || leave_protagonist_notice_pending_) {
        return false;
    }
    if (game_menu_.screen() == ui::GameMenuScreen::item_effect &&
        !game_menu_item_stage_presented_) {
        return false;
    }
    return true;
}

bool LegacyGameRuntime::close_game_menu_from_start() {
    if (!can_close_game_menu_from_start()) {
        return false;
    }
    pending_menu_item_slot_.reset();
    pending_menu_item_id_.reset();
    pending_menu_item_role_.reset();
    pending_menu_item_effect_.reset();
    pending_menu_item_dispatch_.reset();
    game_menu_items_presented_ = false;
    game_menu_item_stage_presented_ = false;
    game_menu_.reset_all_layers();
    const auto target = menu_return_view_;
    set_view(target, "close all game menus from start");
    if (target == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::open_ui) {
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
    return true;
}

CheatValidationContext LegacyGameRuntime::cheat_validation_context() const noexcept {
    return CheatValidationContext{
        &startup_resources_.ranger(),
        save_asset_fingerprints_ ? &*save_asset_fingerprints_ : nullptr,
    };
}

bool LegacyGameRuntime::can_open_cheat_menu() const noexcept {
    if (translated_key_input_blocked() || pending_io_ != PendingIo::none ||
        world_minimap_open_ || awaiting_yes_no() || scene_death_menu_active_ ||
        world_menu_item_event_active_ || scene_motion_scripted_ ||
        scene_motion_camera_pan_ || authoritative_motion_.active() ||
        motion_tick_completed_ || queued_motion_direction_.has_value() ||
        scene_effect_kind_ != SceneEffectKind::none ||
        world_menu_event_phase_ != WorldMenuEventPhase::none ||
        scene_leave_event_phase_ != SceneLeaveEventPhase::none ||
        !world_or_scene_input_active() || game_state_.snapshot() == nullptr) {
        return false;
    }
    if (view_ == LegacyGameView::world) {
        return world_session_ != nullptr;
    }
    if (view_ == LegacyGameView::scene) {
        return scene_session_ != nullptr &&
            !scene_direction_input_.has_value() &&
            scene_loop_uses_key_states() &&
            scene_session_->pending().kind == scene::SceneStepKind::stay;
    }
    return false;
}

namespace {

NODISCARD std::vector<ui::CheatItemEntry> build_cheat_menu_items(
    const model::RuntimeRangerState& ranger) {
    auto catalog = build_cheat_item_catalog(ranger);
    std::vector<ui::CheatItemEntry> items;
    items.reserve(catalog.size());
    for (auto& entry : catalog) {
        ui::CheatItemEntry item;
        item.item_id = entry.item_id;
        item.category = entry.category;
        item.name = std::move(entry.name);
        item.quantity = entry.quantity;
        if (entry.usage.has_value()) {
            item.in_use = true;
            item.equipped = entry.usage->equipped;
            item.practicing = entry.usage->practicing;
            item.in_use_reason = format_item_in_use_reason(*entry.usage);
        }
        items.push_back(std::move(item));
    }
    return items;
}

NODISCARD std::vector<ui::CheatMagicCatalogItem> build_cheat_menu_magics(
    const model::RuntimeRangerState& ranger) {
    auto catalog = build_cheat_magic_catalog(ranger);
    std::vector<ui::CheatMagicCatalogItem> magics;
    magics.reserve(catalog.size());
    for (auto& entry : catalog) {
        magics.push_back(ui::CheatMagicCatalogItem{entry.magic_id, std::move(entry.name)});
    }
    return magics;
}

NODISCARD ui::CheatPracticeStatusView build_cheat_practice_view(
    const model::RuntimeRangerState& ranger,
    const std::size_t role_index,
    const model::PracticeRules& practice_rules,
    const bool new_game_plus) {
    auto info = evaluate_practice_fill(ranger, role_index, practice_rules, new_game_plus);
    ui::CheatPracticeStatusView view;
    view.ready = info.status == CheatPracticeFillStatus::ready;
    view.manual_name = std::move(info.manual_name);
    view.current_experience = info.current_experience;
    view.required_experience = info.required_experience;
    view.reason = std::move(info.reason);
    return view;
}

}  // namespace

void LegacyGameRuntime::enter_cheat_menu(const LegacyGameView return_view) {
    const auto* snapshot = game_state_.snapshot();
    if (snapshot == nullptr) {
        return;
    }
    std::vector<ui::CheatPartyMemberEntry> members;
    for (std::size_t slot = 0U; slot < model::kTeamMemberCount; ++slot) {
        const auto role_id = snapshot->ranger.header.team_member(slot).value;
        if (role_id < 0 || static_cast<std::size_t>(role_id) >= snapshot->ranger.roles.size()) {
            continue;
        }
        const auto idx = static_cast<std::size_t>(role_id);
        members.push_back(ui::CheatPartyMemberEntry{
            idx,
            snapshot->ranger.roles[idx].name,
        });
    }
    if (members.empty()) {
        return;
    }
    cheat_return_view_ = return_view;
    cheat_backup_done_this_open_ = false;
    const auto first_role_index = members.front().role_index;
    const auto& first_role = snapshot->ranger.roles[first_role_index];
    cheat_menu_.open(
        std::move(members),
        0U,
        first_role,
        current_silver(snapshot->ranger.header),
        snapshot->configuration.enabled,
        build_cheat_menu_items(snapshot->ranger),
        build_cheat_menu_magics(snapshot->ranger),
        build_cheat_practice_view(
            snapshot->ranger,
            first_role_index,
            startup_resources_.practice_rules(),
            snapshot->configuration.enabled),
        battle_assist_);
    set_view(LegacyGameView::cheat_menu, "open cheat menu");
}

bool LegacyGameRuntime::open_cheat_menu() {
    if (view_ == LegacyGameView::cheat_menu) {
        return false;
    }
    if (!can_open_cheat_menu()) {
        return false;
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        world_step_processed_ = true;
        world_session_->prepare_game_menu_frame();
        enter_cheat_menu(LegacyGameView::world);
        return view_ == LegacyGameView::cheat_menu;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        opening_cheat_from_scene_ = true;
        handle_scene_result(scene_session_->tick(
            std::nullopt, false, true, false));
        opening_cheat_from_scene_ = false;
        return view_ == LegacyGameView::cheat_menu;
    }
    return false;
}

void LegacyGameRuntime::close_cheat_menu() {
    if (view_ != LegacyGameView::cheat_menu) {
        return;
    }
    const auto target = cheat_return_view_;
    clear_cheat_close_movement_states_requested_ = true;
    queued_motion_direction_.reset();
    scene_direction_input_.reset();
    set_view(target, "close cheat menu");
    if (target == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::open_ui) {
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
}

bool LegacyGameRuntime::close_cheat_menu_immediate() {
    if (view_ != LegacyGameView::cheat_menu) {
        return false;
    }
    cheat_menu_.discard_for_immediate_close();
    close_cheat_menu();
    return true;
}

void LegacyGameRuntime::execute_cheat_action(
    const ui::CheatMenuAction action,
    const bool skip_backup) {
    auto* snapshot = game_state_.snapshot();
    if (snapshot == nullptr || cheat_menu_.party_members().empty()) {
        return;
    }
    if (action == ui::CheatMenuAction::apply_item_edit &&
        cheat_menu_.editing_item_draft() == 0) {
        if (const auto usage = find_item_usage(snapshot->ranger, cheat_menu_.editing_item_id());
            usage.has_value()) {
            cheat_menu_.show_notice(format_item_in_use_reason(*usage), true);
            return;
        }
    }
    const auto precheck_member_idx = cheat_menu_.selected_member_index();
    const auto precheck_role_index = cheat_menu_.party_members()[precheck_member_idx].role_index;
    if (action == ui::CheatMenuAction::fill_practice_exp) {
        const auto info = evaluate_practice_fill(
            snapshot->ranger,
            precheck_role_index,
            startup_resources_.practice_rules(),
            snapshot->configuration.enabled);
        if (info.status != CheatPracticeFillStatus::ready) {
            cheat_menu_.show_notice(info.reason, true);
            return;
        }
    }
    if (action == ui::CheatMenuAction::remove_magic &&
        precheck_role_index < snapshot->ranger.roles.size() &&
        learned_magic_count(snapshot->ranger.roles[precheck_role_index]) <= 1U) {
        cheat_menu_.show_notice(u8"最後一種武功不可移除", true);
        return;
    }
    if (action == ui::CheatMenuAction::apply_battle_assist) {
        const auto current = battle_assist_.normalized();
        const auto target = cheat_menu_.requested_battle_assist().normalized();
        model::BattleAssistConfig newly_enabled{};
        newly_enabled.invincible = !current.invincible && target.invincible;
        newly_enabled.lock_mp = !current.lock_mp && target.lock_mp;
        newly_enabled.lock_physical_power =
            !current.lock_physical_power && target.lock_physical_power;
        const bool needs_backup = newly_enabled.any_stat_lock_enabled();

        if (!needs_backup) {
            battle_assist_ = target;
            cheat_menu_.set_battle_assist(battle_assist_);
            std::u8string msg = u8"已更新戰鬥輔助設定";
            if (target.exp_multiplier != current.exp_multiplier) {
                msg = target.exp_multiplier == 1
                    ? u8"已重設戰後經驗為 1 倍"
                    : (u8"已設戰後經驗為 " +
                       std::u8string(
                           reinterpret_cast<const char8_t*>(
                               std::to_string(target.exp_multiplier).data()),
                           std::to_string(target.exp_multiplier).size()) +
                       u8" 倍");
            } else if (target.one_hit_kill != current.one_hit_kill) {
                msg = target.one_hit_kill ? u8"已開啟一擊必殺" : u8"已關閉一擊必殺";
            } else if (current.invincible && !target.invincible) {
                msg = u8"已關閉無敵";
            } else if (current.lock_mp && !target.lock_mp) {
                msg = u8"已關閉鎖內力";
            } else if (current.lock_physical_power && !target.lock_physical_power) {
                msg = u8"已關閉鎖體力";
            }
            cheat_menu_.show_notice(std::move(msg), false);
            return;
        }

        if (!skip_backup && !cheat_backup_done_this_open_) {
            const auto backup = create_cheat_backup(save_root_path_, cheat_backup_options_);
            if (backup.status == CheatBackupStatus::no_saves_found) {
                cheat_menu_.request_no_save_backup_confirmation(action);
                return;
            }
            if (backup.status == CheatBackupStatus::failed) {
                diagnostics::log_warning("cheat backup failed: " + backup.detail);
                cheat_menu_.show_notice(u8"備份失敗，未作任何修改", true);
                return;
            }
            cheat_backup_done_this_open_ = true;
            diagnostics::log_info(
                "cheat backup created files=" + std::to_string(backup.file_count) +
                " dir=" + backup.backup_dir.filename().string());
        } else if (skip_backup) {
            cheat_backup_done_this_open_ = true;
        }

        const auto fill_result =
            apply_battle_assist_party_fill(*snapshot, newly_enabled, cheat_validation_context());
        if (!fill_result.ok) {
            diagnostics::log_warning("cheat battle assist rejected: " + fill_result.error);
            cheat_menu_.show_notice(
                std::u8string(
                    reinterpret_cast<const char8_t*>(fill_result.error.data()),
                    fill_result.error.size()),
                true);
            return;
        }
        battle_assist_ = target;
        update_menu_counts();
        std::u8string success_msg = u8"已開啟鎖定並補滿現有隊員";
        if (newly_enabled.invincible && !newly_enabled.lock_mp && !newly_enabled.lock_physical_power) {
            success_msg = u8"已開啟無敵（全隊生命回滿，清除內傷中毒）";
        } else if (newly_enabled.lock_mp && !newly_enabled.invincible && !newly_enabled.lock_physical_power) {
            success_msg = u8"已開啟鎖內力（全隊內力回滿）";
        } else if (newly_enabled.lock_physical_power && !newly_enabled.invincible && !newly_enabled.lock_mp) {
            success_msg = u8"已開啟鎖體力（全隊體力回滿）";
        }
        cheat_menu_.sync_after_apply(
            snapshot->ranger.roles[precheck_role_index],
            current_silver(snapshot->ranger.header),
            build_cheat_menu_items(snapshot->ranger),
            build_cheat_menu_magics(snapshot->ranger),
            build_cheat_practice_view(
                snapshot->ranger,
                precheck_role_index,
                startup_resources_.practice_rules(),
                snapshot->configuration.enabled),
            battle_assist_);
        cheat_menu_.show_notice(std::move(success_msg), false);
        return;
    }
    if (!skip_backup && !cheat_backup_done_this_open_) {
        const auto backup = create_cheat_backup(save_root_path_, cheat_backup_options_);
        if (backup.status == CheatBackupStatus::no_saves_found) {
            cheat_menu_.request_no_save_backup_confirmation(action);
            return;
        }
        if (backup.status == CheatBackupStatus::failed) {
            diagnostics::log_warning("cheat backup failed: " + backup.detail);
            std::u8string msg = u8"備份失敗，未作任何修改";
            cheat_menu_.show_notice(std::move(msg), true);
            return;
        }
        cheat_backup_done_this_open_ = true;
        diagnostics::log_info(
            "cheat backup created files=" + std::to_string(backup.file_count) +
            " dir=" + backup.backup_dir.filename().string());
    } else if (skip_backup) {
        cheat_backup_done_this_open_ = true;
    }

    const auto member_idx = cheat_menu_.selected_member_index();
    const auto role_index = cheat_menu_.party_members()[member_idx].role_index;
    const auto ctx = cheat_validation_context();
    CheatApplyResult result{};
    std::u8string success_message = u8"已套用修改";

    switch (action) {
    case ui::CheatMenuAction::full_heal:
        result = apply_party_full_heal(*snapshot, ctx);
        success_message = u8"全隊已回滿（返回大地圖存檔保留）";
        break;
    case ui::CheatMenuAction::fill_silver:
        result = apply_silver(*snapshot, model::kCheatSilverMax, true, ctx);
        success_message = result.changed
            ? u8"已補滿銀兩至 30000"
            : u8"銀兩已達 30000 以上，未減少";
        break;
    case ui::CheatMenuAction::apply_silver_edit:
        result = apply_silver(*snapshot, cheat_menu_.draft_silver(), false, ctx);
        success_message = u8"已套用銀兩修改";
        break;
    case ui::CheatMenuAction::apply_role_edits: {
        const auto ui_edits = cheat_menu_.collect_role_edits();
        std::vector<CheatRoleEdit> service_edits;
        service_edits.reserve(ui_edits.size());
        for (const auto& entry : ui_edits) {
            service_edits.push_back(CheatRoleEdit{entry.attribute, entry.value});
        }
        result = apply_role_edits(*snapshot, role_index, service_edits, ctx);
        success_message = u8"已套用屬性修改";
        break;
    }
    case ui::CheatMenuAction::apply_item_edit:
        result = apply_item_quantity(
            *snapshot,
            cheat_menu_.editing_item_id(),
            cheat_menu_.editing_item_draft(),
            ctx);
        success_message = cheat_menu_.editing_item_draft() == 0
            ? u8"已移除物品（返回大地圖存檔保留）"
            : u8"已套用物品數量修改（返回大地圖存檔保留）";
        break;
    case ui::CheatMenuAction::fill_practice_exp:
        result = apply_fill_practice_experience(
            *snapshot, role_index, startup_resources_.practice_rules(), ctx);
        success_message = u8"下次戰鬥取得經驗後結算";
        break;
    case ui::CheatMenuAction::upgrade_all_magics_10:
        result = apply_upgrade_all_magics_to_10(*snapshot, role_index, ctx);
        success_message = result.changed
            ? u8"已將未滿10級武功升至10級"
            : u8"所有已學武功皆已達 10 級以上";
        break;
    case ui::CheatMenuAction::apply_magic_level:
        result = apply_magic_slot_level(
            *snapshot,
            role_index,
            cheat_menu_.editing_magic_slot(),
            cheat_menu_.editing_magic_draft_level(),
            ctx);
        success_message = u8"已調整武功等級";
        break;
    case ui::CheatMenuAction::add_magic:
        result = apply_add_magic(
            *snapshot, role_index, cheat_menu_.selected_picker_magic_id(), ctx);
        success_message = u8"已加入武功";
        break;
    case ui::CheatMenuAction::replace_magic:
        result = apply_replace_magic(
            *snapshot,
            role_index,
            cheat_menu_.magic_picker_slot(),
            cheat_menu_.selected_picker_magic_id(),
            ctx);
        success_message = u8"已替換武功";
        break;
    case ui::CheatMenuAction::remove_magic:
        result = apply_remove_magic(
            *snapshot, role_index, cheat_menu_.editing_magic_slot(), ctx);
        success_message = u8"已移除武功";
        break;
    case ui::CheatMenuAction::apply_battle_assist:
    case ui::CheatMenuAction::none:
        return;
    }

    if (!result.ok) {
        diagnostics::log_warning("cheat apply rejected: " + result.error);
        cheat_menu_.show_notice(
            std::u8string(reinterpret_cast<const char8_t*>(result.error.data()), result.error.size()),
            true);
        return;
    }
    update_menu_counts();
    cheat_menu_.sync_after_apply(
        snapshot->ranger.roles[role_index],
        current_silver(snapshot->ranger.header),
        build_cheat_menu_items(snapshot->ranger),
        build_cheat_menu_magics(snapshot->ranger),
        build_cheat_practice_view(
            snapshot->ranger,
            role_index,
            startup_resources_.practice_rules(),
            snapshot->configuration.enabled),
        battle_assist_);
    cheat_menu_.show_notice(std::move(success_message), false);
}

void LegacyGameRuntime::handle_cheat_menu_command(const ui::CheatMenuCommand command) {
    const auto* snapshot = game_state_.snapshot();
    switch (command) {
    case ui::CheatMenuCommand::close:
        close_cheat_menu();
        break;
    case ui::CheatMenuCommand::select_member:
        if (snapshot != nullptr &&
            cheat_menu_.requested_member_index() < cheat_menu_.party_members().size()) {
            const auto next_idx = cheat_menu_.requested_member_index();
            const auto role_idx = cheat_menu_.party_members()[next_idx].role_index;
            if (role_idx < snapshot->ranger.roles.size()) {
                cheat_menu_.set_member_role(
                    next_idx,
                    snapshot->ranger.roles[role_idx],
                    build_cheat_practice_view(
                        snapshot->ranger,
                        role_idx,
                        startup_resources_.practice_rules(),
                        snapshot->configuration.enabled));
            }
        }
        break;
    case ui::CheatMenuCommand::apply_full_heal:
        execute_cheat_action(ui::CheatMenuAction::full_heal, false);
        break;
    case ui::CheatMenuCommand::apply_role_edits:
        execute_cheat_action(ui::CheatMenuAction::apply_role_edits, false);
        break;
    case ui::CheatMenuCommand::apply_silver_edit:
        execute_cheat_action(ui::CheatMenuAction::apply_silver_edit, false);
        break;
    case ui::CheatMenuCommand::apply_fill_silver:
        execute_cheat_action(ui::CheatMenuAction::fill_silver, false);
        break;
    case ui::CheatMenuCommand::apply_item_edit:
        execute_cheat_action(ui::CheatMenuAction::apply_item_edit, false);
        break;
    case ui::CheatMenuCommand::apply_fill_practice_exp:
        execute_cheat_action(ui::CheatMenuAction::fill_practice_exp, false);
        break;
    case ui::CheatMenuCommand::apply_upgrade_all_magics_10:
        execute_cheat_action(ui::CheatMenuAction::upgrade_all_magics_10, false);
        break;
    case ui::CheatMenuCommand::apply_magic_level:
        execute_cheat_action(ui::CheatMenuAction::apply_magic_level, false);
        break;
    case ui::CheatMenuCommand::apply_add_magic:
        execute_cheat_action(ui::CheatMenuAction::add_magic, false);
        break;
    case ui::CheatMenuCommand::apply_replace_magic:
        execute_cheat_action(ui::CheatMenuAction::replace_magic, false);
        break;
    case ui::CheatMenuCommand::apply_remove_magic:
        execute_cheat_action(ui::CheatMenuAction::remove_magic, false);
        break;
    case ui::CheatMenuCommand::apply_battle_assist:
        execute_cheat_action(ui::CheatMenuAction::apply_battle_assist, false);
        break;
    case ui::CheatMenuCommand::confirm_without_backup:
        execute_cheat_action(cheat_menu_.pending_action(), true);
        break;
    case ui::CheatMenuCommand::none:
        break;
    }
}

void LegacyGameRuntime::set_yes_no_prompt_style(
    const text::YesNoPromptStyle style) noexcept {
    yes_no_prompt_style_ = style;
    basic_renderer_.set_yes_no_prompt_style(style);
    if (scene_session_ != nullptr) {
        scene_session_->set_yes_no_prompt_style(style);
    }
    if (world_menu_event_session_ != nullptr) {
        world_menu_event_session_->set_yes_no_prompt_style(style);
    }
}

void LegacyGameRuntime::set_gamepad_prompt_mode(
    const bool active, const bool swap_ab) noexcept {
    if (!active) {
        set_yes_no_prompt_style(text::YesNoPromptStyle::keyboard);
    } else {
        set_yes_no_prompt_style(
            swap_ab ? text::YesNoPromptStyle::gamepad_ba
                    : text::YesNoPromptStyle::gamepad_ab);
    }
}

bool LegacyGameRuntime::translated_key_input_blocked() const noexcept {
    return !valid() || view_ == LegacyGameView::exited || pending_world_exit_ ||
        world_scene_transition_pending_ || world_scene_return_pending_ ||
        pending_scene_teleport_.has_value() ||
        load_transition_phase_ != LoadTransitionPhase::none ||
        battle_transition_phase_ != BattleTransitionPhase::none ||
        title_startup_phase_ != TitleStartupPhase::none ||
        pending_title_result_.has_value() || pending_name_accept_ ||
        pending_new_game_wait_present_ || pending_new_game_scene_start_;
}

bool LegacyGameRuntime::world_or_scene_input_active() const noexcept {
    return valid() && !pending_world_exit_ && !world_scene_transition_pending_ &&
        !world_scene_return_pending_ &&
        load_transition_phase_ == LoadTransitionPhase::none &&
        battle_transition_phase_ == BattleTransitionPhase::none &&
        world_menu_event_phase_ == WorldMenuEventPhase::none &&
        scene_leave_event_phase_ == SceneLeaveEventPhase::none &&
        !leave_protagonist_notice_pending_ &&
        ((view_ == LegacyGameView::world && world_session_ != nullptr) ||
         (view_ == LegacyGameView::scene && scene_session_ != nullptr));
}

input::DirectionRepeatContext
LegacyGameRuntime::direction_repeat_context() const noexcept {
    using input::DirectionRepeatContext;
    if (translated_key_input_blocked()) {
        return DirectionRepeatContext::none;
    }
    if (world_or_scene_input_active()) {
        // 行走终点的事件与重绘处理期间仍按移动重复，按住方向键时连续行走不中断。
        if (view_ == LegacyGameView::world ||
            scene_session_->pending().kind == scene::SceneStepKind::stay ||
            scene_session_->loop_present_pending() ||
            (motion_tick_completed_ && scene_motion_endpoint_waiting_)) {
            return DirectionRepeatContext::movement;
        }
    }
    if (view_ == LegacyGameView::settings) {
        return DirectionRepeatContext::menu;
    }
    if (view_ == LegacyGameView::cheat_menu) {
        const auto modal = cheat_menu_.modal();
        return (modal == ui::CheatMenuModal::none ||
                modal == ui::CheatMenuModal::edit_item_quantity ||
                modal == ui::CheatMenuModal::edit_magic_level ||
                modal == ui::CheatMenuModal::select_magic)
            ? DirectionRepeatContext::menu
            : DirectionRepeatContext::none;
    }
    if (view_ == LegacyGameView::title) {
        const auto screen = title_menu_.screen();
        if (screen == ui::TitleScreen::main || screen == ui::TitleScreen::new_game_options) {
            return DirectionRepeatContext::menu;
        }
        if (screen == ui::TitleScreen::load_slots || screen == ui::TitleScreen::inheritance_slots ||
            screen == ui::TitleScreen::completion_save_slots) {
            return DirectionRepeatContext::save_list;
        }
        return DirectionRepeatContext::none;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        const auto pending_kind = scene_session_->pending().kind;
        if (pending_kind == scene::SceneStepKind::shop && scene_shop_presented_) {
            return DirectionRepeatContext::menu;
        }
        if (pending_kind == scene::SceneStepKind::load_menu) {
            return DirectionRepeatContext::menu;
        }
        if (pending_kind == scene::SceneStepKind::death_menu &&
            death_menu_accepts_input()) {
            if (death_menu_.screen() == ui::DeathMenuScreen::main) {
                return DirectionRepeatContext::menu;
            }
            if (death_menu_.screen() == ui::DeathMenuScreen::load_slots) {
                return DirectionRepeatContext::save_list;
            }
        }
        return DirectionRepeatContext::none;
    }
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        if (battle_session_->cursor_selection_uses_key_states()) {
            return DirectionRepeatContext::battle_cursor;
        }
        if (battle_session_->player_menu_uses_key_states() ||
            battle_session_->phase() ==
                battle::BattleSessionPhase::player_item_selection ||
            battle_session_->phase() ==
                battle::BattleSessionPhase::player_status_selection ||
            battle_session_->player_status_page_active()) {
            // 状态页长按上下连续切换人物（敌方可达十余人）。
            return DirectionRepeatContext::menu;
        }
        return DirectionRepeatContext::none;
    }
    if (view_ == LegacyGameView::game_menu) {
        if (pending_menu_item_dispatch_.has_value()) {
            return DirectionRepeatContext::none;
        }
        const auto screen = game_menu_.screen();
        const bool item_stage =
            (screen == ui::GameMenuScreen::party_select &&
             game_menu_.pending_party_command() == ui::GameMenuCommand::items) ||
            screen == ui::GameMenuScreen::item_confirmation ||
            screen == ui::GameMenuScreen::item_effect ||
            (screen == ui::GameMenuScreen::notice &&
             pending_menu_item_slot_.has_value());
        if ((screen == ui::GameMenuScreen::items && !game_menu_items_presented_) ||
            (item_stage && !game_menu_item_stage_presented_)) {
            return DirectionRepeatContext::none;
        }
        switch (screen) {
        case ui::GameMenuScreen::main:
        case ui::GameMenuScreen::party_select:
        case ui::GameMenuScreen::status_panel:
        case ui::GameMenuScreen::items:
        case ui::GameMenuScreen::system:
            return DirectionRepeatContext::menu;
        case ui::GameMenuScreen::load_slots:
        case ui::GameMenuScreen::save_slots:
            return DirectionRepeatContext::save_list;
        case ui::GameMenuScreen::party_notice:
        case ui::GameMenuScreen::item_confirmation:
        case ui::GameMenuScreen::item_effect:
        case ui::GameMenuScreen::notice:
        case ui::GameMenuScreen::delete_confirmation:
        case ui::GameMenuScreen::quit_confirmation:
            return DirectionRepeatContext::none;
        }
    }
    return DirectionRepeatContext::none;
}

std::uint8_t LegacyGameRuntime::take_clear_battle_menu_direction_request() noexcept {
    return battle_session_ != nullptr
        ? battle_session_->take_clear_player_menu_direction_request() : 0U;
}

std::uint8_t LegacyGameRuntime::take_clear_battle_cursor_key_request() noexcept {
    return battle_session_ != nullptr
        ? battle_session_->take_clear_cursor_selection_key_request() : 0U;
}

bool LegacyGameRuntime::take_clear_battle_confirmation_states_request() noexcept {
    return battle_session_ != nullptr &&
        battle_session_->take_clear_confirmation_states_request();
}

void LegacyGameRuntime::advance(const std::uint32_t bios_tick) {
    if (motion_tick_completed_) {
        finish_completed_motion_tick();
        return;
    }
    if (authoritative_motion_.active()) {
        world_step_processed_ = false;
        return;
    }
    if (pending_io_ != PendingIo::none) {
        if (!pending_io_wait_presented_) {
            world_step_processed_ = false;
            return;
        }
        perform_pending_io();
        world_step_processed_ = false;
        return;
    }
    if ((world_scene_transition_pending_ && !world_scene_transition_presented_) ||
        (world_scene_return_pending_ && !world_scene_return_presented_)) {
        world_step_processed_ = false;
        return;
    }
    if (advance_scene_effect()) {
        world_step_processed_ = false;
        return;
    }
    if (world_menu_event_phase_ == WorldMenuEventPhase::running) {
        world_step_processed_ = false;
        return;
    }
    if (view_ == LegacyGameView::world && world_session_ != nullptr) {
        if (!world_step_processed_) {
            world_session_->idle_tick();
            physical_power_counter_ = world_session_->physical_power_counter();
        }
        world_session_->periodic_tick();
        world_session_->idle_animation_tick();
    } else if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        battle_session_->advance(bios_tick);
        begin_battle_transition_if_ready();
        finish_battle_if_ready();
    } else if (view_ == LegacyGameView::scene && scene_session_ != nullptr &&
               scene_session_->pending().kind == scene::SceneStepKind::stay) {
        const auto direction = scene_direction_input_;
        const auto interact_requested =
            !direction.has_value() && scene_interact_requested_;
        const auto ui_requested =
            !direction.has_value() && !interact_requested && scene_ui_requested_;
        const auto skip_player_idle =
            !direction.has_value() && !interact_requested && !ui_requested &&
            scene_idle_skip_requested_;
        scene_direction_input_.reset();
        scene_interact_requested_ = false;
        scene_ui_requested_ = false;
        scene_idle_skip_requested_ = false;
        if (direction.has_value() &&
            movement_step_duration_ > std::chrono::nanoseconds::zero()) {
            start_scene_motion(*direction);
        } else {
            handle_scene_result(scene_session_->tick(
                direction, interact_requested, ui_requested, skip_player_idle));
            if (deferred_motion_command_ == DeferredMotionCommand::settings_menu &&
                view_ == LegacyGameView::scene && scene_loop_uses_key_states()) {
                static_cast<void>(apply_deferred_motion_input());
            }
        }
    } else {
        scene_direction_input_.reset();
    }
    world_step_processed_ = false;
}

bool LegacyGameRuntime::uses_fade_frame_clock() const noexcept {
    return scene_effect_kind_ == SceneEffectKind::fade_to_black ||
        scene_effect_kind_ == SceneEffectKind::fade_from_black ||
        (view_ == LegacyGameView::battle && battle_session_ != nullptr &&
         battle_session_->phase() == battle::BattleSessionPhase::initial_fade);
}

bool LegacyGameRuntime::allows_speed_boost() const noexcept {
    if (world_minimap_open_ ||
        awaiting_yes_no() ||
        death_menu_accepts_input() ||
        scene_death_menu_active_ ||
        pending_io_ != PendingIo::none ||
        title_startup_phase_ != TitleStartupPhase::none ||
        pending_title_result_.has_value()) {
        return false;
    }
    switch (view_) {
    case LegacyGameView::title:
    case LegacyGameView::name_entry:
    case LegacyGameView::attributes:
    case LegacyGameView::game_menu:
    case LegacyGameView::settings:
    case LegacyGameView::cheat_menu:
    case LegacyGameView::exit_confirm:
    case LegacyGameView::error:
    case LegacyGameView::exited:
        return false;
    case LegacyGameView::world:
        if (world_menu_event_phase_ == WorldMenuEventPhase::running &&
            world_menu_event_session_ != nullptr) {
            return scene_step_allows_speed_boost(
                world_menu_event_session_->pending().kind);
        }
        return world_session_ != nullptr;
    case LegacyGameView::scene:
        if (scene_session_ == nullptr) {
            return false;
        }
        if (scene_effect_kind_ == SceneEffectKind::fade_to_black ||
            scene_effect_kind_ == SceneEffectKind::fade_from_black) {
            return true;
        }
        return scene_step_allows_speed_boost(scene_session_->pending().kind);
    case LegacyGameView::battle:
        if (battle_session_ == nullptr) {
            return false;
        }
        if (battle_transition_phase_ != BattleTransitionPhase::none) {
            return true;
        }
        return battle_session_->allows_speed_boost();
    }
    return false;
}

RgbaFadeOverlay LegacyGameRuntime::rgba_fade_overlay() const noexcept {
    if (scene_effect_kind_ == SceneEffectKind::fade_to_black) {
        return {
            render::fade_to_black_alpha(scene_effect_frame_),
            scene_effect_frame_ == 0U};
    }
    if (scene_effect_kind_ == SceneEffectKind::fade_from_black) {
        const auto repeated_black_frame =
            scene_effect_repeat_initial_frame_ && scene_effect_frame_ == 0U;
        const auto alpha_frame = scene_effect_repeat_initial_frame_ &&
                scene_effect_frame_ != 0U
            ? scene_effect_frame_ - 1U
            : scene_effect_frame_;
        return {
            repeated_black_frame
                ? std::uint8_t{255U}
                : render::fade_from_black_alpha(alpha_frame),
            scene_effect_frame_ == 0U};
    }

    const auto black_present =
        title_startup_phase_ == TitleStartupPhase::black_menu_present ||
        load_transition_phase_ == LoadTransitionPhase::first_black_present ||
        load_transition_phase_ == LoadTransitionPhase::second_black_present ||
        world_menu_event_phase_ == WorldMenuEventPhase::leave_post_redraw_present ||
        scene_leave_event_phase_ == SceneLeaveEventPhase::redraw_present ||
        (world_scene_return_pending_ && !world_scene_return_presented_);
    if (black_present) {
        return {255U, true};
    }

    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        if (const auto alpha = battle_session_->rgba_fade_alpha()) {
            return {
                *alpha,
                battle_session_->phase() == battle::BattleSessionPhase::initial_present};
        }
    }
    return {};
}

bool LegacyGameRuntime::needs_immediate_frame(const std::uint32_t bios_tick) const noexcept {
    if (battle_transition_phase_ != BattleTransitionPhase::none) {
        return false;
    }
    return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
        battle_session_->needs_immediate_frame(bios_tick);
}

void LegacyGameRuntime::finish_presented_tick(const std::uint32_t bios_tick) {
    const bool world_motion_endpoint_presented =
        std::exchange(world_motion_endpoint_present_pending_, false) &&
        world_session_ != nullptr;
    if (world_motion_endpoint_presented) {
        periodic_counter_ = static_cast<std::int16_t>(
            (periodic_counter_ + 1) % 5);
        if (periodic_counter_ == 1) {
            world_session_->cycle_palette();
        }
    }

    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        name_editor_->finish_presented_frame();
    }
    if (pending_name_accept_) {
        if (scene_effect_kind_ != SceneEffectKind::none) {
            scene_effect_presented_ = true;
        }
        return;
    }
    if (pending_io_ != PendingIo::none) {
        pending_io_wait_presented_ = true;
        return;
    }
    if (load_transition_phase_ != LoadTransitionPhase::none ||
        title_startup_phase_ != TitleStartupPhase::none ||
        pending_title_result_.has_value()) {
        if (scene_effect_kind_ != SceneEffectKind::none) {
            scene_effect_presented_ = true;
        }
        return;
    }
    if (battle_transition_phase_ != BattleTransitionPhase::none) {
        if (scene_effect_kind_ != SceneEffectKind::none) {
            scene_effect_presented_ = true;
        }
        return;
    }
    if (view_ == LegacyGameView::battle && battle_session_ != nullptr) {
        const auto start_music =
            battle_session_->phase() == battle::BattleSessionPhase::initial_present &&
            battle_session_->frame_rendered();
        if (start_music) {
            scene_audio_commands_.push_back(scene::SceneAudioCommand{
                scene::SceneAudioCommand::Kind::transition_music,
                battle_session_->data().music_id()});
        }
        battle_session_->finish_presented_tick(bios_tick);
        return;
    }
    if (view_ == LegacyGameView::game_menu &&
        pending_menu_item_dispatch_.has_value()) {
        const auto result = *pending_menu_item_dispatch_;
        pending_menu_item_dispatch_.reset();
        handle_game_menu_result(result);
        game_menu_item_stage_presented_ = false;
        return;
    }
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        if (scene_session_->loop_present_pending() &&
            scene_effect_kind_ == SceneEffectKind::present &&
            scene_effect_wait_ticks_ == 1U && scene_effect_presented_) {
            // sub_28E40 resumes after present in the same iteration; the host
            // waits once at the loop tail, not once more merely to acknowledge it.
            static_cast<void>(advance_scene_effect());
            return;
        }
        const auto pending_kind = scene_session_->pending().kind;
        if (pending_kind == scene::SceneStepKind::question) {
            scene_question_presented_ = true;
        } else if (pending_kind == scene::SceneStepKind::death_menu) {
            scene_death_menu_presented_ = true;
        } else if (pending_kind == scene::SceneStepKind::shop) {
            scene_shop_presented_ = true;
        }
    }
    if (view_ == LegacyGameView::game_menu) {
        const auto screen = game_menu_.screen();
        if (screen == ui::GameMenuScreen::items) {
            game_menu_items_presented_ = true;
        }
        const auto item_stage =
            (screen == ui::GameMenuScreen::party_select &&
             game_menu_.pending_party_command() == ui::GameMenuCommand::items) ||
            screen == ui::GameMenuScreen::item_confirmation ||
            screen == ui::GameMenuScreen::item_effect ||
            (screen == ui::GameMenuScreen::notice &&
             pending_menu_item_slot_.has_value());
        if (item_stage) {
            auto* ranger = game_state_.ranger();
            if (screen == ui::GameMenuScreen::item_effect && ranger != nullptr &&
                pending_menu_item_slot_.has_value() &&
                pending_menu_item_effect_.has_value() &&
                !pending_menu_item_effect_->item_consumed &&
                battle::consume_inventory_item_slot(
                    *ranger, *pending_menu_item_slot_)) {
                pending_menu_item_effect_->item_consumed = true;
                update_menu_counts();
            }
            game_menu_item_stage_presented_ = true;
        }
    }
    if (view_ != LegacyGameView::world || world_session_ == nullptr) {
        return;
    }
    if (leave_protagonist_notice_pending_) {
        if (scene_effect_kind_ != SceneEffectKind::none) {
            scene_effect_presented_ = true;
        }
        return;
    }
    if (world_menu_event_phase_ != WorldMenuEventPhase::none) {
        if (world_menu_event_phase_ == WorldMenuEventPhase::running &&
            world_menu_event_session_ != nullptr &&
            world_menu_event_session_->pending().kind == scene::SceneStepKind::question) {
            scene_question_presented_ = true;
        }
        if (scene_effect_kind_ != SceneEffectKind::none) {
            scene_effect_presented_ = true;
        }
        return;
    }
    if (world_scene_transition_pending_ || world_scene_return_pending_) {
        if (world_scene_transition_pending_ && !world_scene_transition_presented_) {
            world_scene_transition_presented_ = true;
            begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
        } else if (world_scene_return_pending_ && !world_scene_return_presented_) {
            world_scene_return_presented_ = true;
            begin_scene_effect(SceneEffectKind::fade_from_black, 1U);
        }
        return;
    }
    if (!world_motion_endpoint_presented) {
        periodic_counter_ = static_cast<std::int16_t>(
            (periodic_counter_ + 1) % 5);
        if (periodic_counter_ == 1) {
            world_session_->cycle_palette();
        }
    }
    if (pending_world_exit_) {
        pending_world_exit_ = false;
        set_view(LegacyGameView::exited, "world system exit after final present");
    }
}

void LegacyGameRuntime::set_world_minimap_pan_keys(
    const bool left, const bool up, const bool down, const bool right) noexcept {
    world_minimap_pan_x_ = (right ? 1 : 0) - (left ? 1 : 0);
    world_minimap_pan_y_ = (down ? 1 : 0) - (up ? 1 : 0);
    if ((world_minimap_pan_x_ != 0 || world_minimap_pan_y_ != 0) &&
        !world_minimap_notice_.empty()) {
        clear_world_minimap_notice();
    }
}

void LegacyGameRuntime::update_world_minimap_zoom(
    const bool zoom_out_held,
    const bool zoom_in_held,
    const std::chrono::steady_clock::time_point now) noexcept {
    constexpr double kZoomHoldDelaySeconds = 0.25;
    const int direction = (zoom_in_held ? 1 : 0) - (zoom_out_held ? 1 : 0);
    if (!world_minimap_open_ || world_minimap_ == nullptr || direction == 0) {
        world_minimap_zoom_direction_ = 0;
        world_minimap_zoom_held_seconds_ = 0.0;
        world_minimap_zoom_time_ = now;
        return;
    }
    if (!world_minimap_notice_.empty()) {
        clear_world_minimap_notice();
    }
    if (direction != world_minimap_zoom_direction_) {
        world_minimap_zoom_direction_ = direction;
        world_minimap_zoom_held_seconds_ = 0.0;
        world_minimap_zoom_time_ = now;
        if (direction > 0) {
            world_minimap_->zoom_in();
        } else {
            world_minimap_->zoom_out();
        }
        world_minimap_refresh_frames_ = 2;
        return;
    }
    const double dt = std::clamp(
        std::chrono::duration<double>(now - world_minimap_zoom_time_).count(),
        0.0,
        0.1);
    world_minimap_zoom_time_ = now;
    const double prev_active = std::max(0.0, world_minimap_zoom_held_seconds_ - kZoomHoldDelaySeconds);
    world_minimap_zoom_held_seconds_ += dt;
    const double curr_active = std::max(0.0, world_minimap_zoom_held_seconds_ - kZoomHoldDelaySeconds);
    const double active_dt = curr_active - prev_active;
    if (active_dt > 0.0) {
        world_minimap_->zoom_continuous(static_cast<double>(direction), active_dt);
        world_minimap_refresh_frames_ = 2;
    }
}

double LegacyGameRuntime::world_minimap_zoom() const noexcept {
    return world_minimap_ != nullptr ? world_minimap_->zoom() : 0.0;
}

bool LegacyGameRuntime::handle_world_input(
    const bool left,
    const bool up,
    const bool down,
    const bool right,
    const bool menu_requested) {
    if (world_minimap_open_) {
        // 平移方向由set_world_minimap_pan_keys设定，渲染按实际时间推进；只消耗Esc。
        if (menu_requested) {
            static_cast<void>(handle_world_minimap_key(input::legacy_key::escape, false));
        }
        return menu_requested;
    }
    if (!world_or_scene_input_active()) {
        return false;
    }
    std::optional<world::WorldDirection> direction;
    if (left) {
        direction = world::WorldDirection::left;
    } else if (up) {
        direction = world::WorldDirection::up;
    } else if (down) {
        direction = world::WorldDirection::down;
    } else if (right) {
        direction = world::WorldDirection::right;
    }
    if (!direction.has_value()) {
        if (menu_requested && view_ == LegacyGameView::world) {
            if (authoritative_motion_.active()) {
                deferred_motion_command_ = DeferredMotionCommand::world_menu;
                queued_motion_direction_.reset();
            } else {
                open_world_menu();
            }
            return true;
        }
        return false;
    }
    if (authoritative_motion_.active()) {
        queued_motion_direction_ = *direction;
        return true;
    }
    if (motion_tick_completed_ && view_ == LegacyGameView::scene) {
        if (deferred_motion_command_ == DeferredMotionCommand::none) {
            queued_motion_direction_ = *direction;
        }
        return true;
    }
    if (motion_tick_completed_ &&
        deferred_motion_command_ != DeferredMotionCommand::none) {
        return true;
    }
    queued_motion_direction_.reset();

    world_step_processed_ = true;
    if (view_ == LegacyGameView::scene) {
        if (scene_session_->pending().kind == scene::SceneStepKind::stay) {
            scene_direction_input_ = static_cast<scene::SceneDirection>(
                static_cast<std::int16_t>(*direction));
            scene_interact_requested_ = false;
            scene_ui_requested_ = false;
            scene_idle_skip_requested_ = false;
            return true;
        }
        scene_direction_input_.reset();
        return false;
    }
    if (movement_step_duration_ > std::chrono::nanoseconds::zero()) {
        return start_world_motion(*direction);
    }

    const auto result = world_session_->move(*direction);
    handle_world_step_result(*direction, result);
    return true;
}

bool LegacyGameRuntime::scene_loop_uses_key_states() const noexcept {
    return view_ == LegacyGameView::scene && scene_session_ != nullptr &&
        scene_session_->pending().kind == scene::SceneStepKind::stay;
}

void LegacyGameRuntime::set_scene_input_states(
    const bool interact_down,
    const bool main_ui_edge,
    const bool weather_disable_edge) noexcept {
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    if (world_minimap_open_) {
        return;
    }
    if (view_ == LegacyGameView::scene &&
        ((authoritative_motion_.active() &&
          motion_domain_ == NativeMotionDomain::scene) ||
         motion_tick_completed_)) {
        if (interact_down) {
            deferred_motion_command_ = DeferredMotionCommand::scene_interact;
        } else if (main_ui_edge) {
            deferred_motion_command_ = DeferredMotionCommand::scene_ui;
        } else if (weather_disable_edge) {
            deferred_motion_command_ =
                DeferredMotionCommand::scene_weather_disable;
        }
        if (deferred_motion_command_ != DeferredMotionCommand::none) {
            queued_motion_direction_.reset();
        }
        return;
    }
    if (!scene_loop_uses_key_states() || scene_direction_input_.has_value()) {
        return;
    }
    if (interact_down) {
        scene_interact_requested_ = true;
    } else if (main_ui_edge) {
        scene_ui_requested_ = true;
    } else if (weather_disable_edge) {
        scene_idle_skip_requested_ = true;
    }
}

scene::SceneInputReset LegacyGameRuntime::take_scene_input_reset_request() noexcept {
    const auto result = scene_input_reset_request_;
    scene_input_reset_request_ = scene::SceneInputReset::none;
    return result;
}

bool LegacyGameRuntime::handle_text_input(const std::u8string_view utf8_text) {
    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        return name_editor_->handle_text_input(utf8_text);
    }
    return false;
}

void LegacyGameRuntime::handle_text_editing(
    const std::u8string_view composition) noexcept {
    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        name_editor_->handle_text_editing(composition);
    }
}

void LegacyGameRuntime::set_name_input_method(
    const input::NameInputMethod input_method) noexcept {
    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        name_editor_->set_input_method(input_method);
        if (name_editor_->input_method() != input::NameInputMethod::modern &&
            (name_text_input_requested_ || name_text_input_reopen_pending_ ||
             name_text_input_awaiting_show_)) {
            name_text_input_hide_pending_ = name_text_input_requested_;
            name_text_input_requested_ = false;
            name_text_input_reopen_pending_ = false;
            name_text_input_awaiting_show_ = false;
        }
    }
}

void LegacyGameRuntime::toggle_name_input_method() noexcept {
    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        name_editor_->toggle_input_method();
        if (name_editor_->input_method() != input::NameInputMethod::modern &&
            (name_text_input_requested_ || name_text_input_reopen_pending_ ||
             name_text_input_awaiting_show_)) {
            name_text_input_hide_pending_ = name_text_input_requested_;
            name_text_input_requested_ = false;
            name_text_input_reopen_pending_ = false;
            name_text_input_awaiting_show_ = false;
        }
    }
}

input::NameInputMethod LegacyGameRuntime::name_input_method() const noexcept {
    if (name_editor_.has_value()) {
        return name_editor_->input_method();
    }
    return default_name_input_method_;
}

bool LegacyGameRuntime::wants_text_input() const noexcept {
    return view_ == LegacyGameView::name_entry && name_editor_.has_value() &&
        name_editor_->input_method() == input::NameInputMethod::modern &&
        !name_editor_->accepted() &&
        name_text_input_requested_;
}

bool LegacyGameRuntime::name_entry_active() const noexcept {
    return view_ == LegacyGameView::name_entry && name_editor_.has_value() &&
        name_editor_->valid() && !name_editor_->accepted() &&
        !translated_key_input_blocked();
}

bool LegacyGameRuntime::name_entry_modern_active() const noexcept {
    return name_entry_active() &&
        name_editor_->input_method() == input::NameInputMethod::modern;
}

bool LegacyGameRuntime::name_entry_empty() const noexcept {
    return !name_editor_.has_value() || name_editor_->name().empty();
}

std::u8string LegacyGameRuntime::name_utf8() const {
    if (!name_editor_.has_value() || name_editor_->name().empty()) {
        return {};
    }
    const auto decoded = text::decode_big5(text::Big5TextView{name_editor_->name()});
    return decoded.has_value() ? *decoded : std::u8string{};
}

bool LegacyGameRuntime::name_entry_has_composition() const noexcept {
    return view_ == LegacyGameView::name_entry && name_editor_.has_value() &&
        name_editor_->has_modern_composition();
}

bool LegacyGameRuntime::name_entry_contains_unfinished_zhuyin() const noexcept {
    return view_ == LegacyGameView::name_entry && name_editor_.has_value() &&
        name_editor_->contains_unfinished_zhuyin();
}

NameEntryBResult LegacyGameRuntime::handle_gamepad_name_entry_b() {
    if (!name_entry_active()) {
        return NameEntryBResult::noop;
    }
    switch (name_editor_->handle_gamepad_backspace()) {
    case ui::GamepadBackspaceResult::cancelled_legacy_composition:
        return NameEntryBResult::cancelled_legacy_composition;
    case ui::GamepadBackspaceResult::erased_character:
        return NameEntryBResult::erased_character;
    case ui::GamepadBackspaceResult::empty:
        if (wants_text_input()) {
            return dismiss_name_text_input()
                ? NameEntryBResult::dismissed_keyboard
                : NameEntryBResult::noop;
        }
        return cancel_name_entry_to_title()
            ? NameEntryBResult::returned_to_title
            : NameEntryBResult::noop;
    case ui::GamepadBackspaceResult::noop:
        return NameEntryBResult::noop;
    }
    return NameEntryBResult::noop;
}

bool LegacyGameRuntime::name_text_input_hidden() const noexcept {
    return name_entry_modern_active() && !name_text_input_requested_;
}

bool LegacyGameRuntime::request_name_text_input() noexcept {
    if (!name_entry_modern_active()) {
        return false;
    }
    name_text_input_requested_ = true;
    name_text_input_reopen_pending_ = true;
    name_text_input_awaiting_show_ = true;
    name_text_input_hide_pending_ = false;
    return true;
}

bool LegacyGameRuntime::dismiss_name_text_input() noexcept {
    if (!name_entry_modern_active()) {
        return false;
    }
    name_text_input_requested_ = false;
    name_text_input_reopen_pending_ = false;
    name_text_input_awaiting_show_ = false;
    name_text_input_hide_pending_ = true;
    name_editor_->handle_text_editing(u8"");
    return true;
}

bool LegacyGameRuntime::confirm_name_entry() {
    if (!name_entry_modern_active() || name_entry_empty() ||
        name_entry_contains_unfinished_zhuyin()) {
        return false;
    }
    // Clear any stale modern composition flag so handle_key(enter) accepts the on-screen name.
    name_editor_->handle_text_editing(u8"");
    static_cast<void>(handle_key(input::legacy_key::enter, false, false));
    if (pending_name_accept_) {
        name_text_input_requested_ = false;
        name_text_input_reopen_pending_ = false;
        name_text_input_awaiting_show_ = false;
        name_text_input_hide_pending_ = true;
    }
    return pending_name_accept_;
}

void LegacyGameRuntime::notify_name_text_input_shown() noexcept {
    // Never flip name_text_input_requested_ back to true from a late/duplicate
    // OS SHOWN event; only explicit user action may request opening the IME.
    if (name_text_input_requested_) {
        name_text_input_awaiting_show_ = false;
    }
}

void LegacyGameRuntime::notify_name_text_input_hidden(
    const bool explicit_user_dismiss) noexcept {
    // Ignore stale SDL_EVENT_SCREEN_KEYBOARD_HIDDEN emitted while a reopen is in flight.
    if (!explicit_user_dismiss && name_text_input_awaiting_show_) {
        return;
    }
    name_text_input_requested_ = false;
    name_text_input_reopen_pending_ = false;
    name_text_input_awaiting_show_ = false;
    name_text_input_hide_pending_ = false;
    if (view_ == LegacyGameView::name_entry && name_editor_.has_value()) {
        name_editor_->handle_text_editing(u8"");
    }
}

bool LegacyGameRuntime::take_name_text_input_reopen_request() noexcept {
    const bool requested = name_text_input_reopen_pending_;
    name_text_input_reopen_pending_ = false;
    return requested;
}

bool LegacyGameRuntime::take_name_text_input_hide_request() noexcept {
    const bool requested = name_text_input_hide_pending_;
    name_text_input_hide_pending_ = false;
    return requested;
}

bool LegacyGameRuntime::cancel_name_entry_to_title() {
    if (view_ != LegacyGameView::name_entry || translated_key_input_blocked()) {
        return false;
    }
    const bool should_hide_keyboard = name_text_input_requested_;
    return_to_title();
    if (should_hide_keyboard) {
        name_text_input_hide_pending_ = true;
    }
    return true;
}

bool LegacyGameRuntime::return_to_name_entry_from_attributes() noexcept {
    if (!awaiting_new_game_attributes() || !name_editor_.has_value()) {
        return false;
    }
    attribute_controller_.reset();
    name_editor_->resume_editing();
    name_text_input_requested_ = false;
    name_text_input_reopen_pending_ = false;
    name_text_input_awaiting_show_ = false;
    name_text_input_hide_pending_ = false;
    set_view(LegacyGameView::name_entry, "return to name entry from attributes");
    return true;
}

std::size_t LegacyGameRuntime::name_input_cursor_bytes() const noexcept {
    return name_editor_.has_value() ? name_editor_->name().size() : 0U;
}

LegacyKeyStateReset LegacyGameRuntime::handle_key(
    const std::uint8_t translated_key,
    const bool control_down,
    const bool shift_down,
    const std::optional<std::uint32_t> bios_tick,
    const bool is_repeat) {
    if (translated_key == 0U || translated_key_input_blocked()) {
        return LegacyKeyStateReset::none;
    }
    diagnostics::log_debug(
        "runtime key translated=" + std::to_string(translated_key) +
        " control=" + (control_down ? std::string{"true"} : std::string{"false"}) +
        " shift=" + (shift_down ? std::string{"true"} : std::string{"false"}) +
        " view=" + std::string{view_name(view_)});
    if (view_ == LegacyGameView::error) {
        visible_error_.clear();
        set_view(error_return_view_, "dismiss error");
        return LegacyKeyStateReset::none;
    }
    if (world_minimap_open_) {
        return handle_world_minimap_key(translated_key, is_repeat);
    }

    auto key_state_reset = LegacyKeyStateReset::none;
    switch (view_) {
    case LegacyGameView::title: {
        key_state_reset = menu_key_state_reset(translated_key);
        const auto previous_screen = title_menu_.screen();
        const auto previous_page = ui::save_list_page(title_menu_.slot_selection());
        const bool ignore_empty_delete =
            previous_screen == ui::TitleScreen::load_slots &&
            translated_key == input::legacy_key::delete_save &&
            (title_menu_.autosave_selected()
                 ? !autosave_deletable()
                 : !save_slot_deletable(save_list_entries_, title_menu_.slot_selection()));
        const bool ignore_empty_autosave_load =
            previous_screen == ui::TitleScreen::load_slots &&
            title_menu_.autosave_selected() &&
            autosave_entry_.state == ui::SaveListEntryState::empty &&
            (translated_key == input::legacy_key::enter ||
             translated_key == input::legacy_key::space ||
             translated_key == input::legacy_key::keypad_insert);
        const auto result = (ignore_empty_delete || ignore_empty_autosave_load)
            ? ui::TitleResult{}
            : title_menu_.handle_key(translated_key);
        if (title_menu_.screen() == ui::TitleScreen::load_slots &&
            previous_screen != ui::TitleScreen::load_slots &&
            previous_screen != ui::TitleScreen::delete_confirmation) {
            refresh_autosave_entry();
            title_menu_.set_load_list_selection(
                initial_save_slot_selection(), should_focus_autosave_on_open());
        }
        if (title_menu_.screen() == ui::TitleScreen::load_slots &&
            (previous_screen != ui::TitleScreen::load_slots ||
             previous_page != ui::save_list_page(title_menu_.slot_selection()))) {
            refresh_save_list(ui::save_list_page(title_menu_.slot_selection()));
        }
        const auto screen = title_menu_.screen();
        if ((screen == ui::TitleScreen::inheritance_slots || screen == ui::TitleScreen::completion_save_slots) &&
            (screen != previous_screen || previous_page != ui::save_list_page(title_menu_.slot_selection()))) {
            refresh_completion_list(ui::save_list_page(title_menu_.slot_selection()));
        }
        handle_title_result(result);
        break;
    }
    case LegacyGameView::name_entry:
        if (name_editor_.has_value() &&
            name_editor_->handle_key(translated_key, control_down, shift_down) ==
                ui::NameEditStatus::completed) {
            auto* ranger = game_state_.ranger();
            if (ranger == nullptr || !model::set_protagonist_name(*ranger, name_editor_->name())) {
                show_error("Unable to store protagonist name", LegacyGameView::title);
                break;
            }
            pending_name_accept_ = true;
            if (name_text_input_requested_) {
                name_text_input_requested_ = false;
                name_text_input_reopen_pending_ = false;
                name_text_input_awaiting_show_ = false;
                name_text_input_hide_pending_ = true;
            }
            // sub_27A26 passes 30 to sub_3DB83, which waits 30 / 40 + 1 ticks.
            begin_scene_effect(
                SceneEffectKind::present,
                static_cast<std::uint16_t>(timing::legacy_delay_tick_count(30)));
        }
        break;
    case LegacyGameView::attributes:
        if (attribute_controller_ != nullptr &&
            attribute_controller_->handle_key(translated_key) ==
                ui::AttributeRollStatus::accepted) {
            pending_new_game_wait_present_ = true;
            begin_scene_effect(SceneEffectKind::present, 1U);
        }
        break;
    case LegacyGameView::world:
        if (world_menu_event_phase_ == WorldMenuEventPhase::running &&
            world_menu_event_session_ != nullptr) {
            const auto pending_kind = world_menu_event_session_->pending().kind;
            if (pending_kind == scene::SceneStepKind::dialogue) {
                if (dialogue_advance_key(translated_key)) {
                    handle_world_menu_event_result(
                        world_menu_event_session_->resume(scene::SceneResponse::acknowledge));
                }
            } else if (pending_kind == scene::SceneStepKind::notice ||
                pending_kind == scene::SceneStepKind::wait_key) {
                handle_world_menu_event_result(
                    world_menu_event_session_->resume(scene::SceneResponse::acknowledge));
            } else if (pending_kind == scene::SceneStepKind::question &&
                       scene_question_presented_ && is_yes_no_key(translated_key)) {
                scene_question_presented_ = false;
                handle_world_menu_event_result(world_menu_event_session_->resume(
                    translated_key == input::legacy_key::yes
                        ? scene::SceneResponse::yes
                        : scene::SceneResponse::no));
            }
        } else if (translated_key == input::legacy_key::escape) {
            world_session_->prepare_game_menu_frame();
            update_menu_counts();
            game_menu_.set_context(ui::GameMenuContext::world);
            game_menu_.show_main();
            menu_return_view_ = LegacyGameView::world;
            set_view(LegacyGameView::game_menu, "open world menu");
        }
        break;
    case LegacyGameView::scene: {
        if (scene_session_ == nullptr) {
            break;
        }
        const auto pending_kind = scene_session_->pending().kind;
        if (pending_kind == scene::SceneStepKind::question &&
            scene_question_presented_) {
            if (!is_yes_no_key(translated_key)) {
                break;
            }
            scene_question_presented_ = false;
            handle_scene_result(scene_session_->resume(
                translated_key == input::legacy_key::yes
                    ? scene::SceneResponse::yes
                    : scene::SceneResponse::no));
        } else if (pending_kind == scene::SceneStepKind::shop &&
                   scene_shop_presented_) {
            scene_shop_presented_ = false;
            key_state_reset = menu_key_state_reset(translated_key);
            handle_scene_result(scene_session_->resume(
                scene::SceneResponse::acknowledge,
                static_cast<int>(translated_key)));
        } else if (pending_kind == scene::SceneStepKind::load_menu) {
            handle_scene_result(scene_session_->resume(
                scene::SceneResponse::acknowledge, static_cast<int>(translated_key)));
        } else if (pending_kind == scene::SceneStepKind::death_menu &&
                   death_menu_accepts_input() && scene_death_menu_presented_) {
            scene_death_menu_presented_ = false;
            key_state_reset = menu_key_state_reset(translated_key);
            const auto previous_screen = death_menu_.screen();
            const auto previous_page =
                ui::save_list_page(death_menu_.slot_selection());
            const bool ignore_empty_delete =
                previous_screen == ui::DeathMenuScreen::load_slots &&
                translated_key == input::legacy_key::delete_save &&
                (death_menu_.autosave_selected()
                     ? !autosave_deletable()
                     : !save_slot_deletable(
                           save_list_entries_, death_menu_.slot_selection()));
            const bool ignore_empty_autosave_load =
                previous_screen == ui::DeathMenuScreen::load_slots &&
                death_menu_.autosave_selected() &&
                autosave_entry_.state == ui::SaveListEntryState::empty &&
                (translated_key == input::legacy_key::enter ||
                 translated_key == input::legacy_key::space ||
                 translated_key == input::legacy_key::keypad_insert);
            const auto result = (ignore_empty_delete || ignore_empty_autosave_load)
                ? ui::DeathMenuResult{}
                : death_menu_.handle_key(translated_key);
            if (death_menu_.screen() == ui::DeathMenuScreen::load_slots &&
                previous_screen == ui::DeathMenuScreen::main) {
                refresh_autosave_entry();
                death_menu_.set_load_list_selection(
                    initial_save_slot_selection(), should_focus_autosave_on_open());
            }
            if (death_menu_.screen() == ui::DeathMenuScreen::load_slots &&
                (previous_screen != ui::DeathMenuScreen::load_slots ||
                 previous_page !=
                     ui::save_list_page(death_menu_.slot_selection()))) {
                refresh_save_list(
                    ui::save_list_page(death_menu_.slot_selection()));
            }
            handle_death_menu_result(result);
        } else if (pending_kind == scene::SceneStepKind::dialogue) {
            if (dialogue_advance_key(translated_key)) {
                handle_scene_result(
                    scene_session_->resume(scene::SceneResponse::acknowledge));
            }
        } else if (pending_kind == scene::SceneStepKind::notice ||
                   pending_kind == scene::SceneStepKind::scene_title ||
                   pending_kind == scene::SceneStepKind::wait_key) {
            handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
        }
        break;
    }
    case LegacyGameView::battle:
        if (battle_session_ != nullptr) {
            if (battle_session_->phase() ==
                battle::BattleSessionPhase::player_status_selection) {
                key_state_reset = menu_key_state_reset(translated_key);
            }
            static_cast<void>(battle_session_->handle_key(translated_key, bios_tick));
            begin_battle_transition_if_ready();
            finish_battle_if_ready();
        }
        break;
    case LegacyGameView::game_menu: {
        if (pending_menu_item_dispatch_.has_value()) {
            break;
        }
        const auto screen = game_menu_.screen();
        const auto item_stage =
            (screen == ui::GameMenuScreen::party_select &&
             game_menu_.pending_party_command() == ui::GameMenuCommand::items) ||
            screen == ui::GameMenuScreen::item_confirmation ||
            screen == ui::GameMenuScreen::item_effect ||
            (screen == ui::GameMenuScreen::notice &&
             pending_menu_item_slot_.has_value());
        if ((screen == ui::GameMenuScreen::items && !game_menu_items_presented_) ||
            (item_stage && !game_menu_item_stage_presented_)) {
            break;
        }
        if (screen == ui::GameMenuScreen::main) {
            key_state_reset = main_game_menu_key_state_reset(translated_key);
        } else if (screen == ui::GameMenuScreen::party_select ||
                   screen == ui::GameMenuScreen::system ||
                   screen == ui::GameMenuScreen::load_slots ||
                   screen == ui::GameMenuScreen::save_slots) {
            key_state_reset = menu_key_state_reset(translated_key);
        }
        if (screen == ui::GameMenuScreen::item_confirmation) {
            handle_menu_item_confirmation(translated_key);
        } else {
            const auto previous_page = ui::save_list_page(game_menu_.slot_selection());
            const bool save_list_screen = screen == ui::GameMenuScreen::load_slots ||
                screen == ui::GameMenuScreen::save_slots;
            const bool ignore_empty_delete = save_list_screen &&
                translated_key == input::legacy_key::delete_save &&
                ((screen == ui::GameMenuScreen::load_slots && game_menu_.autosave_selected())
                     ? !autosave_deletable()
                     : !save_slot_deletable(save_list_entries_, game_menu_.slot_selection()));
            const bool ignore_empty_autosave_load =
                screen == ui::GameMenuScreen::load_slots &&
                game_menu_.autosave_selected() &&
                autosave_entry_.state == ui::SaveListEntryState::empty &&
                (translated_key == input::legacy_key::enter ||
                 translated_key == input::legacy_key::space ||
                 translated_key == input::legacy_key::keypad_insert);
            const auto result = (ignore_empty_delete || ignore_empty_autosave_load)
                ? ui::GameMenuResult{}
                : game_menu_.handle_key(translated_key);
            const auto next_screen = game_menu_.screen();
            if (translated_key == input::legacy_key::escape ||
                result.command == ui::GameMenuCommand::resume) {
                diagnostics::log_info(
                    "game_menu::handle_key key=" +
                    std::to_string(translated_key) +
                    " screen_before=" + std::string{game_menu_screen_name(screen)} +
                    " screen_after=" + std::string{game_menu_screen_name(next_screen)} +
                    " command=" + std::string{game_menu_command_name(result.command)});
            }
            const auto next_is_save_list =
                next_screen == ui::GameMenuScreen::load_slots ||
                next_screen == ui::GameMenuScreen::save_slots;
            if (next_is_save_list && !save_list_screen &&
                screen != ui::GameMenuScreen::delete_confirmation) {
                if (next_screen == ui::GameMenuScreen::load_slots) {
                    refresh_autosave_entry();
                    game_menu_.set_load_list_selection(
                        initial_save_slot_selection(), should_focus_autosave_on_open());
                } else {
                    game_menu_.set_slot_selection(initial_save_slot_selection());
                }
            }
            if (next_is_save_list &&
                (screen != next_screen ||
                 previous_page != ui::save_list_page(game_menu_.slot_selection()))) {
                refresh_save_list(ui::save_list_page(game_menu_.slot_selection()));
            }
            auto defer_item_dispatch =
                screen == ui::GameMenuScreen::items &&
                translated_key == input::legacy_key::escape &&
                result.command != ui::GameMenuCommand::resume;
            if (screen == ui::GameMenuScreen::items &&
                result.command == ui::GameMenuCommand::items) {
                auto* ranger = game_state_.ranger();
                if (ranger != nullptr && result.index < model::kInventoryCount) {
                    const auto item_id = ranger->header.inventory_item(result.index).value;
                    if (item_id >= 0 &&
                        static_cast<std::size_t>(item_id) < ranger->items.size() &&
                        ranger->items[static_cast<std::size_t>(item_id)].word(
                            model::item_word::show_introduction) == 1) {
                        scene_event_item_id_ = item_id;
                        legacy_player_item_slot_ = static_cast<std::int16_t>(result.index);
                        if (scene_session_ != nullptr) {
                            scene_session_->set_event_item_id(item_id);
                        }
                        defer_item_dispatch = true;
                    }
                }
            }
            if (defer_item_dispatch) {
                pending_menu_item_dispatch_ = result;
                game_menu_item_stage_presented_ = false;
            } else {
                handle_game_menu_result(result);
            }
        }
        const auto next_screen = game_menu_.screen();
        if (screen != ui::GameMenuScreen::items &&
            next_screen == ui::GameMenuScreen::items) {
            game_menu_items_presented_ = false;
        }
        const auto next_item_stage =
            (next_screen == ui::GameMenuScreen::party_select &&
             game_menu_.pending_party_command() == ui::GameMenuCommand::items) ||
            next_screen == ui::GameMenuScreen::item_confirmation ||
            next_screen == ui::GameMenuScreen::item_effect ||
            (next_screen == ui::GameMenuScreen::notice &&
             pending_menu_item_slot_.has_value());
        if (next_item_stage &&
            (next_screen != screen ||
             (next_screen == ui::GameMenuScreen::party_select &&
              is_item_party_navigation_key(translated_key)))) {
            game_menu_item_stage_presented_ = false;
        }
        break;
    }
    case LegacyGameView::settings: {
        key_state_reset = menu_key_state_reset(translated_key);
        const auto command = settings_menu_.handle_key(translated_key);
        if (command == ui::SettingsMenuCommand::close) {
            close_settings_menu();
        } else if (command == ui::SettingsMenuCommand::display_resolution_changed) {
            request_display_resolution(GameResolution{
                settings_menu_.display_width(),
                settings_menu_.display_height()});
        } else if (command == ui::SettingsMenuCommand::changed) {
            if (yes_no_prompt_style_ != text::YesNoPromptStyle::keyboard) {
                set_gamepad_prompt_mode(true, settings_menu_.values().swap_ab);
            }
            if (!settings_configuration_path_.empty()) {
                std::string detail;
                if (!save_gamepad_configuration(
                        settings_configuration_path_,
                        settings_menu_.values(),
                        settings_menu_.locks(),
                        detail)) {
                    settings_menu_.set_save_error(true);
                    diagnostics::log_warning(
                        "unable to save gamepad settings: " + detail);
                } else {
                    settings_menu_.set_save_error(false);
                }
            }
        }
        break;
    }
    case LegacyGameView::cheat_menu: {
        key_state_reset = menu_key_state_reset(translated_key);
        const auto command = cheat_menu_.handle_key(translated_key, is_repeat);
        handle_cheat_menu_command(command);
        break;
    }
    case LegacyGameView::exit_confirm: {
        if (is_repeat) {
            break;
        }
        key_state_reset = menu_key_state_reset(translated_key);
        if (translated_key == input::legacy_key::left) {
            exit_confirm_selection_ = 0U;
        } else if (translated_key == input::legacy_key::right) {
            exit_confirm_selection_ = 1U;
        } else if (translated_key == input::legacy_key::up ||
                   translated_key == input::legacy_key::down) {
            exit_confirm_selection_ = exit_confirm_selection_ == 0U ? 1U : 0U;
        } else if (translated_key == input::legacy_key::enter ||
                   translated_key == input::legacy_key::space ||
                   translated_key == input::legacy_key::keypad_insert) {
            if (exit_confirm_selection_ == 0U) {
                if (exit_confirm_mode_ == ExitConfirmMode::autosave_failed) {
                    complete_confirmed_exit(pending_failed_exit_action_);
                } else {
                    execute_confirmed_exit(ConfirmedExitAction::exit_program);
                }
            } else {
                close_exit_confirm();
            }
        } else if (translated_key == input::legacy_key::escape) {
            close_exit_confirm();
        }
        break;
    }
    case LegacyGameView::error:
    case LegacyGameView::exited:
        break;
    }
    return key_state_reset;
}

bool LegacyGameRuntime::render() {
    if (!valid()) {
        return false;
    }
    const auto legacy_ui_coordinates =
        framebuffer_.use_legacy_ui_coordinates();
    if (title_startup_phase_ == TitleStartupPhase::fade_to_black) {
        if (scene_effect_kind_ != SceneEffectKind::fade_to_black ||
            scene_effect_frame_ >= render::kFadeToBlackFrameCount) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (title_startup_phase_ == TitleStartupPhase::black_menu_present) {
        if (!render_title_view()) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (title_startup_phase_ == TitleStartupPhase::fade_from_black) {
        if (scene_effect_kind_ != SceneEffectKind::fade_from_black ||
            scene_effect_frame_ >= render::kFadeFromBlackFrameCount ||
            (scene_effect_frame_ == 0U && !render_title_view())) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (load_transition_phase_ == LoadTransitionPhase::fade_to_black) {
        if (scene_effect_kind_ != SceneEffectKind::fade_to_black ||
            scene_effect_frame_ >= render::kFadeToBlackFrameCount) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (pending_new_game_wait_present_) {
        if (view_ != LegacyGameView::attributes ||
            scene_effect_kind_ != SceneEffectKind::present ||
            !title_renderer_->render_new_game_wait(framebuffer_)) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (pending_new_game_scene_start_) {
        if (view_ != LegacyGameView::attributes ||
            scene_effect_kind_ != SceneEffectKind::fade_to_black ||
            scene_effect_frame_ >= render::kFadeToBlackFrameCount ||
            (scene_effect_frame_ == 0U &&
             !title_renderer_->render_new_game_wait(framebuffer_))) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    if (battle_transition_phase_ != BattleTransitionPhase::none) {
        if (scene_effect_kind_ != SceneEffectKind::fade_to_black ||
            scene_effect_frame_ >= render::kFadeToBlackFrameCount) {
            return false;
        }
        scene_effect_presented_ = true;
        return true;
    }
    switch (view_) {
    case LegacyGameView::title:
        return render_title_view();
    case LegacyGameView::name_entry:
        return name_editor_.has_value() &&
               basic_renderer_.render_name_entry(
                   *title_renderer_,
                   *name_editor_,
                   framebuffer_,
                   name_text_input_hidden());
    case LegacyGameView::attributes: {
        const auto* ranger = game_state_.ranger();
        return ranger != nullptr && name_editor_.has_value() &&
               basic_renderer_.render_attributes(
                   ranger->roles[0], name_editor_->name(), framebuffer_);
    }
    case LegacyGameView::world: {
        const auto freeze_leave_frame =
            world_menu_event_phase_ == WorldMenuEventPhase::leave_post_fade_to_black;
        const auto world_effect_presented =
            (world_scene_transition_pending_ && world_scene_transition_presented_) ||
            (world_scene_return_pending_ && world_scene_return_presented_) ||
            world_menu_event_phase_ == WorldMenuEventPhase::fade_to_black ||
            world_menu_event_phase_ == WorldMenuEventPhase::fade_from_black ||
            world_menu_event_phase_ == WorldMenuEventPhase::leave_post_fade_to_black ||
            world_menu_event_phase_ == WorldMenuEventPhase::leave_post_fade_from_black ||
            load_transition_phase_ == LoadTransitionPhase::fade_from_black;
        const auto reuse_world_pixels =
            world_effect_presented &&
            (scene_effect_kind_ == SceneEffectKind::fade_to_black ||
             scene_effect_kind_ == SceneEffectKind::fade_from_black) &&
            scene_effect_frame_ != 0U;
        if (world_session_ == nullptr ||
            (!freeze_leave_frame && !reuse_world_pixels &&
             !world_session_->render(
                 framebuffer_, !weather_presentation_active()))) {
            return false;
        }
        if (!reuse_world_pixels &&
            world_menu_event_phase_ == WorldMenuEventPhase::running &&
            (world_menu_event_session_ == nullptr ||
             !world_menu_event_session_->render_overlay(framebuffer_))) {
            return false;
        }
        if (world_effect_presented ||
            load_transition_phase_ == LoadTransitionPhase::first_black_present ||
            load_transition_phase_ == LoadTransitionPhase::second_black_present) {
            scene_effect_presented_ = true;
        }
        const auto next_periodic_counter =
            static_cast<std::int16_t>((periodic_counter_ + 1) % 5);
        const auto palette_cycle_after_present =
            pending_io_ == PendingIo::none &&
            load_transition_phase_ == LoadTransitionPhase::none &&
            title_startup_phase_ == TitleStartupPhase::none &&
            battle_transition_phase_ == BattleTransitionPhase::none &&
            !pending_name_accept_ && !pending_title_result_.has_value() &&
            scene_effect_kind_ == SceneEffectKind::none &&
            !leave_protagonist_notice_pending_ &&
            world_menu_event_phase_ == WorldMenuEventPhase::none &&
            !world_scene_transition_pending_ && !world_scene_return_pending_ &&
            next_periodic_counter == 1;
        if (palette_cycle_after_present) {
            preview_legacy_palette_cycle(framebuffer_);
        }
        return true;
    }
    case LegacyGameView::scene: {
        if (scene_session_ == nullptr) {
            return false;
        }
        const bool render_scene =
            scene_effect_kind_ == SceneEffectKind::none ||
            scene_effect_kind_ == SceneEffectKind::present ||
            (scene_effect_kind_ == SceneEffectKind::fade_from_black &&
             scene_effect_frame_ == 0U);
        if (render_scene && !scene_session_->render(framebuffer_)) {
            return false;
        }
        if (render_scene && scene_death_menu_active_ &&
            !basic_renderer_.render_death_menu(death_menu_, framebuffer_)) {
            return false;
        }
        scene_effect_presented_ = scene_effect_kind_ != SceneEffectKind::none;
        return true;
    }
    case LegacyGameView::battle:
        if (battle_session_ == nullptr) {
            return false;
        }
        if (battle_session_->phase() == battle::BattleSessionPhase::party_selection &&
            (scene_session_ == nullptr || !scene_session_->render_map(framebuffer_))) {
            return false;
        }
        return battle_session_->render(
            framebuffer_, battle_session_->phase() == battle::BattleSessionPhase::party_selection);
    case LegacyGameView::game_menu: {
        const auto* ranger = game_state_.ranger();
        const auto base_rendered = menu_return_view_ == LegacyGameView::scene
                                       ? scene_session_ != nullptr && scene_session_->render(framebuffer_)
                                       : world_session_ != nullptr && world_session_->render(framebuffer_);
        if (ranger == nullptr || !base_rendered) {
            return false;
        }
        if (menu_return_view_ == LegacyGameView::world &&
            world_motion_endpoint_present_pending_ &&
            static_cast<std::int16_t>((periodic_counter_ + 1) % 5) == 1) {
            preview_legacy_palette_cycle(framebuffer_);
        }
        if (pending_menu_item_dispatch_.has_value()) {
            return true;
        }
        const auto exact_party_selection =
            game_menu_.screen() == ui::GameMenuScreen::party_select;
        const auto exact_party_notice =
            game_menu_.screen() == ui::GameMenuScreen::party_notice;
        if (game_menu_.screen() == ui::GameMenuScreen::status_panel ||
            game_menu_.screen() == ui::GameMenuScreen::items) {
            return true;
        }
        const auto exact_item_effect =
            game_menu_.screen() == ui::GameMenuScreen::item_effect;
        if (exact_party_selection || exact_party_notice || exact_item_effect) {
            const auto* snapshot = game_state_.snapshot();
            if (snapshot == nullptr) {
                return false;
            }
            const auto limits = model::calculate_playthrough_limits(
                snapshot->configuration, snapshot->playthrough);
            if (!limits.has_value()) {
                return false;
            }
            if (game_menu_status_renderer_ == nullptr) {
                game_menu_status_renderer_ =
                    std::make_unique<battle::BattleRenderer>(data_root_, 0);
            }
            if (!game_menu_status_renderer_->valid()) {
                return false;
            }
            const auto command = game_menu_.pending_party_command();
            if (exact_party_selection &&
                !basic_renderer_.render_game_menu_main(game_menu_, framebuffer_)) {
                return false;
            }
            if (exact_party_selection &&
                game_menu_.party_stage() == ui::GameMenuPartyStage::source) {
                const auto kind = command == ui::GameMenuCommand::medicine
                    ? battle::PartyAbilityKind::medicine
                    : battle::PartyAbilityKind::detoxification;
                if (!game_menu_status_renderer_->render_party_ability_selection(
                        *ranger,
                        game_menu_.party_options(),
                        game_menu_.party_selection(),
                        kind,
                        framebuffer_)) {
                    return false;
                }
            } else if (exact_party_selection) {
                const auto kind = command == ui::GameMenuCommand::medicine
                    ? battle::PartySelectionKind::medicine_target
                    : command == ui::GameMenuCommand::detoxification
                    ? battle::PartySelectionKind::detoxification_target
                    : command == ui::GameMenuCommand::leave_party
                    ? battle::PartySelectionKind::leave_party
                    : command == ui::GameMenuCommand::items &&
                              game_menu_.item_target_kind() ==
                                  ui::GameMenuItemTargetKind::equipment
                    ? battle::PartySelectionKind::equipment_target
                    : command == ui::GameMenuCommand::items &&
                              game_menu_.item_target_kind() ==
                                  ui::GameMenuItemTargetKind::practice
                    ? battle::PartySelectionKind::practice_target
                    : command == ui::GameMenuCommand::items
                    ? battle::PartySelectionKind::item_target
                    : battle::PartySelectionKind::status;
                if (!game_menu_status_renderer_->render_character_selection(
                        *ranger,
                        game_menu_.party_selection(),
                        kind,
                        framebuffer_,
                        *limits,
                        command == ui::GameMenuCommand::items
                            ? pending_menu_item_id_
                            : std::nullopt)) {
                    return false;
                }
            } else if (exact_party_notice) {
                const auto amount = game_menu_.party_action_amount();
                const auto kind = command == ui::GameMenuCommand::medicine
                    ? battle::PartyAbilityKind::medicine
                    : battle::PartyAbilityKind::detoxification;
                if ((!amount.has_value() &&
                     !basic_renderer_.render_game_menu_main(game_menu_, framebuffer_)) ||
                    !game_menu_status_renderer_->render_party_action_notice(
                        kind, amount, game_menu_.party_action_hurt_amount(), framebuffer_)) {
                    return false;
                }
            } else if (exact_item_effect) {
                if (!pending_menu_item_slot_.has_value() ||
                    !pending_menu_item_effect_.has_value()) {
                    return false;
                }
                if (!pending_menu_item_id_.has_value() ||
                    !game_menu_status_renderer_->render_item_effect(
                        *ranger,
                        *pending_menu_item_id_,
                        *pending_menu_item_effect_,
                        framebuffer_)) {
                    return false;
                }
            }
        } else {
            const auto menu_screen = game_menu_.screen();
            const bool save_list = menu_screen == ui::GameMenuScreen::load_slots ||
                menu_screen == ui::GameMenuScreen::save_slots ||
                menu_screen == ui::GameMenuScreen::delete_confirmation;
            if (save_list) {
                return true;
            }
            if (!basic_renderer_.render_game_menu(
                    game_menu_, *ranger, framebuffer_)) {
                return false;
            }
        }
        return true;
    }
    case LegacyGameView::settings:
        if (settings_return_view_ == LegacyGameView::title) {
            return render_title_view();
        }
        if (settings_return_view_ == LegacyGameView::scene) {
            return scene_session_ != nullptr && scene_session_->render(framebuffer_);
        }
        return world_session_ != nullptr && world_session_->render(framebuffer_);
    case LegacyGameView::cheat_menu:
        if (cheat_return_view_ == LegacyGameView::scene) {
            return scene_session_ != nullptr && scene_session_->render(framebuffer_);
        }
        return world_session_ != nullptr && world_session_->render(framebuffer_);
    case LegacyGameView::exit_confirm:
        if (exit_confirm_return_view_ == LegacyGameView::title) {
            return render_title_view();
        }
        if (exit_confirm_return_view_ == LegacyGameView::scene) {
            return scene_session_ != nullptr && scene_session_->render(framebuffer_);
        }
        return world_session_ != nullptr && world_session_->render(framebuffer_);
    case LegacyGameView::error: {
        bool base_rendered = false;
        if (error_return_view_ == LegacyGameView::title) {
            base_rendered = render_title_view();
        } else if ((error_return_view_ == LegacyGameView::scene ||
                    (error_return_view_ == LegacyGameView::game_menu &&
                     menu_return_view_ == LegacyGameView::scene)) &&
                   scene_session_ != nullptr) {
            base_rendered = scene_session_->render(framebuffer_) &&
                (!scene_death_menu_active_ ||
                 basic_renderer_.render_death_menu(death_menu_, framebuffer_));
        } else if (world_session_ != nullptr) {
            base_rendered = world_session_->render(framebuffer_);
        }
        return base_rendered && basic_renderer_.render_error(visible_error_, framebuffer_);
    }
    case LegacyGameView::exited:
        return true;
    }
    return false;
}

void LegacyGameRuntime::show_world_minimap_notice(const std::u8string_view message) {
    world_minimap_notice_.assign(message);
    world_minimap_notice_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds{2000};
    world_minimap_refresh_frames_ = 2;
}

void LegacyGameRuntime::clear_world_minimap_notice() noexcept {
    if (world_minimap_notice_.empty() && world_minimap_notice_until_ == std::chrono::steady_clock::time_point{}) {
        return;
    }
    world_minimap_notice_.clear();
    world_minimap_notice_until_ = {};
    world_minimap_refresh_frames_ = 2;
}

bool LegacyGameRuntime::can_scene_teleport_now() const noexcept {
    if (view_ != LegacyGameView::scene || scene_session_ == nullptr || world_map_ == nullptr ||
        game_state_.ranger() == nullptr) {
        return false;
    }
    if (translated_key_input_blocked() || pending_io_ != PendingIo::none ||
        awaiting_yes_no() || scene_death_menu_active_ || world_menu_item_event_active_ ||
        scene_motion_scripted_ || scene_motion_camera_pan_ || scene_motion_endpoint_waiting_ ||
        authoritative_motion_.active() || motion_tick_completed_ ||
        queued_motion_direction_.has_value() || scene_direction_input_.has_value() ||
        deferred_motion_command_ != DeferredMotionCommand::none ||
        scene_effect_kind_ != SceneEffectKind::none ||
        world_menu_event_phase_ != WorldMenuEventPhase::none ||
        scene_leave_event_phase_ != SceneLeaveEventPhase::none ||
        pending_scene_teleport_.has_value() || !world_or_scene_input_active()) {
        return false;
    }
    return scene_session_->can_begin_teleport_exit();
}

void LegacyGameRuntime::confirm_scene_teleport() {
    if (!world_minimap_teleport_confirm_.has_value()) {
        return;
    }
    const auto confirm = *world_minimap_teleport_confirm_;
    const auto* ranger = game_state_.ranger();
    if (!can_scene_teleport_now() || ranger == nullptr) {
        world_minimap_teleport_confirm_.reset();
        world_minimap_refresh_frames_ = 2;
        return;
    }
    if (!world::WorldSession::find_teleport_target_near(
            *world_map_, *ranger, confirm.entrance_x, confirm.entrance_y).has_value()) {
        world_minimap_teleport_confirm_.reset();
        show_world_minimap_notice(text::game_strings::kWorldMinimapTeleportNoLanding);
        return;
    }
    pending_scene_teleport_ = PendingSceneTeleport{confirm.entrance_x, confirm.entrance_y};
    world_minimap_teleport_confirm_.reset();
    clear_world_minimap_notice();
    world_minimap_open_ = false;
    world_minimap_pan_x_ = 0;
    world_minimap_pan_y_ = 0;
    world_minimap_velocity_x_ = 0.0;
    world_minimap_velocity_y_ = 0.0;
    world_minimap_zoom_direction_ = 0;
    world_minimap_zoom_held_seconds_ = 0.0;
    world_minimap_refresh_frames_ = 2;
    queued_motion_direction_.reset();
    deferred_motion_command_ = DeferredMotionCommand::none;
    scene_direction_input_.reset();
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    scene_input_reset_request_ = scene::SceneInputReset::confirmation_group;
    clear_scene_exit_key_states_requested_ = true;
    clear_cheat_close_movement_states_requested_ = true;
    diagnostics::log_info(
        "world minimap scene teleport confirmed target_scene=" +
        std::to_string(confirm.target_scene_index) +
        " entrance=" + std::to_string(confirm.entrance_x) + "," +
        std::to_string(confirm.entrance_y) +
        " warn_no_return=" + (confirm.warn_may_not_return ? "true" : "false"));
    handle_scene_result(scene_session_->request_teleport_exit());
}

bool LegacyGameRuntime::world_minimap_accepts_key() const noexcept {
    if (world_minimap_open_) {
        return true;
    }
    if (world_map_ == nullptr || !world_or_scene_input_active() ||
        pending_scene_teleport_.has_value()) {
        return false;
    }
    if (view_ == LegacyGameView::world) {
        return true;
    }
    return view_ == LegacyGameView::scene &&
        !scene_death_menu_active_ &&
        !scene_motion_scripted_ &&
        !scene_motion_camera_pan_ &&
        !scene_motion_endpoint_waiting_ &&
        !scene_session_->exit_transition_pending() &&
        scene_effect_kind_ == SceneEffectKind::none &&
        scene_session_->pending().kind == scene::SceneStepKind::stay;
}

LegacyKeyStateReset LegacyGameRuntime::handle_world_minimap_key(
    const std::uint8_t translated_key,
    const bool is_repeat) {
    using namespace input::legacy_key;
    if (world_minimap_teleport_confirm_.has_value()) {
        if (is_repeat) {
            return LegacyKeyStateReset::none;
        }
        auto& confirm = *world_minimap_teleport_confirm_;
        if (translated_key == left) {
            confirm.selection = 0U;
            world_minimap_refresh_frames_ = 2;
        } else if (translated_key == right) {
            confirm.selection = 1U;
            world_minimap_refresh_frames_ = 2;
        } else if (translated_key == up || translated_key == down) {
            confirm.selection = confirm.selection == 0U ? 1U : 0U;
            world_minimap_refresh_frames_ = 2;
        } else if (translated_key == escape) {
            world_minimap_teleport_confirm_.reset();
            world_minimap_refresh_frames_ = 2;
            return LegacyKeyStateReset::edge;
        } else if (translated_key == enter || translated_key == space ||
                   translated_key == keypad_insert) {
            if (confirm.selection == 0U) {
                confirm_scene_teleport();
            } else {
                world_minimap_teleport_confirm_.reset();
                world_minimap_refresh_frames_ = 2;
            }
            return LegacyKeyStateReset::confirmation_group;
        }
        return LegacyKeyStateReset::none;
    }
    if (translated_key == escape) {
        toggle_world_minimap();
        return LegacyKeyStateReset::edge;
    }
    if (world_minimap_ == nullptr) {
        return LegacyKeyStateReset::none;
    }
    if (translated_key == enter || translated_key == space || translated_key == keypad_insert) {
        const auto* ranger = game_state_.ranger();
        if (ranger == nullptr) {
            return LegacyKeyStateReset::none;
        }
        const auto scene = world_minimap_->selected_scene(*ranger);
        if (!scene.has_value()) {
            return LegacyKeyStateReset::none;
        }
        const auto& record = ranger->scenes[*scene];
        const auto entrance_x = record.word(model::scene_metadata_word::main_entrance_x_1);
        const auto entrance_y = record.word(model::scene_metadata_word::main_entrance_y_1);
        if (view_ == LegacyGameView::world) {
            // 大地图上维持原有即时传送，不显示确认视窗。
            if (world_session_ == nullptr || authoritative_motion_.active()) {
                return LegacyKeyStateReset::none;
            }
            if (!world_session_->teleport_near(entrance_x, entrance_y)) {
                diagnostics::log_info("world minimap teleport found no walkable cell scene=" +
                    std::to_string(*scene));
                return LegacyKeyStateReset::none;
            }
            queued_motion_direction_.reset();
            scene_input_reset_request_ = scene::SceneInputReset::confirmation_group;
            clear_cheat_close_movement_states_requested_ = true;
            toggle_world_minimap();
            return LegacyKeyStateReset::confirmation_group;
        }
        if (view_ == LegacyGameView::scene) {
            if (!can_scene_teleport_now()) {
                return LegacyKeyStateReset::none;
            }
            if (!world::WorldSession::find_teleport_target_near(
                    *world_map_, *ranger, entrance_x, entrance_y).has_value()) {
                diagnostics::log_info("world minimap scene teleport found no walkable cell scene=" +
                    std::to_string(*scene));
                show_world_minimap_notice(text::game_strings::kWorldMinimapTeleportNoLanding);
                return LegacyKeyStateReset::confirmation_group;
            }
            clear_world_minimap_notice();
            world_minimap_pan_x_ = 0;
            world_minimap_pan_y_ = 0;
            world_minimap_velocity_x_ = 0.0;
            world_minimap_velocity_y_ = 0.0;
            world_minimap_zoom_direction_ = 0;
            world_minimap_zoom_held_seconds_ = 0.0;
            const auto name_field = std::span<const std::uint8_t>{record.bytes}.subspan(
                model::scene_metadata_word::name_byte, model::scene_metadata_word::name_bytes);
            const auto name_end = std::find(name_field.begin(), name_field.end(), std::uint8_t{0U});
            const auto decoded_name = text::decode_big5(text::Big5TextView{
                name_field.first(static_cast<std::size_t>(name_end - name_field.begin()))});
            world_minimap_teleport_confirm_ = WorldMinimapTeleportConfirm{
                *scene,
                entrance_x,
                entrance_y,
                decoded_name.value_or(std::u8string{text::game_strings::kUnknown}),
                !scene_has_world_entrance(*ranger, scene_session_->scene_id()),
                1U,
            };
            world_minimap_refresh_frames_ = 2;
            return LegacyKeyStateReset::confirmation_group;
        }
        return LegacyKeyStateReset::none;
    }
    if (translated_key == equals || translated_key == keypad_plus) {
        clear_world_minimap_notice();
        world_minimap_->zoom_in();
    } else if (translated_key == minus) {
        clear_world_minimap_notice();
        world_minimap_->zoom_out();
    } else {
        return LegacyKeyStateReset::none;
    }
    world_minimap_refresh_frames_ = 2;
    return LegacyKeyStateReset::none;
}

void LegacyGameRuntime::toggle_world_minimap() {
    if (world_minimap_open_) {
        world_minimap_open_ = false;
        world_minimap_teleport_confirm_.reset();
        clear_world_minimap_notice();
        world_minimap_zoom_direction_ = 0;
        world_minimap_zoom_held_seconds_ = 0.0;
        world_minimap_refresh_frames_ = 2;
        diagnostics::log_info("world minimap closed");
        return;
    }
    if (!world_minimap_accepts_key()) {
        return;
    }
    if (world_minimap_ == nullptr) {
        const auto save_parent = save_root_path_.parent_path();
        auto minimap = std::make_shared<WorldMinimap>(data_root_, *world_map_,
            (save_parent.empty() ? std::filesystem::path{"cache"} : save_parent / "cache") /
                "world_minimap.bin");
        if (!minimap->valid()) {
            diagnostics::log_error("world minimap build failed: " + minimap->error());
            return;
        }
        world_minimap_ = std::move(minimap);
    }
    if (world_session_ != nullptr) {
        world_minimap_->center_on(world_session_->world_x(), world_session_->world_y());
    } else if (const auto* ranger = game_state_.ranger(); ranger != nullptr) {
        world_minimap_->center_on(ranger->header.word(model::header_word::main_map_x),
            ranger->header.word(model::header_word::main_map_y));
    }
    world_minimap_open_ = true;
    world_minimap_pan_x_ = 0;
    world_minimap_pan_y_ = 0;
    world_minimap_velocity_x_ = 0.0;
    world_minimap_velocity_y_ = 0.0;
    world_minimap_zoom_direction_ = 0;
    world_minimap_zoom_held_seconds_ = 0.0;
    world_minimap_zoom_time_ = std::chrono::steady_clock::now();
    world_minimap_refresh_frames_ = 2;
    queued_motion_direction_.reset();
    diagnostics::log_info("world minimap opened view=" + std::string{view_name(view_)});
}

bool LegacyGameRuntime::render_modern_ui(render::RgbaFramebuffer& framebuffer) {
    if (world_minimap_refresh_frames_ > 0) {
        --world_minimap_refresh_frames_;
    }
    if (world_minimap_open_ && world_minimap_ != nullptr) {
        // 满速每秒平移1.5个可见高度，斜向与直向同速。速度向目标逼近：加速时间常数0.15秒、
        // 减速0.05秒，点按一次的位移约为匀速同时长的一半，长按仍达到满速。
        // 单帧间隔上限100毫秒，避免卡顿后跳太远。
        constexpr double kPanViewsPerSecond = 1.5;
        constexpr double kPanAccelerateSeconds = 0.15;
        constexpr double kPanDecelerateSeconds = 0.05;
        constexpr double kPanStopVelocity = 0.01;
        const auto now = std::chrono::steady_clock::now();
        if (!world_minimap_notice_.empty() && now >= world_minimap_notice_until_) {
            clear_world_minimap_notice();
        }
        const auto elapsed = std::min(
            std::chrono::duration<double>(now - world_minimap_pan_time_).count(), 0.1);
        auto target_x = world_minimap_teleport_confirm_.has_value()
            ? 0.0
            : static_cast<double>(world_minimap_pan_x_);
        auto target_y = world_minimap_teleport_confirm_.has_value()
            ? 0.0
            : static_cast<double>(world_minimap_pan_y_);
        if (target_x != 0.0 && target_y != 0.0) {
            target_x *= std::numbers::sqrt2 / 2.0;
            target_y *= std::numbers::sqrt2 / 2.0;
        }
        const auto approach = [elapsed](double& velocity, const double target) {
            const auto accelerating = std::abs(target) > std::abs(velocity) &&
                (target == 0.0 || velocity * target >= 0.0);
            const auto response = accelerating ? kPanAccelerateSeconds : kPanDecelerateSeconds;
            velocity += (target - velocity) * (1.0 - std::exp(-elapsed / response));
        };
        if (world_minimap_teleport_confirm_.has_value()) {
            world_minimap_velocity_x_ = 0.0;
            world_minimap_velocity_y_ = 0.0;
        } else {
            approach(world_minimap_velocity_x_, target_x);
            approach(world_minimap_velocity_y_, target_y);
        }
        if (target_x == 0.0 && target_y == 0.0 &&
            std::hypot(world_minimap_velocity_x_, world_minimap_velocity_y_) < kPanStopVelocity) {
            world_minimap_velocity_x_ = 0.0;
            world_minimap_velocity_y_ = 0.0;
        }
        if (world_minimap_velocity_x_ != 0.0 || world_minimap_velocity_y_ != 0.0) {
            world_minimap_->pan(world_minimap_velocity_x_ * kPanViewsPerSecond * elapsed,
                world_minimap_velocity_y_ * kPanViewsPerSecond * elapsed);
        }
        world_minimap_pan_time_ = now;
        if (const auto* ranger = game_state_.ranger(); ranger != nullptr) {
            const auto person = world_session_ != nullptr
                ? std::pair{world_session_->world_x(), world_session_->world_y()}
                : std::pair<int, int>{
                      ranger->header.word(model::header_word::main_map_x),
                      ranger->header.word(model::header_word::main_map_y)};
            const auto ship = world_session_ != nullptr
                ? std::pair{world_session_->ship_world_x(), world_session_->ship_world_y()}
                : std::pair<int, int>{
                      ranger->header.word(model::header_word::ship_x),
                      ranger->header.word(model::header_word::ship_y)};
            const bool teleport_available = view_ == LegacyGameView::world
                ? (world_session_ != nullptr && !authoritative_motion_.active())
                : can_scene_teleport_now();
            if (world_minimap_->render(modern_ui_renderer_, *ranger,
                    person, ship, teleport_available, framebuffer, yes_no_prompt_style_)) {
                if (world_minimap_teleport_confirm_.has_value()) {
                    return render_world_minimap_teleport_confirm(framebuffer);
                }
                if (!world_minimap_notice_.empty()) {
                    return render_world_minimap_notice(framebuffer);
                }
                return true;
            }
            diagnostics::log_error("world minimap render failed");
        }
    }
    if (!render_modern_ui_view(framebuffer)) {
        return false;
    }
    collect_status_floats();
    return render_status_floats(framebuffer);
}

void LegacyGameRuntime::collect_status_floats() {
    const auto now = std::chrono::steady_clock::now();
    for (auto* session : {scene_session_.get(), world_menu_event_session_.get()}) {
        if (session == nullptr) {
            continue;
        }
        for (const auto& change : session->take_status_changes()) {
            status_floats_.push_back({change, now});
        }
    }
}

bool LegacyGameRuntime::render_status_floats(render::RgbaFramebuffer& framebuffer) {
    static constexpr auto kFloatDuration = std::chrono::milliseconds{1500};
    constexpr render::rgba::FontSize kFloatFont{13};
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(status_floats_, [now](const StatusFloat& entry) {
        return now - entry.start >= kFloatDuration;
    });
    if (status_floats_.empty()) {
        return true;
    }
    const auto width = framebuffer.logical_width();
    const auto height = framebuffer.logical_height();
    // 场景中跟随主角头顶；其他界面放在画面中央偏上。
    auto anchor = render::ScreenPoint{width / 2 - 15, height / 2 + 17};
    if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        anchor = scene_session_->player_screen_anchor(width, height);
    }
    const auto metrics = modern_ui_renderer_.font_metrics(framebuffer, kFloatFont);
    const auto line = static_cast<int>(metrics.line_height);
    const auto rise = render::scale_legacy_reference_length(20, width, height);
    const auto head = render::scale_legacy_reference_length(62, width, height);
    for (std::size_t index = 0U; index < status_floats_.size(); ++index) {
        const auto& entry = status_floats_[index];
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - entry.start).count();
        const auto offset = static_cast<int>(rise * elapsed / kFloatDuration.count());
        auto text = std::u8string{entry.change.kind == scene::SceneStatusChange::Kind::fame
            ? text::game_strings::kFameStatusLabel
            : text::game_strings::kMoralityStatusLabel};
        const auto number = std::to_string(entry.change.delta);
        text += entry.change.delta > 0 ? u8" +" : u8" ";
        text.append(number.begin(), number.end());
        const auto text_width = static_cast<int>(metrics.big5_width) * 2 +
            static_cast<int>(metrics.ascii_width) * static_cast<int>(number.size() + 2U);
        const auto x = anchor.x + 15 - text_width / 2;
        const auto y = anchor.y - head - offset - static_cast<int>(index) * line;
        if (x < 0 || y < 0 || x + text_width > width || y + line > height) {
            continue;
        }
        static_cast<void>(modern_ui_renderer_.draw_text_utf8(framebuffer, x, y, text,
            entry.change.delta > 0 ? render::legacy_color::text::notice
                                   : render::legacy_color::text::severe_injury,
            framebuffer_.palette(), kFloatFont));
    }
    return true;
}

bool LegacyGameRuntime::render_modern_ui_view(
    render::RgbaFramebuffer& framebuffer) {
    if (!valid() || !modern_ui_renderer_.valid()) {
        return false;
    }
    const auto& palette = framebuffer_.palette();
    switch (view_) {
    case LegacyGameView::world: {
        if (world_session_ == nullptr) {
            return false;
        }
        const auto ship_x = world_session_->ship_world_x();
        const auto ship_y = world_session_->ship_world_y();
        return location_status_renderer_.render(
            std::span<const std::uint8_t>{},
            world_session_->world_x(),
            world_session_->world_y(),
            palette,
            modern_ui_renderer_,
            framebuffer,
            ship_x > 0 && ship_y > 0
                ? std::optional{std::pair{ship_x, ship_y}}
                : std::nullopt);
    }
    case LegacyGameView::scene:
        if (scene_death_menu_active_) {
            if (load_transition_phase_ != LoadTransitionPhase::none ||
                !death_menu_.save_list_active()) {
                return true;
            }
            const bool delete_confirmation =
                death_menu_.screen() == ui::DeathMenuScreen::delete_confirmation;
            if (!save_list_renderer_.render(
                    ui::SaveListMode::load,
                    death_menu_.slot_selection(),
                    save_list_entries_,
                    palette,
                    modern_ui_renderer_,
                    framebuffer,
                    yes_no_prompt_style_,
                    &autosave_entry_,
                    death_menu_.autosave_selected()) ||
                (delete_confirmation &&
                 !save_list_renderer_.render_delete_confirmation(
                     death_menu_.slot_selection(),
                     palette,
                     modern_ui_renderer_,
                     framebuffer,
                     yes_no_prompt_style_,
                     death_menu_.autosave_selected()))) {
                return false;
            }
            return pending_io_ == PendingIo::none ||
                save_list_renderer_.render_io_wait(
                    palette, modern_ui_renderer_, framebuffer);
        }
        return scene_session_ != nullptr &&
            location_status_renderer_.render(
                scene_session_->scene_name().bytes(),
                scene_session_->scene_x(),
                scene_session_->scene_y(),
                palette,
                modern_ui_renderer_,
                framebuffer);
    case LegacyGameView::title: {
        const auto screen = title_menu_.screen();
        const bool delete_confirmation =
            screen == ui::TitleScreen::delete_confirmation;
        if (screen == ui::TitleScreen::new_game_options) {
            return title_renderer_->render_new_game_options(title_menu_, palette, modern_ui_renderer_, framebuffer);
        }
        const bool inheritance = screen == ui::TitleScreen::inheritance_slots;
        const bool completion = screen == ui::TitleScreen::completion_save_slots;
        if (screen != ui::TitleScreen::load_slots && !delete_confirmation && !inheritance && !completion) {
            if (screen == ui::TitleScreen::main && !build_version_label_.empty()) {
                constexpr render::rgba::FontSize kVersionFont{7};
                constexpr render::rgba::TextColors kVersionColors{
                    {0x00U, 0x00U, 0x00U, 0xFFU},
                    {0xD8U, 0xD8U, 0xD8U, 0xFFU}};
                const auto metrics = modern_ui_renderer_.font_metrics(framebuffer, kVersionFont);
                const int text_width = static_cast<int>(build_version_label_.size()) *
                    static_cast<int>(metrics.ascii_width);
                constexpr int kMargin = 4;
                const int x = std::max(kMargin, framebuffer.logical_width() - text_width - kMargin);
                const int y = std::max(
                    kMargin,
                    framebuffer.logical_height() - static_cast<int>(metrics.line_height) - kMargin);
                const std::u8string version_utf8(
                    reinterpret_cast<const char8_t*>(build_version_label_.data()),
                    build_version_label_.size());
                static_cast<void>(modern_ui_renderer_.draw_text_utf8_rgba(
                    framebuffer, x, y, version_utf8, kVersionColors, kVersionFont));
            }
            return true;
        }
        const auto mode = inheritance ? ui::SaveListMode::inherit
            : completion ? ui::SaveListMode::save_completion
            : ui::SaveListMode::load;
        return save_list_renderer_.render(
                   mode,
                   title_menu_.slot_selection(),
                   save_list_entries_,
                   palette,
                   modern_ui_renderer_,
                   framebuffer,
                   yes_no_prompt_style_,
                   mode == ui::SaveListMode::load ? &autosave_entry_ : nullptr,
                   mode == ui::SaveListMode::load && title_menu_.autosave_selected()) &&
            (!delete_confirmation ||
             save_list_renderer_.render_delete_confirmation(
                 title_menu_.slot_selection(),
                 palette,
                 modern_ui_renderer_,
                 framebuffer,
                 yes_no_prompt_style_,
                 title_menu_.autosave_selected()));
    }
    case LegacyGameView::game_menu: {
        const auto screen = game_menu_.screen();
        if (screen == ui::GameMenuScreen::status_panel) {
            return render_character_status_view(framebuffer);
        }
        if (screen == ui::GameMenuScreen::items) {
            return render_item_list_view(framebuffer);
        }
        const bool delete_confirmation =
            screen == ui::GameMenuScreen::delete_confirmation;
        const bool save_list = screen == ui::GameMenuScreen::load_slots ||
            screen == ui::GameMenuScreen::save_slots || delete_confirmation;
        if (!save_list) {
            return true;
        }
        const auto list_screen = delete_confirmation
            ? game_menu_.delete_return_screen()
            : screen;
        const bool is_load_list = list_screen == ui::GameMenuScreen::load_slots;
        if (!save_list_renderer_.render(
                is_load_list
                    ? ui::SaveListMode::load
                    : ui::SaveListMode::save,
                game_menu_.slot_selection(),
                save_list_entries_,
                palette,
                modern_ui_renderer_,
                framebuffer,
                yes_no_prompt_style_,
                is_load_list ? &autosave_entry_ : nullptr,
                is_load_list && game_menu_.autosave_selected()) ||
            (delete_confirmation &&
             !save_list_renderer_.render_delete_confirmation(
                 game_menu_.slot_selection(),
                 palette,
                 modern_ui_renderer_,
                 framebuffer,
                 yes_no_prompt_style_,
                 is_load_list && game_menu_.autosave_selected()))) {
            return false;
        }
        return pending_io_ == PendingIo::none ||
            save_list_renderer_.render_io_wait(
                palette, modern_ui_renderer_, framebuffer);
    }
    case LegacyGameView::battle:
        if (battle_session_ != nullptr && battle_session_->player_status_page_active()) {
            return render_battle_character_status_view(framebuffer);
        }
        if (battle_session_ != nullptr && battle_session_->player_item_selection_active()) {
            return render_battle_item_list_view(framebuffer);
        }
        if (battle_session_ != nullptr) {
            const auto hud = battle_session_->hud_view();
            if (!hud.battlefield && hud.level_up.empty() && hud.learned_magic_name.empty()) {
                return true;
            }
            if (game_menu_status_renderer_ == nullptr) {
                game_menu_status_renderer_ = std::make_unique<battle::BattleRenderer>(data_root_, 0);
            }
            if (!game_menu_status_renderer_->valid() ||
                !render_battle_hud(*game_menu_status_renderer_, modern_ui_renderer_,
                    framebuffer_.palette(), hud, framebuffer)) {
                // 战斗界面绘制失败只记录错误，不让渲染链退出游戏。
                diagnostics::log_error("battle hud render failed");
            }
        }
        return true;
    case LegacyGameView::settings:
        return settings_menu_renderer_.render(
            settings_menu_,
            build_version_label_,
            yes_no_prompt_style_,
            palette,
            modern_ui_renderer_,
            framebuffer);
    case LegacyGameView::cheat_menu:
        return cheat_menu_renderer_.render(
            cheat_menu_,
            yes_no_prompt_style_,
            palette,
            modern_ui_renderer_,
            framebuffer);
    case LegacyGameView::exit_confirm:
        return render_exit_confirm_view(framebuffer);
    case LegacyGameView::name_entry:
    case LegacyGameView::attributes:
    case LegacyGameView::error:
    case LegacyGameView::exited:
        return true;
    }
    return false;
}

void LegacyGameRuntime::clear_gameplay_session_state() noexcept {
    authoritative_motion_.clear();
    motion_domain_ = NativeMotionDomain::none;
    world_motion_plan_.reset();
    scene_motion_plan_.reset();
    scene_motion_scripted_ = false;
    scene_motion_camera_pan_ = false;
    scene_endpoint_present_fast_forwards_ = 0U;
    scene_motion_endpoint_waiting_ = false;
    queued_motion_direction_.reset();
    deferred_motion_command_ = DeferredMotionCommand::none;
    motion_tick_completed_ = false;
    world_motion_endpoint_present_pending_ = false;
    name_editor_.reset();
    attribute_controller_.reset();
    world_session_.reset();
    scene_session_.reset();
    world_menu_event_session_.reset();
    battle_session_.reset();
    game_menu_status_renderer_.reset();
    retained_battle_render_state_ = {};
    status_floats_.clear();
    world_minimap_.reset();
    world_minimap_open_ = false;
    world_minimap_teleport_confirm_.reset();
    pending_scene_teleport_.reset();
    world_minimap_notice_.clear();
    world_minimap_notice_until_ = {};
    world_minimap_pan_x_ = 0;
    world_minimap_pan_y_ = 0;
    world_minimap_velocity_x_ = 0.0;
    world_minimap_velocity_y_ = 0.0;
    world_minimap_zoom_direction_ = 0;
    world_minimap_zoom_held_seconds_ = 0.0;
    world_minimap_refresh_frames_ = 2;
    cheat_backup_done_this_open_ = false;
    death_menu_.reset();
    pending_io_ = PendingIo::none;
    pending_io_wait_presented_ = false;
    pending_slot_ = 0U;
    battle_transition_phase_ = BattleTransitionPhase::none;
    pending_title_result_.reset();
    pending_name_accept_ = false;
    pending_new_game_wait_present_ = false;
    pending_new_game_scene_start_ = false;
    name_text_input_requested_ = false;
    name_text_input_reopen_pending_ = false;
    name_text_input_awaiting_show_ = false;
    name_text_input_hide_pending_ = false;
    scene_request_.reset();
    battle_request_.reset();
    pending_menu_item_slot_.reset();
    pending_menu_item_id_.reset();
    pending_menu_item_role_.reset();
    pending_menu_item_effect_.reset();
    pending_menu_item_dispatch_.reset();
    game_menu_items_presented_ = false;
    game_menu_item_stage_presented_ = false;
    scene_audio_commands_.clear();
    clear_scene_effect();
    world_step_processed_ = false;
    pending_world_exit_ = false;
    scene_direction_input_.reset();
    pending_scene_load_slot_.reset();
    retained_scene_id_.reset();
    scene_entry_world_direction_.reset();
    world_move_continuation_.reset();
    world_scene_transition_pending_ = false;
    world_scene_transition_presented_ = false;
    world_scene_return_pending_ = false;
    world_scene_return_presented_ = false;
    world_menu_event_phase_ = WorldMenuEventPhase::none;
    scene_leave_event_phase_ = SceneLeaveEventPhase::none;
    world_menu_event_script_id_.reset();
    scene_leave_event_script_id_.reset();
    leave_protagonist_notice_pending_ = false;
    world_menu_item_event_active_ = false;
    opening_settings_from_scene_ = false;
    opening_cheat_from_scene_ = false;
    opening_exit_confirm_from_scene_ = false;
    exit_confirm_selection_ = 1U;
    exit_confirm_mode_ = ExitConfirmMode::exit_program;
    pending_failed_exit_action_ = ConfirmedExitAction::exit_program;
    exit_in_progress_ = false;
    pending_load_autosave_ = false;
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    scene_question_presented_ = false;
    scene_death_menu_active_ = false;
    scene_death_menu_presented_ = false;
    scene_shop_presented_ = false;
    scene_input_reset_request_ = scene::SceneInputReset::none;
    legacy_battle_hp_cost_scale_ = 0;
    legacy_battle_magic_slot_ = 0;
    legacy_player_item_slot_ = -1;
    scene_event_item_id_ = 0;
    ending_complete_ = false;
    fade_music_on_exit_ = false;
    visible_error_.clear();
}

void LegacyGameRuntime::return_to_title() {
    clear_gameplay_session_state();
    model::RuntimeGameState empty_state;
    game_state_.swap(empty_state);
    pending_loaded_snapshot_.reset();
    pending_loaded_next_playthrough_ = false;
    load_transition_phase_ = LoadTransitionPhase::none;
    title_startup_phase_ = TitleStartupPhase::none;
    periodic_counter_ = 0;
    physical_power_counter_ = 0;
    menu_return_view_ = LegacyGameView::world;
    settings_return_view_ = LegacyGameView::title;
    cheat_return_view_ = LegacyGameView::world;
    exit_confirm_return_view_ = LegacyGameView::title;
    error_return_view_ = LegacyGameView::title;
    load_return_view_ = LegacyGameView::title;
    title_menu_.reset_to_main();
    game_menu_.show_main();
    clear_scene_exit_key_states_requested_ = true;
    clear_cheat_close_movement_states_requested_ = true;
    scene_audio_commands_.push_back(scene::SceneAudioCommand{
        scene::SceneAudioCommand::Kind::stop_samples, 0, true});
    scene_audio_commands_.push_back(scene::SceneAudioCommand{
        scene::SceneAudioCommand::Kind::transition_music, 16, true});
    set_view(LegacyGameView::title, "return to title");
}

void LegacyGameRuntime::execute_confirmed_exit(const ConfirmedExitAction action) {
    if (can_autosave_now()) {
        const auto reason = action == ConfirmedExitAction::return_to_title
            ? std::string_view{"return_to_title"}
            : std::string_view{"exit_program"};
        if (!write_autosave(reason)) {
            exit_confirm_mode_ = ExitConfirmMode::autosave_failed;
            pending_failed_exit_action_ = action;
            exit_confirm_selection_ = 1U;
            if (action == ConfirmedExitAction::return_to_title) {
                exit_confirm_return_view_ = LegacyGameView::game_menu;
            }
            set_view(LegacyGameView::exit_confirm, "autosave failed confirm exit");
            return;
        }
    }
    complete_confirmed_exit(action);
}

void LegacyGameRuntime::complete_confirmed_exit(const ConfirmedExitAction action) {
    exit_confirm_mode_ = ExitConfirmMode::exit_program;
    switch (action) {
    case ConfirmedExitAction::return_to_title:
        return_to_title();
        break;
    case ConfirmedExitAction::exit_program:
        exit_in_progress_ = true;
        fade_music_on_exit_ = true;
        set_view(LegacyGameView::exited, "confirmed exit program");
        break;
    }
}

bool LegacyGameRuntime::render_world_minimap_teleport_confirm(
    render::RgbaFramebuffer& framebuffer) {
    if (!modern_ui_renderer_.valid() || !world_minimap_teleport_confirm_.has_value()) {
        return false;
    }
    const auto& confirm = *world_minimap_teleport_confirm_;
    const auto& palette = framebuffer_.palette();
    const int fb_width = framebuffer.logical_width();
    const int fb_height = framebuffer.logical_height();
    const auto scale = [fb_width, fb_height](const int value) {
        return render::scale_legacy_reference_length(value, fb_width, fb_height);
    };

    namespace gs = text::game_strings;
    std::u8string title{gs::kWorldMinimapTeleportConfirmPrefix};
    title += confirm.target_name;
    title += gs::kWorldMinimapTeleportConfirmSuffix;
    const auto hint = yes_no_prompt_style_ == text::YesNoPromptStyle::gamepad_ba
        ? gs::kExitProgramHintBa
        : yes_no_prompt_style_ == text::YesNoPromptStyle::gamepad_ab
            ? gs::kExitProgramHintAb
            : gs::kExitProgramHintKeyboard;

    render::rgba::FontSize title_font{13U};
    constexpr render::rgba::FontSize kWarningFont{11U};
    constexpr render::rgba::FontSize kButtonFont{11U};
    constexpr render::rgba::FontSize kHintFont{9U};

    const int max_box_width = std::max(1, fb_width - scale(8));
    const int side_pad = scale(18);
    const auto warning_metrics = modern_ui_renderer_.font_metrics(framebuffer, kWarningFont);
    const auto hint_metrics = modern_ui_renderer_.font_metrics(framebuffer, kHintFont);
    int required_content_w = std::max(
        measure_utf8_for_metrics(gs::kWorldMinimapTeleportLeaveScene, warning_metrics),
        measure_utf8_for_metrics(hint, hint_metrics));
    if (confirm.warn_may_not_return) {
        required_content_w = std::max(
            required_content_w,
            measure_utf8_for_metrics(gs::kWorldMinimapTeleportMayNotReturn, warning_metrics));
    }
    auto title_metrics = modern_ui_renderer_.font_metrics(framebuffer, title_font);
    int title_w = measure_utf8_for_metrics(title, title_metrics);
    while (title_font.pixel_height > 8U && title_w + side_pad * 2 > max_box_width) {
        title_font.pixel_height = static_cast<std::uint16_t>(title_font.pixel_height - 1U);
        title_metrics = modern_ui_renderer_.font_metrics(framebuffer, title_font);
        title_w = measure_utf8_for_metrics(title, title_metrics);
    }
    required_content_w = std::max(required_content_w, title_w);
    const int box_width = std::clamp(
        std::max(scale(224), required_content_w + side_pad * 2),
        1,
        max_box_width);
    const int box_height = std::min(
        fb_height - 4,
        scale(confirm.warn_may_not_return ? 114 : 96));
    const int box_x = (fb_width - box_width) / 2;
    const int box_y = (fb_height - box_height) / 2;

    if (!framebuffer.blend_rectangle(
            0, 0,
            static_cast<std::uint16_t>(fb_width),
            static_cast<std::uint16_t>(fb_height),
            compat::Rgba8{0U, 0U, 0U, 180U})) {
        return false;
    }
    if (!framebuffer.blend_rectangle(
            box_x + scale(2),
            box_y + scale(2),
            static_cast<std::uint16_t>(std::max(1, box_width - scale(4))),
            static_cast<std::uint16_t>(std::max(1, box_height - scale(4))),
            compat::Rgba8{12U, 16U, 26U, 245U})) {
        return false;
    }
    if (!modern_ui_renderer_.draw_box(
            framebuffer, box_x, box_y,
            static_cast<std::uint16_t>(box_width),
            static_cast<std::uint16_t>(box_height),
            palette)) {
        return false;
    }

    const auto draw_centered = [&](const int y,
                                   const std::u8string_view text,
                                   const render::rgba::FontSize font,
                                   const render::rgba::TextColors colors) {
        const auto metrics = modern_ui_renderer_.font_metrics(framebuffer, font);
        const int text_width = measure_utf8_for_metrics(text, metrics);
        const int x = box_x + (box_width - text_width) / 2;
        return modern_ui_renderer_.draw_text_utf8_rgba(
            framebuffer, x, y, text, colors, font);
    };

    constexpr render::rgba::TextColors kTitleColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFCU, 0xFCU, 0x6CU, 0xFFU}};
    constexpr render::rgba::TextColors kNoticeColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xE8U, 0xECU, 0xF4U, 0xFFU}};
    constexpr render::rgba::TextColors kWarnColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFFU, 0xB8U, 0x5CU, 0xFFU}};
    constexpr render::rgba::TextColors kSelectedBtnColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFFU, 0xF4U, 0x9CU, 0xFFU}};
    constexpr render::rgba::TextColors kNormalBtnColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xD8U, 0xDCU, 0xE6U, 0xFFU}};
    constexpr render::rgba::TextColors kHintColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xB8U, 0xC2U, 0xD4U, 0xFFU}};

    int cursor_y = box_y + scale(11);
    if (!draw_centered(cursor_y, title, title_font, kTitleColors)) {
        return false;
    }
    cursor_y += scale(21);
    if (!draw_centered(cursor_y, gs::kWorldMinimapTeleportLeaveScene, kWarningFont, kNoticeColors)) {
        return false;
    }
    if (confirm.warn_may_not_return) {
        cursor_y += scale(16);
        if (!draw_centered(cursor_y, gs::kWorldMinimapTeleportMayNotReturn, kWarningFont, kWarnColors)) {
            return false;
        }
    }
    cursor_y += scale(20);

    const int button_width = scale(68);
    const int button_height = scale(22);
    const int button_gap = scale(20);
    const int buttons_x = box_x + (box_width - (button_width * 2 + button_gap)) / 2;
    const auto button_metrics = modern_ui_renderer_.font_metrics(framebuffer, kButtonFont);
    const auto draw_button = [&](const int index,
                                 const int bx,
                                 const std::u8string_view label) {
        const bool selected = confirm.selection == static_cast<std::uint8_t>(index);
        const auto fill = selected
            ? compat::Rgba8{156U, 114U, 28U, 235U}
            : compat::Rgba8{28U, 34U, 48U, 225U};
        const auto border = selected
            ? compat::Rgba8{255U, 224U, 128U, 255U}
            : compat::Rgba8{120U, 130U, 150U, 200U};
        if (!framebuffer.blend_rectangle(
                bx, cursor_y,
                static_cast<std::uint16_t>(button_width),
                static_cast<std::uint16_t>(button_height),
                fill)) {
            return false;
        }
        const int border_t = std::max(1, scale(1));
        if (!framebuffer.blend_rectangle(
                bx, cursor_y, static_cast<std::uint16_t>(button_width), static_cast<std::uint16_t>(border_t), border) ||
            !framebuffer.blend_rectangle(
                bx, cursor_y + button_height - border_t, static_cast<std::uint16_t>(button_width), static_cast<std::uint16_t>(border_t), border) ||
            !framebuffer.blend_rectangle(
                bx, cursor_y, static_cast<std::uint16_t>(border_t), static_cast<std::uint16_t>(button_height), border) ||
            !framebuffer.blend_rectangle(
                bx + button_width - border_t, cursor_y, static_cast<std::uint16_t>(border_t), static_cast<std::uint16_t>(button_height), border)) {
            return false;
        }
        const int label_w = measure_utf8_for_metrics(label, button_metrics);
        const int lx = bx + (button_width - label_w) / 2;
        const int ly = cursor_y + (button_height - static_cast<int>(button_metrics.line_height)) / 2;
        return modern_ui_renderer_.draw_text_utf8_rgba(
            framebuffer, lx, ly, label,
            selected ? kSelectedBtnColors : kNormalBtnColors,
            kButtonFont);
    };

    if (!draw_button(0, buttons_x, gs::kWorldMinimapTeleportConfirmLabel) ||
        !draw_button(1, buttons_x + button_width + button_gap, gs::kExitProgramCancelLabel)) {
        return false;
    }

    const int hint_y = box_y + box_height - scale(8) - static_cast<int>(hint_metrics.line_height);
    return draw_centered(hint_y, hint, kHintFont, kHintColors);
}

bool LegacyGameRuntime::render_world_minimap_notice(
    render::RgbaFramebuffer& framebuffer) {
    if (!modern_ui_renderer_.valid() || world_minimap_notice_.empty()) {
        return true;
    }
    const auto& palette = framebuffer_.palette();
    const int fb_width = framebuffer.logical_width();
    const int fb_height = framebuffer.logical_height();
    const auto scale = [fb_width, fb_height](const int value) {
        return render::scale_legacy_reference_length(value, fb_width, fb_height);
    };
    constexpr render::rgba::FontSize kNoticeFont{11U};
    const auto metrics = modern_ui_renderer_.font_metrics(framebuffer, kNoticeFont);
    const int text_w = measure_utf8_for_metrics(world_minimap_notice_, metrics);
    const int pad_x = scale(14);
    const int pad_y = scale(7);
    const int box_w = std::min(fb_width - scale(8), text_w + pad_x * 2);
    const int box_h = static_cast<int>(metrics.line_height) + pad_y * 2;
    const int box_x = (fb_width - box_w) / 2;
    const int box_y = std::max(0, fb_height - box_h - scale(14));
    if (!framebuffer.blend_rectangle(
            box_x + scale(1), box_y + scale(1),
            static_cast<std::uint16_t>(std::max(1, box_w - scale(2))),
            static_cast<std::uint16_t>(std::max(1, box_h - scale(2))),
            compat::Rgba8{12U, 16U, 26U, 235U})) {
        return false;
    }
    if (!modern_ui_renderer_.draw_box(
            framebuffer, box_x, box_y,
            static_cast<std::uint16_t>(box_w),
            static_cast<std::uint16_t>(box_h),
            palette)) {
        return false;
    }
    constexpr render::rgba::TextColors kNoticeColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFFU, 0xD2U, 0x78U, 0xFFU}};
    const int tx = box_x + (box_w - text_w) / 2;
    const int ty = box_y + (box_h - static_cast<int>(metrics.line_height)) / 2;
    return modern_ui_renderer_.draw_text_utf8_rgba(
        framebuffer, tx, ty, world_minimap_notice_, kNoticeColors, kNoticeFont);
}

bool LegacyGameRuntime::render_exit_confirm_view(
    render::RgbaFramebuffer& framebuffer) {
    if (!modern_ui_renderer_.valid()) {
        return false;
    }
    const auto& palette = framebuffer_.palette();
    const int fb_width = framebuffer.logical_width();
    const int fb_height = framebuffer.logical_height();
    const auto scale = [fb_width, fb_height](const int value) {
        return render::scale_legacy_reference_length(value, fb_width, fb_height);
    };
    const auto measure_utf8 = [](const std::u8string_view text,
                                 const render::rgba::FontMetrics metrics) noexcept {
        int width = 0;
        for (std::size_t index = 0U; index < text.size();) {
            const auto byte = static_cast<std::uint8_t>(text[index]);
            if (byte < 0x80U) {
                width += static_cast<int>(metrics.ascii_width);
                ++index;
            } else if ((byte & 0xE0U) == 0xC0U && index + 1U < text.size()) {
                width += static_cast<int>(metrics.big5_width);
                index += 2U;
            } else if ((byte & 0xF0U) == 0xE0U && index + 2U < text.size()) {
                width += static_cast<int>(metrics.big5_width);
                index += 3U;
            } else if ((byte & 0xF8U) == 0xF0U && index + 3U < text.size()) {
                width += static_cast<int>(metrics.big5_width);
                index += 4U;
            } else {
                ++index;
            }
        }
        return width;
    };

    const bool autosave_failed_mode =
        exit_confirm_mode_ == ExitConfirmMode::autosave_failed;
    const bool from_scene =
        !autosave_failed_mode && exit_confirm_return_view_ == LegacyGameView::scene;
    const bool from_world =
        !autosave_failed_mode && exit_confirm_return_view_ == LegacyGameView::world;
    const int box_width = std::min(fb_width - 4, scale(autosave_failed_mode ? 244 : 224));
    const int box_height = std::min(
        fb_height - 4,
        scale(from_scene ? 112 : from_world ? 96 : autosave_failed_mode ? 80 : 78));
    const int box_x = (fb_width - box_width) / 2;
    const int box_y = (fb_height - box_height) / 2;

    if (!framebuffer.blend_rectangle(
            0,
            0,
            static_cast<std::uint16_t>(fb_width),
            static_cast<std::uint16_t>(fb_height),
            compat::Rgba8{0U, 0U, 0U, 200U})) {
        return false;
    }
    if (!framebuffer.blend_rectangle(
            box_x + scale(2),
            box_y + scale(2),
            static_cast<std::uint16_t>(std::max(1, box_width - scale(4))),
            static_cast<std::uint16_t>(std::max(1, box_height - scale(4))),
            compat::Rgba8{12U, 16U, 26U, 245U})) {
        return false;
    }
    if (!modern_ui_renderer_.draw_box(
            framebuffer,
            box_x,
            box_y,
            static_cast<std::uint16_t>(box_width),
            static_cast<std::uint16_t>(box_height),
            palette)) {
        return false;
    }

    constexpr render::rgba::FontSize kTitleFont{13U};
    constexpr render::rgba::FontSize kWarningFont{11U};
    constexpr render::rgba::FontSize kButtonFont{11U};
    constexpr render::rgba::FontSize kHintFont{9U};
    namespace gs = text::game_strings;

    const auto draw_centered = [&](const int y,
                                   const std::u8string_view text,
                                   const render::rgba::FontSize font,
                                   const render::rgba::TextColors colors) {
        const auto metrics = modern_ui_renderer_.font_metrics(framebuffer, font);
        const int text_width = measure_utf8(text, metrics);
        const int x = box_x + (box_width - text_width) / 2;
        return modern_ui_renderer_.draw_text_utf8_rgba(
            framebuffer, x, y, text, colors, font);
    };

    constexpr render::rgba::TextColors kTitleColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFCU, 0xFCU, 0x6CU, 0xFFU}};
    constexpr render::rgba::TextColors kWarningColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFFU, 0xD2U, 0x78U, 0xFFU}};
    constexpr render::rgba::TextColors kSelectedBtnColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xFFU, 0xF4U, 0x9CU, 0xFFU}};
    constexpr render::rgba::TextColors kNormalBtnColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xD8U, 0xDCU, 0xE6U, 0xFFU}};
    constexpr render::rgba::TextColors kHintColors{
        {0x00U, 0x00U, 0x00U, 0xFFU},
        {0xB8U, 0xC2U, 0xD4U, 0xFFU}};

    int cursor_y = box_y + scale(11);
    const auto dialog_title = autosave_failed_mode
        ? gs::kAutosaveFailedExitTitle
        : gs::kExitProgramTitle;
    if (!draw_centered(cursor_y, dialog_title, kTitleFont, kTitleColors)) {
        return false;
    }
    cursor_y += scale((from_world || from_scene) ? 21 : 22);
    if (from_world) {
        if (!draw_centered(
                cursor_y, gs::kAutosaveProgressNotice, kWarningFont, kWarningColors)) {
            return false;
        }
        cursor_y += scale(20);
    } else if (from_scene) {
        if (!draw_centered(
                cursor_y, gs::kSceneNoAutosaveWarningLine1, kWarningFont, kWarningColors)) {
            return false;
        }
        cursor_y += scale(16);
        if (!draw_centered(
                cursor_y, gs::kUnsavedProgressLossWarning, kWarningFont, kWarningColors)) {
            return false;
        }
        cursor_y += scale(20);
    }

    const int button_width = scale(68);
    const int button_height = scale(22);
    const int button_gap = scale(20);
    const int buttons_x = box_x + (box_width - (button_width * 2 + button_gap)) / 2;
    const auto button_metrics = modern_ui_renderer_.font_metrics(framebuffer, kButtonFont);
    const auto draw_button = [&](const int index,
                                 const int bx,
                                 const std::u8string_view label) {
        const bool selected = exit_confirm_selection_ == static_cast<std::uint8_t>(index);
        const auto fill = selected
            ? compat::Rgba8{156U, 114U, 28U, 235U}
            : compat::Rgba8{28U, 34U, 48U, 225U};
        const auto border = selected
            ? compat::Rgba8{255U, 224U, 128U, 255U}
            : compat::Rgba8{120U, 130U, 150U, 200U};
        if (!framebuffer.blend_rectangle(
                bx,
                cursor_y,
                static_cast<std::uint16_t>(button_width),
                static_cast<std::uint16_t>(button_height),
                fill)) {
            return false;
        }
        const int border_t = std::max(1, scale(1));
        if (!framebuffer.blend_rectangle(
                bx, cursor_y, static_cast<std::uint16_t>(button_width), static_cast<std::uint16_t>(border_t), border) ||
            !framebuffer.blend_rectangle(
                bx, cursor_y + button_height - border_t, static_cast<std::uint16_t>(button_width), static_cast<std::uint16_t>(border_t), border) ||
            !framebuffer.blend_rectangle(
                bx, cursor_y, static_cast<std::uint16_t>(border_t), static_cast<std::uint16_t>(button_height), border) ||
            !framebuffer.blend_rectangle(
                bx + button_width - border_t, cursor_y, static_cast<std::uint16_t>(border_t), static_cast<std::uint16_t>(button_height), border)) {
            return false;
        }
        const int label_w = measure_utf8(label, button_metrics);
        const int lx = bx + (button_width - label_w) / 2;
        const int ly = cursor_y + (button_height - static_cast<int>(button_metrics.line_height)) / 2;
        return modern_ui_renderer_.draw_text_utf8_rgba(
            framebuffer,
            lx,
            ly,
            label,
            selected ? kSelectedBtnColors : kNormalBtnColors,
            kButtonFont);
    };

    if (!draw_button(0, buttons_x, gs::kExitProgramConfirmLabel) ||
        !draw_button(1, buttons_x + button_width + button_gap, gs::kExitProgramCancelLabel)) {
        return false;
    }

    const auto hint = yes_no_prompt_style_ == text::YesNoPromptStyle::gamepad_ba
        ? gs::kExitProgramHintBa
        : yes_no_prompt_style_ == text::YesNoPromptStyle::gamepad_ab
            ? gs::kExitProgramHintAb
            : gs::kExitProgramHintKeyboard;
    const auto hint_metrics = modern_ui_renderer_.font_metrics(framebuffer, kHintFont);
    const int hint_y = box_y + box_height - scale(8) - static_cast<int>(hint_metrics.line_height);
    return draw_centered(hint_y, hint, kHintFont, kHintColors);
}

void LegacyGameRuntime::begin_new_game() {
    clear_gameplay_session_state();
    auto loaded = persistence::load_baseline_scenes(
        data_root_path_, startup_resources_.ranger());
    if (!loaded) {
        show_error(
            std::string{persistence::persistence_status_message(loaded.status)},
            LegacyGameView::title);
        return;
    }
    const auto baseline_snapshot = *loaded.snapshot;
    if (!game_state_.import_snapshot(
            std::move(*loaded.snapshot), new_game_plus_configuration_,
            new_game_plus_configuration_.enabled ? &startup_resources_.ranger() : nullptr)) {
        diagnostics::log_error("baseline snapshot import failed stage=" +
            baseline_import_failure_stage(baseline_snapshot, new_game_plus_configuration_,
                new_game_plus_configuration_.enabled ? &startup_resources_.ranger() : nullptr));
        show_error("Baseline snapshot import failed", LegacyGameView::title);
        return;
    }

    name_editor_.emplace(data_root_, default_name_input_method_);
    if (!name_editor_->valid()) {
        show_error(name_editor_->error(), LegacyGameView::title);
        return;
    }
    name_text_input_requested_ = false;
    name_text_input_reopen_pending_ = false;
    name_text_input_awaiting_show_ = false;
    name_text_input_hide_pending_ = false;
    set_view(LegacyGameView::name_entry, "new game baseline loaded");
}

persistence::OrdinarySlotContext LegacyGameRuntime::ordinary_slot_context() const {
    return {startup_resources_.ranger(), startup_resources_.ranger_index_bytes(),
        new_game_plus_configuration_, save_asset_fingerprints_ ? &*save_asset_fingerprints_ : nullptr};
}

void LegacyGameRuntime::perform_pending_io() {
    const auto operation = pending_io_;
    pending_io_ = PendingIo::none;
    pending_io_wait_presented_ = false;
    game_menu_.complete_slot_operation();
    if (operation == PendingIo::inherit) {
        load_pending_inheritance();
        return;
    }
    if (operation == PendingIo::save_completion) {
        save_pending_completion();
        return;
    }
    if (operation == PendingIo::load) {
        attribute_controller_.reset();
        const bool loading_autosave = pending_load_autosave_;
        pending_load_autosave_ = false;
        if (loading_autosave) {
            auto loaded = persistence::load_autosave(
                save_root_path_, ordinary_slot_context());
            if (!loaded) {
                const auto failed_path = loaded.path.u8string();
                diagnostics::log_error("Autosave load rejected: " + loaded.detail + " [" +
                    std::string{reinterpret_cast<const char*>(failed_path.data()), failed_path.size()} + "]");
                if (error_return_view_ == LegacyGameView::scene && scene_session_ != nullptr &&
                    scene_session_->pending().kind == scene::SceneStepKind::load_slot) {
                    handle_scene_result(scene_session_->resume(scene::SceneResponse::cancel));
                }
                show_error(
                    std::string{persistence::persistence_status_message(loaded.status)},
                    error_return_view_);
                return;
            }
            if (loaded.fell_back_to_previous) {
                diagnostics::log_warning("loaded autosave from previous backup");
            }
            remember_autosave_used(true);
            load_return_view_ = error_return_view_;
            pending_loaded_snapshot_ = std::move(*loaded.snapshot);
            pending_loaded_next_playthrough_ = false;
            load_transition_phase_ = LoadTransitionPhase::fade_to_black;
            begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
            return;
        }
        auto loaded = persistence::load_ordinary_slot(
            save_root_path_, save_slot(pending_slot_), ordinary_slot_context());
        if (!loaded) {
            const auto failed_path = loaded.path.u8string();
            diagnostics::log_error("Save load rejected: " + loaded.detail + " [" +
                std::string{reinterpret_cast<const char*>(failed_path.data()), failed_path.size()} + "]");
            if (error_return_view_ == LegacyGameView::scene && scene_session_ != nullptr &&
                scene_session_->pending().kind == scene::SceneStepKind::load_slot) {
                handle_scene_result(scene_session_->resume(scene::SceneResponse::cancel));
            }
            show_error(
                std::string{persistence::persistence_status_message(loaded.status)},
                error_return_view_);
            return;
        }
        remember_save_slot(pending_slot_);
        load_return_view_ = error_return_view_;
        pending_loaded_snapshot_ = std::move(*loaded.snapshot);
        pending_loaded_next_playthrough_ = false;
        load_transition_phase_ = LoadTransitionPhase::fade_to_black;
        begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
        return;
    }

    if (world_session_ != nullptr) {
        world_session_->sync_persistent_state(menu_return_view_ == LegacyGameView::world);
    }
    const auto ranger_snapshot = game_state_.export_snapshot();
    if (!ranger_snapshot.has_value()) {
        show_error("No game state is available to save", LegacyGameView::game_menu);
        return;
    }
    const auto written = persistence::write_ordinary_slot(
        save_root_path_, save_slot(pending_slot_), *ranger_snapshot, ordinary_slot_context(),
        new_game_plus_configuration_.enabled ? current_save_timestamp() : std::string{});
    if (!written) {
        diagnostics::log_error("Save failed: " + written.detail);
        for (const auto& path : written.recovery_paths) {
            const auto utf8 = path.u8string();
            diagnostics::log_error("Save recovery path: " +
                std::string{reinterpret_cast<const char*>(utf8.data()), utf8.size()});
        }
        show_error(
            std::string{persistence::persistence_status_message(written.status)},
            LegacyGameView::game_menu);
        return;
    }
    remember_save_slot(pending_slot_);
}

void LegacyGameRuntime::load_pending_inheritance() {
    title_menu_.show_inheritance_slots();
    if (!new_game_plus_configuration_.enabled || !save_asset_fingerprints_) {
        show_error("NG+ inheritance is unavailable", LegacyGameView::title);
        return;
    }
    const persistence::TomlSnapshotContext context{
        startup_resources_.ranger(), *save_asset_fingerprints_, new_game_plus_configuration_};
    auto loaded = persistence::load_toml_slot(
        save_root_path_, persistence::TomlSaveKind::completion, save_slot(pending_slot_), context);
    if (!loaded) {
        diagnostics::log_error("Completion load rejected: " + loaded.detail);
        show_error(loaded.detail, LegacyGameView::title);
        return;
    }
    const auto baseline = persistence::load_baseline_scenes(data_root_path_, startup_resources_.ranger());
    if (!baseline) {
        show_error("New playthrough baseline could not be loaded", LegacyGameView::title);
        return;
    }
    auto next = model::prepare_next_playthrough(
        loaded.save->snapshot, *baseline.snapshot, new_game_plus_configuration_);
    if (!next) {
        show_error(next.error, LegacyGameView::title);
        return;
    }
    pending_loaded_snapshot_ = std::move(next.snapshot);
    pending_loaded_next_playthrough_ = true;
    load_return_view_ = LegacyGameView::title;
    load_transition_phase_ = LoadTransitionPhase::fade_to_black;
    begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
}

void LegacyGameRuntime::save_pending_completion() {
    title_menu_.show_completion_save_slots();
    const auto snapshot = game_state_.export_snapshot();
    if (!ending_complete_ || !new_game_plus_configuration_.enabled || !save_asset_fingerprints_ || !snapshot) {
        show_error("No completed NG+ playthrough is available", LegacyGameView::title);
        return;
    }
    const persistence::TomlSnapshotContext context{
        startup_resources_.ranger(), *save_asset_fingerprints_, new_game_plus_configuration_};
    const auto written = persistence::write_toml_slot(save_root_path_, *snapshot,
        {persistence::TomlSaveKind::completion, save_slot(pending_slot_), current_save_timestamp()}, context);
    if (!written) {
        diagnostics::log_error("Completion save failed: " + written.detail);
        if (!written.recovery_path.empty()) {
            const auto path = written.recovery_path.u8string();
            diagnostics::log_error("Completion recovery path: " +
                std::string{reinterpret_cast<const char*>(path.data()), path.size()});
        }
        refresh_completion_list(ui::save_list_page(pending_slot_));
        show_error(written.detail, LegacyGameView::title);
        return;
    }
    set_view(LegacyGameView::exited, "completed playthrough saved");
}

bool LegacyGameRuntime::activate_pending_load() {
    if (!pending_loaded_snapshot_.has_value()) {
        load_transition_phase_ = LoadTransitionPhase::none;
        show_error("No loaded snapshot is available", load_return_view_);
        return false;
    }

    const bool next_playthrough = std::exchange(pending_loaded_next_playthrough_, false);
    model::RuntimeGameState candidate;
    const bool imported = candidate.import_snapshot(std::move(*pending_loaded_snapshot_));
    pending_loaded_snapshot_.reset();
    if (!imported || world_map_ == nullptr || !world_map_->valid()) {
        load_transition_phase_ = LoadTransitionPhase::none;
        show_error("Save snapshot or world resources are invalid", load_return_view_);
        return false;
    }
    std::unique_ptr<world::WorldSession> prepared;
    std::unique_ptr<scene::SceneSession> prepared_scene;
    if (next_playthrough) {
        const auto saved_random = random_;
        prepared_scene = std::make_unique<scene::SceneSession>(data_root_, *candidate.snapshot(),
            random_, 70, false, std::nullopt, periodic_counter_,
            scene::SceneEntryOverride{19, 20, scene::SceneDirection::right, 6890, 691},
            scene::SceneSessionContext::scene, startup_resources_.fixed_shadow_mask(),
            startup_resources_.shifted_shadow_mask(), movement_step_duration_ > std::chrono::nanoseconds::zero());
        if (!prepared_scene->valid()) {
            random_ = saved_random;
            load_transition_phase_ = LoadTransitionPhase::none;
            show_error(prepared_scene->error(), load_return_view_);
            return false;
        }
    } else {
        prepared = std::make_unique<world::WorldSession>(data_root_, *world_map_, *candidate.ranger(),
            random_, startup_resources_.weather_sprites(), startup_resources_.palette(),
            candidate.snapshot()->configuration, candidate.snapshot()->playthrough);
        if (!prepared->valid()) {
            load_transition_phase_ = LoadTransitionPhase::none;
            show_error(prepared->error(), load_return_view_);
            return false;
        }
    }
    const auto replacing_scene = scene_session_ != nullptr;
    if (scene_session_ != nullptr) {
        physical_power_counter_ = scene_session_->physical_power_counter();
    } else if (world_session_ != nullptr) {
        physical_power_counter_ = world_session_->physical_power_counter();
    }
    clear_gameplay_session_state();
    game_state_.swap(candidate);
    update_menu_counts();
    if (next_playthrough) {
        world_motion_plan_.reset();
        world_move_continuation_.reset();
        load_transition_phase_ = LoadTransitionPhase::none;
        const bool started = start_scene(70, load_return_view_, std::nullopt, std::move(prepared_scene));
        if (started) {
            game_state_.ranger()->roles[0U].ever_joined = true;
        }
        if (replacing_scene) {
            clear_scene_exit_key_states_requested_ = true;
        }
        return started;
    }
    if (!start_world(load_return_view_, std::move(prepared))) {
        load_transition_phase_ = LoadTransitionPhase::none;
        return false;
    }
    if (replacing_scene) {
        clear_scene_exit_key_states_requested_ = true;
    }
    load_transition_phase_ = LoadTransitionPhase::first_black_present;
    begin_scene_effect(SceneEffectKind::present, 1U);
    return true;
}

bool LegacyGameRuntime::start_world(const LegacyGameView error_return_view,
    std::unique_ptr<world::WorldSession> prepared) {
    death_menu_.reset();
    scene_death_menu_active_ = false;
    scene_death_menu_presented_ = false;
    scene_request_.reset();
    battle_request_.reset();
    battle_transition_phase_ = BattleTransitionPhase::none;
    world_scene_transition_pending_ = false;
    world_scene_transition_presented_ = false;
    world_scene_return_pending_ = false;
    world_scene_return_presented_ = false;
    scene_session_.reset();
    battle_session_.reset();
    clear_scene_effect();
    world_step_processed_ = false;
    scene_direction_input_.reset();
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    auto* ranger = game_state_.ranger();
    const auto* snapshot = game_state_.snapshot();
    if (ranger == nullptr || snapshot == nullptr) {
        show_error("No game state is available for the world map", error_return_view);
        return false;
    }
    if (world_map_ == nullptr || !world_map_->valid()) {
        show_error("World map startup resources are unavailable", error_return_view);
        return false;
    }
    world_session_ = prepared ? std::move(prepared) : std::make_unique<world::WorldSession>(
        data_root_,
        *world_map_,
        *ranger,
        random_,
        startup_resources_.weather_sprites(),
        startup_resources_.palette(),
        snapshot->configuration,
        snapshot->playthrough);
    if (!world_session_->valid()) {
        show_error(world_session_->error(), error_return_view);
        world_session_.reset();
        return false;
    }
    world_session_->set_physical_power_counter(physical_power_counter_);
    game_menu_.set_context(ui::GameMenuContext::world);
    set_view(LegacyGameView::world, "world session started");
    diagnostics::log_info(
        "world session ready x=" + std::to_string(world_session_->world_x()) +
        " y=" + std::to_string(world_session_->world_y()) +
        " direction=" + std::string{world_direction_name(world_session_->direction())} +
        " frame=" + std::to_string(world_session_->player_frame()));
    return true;
}

bool LegacyGameRuntime::start_scene(
    const std::int16_t scene_id,
    const LegacyGameView error_return_view,
    const std::optional<scene::SceneEntryOverride> entry_override,
    std::unique_ptr<scene::SceneSession> prepared) {
    auto* snapshot = game_state_.snapshot();
    if (snapshot == nullptr) {
        show_error("No game state is available for the scene", error_return_view);
        return false;
    }
    if (world_session_ != nullptr) {
        physical_power_counter_ = world_session_->physical_power_counter();
        scene_entry_world_direction_ = world_session_->direction();
        snapshot->ranger.header.set_word(
            model::header_word::face_towards,
            static_cast<std::int16_t>(*scene_entry_world_direction_));
    }
    battle_session_.reset();
    battle_request_.reset();
    battle_transition_phase_ = BattleTransitionPhase::none;
    clear_scene_effect();
    scene_direction_input_.reset();
    scene_interact_requested_ = false;
    scene_ui_requested_ = false;
    scene_idle_skip_requested_ = false;
    scene_session_ = prepared ? std::move(prepared) : std::make_unique<scene::SceneSession>(
        data_root_,
        *snapshot,
        random_,
        scene_id,
        false,
        std::nullopt,
        periodic_counter_,
        entry_override,
        scene::SceneSessionContext::scene,
        startup_resources_.fixed_shadow_mask(),
        startup_resources_.shifted_shadow_mask(),
        movement_step_duration_ > std::chrono::nanoseconds::zero());
    scene_session_->set_battle_merge_rules(battle_merge_rules_);
    scene_session_->set_yes_no_prompt_style(yes_no_prompt_style_);
    if (!scene_session_->valid()) {
        show_error(scene_session_->error(), error_return_view);
        scene_session_.reset();
        return false;
    }
    scene_session_->set_physical_power_counter(physical_power_counter_);
    scene_session_->set_event_item_id(scene_event_item_id_);
    retained_scene_id_ = scene_session_->scene_id();
    world_menu_item_event_active_ = false;
    game_menu_.set_context(ui::GameMenuContext::scene);
    set_view(LegacyGameView::scene, "scene session started");
    diagnostics::log_info(
        "scene session ready id=" + std::to_string(scene_session_->scene_id()) +
        " x=" + std::to_string(scene_session_->scene_x()) +
        " y=" + std::to_string(scene_session_->scene_y()) +
        " frame=" + std::to_string(scene_session_->player_frame()));
    handle_scene_result(scene_session_->pending());
    return true;
}

bool LegacyGameRuntime::start_battle(
    const std::int16_t battle_id, const bool grant_experience,
    const std::int16_t merged_battle_id) {
    auto* ranger = game_state_.ranger();
    const auto* snapshot = game_state_.snapshot();
    if (ranger == nullptr || snapshot == nullptr || scene_session_ == nullptr) {
        show_error("No game state is available for battle", LegacyGameView::scene);
        return false;
    }
    battle_transition_phase_ = BattleTransitionPhase::none;
    clear_scene_effect();
    battle_session_ = std::make_unique<battle::BattleSession>(
        data_root_,
        *ranger,
        random_,
        battle_id,
        grant_experience,
        retained_battle_render_state_,
        &legacy_player_item_slot_,
        &legacy_battle_hp_cost_scale_,
        &legacy_battle_magic_slot_,
        snapshot->configuration,
        snapshot->playthrough,
        &startup_resources_.ranger(),
        merged_battle_id,
        battle_assist_);
    if (!battle_session_->valid()) {
        show_error(battle_session_->error(), LegacyGameView::scene);
        battle_session_.reset();
        return false;
    }
    scene_audio_commands_.push_back(scene::SceneAudioCommand{
        scene::SceneAudioCommand::Kind::prepare_music,
        battle_session_->data().music_id()});
    set_view(LegacyGameView::battle, "battle session started");
    begin_battle_transition_if_ready();
    diagnostics::log_info(
        "battle session ready id=" + std::to_string(battle_id) +
        " phase=" +
        (battle_session_->phase() == battle::BattleSessionPhase::party_selection
             ? std::string{"party_selection"}
             : std::string{"initial_fade_to_black"}));
    return true;
}

void LegacyGameRuntime::begin_battle_transition_if_ready() {
    if (battle_transition_phase_ != BattleTransitionPhase::none ||
        battle_session_ == nullptr ||
        battle_session_->phase() != battle::BattleSessionPhase::initial_fade_to_black) {
        return;
    }
    battle_transition_phase_ =
        BattleTransitionPhase::fade_to_black_before_initial_present;
    begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
    diagnostics::log_info(
        "battle pre-entry fade started id=" +
        std::to_string(battle_session_->battle_id()));
}

void LegacyGameRuntime::finish_battle_if_ready() {
    if (battle_transition_phase_ != BattleTransitionPhase::none ||
        battle_session_ == nullptr || !battle_session_->finished()) {
        return;
    }
    std::int16_t restore_music = 0;
    if (const auto* ranger = game_state_.ranger();
        ranger != nullptr && scene_session_ != nullptr &&
        scene_session_->scene_id() >= 0 &&
        static_cast<std::size_t>(scene_session_->scene_id()) <
            ranger->scenes.size()) {
        restore_music = ranger->scenes[static_cast<std::size_t>(
            scene_session_->scene_id())].word(
                model::scene_metadata_word::entrance_music);
        if (restore_music < 0) {
            restore_music = 0;
        }
    }
    scene_audio_commands_.push_back(scene::SceneAudioCommand{
        scene::SceneAudioCommand::Kind::prepare_music, restore_music});
    battle_transition_phase_ = BattleTransitionPhase::fade_to_black_after_complete;
    begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
    diagnostics::log_info(
        "battle post-completion fade started id=" +
        std::to_string(battle_session_->battle_id()));
}

void LegacyGameRuntime::complete_battle_after_fade() {
    if (battle_session_ == nullptr || !battle_session_->finished()) {
        return;
    }
    const auto battle_id = battle_session_->battle_id();
    const auto result = battle_session_->result();
    std::int16_t restore_music = 0;
    if (const auto* ranger = game_state_.ranger();
        ranger != nullptr && scene_session_ != nullptr && scene_session_->scene_id() >= 0 &&
        static_cast<std::size_t>(scene_session_->scene_id()) < ranger->scenes.size()) {
        restore_music = ranger->scenes[static_cast<std::size_t>(
            scene_session_->scene_id())].word(model::scene_metadata_word::entrance_music);
        if (restore_music < 0) {
            restore_music = 0;
        }
    }
    diagnostics::log_info(
        "battle runtime completion id=" + std::to_string(battle_id) +
        " result=" + std::to_string(static_cast<int>(result)) +
        " restore_music=" + std::to_string(restore_music));
    retained_battle_render_state_ = battle_session_->render_state();
    battle_session_.reset();
    battle_request_.reset();
    scene_audio_commands_.push_back(scene::SceneAudioCommand{
        scene::SceneAudioCommand::Kind::transition_music, restore_music});
    if (scene_session_ == nullptr) {
        show_error("No scene session is available after battle", LegacyGameView::world);
        return;
    }
    set_view(LegacyGameView::scene, "battle session completed");
    handle_scene_result(scene_session_->resume(
        result == battle::BattleStepResult::victory
            ? scene::SceneResponse::battle_victory
            : scene::SceneResponse::battle_defeat));
}

void LegacyGameRuntime::handle_scene_result(const scene::SceneStepResult& result) {
    diagnostics::log_info(
        "scene result kind=" + std::string{scene_step_name(result.kind)} +
        " scene=" + std::to_string(result.scene_id) +
        " x=" + std::to_string(result.scene_x) +
        " y=" + std::to_string(result.scene_y) +
        " battle=" + std::to_string(result.battle_id) +
        " wait_ticks=" + std::to_string(result.wait_ticks));
    if (scene_session_ != nullptr) {
        const auto input_reset = scene_session_->take_input_reset_request();
        if (input_reset != scene::SceneInputReset::none) {
            scene_input_reset_request_ = input_reset;
        }
        periodic_counter_ = scene_session_->periodic_counter();
        physical_power_counter_ = scene_session_->physical_power_counter();
        auto commands = scene_session_->take_audio_commands();
        scene_audio_commands_.insert(
            scene_audio_commands_.end(),
            std::make_move_iterator(commands.begin()),
            std::make_move_iterator(commands.end()));
        if (scene_session_->death_menu_active() && !scene_death_menu_active_) {
            death_menu_.reset();
            scene_death_menu_active_ = true;
            scene_death_menu_presented_ = false;
        }
    }
    switch (result.kind) {
    case scene::SceneStepKind::return_world: {
        if (result.save_slot >= 0 && result.save_slot <= 2) {
            pending_scene_load_slot_ = static_cast<std::uint8_t>(result.save_slot);
        }
        const auto teleport_target = std::exchange(pending_scene_teleport_, std::nullopt);
        const auto restored_direction = (!teleport_target.has_value() &&
                                         scene_entry_world_direction_.has_value())
            ? std::optional<world::WorldDirection>{
                  opposite_world_direction(*scene_entry_world_direction_)}
            : std::nullopt;
        scene_entry_world_direction_.reset();
        if (teleport_target.has_value()) {
            world_move_continuation_.reset();
        }
        if (scene_session_ != nullptr) {
            retained_scene_id_ = scene_session_->scene_id();
        }
        scene_session_.reset();
        world_menu_item_event_active_ = false;

        const auto retained_world = world_session_ != nullptr && world_map_ != nullptr;
        if (retained_world) {
            world_session_->set_physical_power_counter(physical_power_counter_);
            scene_request_.reset();
            battle_request_.reset();
            clear_scene_effect();
            world_step_processed_ = false;
            scene_direction_input_.reset();
            scene_interact_requested_ = false;
            scene_ui_requested_ = false;
            game_menu_.set_context(ui::GameMenuContext::world);
            set_view(LegacyGameView::world, "scene returned to retained world");
            if (restored_direction.has_value()) {
                world_session_->restore_direction_after_scene(*restored_direction);
            }
            world_scene_return_pending_ = true;
            world_scene_return_presented_ = false;
            clear_scene_effect();
        } else {
            world_move_continuation_.reset();
            if (start_world(LegacyGameView::scene)) {
                world_scene_return_pending_ = true;
                world_scene_return_presented_ = false;
            }
        }
        if (teleport_target.has_value() && world_session_ != nullptr) {
            const bool teleported = world_session_->teleport_near(
                teleport_target->entrance_x, teleport_target->entrance_y);
            if (!teleported) {
                diagnostics::log_warning(
                    "scene teleport target became unreachable on return entrance=" +
                    std::to_string(teleport_target->entrance_x) + "," +
                    std::to_string(teleport_target->entrance_y));
            }
            queued_motion_direction_.reset();
            deferred_motion_command_ = DeferredMotionCommand::none;
            scene_input_reset_request_ = scene::SceneInputReset::confirmation_group;
            clear_scene_exit_key_states_requested_ = true;
            clear_cheat_close_movement_states_requested_ = true;
        }
        break;
    }
    case scene::SceneStepKind::quit:
        clear_scene_exit_key_states_requested_ = true;
        clear_scene_effect();
        ending_complete_ = result.ending_complete;
        fade_music_on_exit_ = result.ending_complete;
        if (result.ending_complete && new_game_plus_configuration_.enabled) {
            title_menu_.show_completion_save_slots();
            refresh_completion_list(ui::save_list_page(title_menu_.slot_selection()));
            set_view(LegacyGameView::title, "choose completed playthrough save slot");
        } else {
            set_view(LegacyGameView::exited, "scene requested quit");
        }
        break;
    case scene::SceneStepKind::load_slot:
        if (result.save_slot >= 0 && result.save_slot <= 2) {
            pending_slot_ = static_cast<std::uint8_t>(result.save_slot);
            pending_io_ = PendingIo::load;
            pending_io_wait_presented_ = true;
            error_return_view_ = LegacyGameView::scene;
            perform_pending_io();
        }
        break;
    case scene::SceneStepKind::battle:
        battle_request_ = result.battle_id;
        static_cast<void>(start_battle(
            result.battle_id, result.battle_get_exp == 1, result.merged_battle_id));
        break;
    case scene::SceneStepKind::scripted_move:
        if (!start_scripted_scene_motion()) {
            show_error(
                "Unable to start deferred scripted scene movement",
                LegacyGameView::scene);
        }
        break;
    case scene::SceneStepKind::camera_pan:
        if (!start_camera_pan_motion()) {
            show_error(
                "Unable to start deferred camera pan movement",
                LegacyGameView::scene);
        }
        break;
    case scene::SceneStepKind::present:
        begin_scene_effect(SceneEffectKind::present, result.wait_ticks);
        break;
    case scene::SceneStepKind::fade_from_black:
        begin_scene_effect(
            SceneEffectKind::fade_from_black,
            result.wait_ticks,
            result.repeat_initial_fade_frame);
        break;
    case scene::SceneStepKind::fade_to_black:
        if (scene_session_ != nullptr && scene_session_->exit_transition_pending()) {
            clear_scene_exit_key_states_requested_ = true;
        }
        begin_scene_effect(SceneEffectKind::fade_to_black, result.wait_ticks);
        break;
    case scene::SceneStepKind::open_ui: {
        if (opening_settings_from_scene_) {
            opening_settings_from_scene_ = false;
            settings_return_view_ = LegacyGameView::scene;
            settings_menu_.open();
            set_view(LegacyGameView::settings, "open settings from scene");
            break;
        }
        if (opening_cheat_from_scene_) {
            opening_cheat_from_scene_ = false;
            enter_cheat_menu(LegacyGameView::scene);
            break;
        }
        if (opening_exit_confirm_from_scene_) {
            opening_exit_confirm_from_scene_ = false;
            exit_confirm_return_view_ = LegacyGameView::scene;
            exit_confirm_selection_ = 1U;
            set_view(LegacyGameView::exit_confirm, "open exit confirm from scene");
            break;
        }
        update_menu_counts();
        const auto return_view = world_menu_item_event_active_
            ? LegacyGameView::world
            : LegacyGameView::scene;
        if (world_menu_item_event_active_) {
            world_menu_item_event_active_ = false;
            scene_session_.reset();
        }
        game_menu_.set_context(
            return_view == LegacyGameView::world
                ? ui::GameMenuContext::world
                : ui::GameMenuContext::scene);
        game_menu_.show_main();
        menu_return_view_ = return_view;
        set_view(LegacyGameView::game_menu, "scene requested UI");
        break;
    }
    case scene::SceneStepKind::stay:
    case scene::SceneStepKind::moved:
        if (scene_leave_event_phase_ == SceneLeaveEventPhase::running) {
            scene_leave_event_phase_ = SceneLeaveEventPhase::fade_to_black;
            begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
        }
        break;
    case scene::SceneStepKind::question:
        scene_question_presented_ = false;
        break;
    case scene::SceneStepKind::death_menu:
        scene_death_menu_presented_ = false;
        break;
    case scene::SceneStepKind::shop:
        scene_shop_presented_ = false;
        break;
    case scene::SceneStepKind::scene_title:
        if (scene_session_ != nullptr) {
            handle_scene_result(
                scene_session_->resume(scene::SceneResponse::acknowledge));
        }
        break;
    case scene::SceneStepKind::dialogue:
    case scene::SceneStepKind::wait_key:
    case scene::SceneStepKind::load_menu:
    case scene::SceneStepKind::notice:
        break;
    }
}

bool LegacyGameRuntime::advance_scene_effect() {
    if (scene_effect_kind_ == SceneEffectKind::none) {
        return false;
    }
    if (!scene_effect_presented_) {
        return true;
    }
    if (scene_effect_kind_ == SceneEffectKind::present && scene_effect_wait_ticks_ > 1U) {
        --scene_effect_wait_ticks_;
        return true;
    }
    const auto fade_frame_count = scene_effect_kind_ == SceneEffectKind::fade_to_black
        ? render::kFadeToBlackFrameCount
        : render::kFadeFromBlackFrameCount +
            (scene_effect_repeat_initial_frame_ ? 1U : 0U);
    if (scene_effect_kind_ != SceneEffectKind::present &&
        scene_effect_frame_ + 1U < fade_frame_count) {
        ++scene_effect_frame_;
        scene_effect_presented_ = false;
        return true;
    }
    if (scene_effect_kind_ != SceneEffectKind::present && scene_effect_wait_ticks_ > 1U) {
        --scene_effect_wait_ticks_;
        return true;
    }
    clear_scene_effect();
    if (battle_transition_phase_ ==
        BattleTransitionPhase::fade_to_black_before_initial_present) {
        battle_transition_phase_ = BattleTransitionPhase::none;
        if (battle_session_ == nullptr) {
            battle_request_.reset();
            show_error("No battle session is available after entry fade", LegacyGameView::scene);
        } else if (!battle_session_->finish_initial_fade_to_black()) {
            const auto error = battle_session_->error();
            battle_session_.reset();
            battle_request_.reset();
            show_error(error, LegacyGameView::scene);
        }
    } else if (battle_transition_phase_ ==
               BattleTransitionPhase::fade_to_black_after_complete) {
        battle_transition_phase_ = BattleTransitionPhase::none;
        complete_battle_after_fade();
    } else if (pending_name_accept_) {
        pending_name_accept_ = false;
        auto* ranger = game_state_.ranger();
        if (ranger == nullptr) {
            show_error("No protagonist is available after name entry", LegacyGameView::title);
        } else {
            attribute_controller_ = std::make_unique<ui::NewGameAttributeController>(
                ranger->roles[0], random_);
            set_view(LegacyGameView::attributes, "name entry delay completed");
        }
    } else if (pending_new_game_wait_present_) {
        pending_new_game_wait_present_ = false;
        pending_new_game_scene_start_ = true;
        begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
    } else if (pending_new_game_scene_start_) {
        pending_new_game_scene_start_ = false;
        attribute_controller_.reset();
        update_menu_counts();
        const bool started = start_scene(
            70,
            LegacyGameView::title,
            scene::SceneEntryOverride{
                19, 20, scene::SceneDirection::right, 6890, 691});
        if (started && new_game_plus_configuration_.enabled) {
            game_state_.ranger()->roles[0U].ever_joined = true;
            game_state_.snapshot()->origin = model::SnapshotOrigin::new_game_plus;
        }
    } else if (title_startup_phase_ == TitleStartupPhase::fade_to_black) {
        title_startup_phase_ = TitleStartupPhase::black_menu_present;
        begin_scene_effect(SceneEffectKind::present, 1U);
    } else if (title_startup_phase_ == TitleStartupPhase::black_menu_present) {
        title_startup_phase_ = TitleStartupPhase::fade_from_black;
        begin_scene_effect(SceneEffectKind::fade_from_black, 1U);
    } else if (title_startup_phase_ == TitleStartupPhase::fade_from_black) {
        title_startup_phase_ = TitleStartupPhase::none;
    } else if (pending_title_result_.has_value()) {
        const auto result = *pending_title_result_;
        pending_title_result_.reset();
        if (result.command == ui::TitleCommand::start_new_game) {
            begin_new_game();
        } else if (result.command == ui::TitleCommand::load_slot) {
            pending_slot_ = result.slot;
            pending_load_autosave_ = result.is_autosave;
            pending_io_ = PendingIo::load;
            pending_io_wait_presented_ = false;
            error_return_view_ = LegacyGameView::title;
            title_menu_.show_please_wait();
        }
    } else if (load_transition_phase_ == LoadTransitionPhase::fade_to_black) {
        static_cast<void>(activate_pending_load());
    } else if (load_transition_phase_ == LoadTransitionPhase::first_black_present) {
        load_transition_phase_ = LoadTransitionPhase::second_black_present;
        begin_scene_effect(SceneEffectKind::present, 1U);
    } else if (load_transition_phase_ == LoadTransitionPhase::second_black_present) {
        load_transition_phase_ = LoadTransitionPhase::fade_from_black;
        begin_scene_effect(SceneEffectKind::fade_from_black, 1U);
    } else if (load_transition_phase_ == LoadTransitionPhase::fade_from_black) {
        load_transition_phase_ = LoadTransitionPhase::none;
        if (load_return_view_ == LegacyGameView::game_menu) {
            menu_return_view_ = LegacyGameView::world;
            game_menu_.set_context(ui::GameMenuContext::world);
            set_view(LegacyGameView::game_menu, "loaded world behind system menu");
        } else {
            return false;
        }
    } else if (leave_protagonist_notice_pending_) {
        leave_protagonist_notice_pending_ = false;
        game_menu_.show_notice(ui::GameMenuNotice::leave_protagonist);
        set_view(LegacyGameView::game_menu, "show protagonist leave notice");
    } else if (world_menu_event_phase_ == WorldMenuEventPhase::leave_pre_script_present) {
        if (world_menu_event_session_ == nullptr ||
            !world_menu_event_script_id_.has_value()) {
            world_menu_event_session_.reset();
            world_menu_event_script_id_.reset();
            world_menu_event_phase_ = WorldMenuEventPhase::none;
        } else {
            const auto script_id = *world_menu_event_script_id_;
            world_menu_event_script_id_.reset();
            world_menu_event_phase_ = WorldMenuEventPhase::running;
            handle_world_menu_event_result(
                world_menu_event_session_->begin_event(script_id));
        }
    } else if (scene_leave_event_phase_ == SceneLeaveEventPhase::pre_script_present) {
        if (scene_session_ == nullptr || !scene_leave_event_script_id_.has_value()) {
            scene_leave_event_script_id_.reset();
            scene_leave_event_phase_ = SceneLeaveEventPhase::none;
        } else {
            const auto script_id = *scene_leave_event_script_id_;
            scene_leave_event_script_id_.reset();
            scene_leave_event_phase_ = SceneLeaveEventPhase::running;
            handle_scene_result(scene_session_->begin_event(script_id));
        }
    } else if (world_menu_event_phase_ == WorldMenuEventPhase::leave_post_fade_to_black) {
        world_menu_event_session_.reset();
        world_menu_event_phase_ = WorldMenuEventPhase::leave_post_redraw_present;
        begin_scene_effect(SceneEffectKind::present, 1U);
    } else if (world_menu_event_phase_ == WorldMenuEventPhase::leave_post_redraw_present) {
        world_menu_event_phase_ = WorldMenuEventPhase::leave_post_fade_from_black;
        begin_scene_effect(SceneEffectKind::fade_from_black, 1U);
    } else if (world_menu_event_phase_ == WorldMenuEventPhase::leave_post_fade_from_black) {
        world_menu_event_phase_ = WorldMenuEventPhase::none;
        update_menu_counts();
        game_menu_.set_context(ui::GameMenuContext::world);
        game_menu_.show_main();
        set_view(LegacyGameView::game_menu, "leave-party event returned to world menu");
    } else if (scene_leave_event_phase_ == SceneLeaveEventPhase::fade_to_black) {
        scene_leave_event_phase_ = SceneLeaveEventPhase::redraw_present;
        begin_scene_effect(SceneEffectKind::present, 1U);
    } else if (scene_leave_event_phase_ == SceneLeaveEventPhase::redraw_present) {
        scene_leave_event_phase_ = SceneLeaveEventPhase::fade_from_black;
        begin_scene_effect(SceneEffectKind::fade_from_black, 1U);
    } else if (scene_leave_event_phase_ == SceneLeaveEventPhase::fade_from_black) {
        scene_leave_event_phase_ = SceneLeaveEventPhase::none;
        update_menu_counts();
        game_menu_.set_context(ui::GameMenuContext::scene);
        game_menu_.show_main();
        set_view(LegacyGameView::game_menu, "leave-party event returned to scene menu");
    } else if (world_menu_event_phase_ == WorldMenuEventPhase::present ||
               world_menu_event_phase_ == WorldMenuEventPhase::fade_to_black ||
               world_menu_event_phase_ == WorldMenuEventPhase::fade_from_black) {
        world_menu_event_phase_ = WorldMenuEventPhase::running;
        if (world_menu_event_session_ != nullptr) {
            handle_world_menu_event_result(
                world_menu_event_session_->resume(scene::SceneResponse::acknowledge));
        }
    } else if (world_scene_transition_pending_) {
        world_scene_transition_pending_ = false;
        world_scene_transition_presented_ = false;
        if (scene_request_.has_value()) {
            // Save while still standing outside the entrance on the world map.
            static_cast<void>(write_autosave("enter_scene"));
        }
        if (!scene_request_.has_value() ||
            !start_scene(*scene_request_, LegacyGameView::world)) {
            world_move_continuation_.reset();
        }
    } else if (world_scene_return_pending_) {
        world_scene_return_pending_ = false;
        world_scene_return_presented_ = false;
        const auto continuation = world_move_continuation_;
        world_move_continuation_.reset();
        if (continuation.has_value() && world_session_ != nullptr) {
            const auto resumed = world_session_->resume_move_after_scene(*continuation);
            diagnostics::log_info(
                "world move resumed after scene result=" +
                std::string{world_step_name(resumed.kind)} +
                " x=" + std::to_string(resumed.world_x) +
                " y=" + std::to_string(resumed.world_y) +
                " frame=" + std::to_string(world_session_->player_frame()));
            world_session_->periodic_tick();
            world_session_->idle_animation_tick();
        }
        if (pending_scene_load_slot_.has_value()) {
            pending_slot_ = *pending_scene_load_slot_;
            pending_scene_load_slot_.reset();
            pending_io_ = PendingIo::load;
            pending_io_wait_presented_ = true;
            error_return_view_ = LegacyGameView::world;
            framebuffer_.clear(render::legacy_color::black);
            perform_pending_io();
        }
    } else if (view_ == LegacyGameView::scene && scene_session_ != nullptr) {
        handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
    }
    return true;
}

void LegacyGameRuntime::begin_scene_effect(
    const SceneEffectKind kind,
    const std::uint16_t wait_ticks,
    const bool repeat_initial_fade_frame) {
    scene_effect_kind_ = kind;
    scene_effect_frame_ = 0U;
    scene_effect_wait_ticks_ = std::max<std::uint16_t>(wait_ticks, 1U);
    scene_effect_presented_ = false;
    scene_effect_repeat_initial_frame_ = repeat_initial_fade_frame;
}

void LegacyGameRuntime::clear_scene_effect() noexcept {
    scene_effect_kind_ = SceneEffectKind::none;
    scene_effect_frame_ = 0U;
    scene_effect_wait_ticks_ = 1U;
    scene_effect_presented_ = false;
    scene_effect_repeat_initial_frame_ = false;
}

std::vector<scene::SceneAudioCommand> LegacyGameRuntime::take_scene_audio_commands() {
    auto commands = std::move(scene_audio_commands_);
    scene_audio_commands_.clear();
    return commands;
}

std::vector<battle::BattleAudioCommand> LegacyGameRuntime::take_battle_audio_commands() {
    return battle_session_ != nullptr
        ? battle_session_->take_audio_commands()
        : std::vector<battle::BattleAudioCommand>{};
}

void LegacyGameRuntime::update_menu_counts() {
    const auto* ranger = game_state_.ranger();
    if (ranger == nullptr) {
        return;
    }
    std::uint8_t party_count = 1U;
    while (party_count < model::kTeamMemberCount &&
           ranger->header.team_member(party_count).value > 0) {
        ++party_count;
    }
    game_menu_.set_party_count(party_count);
    std::array<std::int64_t, 6U> medicine_abilities{};
    std::array<std::int64_t, 6U> detoxification_abilities{};
    for (std::uint8_t slot = 0U; slot < party_count; ++slot) {
        const auto role_id = ranger->header.team_member(slot).value;
        if (role_id < 0 || static_cast<std::size_t>(role_id) >= ranger->roles.size()) {
            continue;
        }
        const auto& role = ranger->roles[static_cast<std::size_t>(role_id)];
        medicine_abilities[slot] = role.word(model::role_word::medicine);
        detoxification_abilities[slot] = role.word(model::role_word::detoxification);
    }
    game_menu_.set_party_abilities(medicine_abilities, detoxification_abilities);

    std::array<std::int16_t, model::kInventoryCount> inventory_slots{};
    std::array<std::uint8_t, model::kInventoryCount> inventory_categories{};
    std::size_t inventory_count = 0U;
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        const auto item_id = ranger->header.inventory_item(slot).value;
        if (item_id < 0 || static_cast<std::size_t>(item_id) >= ranger->items.size()) {
            continue;
        }
        const auto& item = ranger->items[static_cast<std::size_t>(item_id)];
        const auto item_type = item.word(model::item_word::item_type);
        const auto equipment_type = item.word(model::item_word::equipment_type);
        // 分类编号与 kItemCategoryLabels 对齐：1藥品 2武器 3防具 4秘笈 5暗器 6其他 7天書。
        // 十四天书（物品144～157，原版为杂物）单独归入天書，不再列在其他。
        constexpr std::int16_t kFirstHeavenlyBook = 144;
        constexpr std::int16_t kLastHeavenlyBook = 157;
        inventory_categories[inventory_count] =
            item_id >= kFirstHeavenlyBook && item_id <= kLastHeavenlyBook ? std::uint8_t{7U}
            : item_type == 3 ? std::uint8_t{1U}
            : item_type == 1
                ? (equipment_type == 1 ? std::uint8_t{3U} : std::uint8_t{2U})
            : item_type == 2 ? std::uint8_t{4U}
            : item_type == 4 ? std::uint8_t{5U}
                             : std::uint8_t{6U};
        inventory_slots[inventory_count] = static_cast<std::int16_t>(slot);
        ++inventory_count;
    }
    game_menu_.set_inventory_slots(
        std::span<const std::int16_t>{inventory_slots}.first(inventory_count));
    game_menu_.set_inventory_categories(
        std::span<const std::uint8_t>{inventory_categories}.first(inventory_count));
}

void LegacyGameRuntime::refresh_autosave_entry() {
    autosave_entry_ = {};
    const auto loaded = persistence::load_autosave(
        save_root_path_, ordinary_slot_context());
    if (!loaded) {
        autosave_entry_.state = loaded.has_any_files
            ? ui::SaveListEntryState::damaged
            : ui::SaveListEntryState::empty;
        return;
    }
    const auto& protagonist = loaded.snapshot->ranger.roles.front();
    autosave_entry_.state = ui::SaveListEntryState::ready;
    autosave_entry_.playthrough = loaded.snapshot->playthrough;
    autosave_entry_.location = save_location(loaded.snapshot->ranger);
    if (loaded.format == persistence::OrdinarySaveFormat::toml) {
        const auto name = protagonist.legacy_name();
        autosave_entry_.protagonist_name = legacy_field(name, 0U, name.size());
        autosave_entry_.level = protagonist.level;
        autosave_entry_.saved_at = loaded.metadata.has_value()
            ? local_save_time(loaded.metadata->timestamp_utc)
            : std::string{"--"};
    } else {
        const auto name = protagonist.legacy_name();
        autosave_entry_.protagonist_name = legacy_field(name, 0U, name.size());
        autosave_entry_.level = protagonist.level;
        autosave_entry_.saved_at = save_timestamp(loaded.path);
    }
}

void LegacyGameRuntime::refresh_save_list(const std::uint16_t page) {
    if (page >= ui::kSaveListPageCount) {
        return;
    }
    refresh_autosave_entry();
    const auto first_slot = static_cast<std::uint16_t>(page * ui::kSaveListPageSize);
    for (std::size_t row = 0U; row < save_list_entries_.size(); ++row) {
        auto& entry = save_list_entries_[row];
        entry = {};
        entry.slot = static_cast<std::uint16_t>(first_slot + row);
        if (entry.slot >= ui::kSaveSlotCount) {
            entry.state = ui::SaveListEntryState::hidden;
            continue;
        }
        const auto selected = persistence::select_ordinary_slot(
            save_root_path_, save_slot(entry.slot), new_game_plus_configuration_.enabled);
        if (!selected) {
            entry.state = ui::SaveListEntryState::damaged;
            continue;
        }
        if (selected.format == persistence::OrdinarySaveFormat::toml) {
            const auto loaded = persistence::load_ordinary_slot(
                save_root_path_, save_slot(entry.slot), ordinary_slot_context());
            if (!loaded || !loaded.metadata || loaded.snapshot->ranger.roles.empty()) {
                entry.state = ui::SaveListEntryState::damaged;
                continue;
            }
            const auto& protagonist = loaded.snapshot->ranger.roles.front();
            const auto name = protagonist.legacy_name();
            entry.state = ui::SaveListEntryState::ready;
            entry.protagonist_name = legacy_field(name, 0U, name.size());
            entry.level = protagonist.level;
            entry.playthrough = loaded.snapshot->playthrough;
            entry.location = save_location(loaded.snapshot->ranger);
            entry.saved_at = local_save_time(loaded.metadata->timestamp_utc);
            continue;
        }
        const auto files = persistence::numbered_file_set(
            save_root_path_, save_slot(entry.slot));
        if (!files.has_value()) {
            entry.state = ui::SaveListEntryState::damaged;
            continue;
        }

        const std::array<std::filesystem::path, 3> group_paths{
            files->ranger_group,
            files->scene_map_group,
            files->scene_event_group,
        };
        bool any_file = false;
        bool all_files = true;
        bool query_failed = false;
        for (const auto& path : group_paths) {
            std::error_code error;
            const bool exists = std::filesystem::exists(path, error);
            if (error) {
                query_failed = true;
                all_files = false;
                continue;
            }
            any_file = any_file || exists;
            if (!exists || !std::filesystem::is_regular_file(path, error) || error) {
                query_failed = query_failed || static_cast<bool>(error);
                all_files = false;
            }
        }
        if (!any_file && !query_failed) {
            entry.state = ui::SaveListEntryState::empty;
            continue;
        }
        if (!all_files) {
            entry.state = ui::SaveListEntryState::damaged;
            continue;
        }

        auto loaded = persistence::load_numbered_slot_ranger(
            save_root_path_,
            save_slot(entry.slot),
            startup_resources_.ranger_index_bytes());
        if (!loaded || !loaded.ranger.has_value() || loaded.ranger->roles.empty()) {
            entry.state = ui::SaveListEntryState::damaged;
            continue;
        }
        const auto& protagonist = loaded.ranger->roles.front();
        entry.state = ui::SaveListEntryState::ready;
        entry.protagonist_name = legacy_field(
            protagonist.bytes,
            model::role_word::name_byte,
            model::role_word::name_bytes);
        entry.level = protagonist.word(model::role_word::level);
        entry.location = save_location(*loaded.ranger);
        entry.saved_at = save_timestamp(files->ranger_group);
    }
}

void LegacyGameRuntime::refresh_completion_list(const std::uint16_t page) {
    if (page >= ui::kSaveListPageCount || !new_game_plus_configuration_.enabled || !save_asset_fingerprints_) {
        return;
    }
    const persistence::TomlSnapshotContext context{
        startup_resources_.ranger(), *save_asset_fingerprints_, new_game_plus_configuration_};
    const auto first_slot = static_cast<std::uint16_t>(page * ui::kSaveListPageSize);
    for (std::size_t row = 0U; row < save_list_entries_.size(); ++row) {
        auto& entry = save_list_entries_[row];
        entry = {};
        entry.slot = static_cast<std::uint16_t>(first_slot + row);
        if (entry.slot >= ui::kSaveSlotCount) {
            entry.state = ui::SaveListEntryState::hidden;
            continue;
        }
        const auto loaded = persistence::load_toml_slot(
            save_root_path_, persistence::TomlSaveKind::completion, save_slot(entry.slot), context);
        if (!loaded) {
            entry.state = loaded.file_status == persistence::SaveFileStatus::not_found
                ? ui::SaveListEntryState::empty : ui::SaveListEntryState::damaged;
            continue;
        }
        const auto& actor = loaded.save->snapshot.ranger.roles[0U];
        const auto name = actor.legacy_name();
        entry.state = ui::SaveListEntryState::ready;
        entry.protagonist_name = legacy_field(name, 0U, name.size());
        entry.level = actor.level;
        entry.playthrough = loaded.save->snapshot.playthrough;
        entry.location = save_location(loaded.save->snapshot.ranger);
        entry.saved_at = local_save_time(loaded.save->metadata.timestamp_utc);
    }
}

bool LegacyGameRuntime::render_status_page_overlay(
    const std::span<const model::RoleState* const> roles,
    const std::size_t cursor,
    const std::uint8_t page,
    render::RgbaFramebuffer& framebuffer) {
    const auto* ranger = game_state_.ranger();
    const auto* snapshot = game_state_.snapshot();
    if (ranger == nullptr || snapshot == nullptr) {
        return false;
    }
    const auto limits = model::calculate_playthrough_limits(
        snapshot->configuration, snapshot->playthrough);
    if (!limits.has_value()) {
        return false;
    }
    if (game_menu_status_renderer_ == nullptr) {
        game_menu_status_renderer_ = std::make_unique<battle::BattleRenderer>(data_root_, 0);
    }
    if (!game_menu_status_renderer_->valid()) {
        return false;
    }
    if (!render_character_status_page(
            *game_menu_status_renderer_,
            modern_ui_renderer_,
            framebuffer_.palette(),
            *ranger,
            roles,
            cursor,
            page,
            *limits,
            framebuffer,
            snapshot->playthrough)) {
        // 状态页绘制失败只记录错误，不让渲染链把游戏杀掉。
        diagnostics::log_error(
            "character status page render failed cursor=" + std::to_string(cursor) +
            " page=" + std::to_string(page));
    }
    return true;
}

bool LegacyGameRuntime::render_character_status_view(render::RgbaFramebuffer& framebuffer) {
    const auto* ranger = game_state_.ranger();
    if (ranger == nullptr) {
        return false;
    }
    game_menu_.set_status_page_count(kCharacterStatusPageCount);
    std::array<const model::RoleState*, model::kTeamMemberCount> roles{};
    std::size_t count = 0U;
    for (const auto slot : game_menu_.party_options()) {
        if (slot >= model::kTeamMemberCount) {
            return false;
        }
        const auto role_id = ranger->header.team_member(slot).value;
        if (role_id < 0 || static_cast<std::size_t>(role_id) >= ranger->roles.size()) {
            return false;
        }
        roles[count++] = &ranger->roles[static_cast<std::size_t>(role_id)];
    }
    return render_status_page_overlay(
        std::span<const model::RoleState* const>{roles}.first(count),
        game_menu_.party_selection(),
        game_menu_.status_page(),
        framebuffer);
}

bool LegacyGameRuntime::render_item_page_overlay(
    const std::span<const std::int16_t> inventory_slots,
    const std::size_t cursor,
    const std::size_t scroll,
    const std::size_t visible_rows,
    const std::span<const std::uint8_t> tabs,
    const std::size_t active_tab,
    const std::u8string_view coordinate_text,
    render::RgbaFramebuffer& framebuffer,
    const std::u8string_view tab_hint) {
    const auto* ranger = game_state_.ranger();
    if (ranger == nullptr) {
        return false;
    }
    if (game_menu_status_renderer_ == nullptr) {
        game_menu_status_renderer_ = std::make_unique<battle::BattleRenderer>(data_root_, 0);
    }
    if (!game_menu_status_renderer_->valid()) {
        return false;
    }
    if (!render_item_list_page(
            *game_menu_status_renderer_,
            modern_ui_renderer_,
            framebuffer_.palette(),
            *ranger,
            ItemListPageView{
                inventory_slots,
                cursor,
                scroll,
                visible_rows,
                tabs,
                active_tab,
                coordinate_text,
                startup_resources_.original_maximum_hp(),
                startup_resources_.original_maximum_mp(),
                game_state_.snapshot() != nullptr ? game_state_.snapshot()->playthrough : 1,
                tab_hint},
            framebuffer)) {
        // 物品页绘制失败只记录错误，不让渲染链退出游戏。
        diagnostics::log_error("item list page render failed cursor=" + std::to_string(cursor));
    }
    return true;
}

bool LegacyGameRuntime::render_item_list_view(render::RgbaFramebuffer& framebuffer) {
    const auto* ranger = game_state_.ranger();
    if (ranger == nullptr) {
        return false;
    }
    static constexpr std::array<std::uint8_t, ui::kItemCategoryCount> kMenuItemTabs{
        0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U};
    auto coordinate_text = ui::coordinate_item_text(*ranger, game_menu_.context());
    if (const auto* snapshot = game_state_.snapshot(); snapshot != nullptr) {
        if (const auto location = wei_xiaobao_location_text(*snapshot); location.has_value()) {
            coordinate_text.push_back(u8'\n');
            coordinate_text.append(*location);
        }
    }
    return render_item_page_overlay(
        game_menu_.inventory_slots(),
        game_menu_.item_cursor(),
        game_menu_.item_scroll(),
        ui::kItemListVisibleRows,
        kMenuItemTabs,
        game_menu_.item_category_selection(),
        coordinate_text,
        framebuffer,
        kItemCategoryTabHint);
}

bool LegacyGameRuntime::render_battle_item_list_view(render::RgbaFramebuffer& framebuffer) {
    if (battle_session_ == nullptr) {
        return false;
    }
    const auto slots = battle_session_->player_item_list();
    return render_item_page_overlay(
        slots,
        battle_session_->player_item_cursor(),
        battle_session_->player_item_scroll(),
        battle::kBattleItemListVisibleRows,
        battle::kBattleItemTabs,
        battle_session_->player_item_tab(),
        {},
        framebuffer,
        kBattleItemTabHint);
}

bool LegacyGameRuntime::render_battle_character_status_view(
    render::RgbaFramebuffer& framebuffer) {
    if (battle_session_ == nullptr) {
        return false;
    }
    const auto roles = battle_session_->player_status_role_states();
    return render_status_page_overlay(
        roles,
        battle_session_->player_status_cursor(),
        battle_session_->player_status_page(),
        framebuffer);
}

bool LegacyGameRuntime::render_title_view() {
    const auto screen = title_menu_.screen();
    if (screen == ui::TitleScreen::load_slots ||
        screen == ui::TitleScreen::delete_confirmation) {
        return title_renderer_->render_background(framebuffer_);
    }
    return title_renderer_->render(title_menu_, framebuffer_);
}

void LegacyGameRuntime::set_view(
    const LegacyGameView view, const std::string_view reason) {
    if (view_ == view) {
        return;
    }
    diagnostics::log_info(
        "view " + std::string{view_name(view_)} + " -> " + std::string{view_name(view)} +
        " reason=" + std::string{reason});
    if (view != LegacyGameView::world && view != LegacyGameView::scene) {
        if (world_minimap_open_) {
            world_minimap_open_ = false;
            world_minimap_refresh_frames_ = 2;
        }
        world_minimap_teleport_confirm_.reset();
        clear_world_minimap_notice();
        authoritative_motion_.clear();
        motion_domain_ = NativeMotionDomain::none;
        world_motion_plan_.reset();
        scene_motion_plan_.reset();
        scene_motion_scripted_ = false;
        scene_motion_endpoint_waiting_ = false;
        queued_motion_direction_.reset();
        deferred_motion_command_ = DeferredMotionCommand::none;
        motion_tick_completed_ = false;
    }
    view_ = view;
}

void LegacyGameRuntime::show_error(
    std::string message, const LegacyGameView return_view) {
    diagnostics::log_error(
        "runtime error return_view=" + std::string{view_name(return_view)} +
        " message=" + message);
    show_legacy_error(legacy_ascii(message), return_view);
}

void LegacyGameRuntime::show_legacy_error(
    const std::span<const std::uint8_t> message,
    const LegacyGameView return_view) {
    if (return_view == LegacyGameView::title) {
        if (ending_complete_ && new_game_plus_configuration_.enabled) {
            title_menu_.show_completion_save_slots();
        } else if (title_menu_.screen() != ui::TitleScreen::inheritance_slots) {
            title_menu_.show_main();
        }
    }
    visible_error_.assign(message.begin(), message.end());
    error_return_view_ = return_view;
    set_view(LegacyGameView::error, "show legacy error");
}

void LegacyGameRuntime::handle_title_result(const ui::TitleResult result) {
    switch (result.command) {
    case ui::TitleCommand::none: break;
    case ui::TitleCommand::start_new_game:
    case ui::TitleCommand::load_slot:
        pending_title_result_ = result;
        begin_scene_effect(SceneEffectKind::present, 1U);
        break;
    case ui::TitleCommand::inherit_slot:
    case ui::TitleCommand::save_completion:
        pending_slot_ = result.slot;
        pending_io_ = result.command == ui::TitleCommand::inherit_slot ? PendingIo::inherit : PendingIo::save_completion;
        pending_io_wait_presented_ = false;
        error_return_view_ = LegacyGameView::title;
        title_menu_.show_please_wait();
        break;
    case ui::TitleCommand::finish_ending:
        exit_in_progress_ = true;
        set_view(LegacyGameView::exited, "completed playthrough save cancelled");
        break;
    case ui::TitleCommand::delete_slot: {
        if (result.is_autosave) {
            const auto deleted = persistence::delete_autosave(save_root_path_);
            if (!deleted) {
                show_error(
                    std::string{persistence::persistence_status_message(deleted.status)},
                    LegacyGameView::title);
                break;
            }
            remember_autosave_used(false);
            diagnostics::log_info("deleted autosave");
            refresh_save_list(ui::save_list_page(result.slot));
            break;
        }
        const auto deleted = persistence::delete_ordinary_slot(
            save_root_path_, save_slot(result.slot), new_game_plus_configuration_.enabled);
        if (!deleted) {
            show_error(
                std::string{persistence::persistence_status_message(deleted.status)},
                LegacyGameView::title);
            break;
        }
        diagnostics::log_info(
            "deleted save slot=" +
            std::to_string(static_cast<unsigned int>(result.slot) + 1U));
        refresh_save_list(ui::save_list_page(result.slot));
        break;
    }
    case ui::TitleCommand::exit_game:
        exit_in_progress_ = true;
        fade_music_on_exit_ = false;
        set_view(LegacyGameView::exited, "title exit");
        break;
    }
}

void LegacyGameRuntime::handle_death_menu_result(
    const ui::DeathMenuResult result) {
    switch (result.command) {
    case ui::DeathMenuCommand::none:
        break;
    case ui::DeathMenuCommand::load_slot:
        pending_slot_ = result.slot;
        pending_load_autosave_ = result.is_autosave;
        pending_io_ = PendingIo::load;
        pending_io_wait_presented_ = false;
        error_return_view_ = LegacyGameView::scene;
        break;
    case ui::DeathMenuCommand::delete_slot: {
        if (result.is_autosave) {
            const auto deleted = persistence::delete_autosave(save_root_path_);
            if (!deleted) {
                show_error(
                    std::string{persistence::persistence_status_message(deleted.status)},
                    LegacyGameView::scene);
                break;
            }
            remember_autosave_used(false);
            diagnostics::log_info("deleted death-menu autosave");
            refresh_save_list(ui::save_list_page(result.slot));
            break;
        }
        const auto deleted = persistence::delete_ordinary_slot(
            save_root_path_, save_slot(result.slot), new_game_plus_configuration_.enabled);
        if (!deleted) {
            show_error(
                std::string{persistence::persistence_status_message(deleted.status)},
                LegacyGameView::scene);
            break;
        }
        diagnostics::log_info(
            "deleted death-menu save slot=" +
            std::to_string(static_cast<unsigned int>(result.slot) + 1U));
        refresh_save_list(ui::save_list_page(result.slot));
        break;
    }
    case ui::DeathMenuCommand::exit_game:
        clear_scene_exit_key_states_requested_ = true;
        clear_scene_effect();
        exit_in_progress_ = true;
        fade_music_on_exit_ = false;
        scene_death_menu_active_ = false;
        set_view(LegacyGameView::exited, "death menu exit");
        break;
    }
}

void LegacyGameRuntime::handle_game_menu_result(const ui::GameMenuResult result) {
    switch (result.command) {
    case ui::GameMenuCommand::none:
        if (game_menu_.screen() == ui::GameMenuScreen::items ||
            game_menu_.screen() == ui::GameMenuScreen::main) {
            pending_menu_item_slot_.reset();
            pending_menu_item_id_.reset();
            pending_menu_item_role_.reset();
            pending_menu_item_effect_.reset();
        }
        break;
    case ui::GameMenuCommand::status:
        break;
    case ui::GameMenuCommand::medicine:
    case ui::GameMenuCommand::detoxification: {
        auto* ranger = game_state_.ranger();
        if (ranger == nullptr || result.slot >= model::kTeamMemberCount ||
            result.index >= model::kTeamMemberCount) {
            break;
        }
        const auto actor_role_id = ranger->header.team_member(result.slot).value;
        const auto target_role_id = ranger->header.team_member(result.index).value;
        std::optional<std::int64_t> amount;
        std::optional<std::int64_t> hurt_healed;
        if (result.command == ui::GameMenuCommand::medicine) {
            const auto* snapshot = game_state_.snapshot();
            const auto limits = snapshot == nullptr
                ? std::nullopt
                : model::calculate_playthrough_limits(snapshot->configuration, snapshot->playthrough);
            if (!limits.has_value()) {
                game_menu_.show_main();
                show_error("menu medicine playthrough configuration is invalid", LegacyGameView::game_menu);
                break;
            }
            std::int64_t healed = 0;
            amount = battle::apply_role_medicine_value(
                *ranger, actor_role_id, target_role_id, random_, *limits, &healed);
            hurt_healed = healed;
        } else {
            amount = battle::apply_role_detox_value(
                *ranger, actor_role_id, target_role_id, random_);
        }
        if (!amount.has_value()) {
            game_menu_.show_main();
            show_error("menu party treatment is invalid or overflows", LegacyGameView::game_menu);
            break;
        }
        game_menu_.complete_party_action(*amount, hurt_healed);
        break;
    }
    case ui::GameMenuCommand::items:
        handle_menu_item_result(result);
        break;
    case ui::GameMenuCommand::leave_party: {
        const auto* ranger = game_state_.ranger();
        if (ranger == nullptr || result.index >= model::kTeamMemberCount) {
            break;
        }
        const auto role_id = ranger->header.team_member(result.index).value;
        if (role_id == 0) {
            leave_protagonist_notice_pending_ = true;
            set_view(menu_return_view_, "present background before protagonist leave notice");
            begin_scene_effect(SceneEffectKind::present, 1U);
            break;
        }
        const auto entry = std::find(kLeavePartyRoles.begin(), kLeavePartyRoles.end(), role_id);
        if (entry == kLeavePartyRoles.end()) {
            break;
        }
        const auto script_id = static_cast<std::int16_t>(
            950 + 2 * std::distance(kLeavePartyRoles.begin(), entry));
        if (menu_return_view_ == LegacyGameView::world) {
            set_view(LegacyGameView::world, "run world leave-party event");
            if (!begin_world_leave_event(role_id)) {
                show_error("Failed to start leave-party event.", LegacyGameView::game_menu);
            }
        } else if (menu_return_view_ == LegacyGameView::scene && scene_session_ != nullptr) {
            scene_leave_event_script_id_ = script_id;
            scene_leave_event_phase_ = SceneLeaveEventPhase::pre_script_present;
            set_view(LegacyGameView::scene, "present scene before leave-party event");
            begin_scene_effect(SceneEffectKind::present, 1U);
        }
        break;
    }
    case ui::GameMenuCommand::resume: {
        const auto scene_pending_before = scene_session_ != nullptr
            ? std::string{scene_step_name(scene_session_->pending().kind)}
            : std::string{"null"};
        diagnostics::log_info(
            "game_menu resume menu_return_view=" +
            std::string{view_name(menu_return_view_)} +
            " set_view_target=" + std::string{view_name(menu_return_view_)} +
            " scene_pending_before=" + scene_pending_before);
        set_view(menu_return_view_, "resume from menu");
        if (menu_return_view_ == LegacyGameView::scene && scene_session_ != nullptr &&
            scene_session_->pending().kind == scene::SceneStepKind::open_ui) {
            handle_scene_result(scene_session_->resume(scene::SceneResponse::acknowledge));
        }
        const auto scene_pending_after = scene_session_ != nullptr
            ? std::string{scene_step_name(scene_session_->pending().kind)}
            : std::string{"null"};
        diagnostics::log_info(
            "game_menu resume done view_after=" + std::string{view_name(view_)} +
            " scene_pending_after=" + scene_pending_after);
        break;
    }
    case ui::GameMenuCommand::load_slot:
        pending_slot_ = result.slot;
        pending_load_autosave_ = result.is_autosave;
        pending_io_ = PendingIo::load;
        pending_io_wait_presented_ = false;
        error_return_view_ = LegacyGameView::game_menu;
        break;
    case ui::GameMenuCommand::save_slot:
        pending_slot_ = result.slot;
        pending_load_autosave_ = false;
        pending_io_ = PendingIo::save;
        pending_io_wait_presented_ = false;
        error_return_view_ = LegacyGameView::game_menu;
        break;
    case ui::GameMenuCommand::delete_slot: {
        if (result.is_autosave) {
            const auto deleted = persistence::delete_autosave(save_root_path_);
            if (!deleted) {
                show_error(
                    std::string{persistence::persistence_status_message(deleted.status)},
                    LegacyGameView::game_menu);
                break;
            }
            remember_autosave_used(false);
            diagnostics::log_info("deleted autosave");
            refresh_save_list(ui::save_list_page(result.slot));
            break;
        }
        const auto deleted = persistence::delete_ordinary_slot(
            save_root_path_, save_slot(result.slot), new_game_plus_configuration_.enabled);
        if (!deleted) {
            show_error(
                std::string{persistence::persistence_status_message(deleted.status)},
                LegacyGameView::game_menu);
            break;
        }
        diagnostics::log_info(
            "deleted save slot=" +
            std::to_string(static_cast<unsigned int>(result.slot) + 1U));
        refresh_save_list(ui::save_list_page(result.slot));
        break;
    }
    case ui::GameMenuCommand::exit_game:
        execute_confirmed_exit(ConfirmedExitAction::return_to_title);
        break;
    }
}

void LegacyGameRuntime::handle_menu_item_result(const ui::GameMenuResult result) {
    auto* ranger = game_state_.ranger();
    if (ranger == nullptr) {
        return;
    }
    const auto clear_pending = [this]() noexcept {
        pending_menu_item_slot_.reset();
        pending_menu_item_id_.reset();
        pending_menu_item_role_.reset();
        pending_menu_item_effect_.reset();
    };

    if (!pending_menu_item_slot_.has_value()) {
        if (result.index >= model::kInventoryCount) {
            return;
        }
        const auto item_id = ranger->header.inventory_item(result.index).value;
        if (item_id < 0 || static_cast<std::size_t>(item_id) >= ranger->items.size()) {
            return;
        }
        scene_event_item_id_ = item_id;
        if (scene_session_ != nullptr) {
            scene_session_->set_event_item_id(item_id);
        }
        const auto& item = ranger->items[static_cast<std::size_t>(item_id)];
        if (item.word(model::item_word::show_introduction) != 1) {
            game_menu_.show_items();
            return;
        }
        legacy_player_item_slot_ = static_cast<std::int16_t>(result.index);
        const auto item_type = item.word(model::item_word::item_type);
        if (item_type == 0) {
            clear_pending();
            if (menu_return_view_ == LegacyGameView::scene && scene_session_ != nullptr) {
                set_view(LegacyGameView::scene, "scene event item selected");
                handle_scene_result(scene_session_->use_menu_item(item_id));
            } else if (menu_return_view_ != LegacyGameView::world ||
                       !begin_world_menu_item_event(item_id)) {
                game_menu_.show_main();
            }
            return;
        }
        pending_menu_item_slot_ = result.index;
        pending_menu_item_id_ = item_id;
        if (item_type == 1) {
            game_menu_.begin_item_target_selection(ui::GameMenuItemTargetKind::equipment);
        } else if (item_type == 2) {
            if (item.word(model::item_word::user) >= 0) {
                game_menu_.show_item_confirmation(
                    ui::GameMenuItemConfirmation::practice_reassign);
            } else {
                game_menu_.begin_item_target_selection(ui::GameMenuItemTargetKind::practice);
            }
        } else if (item_type == 3) {
            game_menu_.begin_item_target_selection(ui::GameMenuItemTargetKind::consumable);
        } else {
            clear_pending();
            game_menu_.show_main();
        }
        return;
    }

    if (!pending_menu_item_id_.has_value() || result.slot >= model::kTeamMemberCount) {
        clear_pending();
        game_menu_.show_main();
        return;
    }
    const auto role_id = ranger->header.team_member(result.slot).value;
    const auto item_id = *pending_menu_item_id_;
    if (role_id < 0 || static_cast<std::size_t>(role_id) >= ranger->roles.size() ||
        item_id < 0 || static_cast<std::size_t>(item_id) >= ranger->items.size()) {
        clear_pending();
        game_menu_.show_main();
        return;
    }
    pending_menu_item_role_ = role_id;
    auto& role = ranger->roles[static_cast<std::size_t>(role_id)];
    const auto& item = ranger->items[static_cast<std::size_t>(item_id)];
    const auto item_type = item.word(model::item_word::item_type);
    if (item_type == 1) {
        if (!battle::role_meets_item_requirements(*ranger, role_id, item_id)) {
            game_menu_.show_notice(ui::GameMenuNotice::equipment_unsuitable);
            return;
        }
        (void)battle::equip_role_item(*ranger, role_id, item_id);
        clear_pending();
        update_menu_counts();
        game_menu_.show_items();
        return;
    }
    if (item_type == 2) {
        const auto magic_id = item.word(model::item_word::magic_id);
        bool known_magic = false;
        for (std::size_t slot = 0U; slot < model::role_word::magic_count; ++slot) {
            if (role.word(model::role_word::magic_id_begin + slot) == magic_id) {
                known_magic = true;
            }
        }
        const auto magic_full = game_state_.snapshot()->configuration.enabled
            ? std::ranges::all_of(role.magic_ids, [](const model::MagicId learned_magic) {
                return learned_magic.value > 0;
            })
            : role.magic_ids.back().value > 0;
        if (magic_id != -1 && magic_full && !known_magic) {
            game_menu_.show_notice(ui::GameMenuNotice::practice_magic_full);
            return;
        }
        if (!battle::role_meets_item_requirements(*ranger, role_id, item_id)) {
            game_menu_.show_notice(ui::GameMenuNotice::practice_unsuitable);
            return;
        }
        const auto record_item_id = item.word(model::item_word::id);
        if ((record_item_id == 78 || record_item_id == 93) &&
            role.word(model::role_word::sexual) == 0) {
            game_menu_.show_item_confirmation(
                ui::GameMenuItemConfirmation::practice_castration);
            return;
        }
        (void)battle::assign_role_practice_item(*ranger, role_id, item_id);
        clear_pending();
        update_menu_counts();
        game_menu_.show_items();
        return;
    }
    if (item_type == 3) {
        const auto* snapshot = game_state_.snapshot();
        const auto limits = snapshot == nullptr
            ? std::nullopt
            : model::calculate_playthrough_limits(snapshot->configuration, snapshot->playthrough);
        if (!limits.has_value()) {
            clear_pending();
            game_menu_.show_main();
            show_error("menu item playthrough configuration is invalid", LegacyGameView::game_menu);
            return;
        }
        auto effect = battle::apply_role_item_effect(
            *ranger, role_id, role_id, item_id, random_, *limits,
            startup_resources_.original_maximum_hp(), snapshot->configuration.enabled,
            startup_resources_.original_maximum_mp());
        if (!effect.has_value()) {
            clear_pending();
            game_menu_.show_main();
            show_error("menu item effect is invalid or overflows", LegacyGameView::game_menu);
            return;
        }
        if (effect.has_value() && effect->has_effect) {
            pending_menu_item_effect_ = *effect;
            game_menu_.show_item_effect();
        } else {
            clear_pending();
            game_menu_.show_items();
        }
        return;
    }
    clear_pending();
    game_menu_.show_main();
}

bool LegacyGameRuntime::begin_world_menu_item_event(const std::int16_t item_id) {
    auto* snapshot = game_state_.snapshot();
    if (snapshot == nullptr || world_session_ == nullptr || !retained_scene_id_.has_value()) {
        return false;
    }
    scene_session_ = std::make_unique<scene::SceneSession>(
        data_root_,
        *snapshot,
        random_,
        *retained_scene_id_,
        false,
        std::nullopt,
        periodic_counter_,
        std::nullopt,
        scene::SceneSessionContext::retained_scene_event,
        startup_resources_.fixed_shadow_mask(),
        startup_resources_.shifted_shadow_mask(),
        movement_step_duration_ > std::chrono::nanoseconds::zero());
    scene_session_->set_battle_merge_rules(battle_merge_rules_);
    scene_session_->set_yes_no_prompt_style(yes_no_prompt_style_);
    if (!scene_session_->valid()) {
        scene_session_.reset();
        return false;
    }
    scene_session_->set_physical_power_counter(physical_power_counter_);
    scene_session_->set_event_item_id(scene_event_item_id_);
    world_menu_item_event_active_ = true;
    set_view(LegacyGameView::scene, "world item event target ready");
    handle_scene_result(scene_session_->use_retained_menu_item(item_id));
    return true;
}

void LegacyGameRuntime::handle_menu_item_confirmation(
    const std::uint8_t translated_key) {
    if (!is_yes_no_key(translated_key)) {
        return;
    }
    const auto confirmation = game_menu_.item_confirmation();
    auto* ranger = game_state_.ranger();
    if (translated_key != input::legacy_key::yes || ranger == nullptr) {
        pending_menu_item_slot_.reset();
        pending_menu_item_id_.reset();
        pending_menu_item_role_.reset();
        pending_menu_item_effect_.reset();
        game_menu_.show_items();
        return;
    }
    if (confirmation == ui::GameMenuItemConfirmation::practice_reassign) {
        game_menu_.begin_item_target_selection(ui::GameMenuItemTargetKind::practice);
        return;
    }
    if (pending_menu_item_id_.has_value() && pending_menu_item_role_.has_value() &&
        *pending_menu_item_id_ >= 0 && *pending_menu_item_role_ >= 0 &&
        static_cast<std::size_t>(*pending_menu_item_id_) < ranger->items.size() &&
        static_cast<std::size_t>(*pending_menu_item_role_) < ranger->roles.size()) {
        auto& role = ranger->roles[static_cast<std::size_t>(*pending_menu_item_role_)];
        role.set_word(model::role_word::sexual, 2);
        (void)battle::assign_role_practice_item(
            *ranger, *pending_menu_item_role_, *pending_menu_item_id_);
    }
    pending_menu_item_slot_.reset();
    pending_menu_item_id_.reset();
    pending_menu_item_role_.reset();
    pending_menu_item_effect_.reset();
    update_menu_counts();
    game_menu_.show_items();
}

bool LegacyGameRuntime::begin_world_leave_event(const std::int16_t role_id) {
    auto* snapshot = game_state_.snapshot();
    const auto entry = std::find(kLeavePartyRoles.begin(), kLeavePartyRoles.end(), role_id);
    if (snapshot == nullptr || world_session_ == nullptr || entry == kLeavePartyRoles.end()) {
        return false;
    }
    const auto script_id = static_cast<std::int16_t>(
        950 + 2 * std::distance(kLeavePartyRoles.begin(), entry));
    clear_scene_effect();
    world_menu_event_session_ = std::make_unique<scene::SceneSession>(
        data_root_,
        *snapshot,
        random_,
        0,
        false,
        std::nullopt,
        periodic_counter_,
        std::nullopt,
        scene::SceneSessionContext::world_event_overlay,
        startup_resources_.fixed_shadow_mask(),
        startup_resources_.shifted_shadow_mask());
    world_menu_event_session_->set_battle_merge_rules(battle_merge_rules_);
    world_menu_event_session_->set_yes_no_prompt_style(yes_no_prompt_style_);
    if (!world_menu_event_session_->valid()) {
        world_menu_event_session_.reset();
        world_menu_event_phase_ = WorldMenuEventPhase::none;
        return false;
    }
    world_menu_event_session_->set_event_item_id(scene_event_item_id_);
    world_menu_event_script_id_ = script_id;
    world_menu_event_phase_ = WorldMenuEventPhase::leave_pre_script_present;
    begin_scene_effect(SceneEffectKind::present, 1U);
    return true;
}

void LegacyGameRuntime::handle_world_menu_event_result(
    const scene::SceneStepResult& result) {
    if (world_menu_event_session_ == nullptr) {
        world_menu_event_phase_ = WorldMenuEventPhase::none;
        return;
    }
    auto commands = world_menu_event_session_->take_audio_commands();
    scene_audio_commands_.insert(
        scene_audio_commands_.end(),
        std::make_move_iterator(commands.begin()),
        std::make_move_iterator(commands.end()));
    switch (result.kind) {
    case scene::SceneStepKind::question:
        scene_question_presented_ = false;
        world_menu_event_phase_ = WorldMenuEventPhase::running;
        break;
    case scene::SceneStepKind::dialogue:
    case scene::SceneStepKind::notice:
    case scene::SceneStepKind::wait_key:
        world_menu_event_phase_ = WorldMenuEventPhase::running;
        break;
    case scene::SceneStepKind::present:
        world_menu_event_phase_ = WorldMenuEventPhase::present;
        begin_scene_effect(SceneEffectKind::present, result.wait_ticks);
        break;
    case scene::SceneStepKind::fade_to_black:
        world_menu_event_phase_ = WorldMenuEventPhase::fade_to_black;
        begin_scene_effect(SceneEffectKind::fade_to_black, result.wait_ticks);
        break;
    case scene::SceneStepKind::fade_from_black:
        world_menu_event_phase_ = WorldMenuEventPhase::fade_from_black;
        begin_scene_effect(SceneEffectKind::fade_from_black, result.wait_ticks);
        break;
    case scene::SceneStepKind::stay:
    case scene::SceneStepKind::moved:
    case scene::SceneStepKind::return_world:
        periodic_counter_ = world_menu_event_session_->periodic_counter();
        world_menu_event_phase_ = WorldMenuEventPhase::leave_post_fade_to_black;
        update_menu_counts();
        begin_scene_effect(SceneEffectKind::fade_to_black, 1U);
        break;
    default:
        world_menu_event_session_.reset();
        world_menu_event_phase_ = WorldMenuEventPhase::none;
        break;
    }
}

}  // namespace openlegend::app
