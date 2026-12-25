#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "openlegend/app/legacy_game_runtime.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/big5.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/basic_ui_renderer.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
#include "openlegend/ui/new_game_attributes.hpp"
#include "openlegend/ui/save_list_renderer.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "test_support.hpp"

namespace openlegend::app {

struct LegacyGameRuntimeTestAccess {
    static void set_view(LegacyGameRuntime& runtime, const LegacyGameView view) noexcept {
        runtime.view_ = view;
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

    static void set_scene_question_presented(
        LegacyGameRuntime& runtime, const bool presented) noexcept {
        runtime.scene_question_presented_ = presented;
    }

    static void set_death_menu_active(
        LegacyGameRuntime& runtime, const bool active) noexcept {
        runtime.scene_death_menu_active_ = active;
    }

    static void set_world_menu_event_phase(
        LegacyGameRuntime& runtime, const int phase_value) noexcept {
        runtime.world_menu_event_phase_ =
            static_cast<LegacyGameRuntime::WorldMenuEventPhase>(phase_value);
    }

    static std::unique_ptr<scene::SceneSession> make_question_session(
        LegacyGameRuntime& runtime,
        const scene::SceneSessionContext context,
        const std::int16_t scene_id,
        const std::int16_t script_id,
        const std::int16_t event_id = -1) {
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
            context,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        if (!session->valid()) {
            return nullptr;
        }
        session->set_yes_no_prompt_style(runtime.yes_no_prompt_style_);
        auto step = session->begin_event(script_id, event_id);
        for (int tries = 0; tries < 8 &&
             (step.kind == scene::SceneStepKind::dialogue ||
              step.kind == scene::SceneStepKind::present); ++tries) {
            step = session->resume(scene::SceneResponse::acknowledge);
        }
        return session;
    }

    static std::pair<std::int16_t, std::int16_t> find_question_script(
        LegacyGameRuntime&, const bool require_leading_dialogue = false) {
        // Real KDEF scripts verified from original data:
        //   script 2: op=1 (dialogue) -> op=0 (present) -> op=5 (battle question)
        //   script 931: op=11 (rest question)
        return {0, require_leading_dialogue ? std::int16_t{2} : std::int16_t{931}};
    }

    static std::unique_ptr<scene::SceneSession> make_death_menu_session(
        LegacyGameRuntime& runtime, const std::int16_t scene_id) {
        auto* live_snapshot = runtime.game_state_.snapshot();
        if (live_snapshot == nullptr) {
            return nullptr;
        }
        auto session = std::make_unique<scene::SceneSession>(
            runtime.data_root_,
            *live_snapshot,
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
        auto step = session->begin_event(190, 0, 0, 0);
        for (int tries = 0; tries < 8 && step.kind != scene::SceneStepKind::battle; ++tries) {
            step = session->resume(scene::SceneResponse::acknowledge);
        }
        if (step.kind != scene::SceneStepKind::battle) {
            return nullptr;
        }
        step = session->resume(scene::SceneResponse::battle_defeat);
        if (step.kind == scene::SceneStepKind::fade_from_black) {
            step = session->resume(scene::SceneResponse::acknowledge);
        }
        if (step.kind != scene::SceneStepKind::death_menu) {
            return nullptr;
        }
        session->set_yes_no_prompt_style(runtime.yes_no_prompt_style_);
        return session;
    }

    static scene::SceneSession* scene_session(LegacyGameRuntime& runtime) noexcept {
        return runtime.scene_session_.get();
    }

    static scene::SceneSession* world_menu_event_session(
        LegacyGameRuntime& runtime) noexcept {
        return runtime.world_menu_event_session_.get();
    }

    static void set_scene_session(
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session) noexcept {
        runtime.scene_session_ = std::move(session);
    }

    static void set_world_menu_event_session(
        LegacyGameRuntime& runtime,
        std::unique_ptr<scene::SceneSession> session) noexcept {
        runtime.world_menu_event_session_ = std::move(session);
    }

    static void clear_scene_effect(LegacyGameRuntime& runtime) noexcept {
        runtime.clear_scene_effect();
    }

    static void prepare_save_list(LegacyGameRuntime& runtime) {
        runtime.save_list_entries_[0].state = ui::SaveListEntryState::ready;
    }

    static std::unique_ptr<ui::NewGameAttributeController>& attribute_controller(
        LegacyGameRuntime& runtime) noexcept {
        return runtime.attribute_controller_;
    }

    static void begin_attributes(LegacyGameRuntime& runtime) {
        auto* ranger = runtime.game_state_.ranger();
        OL_CHECK(ranger != nullptr);
        if (ranger == nullptr) {
            return;
        }
        runtime.attribute_controller_ =
            std::make_unique<ui::NewGameAttributeController>(
                ranger->roles[0], runtime.random_);
        runtime.view_ = LegacyGameView::attributes;
    }

    static void load_new_game_snapshot(LegacyGameRuntime& runtime) {
        for (int i = 0; i < 256 &&
             runtime.title_startup_phase_ != LegacyGameRuntime::TitleStartupPhase::none;
             ++i) {
            (void)runtime.render();
            runtime.finish_presented_tick();
            runtime.advance();
        }
        (void)runtime.handle_key(input::legacy_key::enter, false, false);
        for (int i = 0; i < 64 && runtime.view_ != LegacyGameView::name_entry; ++i) {
            (void)runtime.render();
            runtime.finish_presented_tick();
            runtime.advance();
        }
        OL_CHECK(runtime.view_ == LegacyGameView::name_entry);
        OL_CHECK(runtime.game_state_.ranger() != nullptr);
    }

    static std::unique_ptr<scene::SceneSession> make_raw_session(
        LegacyGameRuntime& runtime,
        const scene::SceneSessionContext context,
        const std::int16_t scene_id) {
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
            context,
            runtime.startup_resources_.fixed_shadow_mask(),
            runtime.startup_resources_.shifted_shadow_mask());
        if (!session->valid()) {
            return nullptr;
        }
        session->set_yes_no_prompt_style(runtime.yes_no_prompt_style_);
        return session;
    }

    static ui::BasicUiRenderer& basic_ui_renderer(LegacyGameRuntime& runtime) noexcept {
        return runtime.basic_renderer_;
    }

    static ui::ModernUiRenderer& modern_ui_renderer(LegacyGameRuntime& runtime) noexcept {
        return runtime.modern_ui_renderer_;
    }

    static ui::SaveListRenderer& save_list_renderer(LegacyGameRuntime& runtime) noexcept {
        return runtime.save_list_renderer_;
    }

    static const compat::LegacyPalette& palette(const LegacyGameRuntime& runtime) noexcept {
        return runtime.startup_resources_.palette();
    }
};

}  // namespace openlegend::app

namespace {

using Clock = std::chrono::steady_clock;
using openlegend::app::LegacyGameRuntime;
using openlegend::app::LegacyGameRuntimeTestAccess;
using openlegend::app::LegacyGameView;
using openlegend::compat::GamepadButton;
using openlegend::compat::HostKey;
using openlegend::input::GamepadKeyAction;
using openlegend::input::GamepadYesNoController;
using openlegend::input::YesNoPromptMode;
using openlegend::text::YesNoPromptStyle;

std::uint8_t host_key_to_legacy_key(const HostKey key) noexcept {
    switch (key) {
    case HostKey::y: return openlegend::input::legacy_key::yes;
    case HostKey::n: return openlegend::input::legacy_key::no;
    case HostKey::enter: return openlegend::input::legacy_key::enter;
    case HostKey::escape: return openlegend::input::legacy_key::escape;
    case HostKey::d: return openlegend::input::legacy_key::delete_save;
    default: return 0U;
    }
}

bool has_pulse(
    const std::vector<GamepadKeyAction>& actions, const HostKey key) noexcept {
    return actions.size() == 2U &&
        actions[0].key == key && actions[0].pressed && !actions[0].allow_repeat &&
        actions[1].key == key && !actions[1].pressed && !actions[1].allow_repeat;
}

std::unique_ptr<LegacyGameRuntime> make_runtime(
    const std::filesystem::path& data_root,
    const std::filesystem::path& save_dir) {
    std::filesystem::create_directories(save_dir);
    return std::make_unique<LegacyGameRuntime>(
        data_root,
        save_dir,
        12345U,
        openlegend::app::GameResolution{320, 200});
}

void test_non_prompt_mapping_and_swap() {
    GamepadYesNoController controller;
    const auto t0 = Clock::time_point{};
    controller.sync_prompt_mode(YesNoPromptMode::none, t0);

    auto actions = controller.handle_button(GamepadButton::south, true, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && actions[0].pressed);
    actions = controller.handle_button(GamepadButton::south, false, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && !actions[0].pressed);

    actions = controller.handle_button(GamepadButton::east, true, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && actions[0].pressed);
    actions = controller.handle_button(GamepadButton::east, false, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && !actions[0].pressed);

    controller.set_swap_ab(true);
    actions = controller.handle_button(GamepadButton::south, true, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && actions[0].pressed);
    actions = controller.handle_button(GamepadButton::south, false, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::escape && !actions[0].pressed);

    actions = controller.handle_button(GamepadButton::east, true, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && actions[0].pressed);
    actions = controller.handle_button(GamepadButton::east, false, false, t0);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && !actions[0].pressed);
}

void test_prompt_guard_and_dialogue_spam() {
    GamepadYesNoController controller;
    auto now = Clock::time_point{};

    // Hold A during dialogue, then enter a question prompt.
    controller.sync_prompt_mode(YesNoPromptMode::none, now);
    auto actions = controller.handle_button(GamepadButton::south, true, false, now);
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && actions[0].pressed);

    now += std::chrono::milliseconds{50};
    controller.sync_prompt_mode(YesNoPromptMode::standard, now);
    // Repeat while still held must not answer the question.
    OL_CHECK(controller.handle_button(GamepadButton::south, true, true, now + std::chrono::milliseconds{400}).empty());
    // Releasing releases the old Enter key, does not send Y.
    actions = controller.handle_button(GamepadButton::south, false, false, now + std::chrono::milliseconds{400});
    OL_CHECK(actions.size() == 1U && actions[0].key == HostKey::enter && !actions[0].pressed);

    // Pressing inside the 300ms guard window is ignored and requires release.
    controller.sync_prompt_mode(YesNoPromptMode::none, now + std::chrono::milliseconds{500});
    const auto prompt_start = now + std::chrono::milliseconds{600};
    controller.sync_prompt_mode(YesNoPromptMode::standard, prompt_start);
    OL_CHECK(controller.handle_button(GamepadButton::south, true, false, prompt_start + std::chrono::milliseconds{100}).empty());
    // Still held past 300ms: still ignored because it was pressed inside guard.
    OL_CHECK(controller.handle_button(GamepadButton::south, true, false, prompt_start + std::chrono::milliseconds{350}).empty());
    OL_CHECK(controller.handle_button(GamepadButton::south, false, false, prompt_start + std::chrono::milliseconds{360}).empty());

    // Fresh press after 300ms answers Yes; fresh press B answers No.
    actions = controller.handle_button(GamepadButton::south, true, false, prompt_start + std::chrono::milliseconds{400});
    OL_CHECK(has_pulse(actions, HostKey::y));
    OL_CHECK(controller.handle_button(GamepadButton::south, false, false, prompt_start + std::chrono::milliseconds{450}).empty());

    actions = controller.handle_button(GamepadButton::east, true, false, prompt_start + std::chrono::milliseconds{500});
    OL_CHECK(has_pulse(actions, HostKey::n));

    // With A/B swapped, physical east is Yes and physical south is No.
    controller.set_swap_ab(true);
    OL_CHECK(controller.handle_button(GamepadButton::east, false, false, prompt_start + std::chrono::milliseconds{550}).empty());
    actions = controller.handle_button(GamepadButton::east, true, false, prompt_start + std::chrono::milliseconds{600});
    OL_CHECK(has_pulse(actions, HostKey::y));
    actions = controller.handle_button(GamepadButton::south, true, false, prompt_start + std::chrono::milliseconds{650});
    OL_CHECK(has_pulse(actions, HostKey::n));
}

void test_delete_confirmation_hold_rules() {
    GamepadYesNoController controller;
    const auto start = Clock::time_point{};
    controller.sync_prompt_mode(YesNoPromptMode::delete_confirmation, start);

    // Short press A (< 1s) does not delete or cancel.
    const auto press_a = start + std::chrono::milliseconds{350};
    OL_CHECK(controller.handle_button(GamepadButton::south, true, false, press_a).empty());
    OL_CHECK(controller.poll_hold(press_a + std::chrono::milliseconds{999}).empty());
    OL_CHECK(controller.time_until_hold_complete(press_a + std::chrono::milliseconds{400}).has_value());
    OL_CHECK(controller.handle_button(GamepadButton::south, false, false, press_a + std::chrono::milliseconds{999}).empty());
    OL_CHECK(controller.poll_hold(press_a + std::chrono::milliseconds{1500}).empty());

    // Short press B cancels with N.
    auto actions = controller.handle_button(GamepadButton::east, true, false, start + std::chrono::milliseconds{2000});
    OL_CHECK(has_pulse(actions, HostKey::n));
    OL_CHECK(controller.handle_button(GamepadButton::east, false, false, start + std::chrono::milliseconds{2050}).empty());

    // Any other button (e.g. west) also cancels with N.
    actions = controller.handle_button(GamepadButton::west, true, false, start + std::chrono::milliseconds{2100});
    OL_CHECK(has_pulse(actions, HostKey::n));
    OL_CHECK(controller.handle_button(GamepadButton::west, false, false, start + std::chrono::milliseconds{2150}).empty());

    // Hold A for 1 full second confirms Y once.
    const auto hold_start = start + std::chrono::milliseconds{2200};
    OL_CHECK(controller.handle_button(GamepadButton::south, true, false, hold_start).empty());
    OL_CHECK(controller.poll_hold(hold_start + std::chrono::milliseconds{999}).empty());
    actions = controller.poll_hold(hold_start + std::chrono::milliseconds{1000});
    OL_CHECK(has_pulse(actions, HostKey::y));
    OL_CHECK(controller.poll_hold(hold_start + std::chrono::milliseconds{2000}).empty());
    OL_CHECK(controller.handle_button(GamepadButton::south, false, false, hold_start + std::chrono::milliseconds{2100}).empty());

    // Swapped A/B requires holding physical B (east) for 1 second.
    controller.set_swap_ab(true);
    const auto swap_start = start + std::chrono::milliseconds{5000};
    actions = controller.handle_button(GamepadButton::south, true, false, swap_start);
    OL_CHECK(has_pulse(actions, HostKey::n));
    OL_CHECK(controller.handle_button(GamepadButton::south, false, false, swap_start + std::chrono::milliseconds{50}).empty());
    OL_CHECK(controller.handle_button(GamepadButton::east, true, false, swap_start + std::chrono::milliseconds{100}).empty());
    actions = controller.poll_hold(swap_start + std::chrono::milliseconds{1100});
    OL_CHECK(has_pulse(actions, HostKey::y));
}

void test_all_nine_yes_no_locations(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_yn_test_saves";
    std::filesystem::remove_all(save_root);
    auto game = make_runtime(data_root, save_root);
    OL_CHECK(game->valid());
    LegacyGameRuntimeTestAccess::load_new_game_snapshot(*game);
    OL_CHECK(!game->awaiting_yes_no());

    // Helper to trigger a question event from real KDEF data without mutating live snapshot.
    const auto [q_scene, q_script] = LegacyGameRuntimeTestAccess::find_question_script(*game);
    OL_CHECK(q_script >= 0);

    // 1. attributes (new game attribute confirmation)
    LegacyGameRuntimeTestAccess::begin_attributes(*game);
    OL_CHECK(game->awaiting_yes_no());
    OL_CHECK(!game->awaiting_delete_confirmation());
    {
        GamepadYesNoController pad;
        const auto t0 = Clock::time_point{};
        pad.sync_prompt_mode(YesNoPromptMode::standard, t0);
        const auto actions = pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{350});
        OL_CHECK(has_pulse(actions, HostKey::y));
        // Keyboard 'Y' still works directly.
        (void)game->handle_key(host_key_to_legacy_key(actions[0].key), false, false);
        OL_CHECK(LegacyGameRuntimeTestAccess::attribute_controller(*game) != nullptr);
        OL_CHECK(!game->awaiting_yes_no());  // blocked by pending_new_game_wait_present_
    }

    // Re-create clean runtime for remaining 8 sites.
    game = make_runtime(data_root, save_root);
    LegacyGameRuntimeTestAccess::load_new_game_snapshot(*game);
    const auto [dq_scene, dq_script] =
        LegacyGameRuntimeTestAccess::find_question_script(*game, true);
    OL_CHECK(dq_script >= 0);

    // End-to-end dialogue-to-question spam check on a real SceneSession.
    if (dq_script >= 0) {
        auto session = LegacyGameRuntimeTestAccess::make_raw_session(
            *game, openlegend::scene::SceneSessionContext::scene, dq_scene);
        OL_CHECK(session != nullptr);
        if (session != nullptr) {
            auto step = session->begin_event(dq_script);
            OL_CHECK(step.kind == openlegend::scene::SceneStepKind::dialogue);
            LegacyGameRuntimeTestAccess::set_scene_session(*game, std::move(session));
            LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::scene);
            LegacyGameRuntimeTestAccess::set_scene_question_presented(*game, false);

            GamepadYesNoController pad;
            auto now = Clock::time_point{};
            pad.sync_prompt_mode(YesNoPromptMode::none, now);

            // Spam / hold A during dialogue until question arrives.
            for (int tries = 0; tries < 8 &&
                 (LegacyGameRuntimeTestAccess::scene_session(*game)->pending().kind ==
                      openlegend::scene::SceneStepKind::dialogue ||
                  LegacyGameRuntimeTestAccess::scene_session(*game)->pending().kind ==
                      openlegend::scene::SceneStepKind::present); ++tries) {
                const auto press = pad.handle_button(GamepadButton::south, true, false, now);
                OL_CHECK(press.size() == 1U && press[0].key == HostKey::enter);
                (void)LegacyGameRuntimeTestAccess::scene_session(*game)->resume(
                    openlegend::scene::SceneResponse::acknowledge);
                const auto release = pad.handle_button(GamepadButton::south, false, false, now + std::chrono::milliseconds{20});
                OL_CHECK(release.size() == 1U && release[0].key == HostKey::enter && !release[0].pressed);
                now += std::chrono::milliseconds{40};
            }
            // Also hold A on the last transition into question.
            (void)pad.handle_button(GamepadButton::south, true, false, now);
            OL_CHECK(
                LegacyGameRuntimeTestAccess::scene_session(*game)->pending().kind ==
                openlegend::scene::SceneStepKind::question);
            game->finish_presented_tick();
            OL_CHECK(game->awaiting_yes_no());

            // Transition to standard prompt while A is held/spammed -> ignored.
            pad.sync_prompt_mode(YesNoPromptMode::standard, now);
            OL_CHECK(pad.handle_button(GamepadButton::south, true, true, now + std::chrono::milliseconds{100}).empty());
            const auto rel = pad.handle_button(GamepadButton::south, false, false, now + std::chrono::milliseconds{120});
            OL_CHECK(rel.size() == 1U && rel[0].key == HostKey::enter && !rel[0].pressed);
            // Pressing inside 300ms guard window is still ignored.
            OL_CHECK(pad.handle_button(GamepadButton::south, true, false, now + std::chrono::milliseconds{200}).empty());
            OL_CHECK(pad.handle_button(GamepadButton::south, false, false, now + std::chrono::milliseconds{250}).empty());
            OL_CHECK(
                LegacyGameRuntimeTestAccess::scene_session(*game)->pending().kind ==
                openlegend::scene::SceneStepKind::question);

            // Fresh press after >= 300ms answers Yes and leaves question.
            const auto yes_actions = pad.handle_button(
                GamepadButton::south, true, false, now + std::chrono::milliseconds{350});
            OL_CHECK(has_pulse(yes_actions, HostKey::y));
            (void)game->handle_key(host_key_to_legacy_key(yes_actions[0].key), false, false);
            OL_CHECK(
                LegacyGameRuntimeTestAccess::scene_session(*game)->pending().kind !=
                openlegend::scene::SceneStepKind::question);
        }
        game = make_runtime(data_root, save_root);
        LegacyGameRuntimeTestAccess::load_new_game_snapshot(*game);
    }

    // 2. scene question
    {
        auto session = LegacyGameRuntimeTestAccess::make_question_session(
            *game, openlegend::scene::SceneSessionContext::scene, q_scene, q_script);
        OL_CHECK(session != nullptr);
        OL_CHECK(session->pending().kind == openlegend::scene::SceneStepKind::question);
        LegacyGameRuntimeTestAccess::set_scene_session(*game, std::move(session));
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::scene);
        LegacyGameRuntimeTestAccess::set_scene_question_presented(*game, false);
        OL_CHECK(!game->awaiting_yes_no());
        LegacyGameRuntimeTestAccess::set_scene_question_presented(*game, true);
        OL_CHECK(game->awaiting_yes_no());
        OL_CHECK(!game->awaiting_delete_confirmation());
    }

    // 3. world event question
    {
        auto session = LegacyGameRuntimeTestAccess::make_question_session(
            *game,
            openlegend::scene::SceneSessionContext::world_event_overlay,
            0,
            q_script);
        OL_CHECK(session != nullptr);
        OL_CHECK(session->pending().kind == openlegend::scene::SceneStepKind::question);
        LegacyGameRuntimeTestAccess::set_world_menu_event_session(*game, std::move(session));
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::world);
        // WorldMenuEventPhase::running == 1
        LegacyGameRuntimeTestAccess::set_world_menu_event_phase(*game, 1);
        LegacyGameRuntimeTestAccess::set_scene_question_presented(*game, true);
        OL_CHECK(game->awaiting_yes_no());
        OL_CHECK(!game->awaiting_delete_confirmation());
        LegacyGameRuntimeTestAccess::set_world_menu_event_phase(*game, 0);
        LegacyGameRuntimeTestAccess::set_world_menu_event_session(*game, nullptr);
    }

    // 4. game_menu item_confirmation
    {
        auto& gm = LegacyGameRuntimeTestAccess::game_menu(*game);
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::game_menu);
        gm.show_item_confirmation(openlegend::ui::GameMenuItemConfirmation::practice_reassign);
        OL_CHECK(game->awaiting_yes_no());
        OL_CHECK(!game->awaiting_delete_confirmation());
    }

    // 5. title delete_confirmation
    {
        auto& tm = LegacyGameRuntimeTestAccess::title_menu(*game);
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::title);
        LegacyGameRuntimeTestAccess::prepare_save_list(*game);
        tm = openlegend::ui::TitleMenuController{};
        (void)tm.handle_key(openlegend::input::legacy_key::down);
        (void)tm.handle_key(openlegend::input::legacy_key::enter);
        (void)tm.handle_key(openlegend::input::legacy_key::delete_save);
        OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::delete_confirmation);
        OL_CHECK(game->awaiting_delete_confirmation());
        OL_CHECK(game->awaiting_yes_no());
        // Short press A must NOT delete.
        GamepadYesNoController pad;
        const auto t0 = Clock::time_point{};
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0);
        OL_CHECK(pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{350}).empty());
        OL_CHECK(pad.handle_button(GamepadButton::south, false, false, t0 + std::chrono::milliseconds{800}).empty());
        OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::delete_confirmation);
        // Keyboard 'N' still cancels.
        (void)tm.handle_key(openlegend::input::legacy_key::no);
        OL_CHECK(tm.screen() == openlegend::ui::TitleScreen::load_slots);
        // Re-enter title delete confirmation: hold A 1s deletes; A/B swap flips confirm/cancel.
        (void)tm.handle_key(openlegend::input::legacy_key::delete_save);
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0 + std::chrono::milliseconds{1000});
        OL_CHECK(pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{1350}).empty());
        OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{2349}).empty());
        const auto del_yes = pad.poll_hold(t0 + std::chrono::milliseconds{2350});
        OL_CHECK(has_pulse(del_yes, HostKey::y));
        OL_CHECK(tm.handle_key(openlegend::input::legacy_key::yes).command == openlegend::ui::TitleCommand::delete_slot);
    }

    // 6. game_menu delete_confirmation
    {
        auto& gm = LegacyGameRuntimeTestAccess::game_menu(*game);
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::game_menu);
        gm.set_context(openlegend::ui::GameMenuContext::world);
        gm.show_main();
        (void)gm.handle_key(openlegend::input::legacy_key::up);  // system
        (void)gm.handle_key(openlegend::input::legacy_key::enter);
        (void)gm.handle_key(openlegend::input::legacy_key::enter);  // load_slots
        (void)gm.handle_key(openlegend::input::legacy_key::delete_save);
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::delete_confirmation);
        OL_CHECK(game->awaiting_delete_confirmation());
        OL_CHECK(game->awaiting_yes_no());
        // With A/B swap: short press B does not delete, hold B 1s deletes, A cancels.
        GamepadYesNoController pad;
        pad.set_swap_ab(true);
        const auto t0 = Clock::time_point{};
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0);
        OL_CHECK(pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{350}).empty());
        OL_CHECK(pad.handle_button(GamepadButton::east, false, false, t0 + std::chrono::milliseconds{900}).empty());
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::delete_confirmation);
        const auto cancel_actions = pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{950});
        OL_CHECK(has_pulse(cancel_actions, HostKey::n));
        (void)gm.handle_key(openlegend::input::legacy_key::no);
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::load_slots);
        (void)gm.handle_key(openlegend::input::legacy_key::delete_save);
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0 + std::chrono::milliseconds{1000});
        OL_CHECK(pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{1350}).empty());
        OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{2349}).empty());
        const auto del_yes = pad.poll_hold(t0 + std::chrono::milliseconds{2350});
        OL_CHECK(has_pulse(del_yes, HostKey::y));
        OL_CHECK(gm.handle_key(openlegend::input::legacy_key::yes).command == openlegend::ui::GameMenuCommand::delete_slot);
    }

    // 7. game_menu quit_confirmation
    {
        auto& gm = LegacyGameRuntimeTestAccess::game_menu(*game);
        LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::game_menu);
        gm.set_context(openlegend::ui::GameMenuContext::world);
        gm.show_main();
        (void)gm.handle_key(openlegend::input::legacy_key::up);  // system
        (void)gm.handle_key(openlegend::input::legacy_key::enter);
        (void)gm.handle_key(openlegend::input::legacy_key::up);  // quit
        (void)gm.handle_key(openlegend::input::legacy_key::enter);
        OL_CHECK(gm.screen() == openlegend::ui::GameMenuScreen::quit_confirmation);
        OL_CHECK(game->awaiting_yes_no());
        OL_CHECK(!game->awaiting_delete_confirmation());
    }

    // 8 & 9. death_menu delete_confirmation & quit_confirmation
    {
        auto session = LegacyGameRuntimeTestAccess::make_death_menu_session(
            *game, q_scene);
        OL_CHECK(session != nullptr);
        if (session != nullptr) {
            OL_CHECK(session->pending().kind == openlegend::scene::SceneStepKind::death_menu);
            LegacyGameRuntimeTestAccess::set_scene_session(*game, std::move(session));
            LegacyGameRuntimeTestAccess::clear_scene_effect(*game);
            LegacyGameRuntimeTestAccess::set_view(*game, LegacyGameView::scene);
            LegacyGameRuntimeTestAccess::set_death_menu_active(*game, true);
            auto& dm = LegacyGameRuntimeTestAccess::death_menu(*game);
            dm.reset();
            OL_CHECK(game->death_menu_accepts_input());

            // 8. death_menu quit_confirmation
            (void)dm.handle_key(openlegend::input::legacy_key::down);
            (void)dm.handle_key(openlegend::input::legacy_key::enter);
            OL_CHECK(dm.screen() == openlegend::ui::DeathMenuScreen::quit_confirmation);
            OL_CHECK(game->awaiting_yes_no());
            OL_CHECK(!game->awaiting_delete_confirmation());

            // 9. death_menu delete_confirmation
            dm.reset();
            (void)dm.handle_key(openlegend::input::legacy_key::enter);  // load_slots
            (void)dm.handle_key(openlegend::input::legacy_key::delete_save);
            OL_CHECK(dm.screen() == openlegend::ui::DeathMenuScreen::delete_confirmation);
            OL_CHECK(game->awaiting_delete_confirmation());
            OL_CHECK(game->awaiting_yes_no());
            GamepadYesNoController pad;
            const auto t0 = Clock::time_point{};
            pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0);
            OL_CHECK(pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{350}).empty());
            OL_CHECK(pad.handle_button(GamepadButton::south, false, false, t0 + std::chrono::milliseconds{800}).empty());
            OL_CHECK(dm.screen() == openlegend::ui::DeathMenuScreen::delete_confirmation);
            const auto cancel_actions = pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{850});
            OL_CHECK(has_pulse(cancel_actions, HostKey::n));
            (void)dm.handle_key(openlegend::input::legacy_key::no);
            OL_CHECK(dm.screen() == openlegend::ui::DeathMenuScreen::load_slots);
            (void)dm.handle_key(openlegend::input::legacy_key::delete_save);
            pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0 + std::chrono::milliseconds{1000});
            OL_CHECK(pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{1350}).empty());
            OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{2349}).empty());
            const auto del_yes = pad.poll_hold(t0 + std::chrono::milliseconds{2350});
            OL_CHECK(has_pulse(del_yes, HostKey::y));
            OL_CHECK(dm.handle_key(openlegend::input::legacy_key::yes).command == openlegend::ui::DeathMenuCommand::delete_slot);
        }
    }

    std::filesystem::remove_all(save_root);
}

void test_prompt_text_and_rendering(const std::filesystem::path& data_root) {
    using openlegend::text::format_yes_no_prompt;
    namespace gs = openlegend::text::game_strings;

    OL_CHECK(format_yes_no_prompt(gs::kAttributeQuestion, YesNoPromptStyle::keyboard) == gs::kAttributeQuestion);
    OL_CHECK(format_yes_no_prompt(gs::kAttributeQuestion, YesNoPromptStyle::gamepad_ab) == u8"   這樣的屬性滿意嗎？（Ａ是／Ｂ否）");
    OL_CHECK(format_yes_no_prompt(gs::kAttributeQuestion, YesNoPromptStyle::gamepad_ba) == u8"   這樣的屬性滿意嗎？（Ｂ是／Ａ否）");
    OL_CHECK(format_yes_no_prompt(gs::kQuitPrompt, YesNoPromptStyle::gamepad_ab) == u8"真要離開遊戲（Ａ是／Ｂ否）");
    OL_CHECK(format_yes_no_prompt(gs::kReturnToTitlePrompt, YesNoPromptStyle::gamepad_ab) == u8"返回主選單？（Ａ是／Ｂ否）");
    OL_CHECK(format_yes_no_prompt(gs::kReturnToTitlePrompt, YesNoPromptStyle::gamepad_ba) == u8"返回主選單？（Ｂ是／Ａ否）");
    OL_CHECK(format_yes_no_prompt(gs::kBattleQuestion, YesNoPromptStyle::gamepad_ba) == u8"是否與之過招（Ｂ是／Ａ否）");
    OL_CHECK(openlegend::text::yes_no_prompt_suffix(YesNoPromptStyle::gamepad_ab) == u8"（Ａ是／Ｂ否）");
    OL_CHECK(openlegend::text::yes_no_prompt_suffix(YesNoPromptStyle::gamepad_ba) == u8"（Ｂ是／Ａ否）");
    OL_CHECK(openlegend::text::delete_yes_no_prompt_suffix(YesNoPromptStyle::keyboard) == u8"（Ｙ／Ｎ）");
    OL_CHECK(openlegend::text::delete_yes_no_prompt_suffix(YesNoPromptStyle::gamepad_ab) == u8"（長按Ａ是／Ｂ否）");
    OL_CHECK(openlegend::text::delete_yes_no_prompt_suffix(YesNoPromptStyle::gamepad_ba) == u8"（長按Ｂ是／Ａ否）");

    // Verify rendering succeeds at 320x200 for all three prompt styles, including 3-char Big5 name.
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_yn_render_saves";
    std::filesystem::remove_all(save_root);
    auto game = make_runtime(data_root, save_root);
    OL_CHECK(game->valid());
    auto& basic_ui = LegacyGameRuntimeTestAccess::basic_ui_renderer(*game);
    auto& modern_ui = LegacyGameRuntimeTestAccess::modern_ui_renderer(*game);
    auto& save_ui = LegacyGameRuntimeTestAccess::save_list_renderer(*game);
    const auto& palette = LegacyGameRuntimeTestAccess::palette(*game);

    const auto name_big5 = openlegend::text::encode_big5(u8"張無忌");
    OL_CHECK(name_big5.has_value());
    openlegend::model::RoleState role{};
    openlegend::render::IndexedFramebuffer fb;
    fb.set_palette(palette);
    openlegend::render::RgbaFramebuffer rgba_fb;
    OL_CHECK(rgba_fb.set_dimensions(320, 200, 1));

    openlegend::ui::GameMenuController gm;
    openlegend::ui::DeathMenuController dm;
    openlegend::model::RuntimeRangerState ranger{};

    for (const auto style : {YesNoPromptStyle::keyboard, YesNoPromptStyle::gamepad_ab, YesNoPromptStyle::gamepad_ba}) {
        basic_ui.set_yes_no_prompt_style(style);
        OL_CHECK(basic_ui.render_attributes(role, *name_big5, fb));
        gm.show_item_confirmation(openlegend::ui::GameMenuItemConfirmation::practice_reassign);
        OL_CHECK(basic_ui.render_game_menu(gm, ranger, fb));
        gm.show_item_confirmation(openlegend::ui::GameMenuItemConfirmation::practice_castration);
        OL_CHECK(basic_ui.render_game_menu(gm, ranger, fb));
        gm.set_context(openlegend::ui::GameMenuContext::world);
        gm.show_main();
        (void)gm.handle_key(openlegend::input::legacy_key::up);
        (void)gm.handle_key(openlegend::input::legacy_key::enter);
        (void)gm.handle_key(openlegend::input::legacy_key::up);
        (void)gm.handle_key(openlegend::input::legacy_key::enter);
        OL_CHECK(basic_ui.render_game_menu(gm, ranger, fb));
        dm.reset();
        (void)dm.handle_key(openlegend::input::legacy_key::down);
        (void)dm.handle_key(openlegend::input::legacy_key::enter);
        OL_CHECK(basic_ui.render_death_menu(dm, fb));
        OL_CHECK(save_ui.render_delete_confirmation(0U, palette, modern_ui, rgba_fb, style, false));
        OL_CHECK(save_ui.render_delete_confirmation(0U, palette, modern_ui, rgba_fb, style, true));
        for (const auto& [w, h] : {std::pair{426, 320}, std::pair{640, 480}, std::pair{640, 360}}) {
            openlegend::render::RgbaFramebuffer hi_fb;
            OL_CHECK(hi_fb.set_dimensions(w, h, 1));
            OL_CHECK(save_ui.render_delete_confirmation(0U, palette, modern_ui, hi_fb, style, false));
            OL_CHECK(save_ui.render_delete_confirmation(0U, palette, modern_ui, hi_fb, style, true));
        }
        std::array<openlegend::ui::SaveListEntry, openlegend::ui::kSaveListPageSize> entries{};
        entries[0].state = openlegend::ui::SaveListEntryState::ready;
        OL_CHECK(save_ui.render(openlegend::ui::SaveListMode::load, 0U, entries, palette, modern_ui, rgba_fb, style));
        OL_CHECK(save_ui.render(openlegend::ui::SaveListMode::save, 0U, entries, palette, modern_ui, rgba_fb, style));
    }

    // Verify SceneSession question overlay rendering for all three styles.
    LegacyGameRuntimeTestAccess::load_new_game_snapshot(*game);
    const auto [q_scene, q_script] = LegacyGameRuntimeTestAccess::find_question_script(*game);
    OL_CHECK(q_script >= 0);
    if (q_script >= 0) {
        auto session = LegacyGameRuntimeTestAccess::make_question_session(
            *game, openlegend::scene::SceneSessionContext::scene, q_scene, q_script);
        OL_CHECK(session != nullptr);
        if (session != nullptr) {
            OL_CHECK(session->pending().kind == openlegend::scene::SceneStepKind::question);
            for (const auto style : {YesNoPromptStyle::keyboard, YesNoPromptStyle::gamepad_ab, YesNoPromptStyle::gamepad_ba}) {
                session->set_yes_no_prompt_style(style);
                OL_CHECK(session->render_overlay(fb));
            }
        }
    }

    std::filesystem::remove_all(save_root);
}

void test_gamepad_delete_save_trigger() {
    GamepadYesNoController pad;
    const auto t0 = Clock::time_point{};
    pad.sync_prompt_mode(YesNoPromptMode::none, t0);

    // Outside save list, X does not trigger delete_save.
    pad.set_save_list_active(false);
    OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t0).empty());
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t0 + std::chrono::milliseconds{20}).empty());

    // On save list (title / game_menu / death_menu), X triggers single-shot 'D'.
    pad.set_save_list_active(true);
    const auto trigger = pad.handle_button(GamepadButton::west, true, false, t0 + std::chrono::milliseconds{40});
    OL_CHECK(has_pulse(trigger, HostKey::d));
    OL_CHECK(pad.handle_button(GamepadButton::west, true, true, t0 + std::chrono::milliseconds{80}).empty());
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t0 + std::chrono::milliseconds{100}).empty());

    // Feed through TitleMenuController -> enters delete_confirmation -> hold A 1s -> delete_slot.
    openlegend::ui::TitleMenuController title;
    (void)title.handle_key(openlegend::input::legacy_key::down);
    (void)title.handle_key(openlegend::input::legacy_key::enter);
    OL_CHECK(title.screen() == openlegend::ui::TitleScreen::load_slots);
    (void)title.handle_key(host_key_to_legacy_key(trigger[0].key));
    OL_CHECK(title.screen() == openlegend::ui::TitleScreen::delete_confirmation);

    const auto confirm_start = t0 + std::chrono::milliseconds{200};
    pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, confirm_start);
    OL_CHECK(pad.handle_button(GamepadButton::south, true, false, confirm_start + std::chrono::milliseconds{350}).empty());
    const auto yes_actions = pad.poll_hold(confirm_start + std::chrono::milliseconds{1350});
    OL_CHECK(has_pulse(yes_actions, HostKey::y));
    const auto result = title.handle_key(host_key_to_legacy_key(yes_actions[0].key));
    OL_CHECK(result.command == openlegend::ui::TitleCommand::delete_slot);
    OL_CHECK(title.screen() == openlegend::ui::TitleScreen::load_slots);
}

void test_attributes_baberuth_gamepad_and_keyboard(const std::filesystem::path& data_root) {
    const auto save_root = std::filesystem::temp_directory_path() / "openlegend_baberuth_saves";
    const auto backup_root = std::filesystem::temp_directory_path() / "openlegend_baberuth_backup";
    std::filesystem::remove_all(save_root);
    std::filesystem::remove_all(backup_root);

    auto game = make_runtime(data_root, save_root);
    OL_CHECK(game->valid());
    LegacyGameRuntimeTestAccess::load_new_game_snapshot(*game);
    // Outside attributes screen, apply_new_game_baberuth_cheat() must return false.
    OL_CHECK(!game->awaiting_new_game_attributes());
    OL_CHECK(!game->apply_new_game_baberuth_cheat());

    LegacyGameRuntimeTestAccess::begin_attributes(*game);
    OL_CHECK(game->awaiting_new_game_attributes());

    const auto t0 = Clock::time_point{};
    GamepadYesNoController pad;

    // 1. X held BEFORE entering attributes screen must NOT trigger until released + pressed again.
    pad.sync_prompt_mode(YesNoPromptMode::none, t0);
    pad.set_attributes_roll_active(false);
    OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t0).empty());
    static_cast<void>(pad.take_special_actions());

    pad.sync_prompt_mode(YesNoPromptMode::standard, t0 + std::chrono::milliseconds{10});
    pad.set_attributes_roll_active(true);
    OL_CHECK(pad.handle_button(GamepadButton::west, true, true, t0 + std::chrono::milliseconds{400}).empty());
    OL_CHECK(pad.take_special_actions().empty());
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t0 + std::chrono::milliseconds{420}).empty());

    // 2. X pressed inside 300ms guard window is ignored and requires release + fresh press.
    const auto t_enter = t0 + std::chrono::milliseconds{1000};
    pad.sync_prompt_mode(YesNoPromptMode::none, t_enter - std::chrono::milliseconds{10});
    pad.set_attributes_roll_active(false);
    pad.sync_prompt_mode(YesNoPromptMode::standard, t_enter);
    pad.set_attributes_roll_active(true);
    OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{150}).empty());
    OL_CHECK(pad.take_special_actions().empty());
    // Still held past 300ms -> ignored.
    OL_CHECK(pad.handle_button(GamepadButton::west, true, true, t_enter + std::chrono::milliseconds{400}).empty());
    OL_CHECK(pad.take_special_actions().empty());
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t_enter + std::chrono::milliseconds{420}).empty());

    // 3. Fresh X press after 300ms emits apply_baberuth_attributes (and zero key actions -> no reroll).
    const auto x_keys = pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{500});
    OL_CHECK(x_keys.empty());
    const auto x_special = pad.take_special_actions();
    OL_CHECK(x_special.size() == 1U &&
             x_special[0] == openlegend::input::GamepadSpecialAction::apply_baberuth_attributes);
    // Repeat while held must NOT re-emit.
    OL_CHECK(pad.handle_button(GamepadButton::west, true, true, t_enter + std::chrono::milliseconds{600}).empty());
    OL_CHECK(pad.take_special_actions().empty());
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t_enter + std::chrono::milliseconds{650}).empty());

    // Apply via runtime and verify exact BABERUTH stats + no backup created.
    OL_CHECK(game->apply_new_game_baberuth_cheat());
    const auto* ranger = game->game_state().ranger();
    OL_CHECK(ranger != nullptr);
    const auto& p = ranger->roles[0];
    OL_CHECK(p.mp_type == 2);
    OL_CHECK(p.maximum_mp == 40);
    OL_CHECK(p.maximum_hp == 50);
    OL_CHECK(p.iq == 100);
    OL_CHECK(p.increased_life == 10);
    OL_CHECK(p.attack == 30 && p.defence == 30 && p.speed == 30);
    OL_CHECK(LegacyGameRuntimeTestAccess::attribute_controller(*game)->cheat_active());
    OL_CHECK(!std::filesystem::exists(backup_root));

    // 4. Y (north) rerolls once and clears cheat_active_; B returns to name_entry (does NOT reroll).
    const auto y_keys = pad.handle_button(GamepadButton::north, true, false, t_enter + std::chrono::milliseconds{700});
    OL_CHECK(has_pulse(y_keys, HostKey::n));
    static_cast<void>(game->handle_key(host_key_to_legacy_key(y_keys[0].key), false, false));
    OL_CHECK(!LegacyGameRuntimeTestAccess::attribute_controller(*game)->cheat_active());
    OL_CHECK(pad.handle_button(GamepadButton::north, true, true, t_enter + std::chrono::milliseconds{710}).empty());
    OL_CHECK(pad.handle_button(GamepadButton::north, false, false, t_enter + std::chrono::milliseconds{720}).empty());

    const auto b_return = pad.handle_button(GamepadButton::east, true, false, t_enter + std::chrono::milliseconds{740});
    OL_CHECK(b_return.empty());
    const auto b_return_sp = pad.take_special_actions();
    OL_CHECK(b_return_sp.size() == 1U &&
             b_return_sp[0] == openlegend::input::GamepadSpecialAction::return_to_name_entry);
    OL_CHECK(pad.handle_button(GamepadButton::east, false, false, t_enter + std::chrono::milliseconds{760}).empty());

    // 5. swap_ab = true: B (east) accepts, Start accepts, Y (north) rerolls, A (south) returns to name_entry, X (west) STILL applies BABERUTH!
    pad.set_swap_ab(true);
    const auto x_swapped = pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{800});
    OL_CHECK(x_swapped.empty());
    const auto x_swapped_special = pad.take_special_actions();
    OL_CHECK(x_swapped_special.size() == 1U &&
             x_swapped_special[0] == openlegend::input::GamepadSpecialAction::apply_baberuth_attributes);
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t_enter + std::chrono::milliseconds{820}).empty());
    OL_CHECK(game->apply_new_game_baberuth_cheat());
    OL_CHECK(LegacyGameRuntimeTestAccess::attribute_controller(*game)->cheat_active());

    const auto swapped_reroll = pad.handle_button(GamepadButton::north, true, false, t_enter + std::chrono::milliseconds{850});
    OL_CHECK(has_pulse(swapped_reroll, HostKey::n));
    static_cast<void>(game->handle_key(host_key_to_legacy_key(swapped_reroll[0].key), false, false));
    OL_CHECK(!LegacyGameRuntimeTestAccess::attribute_controller(*game)->cheat_active());
    OL_CHECK(pad.handle_button(GamepadButton::north, false, false, t_enter + std::chrono::milliseconds{870}).empty());

    const auto swapped_back = pad.handle_button(GamepadButton::south, true, false, t_enter + std::chrono::milliseconds{880});
    OL_CHECK(swapped_back.empty());
    const auto swapped_back_sp = pad.take_special_actions();
    OL_CHECK(swapped_back_sp.size() == 1U &&
             swapped_back_sp[0] == openlegend::input::GamepadSpecialAction::return_to_name_entry);
    OL_CHECK(pad.handle_button(GamepadButton::south, false, false, t_enter + std::chrono::milliseconds{890}).empty());

    // 6. Keyboard BABERUTH typing sequence still works identically.
    for (const char ch : std::string_view{"BABERUTH"}) {
        static_cast<void>(game->handle_key(static_cast<std::uint8_t>(ch), false, false));
    }
    OL_CHECK(LegacyGameRuntimeTestAccess::attribute_controller(*game)->cheat_active());

    // 7. Other screens: X on scene Y/N question must NOT emit apply_baberuth_attributes;
    //    X on world/scene emits toggle_status_items; X on save list sends 'D'.
    pad.sync_prompt_mode(YesNoPromptMode::none, t_enter + std::chrono::milliseconds{900});
    pad.set_attributes_roll_active(false);
    pad.set_save_list_active(true);
    OL_CHECK(has_pulse(pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{920}), HostKey::d));
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t_enter + std::chrono::milliseconds{940}).empty());
    pad.set_save_list_active(false);
    OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{960}).empty());
    const auto world_x = pad.take_special_actions();
    OL_CHECK(world_x.size() == 1U &&
             world_x[0] == openlegend::input::GamepadSpecialAction::toggle_status_items);
    OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t_enter + std::chrono::milliseconds{980}).empty());
    pad.sync_prompt_mode(YesNoPromptMode::standard, t_enter + std::chrono::milliseconds{1000});
    OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t_enter + std::chrono::milliseconds{1400}).empty());
    OL_CHECK(pad.take_special_actions().empty());

    // 8. Start held across entering attributes or pressed within 300ms MUST NOT accept;
    //    Start after release & 300ms and swapped B (east) both accept with HostKey::y.
    pad.sync_prompt_mode(YesNoPromptMode::none, t_enter + std::chrono::milliseconds{1420});
    OL_CHECK(pad.handle_button(GamepadButton::start, true, false, t_enter + std::chrono::milliseconds{1430}).empty());
    pad.set_attributes_roll_active(true);
    pad.sync_prompt_mode(YesNoPromptMode::standard, t_enter + std::chrono::milliseconds{1440});
    OL_CHECK(pad.handle_button(GamepadButton::start, true, true, t_enter + std::chrono::milliseconds{1800}).empty());
    OL_CHECK(pad.handle_button(GamepadButton::start, false, false, t_enter + std::chrono::milliseconds{1820}).empty());
    OL_CHECK(has_pulse(pad.handle_button(GamepadButton::start, true, false, t_enter + std::chrono::milliseconds{1850}), HostKey::y));
    OL_CHECK(pad.handle_button(GamepadButton::start, false, false, t_enter + std::chrono::milliseconds{1870}).empty());

    const auto swapped_accept = pad.handle_button(GamepadButton::east, true, false, t_enter + std::chrono::milliseconds{1900});
    OL_CHECK(has_pulse(swapped_accept, HostKey::y));
    static_cast<void>(game->handle_key(host_key_to_legacy_key(swapped_accept[0].key), false, false));

    // 9. Verify new attributes hint is rendered in gamepad modes (diff in y >= 176), differs between ab/ba,
    //    and keyboard mode has no bottom hint while keeping original question text.
    auto& basic_ui = LegacyGameRuntimeTestAccess::basic_ui_renderer(*game);
    const auto& palette = LegacyGameRuntimeTestAccess::palette(*game);
    const auto name_big5 = openlegend::text::encode_big5(u8"張無忌");
    OL_CHECK(name_big5.has_value());
    openlegend::render::IndexedFramebuffer fb_kb;
    openlegend::render::IndexedFramebuffer fb_ab;
    openlegend::render::IndexedFramebuffer fb_ba;
    fb_kb.set_palette(palette);
    fb_ab.set_palette(palette);
    fb_ba.set_palette(palette);
    basic_ui.set_yes_no_prompt_style(YesNoPromptStyle::keyboard);
    OL_CHECK(basic_ui.render_attributes(p, *name_big5, fb_kb));
    basic_ui.set_yes_no_prompt_style(YesNoPromptStyle::gamepad_ab);
    OL_CHECK(basic_ui.render_attributes(p, *name_big5, fb_ab));
    basic_ui.set_yes_no_prompt_style(YesNoPromptStyle::gamepad_ba);
    OL_CHECK(basic_ui.render_attributes(p, *name_big5, fb_ba));
    bool ab_has_hint_pixels = false;
    bool ba_differs_from_ab_hint = false;
    bool top_differs_from_kb = false;
    const auto kb_px = fb_kb.pixels();
    const auto ab_px = fb_ab.pixels();
    const auto ba_px = fb_ba.pixels();
    for (int y = 8; y < 24; ++y) {
        for (int x = 0; x < 320; ++x) {
            const auto idx = static_cast<std::size_t>(y * 320 + x);
            if (ab_px[idx] != kb_px[idx]) {
                top_differs_from_kb = true;
            }
        }
    }
    for (int y = 176; y < 200; ++y) {
        for (int x = 0; x < 320; ++x) {
            const auto idx = static_cast<std::size_t>(y * 320 + x);
            if (ab_px[idx] != kb_px[idx]) {
                ab_has_hint_pixels = true;
            }
            if (ba_px[idx] != ab_px[idx]) {
                ba_differs_from_ab_hint = true;
            }
        }
    }
    OL_CHECK(top_differs_from_kb);
    OL_CHECK(ab_has_hint_pixels);
    OL_CHECK(ba_differs_from_ab_hint);

    std::filesystem::remove_all(save_root);
    std::filesystem::remove_all(backup_root);
}

void test_cheat_menu_select_open_close_and_swap_ab() {
    using openlegend::compat::GamepadButton;
    using openlegend::compat::HostKey;
    using openlegend::input::GamepadSpecialAction;
    using openlegend::input::GamepadYesNoController;
    GamepadYesNoController pad;
    const auto t0 = std::chrono::steady_clock::now();

    // Hold Select 600ms -> fires open_cheat_menu.
    static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0));
    static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{599}));
    OL_CHECK(pad.take_special_actions().empty());
    static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
    auto actions = pad.take_special_actions();
    OL_CHECK(actions.size() == 1U && actions[0] == GamepadSpecialAction::open_cheat_menu);

    // Runtime opens cheat menu while Select is still held -> MUST NOT trigger close_cheat_menu.
    pad.set_cheat_menu_open(true);
    static_cast<void>(pad.handle_button(GamepadButton::back, true, true, t0 + std::chrono::milliseconds{650}));
    static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1500}));
    OL_CHECK(pad.take_special_actions().empty());

    // Release Select, then tap Select once -> immediately fires close_cheat_menu.
    static_cast<void>(pad.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1600}));
    static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0 + std::chrono::milliseconds{1700}));
    actions = pad.take_special_actions();
    OL_CHECK(actions.size() == 1U && actions[0] == GamepadSpecialAction::close_cheat_menu);

    // Runtime closes cheat menu while Select is still held -> holding >1s MUST NOT reopen!
    pad.set_cheat_menu_open(false);
    static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{3000}));
    OL_CHECK(pad.take_special_actions().empty());

    // Release Select, then hold 600ms again -> opens normally again.
    static_cast<void>(pad.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{3100}));
    static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0 + std::chrono::milliseconds{3200}));
    static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{3800}));
    actions = pad.take_special_actions();
    OL_CHECK(actions.size() == 1U && actions[0] == GamepadSpecialAction::open_cheat_menu);
    static_cast<void>(pad.handle_button(GamepadButton::back, false, false, t0 + std::chrono::milliseconds{3900}));

    // Verify A/B swap maps confirm/cancel without affecting L1/R1 or Select.
    pad.set_swap_ab(true);
    pad.set_paging_active(true);
    pad.set_cheat_menu_open(true);
    const auto a_key = pad.handle_button(GamepadButton::south, true, false, t0 + std::chrono::milliseconds{4000});
    const auto b_key = pad.handle_button(GamepadButton::east, true, false, t0 + std::chrono::milliseconds{4010});
    const auto l1_key = pad.handle_button(GamepadButton::left_shoulder, true, false, t0 + std::chrono::milliseconds{4020});
    const auto r1_key = pad.handle_button(GamepadButton::right_shoulder, true, false, t0 + std::chrono::milliseconds{4030});
    OL_CHECK(!a_key.empty() && a_key[0].key == HostKey::escape);
    OL_CHECK(!b_key.empty() && b_key[0].key == HostKey::enter);
    OL_CHECK(!l1_key.empty() && l1_key[0].key == HostKey::page_up);
    OL_CHECK(!r1_key.empty() && r1_key[0].key == HostKey::page_down);
    static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0 + std::chrono::milliseconds{4040}));
    actions = pad.take_special_actions();
    OL_CHECK(actions.size() == 1U && actions[0] == GamepadSpecialAction::close_cheat_menu);
}

void test_start_short_long_arbitration_and_walking_cancel() {
    using openlegend::compat::GamepadButton;
    using openlegend::compat::HostKey;
    using openlegend::input::GamepadSpecialAction;
    using openlegend::input::GamepadYesNoController;
    using openlegend::input::YesNoPromptMode;

    static_assert(
        GamepadYesNoController::kStartHoldDuration ==
        GamepadYesNoController::kLongPressHoldDuration);
    static_assert(
        GamepadYesNoController::kSelectHoldDuration ==
        GamepadYesNoController::kLongPressHoldDuration);
    static_assert(
        GamepadYesNoController::kLongPressHoldDuration ==
        std::chrono::milliseconds{600});

    const auto t0 = std::chrono::steady_clock::time_point{};

    // 1. Short press Start (<0.6s) fires open_game_menu on RELEASE, not press.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        OL_CHECK(pad.take_special_actions().empty());
        const auto rem = pad.time_until_hold_complete(t0 + std::chrono::milliseconds{250});
        OL_CHECK(rem.has_value() && *rem == std::chrono::milliseconds{350});
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{599}));
        const auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_game_menu);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1000}));
        OL_CHECK(pad.take_special_actions().empty());
    }

    // 2. Long press Start (>=0.6s) fires open_settings_menu; release does NOT open menu or close settings.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{599}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_settings_menu);
        pad.set_settings_menu_open(true);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1200}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1300}));
        OL_CHECK(pad.take_special_actions().empty());

        // Fresh short press Start inside settings closes settings; long press does nothing.
        static_cast<void>(pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{1400}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1600}));
        specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::close_settings_menu);

        static_cast<void>(pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{1700}));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{2400}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{2500}));
        OL_CHECK(pad.take_special_actions().empty());

        // B inside settings still emits escape.
        pad.set_walking_cancel_suppressed(false);
        const auto b_down = pad.handle_button(
            GamepadButton::east, true, false, t0 + std::chrono::milliseconds{2600});
        OL_CHECK(b_down.size() == 1U && b_down[0].key == HostKey::escape);
    }

    // 3. Long press Start released right at 600ms before poll_hold still triggers open_settings_menu.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{600}));
        const auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_settings_menu);
    }

    // 4. Start & Select held simultaneously: first to reach 600ms wins; the other is cancelled.
    {
        // Start first (t=0), Select second (t=200) -> only Start fires.
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        static_cast<void>(pad.handle_button(
            GamepadButton::back, true, false, t0 + std::chrono::milliseconds{200}));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_settings_menu);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1200}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1250}));
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1260}));
        OL_CHECK(pad.take_special_actions().empty());
    }
    {
        // Select first (t=0), Start second (t=200) -> only Select fires; releasing Start does not open menu.
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0));
        static_cast<void>(pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{200}));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_cheat_menu);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1200}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1210}));
        static_cast<void>(pad.handle_button(
            GamepadButton::back, false, false, t0 + std::chrono::milliseconds{1220}));
        OL_CHECK(pad.take_special_actions().empty());
    }
    {
        // Same timestamp: first pressed (Start) wins, Select cancelled.
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        const auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_settings_menu);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1000}));
        OL_CHECK(pad.take_special_actions().empty());
    }
    {
        // Same timestamp: first pressed (Select) wins, Start cancelled.
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::back, true, false, t0));
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{600}));
        const auto specials = pad.take_special_actions();
        OL_CHECK(specials.size() == 1U &&
            specials[0] == GamepadSpecialAction::open_cheat_menu);
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{700}));
        OL_CHECK(pad.take_special_actions().empty());
    }

    // 5. Entering disallowed state while holding Start cancels and requires fresh press.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        pad.set_start_allowed(false);
        pad.set_start_allowed(true);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{800}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{900}));
        OL_CHECK(pad.take_special_actions().empty());

        // Pressing while disallowed does nothing even after becoming allowed.
        pad.set_start_allowed(false);
        static_cast<void>(pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{1000}));
        pad.set_start_allowed(true);
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1800}));
        OL_CHECK(pad.take_special_actions().empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1900}));
        OL_CHECK(pad.take_special_actions().empty());
    }

    // 6. Walking cancel suppression blocks gamepad B (respecting swap_ab).
    {
        GamepadYesNoController pad;
        pad.set_walking_cancel_suppressed(true);
        OL_CHECK(pad.handle_button(GamepadButton::east, true, false, t0).empty());
        OL_CHECK(pad.handle_button(
            GamepadButton::east, false, false, t0 + std::chrono::milliseconds{50}).empty());
        // A still works as enter.
        const auto a_down = pad.handle_button(
            GamepadButton::south, true, false, t0 + std::chrono::milliseconds{60});
        OL_CHECK(a_down.size() == 1U && a_down[0].key == HostKey::enter);
        static_cast<void>(pad.handle_button(
            GamepadButton::south, false, false, t0 + std::chrono::milliseconds{70}));
        // With swap_ab, south is cancel (suppressed) and east is confirm (enter).
        pad.set_swap_ab(true);
        OL_CHECK(pad.handle_button(
            GamepadButton::south, true, false, t0 + std::chrono::milliseconds{80}).empty());
        static_cast<void>(pad.handle_button(
            GamepadButton::south, false, false, t0 + std::chrono::milliseconds{90}));
        const auto e_down = pad.handle_button(
            GamepadButton::east, true, false, t0 + std::chrono::milliseconds{100});
        OL_CHECK(e_down.size() == 1U && e_down[0].key == HostKey::enter);
        static_cast<void>(pad.handle_button(
            GamepadButton::east, false, false, t0 + std::chrono::milliseconds{110}));
        // Leaving walking restores cancel -> escape.
        pad.set_walking_cancel_suppressed(false);
        const auto b_down = pad.handle_button(
            GamepadButton::south, true, false, t0 + std::chrono::milliseconds{120});
        OL_CHECK(b_down.size() == 1U && b_down[0].key == HostKey::escape);
    }

    // 7. Y/N mode ignores Start short/long press.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        pad.sync_prompt_mode(YesNoPromptMode::standard, t0);
        static_cast<void>(pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{400}));
        static_cast<void>(pad.poll_hold(t0 + std::chrono::milliseconds{1200}));
        static_cast<void>(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1300}));
        OL_CHECK(pad.take_special_actions().empty());
    }
}

void test_start_close_game_menu_controller_rules() {
    using openlegend::compat::GamepadButton;
    using openlegend::input::GamepadSpecialAction;
    using openlegend::input::GamepadYesNoController;
    using openlegend::input::YesNoPromptMode;

    const auto t0 = std::chrono::steady_clock::time_point{};

    // 1. Fresh Start press closes game menu immediately across none, standard, and delete_confirmation.
    for (const auto mode : {
             YesNoPromptMode::none,
             YesNoPromptMode::standard,
             YesNoPromptMode::delete_confirmation,
         }) {
        for (const bool swapped : {false, true}) {
            GamepadYesNoController pad;
            pad.set_swap_ab(swapped);
            pad.set_start_allowed(false);
            pad.set_game_menu_close_allowed(true);
            pad.sync_prompt_mode(mode, t0);

            const auto down_keys = pad.handle_button(
                GamepadButton::start, true, false, t0 + std::chrono::milliseconds{400});
            OL_CHECK(down_keys.empty());
            const auto specials = pad.take_special_actions();
            OL_CHECK(specials.size() == 1U &&
                specials[0] == GamepadSpecialAction::close_game_menu);

            // Runtime closes menu while Start is still held -> no settings, no reopen, no 'n'.
            pad.set_game_menu_close_allowed(false);
            pad.sync_prompt_mode(YesNoPromptMode::none, t0 + std::chrono::milliseconds{410});
            pad.set_start_allowed(true);
            OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{1200}).empty());
            OL_CHECK(pad.take_special_actions().empty());
            OL_CHECK(pad.handle_button(
                GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1300}).empty());
            OL_CHECK(pad.take_special_actions().empty());
        }
    }

    // 2. Pre-held Start when entering game_menu must NOT trigger close_game_menu.
    {
        GamepadYesNoController pad;
        pad.set_start_allowed(true);
        static_cast<void>(pad.handle_button(GamepadButton::start, true, false, t0));
        pad.set_start_allowed(false);
        pad.set_game_menu_close_allowed(true);
        OL_CHECK(pad.handle_button(
            GamepadButton::start, true, true, t0 + std::chrono::milliseconds{100}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(
            GamepadButton::start, false, false, t0 + std::chrono::milliseconds{200}).empty());
        OL_CHECK(pad.take_special_actions().empty());
    }

    // 3. When close_allowed is false (e.g. title/death delete_confirmation), Start behaves as before.
    {
        GamepadYesNoController pad;
        pad.set_game_menu_close_allowed(false);
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0);
        const auto keys = pad.handle_button(
            GamepadButton::start, true, false, t0 + std::chrono::milliseconds{400});
        OL_CHECK(keys.size() == 2U && keys[0].key == openlegend::compat::HostKey::n);
        OL_CHECK(pad.take_special_actions().empty());
    }
}

void test_resolve_system_back_cancel_key() {
    const auto t0 = Clock::time_point{};

    // 1. Always means Cancel regardless of swap_ab; respects walking_cancel_suppressed.
    for (const bool swapped : {false, true}) {
        GamepadYesNoController pad;
        pad.set_swap_ab(swapped);
        pad.sync_prompt_mode(YesNoPromptMode::none, t0);
        pad.set_walking_cancel_suppressed(false);
        OL_CHECK(pad.resolve_system_back_cancel_key(t0) == openlegend::compat::HostKey::escape);

        pad.set_walking_cancel_suppressed(true);
        OL_CHECK(!pad.resolve_system_back_cancel_key(t0).has_value());

        // Exit confirm open always allows Cancel (escape) even if swap_ab is true.
        pad.set_exit_confirm_open(true);
        OL_CHECK(pad.resolve_system_back_cancel_key(t0) == openlegend::compat::HostKey::escape);
        pad.set_exit_confirm_open(false);
        pad.set_walking_cancel_suppressed(false);

        // Standard Y/N respects 300ms guard and returns 'n' after guard.
        pad.sync_prompt_mode(YesNoPromptMode::standard, t0);
        OL_CHECK(!pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{100}).has_value());
        OL_CHECK(!pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{299}).has_value());
        OL_CHECK(pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{300}) == openlegend::compat::HostKey::n);

        // Delete confirmation respects 300ms guard, cancels active delete hold,
        // and does NOT touch held button mask.
        const auto confirm_btn = pad.confirm_button();
        pad.sync_prompt_mode(YesNoPromptMode::delete_confirmation, t0 + std::chrono::milliseconds{500});
        OL_CHECK(pad.handle_button(confirm_btn, true, false, t0 + std::chrono::milliseconds{900}).empty());
        OL_CHECK(pad.any_button_held());
        OL_CHECK(!pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{799}).has_value());
        OL_CHECK(pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{950}) == openlegend::compat::HostKey::n);
        OL_CHECK(pad.any_button_held());
        // Holding confirm past 1s after system_back cancelled delete must NOT emit 'y'.
        OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{2500}).empty());
        OL_CHECK(pad.handle_button(confirm_btn, false, false, t0 + std::chrono::milliseconds{2600}).empty());
        OL_CHECK(!pad.any_button_held());

        // Holding physical B while resolving system_back preserves B's held state and release event.
        pad.sync_prompt_mode(YesNoPromptMode::none, t0 + std::chrono::milliseconds{3000});
        const auto cancel_btn = pad.cancel_button();
        const auto b_down = pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{3100});
        OL_CHECK(b_down.size() == 1U && b_down[0].key == openlegend::compat::HostKey::escape && b_down[0].pressed);
        OL_CHECK(pad.any_button_held());
        OL_CHECK(pad.resolve_system_back_cancel_key(t0 + std::chrono::milliseconds{3150}) == openlegend::compat::HostKey::escape);
        OL_CHECK(pad.any_button_held());
        const auto b_up = pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{3200});
        OL_CHECK(b_up.size() == 1U && b_up[0].key == openlegend::compat::HostKey::escape && !b_up[0].pressed);
        OL_CHECK(!pad.any_button_held());
    }
}

void test_name_entry_keyboard_and_swap_ab() {
    using openlegend::compat::GamepadButton;
    using openlegend::compat::HostKey;
    using openlegend::input::GamepadSpecialAction;
    using openlegend::input::GamepadYesNoController;
    using openlegend::input::YesNoPromptMode;
    const auto t0 = std::chrono::steady_clock::now();

    for (const bool swap_ab : {false, true}) {
        GamepadYesNoController pad;
        pad.set_swap_ab(swap_ab);
        pad.sync_prompt_mode(YesNoPromptMode::none, t0);
        const auto confirm_btn = pad.confirm_button();
        const auto cancel_btn = pad.cancel_button();

        // 1. Keyboard hidden: A opens keyboard; B backspaces or cancels; Start confirms; X & Y noop.
        pad.set_name_entry_state(true, true, false);
        OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t0).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t0 + std::chrono::milliseconds{10}).empty());
        OL_CHECK(pad.handle_button(GamepadButton::north, true, false, t0 + std::chrono::milliseconds{20}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(GamepadButton::north, false, false, t0 + std::chrono::milliseconds{30}).empty());

        OL_CHECK(pad.handle_button(confirm_btn, true, false, t0 + std::chrono::milliseconds{40}).empty());
        auto sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::open_name_keyboard);
        OL_CHECK(pad.handle_button(confirm_btn, true, true, t0 + std::chrono::milliseconds{60}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        // Holding A across hidden -> visible must NOT toggle closed.
        pad.set_name_entry_state(true, true, true);
        OL_CHECK(pad.handle_button(confirm_btn, true, true, t0 + std::chrono::milliseconds{65}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(confirm_btn, false, false, t0 + std::chrono::milliseconds{70}).empty());

        pad.set_name_entry_state(true, true, false);
        OL_CHECK(pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{80}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        OL_CHECK(pad.handle_button(cancel_btn, true, true, t0 + std::chrono::milliseconds{100}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{110}).empty());

        OL_CHECK(pad.handle_button(GamepadButton::start, true, false, t0 + std::chrono::milliseconds{120}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::confirm_name_entry);
        // Long-press Start must NOT trigger open_settings_menu or repeat confirm.
        OL_CHECK(pad.poll_hold(t0 + std::chrono::milliseconds{1000}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1020}).empty());
        OL_CHECK(pad.take_special_actions().empty());

        // 2. Keyboard visible: A dismisses keyboard (toggle); X, Y noop; B backspaces or cancels; Start confirms.
        pad.set_name_entry_state(true, true, true);
        OL_CHECK(pad.handle_button(confirm_btn, true, false, t0 + std::chrono::milliseconds{1040}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::dismiss_name_keyboard);
        // Holding A across visible -> hidden must NOT reopen immediately.
        pad.set_name_entry_state(true, true, false);
        OL_CHECK(pad.handle_button(confirm_btn, true, true, t0 + std::chrono::milliseconds{1045}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(confirm_btn, false, false, t0 + std::chrono::milliseconds{1050}).empty());

        pad.set_name_entry_state(true, true, true);
        OL_CHECK(pad.handle_button(GamepadButton::west, true, false, t0 + std::chrono::milliseconds{1060}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(GamepadButton::west, false, false, t0 + std::chrono::milliseconds{1070}).empty());
        OL_CHECK(pad.handle_button(GamepadButton::north, true, false, t0 + std::chrono::milliseconds{1080}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(GamepadButton::north, false, false, t0 + std::chrono::milliseconds{1090}).empty());

        OL_CHECK(pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{1100}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        // Held B transitioning visible -> hidden must NOT repeat!
        pad.set_name_entry_state(true, true, false);
        OL_CHECK(pad.handle_button(cancel_btn, true, true, t0 + std::chrono::milliseconds{1150}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{1160}).empty());

        // Start while keyboard visible still confirms.
        pad.set_name_entry_state(true, true, true);
        OL_CHECK(pad.handle_button(GamepadButton::start, true, false, t0 + std::chrono::milliseconds{1200}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::confirm_name_entry);
        OL_CHECK(pad.handle_button(GamepadButton::start, false, false, t0 + std::chrono::milliseconds{1210}).empty());

        // 3. Legacy name_entry mode: B also emits backspace_or_cancel_name_entry.
        pad.set_name_entry_state(true, false, false);
        OL_CHECK(pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{1250}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        OL_CHECK(pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{1260}).empty());

        // 4. Returning from attributes while B is held requires release before next B triggers.
        pad.set_name_entry_state(false, false, false);
        pad.set_attributes_roll_active(true);
        pad.sync_prompt_mode(YesNoPromptMode::standard, t0 + std::chrono::milliseconds{1300});
        OL_CHECK(pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{1700}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::return_to_name_entry);
        pad.set_attributes_roll_active(false);
        pad.sync_prompt_mode(YesNoPromptMode::none, t0 + std::chrono::milliseconds{1705});
        pad.set_name_entry_state(true, true, false);
        OL_CHECK(pad.handle_button(cancel_btn, true, true, t0 + std::chrono::milliseconds{1710}).empty());
        OL_CHECK(pad.take_special_actions().empty());
        OL_CHECK(pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{1720}).empty());
        OL_CHECK(pad.handle_button(cancel_btn, true, false, t0 + std::chrono::milliseconds{1730}).empty());
        sp = pad.take_special_actions();
        OL_CHECK(sp.size() == 1U && sp[0] == GamepadSpecialAction::backspace_or_cancel_name_entry);
        OL_CHECK(pad.handle_button(cancel_btn, false, false, t0 + std::chrono::milliseconds{1740}).empty());
    }
}

}  // namespace

int main() {
    test_non_prompt_mapping_and_swap();
    test_prompt_guard_and_dialogue_spam();
    test_delete_confirmation_hold_rules();
    test_gamepad_delete_save_trigger();
    const auto data_root = openlegend::test::game_data_root();
    test_all_nine_yes_no_locations(data_root);
    test_prompt_text_and_rendering(data_root);
    test_attributes_baberuth_gamepad_and_keyboard(data_root);
    test_cheat_menu_select_open_close_and_swap_ab();
    test_start_short_long_arbitration_and_walking_cancel();
    test_start_close_game_menu_controller_rules();
    test_resolve_system_back_cancel_key();
    test_name_entry_keyboard_and_swap_ab();
    return openlegend::test::failures == 0 ? 0 : 1;
}
