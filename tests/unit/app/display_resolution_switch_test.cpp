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

#include "openlegend/app/display_resolution.hpp"
#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/render/display_resolution_presets.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/settings_menu.hpp"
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
            static_cast<void>(runtime.render());
            runtime.finish_presented_tick();
            runtime.advance();
        }
        OL_CHECK(runtime.view_ == LegacyGameView::name_entry);
        OL_CHECK(runtime.game_state_.ranger() != nullptr);
    }

    static bool start_world(LegacyGameRuntime& runtime) {
        return runtime.start_world(LegacyGameView::title);
    }

    static void clear_effects(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
        runtime.world_scene_transition_pending_ = false;
        runtime.world_scene_return_pending_ = false;
        runtime.load_transition_phase_ = LegacyGameRuntime::LoadTransitionPhase::none;
        runtime.battle_transition_phase_ = LegacyGameRuntime::BattleTransitionPhase::none;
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
                    if (runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::fade_from_black ||
                        runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::scene_title ||
                        runtime.scene_session_->pending().kind ==
                            scene::SceneStepKind::present) {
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

    static std::optional<std::pair<int, int>> enter_scene_at_entrance(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr || scene_id < 0 ||
            static_cast<std::size_t>(scene_id) >= snapshot->ranger.scenes.size()) {
            return std::nullopt;
        }
        const auto& meta = snapshot->ranger.scenes[static_cast<std::size_t>(scene_id)];
        const auto sx = meta.word(model::scene_metadata_word::entrance_x);
        const auto sy = meta.word(model::scene_metadata_word::entrance_y);
        scene::SceneEntryOverride entry{};
        entry.x = sx > 0 && sx < scene::kSceneExtent ? sx : std::int16_t{20};
        entry.y = sy > 0 && sy < scene::kSceneExtent ? sy : std::int16_t{20};
        entry.direction = scene::SceneDirection::down;
        if (!runtime.start_scene(scene_id, LegacyGameView::title, entry) ||
            runtime.scene_session_ == nullptr) {
            return std::nullopt;
        }
        for (int i = 0; i < 64 &&
             runtime.scene_session_->pending().kind != scene::SceneStepKind::stay;
             ++i) {
            if (runtime.scene_session_->pending().kind ==
                    scene::SceneStepKind::fade_from_black ||
                runtime.scene_session_->pending().kind ==
                    scene::SceneStepKind::scene_title ||
                runtime.scene_session_->pending().kind ==
                    scene::SceneStepKind::present) {
                static_cast<void>(
                    runtime.scene_session_->resume(scene::SceneResponse::acknowledge));
            } else {
                break;
            }
        }
        clear_effects(runtime);
        return std::pair{runtime.scene_session_->scene_x(), runtime.scene_session_->scene_y()};
    }

    static std::unique_ptr<scene::SceneSession> make_script_session(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id,
        const std::int16_t script_id,
        const bool advance_to_question) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return nullptr;
        }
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

    static std::optional<std::int16_t> find_shop_script(
        LegacyGameRuntime& runtime,
        const std::int16_t scene_id) {
        auto* snapshot = runtime.game_state_.snapshot();
        if (snapshot == nullptr) {
            return std::nullopt;
        }
        for (std::int16_t script_id = 0; script_id < 500; ++script_id) {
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
            if (step.kind == scene::SceneStepKind::shop) {
                return script_id;
            }
        }
        return std::nullopt;
    }

    static void start_event_on_current_scene(
        LegacyGameRuntime& runtime,
        const std::int16_t script_id,
        const int advance_dialogue_steps) {
        if (runtime.scene_session_ == nullptr) {
            return;
        }
        auto step = runtime.scene_session_->begin_event(script_id, -1);
        for (int i = 0; i < advance_dialogue_steps &&
             (step.kind == scene::SceneStepKind::dialogue ||
              step.kind == scene::SceneStepKind::present);
             ++i) {
            step = runtime.scene_session_->resume(scene::SceneResponse::acknowledge);
        }
    }

    static void set_scene_session(
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session) noexcept {
        runtime.scene_session_ = std::move(session);
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static world::WorldSession* world_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.world_session_.get();
    }

    static battle::BattleSession* battle_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.battle_session_.get();
    }

    static ui::GameMenuController& game_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.game_menu_;
    }

    static ui::SettingsMenuController& settings_menu(LegacyGameRuntime& runtime) noexcept {
        return runtime.settings_menu_;
    }

    static random::LegacyRandom random_copy(const LegacyGameRuntime& runtime) noexcept {
        return runtime.random_;
    }

    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.view_ = view;
    }

    static void set_scene_scripted_motion(
        LegacyGameRuntime& runtime, const bool scripted) noexcept {
        runtime.scene_motion_scripted_ = scripted;
    }

    static bool start_world_motion(
        LegacyGameRuntime& runtime, const world::WorldDirection dir) {
        return runtime.start_world_motion(dir);
    }

    static void start_scene_motion(
        LegacyGameRuntime& runtime, const scene::SceneDirection dir) {
        runtime.start_scene_motion(dir);
    }

    static bool start_battle(
        LegacyGameRuntime& runtime, const std::int16_t battle_id) {
        return runtime.start_battle(battle_id, false);
    }

    static void update_menu_counts(LegacyGameRuntime& runtime) {
        runtime.update_menu_counts();
    }

    static void refresh_save_list(LegacyGameRuntime& runtime, const std::uint16_t page) {
        runtime.refresh_save_list(page);
    }
};

}  // namespace openlegend::app

namespace {

using openlegend::app::GameResolution;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameView;
using Access = openlegend::app::LegacyGameRuntimeTestAccess;
namespace render = openlegend::render;
namespace compat = openlegend::compat;

NODISCARD std::uint32_t peek_rng(const LegacyGameRuntime& runtime) noexcept {
    auto copy = Access::random_copy(runtime);
    return static_cast<std::uint32_t>(copy.bounded(0x7FFF));
}

void write_composited_ppm(
    const std::filesystem::path& output_path,
    LegacyGameRuntime& runtime,
    const GameResolution res) {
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
    const compat::IndexedFrameView view{
        indexed.pixels(), palette, res.width, res.height};
    OL_CHECK(compat::convert_indexed_frame_to_rgba(view, base_rgba));

    // Composite at exact Nova 1280x960 output with nearest-neighbor scaling and black bars.
    constexpr int kOutW = 1280;
    constexpr int kOutH = 960;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(kOutW) * kOutH * 3U, 0U);
    const int dst_x0 = static_cast<int>(nova_vp.x);
    const int dst_y0 = static_cast<int>(nova_vp.y);
    const int dst_w = static_cast<int>(nova_vp.width);
    const int dst_h = static_cast<int>(nova_vp.height);
    const int ui_w = modern_ui.pixel_width();
    const int ui_h = modern_ui.pixel_height();

    for (int y = 0; y < dst_h && (dst_y0 + y) < kOutH; ++y) {
        const int src_y = std::min(res.height - 1, y / scale);
        const int ui_y = std::min(ui_h - 1, y);
        const auto* ui_row = modern_ui.row(ui_y);
        for (int x = 0; x < dst_w && (dst_x0 + x) < kOutW; ++x) {
            const int src_x = std::min(res.width - 1, x / scale);
            const int ui_x = std::min(ui_w - 1, x);
            const std::size_t bi =
                (static_cast<std::size_t>(src_y) * static_cast<std::size_t>(res.width) +
                 static_cast<std::size_t>(src_x)) * 4U;
            const std::size_t ui = static_cast<std::size_t>(ui_x) * 4U;
            const int ur = ui_row[ui + 0];
            const int ug = ui_row[ui + 1];
            const int ub = ui_row[ui + 2];
            const int ua = ui_row[ui + 3];
            // Premultiplied alpha over opaque base frame.
            const int inv_a = 255 - ua;
            const int r = std::min(255, ur + (base_rgba[bi + 0] * inv_a) / 255);
            const int g = std::min(255, ug + (base_rgba[bi + 1] * inv_a) / 255);
            const int b = std::min(255, ub + (base_rgba[bi + 2] * inv_a) / 255);
            const std::size_t oi =
                (static_cast<std::size_t>(dst_y0 + y) * kOutW +
                 static_cast<std::size_t>(dst_x0 + x)) * 3U;
            rgb[oi + 0] = static_cast<std::uint8_t>(r);
            rgb[oi + 1] = static_cast<std::uint8_t>(g);
            rgb[oi + 2] = static_cast<std::uint8_t>(b);
        }
    }

    std::filesystem::create_directories(output_path.parent_path());
    std::ofstream out{output_path, std::ios::binary | std::ios::trunc};
    out << "P6\n" << kOutW << " " << kOutH << "\n255\n";
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

void test_presets_and_nova_scaling() {
    const auto presets = render::display_resolution_presets();
    OL_CHECK(presets.size() == 3U);
    OL_CHECK(presets[0].width == 426 && presets[0].height == 320);
    OL_CHECK(presets[1].width == 640 && presets[1].height == 480);
    OL_CHECK(presets[2].width == 640 && presets[2].height == 360);
    OL_CHECK(!render::find_display_resolution_preset(320, 200).has_value());
    OL_CHECK(render::find_display_resolution_preset(426, 320) == 0U);
    OL_CHECK(render::find_display_resolution_preset(640, 480) == 1U);
    OL_CHECK(render::find_display_resolution_preset(640, 360) == 2U);

    // Exact Nova 1280x960 integer scales:
    const auto v426 = compat::proportional_viewport(1280, 960, 426, 320);
    OL_CHECK(v426.scale == 3.0F);
    OL_CHECK(v426.presentation_scale == 3);
    OL_CHECK(static_cast<int>(v426.width) == 1278 && static_cast<int>(v426.height) == 960);
    OL_CHECK(static_cast<int>(v426.x) == 1 && static_cast<int>(v426.y) == 0);

    const auto v480 = compat::proportional_viewport(1280, 960, 640, 480);
    OL_CHECK(v480.scale == 2.0F);
    OL_CHECK(v480.presentation_scale == 2);
    OL_CHECK(static_cast<int>(v480.width) == 1280 && static_cast<int>(v480.height) == 960);
    OL_CHECK(static_cast<int>(v480.x) == 0 && static_cast<int>(v480.y) == 0);

    const auto v360 = compat::proportional_viewport(1280, 960, 640, 360);
    OL_CHECK(v360.scale == 2.0F);
    OL_CHECK(v360.presentation_scale == 2);
    OL_CHECK(static_cast<int>(v360.width) == 1280 && static_cast<int>(v360.height) == 720);
    OL_CHECK(static_cast<int>(v360.x) == 0 && static_cast<int>(v360.y) == 120);
}

void test_fifty_consecutive_switches_and_state_invariance(
    const std::filesystem::path& data_root) {
    const auto dir = std::filesystem::temp_directory_path() / "openlegend_res_50";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto default_toml = dir / openlegend::app::kDefaultConfigurationFilename;
    {
        std::ofstream out{default_toml, std::ios::binary};
        out << "[display]\nscale = 1.5\nwidth = 320\nheight = 200\n"
            << "[window]\nwidth = 1280\nheight = 960\nmaximized = false\n"
            << "[mods.'mods/original.toml']\nlast_slot = 4\n";
    }

    LegacyGameRuntime runtime{data_root, dir, 98765U, GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    runtime.configure_display_settings(GameResolution{426, 320}, false, default_toml);
    Access::load_new_game_snapshot(runtime);
    OL_CHECK(Access::start_world(runtime));
    Access::clear_effects(runtime);

    // 50 consecutive switches in world verifying coordinate & RNG invariance.
    const auto presets = render::display_resolution_presets();
    auto* ws = Access::world_session(runtime);
    OL_CHECK(ws != nullptr);
    const int wx = ws->world_x();
    const int wy = ws->world_y();
    const auto wdir = ws->direction();
    const auto rng_before = peek_rng(runtime);
    for (int step = 0; step < 50; ++step) {
        const auto& preset = presets[static_cast<std::size_t>(step + 1) % presets.size()];
        const GameResolution target{preset.width, preset.height};
        runtime.request_display_resolution(target);
        OL_CHECK(runtime.apply_pending_display_resolution());
        OL_CHECK((runtime.game_resolution() == target));
        OL_CHECK(ws->world_x() == wx && ws->world_y() == wy && ws->direction() == wdir);
        OL_CHECK(peek_rng(runtime) == rng_before);
        OL_CHECK(runtime.render());
        render::RgbaFramebuffer ui_fb;
        OL_CHECK(ui_fb.set_dimensions(target.width, target.height, 1));
        OL_CHECK(runtime.render_modern_ui(ui_fb));
    }

    // Verify scale was removed and last_slot survived.
    std::ifstream in{default_toml, std::ios::binary};
    const std::string saved{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    OL_CHECK(saved.find("scale") == std::string::npos);
    OL_CHECK(saved.find("last_slot = 4") != std::string::npos);

    // Scene state invariance.
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    auto* ss = Access::scene_session(runtime);
    OL_CHECK(ss != nullptr);
    const int sx = ss->scene_x();
    const int sy = ss->scene_y();
    const auto sdir = ss->direction();
    const auto scene_rng_before = peek_rng(runtime);
    for (const auto& preset : presets) {
        const GameResolution target{preset.width, preset.height};
        runtime.request_display_resolution(target);
        OL_CHECK(runtime.apply_pending_display_resolution());
        OL_CHECK((runtime.game_resolution() == target));
        OL_CHECK(ss->scene_x() == sx && ss->scene_y() == sy && ss->direction() == sdir);
        OL_CHECK(peek_rng(runtime) == scene_rng_before);
    }

    // Battle state invariance (when in safe interactive phase).
    if (Access::start_battle(runtime, 0)) {
        Access::clear_effects(runtime);
        auto* bs = Access::battle_session(runtime);
        OL_CHECK(bs != nullptr);
        const auto phase = bs->phase();
        const auto battle_rng_before = peek_rng(runtime);
        const auto role0_hp = runtime.game_state().ranger()->roles[0].hp;
        const auto role0_mp = runtime.game_state().ranger()->roles[0].mp;
        if (bs->can_resize_safely()) {
            for (const auto& preset : presets) {
                const GameResolution target{preset.width, preset.height};
                runtime.request_display_resolution(target);
                OL_CHECK(runtime.apply_pending_display_resolution());
                OL_CHECK((runtime.game_resolution() == target));
                OL_CHECK(bs->phase() == phase);
                OL_CHECK(runtime.game_state().ranger()->roles[0].hp == role0_hp);
                OL_CHECK(runtime.game_state().ranger()->roles[0].mp == role0_mp);
                OL_CHECK(peek_rng(runtime) == battle_rng_before);
            }
        }
    }

    std::filesystem::remove_all(dir);
}

void test_deferred_switching_and_rollback(const std::filesystem::path& data_root) {
    const auto dir = std::filesystem::temp_directory_path() / "openlegend_res_rollback";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto default_toml = dir / openlegend::app::kDefaultConfigurationFilename;
    {
        std::ofstream out{default_toml, std::ios::binary};
        out << "[display]\nwidth = 426\nheight = 320\n";
    }

    LegacyGameRuntime runtime{data_root, dir, 42U, GameResolution{426, 320}};
    OL_CHECK(runtime.valid());
    runtime.configure_display_settings(GameResolution{426, 320}, false, default_toml);

    // 1. Deferred during title fade startup.
    OL_CHECK(!runtime.can_apply_display_resolution_now());
    runtime.request_display_resolution(GameResolution{640, 480});
    OL_CHECK(runtime.apply_pending_display_resolution());
    OL_CHECK((runtime.game_resolution() == GameResolution{426, 320}));
    OL_CHECK(runtime.pending_display_resolution().has_value());
    Access::finish_title_startup(runtime);
    OL_CHECK(runtime.can_apply_display_resolution_now());
    OL_CHECK(runtime.apply_pending_display_resolution());
    OL_CHECK((runtime.game_resolution() == GameResolution{640, 480}));

    // 2. Simulated platform failure rolls back framebuffer & settings and flags error.
    runtime.request_display_resolution(GameResolution{640, 360});
    OL_CHECK(!runtime.apply_pending_display_resolution(
        [](GameResolution) { return false; }));
    OL_CHECK((runtime.game_resolution() == GameResolution{640, 480}));
    OL_CHECK(runtime.settings_resolution_failed());
    OL_CHECK(Access::settings_menu(runtime).display_width() == 640);
    OL_CHECK(Access::settings_menu(runtime).display_height() == 480);

    // 3. Disk write failure rolls back platform, framebuffer, and settings.
    runtime.configure_display_settings(GameResolution{640, 480}, false, dir);
    int platform_width = 640;
    int platform_height = 480;
    runtime.request_display_resolution(GameResolution{426, 320});
    OL_CHECK(!runtime.apply_pending_display_resolution([&](const GameResolution target) {
        platform_width = target.width;
        platform_height = target.height;
        return true;
    }));
    OL_CHECK(platform_width == 640 && platform_height == 480);
    OL_CHECK((runtime.game_resolution() == GameResolution{640, 480}));
    OL_CHECK(runtime.settings_resolution_failed());

    // 4. Deferred during scripted scene motion.
    Access::load_new_game_snapshot(runtime);
    const auto pos = Access::enter_scene_at_walkable(
        runtime, 70, openlegend::scene::SceneDirection::down);
    OL_CHECK(pos.has_value());
    runtime.configure_display_settings(GameResolution{640, 480}, false, default_toml);
    Access::set_scene_scripted_motion(runtime, true);
    runtime.request_display_resolution(GameResolution{640, 360});
    OL_CHECK(!runtime.can_apply_display_resolution_now());
    OL_CHECK(runtime.apply_pending_display_resolution());
    OL_CHECK((runtime.game_resolution() == GameResolution{640, 480}));
    Access::set_scene_scripted_motion(runtime, false);
    OL_CHECK(runtime.can_apply_display_resolution_now());
    OL_CHECK(runtime.apply_pending_display_resolution());
    OL_CHECK((runtime.game_resolution() == GameResolution{640, 360}));

    std::filesystem::remove_all(dir);
}

void capture_screenshots_if_requested(const std::filesystem::path& data_root) {
    const char* out_env = std::getenv("OPENLEGEND_CAPTURE_SCREENSHOTS_DIR");
    if (out_env == nullptr || out_env[0] == '\0') {
        return;
    }
    const std::filesystem::path out_dir{out_env};
    const auto save_dir = std::filesystem::temp_directory_path() / "openlegend_res_shots";
    std::filesystem::remove_all(save_dir);
    std::filesystem::create_directories(save_dir);

    for (const auto& preset : render::display_resolution_presets()) {
        const GameResolution res{preset.width, preset.height};
        const std::string tag =
            std::to_string(res.width) + "x" + std::to_string(res.height);

        LegacyGameRuntime runtime{data_root, save_dir, 12345U, res};
        OL_CHECK(runtime.valid());
        runtime.set_gamepad_prompt_mode(true, false);
        runtime.set_build_version_label("phase3b-preview");
        Access::finish_title_startup(runtime);

        // Title
        write_composited_ppm(out_dir / (tag + "_01_title.ppm"), runtime, res);

        // Settings (normal)
        OL_CHECK(runtime.toggle_settings_menu());
        write_composited_ppm(out_dir / (tag + "_02_settings.ppm"), runtime, res);

        // Settings (locked display resolution + error notice)
        Access::settings_menu(runtime).set_display_resolution_locked(true);
        Access::settings_menu(runtime).set_resolution_error(true);
        write_composited_ppm(out_dir / (tag + "_03_settings_locked.ppm"), runtime, res);
        Access::settings_menu(runtime).set_display_resolution_locked(false);
        Access::settings_menu(runtime).set_resolution_error(false);
        OL_CHECK(runtime.toggle_settings_menu());

        // World
        Access::load_new_game_snapshot(runtime);
        OL_CHECK(Access::start_world(runtime));
        Access::clear_effects(runtime);
        write_composited_ppm(out_dir / (tag + "_04_world.ppm"), runtime, res);

        // Minimap
        runtime.toggle_world_minimap();
        write_composited_ppm(out_dir / (tag + "_05_minimap.ppm"), runtime, res);
        runtime.toggle_world_minimap();

        // Game menu, status, items, save list
        Access::set_view(runtime, LegacyGameView::game_menu);
        Access::game_menu(runtime).set_context(openlegend::ui::GameMenuContext::world);
        Access::game_menu(runtime).show_main();
        write_composited_ppm(out_dir / (tag + "_06_game_menu.ppm"), runtime, res);

        Access::update_menu_counts(runtime);
        Access::game_menu(runtime).open_status_panel(false);
        write_composited_ppm(out_dir / (tag + "_07_status.ppm"), runtime, res);

        Access::update_menu_counts(runtime);
        Access::game_menu(runtime).open_items(false);
        write_composited_ppm(out_dir / (tag + "_08_items.ppm"), runtime, res);

        Access::game_menu(runtime).show_main();
        (void)Access::game_menu(runtime).handle_key(openlegend::input::legacy_key::up);
        (void)Access::game_menu(runtime).handle_key(openlegend::input::legacy_key::enter);
        (void)Access::game_menu(runtime).handle_key(openlegend::input::legacy_key::enter);
        Access::refresh_save_list(runtime, 0U);
        write_composited_ppm(out_dir / (tag + "_09_save_list.ppm"), runtime, res);

        // Scene (real entrance inside scene 70)
        const auto pos = Access::enter_scene_at_entrance(runtime, 70);
        OL_CHECK(pos.has_value());
        write_composited_ppm(out_dir / (tag + "_10_scene.ppm"), runtime, res);

        // Dialogue (script 2 inside scene 0, properly entered so background matches)
        if (Access::enter_scene_at_entrance(runtime, 0).has_value()) {
            Access::set_view(runtime, LegacyGameView::scene);
            OL_CHECK(runtime.render());
            Access::start_event_on_current_scene(runtime, 2, 0);
            write_composited_ppm(out_dir / (tag + "_11_dialogue.ppm"), runtime, res);
        }

        // Y/N question (script 931 inside scene 0)
        if (Access::enter_scene_at_entrance(runtime, 0).has_value()) {
            Access::set_view(runtime, LegacyGameView::scene);
            OL_CHECK(runtime.render());
            Access::start_event_on_current_scene(runtime, 931, 8);
            write_composited_ppm(out_dir / (tag + "_12_yes_no.ppm"), runtime, res);
        }

        // Shop (scene 1, script 938 advanced past dialogue to shop list)
        if (Access::enter_scene_at_entrance(runtime, 1).has_value()) {
            Access::set_view(runtime, LegacyGameView::scene);
            OL_CHECK(runtime.render());
            Access::start_event_on_current_scene(runtime, 938, 16);
            write_composited_ppm(out_dir / (tag + "_13_shop.ppm"), runtime, res);
        }

        // Battle (advance past party selection into active battlefield HUD)
        if (Access::start_battle(runtime, 0)) {
            Access::clear_effects(runtime);
            if (auto* bs = Access::battle_session(runtime); bs != nullptr) {
                for (int i = 0; i < 64 &&
                     bs->phase() == openlegend::battle::BattleSessionPhase::party_selection;
                     ++i) {
                    static_cast<void>(bs->handle_key(openlegend::input::legacy_key::down));
                    static_cast<void>(bs->handle_key(openlegend::input::legacy_key::enter));
                }
                for (int i = 0; i < 128 &&
                     bs->phase() != openlegend::battle::BattleSessionPhase::player_action &&
                     bs->phase() != openlegend::battle::BattleSessionPhase::player_action_initial_present;
                     ++i) {
                    if (bs->phase() == openlegend::battle::BattleSessionPhase::initial_fade_to_black) {
                        static_cast<void>(bs->finish_initial_fade_to_black());
                    } else {
                        bs->advance();
                        static_cast<void>(runtime.render());
                        bs->finish_presented_tick();
                    }
                }
            }
            write_composited_ppm(out_dir / (tag + "_14_battle.ppm"), runtime, res);
        }
    }

    std::filesystem::remove_all(save_dir);
}

}  // namespace

int main() {
    const auto data_root = openlegend::test::game_data_root();
    test_presets_and_nova_scaling();
    test_fifty_consecutive_switches_and_state_invariance(data_root);
    test_deferred_switching_and_rollback(data_root);
    capture_screenshots_if_requested(data_root);
    return openlegend::test::failures == 0 ? 0 : 1;
}
