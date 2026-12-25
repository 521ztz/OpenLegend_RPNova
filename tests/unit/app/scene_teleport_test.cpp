#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/game_snapshot.hpp"
#include "openlegend/persistence/autosave.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/world/world_map.hpp"
#include "test_support.hpp"
#include "world_minimap.hpp"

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
        runtime.clear_scene_effect();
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

    static model::RuntimeRangerState* ranger(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_state_.ranger();
    }

    static model::RuntimeGameSnapshot* snapshot(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_state_.snapshot();
    }

    static world::WorldMapData* world_map(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_map_.get();
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static void reset_world_session(LegacyGameRuntime& runtime) noexcept {
        runtime.world_session_.reset();
    }

    static void set_world_position(
        LegacyGameRuntime& runtime,
        const int x,
        const int y,
        const world::WorldDirection dir,
        const bool in_ship = false,
        const int ship_x = 0,
        const int ship_y = 0) {
        auto* r = runtime.game_state_.ranger();
        OL_CHECK(r != nullptr);
        if (r == nullptr) {
            return;
        }
        r->header.set_word(model::header_word::in_ship, in_ship ? 1 : 0);
        r->header.set_word(model::header_word::main_map_x, static_cast<std::int16_t>(x));
        r->header.set_word(model::header_word::main_map_y, static_cast<std::int16_t>(y));
        r->header.set_word(model::header_word::face_towards, static_cast<std::int16_t>(dir));
        if (in_ship) {
            r->header.set_word(model::header_word::ship_x, static_cast<std::int16_t>(ship_x));
            r->header.set_word(model::header_word::ship_y, static_cast<std::int16_t>(ship_y));
            r->header.set_word(model::header_word::ship_x_1, static_cast<std::int16_t>(ship_x));
            r->header.set_word(model::header_word::ship_y_1, static_cast<std::int16_t>(ship_y));
        }
        OL_CHECK(runtime.start_world(LegacyGameView::title));
        runtime.clear_scene_effect();
    }

    static void center_minimap_on(
        LegacyGameRuntime& runtime, const int world_x, const int world_y) {
        if (runtime.world_minimap_ != nullptr) {
            runtime.world_minimap_->center_on(world_x, world_y);
        }
    }

    static std::optional<std::size_t> selected_minimap_scene(
        const LegacyGameRuntime& runtime) {
        const auto* r = runtime.game_state_.ranger();
        if (runtime.world_minimap_ == nullptr || r == nullptr) {
            return std::nullopt;
        }
        return runtime.world_minimap_->selected_scene(*r);
    }

    static void finish_scene_entry(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
            if (runtime.view_ == LegacyGameView::scene &&
                runtime.scene_session_ != nullptr &&
                runtime.scene_effect_kind_ == LegacyGameRuntime::SceneEffectKind::none &&
                runtime.scene_session_->pending().kind == scene::SceneStepKind::stay) {
                break;
            }
        }
    }

    static void finish_scene_exit_and_return(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 512; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
            if (runtime.view_ == LegacyGameView::world &&
                !runtime.world_scene_return_pending_ &&
                !runtime.pending_scene_teleport_.has_value() &&
                runtime.scene_effect_kind_ == LegacyGameRuntime::SceneEffectKind::none) {
                break;
            }
        }
    }

    static void set_scene_entry_direction_and_continuation(
        LegacyGameRuntime& runtime,
        const world::WorldDirection entry_dir,
        const world::WorldMoveContinuation& continuation) noexcept {
        runtime.scene_entry_world_direction_ = entry_dir;
        runtime.world_move_continuation_ = continuation;
    }

    static bool has_world_move_continuation(const LegacyGameRuntime& runtime) noexcept {
        return runtime.world_move_continuation_.has_value();
    }

    static bool has_scene_entry_direction(const LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_entry_world_direction_.has_value();
    }

    static void set_pending_scene_teleport(
        LegacyGameRuntime& runtime, const int x, const int y) noexcept {
        runtime.pending_scene_teleport_ =
            LegacyGameRuntime::PendingSceneTeleport{x, y};
    }

    static void call_return_to_title(LegacyGameRuntime& runtime) {
        runtime.return_to_title();
    }

    static void set_scene_scripted_motion(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_motion_scripted_ = value;
    }

    static void set_scene_camera_pan(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_motion_camera_pan_ = value;
    }

    static void set_scene_endpoint_waiting(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_motion_endpoint_waiting_ = value;
    }

    static void set_motion_tick_completed(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.motion_tick_completed_ = value;
    }

    static void set_scene_direction_input(
        LegacyGameRuntime& runtime, const std::optional<scene::SceneDirection> dir) noexcept {
        runtime.scene_direction_input_ = dir;
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection dir) {
        return runtime.start_world_motion(dir);
    }

    static void start_scene_motion(
        LegacyGameRuntime& runtime, const scene::SceneDirection dir) {
        runtime.start_scene_motion(dir);
    }

    static void set_scene_question_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_question_presented_ = value;
    }

    static void set_scene_shop_presented(
        LegacyGameRuntime& runtime, const bool value) noexcept {
        runtime.scene_shop_presented_ = value;
    }

    static std::unique_ptr<scene::SceneSession> make_script_session(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const std::int16_t script_id,
        const bool advance_to_question) {
        auto* snap = runtime.game_state_.snapshot();
        if (snap == nullptr) {
            return nullptr;
        }
        auto session = std::make_unique<scene::SceneSession>(
            runtime.data_root_,
            *snap,
            runtime.random_,
            scene_id,
            false,
            std::nullopt,
            runtime.periodic_counter_,
            std::nullopt,
            scene::SceneSessionContext::scene,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        if (!session->valid()) {
            return nullptr;
        }
        auto step = session->begin_event(script_id, -1);
        if (advance_to_question) {
            for (int tries = 0; tries < 8 &&
                 (step.kind == scene::SceneStepKind::dialogue ||
                  step.kind == scene::SceneStepKind::present);
                 ++tries) {
                step = session->resume(scene::SceneResponse::acknowledge);
            }
        }
        return session;
    }

    static void set_scene_session(
        LegacyGameRuntime& runtime, std::unique_ptr<scene::SceneSession> session) {
        runtime.scene_session_ = std::move(session);
    }

    static std::optional<scene::SceneStepResult> walk_to_exit_and_complete(
        LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        auto* ss = runtime.scene_session_.get();
        auto* r = runtime.game_state_.ranger();
        if (ss == nullptr || r == nullptr) {
            return std::nullopt;
        }
        const auto& meta = r->scenes[static_cast<std::size_t>(scene_id)];
        const int ex = meta.word(model::scene_metadata_word::exit_x_begin);
        const int ey = meta.word(model::scene_metadata_word::exit_y_begin);
        if (ex <= 0 || ey <= 0) {
            return std::nullopt;
        }
        r->header.set_word(model::header_word::sub_map_x, static_cast<std::int16_t>(ex));
        r->header.set_word(model::header_word::sub_map_y, static_cast<std::int16_t>(ey));
        auto step = ss->tick(std::nullopt, false, false, false);
        runtime.handle_scene_result(step);
        // Manually step through exit fade -> return_world -> fade_from_black.
        for (int i = 0; i < 512; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
            if (runtime.view_ == LegacyGameView::world &&
                !runtime.world_scene_return_pending_ &&
                runtime.scene_effect_kind_ == LegacyGameRuntime::SceneEffectKind::none) {
                break;
            }
        }
        return step;
    }

    static void trigger_scene_exit_via_resolve(
        LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        auto* r = runtime.game_state_.ranger();
        auto* snap = runtime.game_state_.snapshot();
        OL_CHECK(r != nullptr && snap != nullptr);
        if (r == nullptr || snap == nullptr) {
            return;
        }
        const auto& meta = r->scenes[static_cast<std::size_t>(scene_id)];
        const int ex = meta.word(model::scene_metadata_word::exit_x_begin);
        const int ey = meta.word(model::scene_metadata_word::exit_y_begin);
        OL_CHECK(ex > 0 && ey > 0);
        auto exit_session = std::make_unique<scene::SceneSession>(
            runtime.data_root_,
            *snap,
            runtime.random_,
            scene_id,
            false,
            std::nullopt,
            runtime.periodic_counter_,
            scene::SceneEntryOverride{
                static_cast<std::int16_t>(ex),
                static_cast<std::int16_t>(ey),
                scene::SceneDirection::down, -1, -1},
            scene::SceneSessionContext::scene,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        OL_CHECK(exit_session->valid());
        runtime.scene_session_ = std::move(exit_session);
        runtime.clear_scene_effect();
        runtime.set_view(LegacyGameView::scene, "test scene exit");
        runtime.handle_scene_result(runtime.scene_session_->tick(std::nullopt, false, false, false));
        for (int i = 0; i < 512; ++i) {
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
            if (runtime.view_ == LegacyGameView::world &&
                !runtime.world_scene_return_pending_ &&
                runtime.scene_effect_kind_ == LegacyGameRuntime::SceneEffectKind::none) {
                break;
            }
        }
    }

    static bool render_overlay(LegacyGameRuntime& runtime, render::RgbaFramebuffer& overlay) {
        return runtime.render_modern_ui(overlay);
    }

    static void show_notice(LegacyGameRuntime& runtime, const std::u8string_view text) {
        runtime.show_world_minimap_notice(text);
    }

    static persistence::OrdinarySlotContext ordinary_context(const LegacyGameRuntime& runtime) {
        return runtime.ordinary_slot_context();
    }

    static void clear_gameplay(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_gameplay_session_state();
    }

    static void set_world_scene_return_pending(LegacyGameRuntime& runtime) noexcept {
        runtime.world_scene_return_pending_ = false;
        runtime.world_scene_return_presented_ = false;
    }

    static std::optional<world::WorldDirection> expected_exit_direction_from_world(
        const LegacyGameRuntime& runtime, const int entrance_x, const int entrance_y) {
        const auto* map = runtime.world_map_.get();
        const auto* r = runtime.game_state_.ranger();
        if (map == nullptr || r == nullptr) {
            return std::nullopt;
        }
        const auto target =
            world::WorldSession::find_teleport_target_near(*map, *r, entrance_x, entrance_y);
        return target.has_value() ? std::optional{target->direction} : std::nullopt;
    }
};

}  // namespace openlegend::app

namespace {

using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
namespace fs = std::filesystem;
namespace lk = openlegend::input::legacy_key;
namespace mw = openlegend::model::scene_metadata_word;
namespace hw = openlegend::model::header_word;
namespace gs = openlegend::text::game_strings;

std::pair<int, int> scene_entrance(const openlegend::model::RuntimeRangerState& r, const std::size_t id) {
    return {r.scenes[id].word(mw::main_entrance_x_1), r.scenes[id].word(mw::main_entrance_y_1)};
}

std::optional<std::size_t> find_named_scene_with_entrance(
    const openlegend::model::RuntimeRangerState& r, const std::size_t skip_id = 9999U) {
    for (std::size_t i = 0U; i < r.scenes.size(); ++i) {
        if (i == skip_id) {
            continue;
        }
        const int ex = r.scenes[i].word(mw::main_entrance_x_1);
        const int ey = r.scenes[i].word(mw::main_entrance_y_1);
        if (r.scenes[i].bytes[mw::name_byte] != 0U && ex > 10 && ex < 459 && ey > 10 && ey < 459) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> find_long_named_scene_with_entrance(
    const openlegend::model::RuntimeRangerState& r) {
    std::optional<std::size_t> best;
    std::size_t best_len = 0U;
    for (std::size_t i = 0U; i < r.scenes.size(); ++i) {
        const int ex = r.scenes[i].word(mw::main_entrance_x_1);
        const int ey = r.scenes[i].word(mw::main_entrance_y_1);
        if (r.scenes[i].bytes[mw::name_byte] == 0U || ex <= 10 || ex >= 459 || ey <= 10 || ey >= 459) {
            continue;
        }
        const auto field = std::span<const std::uint8_t>{r.scenes[i].bytes}.subspan(
            mw::name_byte, mw::name_bytes);
        const auto end = std::find(field.begin(), field.end(), std::uint8_t{0U});
        const auto len = static_cast<std::size_t>(end - field.begin());
        if (len > best_len) {
            best_len = len;
            best = i;
        }
    }
    return best;
}

void write_ppm_composited(
    const fs::path& path,
    const openlegend::render::IndexedFramebuffer& base,
    const openlegend::render::RgbaFramebuffer& overlay) {
    fs::create_directories(path.parent_path());
    const int w = base.pixel_width();
    const int h = base.pixel_height();
    std::ofstream out{path, std::ios::binary};
    out << "P6\n" << w << " " << h << "\n255\n";
    const auto& pal = base.palette();
    const auto idx_px = base.pixels();
    const auto ov_px = overlay.pixels();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto& c = pal[idx_px[static_cast<std::size_t>(y * w + x)]];
            const unsigned br = (static_cast<unsigned>(c.red) * 255U) / 63U;
            const unsigned bg = (static_cast<unsigned>(c.green) * 255U) / 63U;
            const unsigned bb = (static_cast<unsigned>(c.blue) * 255U) / 63U;
            const auto off = static_cast<std::size_t>((y * w + x) * 4);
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

void test_normal_scene_teleport_and_autosave(const fs::path& data_root, const fs::path& save_root) {
    fs::remove_all(save_root);
    fs::create_directories(save_root);
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);

    auto* r = Access::ranger(runtime);
    OL_CHECK(r != nullptr);
    const auto origin_scene = find_named_scene_with_entrance(*r, 70U);
    OL_CHECK(origin_scene.has_value());
    const auto target_scene = find_named_scene_with_entrance(*r, *origin_scene);
    OL_CHECK(target_scene.has_value());
    const auto [orig_ex, orig_ey] = scene_entrance(*r, *origin_scene);
    const auto [tgt_ex, tgt_ey] = scene_entrance(*r, *target_scene);
    const auto expected_target = openlegend::world::WorldSession::find_teleport_target_near(
        *Access::world_map(runtime), *r, tgt_ex, tgt_ey);
    OL_CHECK(expected_target.has_value());

    // Enter origin scene from world with a non-trivial entry direction & continuation.
    Access::set_world_position(runtime, orig_ex - 1, orig_ey, openlegend::world::WorldDirection::right);
    OL_CHECK(Access::start_scene(runtime, static_cast<std::int16_t>(*origin_scene)));
    Access::finish_scene_entry(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    OL_CHECK(runtime.can_scene_teleport_now());
    Access::set_scene_entry_direction_and_continuation(
        runtime,
        openlegend::world::WorldDirection::right,
        openlegend::world::WorldMoveContinuation{
            openlegend::world::WorldDirection::right,
            static_cast<std::int16_t>(orig_ex),
            static_cast<std::int16_t>(orig_ey),
        });

    // Mutate item, team, and scene event state inside the scene before teleporting.
    r->header.set_inventory(0U, openlegend::model::ItemId{42}, 7);
    r->header.set_team_member(1U, openlegend::model::CharacterId{1});
    const auto mutated_cond = static_cast<std::int16_t>(r->scenes[*target_scene].word(mw::entrance_condition));
    r->scenes[*origin_scene].set_word(mw::entrance_condition, 0);
    r->header.set_word(hw::in_sub_map, static_cast<std::int16_t>(*origin_scene));

    // Open world minimap and center on target scene.
    runtime.toggle_world_minimap();
    OL_CHECK(runtime.world_minimap_open());
    Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
    OL_CHECK(Access::selected_minimap_scene(runtime) == target_scene);

    // Press confirm: opens confirmation dialog, defaulting to Cancel (1), no "may not return" warning.
    const auto open_reset = runtime.handle_key(lk::enter, false, false);
    OL_CHECK(open_reset == openlegend::app::LegacyKeyStateReset::confirmation_group);
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.world_minimap_teleport_confirm_selection() == 1U);
    OL_CHECK(!runtime.world_minimap_teleport_confirm_warns_no_return());

    // Move to Teleport (0) and confirm.
    static_cast<void>(runtime.handle_key(lk::left, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_selection() == 0U);
    static_cast<void>(runtime.take_scene_audio_commands());  // clear stale entry commands
    const auto confirm_reset = runtime.handle_key(lk::enter, false, false);
    OL_CHECK(confirm_reset == openlegend::app::LegacyKeyStateReset::confirmation_group);
    OL_CHECK(!runtime.world_minimap_open());
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.has_pending_scene_teleport());
    OL_CHECK(Access::scene_session(runtime) != nullptr);
    OL_CHECK(Access::scene_session(runtime)->exit_transition_pending());
    OL_CHECK(runtime.take_scene_input_reset_request() == openlegend::scene::SceneInputReset::confirmation_group);

    // Finish scene_exit fade and world fade_from_black.
    Access::finish_scene_exit_and_return(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(!runtime.has_pending_scene_teleport());
    OL_CHECK(!Access::has_scene_entry_direction(runtime));
    OL_CHECK(!Access::has_world_move_continuation(runtime));
    OL_CHECK(Access::scene_session(runtime) == nullptr);
    OL_CHECK(r->header.word(hw::in_sub_map) == 0);

    // Check landing coordinates, direction (facing target entrance, NOT opposite of entry), and no extra step.
    auto* ws = Access::world_session(runtime);
    OL_CHECK(ws != nullptr);
    OL_CHECK(ws->world_x() == expected_target->world_x);
    OL_CHECK(ws->world_y() == expected_target->world_y);
    OL_CHECK(ws->direction() == expected_target->direction);
    OL_CHECK(r->header.word(hw::in_ship) == 0);
    for (int i = 0; i < 10; ++i) {
        runtime.advance();
    }
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(ws->world_x() == expected_target->world_x);
    OL_CHECK(ws->world_y() == expected_target->world_y);

    // Check story/item/party mutations preserved.
    OL_CHECK(r->header.inventory_item(0U).value == 42);
    OL_CHECK(r->header.inventory_count(0U) == 7);
    OL_CHECK(r->header.team_member(1U).value == 1);
    OL_CHECK(r->scenes[*target_scene].word(mw::entrance_condition) == mutated_cond);

    // Check autosave works after arriving on the world map and restores state cleanly.
    OL_CHECK(runtime.can_autosave_now());
    OL_CHECK(runtime.handle_will_enter_background());
    const auto loaded = openlegend::persistence::load_autosave(save_root, Access::ordinary_context(runtime));
    OL_CHECK(loaded.snapshot.has_value());
    OL_CHECK(loaded.snapshot->ranger.header.word(hw::in_sub_map) == 0);
    OL_CHECK(loaded.snapshot->ranger.header.word(hw::in_ship) == 0);
    OL_CHECK(loaded.snapshot->ranger.header.word(hw::main_map_x) == expected_target->world_x);
    OL_CHECK(loaded.snapshot->ranger.header.word(hw::main_map_y) == expected_target->world_y);
    OL_CHECK(loaded.snapshot->ranger.header.word(hw::face_towards) == static_cast<std::int16_t>(expected_target->direction));
    OL_CHECK(loaded.snapshot->ranger.header.inventory_item(0U).value == 42);
    OL_CHECK(loaded.snapshot->ranger.header.inventory_count(0U) == 7);
    OL_CHECK(loaded.snapshot->ranger.header.team_member(1U).value == 1);
}

void test_cancel_paths_and_pending_cleanup(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* r = Access::ranger(runtime);
    const auto target_scene = find_named_scene_with_entrance(*r, 70U);
    OL_CHECK(target_scene.has_value());
    const auto [tgt_ex, tgt_ey] = scene_entrance(*r, *target_scene);

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, tgt_ex, tgt_ey);

    // 1. Default Cancel + Enter closes confirm dialog only, stays on minimap and in scene.
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.world_minimap_teleport_confirm_selection() == 1U);
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.has_pending_scene_teleport());
    OL_CHECK(runtime.view() == LegacyGameView::scene);

    // 2. Esc (B button) closes confirm dialog only, stays on minimap.
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    static_cast<void>(runtime.handle_key(lk::escape, false, false));
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.has_pending_scene_teleport());

    // 3. Hardware system_back closes confirm dialog only, stays on minimap.
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.handle_system_back());
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.has_pending_scene_teleport());

    // 4. Repeat Enter on confirm dialog does NOT trigger teleport.
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    static_cast<void>(runtime.handle_key(lk::left, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_selection() == 0U);
    static_cast<void>(runtime.handle_key(lk::enter, false, false, std::nullopt, true));
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(!runtime.has_pending_scene_teleport());

    // 5. return_to_title clears pending teleport and confirm state.
    Access::set_pending_scene_teleport(runtime, tgt_ex, tgt_ey);
    Access::call_return_to_title(runtime);
    OL_CHECK(!runtime.has_pending_scene_teleport());
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(!runtime.world_minimap_open());

    // 6. clear_gameplay_session_state (used by load_slot) clears pending teleport state.
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    Access::set_pending_scene_teleport(runtime, tgt_ex, tgt_ey);
    Access::clear_gameplay(runtime);
    OL_CHECK(!runtime.has_pending_scene_teleport());
}

void test_unreachable_target_stays_in_scene(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* r = Access::ranger(runtime);
    // Point scene 71's entrance near the map corner where find_teleport_target_near returns nullopt.
    r->scenes[71].set_word(mw::main_entrance_x_1, 1);
    r->scenes[71].set_word(mw::main_entrance_y_1, 1);
    r->scenes[71].set_word(mw::main_entrance_x_2, 1);
    r->scenes[71].set_word(mw::main_entrance_y_2, 1);

    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    const auto* ss_before = Access::scene_session(runtime);
    const int sx = ss_before->scene_x();
    const int sy = ss_before->scene_y();

    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, 1, 1);
    OL_CHECK(Access::selected_minimap_scene(runtime) == std::optional<std::size_t>{71U});
    static_cast<void>(runtime.handle_key(lk::enter, false, false));

    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(!runtime.has_pending_scene_teleport());
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(runtime.world_minimap_notice() == gs::kWorldMinimapTeleportNoLanding);
    OL_CHECK(Access::scene_session(runtime) == ss_before);
    OL_CHECK(Access::scene_session(runtime)->scene_x() == sx);
    OL_CHECK(Access::scene_session(runtime)->scene_y() == sy);
}

void test_null_world_session_new_game_scene(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::world_session(runtime) == nullptr);
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    OL_CHECK(Access::world_session(runtime) == nullptr);

    auto* r = Access::ranger(runtime);
    const auto target_scene = find_named_scene_with_entrance(*r, 70U);
    OL_CHECK(target_scene.has_value());
    const auto [tgt_ex, tgt_ey] = scene_entrance(*r, *target_scene);
    const auto expected_target = openlegend::world::WorldSession::find_teleport_target_near(
        *Access::world_map(runtime), *r, tgt_ex, tgt_ey);
    OL_CHECK(expected_target.has_value());

    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_open());
    static_cast<void>(runtime.handle_key(lk::left, false, false));
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    Access::finish_scene_exit_and_return(runtime);

    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(Access::world_session(runtime) != nullptr);
    OL_CHECK(Access::world_session(runtime)->world_x() == expected_target->world_x);
    OL_CHECK(Access::world_session(runtime)->world_y() == expected_target->world_y);
    OL_CHECK(Access::world_session(runtime)->direction() == expected_target->direction);
}

void test_multilayer_and_no_entrance_warning(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* r = Access::ranger(runtime);
    const auto target_scene = find_named_scene_with_entrance(*r, 55U);
    OL_CHECK(target_scene.has_value());
    const auto [tgt_ex, tgt_ey] = scene_entrance(*r, *target_scene);

    // Known scenes without a world entrance: 13 (明教地道), 14 (高昌迷宮), 82 (梅莊地牢).
    for (const std::int16_t no_ent_id : {std::int16_t{13}, std::int16_t{14}, std::int16_t{82}}) {
        OL_CHECK(Access::start_scene(runtime, no_ent_id));
        Access::finish_scene_entry(runtime);
        runtime.toggle_world_minimap();
        Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.world_minimap_teleport_confirm_open());
        OL_CHECK(runtime.world_minimap_teleport_confirm_warns_no_return());
        static_cast<void>(runtime.handle_key(lk::escape, false, false));
        runtime.toggle_world_minimap();
    }

    // 83 (聖堂) triggers auto-dialogue on entry: forbidden during dialogue, warns after it finishes.
    OL_CHECK(Access::start_scene(runtime, 83));
    Access::finish_scene_entry(runtime);
    OL_CHECK(!runtime.can_scene_teleport_now());
    for (int i = 0; i < 64 && !runtime.can_scene_teleport_now(); ++i) {
        if (Access::scene_session(runtime) != nullptr &&
            Access::scene_session(runtime)->pending().kind == openlegend::scene::SceneStepKind::dialogue) {
            static_cast<void>(runtime.handle_key(lk::enter, false, false));
        }
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
    }
    if (runtime.can_scene_teleport_now()) {
        runtime.toggle_world_minimap();
        Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.world_minimap_teleport_confirm_open());
        OL_CHECK(runtime.world_minimap_teleport_confirm_warns_no_return());
        static_cast<void>(runtime.handle_key(lk::escape, false, false));
        runtime.toggle_world_minimap();
    }

    // Multi-layer scene: start at 55 (梅莊), enter inner 82 (梅莊地牢), teleport out.
    OL_CHECK(Access::start_scene(runtime, 55));
    Access::finish_scene_entry(runtime);
    OL_CHECK(Access::start_scene(runtime, 82));
    Access::finish_scene_entry(runtime);
    r->header.set_word(hw::in_sub_map, 82);

    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(runtime.world_minimap_teleport_confirm_warns_no_return());
    static_cast<void>(runtime.handle_key(lk::left, false, false));
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    Access::finish_scene_exit_and_return(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(r->header.word(hw::in_sub_map) == 0);
}

void test_ship_state_on_scene_teleport(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* r = Access::ranger(runtime);
    const auto target_scene = find_named_scene_with_entrance(*r, 70U);
    OL_CHECK(target_scene.has_value());
    const auto [tgt_ex, tgt_ey] = scene_entrance(*r, *target_scene);

    constexpr int kShipX = 200;
    constexpr int kShipY = 201;
    Access::set_world_position(runtime, kShipX, kShipY, openlegend::world::WorldDirection::up, true, kShipX, kShipY);
    OL_CHECK(r->header.word(hw::in_ship) == 1);
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);

    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, tgt_ex, tgt_ey);
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    static_cast<void>(runtime.handle_key(lk::left, false, false));
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    Access::finish_scene_exit_and_return(runtime);

    auto* ws = Access::world_session(runtime);
    OL_CHECK(ws != nullptr);
    OL_CHECK(r->header.word(hw::in_ship) == 0);
    OL_CHECK(ws->ship_world_x() == kShipX);
    OL_CHECK(ws->ship_world_y() == kShipY);
    OL_CHECK(r->header.word(hw::ship_x) == kShipX);
    OL_CHECK(r->header.word(hw::ship_y) == kShipY);
}

void test_forbidden_during_events_and_motion(const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    OL_CHECK(runtime.can_scene_teleport_now());

    // Scripted move / camera pan / endpoint waiting / motion flags.
    Access::set_scene_scripted_motion(runtime, true);
    OL_CHECK(!runtime.can_scene_teleport_now());
    OL_CHECK(!runtime.world_minimap_accepts_key());
    Access::set_scene_scripted_motion(runtime, false);

    Access::set_scene_camera_pan(runtime, true);
    OL_CHECK(!runtime.can_scene_teleport_now());
    OL_CHECK(!runtime.world_minimap_accepts_key());
    Access::set_scene_camera_pan(runtime, false);

    Access::set_scene_endpoint_waiting(runtime, true);
    OL_CHECK(!runtime.can_scene_teleport_now());
    Access::set_scene_endpoint_waiting(runtime, false);

    Access::set_motion_tick_completed(runtime, true);
    OL_CHECK(!runtime.can_scene_teleport_now());
    Access::set_motion_tick_completed(runtime, false);

    Access::set_scene_direction_input(runtime, openlegend::scene::SceneDirection::up);
    OL_CHECK(!runtime.can_scene_teleport_now());
    Access::set_scene_direction_input(runtime, std::nullopt);

    // Dialogue.
    if (auto dlg = Access::make_script_session(runtime, 0, 2, false)) {
        Access::set_scene_session(runtime, std::move(dlg));
        OL_CHECK(!runtime.can_scene_teleport_now());
        OL_CHECK(!runtime.world_minimap_accepts_key());
    }

    // Question.
    if (auto q = Access::make_script_session(runtime, 0, 931, true)) {
        Access::set_scene_session(runtime, std::move(q));
        Access::set_scene_question_presented(runtime, true);
        OL_CHECK(!runtime.can_scene_teleport_now());
        OL_CHECK(!runtime.world_minimap_accepts_key());
        Access::set_scene_question_presented(runtime, false);
    }

    // Shop flag check (cannot enter teleport during shop pending state).
    Access::set_scene_shop_presented(runtime, true);
    OL_CHECK(!runtime.can_scene_teleport_now());
    Access::set_scene_shop_presented(runtime, false);

    // Battle.
    OL_CHECK(Access::start_scene(runtime, 70));
    Access::finish_scene_entry(runtime);
    if (Access::start_battle(runtime, 0)) {
        OL_CHECK(!runtime.can_scene_teleport_now());
        OL_CHECK(!runtime.world_minimap_accepts_key());
    }
}

void test_normal_walk_exit_and_world_teleport_unchanged(
    const fs::path& data_root, const fs::path& save_root) {
    LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* r = Access::ranger(runtime);
    const auto origin_scene = find_named_scene_with_entrance(*r, 70U);
    OL_CHECK(origin_scene.has_value());
    const auto [orig_ex, orig_ey] = scene_entrance(*r, *origin_scene);

    // 1. World minimap teleport still happens immediately with NO confirmation modal.
    Access::set_world_position(runtime, 355, 234, openlegend::world::WorldDirection::down);
    runtime.toggle_world_minimap();
    Access::center_minimap_on(runtime, orig_ex, orig_ey);
    static_cast<void>(runtime.handle_key(lk::enter, false, false));
    OL_CHECK(!runtime.world_minimap_teleport_confirm_open());
    OL_CHECK(!runtime.world_minimap_open());
    OL_CHECK(runtime.view() == LegacyGameView::world);

    // 2. Normal walking exit still reverses entry direction.
    Access::set_world_position(runtime, orig_ex, orig_ey, openlegend::world::WorldDirection::up);
    Access::set_scene_entry_direction_and_continuation(
        runtime,
        openlegend::world::WorldDirection::up,
        openlegend::world::WorldMoveContinuation{
            openlegend::world::WorldDirection::up,
            static_cast<std::int16_t>(orig_ex),
            static_cast<std::int16_t>(orig_ey),
        });
    Access::trigger_scene_exit_via_resolve(runtime, static_cast<std::int16_t>(*origin_scene));
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(Access::world_session(runtime)->direction() == openlegend::world::WorldDirection::down);
}

void test_strings_and_render_screenshots(const fs::path& data_root, const fs::path& save_root) {
    // Verify Big5 encoding for every new string constant.
    for (const auto s : {
             gs::kWorldMinimapCloseHintGamepadAb,
             gs::kWorldMinimapCloseHintGamepadBa,
             gs::kWorldMinimapTeleportPrefixGamepadAb,
             gs::kWorldMinimapTeleportPrefixGamepadBa,
             gs::kWorldMinimapTeleportConfirmPrefix,
             gs::kWorldMinimapTeleportConfirmSuffix,
             gs::kWorldMinimapTeleportLeaveScene,
             gs::kWorldMinimapTeleportMayNotReturn,
             gs::kWorldMinimapTeleportConfirmLabel,
             gs::kWorldMinimapTeleportNoLanding,
         }) {
        const auto enc = openlegend::text::encode_big5(s);
        OL_CHECK(enc.has_value());
    }

    const fs::path out_dir = fs::temp_directory_path() / "openlegend_scene_teleport_screenshots";
    fs::remove_all(out_dir);
    fs::create_directories(out_dir);

    for (const auto& [w, h] : {
             std::pair{426, 320},
             std::pair{640, 480},
             std::pair{640, 360},
         }) {
        LegacyGameRuntime runtime{data_root, save_root, 12345U, openlegend::app::GameResolution{w, h}};
        OL_CHECK(runtime.valid());
        Access::load_new_game_snapshot(runtime);
        auto* r = Access::ranger(runtime);
        const auto long_scene = find_long_named_scene_with_entrance(*r);
        OL_CHECK(long_scene.has_value());
        const auto [lx, ly] = scene_entrance(*r, *long_scene);
        const std::string prefix = std::to_string(w) + "x" + std::to_string(h) + "_";

        OL_CHECK(Access::start_scene(runtime, 70));
        Access::finish_scene_entry(runtime);
        runtime.toggle_world_minimap();
        Access::center_minimap_on(runtime, lx, ly);

        // Minimap hints: keyboard, gamepad AB, gamepad BA.
        for (const auto& [style, tag] : {
                 std::pair{openlegend::text::YesNoPromptStyle::keyboard, "kbd"},
                 std::pair{openlegend::text::YesNoPromptStyle::gamepad_ab, "ab"},
                 std::pair{openlegend::text::YesNoPromptStyle::gamepad_ba, "ba"},
             }) {
            runtime.set_yes_no_prompt_style(style);
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_overlay(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "minimap_" + tag + ".ppm"),
                runtime.framebuffer(), overlay);
        }

        // 1-line confirm modal (normal scene with world entrance).
        runtime.set_yes_no_prompt_style(openlegend::text::YesNoPromptStyle::gamepad_ab);
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.world_minimap_teleport_confirm_open());
        {
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_overlay(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "confirm_1line_ab.ppm"),
                runtime.framebuffer(), overlay);
        }
        static_cast<void>(runtime.handle_key(lk::escape, false, false));

        // Unreachable notice pill.
        Access::show_notice(runtime, gs::kWorldMinimapTeleportNoLanding);
        {
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_overlay(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "notice.ppm"),
                runtime.framebuffer(), overlay);
        }
        runtime.toggle_world_minimap();

        // 2-line confirm modal (scene without world entrance: 82 梅莊地牢) in AB, BA, keyboard.
        OL_CHECK(Access::start_scene(runtime, 82));
        Access::finish_scene_entry(runtime);
        runtime.toggle_world_minimap();
        Access::center_minimap_on(runtime, lx, ly);
        static_cast<void>(runtime.handle_key(lk::enter, false, false));
        OL_CHECK(runtime.world_minimap_teleport_confirm_warns_no_return());
        for (const auto& [style, tag] : {
                 std::pair{openlegend::text::YesNoPromptStyle::gamepad_ab, "ab"},
                 std::pair{openlegend::text::YesNoPromptStyle::gamepad_ba, "ba"},
                 std::pair{openlegend::text::YesNoPromptStyle::keyboard, "kbd"},
             }) {
            runtime.set_yes_no_prompt_style(style);
            openlegend::render::RgbaFramebuffer overlay;
            OL_CHECK(overlay.set_dimensions(w, h, 1));
            OL_CHECK(runtime.render());
            OL_CHECK(Access::render_overlay(runtime, overlay));
            write_ppm_composited(out_dir / (prefix + "confirm_2line_" + tag + ".ppm"),
                runtime.framebuffer(), overlay);
        }
    }
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    const auto save_root = fs::temp_directory_path() / "openlegend_scene_teleport_test_saves";
    fs::remove_all(save_root);
    fs::create_directories(save_root);

    test_normal_scene_teleport_and_autosave(data_root, save_root / "normal");
    test_cancel_paths_and_pending_cleanup(data_root, save_root / "cancel");
    test_unreachable_target_stays_in_scene(data_root, save_root / "unreachable");
    test_null_world_session_new_game_scene(data_root, save_root / "null_world");
    test_multilayer_and_no_entrance_warning(data_root, save_root / "multilayer");
    test_ship_state_on_scene_teleport(data_root, save_root / "ship");
    test_forbidden_during_events_and_motion(data_root, save_root / "forbidden");
    test_normal_walk_exit_and_world_teleport_unchanged(data_root, save_root / "walk_exit");
    test_strings_and_render_screenshots(data_root, save_root / "render");

    fs::remove_all(save_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
