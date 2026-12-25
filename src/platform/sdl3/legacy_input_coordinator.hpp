#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/isometric_move_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/input/speed_boost_controller.hpp"

namespace openlegend::app {
class LegacyGameRuntime;
}

namespace openlegend::platform::sdl3 {

class SdlRuntimePlatform;

class LegacyInputCoordinator {
public:
    explicit LegacyInputCoordinator(
        app::LegacyGameRuntime& game,
        bool using_gamepad = false,
        bool swap_ab = false,
        bool wall_slide_enabled = true,
        input::DpadMode dpad_mode = input::DpadMode::legacy_4way);

    void set_swap_ab(bool swapped) noexcept { gamepad_yes_no_.set_swap_ab(swapped); }

    void set_wall_slide_enabled(bool enabled) noexcept {
        isometric_move_.set_wall_slide_enabled(enabled);
    }

    void set_dpad_mode(input::DpadMode mode) noexcept {
        isometric_move_.set_dpad_mode(mode);
    }

    void set_stick_diagnostics_enabled(bool enabled) noexcept {
        stick_diagnostics_enabled_ = enabled;
    }

    NODISCARD std::optional<std::chrono::nanoseconds> time_until_gamepad_hold(
        std::chrono::steady_clock::time_point now) const noexcept {
        return gamepad_yes_no_.time_until_hold_complete(now);
    }

    void process_host_events(
        SdlRuntimePlatform& platform,
        input::KeyRepeatController& key_repeat,
        std::uint32_t frame_tick,
        bool& running);

    void dispatch_repeats(
        input::KeyRepeatController& key_repeat, std::uint32_t frame_tick);

    void apply_game_input(
        const SdlRuntimePlatform& platform,
        const input::KeyRepeatController& key_repeat);

    void after_advance(input::KeyRepeatController& key_repeat);

    void after_present();

    void synchronize_repeat_context(
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now) const noexcept;

    NODISCARD bool waits_for_menu_input() const noexcept;

    void clear_speed_boost() noexcept { speed_boost_.clear(); }

    void resync_speed_boost(const SdlRuntimePlatform& platform) noexcept;

    void sync_speed_boost(const SdlRuntimePlatform& platform) noexcept;

    NODISCARD std::uint32_t effective_speed_multiplier() const noexcept;

    NODISCARD std::string_view speed_boost_source_name() const noexcept {
        return speed_boost_.active_source_name();
    }

private:
    void synchronize();

    void synchronize_name_text_input(SdlRuntimePlatform& platform);

    void sync_battle_confirmation();

    void sync_scene_input_reset();

    void dispatch_key_down(
        compat::HostKey key, bool repeat, std::uint32_t frame_tick);

    NODISCARD input::YesNoPromptMode current_prompt_mode() const noexcept;

    void sync_gamepad_settings() noexcept;

    void consume_cheat_close_movement_reset(
        std::chrono::steady_clock::time_point now,
        input::KeyRepeatController* key_repeat = nullptr) noexcept;

    NODISCARD bool movement_neutral() const noexcept;

    void sync_gamepad_prompt_state(
        std::chrono::steady_clock::time_point now,
        input::KeyRepeatController* key_repeat = nullptr) noexcept;

    void update_dpad_held(compat::GamepadButton button, bool pressed) noexcept;

    NODISCARD bool any_dpad_held() const noexcept {
        return dpad_left_ || dpad_right_ || dpad_up_ || dpad_down_;
    }

    void release_stick_menu_key(
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now) noexcept;

    void sync_stick_input(
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now,
        std::uint32_t frame_tick);

    void refresh_walking_sector() noexcept;

    void dispatch_gamepad_actions(
        const std::vector<input::GamepadKeyAction>& actions,
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now,
        std::uint32_t frame_tick);

    void dispatch_gamepad_special_actions(
        const std::vector<input::GamepadSpecialAction>& actions,
        const SdlRuntimePlatform* platform = nullptr);

    void log_stick_step_diagnostics(
        std::chrono::steady_clock::time_point now,
        std::uint8_t alt_before,
        bool slid,
        std::optional<input::GridDirection> queued_before,
        std::optional<input::GridDirection> dispatched_dir,
        std::pair<int, int> start_pos,
        std::pair<int, int> end_pos,
        const input::KeyRepeatController* key_repeat) const;

    app::LegacyGameRuntime& game_;
    input::LegacyKeyboard keyboard_;
    input::GamepadYesNoController gamepad_yes_no_;
    input::IsometricMoveController isometric_move_;
    input::SpeedBoostController speed_boost_;
    bool using_gamepad_{};
    bool stick_diagnostics_enabled_{false};
    std::int16_t raw_left_stick_x_{};
    std::int16_t raw_left_stick_y_{};
    float left_stick_x_{};
    float left_stick_y_{};
    compat::HostKey active_stick_menu_key_{compat::HostKey::unknown};
    bool dpad_left_{};
    bool dpad_right_{};
    bool dpad_up_{};
    bool dpad_down_{};
    bool dpad_8way_active_{};
    bool exit_confirm_was_open_{};
    bool exit_confirm_stick_require_neutral_{};
    bool require_movement_release_{};
    bool pending_system_back_battle_escape_{};
    std::optional<std::uint32_t> last_movement_repeat_tick_;
    bool text_input_failure_reported_{};
};

}  // namespace openlegend::platform::sdl3
