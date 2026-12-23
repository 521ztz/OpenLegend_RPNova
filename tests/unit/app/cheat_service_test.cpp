#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "openlegend/app/cheat_service.hpp"
#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/persistence/asset_fingerprints.hpp"
#include "openlegend/persistence/ordinary_slot.hpp"
#include "openlegend/render/display_resolution_presets.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/ui/cheat_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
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

    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        finish_title_startup(runtime);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            if (runtime.view_ == LegacyGameView::title &&
                runtime.title_menu_.screen() == ui::TitleScreen::new_game_options) {
                static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
            }
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
        OL_CHECK(runtime.view_ == LegacyGameView::name_entry);
        OL_CHECK(runtime.game_state_.snapshot() != nullptr);
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static bool start_battle(LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
        runtime.world_scene_transition_pending_ = false;
        runtime.world_scene_return_pending_ = false;
        runtime.load_transition_phase_ = LegacyGameRuntime::LoadTransitionPhase::none;
        runtime.battle_transition_phase_ = LegacyGameRuntime::BattleTransitionPhase::none;
    }

    static void set_scene_scripted_motion(LegacyGameRuntime& runtime, const bool v) noexcept {
        runtime.scene_motion_scripted_ = v;
    }

    static void set_queued_direction(
        LegacyGameRuntime& runtime,
        const std::optional<world::WorldDirection> dir) noexcept {
        runtime.queued_motion_direction_ = dir;
    }

    static void set_fade_effect(LegacyGameRuntime& runtime) noexcept {
        runtime.begin_scene_effect(LegacyGameRuntime::SceneEffectKind::fade_to_black, 4U);
    }

    static void set_pending_io(LegacyGameRuntime& runtime) noexcept {
        runtime.pending_io_ = LegacyGameRuntime::PendingIo::save;
    }

    static void clear_pending_io(LegacyGameRuntime& runtime) noexcept {
        runtime.pending_io_ = LegacyGameRuntime::PendingIo::none;
    }

    static void set_scene_question_presented(LegacyGameRuntime& runtime) noexcept {
        runtime.scene_question_presented_ = true;
    }

    static void open_game_menu(LegacyGameRuntime& runtime) {
        runtime.open_world_menu();
    }

    static model::RuntimeGameSnapshot* mutable_snapshot(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_state_.snapshot();
    }

    static const model::RangerState& baseline(const LegacyGameRuntime& runtime) noexcept {
        return runtime.startup_resources_.ranger();
    }

    static const persistence::OrdinarySlotContext slot_context(const LegacyGameRuntime& runtime) {
        return runtime.ordinary_slot_context();
    }

    static const std::optional<persistence::AssetFingerprints>& fingerprints(
        const LegacyGameRuntime& runtime) noexcept {
        return runtime.save_asset_fingerprints_;
    }

    static random::LegacyRandom random_copy(const LegacyGameRuntime& runtime) noexcept {
        return runtime.random_;
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static ui::CheatMenuController& cheat_menu_mut(LegacyGameRuntime& runtime) noexcept {
        return runtime.cheat_menu_;
    }

    static void set_scene_session(
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session) noexcept {
        runtime.scene_session_ = std::move(session);
    }

    static std::optional<std::pair<int, int>> enter_scene_at_walkable(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const scene::SceneDirection dir) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return std::nullopt;
        }
        const int dx = dir == scene::SceneDirection::right ? 1
            : dir == scene::SceneDirection::left ? -1 : 0;
        const int dy = dir == scene::SceneDirection::down ? 1
            : dir == scene::SceneDirection::up ? -1 : 0;
        constexpr std::size_t kExtent = static_cast<std::size_t>(scene::kSceneExtent);
        for (int y = 2; y < scene::kSceneExtent - 2; ++y) {
            for (int x = 2; x < scene::kSceneExtent - 2; ++x) {
                const auto tile = static_cast<std::size_t>(y) * kExtent +
                    static_cast<std::size_t>(x);
                const auto next_tile = static_cast<std::size_t>(y + dy) * kExtent +
                    static_cast<std::size_t>(x + dx);
                const auto scene_index = static_cast<std::size_t>(scene_id);
                if (snapshot->scene_value(scene_index, model::SceneLayer::building, tile).value_or(0) != 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::event_index, tile).value_or(-1) >= 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::building, next_tile).value_or(0) != 0 ||
                    snapshot->scene_value(scene_index, model::SceneLayer::event_index, next_tile).value_or(-1) >= 0) {
                    continue;
                }
                scene::SceneEntryOverride entry{};
                entry.x = static_cast<std::int16_t>(x);
                entry.y = static_cast<std::int16_t>(y);
                entry.direction = dir;
                if (!runtime.start_scene(scene_id, LegacyGameView::title, entry) ||
                    runtime.scene_session_ == nullptr) {
                    continue;
                }
                for (int i = 0; i < 64 &&
                     runtime.scene_session_->pending().kind != scene::SceneStepKind::stay;
                     ++i) {
                    const auto k = runtime.scene_session_->pending().kind;
                    if (k == scene::SceneStepKind::fade_from_black ||
                        k == scene::SceneStepKind::scene_title ||
                        k == scene::SceneStepKind::present) {
                        static_cast<void>(
                            runtime.scene_session_->resume(scene::SceneResponse::acknowledge));
                    } else {
                        break;
                    }
                }
                clear_effects(runtime);
                if (runtime.scene_session_->pending().kind == scene::SceneStepKind::stay &&
                    runtime.scene_session_->probe_step(dir) == scene::SceneStepProbe::walkable) {
                    return std::pair{x, y};
                }
            }
        }
        return std::nullopt;
    }

    static std::optional<std::int16_t> find_question_script(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return std::nullopt;
        }
        for (std::int16_t script_id = 0; script_id < 1200; ++script_id) {
            auto session = std::make_unique<scene::SceneSession>(
                runtime.data_root_,
                *snapshot,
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
                return std::nullopt;
            }
            auto step = session->begin_event(script_id, -1);
            for (int i = 0; i < 6 &&
                 (step.kind == scene::SceneStepKind::dialogue ||
                  step.kind == scene::SceneStepKind::present);
                 ++i) {
                step = session->resume(scene::SceneResponse::acknowledge);
            }
            if (step.kind == scene::SceneStepKind::question) {
                return script_id;
            }
        }
        return std::nullopt;
    }
};

}  // namespace openlegend::app

namespace {

namespace app = openlegend::app;
namespace model = openlegend::model;
namespace persistence = openlegend::persistence;
namespace input = openlegend::input;
namespace render = openlegend::render;
namespace compat = openlegend::compat;
namespace ui = openlegend::ui;
using Access = app::LegacyGameRuntimeTestAccess;

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name)
        : path(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

NODISCARD std::uint32_t peek_rng(const app::LegacyGameRuntime& runtime) noexcept {
    auto copy = Access::random_copy(runtime);
    return static_cast<std::uint32_t>(copy.bounded(0x7FFF));
}

void write_file_bytes(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    OL_CHECK(static_cast<bool>(out));
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string read_file_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    OL_CHECK(static_cast<bool>(in));
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_all_attribute_bounds_and_roundtrips(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_attrs");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 123U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    OL_CHECK(snap != nullptr);
    const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};

    // Put a second role in the party to confirm non-edited role stays untouched.
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    snap->ranger.roles[1].ever_joined = false;
    snap->ranger.roles[0].ever_joined = false;
    const auto untouched_role1 = snap->ranger.roles[1];
    const auto untouched_role2 = snap->ranger.roles[2];
    const auto untouched_items = snap->ranger.items;
    const auto untouched_magics = snap->ranger.magics;
    const auto untouched_scenes = snap->scene_events;
    const auto untouched_x = snap->ranger.header.word(model::header_word::main_map_x);
    const auto untouched_y = snap->ranger.header.word(model::header_word::main_map_y);
    const auto rng_before = peek_rng(runtime);

    // Every single attribute: min, max, below-min reject, above-max reject.
    for (const auto attr : model::kCheatAttributes) {
        if (attr == model::CheatAttribute::hp || attr == model::CheatAttribute::mp) {
            continue;
        }
        const auto bounds = model::cheat_attribute_bounds(
            attr, false, snap->ranger.roles[0].maximum_hp, snap->ranger.roles[0].maximum_mp);

        // Min allowed.
        const auto before_min = *snap;
        const std::array<app::CheatRoleEdit, 1> min_edit{{{attr, bounds.minimum}}};
        const auto r_min = app::apply_role_edits(*snap, 0U, min_edit, ctx);
        OL_CHECK(r_min.ok);
        OL_CHECK(model::role_attribute_value(snap->ranger.roles[0], attr) == bounds.minimum);
        *snap = before_min;

        // Max allowed.
        const std::array<app::CheatRoleEdit, 1> max_edit{{{attr, bounds.maximum}}};
        const auto r_max = app::apply_role_edits(*snap, 0U, max_edit, ctx);
        OL_CHECK(r_max.ok);
        OL_CHECK(model::role_attribute_value(snap->ranger.roles[0], attr) == bounds.maximum);
        *snap = before_min;

        // Below min rejected; snapshot unchanged.
        const std::array<app::CheatRoleEdit, 1> low_edit{{{attr, bounds.minimum - 1}}};
        const auto r_low = app::apply_role_edits(*snap, 0U, low_edit, ctx);
        OL_CHECK(!r_low.ok);
        OL_CHECK(*snap == before_min);

        // Above max rejected; snapshot unchanged.
        const std::array<app::CheatRoleEdit, 1> high_edit{{{attr, bounds.maximum + 1}}};
        const auto r_high = app::apply_role_edits(*snap, 0U, high_edit, ctx);
        OL_CHECK(!r_high.ok);
        OL_CHECK(*snap == before_min);
    }

    // Dynamic HP/MP bounds + lowering max_hp/max_mp clamps current hp/mp.
    snap->ranger.roles[0].maximum_hp = 500;
    snap->ranger.roles[0].hp = 480;
    snap->ranger.roles[0].maximum_mp = 400;
    snap->ranger.roles[0].mp = 350;
    {
        const std::array<app::CheatRoleEdit, 1> bad_hp{{{model::CheatAttribute::hp, 501}}};
        OL_CHECK(!app::apply_role_edits(*snap, 0U, bad_hp, ctx).ok);
        const std::array<app::CheatRoleEdit, 1> bad_mp{{{model::CheatAttribute::mp, 401}}};
        OL_CHECK(!app::apply_role_edits(*snap, 0U, bad_mp, ctx).ok);
        const std::array<app::CheatRoleEdit, 2> lower_caps{{
            {model::CheatAttribute::maximum_hp, 200},
            {model::CheatAttribute::maximum_mp, 150},
        }};
        OL_CHECK(app::apply_role_edits(*snap, 0U, lower_caps, ctx).ok);
        OL_CHECK(snap->ranger.roles[0].maximum_hp == 200);
        OL_CHECK(snap->ranger.roles[0].hp == 200);
        OL_CHECK(snap->ranger.roles[0].maximum_mp == 150);
        OL_CHECK(snap->ranger.roles[0].mp == 150);
    }

    // Pre-existing value above menu max is preserved when NOT modified.
    snap->ranger.roles[0].attack = 180;
    snap->ranger.roles[0].defence = 50;
    {
        const std::array<app::CheatRoleEdit, 1> only_def{{{model::CheatAttribute::defence, 77}}};
        OL_CHECK(app::apply_role_edits(*snap, 0U, only_def, ctx).ok);
        OL_CHECK(snap->ranger.roles[0].attack == 180);
        OL_CHECK(snap->ranger.roles[0].defence == 77);
    }

    // Level-only edit does NOT change any other stat.
    snap->ranger.roles[0].level = 5;
    const auto role0_before_level = snap->ranger.roles[0];
    {
        const std::array<app::CheatRoleEdit, 1> level_only{{{model::CheatAttribute::level, 20}}};
        OL_CHECK(app::apply_role_edits(*snap, 0U, level_only, ctx).ok);
        OL_CHECK(snap->ranger.roles[0].level == 20);
        OL_CHECK(snap->ranger.roles[0].attack == role0_before_level.attack);
        OL_CHECK(snap->ranger.roles[0].maximum_hp == role0_before_level.maximum_hp);
        OL_CHECK(snap->ranger.roles[0].maximum_mp == role0_before_level.maximum_mp);
        OL_CHECK(snap->ranger.roles[0].experience == role0_before_level.experience);
    }

    // Legacy save & reload roundtrip check + invariants.
    snap->ranger.roles[0].experience = 65535;
    snap->ranger.roles[0].iq = 95;
    snap->ranger.roles[0].mp_type = 2;
    snap->ranger.roles[0].attack_twice = 1;
    snap->ranger.roles[0].fame = 450;
    snap->ranger.roles[0].morality = 80;
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime), {})));
    const auto loaded = persistence::load_ordinary_slot(
        save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
    OL_CHECK(static_cast<bool>(loaded));
    OL_CHECK(loaded.snapshot->ranger.roles[0].level == 20);
    OL_CHECK(loaded.snapshot->ranger.roles[0].experience == 65535);
    OL_CHECK(loaded.snapshot->ranger.roles[0].iq == 95);
    OL_CHECK(loaded.snapshot->ranger.roles[0].mp_type == 2);
    OL_CHECK(loaded.snapshot->ranger.roles[0].attack_twice == 1);
    OL_CHECK(loaded.snapshot->ranger.roles[0].fame == 450);
    OL_CHECK(loaded.snapshot->ranger.roles[0].morality == 80);
    OL_CHECK(loaded.snapshot->ranger.roles[0].attack == 180);
    OL_CHECK(loaded.snapshot->ranger.roles[0].defence == 77);
    OL_CHECK(loaded.snapshot->ranger.roles[1] == untouched_role1);
    OL_CHECK(loaded.snapshot->ranger.roles[2] == untouched_role2);
    OL_CHECK(loaded.snapshot->ranger.items == untouched_items);
    OL_CHECK(loaded.snapshot->ranger.magics == untouched_magics);
    OL_CHECK(loaded.snapshot->scene_events == untouched_scenes);
    OL_CHECK(loaded.snapshot->ranger.header.word(model::header_word::main_map_x) == untouched_x);
    OL_CHECK(loaded.snapshot->ranger.header.word(model::header_word::main_map_y) == untouched_y);
    OL_CHECK(peek_rng(runtime) == rng_before);
}

void test_ngplus_save_roundtrip_and_full_heal(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_ngplus");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    model::NewGamePlusConfiguration ngplus{};
    ngplus.enabled = true;
    app::LegacyGameRuntime runtime{data_root, save_dir, 999U, app::GameResolution{426, 320},
        input::NameInputMethod::legacy, {}, ngplus};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    OL_CHECK(snap != nullptr);
    OL_CHECK(snap->configuration.enabled);

    const auto& fps = Access::fingerprints(runtime);
    OL_CHECK(fps.has_value());
    const app::CheatValidationContext ctx{&Access::baseline(runtime), &*fps};

    // Put role 1 in party; leave role 2 outside party with low stats.
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    snap->ranger.roles[0].maximum_hp = 200;
    snap->ranger.roles[0].hp = 10;
    snap->ranger.roles[0].maximum_mp = 150;
    snap->ranger.roles[0].mp = 5;
    snap->ranger.roles[0].physical_power = 20;
    snap->ranger.roles[0].hurt = 50;
    snap->ranger.roles[0].poison = 60;
    snap->ranger.roles[1].maximum_hp = 300;
    snap->ranger.roles[1].hp = 50;
    snap->ranger.roles[1].maximum_mp = 120;
    snap->ranger.roles[1].mp = 20;
    snap->ranger.roles[1].physical_power = 30;
    snap->ranger.roles[1].hurt = 40;
    snap->ranger.roles[1].poison = 30;
    snap->ranger.roles[2].hp = 1;
    snap->ranger.roles[2].hurt = 70;
    snap->ranger.roles[2].poison = 80;
    const auto role2_before = snap->ranger.roles[2];

    const auto heal_res = app::apply_party_full_heal(*snap, ctx);
    OL_CHECK(heal_res.ok && heal_res.changed);
    for (const std::size_t idx : {std::size_t{0}, std::size_t{1}}) {
        OL_CHECK(snap->ranger.roles[idx].hp == snap->ranger.roles[idx].maximum_hp);
        OL_CHECK(snap->ranger.roles[idx].mp == snap->ranger.roles[idx].maximum_mp);
        OL_CHECK(snap->ranger.roles[idx].physical_power == 100);
        OL_CHECK(snap->ranger.roles[idx].hurt == 0);
        OL_CHECK(snap->ranger.roles[idx].poison == 0);
    }
    OL_CHECK(snap->ranger.roles[2] == role2_before);

    // NG+ expanded bounds (exp > 65535, hp > 999, level > 30, attack > 100).
    const std::array<app::CheatRoleEdit, 5> ng_edits{{
        {model::CheatAttribute::level, 60},
        {model::CheatAttribute::experience, 500'000},
        {model::CheatAttribute::maximum_hp, 5'000},
        {model::CheatAttribute::maximum_mp, 4'000},
        {model::CheatAttribute::attack, 450},
    }};
    OL_CHECK(app::apply_role_edits(*snap, 0U, ng_edits, ctx).ok);

    // Save & reload TOML slot.
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime),
        "2026-12-23T06:00:00Z")));
    const auto loaded = persistence::load_ordinary_slot(
        save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
    OL_CHECK(static_cast<bool>(loaded));
    OL_CHECK(loaded.format == persistence::OrdinarySaveFormat::toml);
    OL_CHECK(loaded.snapshot->ranger.roles[0].level == 60);
    OL_CHECK(loaded.snapshot->ranger.roles[0].experience == 500'000);
    OL_CHECK(loaded.snapshot->ranger.roles[0].maximum_hp == 5'000);
    OL_CHECK(loaded.snapshot->ranger.roles[0].maximum_mp == 4'000);
    OL_CHECK(loaded.snapshot->ranger.roles[0].attack == 450);

    // Non-existent validation context fails cleanly without mutating snapshot.
    const app::CheatValidationContext bad_ctx{nullptr, nullptr};
    const auto before_fail = *snap;
    const std::array<app::CheatRoleEdit, 1> fail_edit{{{model::CheatAttribute::attack, 500}}};
    OL_CHECK(!app::apply_role_edits(*snap, 0U, fail_edit, bad_ctx).ok);
    OL_CHECK(*snap == before_fail);
}

void test_silver_cases(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_silver");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);
    app::LegacyGameRuntime runtime{data_root, save_dir, 7U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};

    // Clear inventory.
    for (std::size_t i = 0U; i < model::kInventoryCount; ++i) {
        snap->ranger.header.set_inventory(i, model::ItemId{-1}, 0);
    }

    // 1. Originally absent -> fill to 30000.
    OL_CHECK(app::current_silver(snap->ranger.header) == 0);
    OL_CHECK(app::apply_silver(*snap, 30000, true, ctx).ok);
    OL_CHECK(app::current_silver(snap->ranger.header) == 30000);

    // 2. Earn more silver after filling -> still saves cleanly in legacy int16_t format.
    OL_CHECK(snap->ranger.header.add_inventory(model::ItemId{174}, 500));
    OL_CHECK(app::current_silver(snap->ranger.header) == 30500);
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime), {})));
    const auto reloaded = persistence::load_ordinary_slot(
        save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
    OL_CHECK(static_cast<bool>(reloaded));
    OL_CHECK(app::current_silver(reloaded.snapshot->ranger.header) == 30500);

    // 3. Already > 30000 -> fill-to-max MUST NOT reduce it.
    const auto fill_over = app::apply_silver(*snap, 30000, true, ctx);
    OL_CHECK(fill_over.ok && !fill_over.changed);
    OL_CHECK(app::current_silver(snap->ranger.header) == 30500);

    // 4. Originally present -> set to 1234, then to 0.
    OL_CHECK(app::apply_silver(*snap, 1234, false, ctx).ok);
    OL_CHECK(app::current_silver(snap->ranger.header) == 1234);
    OL_CHECK(app::apply_silver(*snap, 0, false, ctx).ok);
    OL_CHECK(app::current_silver(snap->ranger.header) == 0);

    // 5. Inventory FULL (200/200 non-silver items) -> add_inventory returns true silently,
    //    but CheatService detects mismatch and rejects without modifying snapshot!
    for (std::size_t i = 0U; i < model::kInventoryCount; ++i) {
        snap->ranger.header.set_inventory(i, model::ItemId{1}, 1);
    }
    const auto full_before = *snap;
    const auto full_res = app::apply_silver(*snap, 30000, true, ctx);
    OL_CHECK(!full_res.ok);
    OL_CHECK(app::current_silver(snap->ranger.header) == 0);
    OL_CHECK(*snap == full_before);
}

void test_backup_rules() {
    TempDir tmp("openlegend_cheat_backup");
    const auto save_dir = tmp.path / "save";
    const auto backup_root = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);

    // 1. No saves found.
    {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        const auto res = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(res.status == app::CheatBackupStatus::no_saves_found);
    }

    // Create sample legacy + NG+ save files.
    write_file_bytes(save_dir / "R1.GRP", "ranger-data-1");
    write_file_bytes(save_dir / "S1.GRP", "scene-map-1");
    write_file_bytes(save_dir / "D1.GRP", "scene-event-1");
    write_file_bytes(save_dir / "ngplus" / "001.toml", "format = \"openlegend-ngplus\"\n");
    write_file_bytes(backup_root / "user_keep.txt", "do-not-delete");
    write_file_bytes(backup_root / "manual_folder" / "keep.bin", "manual");

    // 2. Success + completeness check.
    const auto fixed_time = std::chrono::system_clock::from_time_t(1'766'460'000);
    {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        opts.clock = [fixed_time]() { return fixed_time; };
        const auto res = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(res.status == app::CheatBackupStatus::created);
        OL_CHECK(res.file_count == 4U);
        OL_CHECK(read_file_bytes(res.backup_dir / "R1.GRP") == "ranger-data-1");
        OL_CHECK(read_file_bytes(res.backup_dir / "S1.GRP") == "scene-map-1");
        OL_CHECK(read_file_bytes(res.backup_dir / "D1.GRP") == "scene-event-1");
        OL_CHECK(read_file_bytes(res.backup_dir / "ngplus" / "001.toml") ==
                 "format = \"openlegend-ngplus\"\n");
        OL_CHECK(std::filesystem::exists(res.backup_dir / app::kCheatBackupManifestFileName));
    }

    // 3. Same-second duplicate backups get unique _01, _02 suffixes.
    {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        opts.clock = [fixed_time]() { return fixed_time; };
        const auto r2 = app::create_cheat_backup(save_dir, opts);
        const auto r3 = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(r2.status == app::CheatBackupStatus::created);
        OL_CHECK(r3.status == app::CheatBackupStatus::created);
        OL_CHECK(r2.backup_dir != r3.backup_dir);
    }

    // 4. Create 9 more -> total 12 managed backups -> pruned to 10; user files untouched!
    for (int i = 0; i < 9; ++i) {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        opts.clock = [fixed_time, i]() { return fixed_time + std::chrono::seconds(i + 1); };
        const auto r = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(r.status == app::CheatBackupStatus::created);
    }
    int managed_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(backup_root)) {
        if (entry.is_directory() &&
            entry.path().filename().string().rfind("cheat_", 0U) == 0U) {
            ++managed_count;
        }
    }
    OL_CHECK(managed_count == 10);
    OL_CHECK(read_file_bytes(backup_root / "user_keep.txt") == "do-not-delete");
    OL_CHECK(read_file_bytes(backup_root / "manual_folder" / "keep.bin") == "manual");

    // 5. Simulated copy failure & insufficient space do NOT prune existing backups or leave staging!
    {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        opts.clock = [fixed_time]() { return fixed_time + std::chrono::seconds(99); };
        opts.copy_file_override = [](const auto&, const auto&, std::string& err) {
            err = "simulated write error";
            return false;
        };
        const auto failed = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(failed.status == app::CheatBackupStatus::failed);
    }
    {
        app::CheatBackupOptions opts{};
        opts.backup_root = backup_root;
        opts.clock = [fixed_time]() { return fixed_time + std::chrono::seconds(100); };
        opts.space_check_override = [](const auto&, std::uint64_t, std::string& err) {
            err = "insufficient space";
            return false;
        };
        const auto no_space = app::create_cheat_backup(save_dir, opts);
        OL_CHECK(no_space.status == app::CheatBackupStatus::failed);
    }
    int managed_after_fail = 0;
    int staging_after_fail = 0;
    for (const auto& entry : std::filesystem::directory_iterator(backup_root)) {
        const auto name = entry.path().filename().string();
        if (name.rfind("cheat_", 0U) == 0U) ++managed_after_fail;
        if (name.rfind(".staging_", 0U) == 0U) ++staging_after_fail;
    }
    OL_CHECK(managed_after_fail == 10);
    OL_CHECK(staging_after_fail == 0);
}

void test_menu_guards_scene_return_and_flows(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_menu");
    const auto save_dir = tmp.path / "save";
    const auto backup_root = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 55U};
    OL_CHECK(runtime.valid());
    app::CheatBackupOptions backup_opts{};
    backup_opts.backup_root = backup_root;
    runtime.set_cheat_backup_options(backup_opts);
    runtime.set_gamepad_prompt_mode(true, false);

    // Forbidden on title screen.
    Access::finish_title_startup(runtime);
    OL_CHECK(!runtime.open_cheat_menu());
    OL_CHECK(runtime.view() == app::LegacyGameView::title);

    // Start world.
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));

    // Forbidden while minimap open.
    runtime.toggle_world_minimap();
    OL_CHECK(runtime.world_minimap_open());
    OL_CHECK(!runtime.open_cheat_menu());
    runtime.toggle_world_minimap();

    // Forbidden with queued motion / fade / pending IO / game_menu / settings.
    Access::set_queued_direction(runtime, openlegend::world::WorldDirection::right);
    OL_CHECK(!runtime.open_cheat_menu());
    Access::set_queued_direction(runtime, std::nullopt);

    Access::set_fade_effect(runtime);
    OL_CHECK(!runtime.open_cheat_menu());
    Access::clear_effects(runtime);

    Access::set_pending_io(runtime);
    OL_CHECK(!runtime.open_cheat_menu());
    Access::clear_pending_io(runtime);

    Access::open_game_menu(runtime);
    OL_CHECK(!runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));

    OL_CHECK(runtime.toggle_settings_menu());
    OL_CHECK(!runtime.open_cheat_menu());
    OL_CHECK(runtime.toggle_settings_menu());

    // Select hold timer: short press ignored, 600ms fires open_cheat_menu hook.
    {
        input::GamepadYesNoController pad;
        const auto t0 = std::chrono::steady_clock::now();
        static_cast<void>(pad.handle_button(compat::GamepadButton::back, true, false, t0));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{500}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        const auto actions = pad.take_special_actions();
        OL_CHECK(actions.size() == 1U && actions[0] == input::GamepadSpecialAction::open_cheat_menu);
    }

    // Open in world with no saves -> edit -> prompts confirm_no_save_backup!
    OL_CHECK(runtime.open_cheat_menu());
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    // Down twice -> level row (row 2), Right -> level + 1, Enter -> asks no-save backup!
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    const auto old_level = Access::mutable_snapshot(runtime)->ranger.roles[0].level;
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().draft_role().level == old_level + 1);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_no_save_backup);
    // Cancel modal (B) -> snapshot untouched!
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(Access::mutable_snapshot(runtime)->ranger.roles[0].level == old_level);
    // Confirm apply -> confirm no-save backup (A) -> applied!
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_no_save_backup);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(Access::mutable_snapshot(runtime)->ranger.roles[0].level == old_level + 1);

    // Progressive acceleration on repeat and reset on release.
    const auto exp_row_steps = 1;  // from level (2) -> experience (3)
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(exp_row_steps == 1 && runtime.cheat_menu().attr_cursor() == 3U);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, false));
    const auto exp_after_tap = runtime.cheat_menu().draft_role().experience;
    for (int i = 0; i < 12; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().draft_role().experience - exp_after_tap > 100);
    runtime.reset_cheat_menu_repeat();
    OL_CHECK(runtime.cheat_menu().hold_repeat_count() == 0U);

    // Unsaved draft triggers discard confirmation on tab switch and close.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::world);
    OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());

    // Enter scene: open/close via SceneSession tick(ui_requested) -> NO bounce-back!
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    Access::set_scene_scripted_motion(runtime, true);
    OL_CHECK(!runtime.open_cheat_menu());
    Access::set_scene_scripted_motion(runtime, false);

    OL_CHECK(runtime.open_cheat_menu());
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::scene);
    for (int i = 0; i < 8 &&
         Access::scene_session(runtime)->pending().kind != openlegend::scene::SceneStepKind::stay;
         ++i) {
        runtime.advance();
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
    }
    OL_CHECK(runtime.view() == app::LegacyGameView::scene);
    OL_CHECK(Access::scene_session(runtime)->pending().kind == openlegend::scene::SceneStepKind::stay);
    OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());
    // Player can actually walk after closing from scene (no menu bounce-back).
    if (auto* ss = Access::scene_session(runtime); ss != nullptr) {
        const int before_y = ss->scene_y();
        static_cast<void>(runtime.handle_world_input(false, false, true, false, false));
        runtime.advance();
        static_cast<void>(runtime.render());
        runtime.finish_presented_tick();
        OL_CHECK(runtime.view() == app::LegacyGameView::scene);
        OL_CHECK(ss->scene_y() != before_y);
    }

    // Forbidden during battle.
    OL_CHECK(Access::start_battle(runtime, 0));
    OL_CHECK(!runtime.open_cheat_menu());

    // Forbidden during scene question.
    const auto q_script = Access::find_question_script(runtime, 70);
    if (q_script.has_value()) {
        OL_CHECK(Access::enter_scene_at_walkable(runtime, 70, openlegend::scene::SceneDirection::down).has_value());
        static_cast<void>(Access::scene_session(runtime)->begin_event(*q_script, -1));
        Access::set_scene_question_presented(runtime);
        OL_CHECK(!runtime.open_cheat_menu());
    }

    // Extra Step A checks: A/B swap mapping, party member switch discard prompt,
    // backup failure notice (no state change), and silver >30000 fill-to-max UI guard.
    {
        input::GamepadYesNoController swapped_pad;
        swapped_pad.set_swap_ab(true);
        const auto t0 = std::chrono::steady_clock::now();
        const auto confirm_actions = swapped_pad.handle_button(compat::GamepadButton::east, true, false, t0);
        const auto cancel_actions = swapped_pad.handle_button(compat::GamepadButton::south, true, false, t0);
        OL_CHECK(!confirm_actions.empty() && confirm_actions[0].key == compat::HostKey::enter);
        OL_CHECK(!cancel_actions.empty() && cancel_actions[0].key == compat::HostKey::escape);
    }

    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    snap->ranger.header.set_inventory(0U, model::ItemId{174}, 30500);
    runtime.set_gamepad_prompt_mode(true, true);

    // Silver >30000 on UI: Right does not push higher; fill-to-max does not decrease.
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().draft_silver() == 30500);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(app::current_silver(snap->ranger.header) == 30500);
    OL_CHECK(!runtime.cheat_menu().status_notice().empty());

    // Party member switch with unsaved edit triggers discard prompt.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().has_role_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    OL_CHECK(runtime.cheat_menu().attr_cursor() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
    OL_CHECK(runtime.cheat_menu().has_role_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
    OL_CHECK(!runtime.cheat_menu().has_role_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));

    // UI backup failure: snapshot untouched and error notice shown.
    write_file_bytes(save_dir / "R1.GRP", "fake-save");
    app::CheatBackupOptions failing_opts{};
    failing_opts.backup_root = backup_root;
    failing_opts.copy_file_override = [](const auto&, const auto&, std::string& err) {
        err = "injected backup failure";
        return false;
    };
    runtime.set_cheat_backup_options(failing_opts);
    OL_CHECK(runtime.open_cheat_menu());
    const auto role0_before_backup_fail = snap->ranger.roles[0].level;
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(snap->ranger.roles[0].level == role0_before_backup_fail);
}

void write_composited_ppm(
    const std::filesystem::path& output_path,
    app::LegacyGameRuntime& runtime,
    const app::GameResolution res) {
    OL_CHECK(runtime.render());
    const auto nova_vp = compat::proportional_viewport(1280, 960, res.width, res.height);
    const int scale = nova_vp.presentation_scale;
    render::RgbaFramebuffer modern_ui;
    OL_CHECK(modern_ui.set_dimensions(res.width, res.height, scale));
    modern_ui.clear({0U, 0U, 0U, 0U});
    OL_CHECK(runtime.render_modern_ui(modern_ui));

    const auto& indexed = runtime.framebuffer();
    const auto& palette = indexed.palette();
    std::vector<std::uint8_t> base_rgba(
        static_cast<std::size_t>(res.width) * static_cast<std::size_t>(res.height) * 4U);
    const compat::IndexedFrameView view{indexed.pixels(), palette, res.width, res.height};
    OL_CHECK(compat::convert_indexed_frame_to_rgba(view, base_rgba));

    constexpr int kOutW = 1280;
    constexpr int kOutH = 960;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(kOutW) * kOutH * 3U, 0U);
    const int dst_x0 = static_cast<int>(nova_vp.x);
    const int dst_y0 = static_cast<int>(nova_vp.y);
    const int dst_w = static_cast<int>(nova_vp.width);
    const int dst_h = static_cast<int>(nova_vp.height);
    const int ui_w = modern_ui.pixel_width();
    const int ui_h = modern_ui.pixel_height();
    const auto ui_pixels = modern_ui.pixels();

    for (int y = 0; y < dst_h; ++y) {
        const int src_y = std::min(res.height - 1, y * res.height / dst_h);
        const int ui_y = std::min(ui_h - 1, y * ui_h / dst_h);
        for (int x = 0; x < dst_w; ++x) {
            const int src_x = std::min(res.width - 1, x * res.width / dst_w);
            const int ui_x = std::min(ui_w - 1, x * ui_w / dst_w);
            const auto base_idx =
                (static_cast<std::size_t>(src_y) * static_cast<std::size_t>(res.width) +
                 static_cast<std::size_t>(src_x)) * 4U;
            const auto ui_idx =
                (static_cast<std::size_t>(ui_y) * static_cast<std::size_t>(ui_w) +
                 static_cast<std::size_t>(ui_x)) * 4U;
            const std::uint32_t alpha = ui_pixels[ui_idx + 3U];
            const std::uint32_t inv = 255U - alpha;
            const auto dst_idx =
                (static_cast<std::size_t>(dst_y0 + y) * static_cast<std::size_t>(kOutW) +
                 static_cast<std::size_t>(dst_x0 + x)) * 3U;
            rgb[dst_idx + 0U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 0U] * alpha + base_rgba[base_idx + 0U] * inv) / 255U);
            rgb[dst_idx + 1U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 1U] * alpha + base_rgba[base_idx + 1U] * inv) / 255U);
            rgb[dst_idx + 2U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 2U] * alpha + base_rgba[base_idx + 2U] * inv) / 255U);
        }
    }

    std::filesystem::create_directories(output_path.parent_path());
    std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
    OL_CHECK(static_cast<bool>(out));
    out << "P6\n" << kOutW << ' ' << kOutH << "\n255\n";
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

void capture_screenshots_if_requested(const std::filesystem::path& data_root) {
    const char* out_env = std::getenv("OPENLEGEND_CAPTURE_CHEAT_SCREENSHOTS_DIR");
    if (out_env == nullptr || out_env[0] == '\0') {
        return;
    }
    const std::filesystem::path out_dir{out_env};
    TempDir tmp("openlegend_cheat_shots");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    for (const auto& preset : render::display_resolution_presets()) {
        const app::GameResolution res{preset.width, preset.height};
        const std::string tag = std::to_string(res.width) + "x" + std::to_string(res.height);
        app::LegacyGameRuntime runtime{data_root, save_dir, 12345U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        auto* snap = Access::mutable_snapshot(runtime);
        snap->ranger.header.set_team_member(1U, model::CharacterId{1});
        snap->ranger.header.set_team_member(2U, model::CharacterId{2});
        snap->ranger.header.set_inventory(0U, model::ItemId{174}, 1234);

        OL_CHECK(runtime.open_cheat_menu());
        // 1. Default attributes tab (party row focused).
        write_composited_ppm(out_dir / (tag + "_cheat_attrs_top.ppm"), runtime, res);

        // 2. Level row with preview & warning note.
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_attrs_level_edit.ppm"), runtime, res);

        // 3. Discard modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_modal_discard.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));

        // 4. Reopen, scroll to bottom attributes.
        OL_CHECK(runtime.open_cheat_menu());
        for (int i = 0; i < 24; ++i) {
            static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        }
        write_composited_ppm(out_dir / (tag + "_cheat_attrs_bottom.ppm"), runtime, res);

        // 5. Silver tab with edited preview.
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_silver_edit.ppm"), runtime, res);

        // 6. Discard and check silver > 30000 display.
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        snap->ranger.header.set_inventory(0U, model::ItemId{174}, 30500);
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_silver_over30k.ppm"), runtime, res);

        // 7. No-save-backup modal & backup error notice.
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_modal_nosave.ppm"), runtime, res);
    }
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_all_attribute_bounds_and_roundtrips(data_root);
    test_ngplus_save_roundtrip_and_full_heal(data_root);
    test_silver_cases(data_root);
    test_backup_rules();
    test_menu_guards_scene_return_and_flows(data_root);
    capture_screenshots_if_requested(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
