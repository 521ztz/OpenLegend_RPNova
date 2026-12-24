#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/battle_assist.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/asset_fingerprints.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/persistence/toml_slot.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/basic_ui_renderer.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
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

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static bool start_scene(LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        return runtime.start_scene(scene_id, LegacyGameView::world);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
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

    static void trigger_game_menu_exit(LegacyGameRuntime& runtime) {
        runtime.handle_game_menu_result(
            ui::GameMenuResult{ui::GameMenuCommand::exit_game, 0U, 0U});
    }

    static void trigger_title_exit(LegacyGameRuntime& runtime) {
        runtime.handle_title_result(
            ui::TitleResult{ui::TitleCommand::exit_game, 0U});
    }

    static void trigger_death_exit(LegacyGameRuntime& runtime) {
        runtime.handle_death_menu_result(
            ui::DeathMenuResult{ui::DeathMenuCommand::exit_game, 0U});
    }

    static void set_battle_assist(
        LegacyGameRuntime& runtime, const model::BattleAssistConfig& cfg) noexcept {
        runtime.battle_assist_ = cfg;
    }

    static void set_menu_return_view(
        LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.menu_return_view_ = view;
    }

    static bool has_world_session(const LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_ != nullptr;
    }

    static bool has_scene_session(const LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_ != nullptr;
    }

    static bool has_battle_session(const LegacyGameRuntime& runtime) noexcept {
        return runtime.battle_session_ != nullptr;
    }

    static bool has_world_minimap(const LegacyGameRuntime& runtime) noexcept {
        return runtime.world_minimap_ != nullptr;
    }

    static bool has_snapshot(const LegacyGameRuntime& runtime) noexcept {
        return runtime.game_state_.snapshot() != nullptr;
    }

    static ui::TitleScreen title_screen(const LegacyGameRuntime& runtime) noexcept {
        return runtime.title_menu_.screen();
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::BasicUiRenderer& basic_renderer(LegacyGameRuntime& runtime) noexcept {
        return runtime.basic_renderer_;
    }

    static const compat::LegacyPalette& palette(const LegacyGameRuntime& runtime) noexcept {
        return runtime.startup_resources_.palette();
    }

    static const model::RangerState& ranger_resource(
        const LegacyGameRuntime& runtime) noexcept {
        return runtime.startup_resources_.ranger();
    }

    static model::RuntimeGameState& game_state(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_state_;
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) {
        runtime.set_view(view, "test set view");
    }

    static void open_new_game_from_title(LegacyGameRuntime& runtime) {
        static_cast<void>(runtime.handle_key(input::legacy_key::enter, false, false));
        finish_title_confirmation(runtime);
    }
};

}  // namespace openlegend::app

namespace {

using Access = openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;

NODISCARD std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path) {
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

NODISCARD std::vector<std::pair<std::string, std::vector<std::uint8_t>>> snapshot_save_dir(
    const std::filesystem::path& dir) {
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> entries;
    if (!std::filesystem::exists(dir)) {
        return entries;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            entries.emplace_back(
                entry.path().filename().string(),
                read_binary_file(entry.path()));
        }
    }
    std::ranges::sort(entries, {}, &std::pair<std::string, std::vector<std::uint8_t>>::first);
    return entries;
}

void write_slot(
    const std::filesystem::path& data_root,
    const std::filesystem::path& save_root,
    const openlegend::persistence::SaveSlot slot,
    const std::int16_t physical_power,
    const std::int16_t main_x) {
    openlegend::persistence::RangerLoadResult rr =
        openlegend::persistence::load_baseline_ranger(data_root);
    OL_CHECK(rr);
    auto baseline = openlegend::persistence::load_baseline_scenes(data_root, *rr.ranger);
    OL_CHECK(baseline);
    baseline.snapshot->ranger.roles[0U].set_word(
        openlegend::model::role_word::physical_power, physical_power);
    baseline.snapshot->ranger.header.set_word(
        openlegend::model::header_word::main_map_x, main_x);
    OL_CHECK(openlegend::persistence::write_numbered_slot(save_root, slot, *baseline.snapshot));
}

void write_indexed_ppm_scaled(
    const std::filesystem::path& path,
    const openlegend::render::IndexedFramebuffer& fb,
    const int scale) {
    std::filesystem::create_directories(path.parent_path());
    const int w = fb.pixel_width();
    const int h = fb.pixel_height();
    const int ow = w * scale;
    const int oh = h * scale;
    std::ofstream out{path, std::ios::binary};
    out << "P6\n" << ow << " " << oh << "\n255\n";
    const auto& pal = fb.palette();
    const auto px = fb.pixels();
    for (int y = 0; y < oh; ++y) {
        const int sy = y / scale;
        for (int x = 0; x < ow; ++x) {
            const int sx = x / scale;
            const auto idx = px[static_cast<std::size_t>(sy * w + sx)];
            const auto& c = pal[idx];
            out.put(static_cast<char>((static_cast<unsigned>(c.red) * 255U) / 63U));
            out.put(static_cast<char>((static_cast<unsigned>(c.green) * 255U) / 63U));
            out.put(static_cast<char>((static_cast<unsigned>(c.blue) * 255U) / 63U));
        }
    }
}

void test_return_to_title_from_world_and_scene(const std::filesystem::path& data_root) {
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_return_title_test";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);
    write_slot(data_root, save_root, openlegend::persistence::SaveSlot::one, 55, 355);
    write_slot(data_root, save_root, openlegend::persistence::SaveSlot::two, 88, 360);
    const auto saves_before = snapshot_save_dir(save_root);
    OL_CHECK(!saves_before.empty());

    LegacyGameRuntime runtime{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    Access::finish_title_startup(runtime);

    // Configure settings & battle assist — must survive return_to_title.
    runtime.configure_gamepad_settings(
        openlegend::input::GamepadSettings{
            false, openlegend::input::DpadMode::isometric_8way, true},
        {},
        {});
    openlegend::model::BattleAssistConfig assist{};
    assist.invincible = true;
    assist.lock_mp = true;
    assist.exp_multiplier = 5U;
    Access::set_battle_assist(runtime, assist);

    // Load slot 1 -> world, open minimap, then return to title via exit_game.
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    Access::finish_title_confirmation(runtime);
    OL_CHECK(runtime.render());
    runtime.finish_presented_tick();
    runtime.advance();
    Access::finish_load_transition(runtime, LegacyGameView::world);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    OL_CHECK(Access::has_world_session(runtime));
    runtime.toggle_world_minimap();
    OL_CHECK(Access::has_world_minimap(runtime));
    static_cast<void>(runtime.take_scene_audio_commands());

    Access::set_menu_return_view(runtime, LegacyGameView::world);
    Access::trigger_game_menu_exit(runtime);
    OL_CHECK(runtime.running());
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(Access::title_screen(runtime) == openlegend::ui::TitleScreen::main);
    OL_CHECK(!runtime.fade_music_on_exit());
    OL_CHECK(!Access::has_world_session(runtime));
    OL_CHECK(!Access::has_scene_session(runtime));
    OL_CHECK(!Access::has_battle_session(runtime));
    OL_CHECK(!Access::has_world_minimap(runtime));
    OL_CHECK(!Access::has_snapshot(runtime));

    // Verify stop_samples + transition_music(16, force=true) were emitted.
    const auto audio_cmds = runtime.take_scene_audio_commands();
    bool saw_stop_samples = false;
    bool saw_title_music = false;
    for (const auto& cmd : audio_cmds) {
        if (cmd.kind == openlegend::scene::SceneAudioCommand::Kind::stop_samples) {
            saw_stop_samples = true;
        }
        if (cmd.kind == openlegend::scene::SceneAudioCommand::Kind::transition_music &&
            cmd.id == 16 && cmd.force) {
            OL_CHECK(saw_stop_samples);
            saw_title_music = true;
        }
    }
    OL_CHECK(saw_stop_samples);
    OL_CHECK(saw_title_music);

    // Settings and battle assist preserved.
    OL_CHECK(!runtime.gamepad_settings().wall_slide_enabled);
    OL_CHECK(runtime.gamepad_settings().dpad_mode ==
        openlegend::input::DpadMode::isometric_8way);
    OL_CHECK(runtime.gamepad_settings().swap_ab);
    OL_CHECK(runtime.battle_assist().invincible);
    OL_CHECK(runtime.battle_assist().lock_mp);
    OL_CHECK(runtime.battle_assist().exp_multiplier == 5U);

    // Return to title from scene as well.
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    Access::finish_title_confirmation(runtime);
    OL_CHECK(runtime.render());
    runtime.finish_presented_tick();
    runtime.advance();
    Access::finish_load_transition(runtime, LegacyGameView::world);
    OL_CHECK(Access::start_scene(runtime, 70));
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    Access::set_menu_return_view(runtime, LegacyGameView::scene);
    Access::trigger_game_menu_exit(runtime);
    OL_CHECK(runtime.running());
    OL_CHECK(runtime.view() == LegacyGameView::title);
    OL_CHECK(!Access::has_scene_session(runtime));
    OL_CHECK(!Access::has_world_session(runtime));
    OL_CHECK(!Access::has_snapshot(runtime));

    // Reload same slot (1), then different slot (2), verify clean state.
    for (const auto& [slot_downs, expected_pp, expected_x] : {
             std::tuple{0, 55, 355},
             std::tuple{1, 88, 360},
         }) {
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
        // Reset selection to slot 0 first using Home.
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::home, false, false));
        for (int d = 0; d < slot_downs; ++d) {
            static_cast<void>(
                runtime.handle_key(openlegend::input::legacy_key::down, false, false));
        }
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
        Access::finish_title_confirmation(runtime);
        OL_CHECK(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
        Access::finish_load_transition(runtime, LegacyGameView::world);
        OL_CHECK(runtime.game_state().ranger()->roles[0U].word(
            openlegend::model::role_word::physical_power) == expected_pp);
        OL_CHECK(runtime.game_state().ranger()->header.word(
            openlegend::model::header_word::main_map_x) == expected_x);
        Access::trigger_game_menu_exit(runtime);
        OL_CHECK(runtime.view() == LegacyGameView::title);
    }

    // 20 consecutive return-to-title + load cycles.
    for (int cycle = 0; cycle < 20; ++cycle) {
        const bool slot_two = (cycle % 2) == 1;
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::home, false, false));
        if (slot_two) {
            static_cast<void>(
                runtime.handle_key(openlegend::input::legacy_key::down, false, false));
        }
        static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
        Access::finish_title_confirmation(runtime);
        OL_CHECK(runtime.render());
        runtime.finish_presented_tick();
        runtime.advance();
        Access::finish_load_transition(runtime, LegacyGameView::world);
        const int expected_pp = slot_two ? 88 : 55;
        OL_CHECK(runtime.game_state().ranger()->roles[0U].word(
            openlegend::model::role_word::physical_power) == expected_pp);
        Access::trigger_game_menu_exit(runtime);
        OL_CHECK(runtime.running());
        OL_CHECK(runtime.view() == LegacyGameView::title);
    }

    // Starting new game after return_to_title enters name_entry cleanly.
    Access::open_new_game_from_title(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::name_entry);
    Access::trigger_game_menu_exit(runtime);
    OL_CHECK(runtime.view() == LegacyGameView::title);

    // Save files untouched byte-for-byte throughout.
    OL_CHECK(snapshot_save_dir(save_root) == saves_before);

    // Title exit and death menu exit still close the program.
    Access::trigger_title_exit(runtime);
    OL_CHECK(!runtime.running());

    LegacyGameRuntime death_rt{
        data_root, save_root, 12345U, openlegend::app::GameResolution{426, 320}};
    OL_CHECK(death_rt.valid());
    Access::finish_title_startup(death_rt);
    Access::trigger_death_exit(death_rt);
    OL_CHECK(!death_rt.running());

    std::filesystem::remove_all(save_root);
}

void test_return_to_title_confirmation_render(const std::filesystem::path& data_root) {
    namespace gs = openlegend::text::game_strings;
    OL_CHECK(openlegend::text::encode_big5(gs::kReturnToTitleQuestion).has_value());
    OL_CHECK(openlegend::text::encode_big5(gs::kUnsavedProgressLossWarning).has_value());
    OL_CHECK(openlegend::text::encode_big5(gs::kReturnToTitlePrompt).has_value());

    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_return_title_render";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    const std::filesystem::path out_dir =
        "/Users/macminim4/.gemini/antigravity/brain/4404aa2c-ae78-45c7-85f1-834405ac20b2/scratch/exit-confirm-screenshots";

    for (const auto& [w, h, scale, export_png] : {
             std::tuple{320, 200, 1, false},
             std::tuple{426, 320, 3, true},
             std::tuple{640, 480, 2, false},
             std::tuple{640, 360, 3, true},
         }) {
        LegacyGameRuntime runtime{
            data_root, save_root, 12345U, openlegend::app::GameResolution{w, h}};
        OL_CHECK(runtime.valid());
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        Access::clear_effects(runtime);
        auto& gm = Access::game_menu(runtime);
        gm.set_context(openlegend::ui::GameMenuContext::world);
        gm.show_main();
        static_cast<void>(gm.handle_key(openlegend::input::legacy_key::up));
        static_cast<void>(gm.handle_key(openlegend::input::legacy_key::enter));
        static_cast<void>(gm.handle_key(openlegend::input::legacy_key::up));
        static_cast<void>(gm.handle_key(openlegend::input::legacy_key::enter));
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::quit_confirmation);
        Access::set_menu_return_view(runtime, LegacyGameView::world);
        Access::set_view(runtime, LegacyGameView::game_menu);

        for (const auto style : {
                 openlegend::text::YesNoPromptStyle::keyboard,
                 openlegend::text::YesNoPromptStyle::gamepad_ab,
                 openlegend::text::YesNoPromptStyle::gamepad_ba,
             }) {
            runtime.set_yes_no_prompt_style(style);
            OL_CHECK(runtime.render());
            if (export_png && style == openlegend::text::YesNoPromptStyle::gamepad_ab) {
                const std::string name =
                    (w == 640 && h == 360)
                        ? "1920x1080_system_return_title_ab.ppm"
                        : "426x320_system_return_title_ab.ppm";
                write_indexed_ppm_scaled(out_dir / name, runtime.framebuffer(), scale);
            }
            if (export_png && w == 640 && h == 360 &&
                style == openlegend::text::YesNoPromptStyle::gamepad_ba) {
                write_indexed_ppm_scaled(
                    out_dir / "1920x1080_system_return_title_ba.ppm",
                    runtime.framebuffer(),
                    scale);
            }
        }
    }

    std::filesystem::remove_all(save_root);
}

void test_ngplus_inheritance_after_return_to_title(const std::filesystem::path& data_root) {
    const auto save_root =
        std::filesystem::temp_directory_path() / "openlegend_return_title_ngplus";
    std::filesystem::remove_all(save_root);
    std::filesystem::create_directories(save_root);

    const auto baseline = openlegend::persistence::load_baseline(data_root);
    const auto fingerprints = openlegend::persistence::fingerprint_new_game_plus_assets(data_root);
    OL_CHECK(baseline && fingerprints);
    if (!baseline || !fingerprints) {
        std::filesystem::remove_all(save_root);
        return;
    }

    openlegend::model::NewGamePlusConfiguration cfg{};
    cfg.enabled = true;
    openlegend::model::RuntimeGameState ng_state;
    OL_CHECK(ng_state.import_snapshot(
        *baseline.snapshot, cfg, &baseline.snapshot->ranger));
    auto ng_snap = *ng_state.snapshot();
    ng_snap.ranger.roles[0U].attack = 77;
    ng_snap.ranger.roles[0U].maximum_hp = 321;
    ng_snap.ranger.roles[0U].hp = 200;
    ng_snap.ranger.roles[0U].ever_joined = true;
    const openlegend::persistence::TomlSnapshotContext ctx{
        baseline.snapshot->ranger, *fingerprints.fingerprints, cfg};
    OL_CHECK(openlegend::persistence::write_toml_slot(
        save_root,
        ng_snap,
        {openlegend::persistence::TomlSaveKind::completion,
         openlegend::persistence::SaveSlot::one,
         "2026-12-24T14:00:00Z"},
        ctx));
    OL_CHECK(openlegend::persistence::write_toml_slot(
        save_root,
        ng_snap,
        {openlegend::persistence::TomlSaveKind::ordinary,
         openlegend::persistence::SaveSlot::one,
         "2026-12-24T14:00:00Z"},
        ctx));

    LegacyGameRuntime runtime{
        data_root,
        save_root,
        12345U,
        openlegend::app::GameResolution{426, 320},
        openlegend::input::NameInputMethod::legacy,
        {},
        cfg};
    OL_CHECK(runtime.valid());
    Access::finish_title_startup(runtime);

    // Load ordinary NG+ slot -> world -> return to title.
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    Access::finish_title_confirmation(runtime);
    OL_CHECK(runtime.render());
    runtime.finish_presented_tick();
    runtime.advance();
    Access::finish_load_transition(runtime, LegacyGameView::world);
    OL_CHECK(runtime.view() == LegacyGameView::world);
    Access::trigger_game_menu_exit(runtime);
    OL_CHECK(runtime.running());
    OL_CHECK(runtime.view() == LegacyGameView::title);

    // Now start NG+ inheritance (New Game -> Inherit -> slot 1) -> enters scene 70.
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::down, false, false));
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    OL_CHECK(Access::title_screen(runtime) == openlegend::ui::TitleScreen::inheritance_slots);
    static_cast<void>(runtime.handle_key(openlegend::input::legacy_key::enter, false, false));
    OL_CHECK(runtime.render());
    runtime.finish_presented_tick();
    runtime.advance();
    Access::finish_load_transition(runtime, LegacyGameView::scene);
    OL_CHECK(runtime.view() == LegacyGameView::scene);
    const auto* next_snap = runtime.game_state().snapshot();
    OL_CHECK(next_snap != nullptr);
    if (next_snap != nullptr) {
        OL_CHECK(next_snap->playthrough == 2);
        OL_CHECK(next_snap->ranger.roles[0U].attack == 77);
        OL_CHECK(next_snap->ranger.roles[0U].hp == 321);
    }

    std::filesystem::remove_all(save_root);
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_return_to_title_from_world_and_scene(data_root);
    test_return_to_title_confirmation_render(data_root);
    test_ngplus_inheritance_after_return_to_title(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
