#include "openlegend/input/isometric_move_controller.hpp"

#include <cmath>
#include <limits>
#include <numbers>

namespace openlegend::input {
namespace {

struct SectorCenter {
    ScreenSector sector;
    float degrees;
};

constexpr std::array<SectorCenter, 8U> kSectorCenters{{
    {ScreenSector::east, 0.0f},
    {ScreenSector::south_east, 45.0f},
    {ScreenSector::south, 90.0f},
    {ScreenSector::south_west, 135.0f},
    {ScreenSector::west, 180.0f},
    {ScreenSector::north_west, -135.0f},
    {ScreenSector::north, -90.0f},
    {ScreenSector::north_east, -45.0f},
}};

struct MenuDirectionCenter {
    GridDirection direction;
    float degrees;
};

constexpr std::array<MenuDirectionCenter, 4U> kMenuCenters{{
    {GridDirection::right, 0.0f},
    {GridDirection::down, 90.0f},
    {GridDirection::left, 180.0f},
    {GridDirection::up, -90.0f},
}};

NODISCARD float angle_diff_abs(const float a, const float b) noexcept {
    float diff = std::fmod(a - b + 540.0f, 360.0f) - 180.0f;
    if (diff < -180.0f) {
        diff += 360.0f;
    }
    return std::fabs(diff);
}

NODISCARD float sector_center_degrees(const ScreenSector sector) noexcept {
    for (const auto& entry : kSectorCenters) {
        if (entry.sector == sector) {
            return entry.degrees;
        }
    }
    return 0.0f;
}

NODISCARD float menu_center_degrees(const GridDirection direction) noexcept {
    for (const auto& entry : kMenuCenters) {
        if (entry.direction == direction) {
            return entry.degrees;
        }
    }
    return 0.0f;
}

NODISCARD ScreenSector nearest_sector(const float degrees) noexcept {
    ScreenSector best = ScreenSector::east;
    float best_diff = std::numeric_limits<float>::max();
    for (const auto& entry : kSectorCenters) {
        const float diff = angle_diff_abs(degrees, entry.degrees);
        if (diff < best_diff) {
            best_diff = diff;
            best = entry.sector;
        }
    }
    return best;
}

NODISCARD GridDirection nearest_menu_direction(const float degrees) noexcept {
    GridDirection best = GridDirection::right;
    float best_diff = std::numeric_limits<float>::max();
    for (const auto& entry : kMenuCenters) {
        const float diff = angle_diff_abs(degrees, entry.degrees);
        if (diff < best_diff) {
            best_diff = diff;
            best = entry.direction;
        }
    }
    return best;
}

NODISCARD float angle_degrees(const float x, const float y) noexcept {
    return std::atan2(y, x) * (180.0f / std::numbers::pi_v<float>);
}

}  // namespace

std::optional<GridDirection> IsometricMoveController::diagonal_direction(
    const ScreenSector sector) noexcept {
    switch (sector) {
    case ScreenSector::north_east: return GridDirection::up;
    case ScreenSector::south_east: return GridDirection::right;
    case ScreenSector::south_west: return GridDirection::down;
    case ScreenSector::north_west: return GridDirection::left;
    default: return std::nullopt;
    }
}

std::array<GridDirection, 2> IsometricMoveController::cardinal_pair(
    const ScreenSector sector) noexcept {
    switch (sector) {
    case ScreenSector::north: return {GridDirection::up, GridDirection::left};
    case ScreenSector::east: return {GridDirection::up, GridDirection::right};
    case ScreenSector::south: return {GridDirection::right, GridDirection::down};
    case ScreenSector::west: return {GridDirection::down, GridDirection::left};
    default: return {GridDirection::up, GridDirection::right};
    }
}

NODISCARD float diagonal_center_degrees(const GridDirection direction) noexcept {
    switch (direction) {
    case GridDirection::up: return -45.0f;
    case GridDirection::right: return 45.0f;
    case GridDirection::down: return 135.0f;
    case GridDirection::left: return -135.0f;
    }
    return 0.0f;
}

void IsometricMoveController::set_active_sector(
    const ScreenSector sector,
    const std::optional<float> stick_degrees) noexcept {
    if (active_sector_ != sector) {
        active_sector_ = sector;
        pending_sector_ = ScreenSector::none;
        has_pending_since_ = false;
        alternation_index_ = 0U;
        last_step_slid_ = false;
        if (stick_degrees.has_value() && sector != ScreenSector::none &&
            !diagonal_direction(sector).has_value()) {
            const auto pair = cardinal_pair(sector);
            const float diff0 = angle_diff_abs(
                *stick_degrees, diagonal_center_degrees(pair[0]));
            const float diff1 = angle_diff_abs(
                *stick_degrees, diagonal_center_degrees(pair[1]));
            if (diff1 < diff0) {
                alternation_index_ = 1U;
            }
        }
    }
}

float IsometricMoveController::stick_angle_degrees(
    const float x, const float y) noexcept {
    return angle_degrees(x, y);
}

ScreenSector IsometricMoveController::raw_sector_for_stick(
    const float x, const float y) noexcept {
    if (std::hypot(x, y) < kExitDeadzone) {
        return ScreenSector::none;
    }
    return nearest_sector(angle_degrees(x, y));
}

ScreenSector IsometricMoveController::update_stick_impl(
    const float x,
    const float y,
    const std::optional<std::chrono::steady_clock::time_point> now) noexcept {
    const float radius = std::hypot(x, y);
    if (active_sector_ == ScreenSector::none) {
        if (radius < kEnterDeadzone) {
            return ScreenSector::none;
        }
    } else if (radius < kExitDeadzone) {
        set_active_sector(ScreenSector::none);
        return ScreenSector::none;
    }

    const float degrees = angle_degrees(x, y);
    const ScreenSector raw = nearest_sector(degrees);
    if (active_sector_ == ScreenSector::none) {
        set_active_sector(raw, degrees);
        return active_sector_;
    }
    if (raw == active_sector_) {
        pending_sector_ = ScreenSector::none;
        has_pending_since_ = false;
        return active_sector_;
    }
    if (angle_diff_abs(degrees, sector_center_degrees(active_sector_)) >
        22.5f + kSectorHysteresisDegrees) {
        set_active_sector(raw, degrees);
        return active_sector_;
    }
    if (now.has_value()) {
        if (pending_sector_ != raw || !has_pending_since_) {
            pending_sector_ = raw;
            pending_since_ = *now;
            has_pending_since_ = true;
        } else if (*now - pending_since_ >= kHysteresisSettleDuration) {
            set_active_sector(raw, degrees);
        }
    }
    return active_sector_;
}

ScreenSector IsometricMoveController::update_stick(
    const float x, const float y) noexcept {
    return update_stick_impl(x, y, std::nullopt);
}

ScreenSector IsometricMoveController::update_stick(
    const float x,
    const float y,
    const std::chrono::steady_clock::time_point now) noexcept {
    return update_stick_impl(x, y, now);
}

void IsometricMoveController::observe_stick_during_motion(
    const float x,
    const float y,
    const std::chrono::steady_clock::time_point now) noexcept {
    if (std::hypot(x, y) < kExitDeadzone) {
        set_active_sector(ScreenSector::none);
        return;
    }
    if (active_sector_ == ScreenSector::none) {
        return;
    }
    const ScreenSector raw = nearest_sector(angle_degrees(x, y));
    if (raw == active_sector_) {
        pending_sector_ = ScreenSector::none;
        has_pending_since_ = false;
    } else if (pending_sector_ != raw || !has_pending_since_) {
        pending_sector_ = raw;
        pending_since_ = now;
        has_pending_since_ = true;
    }
}

ScreenSector IsometricMoveController::update_dpad_8way(
    const bool left,
    const bool right,
    const bool up,
    const bool down) noexcept {
    const int dx = (right ? 1 : 0) - (left ? 1 : 0);
    const int dy = (down ? 1 : 0) - (up ? 1 : 0);
    if (dx == 0 && dy == 0) {
        set_active_sector(ScreenSector::none);
        return ScreenSector::none;
    }
    ScreenSector sector = ScreenSector::none;
    if (dx > 0 && dy == 0) {
        sector = ScreenSector::east;
    } else if (dx > 0 && dy > 0) {
        sector = ScreenSector::south_east;
    } else if (dx == 0 && dy > 0) {
        sector = ScreenSector::south;
    } else if (dx < 0 && dy > 0) {
        sector = ScreenSector::south_west;
    } else if (dx < 0 && dy == 0) {
        sector = ScreenSector::west;
    } else if (dx < 0 && dy < 0) {
        sector = ScreenSector::north_west;
    } else if (dx == 0 && dy < 0) {
        sector = ScreenSector::north;
    } else {
        sector = ScreenSector::north_east;
    }
    set_active_sector(sector);
    return active_sector_;
}

std::optional<GridDirection> IsometricMoveController::update_menu_stick(
    const float x, const float y) noexcept {
    const float radius = std::hypot(x, y);
    if (!active_menu_direction_.has_value()) {
        if (radius < kEnterDeadzone) {
            return std::nullopt;
        }
    } else if (radius < kExitDeadzone) {
        active_menu_direction_.reset();
        return std::nullopt;
    }

    const float degrees = angle_degrees(x, y);
    if (active_menu_direction_.has_value() &&
        angle_diff_abs(degrees, menu_center_degrees(*active_menu_direction_)) <=
            45.0f + kMenuHysteresisDegrees) {
        return active_menu_direction_;
    }

    active_menu_direction_ = nearest_menu_direction(degrees);
    return active_menu_direction_;
}

MinimapPanState IsometricMoveController::minimap_pan(
    const float x, const float y) const noexcept {
    if (std::hypot(x, y) < kEnterDeadzone) {
        return {};
    }
    switch (nearest_sector(angle_degrees(x, y))) {
    case ScreenSector::east: return {false, false, false, true};
    case ScreenSector::south_east: return {false, false, true, true};
    case ScreenSector::south: return {false, false, true, false};
    case ScreenSector::south_west: return {true, false, true, false};
    case ScreenSector::west: return {true, false, false, false};
    case ScreenSector::north_west: return {true, true, false, false};
    case ScreenSector::north: return {false, true, false, false};
    case ScreenSector::north_east: return {false, true, false, true};
    case ScreenSector::none: return {};
    }
    return {};
}

void IsometricMoveController::reset() noexcept {
    active_sector_ = ScreenSector::none;
    pending_sector_ = ScreenSector::none;
    has_pending_since_ = false;
    active_menu_direction_.reset();
    alternation_index_ = 0U;
    last_step_slid_ = false;
}

}  // namespace openlegend::input
