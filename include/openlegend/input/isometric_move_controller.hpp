#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

#include "openlegend/attributes.hpp"
#include "openlegend/compat/runtime_platform.hpp"

namespace openlegend::input {

// Matches world::WorldDirection and scene::SceneDirection enumerator values 1-to-1.
enum class GridDirection : std::uint8_t {
    up = 0U,
    right = 1U,
    left = 2U,
    down = 3U,
};

NODISCARD constexpr compat::HostKey host_key_for_grid_direction(
    const GridDirection direction) noexcept {
    switch (direction) {
    case GridDirection::up: return compat::HostKey::up;
    case GridDirection::right: return compat::HostKey::right;
    case GridDirection::left: return compat::HostKey::left;
    case GridDirection::down: return compat::HostKey::down;
    }
    return compat::HostKey::unknown;
}

enum class ScreenSector : std::uint8_t {
    none,
    east,
    south_east,
    south,
    south_west,
    west,
    north_west,
    north,
    north_east,
};

enum class MoveProbeResult : std::uint8_t {
    walkable,
    blocked_wall,
    blocked_object,
};

enum class MoveAction : std::uint8_t {
    none,
    step,
    face_only,
};

struct MoveDecision {
    MoveAction action{MoveAction::none};
    GridDirection direction{GridDirection::up};
    bool slid{};

    friend bool operator==(const MoveDecision&, const MoveDecision&) = default;
};

enum class DpadMode : std::uint8_t {
    legacy_4way,
    isometric_8way,
};

struct MinimapPanState {
    bool left{};
    bool up{};
    bool down{};
    bool right{};

    friend bool operator==(const MinimapPanState&, const MinimapPanState&) = default;
};

class IsometricMoveController {
public:
    static constexpr float kEnterDeadzone = 0.25f;
    static constexpr float kExitDeadzone = 0.19f;
    static constexpr float kSectorHysteresisDegrees = 6.0f;
    static constexpr float kMenuHysteresisDegrees = 8.0f;
    static constexpr std::chrono::milliseconds kHysteresisSettleDuration{45};

    void set_wall_slide_enabled(bool enabled) noexcept {
        wall_slide_enabled_ = enabled;
    }

    NODISCARD bool wall_slide_enabled() const noexcept {
        return wall_slide_enabled_;
    }

    void set_dpad_mode(DpadMode mode) noexcept {
        dpad_mode_ = mode;
    }

    NODISCARD DpadMode dpad_mode() const noexcept {
        return dpad_mode_;
    }

    NODISCARD ScreenSector active_sector() const noexcept {
        return active_sector_;
    }

    NODISCARD std::uint8_t alternation_index() const noexcept {
        return alternation_index_;
    }

    NODISCARD bool last_step_slid() const noexcept {
        return last_step_slid_;
    }

    NODISCARD static float stick_angle_degrees(float x, float y) noexcept;

    NODISCARD static ScreenSector raw_sector_for_stick(float x, float y) noexcept;

    NODISCARD std::optional<GridDirection> active_menu_direction() const noexcept {
        return active_menu_direction_;
    }

    ScreenSector update_stick(float x, float y) noexcept;

    ScreenSector update_stick(
        float x, float y, std::chrono::steady_clock::time_point now) noexcept;

    void observe_stick_during_motion(
        float x, float y, std::chrono::steady_clock::time_point now) noexcept;

    ScreenSector update_dpad_8way(
        bool left, bool right, bool up, bool down) noexcept;

    std::optional<GridDirection> update_menu_stick(float x, float y) noexcept;

    NODISCARD MinimapPanState minimap_pan(float x, float y) const noexcept;

    template <typename ProbeFn>
    NODISCARD MoveDecision resolve_step(ProbeFn&& probe) noexcept {
        if (active_sector_ == ScreenSector::none) {
            return {};
        }
        if (const auto single = diagonal_direction(active_sector_);
            single.has_value()) {
            const auto result = std::forward<ProbeFn>(probe)(*single);
            last_step_slid_ = false;
            return result == MoveProbeResult::walkable
                ? MoveDecision{MoveAction::step, *single, false}
                : MoveDecision{MoveAction::face_only, *single, false};
        }
        const auto pair = cardinal_pair(active_sector_);
        const auto primary = alternation_index_ == 0U ? pair[0] : pair[1];
        const auto secondary = alternation_index_ == 0U ? pair[1] : pair[0];
        const auto primary_probe = probe(primary);
        if (primary_probe == MoveProbeResult::walkable) {
            alternation_index_ ^= 1U;
            last_step_slid_ = false;
            return MoveDecision{MoveAction::step, primary, false};
        }
        if (primary_probe == MoveProbeResult::blocked_object ||
            !wall_slide_enabled_) {
            last_step_slid_ = false;
            return MoveDecision{MoveAction::face_only, primary, false};
        }
        const auto secondary_probe = probe(secondary);
        if (secondary_probe == MoveProbeResult::walkable) {
            // Keep alternation_index_ unchanged so primary is retried once past the wall.
            last_step_slid_ = true;
            return MoveDecision{MoveAction::step, secondary, true};
        }
        if (secondary_probe == MoveProbeResult::blocked_object) {
            last_step_slid_ = false;
            return MoveDecision{MoveAction::face_only, secondary, false};
        }
        last_step_slid_ = false;
        return MoveDecision{MoveAction::face_only, primary, false};
    }

    void reset() noexcept;

private:
    NODISCARD static std::optional<GridDirection> diagonal_direction(
        ScreenSector sector) noexcept;

    NODISCARD static std::array<GridDirection, 2> cardinal_pair(
        ScreenSector sector) noexcept;

    void set_active_sector(
        ScreenSector sector,
        std::optional<float> stick_degrees = std::nullopt) noexcept;

    ScreenSector update_stick_impl(
        float x,
        float y,
        std::optional<std::chrono::steady_clock::time_point> now) noexcept;

    bool wall_slide_enabled_{true};
    DpadMode dpad_mode_{DpadMode::legacy_4way};
    ScreenSector active_sector_{ScreenSector::none};
    ScreenSector pending_sector_{ScreenSector::none};
    std::chrono::steady_clock::time_point pending_since_{};
    bool has_pending_since_{};
    std::optional<GridDirection> active_menu_direction_;
    std::uint8_t alternation_index_{};
    bool last_step_slid_{};
};

}  // namespace openlegend::input
