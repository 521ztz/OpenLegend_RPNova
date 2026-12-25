#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "name_text_input_sync.hpp"
#include "openlegend/attributes.hpp"
#include "openlegend/compat/runtime_platform.hpp"

namespace openlegend::platform::sdl3 {

enum class NativeLayerSlot : std::uint8_t {
    map_underlay,
    actor,
    map_overlay,
    screen_effect,
    count,
};

struct NativeRgbaLayer {
    NativeLayerSlot slot{NativeLayerSlot::map_underlay};
    compat::RgbaFrameView frame;
    std::int64_t logical_x{};
    std::int64_t logical_y{};
    bool refresh_texture{true};
};

class SdlRuntimePlatform final : public compat::RuntimePlatform {
public:
    SdlRuntimePlatform(
        int window_width,
        int window_height,
        bool maximized,
        int game_width,
        int game_height);

    ~SdlRuntimePlatform() override;

    SdlRuntimePlatform(const SdlRuntimePlatform&) = delete;

    SdlRuntimePlatform& operator=(const SdlRuntimePlatform&) = delete;

    NODISCARD bool valid() const noexcept;

    // 设置窗口标题（UTF-8）。
    void set_window_title(const std::string& title);

    NODISCARD bool query_window_state(
        int& normal_width, int& normal_height, bool& maximized) const noexcept;

    NODISCARD int presentation_scale() const noexcept;

    NODISCARD int game_width() const noexcept { return game_width_; }

    NODISCARD int game_height() const noexcept { return game_height_; }

    NODISCARD bool set_game_resolution(int game_width, int game_height) noexcept;

    NODISCARD bool set_vsync_enabled(bool enabled) noexcept;

    NODISCARD bool vsync_enabled() const noexcept { return vsync_enabled_; }

    NODISCARD bool suspended() const noexcept {
        return suspended_.load(std::memory_order_acquire);
    }

    void set_will_enter_background_callback(std::function<void()> callback);

    NODISCARD bool has_gamepad() const noexcept {
        return !gamepads_.empty();
    }

    NODISCARD bool is_gamepad_button_down(
        compat::GamepadButton button) const noexcept;

    NODISCARD std::pair<std::int16_t, std::int16_t> left_stick_raw() const noexcept;

    NODISCARD std::int16_t left_trigger_raw() const noexcept;

    NODISCARD bool is_raw_l2_button_down() const noexcept;

    NODISCARD bool poll_event(compat::HostEvent& event) override;

    NODISCARD bool is_ime_composing() const noexcept;

    NODISCARD ImeCompositionKind query_ime_composition_kind() const noexcept;

    void sync_name_text_input_committed_text(
        std::u8string_view utf8_text,
        bool finish_latin_composing = false) const noexcept;

    NODISCARD bool synchronize_name_text_input(
        bool enabled,
        std::size_t cursor_bytes,
        bool force_reopen = false,
        bool force_hide = false) noexcept;

    void wait_for_event_or_timeout(std::chrono::nanoseconds timeout) noexcept;

    NODISCARD bool present(
        compat::RgbaFrameView frame,
        compat::RgbaFrameView modern_ui) override;

    NODISCARD bool present(
        compat::RgbaFrameView frame,
        compat::RgbaFrameView modern_ui,
        bool refresh_textures,
        std::uint8_t fade_alpha);

    NODISCARD bool present_native_layers(
        std::span<const NativeRgbaLayer> layers,
        compat::RgbaFrameView modern_ui,
        bool refresh_modern_ui,
        std::uint8_t fade_alpha);

    void delay(std::chrono::milliseconds duration) override;

private:
    NODISCARD bool ensure_frame_texture(int width, int height) noexcept;

    struct NativeLayerTexture {
        SDL_Texture* texture{};
        int width{};
        int height{};
        bool initialized{};
    };

    NODISCARD bool ensure_modern_ui_texture(int width, int height) noexcept;

    NODISCARD bool ensure_native_layer_texture(
        NativeLayerSlot slot, int width, int height) noexcept;

    void open_connected_gamepads() noexcept;

    void add_gamepad(SDL_JoystickID id) noexcept;

    void remove_gamepad(SDL_JoystickID id) noexcept;

    void reset_textures_if_dirty() noexcept;

    static bool SDLCALL lifecycle_event_watch(
        void* userdata, SDL_Event* event) noexcept;

    SDL_Window* window_{};
    SDL_Renderer* renderer_{};
    SDL_Texture* texture_{};
    SDL_Texture* modern_ui_texture_{};
    std::array<
        NativeLayerTexture,
        static_cast<std::size_t>(NativeLayerSlot::count)> native_layer_textures_{};
    std::vector<SDL_Gamepad*> gamepads_;
    std::mutex lifecycle_callback_mutex_;
    std::function<void()> will_enter_background_callback_;
    std::atomic<bool> suspended_{};
    std::atomic<bool> textures_dirty_{};
    std::atomic<bool> device_reset_pending_{};
    int texture_width_{};
    int texture_height_{};
    int modern_ui_texture_width_{};
    int modern_ui_texture_height_{};
    int game_width_{};
    int game_height_{};
    bool textures_initialized_{};
    bool modern_ui_texture_initialized_{};
    bool vsync_enabled_{};
};

}  // namespace openlegend::platform::sdl3
