#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

#include "openlegend/attributes.hpp"
#include "openlegend/compat/runtime_platform.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_keyboard.hpp"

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
        bool swap_ab = false);

    void set_swap_ab(bool swapped) noexcept { gamepad_yes_no_.set_swap_ab(swapped); }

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

    void apply_game_input();

    void after_advance(input::KeyRepeatController& key_repeat);

    void after_present();

    void synchronize_repeat_context(
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now) const noexcept;

    NODISCARD bool waits_for_menu_input() const noexcept;

private:
    void synchronize();

    void synchronize_name_text_input(SdlRuntimePlatform& platform);

    void sync_battle_confirmation();

    void sync_scene_input_reset();

    void dispatch_key_down(
        compat::HostKey key, bool repeat, std::uint32_t frame_tick);

    NODISCARD input::YesNoPromptMode current_prompt_mode() const noexcept;

    void sync_gamepad_prompt_state(
        std::chrono::steady_clock::time_point now) noexcept;

    void dispatch_gamepad_actions(
        const std::vector<input::GamepadKeyAction>& actions,
        input::KeyRepeatController& key_repeat,
        std::chrono::steady_clock::time_point now,
        std::uint32_t frame_tick);

    app::LegacyGameRuntime& game_;
    input::LegacyKeyboard keyboard_;
    input::GamepadYesNoController gamepad_yes_no_;
    bool using_gamepad_{};
    std::optional<std::uint32_t> last_movement_repeat_tick_;
    bool text_input_failure_reported_{};
};

}  // namespace openlegend::platform::sdl3
