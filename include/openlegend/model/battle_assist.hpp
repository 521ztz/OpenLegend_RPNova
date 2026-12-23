#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "openlegend/attributes.hpp"
#include "openlegend/model/role_state.hpp"

namespace openlegend::model {

inline constexpr std::array<std::int64_t, 4U> kBattleAssistExpMultipliers{{1, 2, 5, 10}};
inline constexpr std::int64_t kBattleAssistLockedPhysicalPower = 100;

struct BattleAssistConfig {
    bool invincible{false};
    bool lock_mp{false};
    bool lock_physical_power{false};
    bool one_hit_kill{false};
    std::int64_t exp_multiplier{1};

    NODISCARD static constexpr bool is_valid_exp_multiplier(
        const std::int64_t value) noexcept {
        return value == 1 || value == 2 || value == 5 || value == 10;
    }

    NODISCARD constexpr std::int64_t normalized_exp_multiplier() const noexcept {
        return is_valid_exp_multiplier(exp_multiplier) ? exp_multiplier : 1;
    }

    NODISCARD constexpr BattleAssistConfig normalized() const noexcept {
        BattleAssistConfig copy = *this;
        copy.exp_multiplier = normalized_exp_multiplier();
        return copy;
    }

    NODISCARD constexpr bool any_stat_lock_enabled() const noexcept {
        return invincible || lock_mp || lock_physical_power;
    }

    NODISCARD constexpr bool any_enabled() const noexcept {
        return any_stat_lock_enabled() || one_hit_kill || normalized_exp_multiplier() > 1;
    }

    NODISCARD static constexpr std::int64_t step_exp_multiplier(
        const std::int64_t current,
        const int delta) noexcept {
        const auto norm = is_valid_exp_multiplier(current) ? current : 1;
        std::size_t index = 0U;
        for (std::size_t i = 0U; i < kBattleAssistExpMultipliers.size(); ++i) {
            if (kBattleAssistExpMultipliers[i] == norm) {
                index = i;
                break;
            }
        }
        if (delta > 0 && index + 1U < kBattleAssistExpMultipliers.size()) {
            return kBattleAssistExpMultipliers[index + 1U];
        }
        if (delta < 0 && index > 0U) {
            return kBattleAssistExpMultipliers[index - 1U];
        }
        return kBattleAssistExpMultipliers[index];
    }

    NODISCARD static constexpr std::int64_t cycle_exp_multiplier(
        const std::int64_t current) noexcept {
        const auto norm = is_valid_exp_multiplier(current) ? current : 1;
        for (std::size_t i = 0U; i < kBattleAssistExpMultipliers.size(); ++i) {
            if (kBattleAssistExpMultipliers[i] == norm) {
                return kBattleAssistExpMultipliers[(i + 1U) % kBattleAssistExpMultipliers.size()];
            }
        }
        return 1;
    }

    NODISCARD constexpr bool operator==(const BattleAssistConfig&) const = default;
};

// Shared helper enforcing only the enabled lock stats independently.
NODISCARD inline bool enforce_battle_assist_locks(
    RoleState& role,
    const BattleAssistConfig& config) noexcept {
    bool changed = false;
    if (config.invincible) {
        const auto full_hp = std::max<std::int64_t>(role.maximum_hp, 0);
        if (role.hp != full_hp) {
            role.hp = full_hp;
            changed = true;
        }
        if (role.hurt != 0) {
            role.hurt = 0;
            changed = true;
        }
        if (role.poison != 0) {
            role.poison = 0;
            changed = true;
        }
    }
    if (config.lock_mp) {
        const auto full_mp = std::max<std::int64_t>(role.maximum_mp, 0);
        if (role.mp != full_mp) {
            role.mp = full_mp;
            changed = true;
        }
    }
    if (config.lock_physical_power) {
        if (role.physical_power != kBattleAssistLockedPhysicalPower) {
            role.physical_power = kBattleAssistLockedPhysicalPower;
            changed = true;
        }
    }
    return changed;
}

}  // namespace openlegend::model
