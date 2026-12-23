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
#include "openlegend/battle/battle_data.hpp"
#include "openlegend/battle/battle_setup.hpp"
#include "openlegend/model/practice.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/model/cheat_limits.hpp"
#include "openlegend/persistence/asset_fingerprints.hpp"
#include "openlegend/persistence/ordinary_slot.hpp"
#include "openlegend/render/display_resolution_presets.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/ui/cheat_menu.hpp"
#include "openlegend/ui/cheat_menu_renderer.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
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

    static void begin_attributes(LegacyGameRuntime& runtime) {
        auto* ranger = runtime.game_state_.ranger();
        OL_CHECK(ranger != nullptr);
        if (ranger == nullptr) {
            return;
        }
        runtime.name_editor_.emplace(runtime.data_root_, input::NameInputMethod::modern);
        runtime.name_editor_->handle_text_input(u8"張無忌");
        runtime.attribute_controller_ =
            std::make_unique<ui::NewGameAttributeController>(ranger->roles[0], runtime.random_);
        runtime.view_ = LegacyGameView::attributes;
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
namespace battle = openlegend::battle;
namespace model = openlegend::model;
namespace persistence = openlegend::persistence;
namespace input = openlegend::input;
namespace render = openlegend::render;
namespace resource = openlegend::resource;
namespace compat = openlegend::compat;
namespace text = openlegend::text;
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
    // Tab -> Down (sub_bar) -> Down (full heal row 0) -> Down (level row 1), Right -> level + 1, Enter -> asks no-save backup!
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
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
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().attr_cursor() == 2U);  // 0-based: 2 = experience
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, false));
    const auto exp_after_tap = runtime.cheat_menu().draft_role().experience;
    for (int i = 0; i < 12; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().draft_role().experience - exp_after_tap > 100);
    runtime.reset_cheat_menu_repeat();
    OL_CHECK(runtime.cheat_menu().hold_repeat_count() == 0U);

    // Unsaved draft triggers discard confirmation on back from content -> sub_bar -> tab -> close.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::content);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::sub_bar);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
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
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // enter silver content
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().draft_silver() == 30500);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(app::current_silver(snap->ranger.header) == 30500);
    OL_CHECK(!runtime.cheat_menu().status_notice().empty());

    // Party member switch with unsaved edit triggers discard prompt via L1/R1.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // attributes tab
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // sub_bar
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // full heal (0)
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // level (1)
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().has_role_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
    OL_CHECK(runtime.cheat_menu().has_role_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
    OL_CHECK(!runtime.cheat_menu().has_role_changes());
    OL_CHECK(runtime.close_cheat_menu_immediate());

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
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // full heal (0)
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // level (1)
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(snap->ranger.roles[0].level == role0_before_backup_fail);
}

void test_item_catalog_and_inventory_rules(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_items");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 4242U, app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    auto* snap = Access::mutable_snapshot(runtime);
    const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};
    const auto rng_before = peek_rng(runtime);

    // 1. Real DOS RANGER.GRP catalog check: 199 non-silver items, exact category counts.
    const auto catalog = app::build_cheat_item_catalog(snap->ranger);
    OL_CHECK(catalog.size() == 199U);
    std::array<std::size_t, model::kCheatItemCategoryCount> cat_counts{};
    bool saw_silver = false;
    for (const auto& entry : catalog) {
        if (entry.item_id == model::kCheatSilverItemId) {
            saw_silver = true;
        }
        OL_CHECK(!entry.name.empty());
        ++cat_counts[static_cast<std::size_t>(entry.category)];
        if (entry.item_id >= 144 && entry.item_id <= 157) {
            OL_CHECK(entry.category == model::CheatItemCategory::heavenly_book);
            OL_CHECK(model::cheat_item_requires_story_warning(entry.category));
        }
    }
    OL_CHECK(!saw_silver);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::medicine)] == 39U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::weapon)] == 15U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::armor)] == 5U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::manual)] == 57U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::hidden_weapon)] == 10U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::other)] == 59U);
    OL_CHECK(cat_counts[static_cast<std::size_t>(model::CheatItemCategory::heavenly_book)] == 14U);
    OL_CHECK(model::cheat_item_requires_story_warning(model::CheatItemCategory::other));
    OL_CHECK(model::cheat_item_requires_story_warning(model::CheatItemCategory::heavenly_book));
    OL_CHECK(!model::cheat_item_requires_story_warning(model::CheatItemCategory::medicine));
    OL_CHECK(!model::cheat_item_requires_story_warning(model::CheatItemCategory::weapon));
    OL_CHECK(!model::cheat_item_requires_story_warning(model::CheatItemCategory::armor));
    OL_CHECK(!model::cheat_item_requires_story_warning(model::CheatItemCategory::manual));
    OL_CHECK(!model::cheat_item_requires_story_warning(model::CheatItemCategory::hidden_weapon));

    // 2. Synthetic invalid / unnamed / bad-Big5 item records are skipped.
    {
        auto synthetic = snap->ranger;
        synthetic.items[0].set_word(model::item_word::id, -1);
        synthetic.items[1].set_word(model::item_word::id, 99);
        auto clear_names = [](model::ItemRecord& rec) {
            for (std::size_t i = 0U; i < model::item_word::name_bytes; ++i) {
                rec.bytes[model::item_word::name_byte + i] = 0U;
            }
            for (std::size_t i = 0U; i < model::item_word::secondary_name_count * 2U; ++i) {
                rec.bytes[model::item_word::secondary_name_begin * 2U + i] = 0U;
            }
        };
        clear_names(synthetic.items[2]);  // empty
        clear_names(synthetic.items[3]);  // whitespace-only
        synthetic.items[3].bytes[model::item_word::secondary_name_begin * 2U] = ' ';
        synthetic.items[3].bytes[model::item_word::secondary_name_begin * 2U + 1U] = ' ';
        clear_names(synthetic.items[4]);  // invalid Big5 lead byte
        synthetic.items[4].bytes[model::item_word::secondary_name_begin * 2U] = 0xFFU;
        synthetic.items[4].bytes[model::item_word::secondary_name_begin * 2U + 1U] = 0xFEU;

        const auto filtered = app::build_cheat_item_catalog(synthetic);
        OL_CHECK(filtered.size() == 194U);
    }

    // Clear inventory for deterministic mutation checks.
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        snap->ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }
    const auto untouched_roles = snap->ranger.roles;
    const auto untouched_scenes = snap->scene_events;
    const auto untouched_x = snap->ranger.header.word(model::header_word::main_map_x);
    const auto untouched_y = snap->ranger.header.word(model::header_word::main_map_y);

    // 3. Add, increase, decrease, remove (with dense compaction).
    auto res = app::apply_item_quantity(*snap, 0, 5, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 5);
    res = app::apply_item_quantity(*snap, 0, 25, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 25);
    res = app::apply_item_quantity(*snap, 0, 10, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 10);
    res = app::apply_item_quantity(*snap, 1, 7, ctx);
    OL_CHECK(res.ok && res.changed);
    res = app::apply_item_quantity(*snap, 0, 0, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 0);
    OL_CHECK(snap->ranger.header.inventory_item(0).value == 1);
    OL_CHECK(snap->ranger.header.inventory_count(0) == 7);
    OL_CHECK(snap->ranger.header.inventory_item(1).value == -1);

    // 4. Bounds 0..999 and invalid IDs (-1, 174, out-of-range).
    OL_CHECK(app::apply_item_quantity(*snap, 2, 999, ctx).ok);
    OL_CHECK(app::current_item_count(snap->ranger.header, 2) == 999);
    const auto before_oob = *snap;
    OL_CHECK(!app::apply_item_quantity(*snap, 2, -1, ctx).ok);
    OL_CHECK(!app::apply_item_quantity(*snap, 2, 1000, ctx).ok);
    OL_CHECK(!app::apply_item_quantity(*snap, -1, 1, ctx).ok);
    OL_CHECK(!app::apply_item_quantity(*snap, model::kCheatSilverItemId, 1, ctx).ok);
    OL_CHECK(!app::apply_item_quantity(*snap, 250, 1, ctx).ok);
    OL_CHECK(*snap == before_oob);

    // 5. Existing count > 999 is preserved when unchanged; reducing to 999 works.
    snap->ranger.header.set_inventory(2, model::ItemId{3}, 1500);
    res = app::apply_item_quantity(*snap, 3, 1500, ctx);
    OL_CHECK(res.ok && !res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 3) == 1500);
    res = app::apply_item_quantity(*snap, 3, 999, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 3) == 999);

    // 6. Full 200 slots: adding a missing item fails cleanly; increasing existing succeeds.
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        snap->ranger.header.set_inventory(slot, model::ItemId{static_cast<std::int16_t>(slot)}, 1);
    }
    const auto full_before = *snap;
    // Wait: slot 0..199 covers all IDs 0..199. Put ID 0 twice and free slot for 199 so 199 is missing.
    snap->ranger.header.set_inventory(199, model::ItemId{0}, 1);
    const auto full_missing_199 = *snap;
    res = app::apply_item_quantity(*snap, 199, 1, ctx);
    OL_CHECK(!res.ok);
    OL_CHECK(*snap == full_missing_199);
    // Existing item 5 can still be increased even when 200 slots are full.
    res = app::apply_item_quantity(*snap, 5, 10, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 5) == 10);
    // Restore clean inventory for duplicate test.
    (void)full_before;
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        snap->ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }

    // 7. Duplicate slots: summed total, increase doesn't double-add, decrease spans, zero removes all.
    snap->ranger.header.set_inventory(0, model::ItemId{4}, 3);
    snap->ranger.header.set_inventory(1, model::ItemId{5}, 2);
    snap->ranger.header.set_inventory(2, model::ItemId{4}, 2);
    OL_CHECK(app::current_item_count(snap->ranger.header, 4) == 5);
    res = app::apply_item_quantity(*snap, 4, 9, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 4) == 9);
    OL_CHECK(snap->ranger.header.inventory_count(0) == 7);
    OL_CHECK(snap->ranger.header.inventory_count(2) == 2);
    res = app::apply_item_quantity(*snap, 4, 1, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 4) == 1);
    res = app::apply_item_quantity(*snap, 4, 0, ctx);
    OL_CHECK(res.ok && res.changed);
    OL_CHECK(app::current_item_count(snap->ranger.header, 4) == 0);
    OL_CHECK(snap->ranger.header.inventory_item(0).value == 5);
    OL_CHECK(snap->ranger.header.inventory_item(1).value == -1);

    // 8. In-use items: equipped weapon & practiced manual cannot be set to 0, but can be > 0.
    // Unjoined NPCs (楊過 106, 岳老三 123) must NOT block setting to 0 when unused by party.
    OL_CHECK(!app::find_item_usage(snap->ranger, 106).has_value());
    OL_CHECK(!app::find_item_usage(snap->ranger, 123).has_value());
    OL_CHECK(app::apply_item_quantity(*snap, 106, 2, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, 106, 0, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, 123, 2, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, 123, 0, ctx).ok);

    // Find first weapon (item_type==1, eq==0) and first manual (item_type==2).
    std::int16_t weapon_id = -1;
    std::int16_t manual_id = -1;
    for (const auto& entry : catalog) {
        if (weapon_id < 0 && entry.category == model::CheatItemCategory::weapon) {
            weapon_id = entry.item_id;
        }
        if (manual_id < 0 && entry.category == model::CheatItemCategory::manual) {
            manual_id = entry.item_id;
        }
    }
    OL_CHECK(weapon_id >= 0 && manual_id >= 0);
    OL_CHECK(app::apply_item_quantity(*snap, weapon_id, 2, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, manual_id, 2, ctx).ok);
    OL_CHECK(battle::equip_role_item(snap->ranger, 0, weapon_id));
    OL_CHECK(battle::assign_role_practice_item(snap->ranger, 0, manual_id));
    const auto w_usage = app::find_item_usage(snap->ranger, weapon_id);
    const auto m_usage = app::find_item_usage(snap->ranger, manual_id);
    OL_CHECK(w_usage.has_value() && w_usage->equipped);
    OL_CHECK(m_usage.has_value() && m_usage->practicing);
    const auto before_in_use = *snap;
    res = app::apply_item_quantity(*snap, weapon_id, 0, ctx);
    OL_CHECK(!res.ok);
    OL_CHECK(res.error.find("裝備") != std::string::npos);
    res = app::apply_item_quantity(*snap, manual_id, 0, ctx);
    OL_CHECK(!res.ok);
    OL_CHECK(res.error.find("修煉") != std::string::npos);
    OL_CHECK(*snap == before_in_use);
    OL_CHECK(app::apply_item_quantity(*snap, weapon_id, 3, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, weapon_id, 1, ctx).ok);
    OL_CHECK(app::apply_item_quantity(*snap, manual_id, 1, ctx).ok);

    // 9. Legacy save & reload roundtrip check.
    OL_CHECK(app::apply_item_quantity(*snap, 144, 1, ctx).ok);
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime), {})));
    const auto loaded = persistence::load_ordinary_slot(
        save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
    OL_CHECK(static_cast<bool>(loaded));
    OL_CHECK(app::current_item_count(loaded.snapshot->ranger.header, weapon_id) == 1);
    OL_CHECK(app::current_item_count(loaded.snapshot->ranger.header, manual_id) == 1);
    OL_CHECK(app::current_item_count(loaded.snapshot->ranger.header, 144) == 1);
    OL_CHECK(app::current_item_count(loaded.snapshot->ranger.header, 5) == 2);
    OL_CHECK(loaded.snapshot->ranger.roles[1] == untouched_roles[1]);
    OL_CHECK(loaded.snapshot->scene_events == untouched_scenes);
    OL_CHECK(loaded.snapshot->ranger.header.word(model::header_word::main_map_x) == untouched_x);
    OL_CHECK(loaded.snapshot->ranger.header.word(model::header_word::main_map_y) == untouched_y);
    OL_CHECK(peek_rng(runtime) == rng_before);

    // 10. New Game+ TOML save & reload roundtrip check.
    TempDir ng_tmp("openlegend_cheat_items_ng");
    const auto ng_save_dir = ng_tmp.path / "save";
    std::filesystem::create_directories(ng_save_dir);
    model::NewGamePlusConfiguration ngplus{};
    ngplus.enabled = true;
    app::LegacyGameRuntime ng_runtime{
        data_root, ng_save_dir, 9999U, app::GameResolution{426, 320},
        input::NameInputMethod::legacy, {}, ngplus};
    OL_CHECK(ng_runtime.valid());
    Access::load_new_game_snapshot(ng_runtime);
    auto* ng_snap = Access::mutable_snapshot(ng_runtime);
    const auto& ng_fps = Access::fingerprints(ng_runtime);
    OL_CHECK(ng_fps.has_value());
    const app::CheatValidationContext ng_ctx{&Access::baseline(ng_runtime), &*ng_fps};
    OL_CHECK(app::apply_item_quantity(*ng_snap, 0, 123, ng_ctx).ok);
    OL_CHECK(app::apply_item_quantity(*ng_snap, 144, 1, ng_ctx).ok);
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        ng_save_dir, persistence::SaveSlot::one, *ng_snap, Access::slot_context(ng_runtime),
        "2026-12-23T08:00:00Z")));
    const auto ng_loaded = persistence::load_ordinary_slot(
        ng_save_dir, persistence::SaveSlot::one, Access::slot_context(ng_runtime));
    OL_CHECK(static_cast<bool>(ng_loaded));
    OL_CHECK(ng_loaded.format == persistence::OrdinarySaveFormat::toml);
    OL_CHECK(app::current_item_count(ng_loaded.snapshot->ranger.header, 0) == 123);
    OL_CHECK(app::current_item_count(ng_loaded.snapshot->ranger.header, 144) == 1);
}

void test_item_menu_ui_flows_and_edge_cases(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_items_ui");
    const auto save_dir = tmp.path / "save";
    const auto backup_root = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);
    write_file_bytes(save_dir / "R1.GRP", "fake-save-r1");

    app::LegacyGameRuntime runtime{data_root, save_dir, 777U, app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    app::CheatBackupOptions backup_opts{};
    backup_opts.backup_root = backup_root;
    runtime.set_cheat_backup_options(backup_opts);
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);

    // Clear inventory, seed item 143 (其他), item 144 (天書), item 0 (藥品 with >999), and equip weapon.
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        snap->ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }
    snap->ranger.header.set_inventory(0, model::ItemId{0}, 1200);
    snap->ranger.header.set_inventory(1, model::ItemId{143}, 2);
    snap->ranger.header.set_inventory(2, model::ItemId{144}, 1);
    const auto catalog = app::build_cheat_item_catalog(snap->ranger);
    std::int16_t weapon_id = -1;
    for (const auto& entry : catalog) {
        if (entry.category == model::CheatItemCategory::weapon) {
            weapon_id = entry.item_id;
            break;
        }
    }
    OL_CHECK(weapon_id >= 0);
    snap->ranger.header.set_inventory(3, model::ItemId{weapon_id}, 1);
    OL_CHECK(battle::equip_role_item(snap->ranger, 0, weapon_id));

    // 1. Tab cycling across all 5 tabs: attributes -> silver -> items -> magics -> assist -> attributes.
    OL_CHECK(runtime.open_cheat_menu());
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::magics);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::assist);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::assist);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::magics);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().filtered_item_count() == 199U);
    OL_CHECK(runtime.cheat_menu().item_page_count() == 25U);

    // 2. First page & last page boundaries + partial last page clamping.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    // Left on page 0 row 0 goes to top category row without changing category.
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    // Re-enter item 0 before jumping across pages.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    // Move to row 7 of page 0, jump all pages to last page (page 24 has 7 items: indices 192..198).
    for (int i = 0; i < 7; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    OL_CHECK(runtime.cheat_menu().item_index() == 7U);
    for (int p = 0; p < 30; ++p) {
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().item_current_page() == 24U);
    OL_CHECK(runtime.cheat_menu().item_index() == 198U);
    // Holding Down at last item stops cleanly without wrapping.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false, std::nullopt, true));
    OL_CHECK(runtime.cheat_menu().item_index() == 198U);
    // Return to page 0.
    for (int p = 0; p < 30; ++p) {
        static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().item_current_page() == 0U);

    // 3. Item 0 (>999 = 1200): Right/Up/Enter keep 1200; Down drops to 999; hold keys & paging guard.
    while (runtime.cheat_menu().item_index() > 0U) {
        static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false, std::nullopt, true));
    }
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::edit_item_quantity);
    OL_CHECK(runtime.direction_repeat_context() == input::DirectionRepeatContext::menu);
    OL_CHECK(!runtime.gamepad_paging_active());
    OL_CHECK(runtime.cheat_menu().editing_item_original() == 1200);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false, std::nullopt, true));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 1200);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 1200);
    // Reopen, test Left/Down from 1200 -> 999, then hold Down -> 0, then cancel with Esc.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 999);
    for (int i = 0; i < 120; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 0);
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 10);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 11);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 10);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(app::current_item_count(snap->ranger.header, 0) == 1200);

    // 4. Non-story medicine (item 1) applies directly without story warning.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().filtered_item_at(runtime.cheat_menu().item_index())->item_id == 1);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(app::current_item_count(snap->ranger.header, 1) == 2);

    // 5. Story warning for 其他 (item 143) & 天書 (item 144) on both increase and decrease.
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    // Switch category left from all(0) -> heavenly_book(7) -> other(6) via L1.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::heavenly_book);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().filtered_item_at(0)->item_id == 144);
    // Decrease 1 -> 0: opens confirm_story_item; Esc cancels.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_story_item);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(app::current_item_count(snap->ranger.header, 144) == 1);
    // Increase 1 -> 2: opens confirm_story_item; Enter applies.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_story_item);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(app::current_item_count(snap->ranger.header, 144) == 2);

    // 其他 (item 143): find it in category other(6) and verify decrease warning + cancel.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::other);
    bool found_143 = false;
    for (std::size_t i = 0U; i < runtime.cheat_menu().filtered_item_count(); ++i) {
        if (runtime.cheat_menu().filtered_item_at(runtime.cheat_menu().item_index())->item_id == 143) {
            found_143 = true;
            break;
        }
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    OL_CHECK(found_143);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_story_item);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(app::current_item_count(snap->ranger.header, 143) == 2);

    // 6. In-use item via UI blocked with error notice and no backup created.
    OL_CHECK(runtime.close_cheat_menu_immediate());
    std::filesystem::remove_all(backup_root);
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // items
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // category row
    // Category weapon(2).
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::weapon);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    bool found_weapon = false;
    for (std::size_t i = 0U; i < runtime.cheat_menu().filtered_item_count(); ++i) {
        if (runtime.cheat_menu().filtered_item_at(runtime.cheat_menu().item_index())->item_id == weapon_id) {
            found_weapon = true;
            break;
        }
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    OL_CHECK(found_weapon);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().editing_item_draft() == 0);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(app::current_item_count(snap->ranger.header, weapon_id) == 1);
    OL_CHECK(!std::filesystem::exists(backup_root));

    // 7. Backup failure via UI rejects item edit and preserves snapshot.
    app::CheatBackupOptions fail_opts{};
    fail_opts.backup_root = backup_root;
    fail_opts.copy_file_override = [](const auto&, const auto&, std::string& err) {
        err = "injected failure";
        return false;
    };
    runtime.set_cheat_backup_options(fail_opts);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(app::current_item_count(snap->ranger.header, weapon_id) == 1);
    OL_CHECK(runtime.close_cheat_menu_immediate());

    // 8. Empty category controller + renderer safety check.
    ui::CheatMenuController empty_menu;
    std::vector<ui::CheatItemEntry> one_med{{0, model::CheatItemCategory::medicine, u8"康倍特", 1, false, false, false, {}}};
    empty_menu.open(
        {{0U, u8"小俠"}}, 0U, snap->ranger.roles[0], 100, false, std::move(one_med));
    static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // assist
    static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // magics
    static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // items tab
    static_cast<void>(empty_menu.handle_key(input::legacy_key::down));     // category row
    // Move to 暗器(5): R1 5 times.
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(empty_menu.handle_key(input::legacy_key::page_down));
    }
    OL_CHECK(empty_menu.item_category() == model::CheatItemCategory::hidden_weapon);
    OL_CHECK(empty_menu.filtered_item_count() == 0U);
    OL_CHECK(empty_menu.item_page_count() == 0U);
    static_cast<void>(empty_menu.handle_key(input::legacy_key::down));
    static_cast<void>(empty_menu.handle_key(input::legacy_key::up));
    static_cast<void>(empty_menu.handle_key(input::legacy_key::enter));
    OL_CHECK(empty_menu.item_on_category_row());
    OL_CHECK(empty_menu.modal() == ui::CheatMenuModal::none);

    const resource::DataRoot root{data_root};
    ui::ModernUiRenderer ui_renderer{root};
    OL_CHECK(ui_renderer.valid());
    render::RgbaFramebuffer fb;
    OL_CHECK(fb.set_dimensions(426, 320, 3));
    ui::CheatMenuRenderer cheat_renderer;
    OL_CHECK(cheat_renderer.render(
        empty_menu, text::YesNoPromptStyle::gamepad_ab, runtime.framebuffer().palette(),
        ui_renderer, fb));
}

void test_item_list_left_right_navigation_rules(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_items_lr");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 2026U, app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);

    // Rule 1: Single-item category (highest priority) — Left/Right do nothing; Up returns to category row.
    {
        ui::CheatMenuController single_menu;
        single_menu.open(
            {{0U, u8"小俠"}}, 0U, snap->ranger.roles[0], 0, false,
            {{0, model::CheatItemCategory::medicine, u8"康倍特", 1, false, false, false, {}}});
        static_cast<void>(single_menu.handle_key(input::legacy_key::page_up));  // assist
        static_cast<void>(single_menu.handle_key(input::legacy_key::page_up));  // magics
        static_cast<void>(single_menu.handle_key(input::legacy_key::page_up));  // items tab
        static_cast<void>(single_menu.handle_key(input::legacy_key::down));     // category row
        static_cast<void>(single_menu.handle_key(input::legacy_key::down));     // item 0
        OL_CHECK(!single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_index() == 0U);

        static_cast<void>(single_menu.handle_key(input::legacy_key::left, false));
        OL_CHECK(!single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_index() == 0U);
        static_cast<void>(single_menu.handle_key(input::legacy_key::left, true));
        OL_CHECK(!single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_index() == 0U);
        static_cast<void>(single_menu.handle_key(input::legacy_key::right, false));
        OL_CHECK(!single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_index() == 0U);
        static_cast<void>(single_menu.handle_key(input::legacy_key::right, true));
        OL_CHECK(!single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_index() == 0U);

        static_cast<void>(single_menu.handle_key(input::legacy_key::up, false));
        OL_CHECK(single_menu.item_on_category_row());
        OL_CHECK(single_menu.item_category() == model::CheatItemCategory::all);
    }

    // Rule 2 & 3: Multi-page category (全部: 199 items, 25 pages, last page has 7 items < 8).
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // items
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // category row
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    OL_CHECK(runtime.cheat_menu().filtered_item_count() == 199U);
    OL_CHECK(runtime.cheat_menu().item_page_count() == 25U);

    // First page other row (row 3): Left jumps to row 0; Left again enters category row (category unchanged).
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    OL_CHECK(runtime.cheat_menu().item_index() == 3U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);

    // Middle page (page 1 row 3, index 11): Left -> page 0 row 3 (3); Right -> page 2 row 3 (19).
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 11U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 3U);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 19U);

    // Last page < 8 items (page 24, indices 192..198).
    for (int p = 0; p < 22; ++p) {
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    }
    OL_CHECK(runtime.cheat_menu().item_current_page() == 24U);
    OL_CHECK(runtime.cheat_menu().item_index() == 195U);  // page 24 row 3
    // On last page, not on last row: Right jumps to last item (198).
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 198U);
    // Already on last row: Right is a no-op.
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 198U);
    // From page 23 row 7 (191): Right clamps cleanly to last item (198).
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 190U);  // page 23 row 6
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 191U);  // page 23 row 7
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 198U);

    // Rule 4: Single page with > 1 items (防具: 5 items, indices 0..4).
    OL_CHECK(runtime.close_cheat_menu_immediate());
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // items
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // category row
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));  // 藥品
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));  // 武器
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));  // 防具
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::armor);
    OL_CHECK(runtime.cheat_menu().filtered_item_count() == 5U);
    OL_CHECK(runtime.cheat_menu().item_page_count() == 1U);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 2U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::armor);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 2U);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 4U);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 4U);

    // Rule 5: Hold Left stops at page 0; jumping to row 0 and entering category row each require
    // releasing and pressing again; on category row, Left/Right no longer switch category.
    OL_CHECK(runtime.close_cheat_menu_immediate());
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // items
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // category row
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // item 0
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 19U);  // page 2 row 3

    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));
    OL_CHECK(runtime.cheat_menu().item_index() == 11U);  // page 1 row 3
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    OL_CHECK(runtime.cheat_menu().item_index() == 3U);   // page 0 row 3
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    }
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 3U);

    // Release & re-press Left -> jump to row 0; further repeats must stay at row 0.
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    }
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);

    // Release & re-press Left -> enter category row (category unchanged); further repeats must not switch.
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);

    // Release & re-press Left on category row -> category stays 全部 (Left/Right disabled on category row).
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    for (int i = 0; i < 5; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));
    }
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    OL_CHECK(runtime.close_cheat_menu_immediate());

    // Rule 6: D-pad and Left Stick produce identical state at every single step.
    struct NavState {
        bool on_cat{};
        model::CheatItemCategory cat{};
        std::size_t idx{};
        bool operator==(const NavState&) const = default;
    };
    auto run_sequence = [&](const bool use_stick) {
        std::vector<NavState> trace;
        app::LegacyGameRuntime seq_rt{data_root, save_dir, 2027U, app::GameResolution{426, 320}};
        OL_CHECK(seq_rt.valid());
        Access::load_new_game_snapshot(seq_rt);
        OL_CHECK(Access::start_world(seq_rt));
        OL_CHECK(seq_rt.open_cheat_menu());
        static_cast<void>(seq_rt.handle_key(input::legacy_key::page_up, false, false));  // assist
        static_cast<void>(seq_rt.handle_key(input::legacy_key::page_up, false, false));  // magics
        static_cast<void>(seq_rt.handle_key(input::legacy_key::page_up, false, false));  // items
        static_cast<void>(seq_rt.handle_key(input::legacy_key::down, false, false));  // category row
        // Move to page 2 row 3 (index 19).
        static_cast<void>(seq_rt.handle_key(input::legacy_key::down, false, false));
        for (int i = 0; i < 3; ++i) {
            static_cast<void>(seq_rt.handle_key(input::legacy_key::down, false, false));
        }
        static_cast<void>(seq_rt.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(seq_rt.handle_key(input::legacy_key::right, false, false));

        input::GamepadYesNoController gamepad;
        gamepad.set_swap_ab(false);
        gamepad.set_paging_active(true);
        input::IsometricMoveController stick;
        input::KeyRepeatController repeat{
            std::chrono::milliseconds{250},
            std::chrono::milliseconds{300},
            std::chrono::milliseconds{100}};
        input::LegacyKeyboard keyboard;
        auto now = std::chrono::steady_clock::time_point{std::chrono::seconds{1}};
        repeat.set_context(input::DirectionRepeatContext::menu, now);
        compat::HostKey active_stick_key = compat::HostKey::unknown;

        auto dispatch = [&](const compat::HostKey key, const bool is_rep) {
            keyboard.handle_host_key(key, true);
            const auto translated = keyboard.last_key();
            if (translated != 0U) {
                static_cast<void>(seq_rt.handle_key(translated, false, false, std::nullopt, is_rep));
            }
            if (!is_rep) {
                // Keep state realistic for next synthetic release.
            }
        };

        auto press_dir = [&](const bool is_left) {
            if (use_stick) {
                const auto dir = stick.update_menu_stick(is_left ? -1.0f : 1.0f, 0.0f);
                OL_CHECK(dir.has_value());
                if (dir.has_value()) {
                    active_stick_key = input::host_key_for_grid_direction(*dir);
                    if (repeat.handle_key_down(active_stick_key, false, now)) {
                        dispatch(active_stick_key, false);
                    }
                }
            } else {
                const auto btn = is_left ? compat::GamepadButton::dpad_left
                                         : compat::GamepadButton::dpad_right;
                const auto actions = gamepad.handle_button(btn, true, false, now);
                for (const auto& act : actions) {
                    if (act.pressed && repeat.handle_key_down(act.key, false, now)) {
                        dispatch(act.key, false);
                    }
                }
            }
        };

        auto release_dir = [&](const bool is_left) {
            if (use_stick) {
                static_cast<void>(stick.update_menu_stick(0.0f, 0.0f));
                if (active_stick_key != compat::HostKey::unknown) {
                    repeat.handle_key_up(active_stick_key, now);
                    keyboard.handle_host_key(active_stick_key, false);
                    active_stick_key = compat::HostKey::unknown;
                }
            } else {
                const auto btn = is_left ? compat::GamepadButton::dpad_left
                                         : compat::GamepadButton::dpad_right;
                const auto actions = gamepad.handle_button(btn, false, false, now);
                for (const auto& act : actions) {
                    repeat.handle_key_up(act.key, now);
                    keyboard.handle_host_key(act.key, false);
                }
            }
        };

        auto tick_repeats = [&](const int count) {
            for (int i = 0; i < count; ++i) {
                now += std::chrono::milliseconds{400};
                if (const auto rep_key = repeat.take_menu_repeat(now); rep_key.has_value()) {
                    keyboard.handle_host_key(*rep_key, false);
                    dispatch(*rep_key, true);
                }
                trace.push_back({
                    seq_rt.cheat_menu().item_on_category_row(),
                    seq_rt.cheat_menu().item_category(),
                    seq_rt.cheat_menu().item_index(),
                });
            }
        };

        auto record = [&]() {
            trace.push_back({
                seq_rt.cheat_menu().item_on_category_row(),
                seq_rt.cheat_menu().item_category(),
                seq_rt.cheat_menu().item_index(),
            });
        };

        // Hold Left from page 2 row 3 -> stops at page 0 row 3.
        press_dir(true); record();
        tick_repeats(4);
        release_dir(true);

        // Press Left -> jumps to page 0 row 0; hold must stay.
        press_dir(true); record();
        tick_repeats(2);
        release_dir(true);

        // Press Left -> enters category row (still 全部); hold must not switch.
        press_dir(true); record();
        tick_repeats(2);
        release_dir(true);

        // Press Left on category row -> stays 全部 (Left/Right disabled on category row).
        press_dir(true); record();
        tick_repeats(2);
        release_dir(true);

        // Switch to 天書 via L1 (page_up) -> enter list (14 items, 2 pages: 0..7 and 8..13), jump right to last row.
        static_cast<void>(seq_rt.handle_key(input::legacy_key::page_up, false, false)); record();
        static_cast<void>(seq_rt.handle_key(input::legacy_key::down, false, false)); record();
        press_dir(false); record();
        press_dir(false); record();
        release_dir(false);
        return trace;
    };

    const auto dpad_trace = run_sequence(false);
    const auto stick_trace = run_sequence(true);
    OL_CHECK(dpad_trace.size() == stick_trace.size());
    OL_CHECK(dpad_trace == stick_trace);

    // Rule 7: Empty category safety (including repeat Left/Right & L1/R1 on category row).
    {
        ui::CheatMenuController empty_menu;
        empty_menu.open(
            {{0U, u8"小俠"}}, 0U, snap->ranger.roles[0], 0, false,
            {{0, model::CheatItemCategory::medicine, u8"康倍特", 1, false, false, false, {}}});
        static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // assist
        static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // magics
        static_cast<void>(empty_menu.handle_key(input::legacy_key::page_up));  // items tab
        static_cast<void>(empty_menu.handle_key(input::legacy_key::down));     // category row
        for (int i = 0; i < 5; ++i) {
            static_cast<void>(empty_menu.handle_key(input::legacy_key::page_down, false));
        }
        OL_CHECK(empty_menu.item_category() == model::CheatItemCategory::hidden_weapon);
        OL_CHECK(empty_menu.filtered_item_count() == 0U);
        static_cast<void>(empty_menu.handle_key(input::legacy_key::left, true));
        OL_CHECK(empty_menu.item_category() == model::CheatItemCategory::hidden_weapon);
        static_cast<void>(empty_menu.handle_key(input::legacy_key::right, true));
        OL_CHECK(empty_menu.item_category() == model::CheatItemCategory::hidden_weapon);
        static_cast<void>(empty_menu.handle_key(input::legacy_key::down, false));
        OL_CHECK(empty_menu.item_on_category_row());  // stays on category row when empty
        static_cast<void>(empty_menu.handle_key(input::legacy_key::up, false));
        OL_CHECK(empty_menu.focus() == ui::CheatMenuFocus::tab);  // Up from category row returns to tab layer
    }
}

void test_magic_catalog_and_rules(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_magics");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 42U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};

    // 1. Real DOS RANGER.GRP yields 92 valid magics (#1..#92, #0 excluded).
    const auto catalog = app::build_cheat_magic_catalog(snap->ranger);
    OL_CHECK(catalog.size() == 92U);
    OL_CHECK(!catalog.empty() && catalog.front().magic_id == 1);
    OL_CHECK(!app::is_valid_cheat_magic(snap->ranger, 0));
    OL_CHECK(app::is_valid_cheat_magic(snap->ranger, 1));
    OL_CHECK(!app::is_valid_cheat_magic(snap->ranger, 999));

    // Synthetic filtering: mismatched id, empty/whitespace/bad-Big5 name, bad magic_type, bad effect_id.
    {
        auto bad_snap = *snap;
        bad_snap.ranger.magics[2].set_word(model::magic_word::id, 99);
        bad_snap.ranger.magics[3].bytes[model::magic_word::name_byte] = 0;
        bad_snap.ranger.magics[4].bytes[model::magic_word::name_byte] = ' ';
        bad_snap.ranger.magics[4].bytes[model::magic_word::name_byte + 1] = 0;
        bad_snap.ranger.magics[5].bytes[model::magic_word::name_byte] = 0xFF;
        bad_snap.ranger.magics[5].bytes[model::magic_word::name_byte + 1] = 0xFE;
        bad_snap.ranger.magics[5].bytes[model::magic_word::name_byte + 2] = 0;
        bad_snap.ranger.magics[6].set_word(model::magic_word::magic_type, -1);
        bad_snap.ranger.magics[7].set_word(model::magic_word::magic_type, 5);
        bad_snap.ranger.magics[8].set_word(model::magic_word::effect_id, -1);
        bad_snap.ranger.magics[9].set_word(
            model::magic_word::effect_id,
            static_cast<std::int16_t>(model::kCheatBattleEffectCount));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 2));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 3));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 4));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 5));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 6));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 7));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 8));
        OL_CHECK(!app::is_valid_cheat_magic(bad_snap.ranger, 9));
        OL_CHECK(app::build_cheat_magic_catalog(bad_snap.ranger).size() == 84U);
    }

    // 2. Level conversion & caps.
    OL_CHECK(model::cheat_magic_level_max(false) == 10);
    OL_CHECK(model::cheat_magic_level_max(true) == 100);
    OL_CHECK(model::cheat_magic_level_from_proficiency(0) == 1);
    OL_CHECK(model::cheat_magic_level_from_proficiency(99) == 1);
    OL_CHECK(model::cheat_magic_level_from_proficiency(456) == 5);
    OL_CHECK(model::cheat_magic_level_from_proficiency(900) == 10);
    OL_CHECK(model::cheat_magic_level_from_proficiency(999) == 10);
    OL_CHECK(model::cheat_magic_level_from_proficiency(1250) == 13);
    OL_CHECK(model::cheat_magic_proficiency_for_level(1) == 0);
    OL_CHECK(model::cheat_magic_proficiency_for_level(10) == 900);
    OL_CHECK(model::cheat_magic_proficiency_for_level(100) == 9900);

    // Prepare role 0 with 3 magics:
    // slot 0: magic 1, prof 456 (Lv5)
    // slot 1: magic 2, prof 950 (Lv10, untouched partial proficiency)
    // slot 2: magic 3, prof 1250 (Lv13, above legacy cap 10!)
    auto& role0_init = snap->ranger.roles[0];
    for (std::size_t s = 0U; s < model::role_word::magic_count; ++s) {
        role0_init.magic_ids[s] = model::MagicId{0};
        role0_init.magic_levels[s] = 0;
    }
    role0_init.magic_ids[0] = model::MagicId{1};
    role0_init.magic_levels[0] = 456;
    role0_init.magic_ids[1] = model::MagicId{2};
    role0_init.magic_levels[1] = 950;
    role0_init.magic_ids[2] = model::MagicId{3};
    role0_init.magic_levels[2] = 1250;
    auto r0 = [&]() -> const model::RoleState& { return snap->ranger.roles[0]; };

    // Non-party role rejected.
    OL_CHECK(!app::apply_add_magic(*snap, 5U, 4, ctx).ok);
    OL_CHECK(!app::apply_upgrade_all_magics_to_10(*snap, 5U, ctx).ok);

    // Unchanged level preserves exact proficiency (456 stays 456).
    const auto noop_lv = app::apply_magic_slot_level(*snap, 0U, 0U, 5, ctx);
    OL_CHECK(noop_lv.ok && !noop_lv.changed);
    OL_CHECK(r0().magic_levels[0] == 456);

    // Above legacy cap (Lv13) cannot be lowered or changed in legacy mode.
    const auto above_cap_fail = app::apply_magic_slot_level(*snap, 0U, 2U, 10, ctx);
    OL_CHECK(!above_cap_fail.ok);
    OL_CHECK(r0().magic_levels[2] == 1250);

    // Out-of-range level rejected in legacy mode.
    OL_CHECK(!app::apply_magic_slot_level(*snap, 0U, 0U, 0, ctx).ok);
    OL_CHECK(!app::apply_magic_slot_level(*snap, 0U, 0U, 11, ctx).ok);
    OL_CHECK(r0().magic_levels[0] == 456);

    // Upgrade all to 10: slot 0 (456) -> 900; slot 1 (950) & slot 2 (1250) untouched!
    const auto up10 = app::apply_upgrade_all_magics_to_10(*snap, 0U, ctx);
    OL_CHECK(up10.ok && up10.changed);
    OL_CHECK(r0().magic_levels[0] == 900);
    OL_CHECK(r0().magic_levels[1] == 950);
    OL_CHECK(r0().magic_levels[2] == 1250);
    const auto up10_again = app::apply_upgrade_all_magics_to_10(*snap, 0U, ctx);
    OL_CHECK(up10_again.ok && !up10_again.changed);

    // 3. Add / Replace / Duplicate / Remove + compaction / Last magic guard.
    OL_CHECK(app::learned_magic_count(r0()) == 3U);
    OL_CHECK(app::role_has_magic(r0(), 1));
    OL_CHECK(!app::role_has_magic(r0(), 4));
    OL_CHECK(app::first_empty_magic_slot(r0()) == std::optional<std::size_t>{3U});

    // Duplicate add rejected.
    OL_CHECK(!app::apply_add_magic(*snap, 0U, 2, ctx).ok);
    // Add inserts into FIRST empty slot at Level 1 (prof 0).
    OL_CHECK(app::apply_add_magic(*snap, 0U, 4, ctx).ok);
    OL_CHECK(r0().magic_ids[3].value == 4);
    OL_CHECK(r0().magic_levels[3] == 0);
    // Duplicate replace rejected.
    OL_CHECK(!app::apply_replace_magic(*snap, 0U, 1U, 4, ctx).ok);
    // Replace resets target slot to Level 1 (prof 0).
    OL_CHECK(app::apply_replace_magic(*snap, 0U, 1U, 5, ctx).ok);
    OL_CHECK(r0().magic_ids[1].value == 5);
    OL_CHECK(r0().magic_levels[1] == 0);

    // Remove slot 1 compacts slots 2 & 3 forward, clearing trailing slots to (0, 0).
    OL_CHECK(app::apply_remove_magic(*snap, 0U, 1U, ctx).ok);
    OL_CHECK(r0().magic_ids[0].value == 1 && r0().magic_levels[0] == 900);
    OL_CHECK(r0().magic_ids[1].value == 3 && r0().magic_levels[1] == 1250);
    OL_CHECK(r0().magic_ids[2].value == 4 && r0().magic_levels[2] == 0);
    for (std::size_t s = 3U; s < model::role_word::magic_count; ++s) {
        OL_CHECK(r0().magic_ids[s].value == 0);
        OL_CHECK(r0().magic_levels[s] == 0);
    }

    // Remove down to last magic, then last magic removal must fail.
    OL_CHECK(app::apply_remove_magic(*snap, 0U, 2U, ctx).ok);
    OL_CHECK(app::apply_remove_magic(*snap, 0U, 1U, ctx).ok);
    OL_CHECK(app::learned_magic_count(r0()) == 1U);
    const auto last_rm = app::apply_remove_magic(*snap, 0U, 0U, ctx);
    OL_CHECK(!last_rm.ok);
    OL_CHECK(r0().magic_ids[0].value == 1 && r0().magic_levels[0] == 900);

    // Fill to 10 slots and verify 11th add rejected.
    for (std::int16_t mid = 10; mid < 19; ++mid) {
        OL_CHECK(app::apply_add_magic(*snap, 0U, mid, ctx).ok);
    }
    OL_CHECK(app::learned_magic_count(r0()) == 10U);
    OL_CHECK(!app::first_empty_magic_slot(r0()).has_value());
    OL_CHECK(!app::apply_add_magic(*snap, 0U, 20, ctx).ok);

    // Validation failure leaves snapshot completely untouched.
    model::NewGamePlusConfiguration ngplus{};
    ngplus.enabled = true;
    app::LegacyGameRuntime ng_rt{data_root, save_dir, 43U, app::GameResolution{426, 320},
        input::NameInputMethod::legacy, {}, ngplus};
    OL_CHECK(ng_rt.valid());
    Access::load_new_game_snapshot(ng_rt);
    OL_CHECK(Access::start_world(ng_rt));
    auto* ng_snap = Access::mutable_snapshot(ng_rt);
    const auto& ng_fps = Access::fingerprints(ng_rt);
    const app::CheatValidationContext ng_ctx{&Access::baseline(ng_rt), &*ng_fps};
    const app::CheatValidationContext bad_ctx{nullptr, nullptr};
    ng_snap->ranger.roles[0].magic_ids[0] = model::MagicId{1};
    ng_snap->ranger.roles[0].magic_levels[0] = 400;
    const auto ng_before_fail = *ng_snap;
    OL_CHECK(!app::apply_magic_slot_level(*ng_snap, 0U, 0U, 50, bad_ctx).ok);
    OL_CHECK(*ng_snap == ng_before_fail);

    // NG+ allows level up to 100, rejects 101, and cannot lower >100.
    OL_CHECK(app::apply_magic_slot_level(*ng_snap, 0U, 0U, 100, ng_ctx).ok);
    OL_CHECK(ng_snap->ranger.roles[0].magic_levels[0] == 9900);
    OL_CHECK(!app::apply_magic_slot_level(*ng_snap, 0U, 0U, 101, ng_ctx).ok);
    ng_snap->ranger.roles[0].magic_levels[0] = 10'500;
    OL_CHECK(!app::apply_magic_slot_level(*ng_snap, 0U, 0U, 100, ng_ctx).ok);
    OL_CHECK(ng_snap->ranger.roles[0].magic_levels[0] == 10'500);
}

void test_practice_fill_rules_and_limits(const std::filesystem::path& data_root) {
    const resource::DataRoot root{data_root};
    const auto prog = battle::load_progression_data(root);
    OL_CHECK(prog.error.empty());
    const auto& rules = prog.practice_rules;

    TempDir tmp("openlegend_cheat_practice");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    app::LegacyGameRuntime runtime{data_root, save_dir, 88U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};

    // Find a valid manual item (item_type == 2) with magic_id >= 0 and positive need_experience.
    std::int16_t manual_id = -1;
    for (std::size_t idx = 0U; idx < snap->ranger.items.size(); ++idx) {
        const auto& item = snap->ranger.items[idx];
        if (item.word(model::item_word::item_type) == 2 &&
            item.word(model::item_word::magic_id) > 0 &&
            item.word(model::item_word::need_experience) > 0) {
            manual_id = static_cast<std::int16_t>(idx);
            break;
        }
    }
    OL_CHECK(manual_id >= 0);

    auto r0 = [&]() -> model::RoleState& { return snap->ranger.roles[0]; };
    // 1. No manual -> rejected.
    r0().practice_item = model::ItemId{-1};
    r0().item_experience = 0;
    const auto no_man = app::evaluate_practice_fill(snap->ranger, 0U, rules, false);
    OL_CHECK(no_man.status == app::CheatPracticeFillStatus::no_manual);
    OL_CHECK(!app::apply_fill_practice_experience(*snap, 0U, rules, ctx).ok);

    // 2. Ready -> fills item_experience exactly without changing magic levels.
    r0().practice_item = model::ItemId{manual_id};
    r0().item_experience = 10;
    const auto expected_cost = model::manual_experience_requirement(
        r0(), snap->ranger.items[static_cast<std::size_t>(manual_id)],
        static_cast<std::size_t>(manual_id), rules);
    OL_CHECK(expected_cost.has_value());
    const auto levels_before = r0().magic_levels;
    const auto ready = app::evaluate_practice_fill(snap->ranger, 0U, rules, false);
    OL_CHECK(ready.status == app::CheatPracticeFillStatus::ready);
    OL_CHECK(ready.required_experience == expected_cost->experience);
    const auto filled = app::apply_fill_practice_experience(*snap, 0U, rules, ctx);
    OL_CHECK(filled.ok && filled.changed);
    OL_CHECK(r0().item_experience == expected_cost->experience);
    OL_CHECK(r0().magic_levels == levels_before);

    // 3. Already full (equal and greater) -> rejected, never lowered.
    const auto eq_full = app::evaluate_practice_fill(snap->ranger, 0U, rules, false);
    OL_CHECK(eq_full.status == app::CheatPracticeFillStatus::already_full);
    r0().item_experience = expected_cost->experience + 50;
    const auto gt_full = app::evaluate_practice_fill(snap->ranger, 0U, rules, false);
    OL_CHECK(gt_full.status == app::CheatPracticeFillStatus::already_full);
    OL_CHECK(!app::apply_fill_practice_experience(*snap, 0U, rules, ctx).ok);
    OL_CHECK(r0().item_experience == expected_cost->experience + 50);

    // 4. Cannot calculate (invalid PracticeRules) -> rejected.
    r0().item_experience = 0;
    const auto bad_calc = app::evaluate_practice_fill(snap->ranger, 0U, model::PracticeRules{}, false);
    OL_CHECK(bad_calc.status == app::CheatPracticeFillStatus::cannot_calculate);
    OL_CHECK(!app::apply_fill_practice_experience(*snap, 0U, model::PracticeRules{}, ctx).ok);

    // 5. Legacy > 65535 rejected; NG+ allows it!
    r0().iq = 0;
    auto high_rules = rules;
    high_rules.aptitude_base = 1000;
    high_rules.unlearned_level = 100;
    const auto high_cost = model::manual_experience_requirement(
        r0(), snap->ranger.items[static_cast<std::size_t>(manual_id)],
        static_cast<std::size_t>(manual_id), high_rules);
    OL_CHECK(high_cost.has_value() && high_cost->experience > 65'535);
    const auto over_legacy = app::evaluate_practice_fill(snap->ranger, 0U, high_rules, false);
    OL_CHECK(over_legacy.status == app::CheatPracticeFillStatus::exceeds_legacy_limit);
    OL_CHECK(!app::apply_fill_practice_experience(*snap, 0U, high_rules, ctx).ok);
    OL_CHECK(r0().item_experience == 0);

    model::NewGamePlusConfiguration ngplus{};
    ngplus.enabled = true;
    app::LegacyGameRuntime ng_rt{data_root, save_dir, 89U, app::GameResolution{426, 320},
        input::NameInputMethod::legacy, {}, ngplus};
    OL_CHECK(ng_rt.valid());
    Access::load_new_game_snapshot(ng_rt);
    OL_CHECK(Access::start_world(ng_rt));
    auto* ng_snap = Access::mutable_snapshot(ng_rt);
    const auto& ng_fps = Access::fingerprints(ng_rt);
    const app::CheatValidationContext ng_ctx{&Access::baseline(ng_rt), &*ng_fps};
    ng_snap->ranger.roles[0].practice_item = model::ItemId{manual_id};
    ng_snap->ranger.roles[0].item_experience = 0;
    ng_snap->ranger.roles[0].iq = 0;
    const auto ng_fill = app::apply_fill_practice_experience(*ng_snap, 0U, high_rules, ng_ctx);
    OL_CHECK(ng_fill.ok && ng_fill.changed);
    OL_CHECK(ng_snap->ranger.roles[0].item_experience == high_cost->experience);
}

void test_magic_menu_ui_flows_and_picker_rules(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_magic_ui");
    const auto save_dir = tmp.path / "save";
    const auto backup_root = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);
    write_file_bytes(save_dir / "R1.GRP", "fake-save");

    app::LegacyGameRuntime runtime{data_root, save_dir, 101U};
    OL_CHECK(runtime.valid());
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    auto r0 = [&]() -> model::RoleState& { return snap->ranger.roles[0]; };
    for (std::size_t s = 0U; s < model::role_word::magic_count; ++s) {
        r0().magic_ids[s] = model::MagicId{0};
        r0().magic_levels[s] = 0;
    }
    for (std::size_t s = 0U; s < 9U; ++s) {
        r0().magic_ids[s] = model::MagicId{static_cast<std::int16_t>(s + 1U)};
        r0().magic_levels[s] = static_cast<std::int64_t>(s * 100U);
    }
    // Find a valid manual and attach it.
    std::int16_t manual_id = -1;
    for (std::size_t idx = 0U; idx < snap->ranger.items.size(); ++idx) {
        const auto& item = snap->ranger.items[idx];
        if (item.word(model::item_word::item_type) == 2 &&
            item.word(model::item_word::magic_id) > 0 &&
            item.word(model::item_word::need_experience) > 0) {
            manual_id = static_cast<std::int16_t>(idx);
            break;
        }
    }
    OL_CHECK(manual_id >= 0);
    r0().practice_item = model::ItemId{manual_id};
    r0().item_experience = 0;

    app::CheatBackupOptions opts;
    opts.backup_root = backup_root;
    runtime.set_cheat_backup_options(opts);

    // 1. Open cheat menu -> magics tab (page_up twice) -> Down (member row).
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::magics);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar

    // 2. Fill practice exp via UI -> confirm -> verify notice wording.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // cursor 0 = fill practice
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_action);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(r0().item_experience > 0);
    OL_CHECK(runtime.cheat_menu().status_notice().find(u8"下次戰鬥取得經驗後結算") != std::u8string::npos);

    // 3. Upgrade all to 10 via UI.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // cursor 2 = upgrade all
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_action);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    for (std::size_t s = 0U; s < 9U; ++s) {
        OL_CHECK(r0().magic_levels[s] == 900);
    }

    // 4. Empty slot #10 -> opens picker directly; verify picker Left on row 0 page 0 is no-op!
    for (int i = 0; i < 10; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::select_magic);
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::select_magic);
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 0U);

    // Hold-Left stops at page 0; release+press jumps to row 0; Left at row 0 is still no-op.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));  // page 1 row 2 (idx 10)
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 10U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));  // repeat -> page 0 row 2 (idx 2)
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 2U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, true));  // repeat ignored on page 0
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 2U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));  // fresh press -> row 0
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false, std::nullopt, false));  // still row 0
    OL_CHECK(runtime.cheat_menu().magic_picker_index() == 0U);

    // Learned magic #1 rejected with duplicate message while staying in picker.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::select_magic);
    OL_CHECK(!runtime.cheat_menu().magic_picker_error().empty());

    // Select unlearned magic #10 (index 9) -> triggers 10-slot full warning verbatim!
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));  // idx 8 (#9)
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));   // idx 9 (#10)
    OL_CHECK(runtime.cheat_menu().magic_picker_error().empty());
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_magic_full);
    const auto warn_all = runtime.cheat_menu().modal_line1() + runtime.cheat_menu().modal_line2();
    OL_CHECK(warn_all == u8"劇情再教新武功會覆蓋第一格；正在修煉但未學會的武功也不會學到。");
    // Cancel leaves slot 9 empty.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(r0().magic_ids[9].value == 0);
    // Re-add and confirm -> fills slot 9 at Lv1.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_magic_full);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(r0().magic_ids[9].value == 10);
    OL_CHECK(r0().magic_levels[9] == 0);

    // Backup failure prevents magic mutation!
    OL_CHECK(runtime.close_cheat_menu_immediate());
    app::CheatBackupOptions fail_opts;
    fail_opts.backup_root = backup_root;
    fail_opts.copy_file_override = [](const auto&, const auto&, std::string& err) {
        err = "simulated failure";
        return false;
    };
    runtime.set_cheat_backup_options(fail_opts);
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // content row 0
    // Move to slot 9 (index 11) -> magic_slot_actions -> Remove -> Confirm.
    for (int i = 0; i < 11; ++i) {
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    }
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::magic_slot_actions);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_action);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(r0().magic_ids[9].value == 10);

    // Picker single-item & empty cases.
    {
        ui::CheatMenuController single_m;
        single_m.open({{0U, u8"小俠"}}, 0U, r0(), 0, false, {}, {{11, u8"獨門劍法"}}, {});
        static_cast<void>(single_m.handle_key(input::legacy_key::page_up));  // assist (tab)
        static_cast<void>(single_m.handle_key(input::legacy_key::page_up));  // magics (tab)
        static_cast<void>(single_m.handle_key(input::legacy_key::down));     // sub_bar
        static_cast<void>(single_m.handle_key(input::legacy_key::down));     // content row 0
        for (int i = 0; i < 2; ++i) {
            static_cast<void>(single_m.handle_key(input::legacy_key::down));
        }
        static_cast<void>(single_m.handle_key(input::legacy_key::enter));  // actions
        static_cast<void>(single_m.handle_key(input::legacy_key::down));   // replace
        static_cast<void>(single_m.handle_key(input::legacy_key::enter));  // picker
        OL_CHECK(single_m.modal() == ui::CheatMenuModal::select_magic);
        static_cast<void>(single_m.handle_key(input::legacy_key::left));
        OL_CHECK(single_m.magic_picker_index() == 0U);
        static_cast<void>(single_m.handle_key(input::legacy_key::right));
        OL_CHECK(single_m.magic_picker_index() == 0U);
        static_cast<void>(single_m.handle_key(input::legacy_key::escape));
        OL_CHECK(single_m.modal() == ui::CheatMenuModal::none);
    }
    {
        ui::CheatMenuController empty_m;
        empty_m.open({{0U, u8"小俠"}}, 0U, r0(), 0, false, {}, {}, {});
        static_cast<void>(empty_m.handle_key(input::legacy_key::page_up));  // assist (tab)
        static_cast<void>(empty_m.handle_key(input::legacy_key::page_up));  // magics (tab)
        static_cast<void>(empty_m.handle_key(input::legacy_key::down));     // sub_bar
        static_cast<void>(empty_m.handle_key(input::legacy_key::down));     // content row 0
        for (int i = 0; i < 2; ++i) {
            static_cast<void>(empty_m.handle_key(input::legacy_key::down));
        }
        static_cast<void>(empty_m.handle_key(input::legacy_key::enter));
        static_cast<void>(empty_m.handle_key(input::legacy_key::down));
        static_cast<void>(empty_m.handle_key(input::legacy_key::enter));
        OL_CHECK(empty_m.modal() == ui::CheatMenuModal::select_magic);
        OL_CHECK(empty_m.magic_picker_count() == 0U);
        static_cast<void>(empty_m.handle_key(input::legacy_key::enter));
        OL_CHECK(empty_m.modal() == ui::CheatMenuModal::select_magic);
        static_cast<void>(empty_m.handle_key(input::legacy_key::escape));
        OL_CHECK(empty_m.modal() == ui::CheatMenuModal::none);
    }
}

void test_magic_save_roundtrip_legacy_and_ngplus(const std::filesystem::path& data_root) {
    const resource::DataRoot root{data_root};
    const auto prog = battle::load_progression_data(root);
    OL_CHECK(prog.error.empty());

    // Legacy roundtrip.
    {
        TempDir tmp("openlegend_cheat_magic_leg");
        const auto save_dir = tmp.path / "save";
        std::filesystem::create_directories(save_dir);
        app::LegacyGameRuntime runtime{data_root, save_dir, 202U};
        OL_CHECK(runtime.valid());
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        auto* snap = Access::mutable_snapshot(runtime);
        const app::CheatValidationContext ctx{&Access::baseline(runtime), nullptr};
        const auto rng_before = peek_rng(runtime);
        const auto other_role_before = snap->ranger.roles[1];

        snap->ranger.roles[0].magic_ids[0] = model::MagicId{1};
        snap->ranger.roles[0].magic_levels[0] = 200;
        OL_CHECK(app::apply_add_magic(*snap, 0U, 5, ctx).ok);
        OL_CHECK(app::apply_magic_slot_level(*snap, 0U, 1U, 7, ctx).ok);
        OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
            save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime),
            "2026-12-23T12:00:00Z")));
        const auto loaded = persistence::load_ordinary_slot(
            save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
        OL_CHECK(static_cast<bool>(loaded));
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_ids[0].value == 1);
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_levels[0] == 200);
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_ids[1].value == 5);
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_levels[1] == 600);
        OL_CHECK(loaded.snapshot->ranger.roles[1] == other_role_before);
        OL_CHECK(peek_rng(runtime) == rng_before);
    }

    // NG+ roundtrip.
    {
        TempDir tmp("openlegend_cheat_magic_ngp");
        const auto save_dir = tmp.path / "save";
        std::filesystem::create_directories(save_dir);
        model::NewGamePlusConfiguration ngplus{};
        ngplus.enabled = true;
        app::LegacyGameRuntime runtime{data_root, save_dir, 203U, app::GameResolution{426, 320},
            input::NameInputMethod::legacy, {}, ngplus};
        OL_CHECK(runtime.valid());
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        auto* snap = Access::mutable_snapshot(runtime);
        const auto& fps = Access::fingerprints(runtime);
        const app::CheatValidationContext ctx{&Access::baseline(runtime), &*fps};
        snap->ranger.roles[0].magic_ids[0] = model::MagicId{1};
        snap->ranger.roles[0].magic_levels[0] = 0;
        OL_CHECK(app::apply_magic_slot_level(*snap, 0U, 0U, 42, ctx).ok);
        OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
            save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime),
            "2026-12-23T12:00:00Z")));
        const auto loaded = persistence::load_ordinary_slot(
            save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
        OL_CHECK(static_cast<bool>(loaded));
        OL_CHECK(loaded.format == persistence::OrdinarySaveFormat::toml);
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_ids[0].value == 1);
        OL_CHECK(loaded.snapshot->ranger.roles[0].magic_levels[0] == 4100);
    }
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
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // full heal (0)
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // level (1)
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_attrs_level_edit.ppm"), runtime, res);

        // 3. Discard modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_modal_discard.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        OL_CHECK(runtime.close_cheat_menu_immediate());

        // 4. Reopen, scroll to bottom attributes.
        OL_CHECK(runtime.open_cheat_menu());
        for (int i = 0; i < 25; ++i) {
            static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        }
        write_composited_ppm(out_dir / (tag + "_cheat_attrs_bottom.ppm"), runtime, res);

        // 5. Silver tab with edited preview.
        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_silver_edit.ppm"), runtime, res);

        // 6. Discard and check silver > 30000 display.
        OL_CHECK(runtime.close_cheat_menu_immediate());
        snap->ranger.header.set_inventory(0U, model::ItemId{174}, 30500);
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_silver_over30k.ppm"), runtime, res);

        // 7. No-save-backup modal & backup error notice.
        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_modal_nosave.ppm"), runtime, res);
        OL_CHECK(runtime.close_cheat_menu_immediate());

        // Phase 4B-1 item tab screenshots (6 states x 3 resolutions).
        for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
            snap->ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
        }
        const auto cat_for_shot = app::build_cheat_item_catalog(snap->ranger);
        std::int16_t shot_weapon = 100;
        for (const auto& entry : cat_for_shot) {
            if (entry.category == model::CheatItemCategory::weapon) {
                shot_weapon = entry.item_id;
                break;
            }
        }
        snap->ranger.header.set_inventory(0U, model::ItemId{0}, 1200);
        snap->ranger.header.set_inventory(1U, model::ItemId{1}, 12);
        snap->ranger.header.set_inventory(2U, model::ItemId{144}, 1);
        snap->ranger.header.set_inventory(3U, model::ItemId{shot_weapon}, 1);
        OL_CHECK(battle::equip_role_item(snap->ranger, 0, shot_weapon));

        // 8. Items tab (All category, item list focused).
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_items_all_cat.ppm"), runtime, res);

        // 9. Quantity edit modal (item 0 >999 preview).
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_items_qty_modal.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));

        // 10. Heavenly Book category + story warning modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_items_heavenly.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_items_story_warn.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));

        // 11. In-use equipped weapon quantity modal.
        for (int i = 0; i < 3; ++i) {
            static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        }
        for (std::size_t i = 0U; i < runtime.cheat_menu().filtered_item_count(); ++i) {
            if (runtime.cheat_menu().filtered_item_at(runtime.cheat_menu().item_index())->item_id == shot_weapon) {
                break;
            }
            static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        }
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_items_in_use_qty.ppm"), runtime, res);
        OL_CHECK(runtime.close_cheat_menu_immediate());

        // 12. Empty category screenshot via CheatMenuRenderer.
        ui::CheatMenuController empty_shot_menu;
        empty_shot_menu.open(
            {{0U, u8"小俠"}}, 0U, snap->ranger.roles[0], 0, false,
            {{0, model::CheatItemCategory::medicine, u8"康倍特", 1, false, false, false, {}}});
        static_cast<void>(empty_shot_menu.handle_key(input::legacy_key::page_up));
        static_cast<void>(empty_shot_menu.handle_key(input::legacy_key::page_up));
        static_cast<void>(empty_shot_menu.handle_key(input::legacy_key::page_up));
        static_cast<void>(empty_shot_menu.handle_key(input::legacy_key::down));
        for (int i = 0; i < 5; ++i) {
            static_cast<void>(empty_shot_menu.handle_key(input::legacy_key::page_down));
        }
        const resource::DataRoot shot_root{data_root};
        ui::ModernUiRenderer shot_ui_renderer{shot_root};
        OL_CHECK(shot_ui_renderer.valid());
        const auto nova_vp = compat::proportional_viewport(1280, 960, res.width, res.height);
        render::RgbaFramebuffer empty_fb;
        OL_CHECK(empty_fb.set_dimensions(res.width, res.height, nova_vp.presentation_scale));
        empty_fb.clear({0U, 0U, 0U, 0U});
        ui::CheatMenuRenderer shot_cheat_renderer;
        OL_CHECK(shot_cheat_renderer.render(
            empty_shot_menu, text::YesNoPromptStyle::gamepad_ab, runtime.framebuffer().palette(),
            shot_ui_renderer, empty_fb));
        const auto& indexed = runtime.framebuffer();
        std::vector<std::uint8_t> base_rgba(
            static_cast<std::size_t>(res.width) * static_cast<std::size_t>(res.height) * 4U);
        OL_CHECK(compat::convert_indexed_frame_to_rgba(
            compat::IndexedFrameView{indexed.pixels(), indexed.palette(), res.width, res.height},
            base_rgba));
        constexpr int kOutW = 1280;
        constexpr int kOutH = 960;
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(kOutW) * kOutH * 3U, 0U);
        const int dst_x0 = static_cast<int>(nova_vp.x);
        const int dst_y0 = static_cast<int>(nova_vp.y);
        const int dst_w = static_cast<int>(nova_vp.width);
        const int dst_h = static_cast<int>(nova_vp.height);
        const int ui_w = empty_fb.pixel_width();
        const int ui_h = empty_fb.pixel_height();
        const auto ui_pixels = empty_fb.pixels();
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
        std::ofstream out(out_dir / (tag + "_cheat_items_empty_cat.ppm"), std::ios::binary | std::ios::trunc);
        OL_CHECK(static_cast<bool>(out));
        out << "P6\n" << kOutW << ' ' << kOutH << "\n255\n";
        out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    }
}

void test_cheat_menu_three_layer_navigation_and_select(const std::filesystem::path& data_root) {
    TempDir tmp("openlegend_cheat_three_layer");
    const auto save_dir = tmp.path / "save";
    const auto backup_root = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);
    write_file_bytes(save_dir / "R1.GRP", "fake-save");

    app::LegacyGameRuntime runtime{data_root, save_dir, 3030U, app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    app::CheatBackupOptions backup_opts{};
    backup_opts.backup_root = backup_root;
    runtime.set_cheat_backup_options(backup_opts);
    runtime.set_gamepad_prompt_mode(true, false);
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    auto* snap = Access::mutable_snapshot(runtime);
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    snap->ranger.header.set_inventory(0U, model::ItemId{174}, 500);
    // Clear inventory except silver(174), item 0(藥品), item 143(其他), item 144(天書), so 暗器 is empty.
    for (std::size_t slot = 1U; slot < model::kInventoryCount; ++slot) {
        snap->ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }
    snap->ranger.header.set_inventory(1U, model::ItemId{0}, 1);
    snap->ranger.header.set_inventory(2U, model::ItemId{143}, 1);
    snap->ranger.header.set_inventory(3U, model::ItemId{144}, 1);

    // 1. Opening starts on tab layer: Up/Left/Right no-op, L1/R1 switches tabs (no repeat), B exits in 1 press.
    OL_CHECK(runtime.open_cheat_menu());
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false, std::nullopt, true));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);  // repeat ignored
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::magics);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false, std::nullopt, true));
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);  // repeat Esc ignored
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::world);  // B on tab exits immediately

    // 2. Attributes 3-layer: tab -> Down/Enter -> member row (Left/Right no-op, L1/R1 switches member) -> Down -> content.
    OL_CHECK(runtime.open_cheat_menu());
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar (member row)
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);  // Left/Right disabled on member row
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);  // L1/R1 switches member
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
    // B from member row returns to tab layer (still open!), then B again exits.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    // Enter member row with Enter, enter content first row with Down, move to level row, switch member preserving row!
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));  // sub_bar
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));   // content row 0 (full heal)
    const auto row0 = runtime.cheat_menu().attr_cursor();
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));   // content row 1 (level)
    const auto level_row = runtime.cheat_menu().attr_cursor();
    OL_CHECK(level_row == row0 + 1U);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
    OL_CHECK(runtime.cheat_menu().attr_cursor() == level_row);  // preserves row on member switch

    // Unsaved attribute edit: B -> discard confirm -> cancel keeps draft & row; confirm goes to member row (NOT exit!).
    const auto m1_old_level = runtime.cheat_menu().original_role().level;
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().draft_role().level == m1_old_level + 1);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(runtime.cheat_menu().has_role_changes());
    // L1/R1 with unsaved edit triggers discard confirm; confirm completes member switch.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
    OL_CHECK(!runtime.cheat_menu().has_role_changes());
    // Edit again and B -> confirm returns to member row, where L1/R1 switches member (not tabs).
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
    // Up from member row returns to tab layer.
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::silver);

    // 3. Silver 2-layer: tab -> Down enters content row 0; L1/R1 switches tabs & returns to tab; B returns to tab.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().silver_cursor() == 0U);
    // Edit silver -> B asks discard -> confirm returns to tab (NOT exit!).
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().has_silver_changes());
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    // Re-enter silver, edit, L1/R1 asks discard -> confirm switches to items tab.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    OL_CHECK(!runtime.cheat_menu().has_silver_changes());
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());  // still on tab layer

    // 4. Items 3-layer: tab -> Down -> category row (Left/Right no-op, L1/R1 switches category) -> Down -> list.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::items);
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::medicine);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::all);
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // content item 0
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // item 2
    OL_CHECK(runtime.cheat_menu().item_index() == 2U);
    // L1/R1 in items list jumps to index 0 of new category.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::medicine);
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.cheat_menu().item_index() == 0U);
    // Modals block L1/R1 and Esc only closes modal.
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::edit_item_quantity);
    OL_CHECK(!runtime.gamepad_paging_active());
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().item_category() == model::CheatItemCategory::medicine);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    // B from list returns to category row.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().item_on_category_row());
    // B from category row returns to tab layer; B again exits.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(!runtime.cheat_menu().item_on_category_row());
    OL_CHECK(runtime.view() == app::LegacyGameView::cheat_menu);
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.view() == app::LegacyGameView::world);

    // 5. Empty category returns focus to category row when switched to from content layer.
    {
        ui::CheatMenuController empty_cat_menu;
        empty_cat_menu.open(
            {{0U, u8"小俠"}}, 0U, snap->ranger.roles[0], 0, false,
            {{0, model::CheatItemCategory::medicine, u8"藥", 1, false, false, false, {}}});
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::page_up));    // assist (tab)
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::page_up));    // magics (tab)
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::page_up));    // items (tab)
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::down));       // sub_bar
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::down));       // content item 0
        OL_CHECK(!empty_cat_menu.item_on_category_row());
        // all(0) -> med(1) -> weapon(2, empty)
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::page_down));
        OL_CHECK(!empty_cat_menu.item_on_category_row());
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::page_down));
        OL_CHECK(empty_cat_menu.item_category() == model::CheatItemCategory::weapon);
        OL_CHECK(empty_cat_menu.item_on_category_row());
        // Down / Enter on empty category stays on category row.
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::down));
        OL_CHECK(empty_cat_menu.item_on_category_row());
        static_cast<void>(empty_cat_menu.handle_key(input::legacy_key::enter));
        OL_CHECK(empty_cat_menu.item_on_category_row());
    }

        // 7. Single party member: L1/R1 on member row or content does nothing (even with unsaved edit).
    {
        ui::CheatMenuController solo;
        solo.open({{0U, u8"單人"}}, 0U, snap->ranger.roles[0], 0, false, {}, {}, {});
        static_cast<void>(solo.handle_key(input::legacy_key::down));   // sub_bar
        OL_CHECK(solo.focus() == ui::CheatMenuFocus::sub_bar);
        OL_CHECK(solo.l1r1_controls_sub_bar());
        OL_CHECK(!solo.l1r1_controls_tabs());
        OL_CHECK(solo.handle_key(input::legacy_key::page_down) == ui::CheatMenuCommand::none);
        OL_CHECK(solo.tab() == ui::CheatMenuTab::attributes);
        static_cast<void>(solo.handle_key(input::legacy_key::down));   // content row 0 (full heal)
        static_cast<void>(solo.handle_key(input::legacy_key::down));   // content row 1 (level)
        static_cast<void>(solo.handle_key(input::legacy_key::right));  // dirty edit
        OL_CHECK(solo.has_role_changes());
        OL_CHECK(solo.handle_key(input::legacy_key::page_down) == ui::CheatMenuCommand::none);
        OL_CHECK(solo.modal() == ui::CheatMenuModal::none);
        OL_CHECK(solo.has_role_changes());
    }

    // 8. Select immediate exit from modal & scene: keeps applied edits, drops unsaved edits, resumes SceneSession.
    {
        snap->ranger.header.set_team_member(1U, model::CharacterId{1});
        auto pos = Access::enter_scene_at_walkable(
            runtime, 70, openlegend::scene::SceneDirection::down);
        OL_CHECK(pos.has_value());
        OL_CHECK(runtime.open_cheat_menu());
        // Apply silver edit to 777 first (saved in snapshot).
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));  // silver (tab)
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // silver row 0
        OL_CHECK(runtime.cheat_menu().l1r1_controls_tabs());
        OL_CHECK(!runtime.cheat_menu().l1r1_controls_sub_bar());
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        const auto applied_silver = app::current_silver(snap->ranger.header);
        OL_CHECK(applied_silver == 501);
        // Make another unsaved edit AND open discard modal, then press Select immediate close.
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        OL_CHECK(runtime.cheat_menu().has_silver_changes());
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);
        OL_CHECK(!runtime.gamepad_paging_active());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_discard);  // L1/R1 blocked in modal
        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.view() == app::LegacyGameView::scene);
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
        OL_CHECK(!runtime.cheat_menu().has_pending_changes());
        OL_CHECK(app::current_silver(snap->ranger.header) == applied_silver);
        OL_CHECK(runtime.take_clear_cheat_close_movement_states_request());
        for (int i = 0; i < 8 &&
             Access::scene_session(runtime)->pending().kind != openlegend::scene::SceneStepKind::stay;
             ++i) {
            runtime.advance();
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
        }
        OL_CHECK(Access::scene_session(runtime)->pending().kind == openlegend::scene::SceneStepKind::stay);
    }

    // 9. Magics tab 3-layer: tab -> member row (L1/R1 switches member) -> content (preserves row).
    {
        OL_CHECK(Access::start_world(runtime));
        auto* ws = Access::mutable_snapshot(runtime);
        ws->ranger.header.set_team_member(1U, model::CharacterId{1});
        ws->ranger.roles[0].magic_ids[0] = model::MagicId{1};
        ws->ranger.roles[0].magic_levels[0] = 0;
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist (tab)
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // magics (tab)
        OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::tab);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // sub_bar
        OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::sub_bar);
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));    // no-op
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 0
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 1
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 2 (slot 0)
        OL_CHECK(runtime.cheat_menu().magic_cursor() == 2U);
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 1U);
        OL_CHECK(runtime.cheat_menu().magic_cursor() == 2U);
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        // Open magic_slot_actions -> L1/R1 ignored; open edit_magic_level -> L1/R1 ignored; open picker -> L1/R1 ignored; Select closes cleanly.
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::magic_slot_actions);
        OL_CHECK(!runtime.gamepad_paging_active());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::edit_magic_level);
        OL_CHECK(!runtime.gamepad_paging_active());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
        // Replace -> select_magic picker -> L1/R1 ignored -> Select exits cleanly.
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::select_magic);
        OL_CHECK(!runtime.gamepad_paging_active());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
        OL_CHECK(runtime.cheat_menu().selected_member_index() == 0U);
        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.view() == app::LegacyGameView::world);
    }

    // 10. All remaining modals ignore L1/R1 and close only 1 layer on Esc.
    {
        ui::CheatMenuController m;
        auto r = snap->ranger.roles[0];
        r.magic_ids[0] = model::MagicId{1};
        m.open({{0U, u8"甲"}, {1U, u8"乙"}}, 0U, r, 100, false,
            {{144, model::CheatItemCategory::heavenly_book, u8"飛狐", 1, false, false, false, {}}},
            {{1, u8"拳"}, {2, u8"劍"}}, {});
        // confirm_no_save_backup
        m.request_no_save_backup_confirmation(ui::CheatMenuAction::full_heal);
        OL_CHECK(m.modal() == ui::CheatMenuModal::confirm_no_save_backup);
        OL_CHECK(m.handle_key(input::legacy_key::page_down) == ui::CheatMenuCommand::none);
        OL_CHECK(m.tab() == ui::CheatMenuTab::attributes);
        OL_CHECK(m.handle_key(input::legacy_key::escape) == ui::CheatMenuCommand::none);
        OL_CHECK(m.modal() == ui::CheatMenuModal::none);
        // confirm_action (full_heal)
        static_cast<void>(m.handle_key(input::legacy_key::down));
        static_cast<void>(m.handle_key(input::legacy_key::down));
        static_cast<void>(m.handle_key(input::legacy_key::enter));
        OL_CHECK(m.modal() == ui::CheatMenuModal::confirm_action);
        static_cast<void>(m.handle_key(input::legacy_key::page_down));
        OL_CHECK(m.selected_member_index() == 0U);
        static_cast<void>(m.handle_key(input::legacy_key::escape));
        OL_CHECK(m.modal() == ui::CheatMenuModal::none);
        OL_CHECK(m.focus() == ui::CheatMenuFocus::content);
        // confirm_story_item
        static_cast<void>(m.handle_key(input::legacy_key::escape));  // sub_bar
        static_cast<void>(m.handle_key(input::legacy_key::escape));  // tab
        static_cast<void>(m.handle_key(input::legacy_key::page_up)); // assist
        static_cast<void>(m.handle_key(input::legacy_key::page_up)); // magics
        static_cast<void>(m.handle_key(input::legacy_key::page_up)); // items
        static_cast<void>(m.handle_key(input::legacy_key::down));    // sub_bar
        static_cast<void>(m.handle_key(input::legacy_key::down));    // item 0
        static_cast<void>(m.handle_key(input::legacy_key::enter));   // edit_item_quantity
        static_cast<void>(m.handle_key(input::legacy_key::right));
        static_cast<void>(m.handle_key(input::legacy_key::enter));   // confirm_story_item
        OL_CHECK(m.modal() == ui::CheatMenuModal::confirm_story_item);
        static_cast<void>(m.handle_key(input::legacy_key::page_down));
        OL_CHECK(m.item_category() == model::CheatItemCategory::all);
        static_cast<void>(m.handle_key(input::legacy_key::escape));
        OL_CHECK(m.modal() == ui::CheatMenuModal::none);
        OL_CHECK(m.focus() == ui::CheatMenuFocus::content);
    }
}

void capture_cheat_nav_screenshots_if_requested(const std::filesystem::path& data_root) {
    const char* out_env = std::getenv("OPENLEGEND_CHEAT_NAV_SCREENSHOT_DIR");
    if (out_env == nullptr || out_env[0] == '\0') {
        return;
    }
    const std::filesystem::path out_dir{out_env};
    std::filesystem::create_directories(out_dir);
    TempDir tmp("openlegend_cheat_nav_shots");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    for (const auto& preset : render::display_resolution_presets()) {
        const app::GameResolution res{preset.width, preset.height};
        const std::string tag = std::to_string(res.width) + "x" + std::to_string(res.height);
        app::LegacyGameRuntime runtime{data_root, save_dir, 4242U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        auto* snap = Access::mutable_snapshot(runtime);
        snap->ranger.header.set_team_member(1U, model::CharacterId{1});
        snap->ranger.header.set_team_member(2U, model::CharacterId{2});
        snap->ranger.header.set_inventory(0U, model::ItemId{174}, 1234);
        snap->ranger.roles[0].magic_ids[0] = model::MagicId{1};
        snap->ranger.roles[0].magic_levels[0] = 200;

        OL_CHECK(runtime.open_cheat_menu());
        write_composited_ppm(out_dir / (tag + "_attrs_layer1_tab.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        write_composited_ppm(out_dir / (tag + "_attrs_layer2_subbar.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        write_composited_ppm(out_dir / (tag + "_attrs_layer3_content.ppm"), runtime, res);

        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));  // silver
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // content
        write_composited_ppm(out_dir / (tag + "_silver_layer3_content.ppm"), runtime, res);

        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));    // assist
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));    // magics
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // sub_bar
        write_composited_ppm(out_dir / (tag + "_magics_layer2_subbar.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // content row 0
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // row 1
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // row 2
        write_composited_ppm(out_dir / (tag + "_magics_layer3_content.ppm"), runtime, res);

        OL_CHECK(runtime.close_cheat_menu_immediate());
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));    // assist
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));    // magics
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));    // items
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // sub_bar
        write_composited_ppm(out_dir / (tag + "_items_layer2_subbar.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));       // content item 0
        write_composited_ppm(out_dir / (tag + "_items_layer3_content.ppm"), runtime, res);
        OL_CHECK(runtime.close_cheat_menu_immediate());
    }
}

void capture_phase4b2_screenshots_if_requested(const std::filesystem::path& data_root) {
    const char* out_env = std::getenv("OPENLEGEND_PHASE4B2_SCREENSHOT_DIR");
    if (out_env == nullptr || out_env[0] == '\0') {
        return;
    }
    const std::filesystem::path out_dir{out_env};
    std::filesystem::create_directories(out_dir);
    TempDir tmp("openlegend_cheat_4b2_shots");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);

    for (const auto& preset : render::display_resolution_presets()) {
        const app::GameResolution res{preset.width, preset.height};
        const std::string tag = std::to_string(res.width) + "x" + std::to_string(res.height);
        app::LegacyGameRuntime runtime{data_root, save_dir, 12345U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        Access::load_new_game_snapshot(runtime);

        // 1. New game attributes screen (gamepad normal + BABERUTH).
        Access::begin_attributes(runtime);
        write_composited_ppm(out_dir / (tag + "_attrs_gamepad_normal.ppm"), runtime, res);
        OL_CHECK(runtime.apply_new_game_baberuth_cheat());
        write_composited_ppm(out_dir / (tag + "_attrs_gamepad_baberuth.ppm"), runtime, res);

        // 2. Magics tab & modals.
        OL_CHECK(Access::start_world(runtime));
        auto* snap = Access::mutable_snapshot(runtime);
        snap->ranger.header.set_team_member(1U, model::CharacterId{1});
        snap->ranger.header.set_team_member(2U, model::CharacterId{2});
        auto& role0 = snap->ranger.roles[0];
        for (std::size_t s = 0U; s < model::role_word::magic_count; ++s) {
            role0.magic_ids[s] = model::MagicId{0};
            role0.magic_levels[s] = 0;
        }
        for (std::size_t s = 0U; s < 9U; ++s) {
            role0.magic_ids[s] = model::MagicId{static_cast<std::int16_t>(s + 1U)};
            role0.magic_levels[s] = static_cast<std::int64_t>(s * 100U);
        }
        for (std::size_t idx = 0U; idx < snap->ranger.items.size(); ++idx) {
            const auto& item = snap->ranger.items[idx];
            if (item.word(model::item_word::item_type) == 2 &&
                item.word(model::item_word::magic_id) > 0 &&
                item.word(model::item_word::need_experience) > 0) {
                role0.practice_item = model::ItemId{static_cast<std::int16_t>(idx)};
                role0.item_experience = 12;
                break;
            }
        }

        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::magics);
        // Move to slot 1 so rows show actions + learned magics cleanly.
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // sub_bar
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // row 0
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // row 1
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // row 2 (slot 1)
        write_composited_ppm(out_dir / (tag + "_cheat_magics_tab.ppm"), runtime, res);

        // Slot actions modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_magics_actions.ppm"), runtime, res);

        // Edit magic level modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_magics_level_modal.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));

        // Magic picker list (from empty slot 10).
        for (int i = 0; i < 9; ++i) {
            static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        }
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_magics_picker.ppm"), runtime, res);

        // 10-slot full warning modal.
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_magics_full_warn.ppm"), runtime, res);
        OL_CHECK(runtime.close_cheat_menu_immediate());
    }
}

void test_battle_assist_tab_backup_and_persistence(const std::filesystem::path& data_root) {
    OL_CHECK(!ui::CheatMenuController::tab_has_sub_bar(ui::CheatMenuTab::assist));
    OL_CHECK(!ui::CheatMenuController::tab_has_sub_bar(ui::CheatMenuTab::silver));
    OL_CHECK(ui::CheatMenuController::tab_has_sub_bar(ui::CheatMenuTab::attributes));
    OL_CHECK(ui::CheatMenuController::tab_has_sub_bar(ui::CheatMenuTab::items));
    OL_CHECK(ui::CheatMenuController::tab_has_sub_bar(ui::CheatMenuTab::magics));

    TempDir tmp("openlegend_cheat_4c1");
    const auto save_dir = tmp.path / "save";
    const auto backup_dir = tmp.path / "save_backup";
    std::filesystem::create_directories(save_dir);
    app::LegacyGameRuntime runtime{data_root, save_dir, 9999U, {426, 320}};
    OL_CHECK(runtime.valid());
    runtime.set_gamepad_prompt_mode(true, false);
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));

    auto* snap = Access::mutable_snapshot(runtime);
    snap->ranger.header.set_team_member(1U, model::CharacterId{1});
    const auto saved_cfg = snap->configuration;
    const auto saved_playthrough = snap->playthrough;
    auto& r0 = snap->ranger.roles[0U];
    auto& r1 = snap->ranger.roles[1U];
    r0.hp = 50; r0.maximum_hp = 200; r0.mp = 40; r0.maximum_mp = 150;
    r0.physical_power = 60; r0.hurt = 25; r0.poison = 30;
    r1.hp = 30; r1.maximum_hp = 180; r1.mp = 20; r1.maximum_mp = 120;
    r1.physical_power = 55; r1.hurt = 15; r1.poison = 10;

    // 1. No-save confirmation flow: cancel leaves switch OFF & stats unchanged.
    app::CheatBackupOptions no_save_opts;
    no_save_opts.backup_root = backup_dir;
    runtime.set_cheat_backup_options(no_save_opts);

    OL_CHECK(runtime.open_cheat_menu());
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist tab
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::assist);
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    OL_CHECK(runtime.cheat_menu().l1r1_controls_tabs());
    OL_CHECK(!runtime.cheat_menu().l1r1_controls_sub_bar());

    // Enter content row 0 directly (2-layer: no sub_bar).
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime.cheat_menu().focus() == ui::CheatMenuFocus::content);
    OL_CHECK(runtime.cheat_menu().assist_cursor() == 0U);
    OL_CHECK(runtime.cheat_menu().l1r1_controls_tabs());
    OL_CHECK(!runtime.cheat_menu().l1r1_controls_sub_bar());

    // Hold repeat on Right / Confirm / Left does NOT toggle.
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false, std::nullopt, true));
    OL_CHECK(!runtime.battle_assist().invincible);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false, std::nullopt, true));
    OL_CHECK(!runtime.battle_assist().invincible);

    // Turning ON invincible with no saves -> confirm_no_save_backup modal.
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_no_save_backup);
    OL_CHECK(!runtime.battle_assist().invincible);
    OL_CHECK(!runtime.cheat_menu().battle_assist().invincible);
    OL_CHECK(r0.hp == 50 && r0.hurt == 25 && r0.poison == 30);
    // L1/R1 inside confirm_no_save_backup is ignored.
    static_cast<void>(runtime.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime.cheat_menu().tab() == ui::CheatMenuTab::assist);
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::confirm_no_save_backup);
    // Cancel leaves switch OFF and stats unchanged.
    static_cast<void>(runtime.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(!runtime.battle_assist().invincible);
    OL_CHECK(!runtime.cheat_menu().battle_assist().invincible);
    OL_CHECK(r0.hp == 50 && r0.hurt == 25 && r0.poison == 30);

    // 2. Non-lock switches (one_hit_kill, exp_multiplier) require ZERO backup even with no saves.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 1: lock_mp
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 2: lock_pp
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 3: one_hit_kill
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.cheat_menu().modal() == ui::CheatMenuModal::none);
    OL_CHECK(runtime.battle_assist().one_hit_kill);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));  // already ON -> stays ON
    OL_CHECK(runtime.battle_assist().one_hit_kill);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(!runtime.battle_assist().one_hit_kill);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.battle_assist().one_hit_kill);

    // Exp multiplier: Right steps without wrap, Left steps down without wrap, Confirm cycles 1->2->5->10->1.
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 4: exp
    OL_CHECK(runtime.battle_assist().exp_multiplier == 1);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 1);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 2);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 5);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 10);
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 10);
    static_cast<void>(runtime.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 5);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 10);
    static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
    OL_CHECK(runtime.battle_assist().exp_multiplier == 1);

    // 3. Create a dummy save so backup runs; force backup failure first -> switch stays OFF & stats unchanged.
    {
        std::ofstream f(save_dir / "R1.GRP", std::ios::binary);
        f << "dummy";
    }
    int copy_calls = 0;
    app::CheatBackupOptions fail_opts;
    fail_opts.backup_root = backup_dir;
    fail_opts.copy_file_override = [&](const std::filesystem::path&, const std::filesystem::path&, std::string& err) {
        ++copy_calls;
        err = "disk error";
        return false;
    };
    runtime.set_cheat_backup_options(fail_opts);
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));  // 3
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));  // 2
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));  // 1
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));  // 0: invincible
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(copy_calls == 1);
    OL_CHECK(runtime.cheat_menu().status_is_error());
    OL_CHECK(!runtime.battle_assist().invincible);
    OL_CHECK(!runtime.cheat_menu().battle_assist().invincible);
    OL_CHECK(r0.hp == 50 && r0.hurt == 25 && r0.poison == 30);

    // 4. Backup succeeds -> at most 1 backup per open; each lock modifies ONLY its own stats immediately.
    int ok_copies = 0;
    app::CheatBackupOptions ok_opts;
    ok_opts.backup_root = backup_dir;
    ok_opts.copy_file_override = [&](const std::filesystem::path& src, const std::filesystem::path& dst, std::string& err) {
        ++ok_copies;
        std::error_code ec;
        std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            err = ec.message();
            return false;
        }
        return true;
    };
    runtime.set_cheat_backup_options(ok_opts);

    // Enable ONLY lock_mp first -> only MP changes!
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 1: lock_mp
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(ok_copies == 1);
    OL_CHECK(runtime.battle_assist().lock_mp);
    OL_CHECK(snap->ranger.roles[0U].mp == 150 && snap->ranger.roles[1U].mp == 120);
    OL_CHECK(snap->ranger.roles[0U].hp == 50 && snap->ranger.roles[0U].hurt == 25 &&
             snap->ranger.roles[0U].poison == 30 && snap->ranger.roles[0U].physical_power == 60);

    // Enable lock_physical_power -> NO second backup; only PP changes!
    static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));  // 2: lock_pp
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(ok_copies == 1);
    OL_CHECK(runtime.battle_assist().lock_physical_power);
    OL_CHECK(snap->ranger.roles[0U].physical_power == 100 && snap->ranger.roles[1U].physical_power == 100);
    OL_CHECK(snap->ranger.roles[0U].hp == 50 && snap->ranger.roles[0U].hurt == 25 &&
             snap->ranger.roles[0U].poison == 30);

    // Enable invincible -> NO third backup; HP/hurt/poison cleared immediately!
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
    static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));  // 0: invincible
    static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
    OL_CHECK(ok_copies == 1);
    OL_CHECK(runtime.battle_assist().invincible);
    OL_CHECK(snap->ranger.roles[0U].hp == 200 && snap->ranger.roles[0U].hurt == 0 &&
             snap->ranger.roles[0U].poison == 0);
    OL_CHECK(snap->ranger.roles[1U].hp == 180 && snap->ranger.roles[1U].hurt == 0 &&
             snap->ranger.roles[1U].poison == 0);

    // 5. Validation failure on new snapshot -> switch stays OFF, stats unchanged.
    OL_CHECK(runtime.close_cheat_menu_immediate());
    OL_CHECK(runtime.view() == app::LegacyGameView::world);
    // Toggles persist across close & reopen, and turning OFF does not revert stats.
    OL_CHECK(runtime.battle_assist().invincible);
    OL_CHECK(runtime.battle_assist().lock_mp);
    OL_CHECK(runtime.battle_assist().lock_physical_power);
    OL_CHECK(runtime.battle_assist().one_hit_kill);
    OL_CHECK(snap->configuration == saved_cfg);
    OL_CHECK(snap->playthrough == saved_playthrough);

    // Test battle guard: can_open_cheat_menu() MUST remain false in battle.
    OL_CHECK(Access::enter_scene_at_walkable(runtime, 0, openlegend::scene::SceneDirection::down).has_value());
    OL_CHECK(runtime.battle_assist().invincible);  // persists across scene transition
    OL_CHECK(Access::start_battle(runtime, 4));
    OL_CHECK(!runtime.can_open_cheat_menu());
    OL_CHECK(!runtime.open_cheat_menu());

    // Consecutive battle preserves battle_assist; save/load does NOT persist battle_assist into save file.
    OL_CHECK(Access::start_battle(runtime, 4));
    OL_CHECK(runtime.battle_assist().invincible);
    OL_CHECK(runtime.battle_assist().lock_mp);
    OL_CHECK(runtime.battle_assist().lock_physical_power);
    OL_CHECK(runtime.battle_assist().one_hit_kill);
    OL_CHECK(static_cast<bool>(persistence::write_ordinary_slot(
        save_dir, persistence::SaveSlot::one, *snap, Access::slot_context(runtime), {})));
    const auto reloaded_save = persistence::load_ordinary_slot(
        save_dir, persistence::SaveSlot::one, Access::slot_context(runtime));
    OL_CHECK(static_cast<bool>(reloaded_save));
    OL_CHECK(reloaded_save.snapshot->configuration == saved_cfg);
    OL_CHECK(reloaded_save.snapshot->playthrough == saved_playthrough);
    OL_CHECK(runtime.battle_assist().invincible);

    // Confirming inside confirm_no_save_backup turns lock ON and refills party.
    {
        TempDir empty_tmp("openlegend_cheat_4c1_nosave_ok");
        const auto empty_save = empty_tmp.path / "save";
        std::filesystem::create_directories(empty_save);
        app::LegacyGameRuntime rt_ns{data_root, empty_save, 1111U, {426, 320}};
        OL_CHECK(rt_ns.valid());
        Access::load_new_game_snapshot(rt_ns);
        OL_CHECK(Access::start_world(rt_ns));
        auto* ns_snap = Access::mutable_snapshot(rt_ns);
        ns_snap->ranger.roles[0U].hp = 12;
        ns_snap->ranger.roles[0U].maximum_hp = 150;
        ns_snap->ranger.roles[0U].hurt = 20;
        ns_snap->ranger.roles[0U].poison = 15;
        app::CheatBackupOptions ns_opts;
        ns_opts.backup_root = empty_tmp.path / "save_backup";
        rt_ns.set_cheat_backup_options(ns_opts);
        OL_CHECK(rt_ns.open_cheat_menu());
        static_cast<void>(rt_ns.handle_key(input::legacy_key::page_up, false, false));
        static_cast<void>(rt_ns.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(rt_ns.handle_key(input::legacy_key::right, false, false));
        OL_CHECK(rt_ns.cheat_menu().modal() == ui::CheatMenuModal::confirm_no_save_backup);
        static_cast<void>(rt_ns.handle_key(input::legacy_key::enter, false, false));
        OL_CHECK(rt_ns.cheat_menu().modal() == ui::CheatMenuModal::none);
        OL_CHECK(rt_ns.battle_assist().invincible);
        OL_CHECK(ns_snap->ranger.roles[0U].hp == 150);
        OL_CHECK(ns_snap->ranger.roles[0U].hurt == 0);
        OL_CHECK(ns_snap->ranger.roles[0U].poison == 0);
    }

    // Validation failure when turning lock ON leaves switch OFF and stats untouched.
    {
        auto invalid_snap = *snap;
        invalid_snap.ranger.roles[0U].hp = 50;
        invalid_snap.ranger.roles[0U].maximum_hp = 200;
        invalid_snap.ranger.roles[0U].hurt = 10;
        invalid_snap.ranger.roles[0U].poison = 5;
        invalid_snap.ranger.roles[0U].experience = 999'999;  // overflows legacy uint16_t
        model::BattleAssistConfig req{};
        req.invincible = true;
        const auto res = app::apply_battle_assist_party_fill(
            invalid_snap,
            req,
            app::CheatValidationContext{
                &Access::baseline(runtime),
                Access::fingerprints(runtime) ? &*Access::fingerprints(runtime) : nullptr,
            });
        OL_CHECK(!res.ok);
        OL_CHECK(invalid_snap.ranger.roles[0U].hp == 50);
        OL_CHECK(invalid_snap.ranger.roles[0U].hurt == 10);
        OL_CHECK(invalid_snap.ranger.roles[0U].poison == 5);
    }

    // A/B swapped mode on 5th tab「輔助」.
    {
        app::LegacyGameRuntime rt_swap{data_root, save_dir, 2222U, {426, 320}};
        OL_CHECK(rt_swap.valid());
        rt_swap.set_gamepad_prompt_mode(true, true);
        Access::load_new_game_snapshot(rt_swap);
        OL_CHECK(Access::start_world(rt_swap));
        OL_CHECK(rt_swap.open_cheat_menu());
        static_cast<void>(rt_swap.handle_key(input::legacy_key::page_up, false, false));
        OL_CHECK(rt_swap.cheat_menu().tab() == ui::CheatMenuTab::assist);
        static_cast<void>(rt_swap.handle_key(input::legacy_key::enter, false, false));  // confirm enters content
        OL_CHECK(rt_swap.cheat_menu().focus() == ui::CheatMenuFocus::content);
        static_cast<void>(rt_swap.handle_key(input::legacy_key::escape, false, false)); // back returns to tab
        OL_CHECK(rt_swap.cheat_menu().focus() == ui::CheatMenuFocus::tab);
        static_cast<void>(rt_swap.handle_key(input::legacy_key::escape, false, false)); // back exits
        OL_CHECK(rt_swap.view() == app::LegacyGameView::world);
    }

    // Two-layer L1/R1 & Back rules on assist tab.
    app::LegacyGameRuntime runtime2{data_root, save_dir, 4321U, {640, 360}};
    OL_CHECK(runtime2.valid());
    OL_CHECK(!runtime2.battle_assist().any_enabled());  // resets on new runtime (not saved!)
    Access::load_new_game_snapshot(runtime2);
    OL_CHECK(Access::start_world(runtime2));
    OL_CHECK(runtime2.open_cheat_menu());
    static_cast<void>(runtime2.handle_key(input::legacy_key::page_up, false, false));  // assist (tab)
    static_cast<void>(runtime2.handle_key(input::legacy_key::down, false, false));     // content row 0
    OL_CHECK(runtime2.cheat_menu().focus() == ui::CheatMenuFocus::content);
    // L1/R1 from assist content switches tab and returns focus to tab layer.
    static_cast<void>(runtime2.handle_key(input::legacy_key::page_down, false, false));
    OL_CHECK(runtime2.cheat_menu().tab() == ui::CheatMenuTab::attributes);
    OL_CHECK(runtime2.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    static_cast<void>(runtime2.handle_key(input::legacy_key::page_up, false, false));
    static_cast<void>(runtime2.handle_key(input::legacy_key::down, false, false));
    OL_CHECK(runtime2.cheat_menu().focus() == ui::CheatMenuFocus::content);
    // Esc returns to tab layer; Esc again exits cheat menu.
    static_cast<void>(runtime2.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime2.view() == app::LegacyGameView::cheat_menu);
    OL_CHECK(runtime2.cheat_menu().focus() == ui::CheatMenuFocus::tab);
    static_cast<void>(runtime2.handle_key(input::legacy_key::escape, false, false));
    OL_CHECK(runtime2.view() == app::LegacyGameView::world);

    // Turning OFF invincible does not revert HP and does not require backup.
    int off_copies = 0;
    app::CheatBackupOptions off_opts;
    off_opts.backup_root = backup_dir;
    off_opts.copy_file_override = [&](const std::filesystem::path&, const std::filesystem::path&, std::string&) {
        ++off_copies;
        return false;
    };
    runtime2.set_cheat_backup_options(off_opts);
    OL_CHECK(runtime2.open_cheat_menu());
    static_cast<void>(runtime2.handle_key(input::legacy_key::page_up, false, false));
    static_cast<void>(runtime2.handle_key(input::legacy_key::down, false, false));
    static_cast<void>(runtime2.handle_key(input::legacy_key::left, false, false));
    OL_CHECK(off_copies == 0);
}

void write_composited_ppm_sized(
    const std::filesystem::path& output_path,
    app::LegacyGameRuntime& runtime,
    const app::GameResolution res,
    const int out_w,
    const int out_h) {
    OL_CHECK(runtime.render());
    const auto vp = compat::proportional_viewport(out_w, out_h, res.width, res.height);
    const int scale = std::max(1, vp.presentation_scale);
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

    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(out_w) * static_cast<std::size_t>(out_h) * 3U, 0U);
    const int dst_x0 = static_cast<int>(vp.x);
    const int dst_y0 = static_cast<int>(vp.y);
    const int dst_w = static_cast<int>(vp.width);
    const int dst_h = static_cast<int>(vp.height);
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
                (static_cast<std::size_t>(dst_y0 + y) * static_cast<std::size_t>(out_w) +
                 static_cast<std::size_t>(dst_x0 + x)) * 3U;
            rgb[dst_idx + 0U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 0U] * alpha + base_rgba[base_idx + 0U] * inv) / 255U);
            rgb[dst_idx + 1U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 1U] * alpha + base_rgba[base_idx + 1U] * inv) / 255U);
            rgb[dst_idx + 2U] = static_cast<std::uint8_t>((ui_pixels[ui_idx + 2U] * alpha + base_rgba[base_idx + 2U] * inv) / 255U);
        }
    }

    std::filesystem::create_directories(output_path.parent_path());
    std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
    OL_CHECK(static_cast<bool>(out));
    out << "P6\n" << out_w << ' ' << out_h << "\n255\n";
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

void capture_phase4c1_screenshots_if_requested(const std::filesystem::path& data_root) {
    const char* out_env = std::getenv("OPENLEGEND_PHASE4C1_SCREENSHOT_DIR");
    if (out_env == nullptr || out_env[0] == '\0') {
        return;
    }
    const std::filesystem::path out_dir{out_env};
    std::filesystem::create_directories(out_dir);
    TempDir tmp("openlegend_cheat_4c1_shots");
    const auto save_dir = tmp.path / "save";
    std::filesystem::create_directories(save_dir);
    {
        std::ofstream f(save_dir / "R1.GRP", std::ios::binary);
        f << "dummy";
    }

    // 1. 1920x1080 (640x360 @ 3x) shots of 5th tab「輔助」.
    {
        const app::GameResolution res{640, 360};
        app::LegacyGameRuntime runtime{data_root, save_dir, 4242U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));  // assist (tab layer)
        write_composited_ppm_sized(out_dir / "1920x1080_cheat_assist_tab_focus.ppm", runtime, res, 1920, 1080);

        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 0: invincible
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 1: lock_mp
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 2: lock_pp
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 3: one_hit_kill
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));     // row 4: exp
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));    // 10x
        write_composited_ppm_sized(out_dir / "1920x1080_cheat_assist_all_on_10x.ppm", runtime, res, 1920, 1080);

        static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::up, false, false));       // row 0
        Access::cheat_menu_mut(runtime).clear_notice();
        write_composited_ppm_sized(out_dir / "1920x1080_cheat_assist_row0_desc.ppm", runtime, res, 1920, 1080);
    }

    // 2. Nova 1280x960 presets check (426x320, 640x480, 640x360) for 5-tab header fit.
    for (const auto& preset : render::display_resolution_presets()) {
        const app::GameResolution res{preset.width, preset.height};
        const std::string tag = std::to_string(res.width) + "x" + std::to_string(res.height);
        app::LegacyGameRuntime runtime{data_root, save_dir, 4242U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        OL_CHECK(runtime.open_cheat_menu());
        static_cast<void>(runtime.handle_key(input::legacy_key::page_up, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_assist_tab.ppm"), runtime, res);
        static_cast<void>(runtime.handle_key(input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(input::legacy_key::right, false, false));
        write_composited_ppm(out_dir / (tag + "_cheat_assist_content.ppm"), runtime, res);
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
    test_item_catalog_and_inventory_rules(data_root);
    test_item_menu_ui_flows_and_edge_cases(data_root);
    test_item_list_left_right_navigation_rules(data_root);
    test_magic_catalog_and_rules(data_root);
    test_practice_fill_rules_and_limits(data_root);
    test_magic_menu_ui_flows_and_picker_rules(data_root);
    test_magic_save_roundtrip_legacy_and_ngplus(data_root);
    test_cheat_menu_three_layer_navigation_and_select(data_root);
    test_battle_assist_tab_backup_and_persistence(data_root);
    capture_screenshots_if_requested(data_root);
    capture_phase4b2_screenshots_if_requested(data_root);
    capture_cheat_nav_screenshots_if_requested(data_root);
    capture_phase4c1_screenshots_if_requested(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
