#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/app/cheat_service.hpp"
#include "openlegend/app/runtime_configuration.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/input/gamepad_settings.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/model/battle_assist.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/motion/authoritative_motion.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/persistence/ordinary_slot.hpp"
#include "openlegend/random/legacy_random.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/indexed_layer.hpp"
#include "openlegend/render/indexed_sprite_image.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/binary_file.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/resource/packed_archive.hpp"
#include "openlegend/scene/scene.hpp"
#include "openlegend/text/game_strings.hpp"
#include "openlegend/ui/basic_ui_renderer.hpp"
#include "openlegend/ui/cheat_menu.hpp"
#include "openlegend/ui/cheat_menu_renderer.hpp"
#include "openlegend/ui/death_menu.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/location_status_renderer.hpp"
#include "openlegend/ui/new_game_attributes.hpp"
#include "openlegend/ui/new_game_name_editor.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
#include "openlegend/ui/save_list_renderer.hpp"
#include "openlegend/ui/settings_menu.hpp"
#include "openlegend/ui/settings_menu_renderer.hpp"
#include "openlegend/ui/title_menu.hpp"
#include "openlegend/world/world_map.hpp"

namespace openlegend::input {
enum class DirectionRepeatContext : std::uint8_t;
}

namespace openlegend::app {

class WorldMinimap;

class LegacyStartupResources {
public:
    explicit LegacyStartupResources(const resource::DataRoot& data_root);

    NODISCARD bool valid() const noexcept { return error_.empty(); }

    NODISCARD const std::string& error() const noexcept { return error_; }

    NODISCARD const resource::PackedArchive& weather_sprites() const noexcept {
        return weather_sprites_;
    }

    NODISCARD const compat::LegacyPalette& palette() const noexcept {
        return palette_;
    }

    NODISCARD std::span<const std::uint16_t> fixed_shadow_mask() const noexcept {
        return fixed_shadow_mask_;
    }

    NODISCARD std::span<const std::uint16_t> shifted_shadow_mask() const noexcept {
        return shifted_shadow_mask_;
    }

    NODISCARD const model::RangerState& ranger() const noexcept {
        return *ranger_.ranger;
    }

    NODISCARD std::int64_t original_maximum_hp() const noexcept { return original_maximum_hp_; }

    NODISCARD std::int64_t original_maximum_mp() const noexcept { return original_maximum_mp_; }

    NODISCARD const model::PracticeRules& practice_rules() const noexcept {
        return practice_rules_;
    }

    NODISCARD std::span<const std::uint8_t> ranger_index_bytes() const noexcept {
        return ranger_.index_bytes;
    }

private:
    resource::PackedArchive weather_sprites_;
    compat::LegacyPalette palette_{};
    std::vector<std::uint16_t> fixed_shadow_mask_;
    std::vector<std::uint16_t> shifted_shadow_mask_;
    persistence::RangerLoadResult ranger_;
    std::int64_t original_maximum_hp_{};
    std::int64_t original_maximum_mp_{};
    model::PracticeRules practice_rules_{};
    std::string error_;
};

NODISCARD std::string_view ending_terminal_message() noexcept;

enum class LegacyKeyStateReset : std::uint8_t {
    none,
    edge,
    translated,
    down_translated,
    confirmation_group,
};

enum class NameEntryBResult : std::uint8_t {
    noop,
    cancelled_legacy_composition,
    erased_character,
    dismissed_keyboard,
    returned_to_title,
};

enum class LegacyGameView {
    title,
    name_entry,
    attributes,
    world,
    scene,
    battle,
    game_menu,
    settings,
    cheat_menu,
    exit_confirm,
    error,
    exited,
};

struct RgbaFadeOverlay {
    std::uint8_t alpha{};
    bool refresh_base_frame{true};
};

enum class NativeMotionDomain : std::uint8_t {
    none,
    world,
    scene,
};

struct NativeMotionPresentation {
    NativeMotionDomain domain{NativeMotionDomain::none};
    std::uint64_t sequence{};
    std::uint64_t palette_revision{};
    bool preview_palette_cycle{};
    bool destination_depth_phase{};
    motion::FixedPosition position;
    motion::FixedPosition source;
    motion::FixedPosition destination;
    // 演员精灵的世界位置；镜头平移时与插值相机位置（position）不同。
    motion::FixedPosition actor_position;
    const render::IndexedSpriteImage* actor_sprite{};
    const compat::LegacyPalette* palette{};

    NODISCARD bool active() const noexcept {
        return domain != NativeMotionDomain::none;
    }

    NODISCARD bool renderable() const noexcept {
        return active() && actor_sprite != nullptr && palette != nullptr;
    }
};

class LegacyGameRuntime {
    friend struct LegacyGameRuntimeTestAccess;

public:
    LegacyGameRuntime(std::filesystem::path data_root, std::uint32_t random_seed);

    LegacyGameRuntime(
        std::filesystem::path data_root,
        std::filesystem::path save_root,
        std::uint32_t random_seed);

    LegacyGameRuntime(
        std::filesystem::path data_root,
        std::filesystem::path save_root,
        std::uint32_t random_seed,
        GameResolution game_resolution,
        input::NameInputMethod name_input_method = input::NameInputMethod::legacy,
        std::chrono::nanoseconds movement_step_duration = {},
        model::NewGamePlusConfiguration new_game_plus_configuration = {});

    void advance(std::uint32_t bios_tick = 0U);

    void advance_motion(std::chrono::nanoseconds elapsed);

    NODISCARD bool resume_motion_after_endpoint_presented(
        std::chrono::nanoseconds presentation_elapsed);

    // 场景行走终点仍在处理（事件前重绘等）时，呈现后立即继续，不等下一个tick；
    // 返回是否已开始下一步平滑移动。
    NODISCARD bool continue_scene_endpoint_after_present();

    NODISCARD bool scene_endpoint_pending() const noexcept {
        return motion_tick_completed_ && scene_motion_endpoint_waiting_;
    }

    NODISCARD NativeMotionPresentation motion_presentation() const;

    NODISCARD bool render_motion_layers(
        render::IndexedFramebuffer& underlay,
        render::IndexedLayer& overlay,
        render::IndexedLayer& screen_effect) const;

    NODISCARD bool motion_layers_available() const noexcept;

    NODISCARD bool render_motion_weather(
        render::RgbaFramebuffer& screen_effect,
        const compat::LegacyPalette& palette) const;

    void set_weather_presentation_enabled(bool enabled) noexcept;

    void set_save_slot_memory(
        std::optional<std::uint16_t> last_slot, std::filesystem::path configuration_path,
        std::string mod_key, bool last_was_autosave = false);

    // 读取[paths] mod指定的MOD配置（文件名表、合战规则）；成功返回空串，否则返回原因。
    NODISCARD std::string load_mod_configuration(const std::filesystem::path& path);

    NODISCARD bool weather_presentation_active() const noexcept;

    NODISCARD std::uint64_t weather_revision() const noexcept;

    NODISCARD std::uint64_t weather_position_revision() const noexcept;

    NODISCARD bool motion_destination_depth_phase() const noexcept;

    NODISCARD bool motion_active() const noexcept { return authoritative_motion_.active(); }

    NODISCARD std::uint64_t motion_sequence() const noexcept {
        return authoritative_motion_.active() ? native_motion_sequence_ : 0U;
    }

    NODISCARD bool world_motion_endpoint_present_pending() const noexcept {
        return world_motion_endpoint_present_pending_;
    }

    NODISCARD std::optional<std::chrono::nanoseconds>
    time_until_motion_completion() const noexcept;

    LegacyKeyStateReset handle_key(
        std::uint8_t translated_key,
        bool control_down,
        bool shift_down,
        std::optional<std::uint32_t> bios_tick = std::nullopt,
        bool is_repeat = false);

    NODISCARD bool handle_text_input(std::u8string_view utf8_text);

    void handle_text_editing(std::u8string_view composition) noexcept;

    void set_name_input_method(input::NameInputMethod input_method) noexcept;

    void toggle_name_input_method() noexcept;

    NODISCARD input::NameInputMethod name_input_method() const noexcept;

    NODISCARD bool wants_text_input() const noexcept;

    NODISCARD bool name_entry_active() const noexcept;

    NODISCARD bool name_entry_modern_active() const noexcept;

    NODISCARD bool name_entry_empty() const noexcept;

    NODISCARD std::u8string name_utf8() const;

    NODISCARD bool name_entry_has_composition() const noexcept;

    NODISCARD bool name_entry_contains_unfinished_zhuyin() const noexcept;

    NODISCARD NameEntryBResult handle_gamepad_name_entry_b();

    NODISCARD bool name_text_input_hidden() const noexcept;

    bool request_name_text_input() noexcept;

    bool dismiss_name_text_input() noexcept;

    bool confirm_name_entry();

    void notify_name_text_input_shown() noexcept;

    void notify_name_text_input_hidden(bool explicit_user_dismiss) noexcept;

    NODISCARD bool take_name_text_input_reopen_request() noexcept;

    NODISCARD bool take_name_text_input_hide_request() noexcept;

    bool cancel_name_entry_to_title();

    bool return_to_name_entry_from_attributes() noexcept;

    NODISCARD std::size_t name_input_cursor_bytes() const noexcept;

    bool handle_world_input(
        bool left,
        bool up,
        bool down,
        bool right,
        bool menu_requested = false);

    // 世界小地图打开时四个方向键各自是否按住；可同时按两个方向斜向平移。
    void set_world_minimap_pan_keys(bool left, bool up, bool down, bool right) noexcept;

    // 世界小地图打开时逐帧读取 L1/R1 是否按住，实现短按一格、长按 250ms 后连续缩放。
    void update_world_minimap_zoom(
        bool zoom_out_held,
        bool zoom_in_held,
        std::chrono::steady_clock::time_point now) noexcept;

    NODISCARD double world_minimap_zoom() const noexcept;

    NODISCARD input::DirectionRepeatContext direction_repeat_context() const noexcept;

    NODISCARD bool scene_loop_uses_key_states() const noexcept;

    void set_scene_input_states(
        bool interact_down, bool main_ui_edge, bool weather_disable_edge) noexcept;

    NODISCARD scene::SceneInputReset take_scene_input_reset_request() noexcept;

    void finish_presented_tick(std::uint32_t bios_tick = 0U);

    NODISCARD bool needs_immediate_frame(std::uint32_t bios_tick) const noexcept;

    NODISCARD bool uses_fade_frame_clock() const noexcept;

    NODISCARD bool allows_speed_boost() const noexcept;

    NODISCARD RgbaFadeOverlay rgba_fade_overlay() const noexcept;

    void set_battle_confirmation_state(bool active) noexcept;

    void set_battle_menu_direction_states(
        bool down, bool up, bool left = false, bool right = false) noexcept;

    void set_battle_cursor_input_states(
        bool down, bool right, bool left, bool up, bool escape) noexcept;

    NODISCARD bool battle_menu_uses_key_states() const noexcept;

    NODISCARD bool battle_escape_uses_cursor_state() const noexcept;

    NODISCARD bool battle_direct_escape_active() const noexcept;

    bool cancel_battle_automatic_mode_by_system_back() noexcept;

    NODISCARD bool translated_key_input_blocked() const noexcept;

    // 战斗行动面板与武功列表数字快捷键：1～9对应第1～9项，0对应第10项；已处理时返回true。
    bool handle_battle_action_shortcut(std::uint8_t translated_key) noexcept;

    NODISCARD bool battle_shortcut_menu_active() const noexcept {
        return view_ == LegacyGameView::battle && battle_session_ != nullptr &&
            battle_session_->shortcut_menu_active();
    }

    NODISCARD bool death_menu_accepts_input() const noexcept;

    NODISCARD bool awaiting_delete_confirmation() const noexcept;

    NODISCARD bool awaiting_yes_no() const noexcept;

    NODISCARD bool awaiting_new_game_attributes() const noexcept;

    bool apply_new_game_baberuth_cheat();

    NODISCARD input::MoveProbeResult probe_movement_step(
        input::GridDirection direction) const noexcept;

    NODISCARD std::optional<input::GridDirection>
    current_facing_direction() const noexcept;

    NODISCARD bool ready_for_movement_step() const noexcept;

    void clear_queued_movement_direction() noexcept {
        queued_motion_direction_.reset();
    }

    NODISCARD std::optional<input::GridDirection>
    queued_movement_direction() const noexcept;

    NODISCARD std::pair<int, int> current_map_position() const noexcept;

    NODISCARD bool gamepad_walking_context() const noexcept;

    NODISCARD bool gamepad_cancel_suppressed_in_walking() const noexcept;

    NODISCARD bool gamepad_paging_active() const noexcept;

    NODISCARD bool battle_item_selection_active() const noexcept;

    NODISCARD bool menu_item_selection_active() const noexcept;

    NODISCARD bool item_category_paging_active() const noexcept;

    bool toggle_quick_status_items();

    void configure_gamepad_settings(
        const input::GamepadSettings& settings,
        const input::GamepadSettingsLocks& locks,
        std::filesystem::path program_configuration_path);

    void configure_display_settings(
        GameResolution resolution,
        bool locked,
        std::filesystem::path program_configuration_path);

    NODISCARD GameResolution game_resolution() const noexcept {
        return GameResolution{framebuffer_.pixel_width(), framebuffer_.pixel_height()};
    }

    NODISCARD bool display_resolution_locked() const noexcept {
        return settings_menu_.display_resolution_locked();
    }

    NODISCARD bool settings_resolution_failed() const noexcept {
        return settings_menu_.resolution_error();
    }

    NODISCARD std::optional<GameResolution> pending_display_resolution() const noexcept {
        return pending_display_resolution_;
    }

    NODISCARD bool can_apply_display_resolution_now() const noexcept;

    void request_display_resolution(GameResolution resolution) noexcept;

    bool apply_pending_display_resolution(
        const std::function<bool(GameResolution)>& apply_platform_resolution = {});

    NODISCARD const input::GamepadSettings& gamepad_settings() const noexcept {
        return settings_menu_.values();
    }

    NODISCARD const input::GamepadSettingsLocks& gamepad_settings_locks() const noexcept {
        return settings_menu_.locks();
    }

    NODISCARD bool settings_save_failed() const noexcept {
        return settings_menu_.save_error();
    }

    NODISCARD bool can_open_settings_menu() const noexcept;

    bool open_settings_menu();

    bool close_settings_menu_action();

    bool toggle_settings_menu();

    NODISCARD bool can_open_exit_confirm() const noexcept;

    bool handle_system_back();

    NODISCARD bool exit_confirm_shows_warning() const noexcept {
        return exit_confirm_mode_ == ExitConfirmMode::exit_program &&
            exit_confirm_return_view_ != LegacyGameView::title;
    }

    NODISCARD bool exit_confirm_is_autosave_failed() const noexcept {
        return exit_confirm_mode_ == ExitConfirmMode::autosave_failed;
    }

    NODISCARD std::uint8_t exit_confirm_selection() const noexcept {
        return exit_confirm_selection_;
    }

    NODISCARD bool can_autosave_now() const noexcept;

    NODISCARD bool write_autosave(std::string_view trigger_reason = "manual");

    bool handle_will_enter_background() noexcept;

    NODISCARD bool last_save_was_autosave() const noexcept {
        return last_save_was_autosave_;
    }

    NODISCARD bool can_open_game_menu_from_start() const noexcept;

    bool open_game_menu_from_start();

    NODISCARD bool can_close_game_menu_from_start() const noexcept;

    bool close_game_menu_from_start();

    NODISCARD bool can_open_cheat_menu() const noexcept;

    bool open_cheat_menu();

    void close_cheat_menu();

    bool close_cheat_menu_immediate();

    void reset_cheat_menu_repeat() noexcept { cheat_menu_.reset_repeat(); }

    void set_cheat_backup_options(CheatBackupOptions options) {
        cheat_backup_options_ = std::move(options);
    }

    NODISCARD const ui::CheatMenuController& cheat_menu() const noexcept {
        return cheat_menu_;
    }

    NODISCARD const model::BattleAssistConfig& battle_assist() const noexcept {
        return battle_assist_;
    }

    bool take_clear_cheat_close_movement_states_request() noexcept {
        const auto requested = clear_cheat_close_movement_states_requested_;
        clear_cheat_close_movement_states_requested_ = false;
        return requested;
    }

    void set_yes_no_prompt_style(text::YesNoPromptStyle style) noexcept;

    NODISCARD text::YesNoPromptStyle yes_no_prompt_style() const noexcept {
        return yes_no_prompt_style_;
    }

    void set_gamepad_prompt_mode(bool active, bool swap_ab) noexcept;

    void set_build_version_label(std::string label) {
        build_version_label_ = std::move(label);
    }

    std::uint8_t take_clear_battle_menu_direction_request() noexcept;

    std::uint8_t take_clear_battle_cursor_key_request() noexcept;

    bool take_clear_battle_confirmation_states_request() noexcept;

    NODISCARD bool render();

    NODISCARD bool render_modern_ui(render::RgbaFramebuffer& framebuffer);

    // 头顶飘字动画进行中或世界小地图刚开关，需要重画现代UI层。
    NODISCARD bool modern_ui_animating() const noexcept {
        return !status_floats_.empty() || world_minimap_refresh_frames_ > 0 ||
            (world_minimap_open_ && (world_minimap_pan_x_ != 0 || world_minimap_pan_y_ != 0 ||
                world_minimap_velocity_x_ != 0.0 || world_minimap_velocity_y_ != 0.0 ||
                world_minimap_zoom_direction_ != 0 || !world_minimap_notice_.empty()));
    }

    // 世界小地图打开中，或此刻可以打开（大地图或场景空闲时）。
    NODISCARD bool world_minimap_accepts_key() const noexcept;

    NODISCARD bool world_minimap_open() const noexcept { return world_minimap_open_; }

    NODISCARD bool world_minimap_teleport_confirm_open() const noexcept {
        return world_minimap_open_ && world_minimap_teleport_confirm_.has_value();
    }

    NODISCARD std::uint8_t world_minimap_teleport_confirm_selection() const noexcept {
        return world_minimap_teleport_confirm_.has_value()
            ? world_minimap_teleport_confirm_->selection
            : std::uint8_t{1U};
    }

    NODISCARD bool world_minimap_teleport_confirm_warns_no_return() const noexcept {
        return world_minimap_teleport_confirm_.has_value() &&
            world_minimap_teleport_confirm_->warn_may_not_return;
    }

    NODISCARD bool has_pending_scene_teleport() const noexcept {
        return pending_scene_teleport_.has_value();
    }

    NODISCARD bool can_scene_teleport_now() const noexcept;

    NODISCARD std::u8string_view world_minimap_notice() const noexcept {
        return world_minimap_notice_;
    }

    void toggle_world_minimap();

    void set_world_minimap_keys(std::vector<std::uint8_t> keys) {
        world_minimap_keys_ = std::move(keys);
    }

    NODISCARD bool is_world_minimap_key(const std::uint8_t translated_key) const noexcept {
        return std::find(world_minimap_keys_.begin(), world_minimap_keys_.end(), translated_key) !=
            world_minimap_keys_.end();
    }

    LegacyKeyStateReset handle_world_minimap_key(
        std::uint8_t translated_key, bool is_repeat = false);

    NODISCARD bool valid() const noexcept { return startup_error_.empty(); }

    NODISCARD bool running() const noexcept { return view_ != LegacyGameView::exited; }

    NODISCARD bool ending_complete() const noexcept { return ending_complete_; }

    NODISCARD bool fade_music_on_exit() const noexcept { return fade_music_on_exit_; }

    NODISCARD LegacyGameView view() const noexcept { return view_; }

    NODISCARD bool save_list_active() const noexcept {
        return (view_ == LegacyGameView::title &&
                title_menu_.screen() == ui::TitleScreen::load_slots) ||
            (view_ == LegacyGameView::game_menu &&
             (game_menu_.screen() == ui::GameMenuScreen::load_slots ||
              game_menu_.screen() == ui::GameMenuScreen::save_slots)) ||
            (death_menu_accepts_input() && death_menu_.save_list_active());
    }

    NODISCARD const std::string& error() const noexcept { return startup_error_; }

    NODISCARD render::IndexedFramebuffer& framebuffer() noexcept { return framebuffer_; }

    NODISCARD const model::RuntimeGameState& game_state() const noexcept { return game_state_; }

    NODISCARD std::optional<std::int16_t> scene_request() const noexcept {
        return scene_request_;
    }

    NODISCARD std::optional<std::int16_t> battle_request() const noexcept {
        return battle_request_;
    }

    NODISCARD std::vector<scene::SceneAudioCommand> take_scene_audio_commands();

    NODISCARD std::vector<battle::BattleAudioCommand> take_battle_audio_commands();

    bool take_clear_scene_exit_key_states_request() noexcept {
        const auto requested = clear_scene_exit_key_states_requested_;
        clear_scene_exit_key_states_requested_ = false;
        return requested;
    }


private:
    enum class PendingIo {
        none,
        load,
        save,
        inherit,
        save_completion,
    };

    enum class SceneEffectKind {
        none,
        present,
        fade_from_black,
        fade_to_black,
    };

    enum class LoadTransitionPhase {
        none,
        fade_to_black,
        first_black_present,
        second_black_present,
        fade_from_black,
    };

    enum class TitleStartupPhase {
        none,
        fade_to_black,
        black_menu_present,
        fade_from_black,
    };

    enum class BattleTransitionPhase {
        none,
        fade_to_black_before_initial_present,
        fade_to_black_after_complete,
    };

    enum class WorldMenuEventPhase {
        none,
        running,
        present,
        fade_to_black,
        fade_from_black,
        leave_pre_script_present,
        leave_post_fade_to_black,
        leave_post_redraw_present,
        leave_post_fade_from_black,
    };

    enum class SceneLeaveEventPhase {
        none,
        running,
        pre_script_present,
        fade_to_black,
        redraw_present,
        fade_from_black,
    };

    enum class DeferredMotionCommand : std::uint8_t {
        none,
        world_menu,
        scene_interact,
        scene_ui,
        scene_weather_disable,
        quick_status_items,
        settings_menu,
        exit_confirm,
    };

    NODISCARD bool start_world_motion(world::WorldDirection direction);

    void start_scene_motion(scene::SceneDirection direction);

    NODISCARD bool start_scripted_scene_motion();

    NODISCARD bool start_camera_pan_motion();

    void complete_authoritative_motion();

    void finish_completed_motion_tick();

    NODISCARD bool apply_deferred_motion_input();

    void handle_world_step_result(
        world::WorldDirection direction,
        const world::WorldStepResult& result);

    void open_world_menu();

    void close_settings_menu();

    void close_exit_confirm();

    NODISCARD bool render_exit_confirm_view(render::RgbaFramebuffer& framebuffer);

    void show_world_minimap_notice(std::u8string_view message);

    void clear_world_minimap_notice() noexcept;

    void confirm_scene_teleport();

    NODISCARD bool render_world_minimap_teleport_confirm(render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_world_minimap_notice(render::RgbaFramebuffer& framebuffer);

    void enter_cheat_menu(LegacyGameView return_view);

    void handle_cheat_menu_command(ui::CheatMenuCommand command);

    void execute_cheat_action(ui::CheatMenuAction action, bool skip_backup);

    NODISCARD CheatValidationContext cheat_validation_context() const noexcept;

    NODISCARD bool apply_game_resolution(GameResolution target) noexcept;

    NODISCARD bool can_open_settings_menu_from_current_state() const noexcept;

    NODISCARD bool prepare_scene_for_ui_open();

    NODISCARD bool world_or_scene_input_active() const noexcept;

    enum class ConfirmedExitAction : std::uint8_t {
        return_to_title,
        exit_program,
    };

    enum class ExitConfirmMode : std::uint8_t {
        exit_program,
        autosave_failed,
    };

    void clear_gameplay_session_state() noexcept;

    void return_to_title();

    void execute_confirmed_exit(ConfirmedExitAction action);

    void complete_confirmed_exit(ConfirmedExitAction action);

    void begin_new_game();

    NODISCARD persistence::OrdinarySlotContext ordinary_slot_context() const;

    void perform_pending_io();

    void load_pending_inheritance();

    void save_pending_completion();

    NODISCARD bool activate_pending_load();

    NODISCARD bool start_world(LegacyGameView error_return_view,
        std::unique_ptr<world::WorldSession> prepared = {});

    NODISCARD bool start_scene(
        std::int16_t scene_id,
        LegacyGameView error_return_view,
        std::optional<scene::SceneEntryOverride> entry_override = std::nullopt,
        std::unique_ptr<scene::SceneSession> prepared = {});

    NODISCARD bool start_battle(
        std::int16_t battle_id, bool grant_experience, std::int16_t merged_battle_id = -1);

    void begin_battle_transition_if_ready();

    void finish_battle_if_ready();

    void complete_battle_after_fade();

    void handle_scene_result(const scene::SceneStepResult& result);

    NODISCARD bool advance_scene_effect();

    void begin_scene_effect(
        SceneEffectKind kind,
        std::uint16_t wait_ticks = 1U,
        bool repeat_initial_fade_frame = false);

    void clear_scene_effect() noexcept;

    void update_menu_counts();

    void refresh_save_list(std::uint16_t page);

    void refresh_autosave_entry();

    NODISCARD bool autosave_deletable() const noexcept {
        return autosave_entry_.state == ui::SaveListEntryState::ready ||
            autosave_entry_.state == ui::SaveListEntryState::damaged;
    }

    NODISCARD bool should_focus_autosave_on_open() const noexcept {
        return last_save_was_autosave_ &&
            autosave_entry_.state == ui::SaveListEntryState::ready;
    }

    void remember_save_slot(std::uint16_t slot);

    void remember_autosave_used(bool used_autosave);

    NODISCARD std::uint16_t initial_save_slot_selection() const noexcept {
        return last_save_slot_.has_value() && *last_save_slot_ < ui::kSaveSlotCount
            ? *last_save_slot_
            : std::uint16_t{0U};
    }

    void refresh_completion_list(std::uint16_t page);

    NODISCARD bool render_title_view();

    NODISCARD bool render_status_page_overlay(
        std::span<const model::RoleState* const> roles,
        std::size_t cursor,
        std::uint8_t page,
        render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_character_status_view(render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_item_page_overlay(
        std::span<const std::int16_t> inventory_slots,
        std::size_t cursor,
        std::size_t scroll,
        std::size_t visible_rows,
        std::span<const std::uint8_t> tabs,
        std::size_t active_tab,
        std::u8string_view coordinate_text,
        render::RgbaFramebuffer& framebuffer,
        std::u8string_view tab_hint = {});

    NODISCARD bool render_item_list_view(render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_modern_ui_view(render::RgbaFramebuffer& framebuffer);

    void collect_status_floats();

    NODISCARD bool render_status_floats(render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_battle_item_list_view(render::RgbaFramebuffer& framebuffer);

    NODISCARD bool render_battle_character_status_view(render::RgbaFramebuffer& framebuffer);

    void set_view(LegacyGameView view, std::string_view reason);

    void show_error(std::string message, LegacyGameView return_view);

    void show_legacy_error(
        std::span<const std::uint8_t> message, LegacyGameView return_view);

    void handle_title_result(ui::TitleResult result);

    void handle_game_menu_result(ui::GameMenuResult result);

    void handle_death_menu_result(ui::DeathMenuResult result);

    void handle_menu_item_result(ui::GameMenuResult result);

    void handle_menu_item_confirmation(std::uint8_t translated_key);

    NODISCARD bool begin_world_menu_item_event(std::int16_t item_id);

    NODISCARD bool begin_world_leave_event(std::int16_t role_id);

    void handle_world_menu_event_result(const scene::SceneStepResult& result);

    std::filesystem::path data_root_path_;
    std::filesystem::path save_root_path_;
    resource::DataRoot data_root_;
    model::NewGamePlusConfiguration new_game_plus_configuration_;
    std::optional<persistence::AssetFingerprints> save_asset_fingerprints_;
    input::NameInputMethod default_name_input_method_{input::NameInputMethod::legacy};
    std::chrono::nanoseconds movement_step_duration_{};
    bool weather_presentation_enabled_{};
    motion::AuthoritativeMotion authoritative_motion_;
    NativeMotionDomain motion_domain_{NativeMotionDomain::none};
    std::uint64_t native_motion_sequence_{};
    std::optional<world::WorldMovePlan> world_motion_plan_;
    std::optional<scene::SceneMovePlan> scene_motion_plan_;
    bool scene_motion_scripted_{};
    bool scene_motion_camera_pan_{};
    std::uint8_t scene_endpoint_present_fast_forwards_{};
    bool scene_motion_endpoint_waiting_{};
    std::optional<world::WorldDirection> queued_motion_direction_;
    DeferredMotionCommand deferred_motion_command_{DeferredMotionCommand::none};
    bool motion_tick_completed_{};
    bool world_motion_endpoint_present_pending_{};
    ui::BasicUiRenderer basic_renderer_;
    ui::ModernUiRenderer modern_ui_renderer_;
    ui::LocationStatusRenderer location_status_renderer_;
    ui::SaveListRenderer save_list_renderer_;
    LegacyStartupResources startup_resources_;
    std::unique_ptr<world::WorldMapData> world_map_;
    random::LegacyRandom random_;
    model::RuntimeGameState game_state_;
    render::IndexedFramebuffer framebuffer_;
    ui::TitleMenuController title_menu_;
    std::unique_ptr<ui::TitleMenuRenderer> title_renderer_;
    ui::GameMenuController game_menu_;
    ui::SettingsMenuController settings_menu_;
    ui::SettingsMenuRenderer settings_menu_renderer_;
    ui::CheatMenuController cheat_menu_;
    ui::CheatMenuRenderer cheat_menu_renderer_;
    CheatBackupOptions cheat_backup_options_;
    model::BattleAssistConfig battle_assist_{};
    bool cheat_backup_done_this_open_{};
    ui::DeathMenuController death_menu_;
    std::array<ui::SaveListEntry, ui::kSaveListPageSize> save_list_entries_{};
    ui::SaveListEntry autosave_entry_{};
    std::unique_ptr<battle::BattleRenderer> game_menu_status_renderer_;
    std::optional<ui::NewGameNameEditor> name_editor_;
    std::unique_ptr<ui::NewGameAttributeController> attribute_controller_;
    std::unique_ptr<world::WorldSession> world_session_;
    std::unique_ptr<scene::SceneSession> scene_session_;
    std::unique_ptr<scene::SceneSession> world_menu_event_session_;

    struct StatusFloat {
        scene::SceneStatusChange change;
        std::chrono::steady_clock::time_point start;
    };
    struct WorldMinimapTeleportConfirm {
        std::size_t target_scene_index{};
        int entrance_x{};
        int entrance_y{};
        std::u8string target_name;
        bool warn_may_not_return{};
        std::uint8_t selection{1U};  // 0 = 傳送, 1 = 取消（預設）
    };
    struct PendingSceneTeleport {
        int entrance_x{};
        int entrance_y{};
    };
    std::vector<StatusFloat> status_floats_;
    std::shared_ptr<WorldMinimap> world_minimap_;
    std::shared_ptr<const std::vector<scene::BattleMergeRule>> battle_merge_rules_;
    bool world_minimap_open_{};
    std::optional<WorldMinimapTeleportConfirm> world_minimap_teleport_confirm_;
    std::optional<PendingSceneTeleport> pending_scene_teleport_;
    std::u8string world_minimap_notice_;
    std::chrono::steady_clock::time_point world_minimap_notice_until_{};
    std::vector<std::uint8_t> world_minimap_keys_{static_cast<std::uint8_t>('M'), 0x09U};
    // 方向键按住时小地图连续平移的方向与上次推进时刻。
    int world_minimap_pan_x_{};
    int world_minimap_pan_y_{};
    // 当前平移速度（可见高度／秒的比例，-1～1），向按键目标速度平滑逼近。
    double world_minimap_velocity_x_{};
    double world_minimap_velocity_y_{};
    std::chrono::steady_clock::time_point world_minimap_pan_time_{};
    int world_minimap_zoom_direction_{};
    double world_minimap_zoom_held_seconds_{};
    std::chrono::steady_clock::time_point world_minimap_zoom_time_{};
    int world_minimap_refresh_frames_{};
    std::unique_ptr<battle::BattleSession> battle_session_;
    battle::BattleRenderState retained_battle_render_state_{};
    std::int64_t legacy_battle_hp_cost_scale_{};
    std::int16_t legacy_battle_magic_slot_{};
    LegacyGameView view_{LegacyGameView::title};
    LegacyGameView menu_return_view_{LegacyGameView::world};
    LegacyGameView settings_return_view_{LegacyGameView::title};
    LegacyGameView cheat_return_view_{LegacyGameView::world};
    LegacyGameView exit_confirm_return_view_{LegacyGameView::title};
    LegacyGameView error_return_view_{LegacyGameView::title};
    ExitConfirmMode exit_confirm_mode_{ExitConfirmMode::exit_program};
    ConfirmedExitAction pending_failed_exit_action_{ConfirmedExitAction::exit_program};
    std::uint8_t exit_confirm_selection_{1U};
    bool exit_in_progress_{};
    PendingIo pending_io_{PendingIo::none};
    bool pending_io_wait_presented_{};
    std::uint16_t pending_slot_{};
    bool pending_load_autosave_{};
    LoadTransitionPhase load_transition_phase_{LoadTransitionPhase::none};
    TitleStartupPhase title_startup_phase_{TitleStartupPhase::none};
    BattleTransitionPhase battle_transition_phase_{BattleTransitionPhase::none};
    LegacyGameView load_return_view_{LegacyGameView::title};
    std::optional<model::RuntimeGameSnapshot> pending_loaded_snapshot_;
    bool pending_loaded_next_playthrough_{};
    std::optional<ui::TitleResult> pending_title_result_;
    bool pending_name_accept_{};
    bool pending_new_game_wait_present_{};
    bool pending_new_game_scene_start_{};
    bool name_text_input_requested_{};
    bool name_text_input_reopen_pending_{};
    bool name_text_input_awaiting_show_{};
    bool name_text_input_hide_pending_{};
    std::optional<std::int16_t> scene_request_;
    std::optional<std::int16_t> battle_request_;
    std::optional<std::uint16_t> pending_menu_item_slot_;
    std::optional<std::int16_t> pending_menu_item_id_;
    std::optional<std::int16_t> pending_menu_item_role_;
    std::optional<battle::BattleItemEffectResult> pending_menu_item_effect_;
    std::optional<ui::GameMenuResult> pending_menu_item_dispatch_;
    bool game_menu_items_presented_{};
    bool game_menu_item_stage_presented_{};
    std::vector<scene::SceneAudioCommand> scene_audio_commands_;
    SceneEffectKind scene_effect_kind_{SceneEffectKind::none};
    std::size_t scene_effect_frame_{};
    std::uint16_t scene_effect_wait_ticks_{1U};
    std::int16_t periodic_counter_{};
    std::int16_t physical_power_counter_{};
    std::int16_t scene_event_item_id_{};
    std::int16_t legacy_player_item_slot_{-1};
    bool scene_effect_presented_{};
    bool scene_effect_repeat_initial_frame_{};
    bool world_step_processed_{};
    bool pending_world_exit_{};
    std::optional<scene::SceneDirection> scene_direction_input_;
    std::optional<std::uint8_t> pending_scene_load_slot_;
    std::optional<std::int16_t> retained_scene_id_;
    std::optional<world::WorldDirection> scene_entry_world_direction_;
    std::optional<world::WorldMoveContinuation> world_move_continuation_;
    bool world_scene_transition_pending_{};
    bool world_scene_transition_presented_{};
    bool world_scene_return_pending_{};
    bool world_scene_return_presented_{};
    WorldMenuEventPhase world_menu_event_phase_{WorldMenuEventPhase::none};
    SceneLeaveEventPhase scene_leave_event_phase_{SceneLeaveEventPhase::none};
    std::optional<std::int16_t> world_menu_event_script_id_;
    std::optional<std::int16_t> scene_leave_event_script_id_;
    bool leave_protagonist_notice_pending_{};
    bool world_menu_item_event_active_{};
    bool opening_settings_from_scene_{};
    bool opening_cheat_from_scene_{};
    bool opening_exit_confirm_from_scene_{};
    bool scene_interact_requested_{};
    bool scene_ui_requested_{};
    bool scene_idle_skip_requested_{};
    bool scene_question_presented_{};
    bool scene_death_menu_active_{};
    bool scene_death_menu_presented_{};
    bool scene_shop_presented_{};
    text::YesNoPromptStyle yes_no_prompt_style_{text::YesNoPromptStyle::keyboard};
    scene::SceneInputReset scene_input_reset_request_{scene::SceneInputReset::none};
    bool clear_scene_exit_key_states_requested_{};
    bool clear_cheat_close_movement_states_requested_{};
    std::optional<std::uint16_t> last_save_slot_;
    bool last_save_was_autosave_{};
    bool autosave_in_progress_{};
    std::filesystem::path save_slot_configuration_path_;
    std::filesystem::path settings_configuration_path_;
    std::filesystem::path display_configuration_path_;
    std::optional<GameResolution> pending_display_resolution_;
    std::string save_slot_mod_key_;
    bool ending_complete_{};
    bool fade_music_on_exit_{};
    std::string build_version_label_;
    std::vector<std::uint8_t> visible_error_;
    std::string startup_error_;
};

}  // namespace openlegend::app
