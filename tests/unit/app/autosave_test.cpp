#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/asset_fingerprints.hpp"
#include "openlegend/persistence/autosave.hpp"
#include "openlegend/persistence/ordinary_slot.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/persistence/toml_slot.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/save_list_renderer.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "openlegend/world/world_map.hpp"
#include "test_support.hpp"

namespace openlegend::app {

struct LegacyGameRuntimeTestAccess {
    static void finish_title_startup(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256 &&
             runtime.title_startup_phase_ != LegacyGameRuntime::TitleStartupPhase::none;
             ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void finish_title_confirmation(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 32 && runtime.pending_title_result_.has_value(); ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void finish_load_transition(
        LegacyGameRuntime& runtime, const LegacyGameView expected) {
        for (int i = 0; i < 256 && runtime.view_ != expected; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
        for (int i = 0; i < 256 &&
             runtime.load_transition_phase_ != LegacyGameRuntime::LoadTransitionPhase::none;
             ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        finish_title_startup(runtime);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static bool start_scene(LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        return runtime.start_scene(scene_id, LegacyGameView::world);
    }

    static bool start_battle(LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) {
        runtime.set_view(view, "test set view");
    }

    static void set_menu_return_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.menu_return_view_ = view;
    }

    static void set_settings_return_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.settings_return_view_ = view;
    }

    static void set_cheat_return_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.cheat_return_view_ = view;
    }

    static void set_exit_confirm_return_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.exit_confirm_return_view_ = view;
    }

    static void set_exit_confirm_mode_exit_program(LegacyGameRuntime& runtime) noexcept {
        runtime.exit_confirm_mode_ = LegacyGameRuntime::ExitConfirmMode::exit_program;
        runtime.exit_confirm_selection_ = 1U;
    }

    static void set_exit_confirm_mode_autosave_failed(LegacyGameRuntime& runtime) noexcept {
        runtime.exit_confirm_mode_ = LegacyGameRuntime::ExitConfirmMode::autosave_failed;
        runtime.exit_confirm_selection_ = 1U;
    }

    static void trigger_game_menu_exit(LegacyGameRuntime& runtime) {
        runtime.handle_game_menu_result(
            ui::GameMenuResult{ui::GameMenuCommand::exit_game, 0U, 0U});
    }

    static void trigger_title_exit(LegacyGameRuntime& runtime) {
        runtime.handle_title_result(
            ui::TitleResult{ui::TitleCommand::exit_game, 0U});
    }

    static void remember_save_slot(LegacyGameRuntime& runtime, const std::uint16_t slot) {
        runtime.remember_save_slot(slot);
    }

    static void set_pending_io(LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.pending_io_ = active
            ? LegacyGameRuntime::PendingIo::save
            : LegacyGameRuntime::PendingIo::none;
    }

    static void set_world_menu_item_event_active(LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.world_menu_item_event_active_ = active;
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection direction) {
        return runtime.start_world_motion(direction);
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static const world::WorldMapData* world_map(const LegacyGameRuntime& runtime) noexcept {
        return runtime.world_map_.get();
    }

    static ui::TitleMenuController& title_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_;
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::DeathMenuController& death_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.death_menu_;
    }

    static const ui::SaveListEntry& autosave_entry(const LegacyGameRuntime& runtime) noexcept {
        return runtime.autosave_entry_;
    }

    static void refresh_autosave(LegacyGameRuntime& runtime) {
        runtime.refresh_autosave_entry();
    }

    static void set_death_menu_active(LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.scene_death_menu_active_ = active;
    }

    static void set_death_menu_presented(LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.scene_death_menu_presented_ = presented;
    }

    static persistence::OrdinarySlotContext ordinary_context(const LegacyGameRuntime& runtime) {
        return runtime.ordinary_slot_context();
    }

    static void set_new_game_scene_start(LegacyGameRuntime& runtime) noexcept {
        runtime.pending_new_game_scene_start_ = true;
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::present, 1U);
        runtime.scene_effect_presented_ = true;
    }

    static void step_to_world_entrance(LegacyGameRuntime& runtime,
        const world::WorldDirection dir, const int src_x, const int src_y) {
        auto* ranger = runtime.game_state_.ranger();
        ranger->header.set_word(model::header_word::in_ship, 0);
        ranger->header.set_word(model::header_word::main_map_x, static_cast<std::int16_t>(src_x));
        ranger->header.set_word(model::header_word::main_map_y, static_cast<std::int16_t>(src_y));
        ranger->header.set_word(model::header_word::face_towards, static_cast<std::int16_t>(dir));
        OL_CHECK(runtime.start_world(LegacyGameView::title));
        runtime.clear_scene_effect();
        static_cast<void>(runtime.start_world_motion(dir));
        for (int i = 0; i < 128 && runtime.world_scene_transition_pending_; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
    }

    static void set_world_position(LegacyGameRuntime& runtime, const int x, const int y,
        const world::WorldDirection dir) {
        auto* ranger = runtime.game_state_.ranger();
        OL_CHECK(ranger != nullptr);
        if (ranger == nullptr) {
            return;
        }
        ranger->header.set_word(model::header_word::in_ship, 0);
        ranger->header.set_word(model::header_word::main_map_x, static_cast<std::int16_t>(x));
        ranger->header.set_word(model::header_word::main_map_y, static_cast<std::int16_t>(y));
        ranger->header.set_word(model::header_word::face_towards, static_cast<std::int16_t>(dir));
        OL_CHECK(runtime.start_world(LegacyGameView::title));
        runtime.clear_scene_effect();
    }

    static bool render_save_list_for_test(LegacyGameRuntime& runtime,
        const ui::SaveListMode mode,
        const std::uint16_t selection,
        const std::span<const ui::SaveListEntry> entries,
        const ui::SaveListEntry* autosave_entry,
        const bool autosave_selected,
        render::RgbaFramebuffer& overlay,
        const text::YesNoPromptStyle style) {
        return runtime.save_list_renderer_.render(
            mode, selection, entries, runtime.framebuffer_.palette(),
            runtime.modern_ui_renderer_, overlay, style, autosave_entry, autosave_selected);
    }

    static bool render_delete_confirm_for_test(LegacyGameRuntime& runtime,
        render::RgbaFramebuffer& overlay,
        const text::YesNoPromptStyle style,
        const bool is_autosave) {
        return runtime.save_list_renderer_.render_delete_confirmation(
            0U, runtime.framebuffer_.palette(), runtime.modern_ui_renderer_,
            overlay, style, is_autosave);
    }

    static ui::SaveListEntry make_ready_entry(const std::uint16_t slot,
        const std::int64_t level, const std::string& saved_at) {
        ui::SaveListEntry entry;
        entry.slot = slot;
        entry.state = ui::SaveListEntryState::ready;
        const auto name = text::encode_big5(u8"小蝦米");
        if (name.has_value()) {
            entry.protagonist_name = *name;
        }
        entry.level = level;
        entry.playthrough = 1;
        entry.location.append_utf8(u8"河洛客棧");
        entry.saved_at = saved_at;
        return entry;
    }

    static const std::array<ui::SaveListEntry, ui::kSaveListPageSize>&
    save_list_entries(const LegacyGameRuntime& runtime) noexcept {
        return runtime.save_list_entries_;
    }

    static bool render_exit_confirm(LegacyGameRuntime& runtime, render::RgbaFramebuffer& overlay) {
        return runtime.render_modern_ui(overlay);
    }
};

}  // namespace openlegend::app

namespace {

using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
namespace fs = std::filesystem;
namespace p = openlegend::persistence;
namespace lk = openlegend::input::legacy_key;

NODISCARD std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

NODISCARD std::vector<std::pair<std::string, std::vector<std::uint8_t>>>
snapshot_formal_saves(const fs::path& save_root) {
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> result;
    if (!fs::exists(save_root)) {
        return result;
    }
    for (const auto& entry : fs::recursive_directory_iterator(save_root)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto rel = fs::relative(entry.path(), save_root).generic_string();
        if (rel == "autosave" || rel.starts_with("autosave/")) {
            continue;
        }
        result.emplace_back(rel, read_bytes(entry.path()));
    }
    std::ranges::sort(result, {}, &std::pair<std::string, std::vector<std::uint8_t>>::first);
    return result;
}

void write_config_file(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out << content;
}

void write_ppm_composited(
    const fs::path& path,
    const openlegend::render::IndexedFramebuffer& base,
    const openlegend::render::RgbaFramebuffer& overlay,
    const int scale = 1) {
    fs::create_directories(path.parent_path());
    const int w = base.pixel_width();
    const int h = base.pixel_height();
    const int ow = w * scale;
    const int oh = h * scale;
    std::ofstream out{path, std::ios::binary};
    out << "P6\n" << ow << " " << oh << "\n255\n";
    const auto& pal = base.palette();
    const auto idx_px = base.pixels();
    const auto ov_px = overlay.pixels();
    for (int y = 0; y < oh; ++y) {
        const int sy = y / scale;
        for (int x = 0; x < ow; ++x) {
            const int sx = x / scale;
            const auto& c = pal[idx_px[static_cast<std::size_t>(sy * w + sx)]];
            const unsigned br = (static_cast<unsigned>(c.red) * 255U) / 63U;
            const unsigned bg = (static_cast<unsigned>(c.green) * 255U) / 63U;
            const unsigned bb = (static_cast<unsigned>(c.blue) * 255U) / 63U;
            const auto off = static_cast<std::size_t>((sy * w + sx) * 4);
            const unsigned or_ = ov_px[off + 0U];
            const unsigned og = ov_px[off + 1U];
            const unsigned ob = ov_px[off + 2U];
            const unsigned oa = ov_px[off + 3U];
            out.put(static_cast<char>((or_ * oa + br * (255U - oa)) / 255U));
            out.put(static_cast<char>((og * oa + bg * (255U - oa)) / 255U));
            out.put(static_cast<char>((ob * oa + bb * (255U - oa)) / 255U));
        }
    }
}

void write_ppm_indexed(
    const fs::path& path,
    const openlegend::render::IndexedFramebuffer& base,
    const int scale = 1) {
    fs::create_directories(path.parent_path());
    const int w = base.pixel_width();
    const int h = base.pixel_height();
    const int ow = w * scale;
    const int oh = h * scale;
    std::ofstream out{path, std::ios::binary};
    out << "P6\n" << ow << " " << oh << "\n255\n";
    const auto& pal = base.palette();
    const auto idx_px = base.pixels();
    for (int y = 0; y < oh; ++y) {
        const int sy = y / scale;
        for (int x = 0; x < ow; ++x) {
            const int sx = x / scale;
            const auto& c = pal[idx_px[static_cast<std::size_t>(sy * w + sx)]];
            out.put(static_cast<char>((static_cast<unsigned>(c.red) * 255U) / 63U));
            out.put(static_cast<char>((static_cast<unsigned>(c.green) * 255U) / 63U));
            out.put(static_cast<char>((static_cast<unsigned>(c.blue) * 255U) / 63U));
        }
    }
}

void test_persistence_legacy_and_ngplus_roundtrip_and_failures(const fs::path& data_root) {
    const auto save_root = fs::temp_directory_path() / "openlegend_autosave_persistence";
    fs::remove_all(save_root);
    fs::create_directories(save_root);

    const auto baseline = p::load_baseline(data_root);
    const auto ranger_index = p::load_baseline_ranger(data_root);
    const auto fps = p::fingerprint_new_game_plus_assets(data_root);
    OL_CHECK(baseline && ranger_index && fps);
    if (!baseline || !ranger_index || !fps) {
        fs::remove_all(save_root);
        return;
    }

    // Legacy formal slot 1 must remain byte-for-byte untouched.
    openlegend::model::NewGamePlusConfiguration legacy_cfg{};
    openlegend::model::RuntimeGameState legacy_state;
    OL_CHECK(legacy_state.import_snapshot(*baseline.snapshot, legacy_cfg, nullptr));
    auto formal_snap = *legacy_state.snapshot();
    formal_snap.ranger.header.set_word(openlegend::model::header_word::main_map_x, 355);
    formal_snap.ranger.header.set_word(openlegend::model::header_word::main_map_y, 234);
    const p::OrdinarySlotContext legacy_ctx{
        baseline.snapshot->ranger, ranger_index.index_bytes, legacy_cfg, nullptr};
    OL_CHECK(p::write_ordinary_slot(save_root, p::SaveSlot::one, formal_snap, legacy_ctx, {}));
    const auto formal_before = snapshot_formal_saves(save_root);

    auto snap_v1 = formal_snap;
    snap_v1.ranger.header.set_word(openlegend::model::header_word::main_map_x, 300);
    snap_v1.ranger.header.set_word(openlegend::model::header_word::main_map_y, 200);
    snap_v1.ranger.header.set_word(openlegend::model::header_word::face_towards, 2);
    auto snap_v2 = formal_snap;
    snap_v2.ranger.header.set_word(openlegend::model::header_word::main_map_x, 310);
    snap_v2.ranger.header.set_word(openlegend::model::header_word::main_map_y, 210);
    snap_v2.ranger.header.set_word(openlegend::model::header_word::face_towards, 1);
    auto snap_v3 = formal_snap;
    snap_v3.ranger.header.set_word(openlegend::model::header_word::main_map_x, 320);
    snap_v3.ranger.header.set_word(openlegend::model::header_word::main_map_y, 220);

    // Empty load reports no files.
    const auto empty = p::load_autosave(save_root, legacy_ctx);
    OL_CHECK(!empty);
    OL_CHECK(!empty.has_any_files);

    // First write populates current/.
    OL_CHECK(p::write_autosave(save_root, snap_v1, legacy_ctx, {}));
    auto loaded = p::load_autosave(save_root, legacy_ctx);
    OL_CHECK(loaded && loaded.source == p::AutosaveSource::current);
    OL_CHECK(!loaded.fell_back_to_previous);
    OL_CHECK(loaded.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 300);

    // Second write rotates v1 -> previous/, v2 -> current/.
    OL_CHECK(p::write_autosave(save_root, snap_v2, legacy_ctx, {}));
    loaded = p::load_autosave(save_root, legacy_ctx);
    OL_CHECK(loaded && loaded.source == p::AutosaveSource::current);
    OL_CHECK(loaded.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 310);

    // All 5 injected failure steps must preserve current=v2 and previous=v1.
    for (const auto step : {
             p::AutosaveFailureStep::write_staging,
             p::AutosaveFailureStep::verify_staging,
             p::AutosaveFailureStep::backup_previous,
             p::AutosaveFailureStep::rotate_current_to_previous,
             p::AutosaveFailureStep::promote_staging_to_current,
         }) {
        p::ScopedAutosaveStepFailure fail{step};
        const auto res = p::write_autosave(save_root, snap_v3, legacy_ctx, {});
        OL_CHECK(!res);
        const auto cur = p::load_ordinary_slot(
            p::autosave_current_directory(save_root), p::SaveSlot::one, legacy_ctx);
        const auto prev = p::load_ordinary_slot(
            p::autosave_previous_directory(save_root), p::SaveSlot::one, legacy_ctx);
        OL_CHECK(cur && cur.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 310);
        OL_CHECK(prev && prev.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 300);
        OL_CHECK(!fs::exists(p::autosave_directory(save_root) / "staging"));
        OL_CHECK(!fs::exists(p::autosave_directory(save_root) / "previous.old"));
    }

    // Corrupt current R1.GRP -> falls back to valid previous (v1).
    {
        std::ofstream bad{p::autosave_current_directory(save_root) / "R1.GRP",
            std::ios::binary | std::ios::trunc};
        bad << "corrupt";
    }
    loaded = p::load_autosave(save_root, legacy_ctx);
    OL_CHECK(loaded && loaded.source == p::AutosaveSource::previous);
    OL_CHECK(loaded.fell_back_to_previous);
    OL_CHECK(loaded.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 300);

    // Corrupt previous S1.GRP too -> both damaged (has_any_files == true).
    {
        std::ofstream bad{p::autosave_previous_directory(save_root) / "S1.GRP",
            std::ios::binary | std::ios::trunc};
        bad << "corrupt";
    }
    loaded = p::load_autosave(save_root, legacy_ctx);
    OL_CHECK(!loaded);
    OL_CHECK(loaded.has_any_files);

    // Delete removes both current and previous, leaving formal slot untouched.
    OL_CHECK(p::delete_autosave(save_root));
    OL_CHECK(!fs::exists(p::autosave_current_directory(save_root)));
    OL_CHECK(!fs::exists(p::autosave_previous_directory(save_root)));
    OL_CHECK(snapshot_formal_saves(save_root) == formal_before);

    // NG+ TOML round-trip + corrupt fallback.
    openlegend::model::NewGamePlusConfiguration ng_cfg{};
    ng_cfg.enabled = true;
    openlegend::model::RuntimeGameState ng_state;
    OL_CHECK(ng_state.import_snapshot(*baseline.snapshot, ng_cfg, &baseline.snapshot->ranger));
    auto ng_v1 = *ng_state.snapshot();
    ng_v1.ranger.roles[0U].attack = 71;
    auto ng_v2 = ng_v1;
    ng_v2.ranger.roles[0U].attack = 88;
    const p::OrdinarySlotContext ng_ctx{
        baseline.snapshot->ranger, ranger_index.index_bytes, ng_cfg, &*fps.fingerprints};
    OL_CHECK(p::write_autosave(save_root, ng_v1, ng_ctx, "2026-12-24T12:00:00Z"));
    OL_CHECK(p::write_autosave(save_root, ng_v2, ng_ctx, "2026-12-24T12:05:00Z"));
    loaded = p::load_autosave(save_root, ng_ctx);
    OL_CHECK(loaded && loaded.format == p::OrdinarySaveFormat::toml);
    OL_CHECK(loaded.source == p::AutosaveSource::current);
    OL_CHECK(loaded.snapshot->ranger.roles[0U].attack == 88);
    {
        std::ofstream bad{p::autosave_current_directory(save_root) / "ngplus" / "001.toml",
            std::ios::binary | std::ios::trunc};
        bad << "not valid toml [[[";
    }
    loaded = p::load_autosave(save_root, ng_ctx);
    OL_CHECK(loaded && loaded.source == p::AutosaveSource::previous);
    OL_CHECK(loaded.fell_back_to_previous);
    OL_CHECK(loaded.snapshot->ranger.roles[0U].attack == 71);
    OL_CHECK(snapshot_formal_saves(save_root) == formal_before);

    fs::remove_all(save_root);
}

void test_triggers_forbidden_states_and_enter_scene(const fs::path& data_root) {
    const auto save_root = fs::temp_directory_path() / "openlegend_autosave_triggers";
    fs::remove_all(save_root);
    fs::create_directories(save_root);
    const auto cfg_path = save_root / "openlegend.default.toml";
    write_config_file(cfg_path, "[mods.\"mods/original.toml\"]\nlast_slot = 0\n");

    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320},
        openlegend::input::NameInputMethod::legacy, std::chrono::milliseconds{55}};
    OL_CHECK(runtime.valid());
    runtime.set_save_slot_memory(0U, cfg_path, "mods/original.toml", false);
    Access::finish_title_startup(runtime);

    // Title forbidden.
    OL_CHECK(!runtime.can_autosave_now());
    OL_CHECK(!runtime.handle_will_enter_background());

    // Name entry & new-game direct scene 70 forbidden.
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_new_game_scene_start(runtime);
    runtime.advance();
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    OL_CHECK(!runtime.can_autosave_now());
    OL_CHECK(!runtime.write_autosave("new_game_scene"));
    OL_CHECK(!fs::exists(p::autosave_current_directory(save_root)));

    // World idle allowed.
    Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
    OL_CHECK(runtime.can_autosave_now());
    OL_CHECK(runtime.write_autosave("world_idle"));

    // Mid-step saves last completed tile.
    auto walk_dir = openlegend::world::WorldDirection::up;
    for (const auto d : {
             openlegend::world::WorldDirection::up,
             openlegend::world::WorldDirection::left,
             openlegend::world::WorldDirection::right,
             openlegend::world::WorldDirection::down,
         }) {
        if (Access::world_session(runtime)->can_step(d)) {
            walk_dir = d;
            break;
        }
    }
    OL_CHECK(Access::start_world_motion(runtime, walk_dir));
    OL_CHECK(runtime.motion_active());
    OL_CHECK(runtime.can_autosave_now());
    OL_CHECK(runtime.handle_will_enter_background());
    auto loaded = p::load_autosave(save_root, Access::ordinary_context(runtime));
    OL_CHECK(loaded && loaded.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == 355);
    OL_CHECK(loaded.snapshot->ranger.header.word(openlegend::model::header_word::main_map_y) == 234);

    // Allowed world-opened overlays: minimap, game_menu, settings, cheat_menu, exit_confirm.
    Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
    runtime.toggle_world_minimap();
    OL_CHECK(runtime.can_autosave_now());
    runtime.toggle_world_minimap();

    Access::set_menu_return_view(runtime, LegacyGameView::world);
    Access::set_view(runtime, LegacyGameView::game_menu);
    OL_CHECK(runtime.can_autosave_now());
    Access::set_settings_return_view(runtime, LegacyGameView::world);
    Access::set_view(runtime, LegacyGameView::settings);
    OL_CHECK(runtime.can_autosave_now());
    Access::set_cheat_return_view(runtime, LegacyGameView::world);
    Access::set_view(runtime, LegacyGameView::cheat_menu);
    OL_CHECK(runtime.can_autosave_now());
    Access::set_exit_confirm_return_view(runtime, LegacyGameView::world);
    Access::set_view(runtime, LegacyGameView::exit_confirm);
    OL_CHECK(runtime.can_autosave_now());

    // Forbidden states: pending_io, world_menu_item_event, scene, scene-opened overlays, battle.
    Access::set_view(runtime, LegacyGameView::world);
    Access::set_pending_io(runtime, true);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_pending_io(runtime, false);
    Access::set_world_menu_item_event_active(runtime, true);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_world_menu_item_event_active(runtime, false);

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::clear_effects(runtime);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_menu_return_view(runtime, LegacyGameView::scene);
    Access::set_view(runtime, LegacyGameView::game_menu);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_settings_return_view(runtime, LegacyGameView::scene);
    Access::set_view(runtime, LegacyGameView::settings);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_cheat_return_view(runtime, LegacyGameView::scene);
    Access::set_view(runtime, LegacyGameView::cheat_menu);
    OL_CHECK(!runtime.can_autosave_now());
    Access::set_exit_confirm_return_view(runtime, LegacyGameView::scene);
    Access::set_view(runtime, LegacyGameView::exit_confirm);
    OL_CHECK(!runtime.can_autosave_now());

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::clear_effects(runtime);
    OL_CHECK(Access::start_battle(runtime, 0));
    Access::clear_effects(runtime);
    OL_CHECK(!runtime.can_autosave_now());

    // Real enter-scene trigger: find any walkable tile adjacent to an entrance on world map.
    bool found_entrance = false;
    Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
    std::vector<std::pair<int, int>> candidates;
    if (const auto* ranger = runtime.game_state().ranger(); ranger != nullptr) {
        const auto count = std::min<std::size_t>(84U, ranger->scenes.size());
        for (std::size_t index = 0U; index < count; ++index) {
            const auto& scene = ranger->scenes[index];
            const int ex = scene.word(openlegend::model::scene_metadata_word::main_entrance_x_1);
            const int ey = scene.word(openlegend::model::scene_metadata_word::main_entrance_y_1);
            if (ex > 11 && ex < 458 && ey > 11 && ey < 458) {
                candidates.emplace_back(ex, ey);
            }
        }
    }
    for (const auto& [x, y] : candidates) {
        if (found_entrance) {
            break;
        }
        for (const auto& [dx, dy, dir] : {
                 std::tuple{0, -1, openlegend::world::WorldDirection::down},
                 std::tuple{0, 1, openlegend::world::WorldDirection::up},
                 std::tuple{-1, 0, openlegend::world::WorldDirection::right},
                 std::tuple{1, 0, openlegend::world::WorldDirection::left},
             }) {
            const int sx = x + dx;
            const int sy = y + dy;
            Access::set_world_position(runtime, sx, sy, dir);
            auto* ws = Access::world_session(runtime);
            if (ws->start_move(dir).kind != openlegend::world::WorldStepKind::enter_scene) {
                continue;
            }
            Access::set_world_position(runtime, sx, sy, dir);
            Access::step_to_world_entrance(runtime, dir, sx, sy);
            if (runtime.view() == LegacyGameView::scene) {
                const auto saved = p::load_autosave(save_root, Access::ordinary_context(runtime));
                OL_CHECK(saved);
                OL_CHECK(saved.snapshot->ranger.header.word(openlegend::model::header_word::main_map_x) == sx);
                OL_CHECK(saved.snapshot->ranger.header.word(openlegend::model::header_word::main_map_y) == sy);
                found_entrance = true;
                break;
            }
        }
    }
    OL_CHECK(found_entrance);

    // Exit failure dialog: world return-to-title & exit-program.
    Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
    {
        p::ScopedAutosaveStepFailure fail{p::AutosaveFailureStep::write_staging};
        Access::set_menu_return_view(runtime, LegacyGameView::world);
        Access::set_view(runtime, LegacyGameView::game_menu);
        Access::trigger_game_menu_exit(runtime);
        OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
        OL_CHECK(runtime.exit_confirm_is_autosave_failed());
        OL_CHECK(runtime.exit_confirm_selection() == 1U);
        // Cancel returns cleanly to game_menu.
        static_cast<void>(runtime.handle_key(lk::escape, false, false));
        OL_CHECK(runtime.view() == LegacyGameView::game_menu);
        OL_CHECK(!runtime.exit_confirm_is_autosave_failed());
    }
    {
        p::ScopedAutosaveStepFailure fail{p::AutosaveFailureStep::promote_staging_to_current};
        Access::set_view(runtime, LegacyGameView::world);
        OL_CHECK(runtime.handle_system_back());
        OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
        static_cast<void>(runtime.handle_key(lk::left, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.view() == LegacyGameView::exit_confirm);
        OL_CHECK(runtime.exit_confirm_is_autosave_failed());
        OL_CHECK(runtime.exit_confirm_selection() == 1U);
        // Confirm completes exit without re-attempting autosave.
        static_cast<void>(runtime.handle_key(lk::left, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.view() == LegacyGameView::exited);
        // Background callback after exit must NOT save again.
        OL_CHECK(!runtime.handle_will_enter_background());
    }

    fs::remove_all(save_root);
}

void test_load_lists_config_memory_and_delete(const fs::path& data_root) {
    const auto save_root = fs::temp_directory_path() / "openlegend_autosave_load_lists";
    fs::remove_all(save_root);
    fs::create_directories(save_root);
    const auto cfg_path = save_root / "openlegend.default.toml";
    write_config_file(cfg_path,
        "[mods.\"mods/original.toml\"]\nlast_slot = 9\nlast_used_autosave = false\n");

    // Verify remember_save_slot with same slot STILL clears last_used_autosave.
    {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
        OL_CHECK(runtime.valid());
        runtime.set_save_slot_memory(9U, cfg_path, "mods/original.toml", true);
        std::string detail;
        OL_CHECK(openlegend::app::save_last_save_was_autosave(
            cfg_path, "mods/original.toml", true, detail));
        Access::remember_save_slot(runtime, 9U);
        OL_CHECK(!runtime.last_save_was_autosave());
        const auto cfg_text = read_bytes(cfg_path);
        const std::string cfg_str(cfg_text.begin(), cfg_text.end());
        OL_CHECK(cfg_str.find("last_slot = 9") != std::string::npos);
        OL_CHECK(cfg_str.find("last_used_autosave = false") != std::string::npos);
    }

    // Create autosave & verify opening cursor across all 3 load lists.
    {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
        OL_CHECK(runtime.valid());
        runtime.set_save_slot_memory(9U, cfg_path, "mods/original.toml", false);
        Access::load_new_game_snapshot(runtime);
        Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
        OL_CHECK(runtime.write_autosave("test"));
        OL_CHECK(runtime.last_save_was_autosave());

        // Return to title -> open load list -> cursor on autosave, page 1 (slot 9).
        Access::trigger_game_menu_exit(runtime);
        OL_CHECK(runtime.view() == LegacyGameView::title);
        static_cast<void>(runtime.handle_key(lk::down, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        OL_CHECK(openlegend::ui::save_list_page(Access::title_menu(runtime).slot_selection()) == 1U);

        // Down from autosave goes to first slot of current page (slot 8 == 009).
        static_cast<void>(runtime.handle_key(lk::down, false, false));
        OL_CHECK(!Access::title_menu(runtime).autosave_selected());
        OL_CHECK(Access::title_menu(runtime).slot_selection() == 8U);

        // Home -> 001 -> Up -> autosave -> L1/R1 flips page keeping autosave selected.
        static_cast<void>(runtime.handle_key(lk::home, false, false));
        OL_CHECK(!Access::title_menu(runtime).autosave_selected());
        OL_CHECK(Access::title_menu(runtime).slot_selection() == 0U);
        static_cast<void>(runtime.handle_key(lk::up, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        static_cast<void>(runtime.handle_key(lk::page_down, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        OL_CHECK(openlegend::ui::save_list_page(Access::title_menu(runtime).slot_selection()) == 1U);
        static_cast<void>(runtime.handle_key(lk::page_up, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        OL_CHECK(openlegend::ui::save_list_page(Access::title_menu(runtime).slot_selection()) == 0U);

        // Delete autosave via X -> confirm yes -> both dirs gone, last_used_autosave cleared.
        static_cast<void>(runtime.handle_key(lk::delete_save, false, false));
        OL_CHECK(Access::title_menu(runtime).screen() == openlegend::ui::TitleScreen::delete_confirmation);
        static_cast<void>(runtime.handle_key(lk::yes, false, false));
        OL_CHECK(!fs::exists(p::autosave_current_directory(save_root)));
        OL_CHECK(!fs::exists(p::autosave_previous_directory(save_root)));
        OL_CHECK(!runtime.last_save_was_autosave());
        OL_CHECK(Access::autosave_entry(runtime).state == openlegend::ui::SaveListEntryState::empty);

        // Confirm & delete on empty autosave must have NO reaction.
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(Access::title_menu(runtime).screen() == openlegend::ui::TitleScreen::load_slots);
        static_cast<void>(runtime.handle_key(lk::delete_save, false, false));
        OL_CHECK(Access::title_menu(runtime).screen() == openlegend::ui::TitleScreen::load_slots);

        // Re-open load list after delete -> focuses last formal slot (9).
        static_cast<void>(runtime.handle_key(lk::escape, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(!Access::title_menu(runtime).autosave_selected());
        OL_CHECK(Access::title_menu(runtime).slot_selection() == 9U);

        // Runtime load of valid autosave -> enters world at saved coordinates and preserves last_slot.
        static_cast<void>(runtime.handle_key(lk::escape, false, false));  // load_slots -> title main
        static_cast<void>(runtime.handle_key(lk::up, false, false));      // main[1] -> main[0] (New Game)
        Access::load_new_game_snapshot(runtime);
        Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::left);
        OL_CHECK(runtime.write_autosave("reload_test"));
        Access::trigger_game_menu_exit(runtime);
        OL_CHECK(runtime.view() == LegacyGameView::title);
        static_cast<void>(runtime.handle_key(lk::down, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        Access::finish_title_confirmation(runtime);
        OL_CHECK(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
        Access::finish_load_transition(runtime, LegacyGameView::world);
        OL_CHECK(runtime.view() == LegacyGameView::world);
        OL_CHECK(Access::world_session(runtime)->world_x() == 355);
        OL_CHECK(Access::world_session(runtime)->world_y() == 234);
        OL_CHECK(runtime.last_save_was_autosave());
        {
            const auto cfg_text = read_bytes(cfg_path);
            const std::string cfg_str(cfg_text.begin(), cfg_text.end());
            OL_CHECK(cfg_str.find("last_slot = 9") != std::string::npos);
            OL_CHECK(cfg_str.find("last_used_autosave = true") != std::string::npos);
        }

        // Both current & previous damaged -> opening load list focuses last formal slot (9),
        // and moving up to damaged autosave still allows X delete.
        Access::trigger_game_menu_exit(runtime);
        {
            fs::create_directories(p::autosave_previous_directory(save_root));
            std::ofstream bad_cur{p::autosave_current_directory(save_root) / "R1.GRP",
                std::ios::binary | std::ios::trunc};
            bad_cur << "corrupt";
            std::ofstream bad_prev{p::autosave_previous_directory(save_root) / "R1.GRP",
                std::ios::binary | std::ios::trunc};
            bad_prev << "corrupt";
        }
        static_cast<void>(runtime.handle_key(lk::down, false, false));
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(Access::autosave_entry(runtime).state == openlegend::ui::SaveListEntryState::damaged);
        OL_CHECK(!Access::title_menu(runtime).autosave_selected());
        OL_CHECK(Access::title_menu(runtime).slot_selection() == 9U);
        static_cast<void>(runtime.handle_key(lk::home, false, false));
        static_cast<void>(runtime.handle_key(lk::up, false, false));
        OL_CHECK(Access::title_menu(runtime).autosave_selected());
        static_cast<void>(runtime.handle_key(lk::delete_save, false, false));
        OL_CHECK(Access::title_menu(runtime).screen() == openlegend::ui::TitleScreen::delete_confirmation);
        static_cast<void>(runtime.handle_key(lk::yes, false, false));
        OL_CHECK(!fs::exists(p::autosave_current_directory(save_root)));
        OL_CHECK(!fs::exists(p::autosave_previous_directory(save_root)));
        OL_CHECK(!runtime.last_save_was_autosave());
    }

    // Standalone controller checks for GameMenu load vs save & DeathMenu load.
    {
        openlegend::ui::GameMenuController gm;
        gm.set_context(openlegend::ui::GameMenuContext::world);
        static_cast<void>(gm.handle_key(lk::up));
        static_cast<void>(gm.handle_key(lk::enter));
        static_cast<void>(gm.handle_key(lk::down));
        static_cast<void>(gm.handle_key(lk::enter));  // save_slots
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::save_slots);
        static_cast<void>(gm.handle_key(lk::up));
        OL_CHECK(!gm.autosave_selected());
        OL_CHECK(gm.slot_selection() == 998U);
        static_cast<void>(gm.handle_key(lk::escape));
        static_cast<void>(gm.handle_key(lk::up));
        static_cast<void>(gm.handle_key(lk::enter));  // load_slots
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::load_slots);
        gm.set_load_list_selection(9U, true);
        OL_CHECK(gm.autosave_selected());
        static_cast<void>(gm.handle_key(lk::down));
        OL_CHECK(!gm.autosave_selected());
        OL_CHECK(gm.slot_selection() == 8U);
        static_cast<void>(gm.handle_key(lk::home));
        static_cast<void>(gm.handle_key(lk::up));
        OL_CHECK(gm.autosave_selected());
        static_cast<void>(gm.handle_key(lk::up));
        OL_CHECK(!gm.autosave_selected());
        OL_CHECK(gm.slot_selection() == 998U);
    }
    {
        openlegend::ui::DeathMenuController dm;
        static_cast<void>(dm.handle_key(lk::enter));  // load_slots
        OL_CHECK(dm.screen() == openlegend::ui::DeathMenuScreen::load_slots);
        dm.set_load_list_selection(9U, true);
        OL_CHECK(dm.autosave_selected());
        static_cast<void>(dm.handle_key(lk::page_down));
        OL_CHECK(dm.autosave_selected());
        OL_CHECK(openlegend::ui::save_list_page(dm.slot_selection()) == 2U);
        static_cast<void>(dm.handle_key(lk::page_up));
        OL_CHECK(dm.autosave_selected());
        OL_CHECK(openlegend::ui::save_list_page(dm.slot_selection()) == 1U);
        static_cast<void>(dm.handle_key(lk::down));
        OL_CHECK(!dm.autosave_selected());
        OL_CHECK(dm.slot_selection() == 8U);
        static_cast<void>(dm.handle_key(lk::home));
        static_cast<void>(dm.handle_key(lk::up));
        OL_CHECK(dm.autosave_selected());
        static_cast<void>(dm.handle_key(lk::up));
        OL_CHECK(!dm.autosave_selected());
        OL_CHECK(dm.slot_selection() == 998U);
    }

    fs::remove_all(save_root);
}

void test_visual_renders(const fs::path& data_root) {
    const auto save_root = fs::temp_directory_path() / "openlegend_autosave_render";
    fs::remove_all(save_root);
    fs::create_directories(save_root);
    const fs::path out_dir =
        std::filesystem::temp_directory_path() / "openlegend_autosave_screenshots";
    fs::remove_all(out_dir);
    fs::create_directories(out_dir);

    std::array<openlegend::ui::SaveListEntry, openlegend::ui::kSaveListPageSize> entries{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        entries[i] = Access::make_ready_entry(static_cast<std::uint16_t>(i),
            static_cast<std::int64_t>(i + 1), "12-24 22:30");
    }
    const auto auto_entry = Access::make_ready_entry(0U, 12, "12-24 22:55");

    for (const auto& [w, h] : {
             std::pair{426, 320},
             std::pair{640, 480},
             std::pair{640, 360},
         }) {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{w, h}};
        OL_CHECK(runtime.valid());
        runtime.set_yes_no_prompt_style(openlegend::text::YesNoPromptStyle::gamepad_ab);
        Access::load_new_game_snapshot(runtime);
        Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
        const std::string prefix = std::to_string(w) + "x" + std::to_string(h) + "_";

        // 9-row load list
        {
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_save_list_for_test(
                runtime, openlegend::ui::SaveListMode::load, 0U, entries,
                &auto_entry, true, overlay, openlegend::text::YesNoPromptStyle::gamepad_ab));
            write_ppm_composited(out_dir / (prefix + "load_list_9rows.ppm"),
                runtime.framebuffer(), overlay, 1);
        }

        // Delete autosave & formal save confirmations (AB and BA)
        for (const bool is_autosave : {true, false}) {
            for (const auto& [style, style_tag] : {
                     std::pair{openlegend::text::YesNoPromptStyle::gamepad_ab, "ab"},
                     std::pair{openlegend::text::YesNoPromptStyle::gamepad_ba, "ba"},
                 }) {
                openlegend::render::RgbaFramebuffer overlay;
                OL_CHECK(overlay.set_dimensions(w, h, 1));
                OL_CHECK(Access::render_save_list_for_test(
                    runtime, openlegend::ui::SaveListMode::load, 0U, entries,
                    &auto_entry, is_autosave, overlay, style));
                OL_CHECK(Access::render_delete_confirm_for_test(
                    runtime, overlay, style, is_autosave));
                const std::string kind = is_autosave ? "delete_autosave_confirm_" : "delete_formal_save_confirm_";
                write_ppm_composited(out_dir / (prefix + kind + style_tag + ".ppm"),
                    runtime.framebuffer(), overlay, 1);
            }
        }

        // World exit confirm (autosave notice)
        {
            Access::set_exit_confirm_return_view(runtime, LegacyGameView::world);
            Access::set_view(runtime, LegacyGameView::exit_confirm);
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_exit_confirm(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "exit_confirm_world.ppm"),
                runtime.framebuffer(), overlay, 1);
        }

        // Autosave failed exit confirm
        {
            Access::set_exit_confirm_mode_autosave_failed(runtime);
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_exit_confirm(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "exit_confirm_autosave_failed.ppm"),
                runtime.framebuffer(), overlay, 1);
        }

        // Scene exit confirm (2-line warning)
        {
            OL_CHECK(Access::start_scene(runtime, 70));
            Access::clear_effects(runtime);
            Access::set_exit_confirm_mode_exit_program(runtime);
            Access::set_exit_confirm_return_view(runtime, LegacyGameView::scene);
            Access::set_view(runtime, LegacyGameView::exit_confirm);
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_exit_confirm(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "exit_confirm_scene.ppm"),
                runtime.framebuffer(), overlay, 1);
        }

        // System quit confirmation (world)
        {
            auto& gm = Access::game_menu(runtime);
            gm.set_context(openlegend::ui::GameMenuContext::world);
            gm.show_main();
            static_cast<void>(gm.handle_key(lk::up));
            static_cast<void>(gm.handle_key(lk::enter));
            static_cast<void>(gm.handle_key(lk::up));
            static_cast<void>(gm.handle_key(lk::enter));
            Access::set_menu_return_view(runtime, LegacyGameView::world);
            Access::set_view(runtime, LegacyGameView::game_menu);
            OL_CHECK(runtime.render());
            write_ppm_indexed(out_dir / (prefix + "system_quit_world.ppm"),
                runtime.framebuffer(), 1);
        }
    }

    fs::remove_all(save_root);
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_persistence_legacy_and_ngplus_roundtrip_and_failures(data_root);
    test_triggers_forbidden_states_and_enter_scene(data_root);
    test_load_lists_config_memory_and_delete(data_root);
    test_visual_renders(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
