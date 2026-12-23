#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "openlegend/attributes.hpp"
#include "openlegend/model/role_state.hpp"

namespace openlegend::model {

inline constexpr std::int16_t kCheatSilverItemId = 174;
inline constexpr std::int64_t kCheatSilverMin = 0;
inline constexpr std::int64_t kCheatSilverMax = 30'000;
inline constexpr std::int64_t kCheatItemMin = 0;
inline constexpr std::int64_t kCheatItemMax = 999;
inline constexpr std::int16_t kCheatFirstHeavenlyBookItemId = 144;
inline constexpr std::int16_t kCheatLastHeavenlyBookItemId = 157;
inline constexpr std::int64_t kCheatPhysicalPowerMin = 0;
inline constexpr std::int64_t kCheatPhysicalPowerMax = 100;
inline constexpr std::int64_t kCheatMpTypeMin = 0;
inline constexpr std::int64_t kCheatMpTypeMax = 2;
inline constexpr std::int64_t kCheatAttackTwiceMin = 0;
inline constexpr std::int64_t kCheatAttackTwiceMax = 1;
inline constexpr std::int64_t kCheatMagicLevelMin = 1;
inline constexpr std::int64_t kCheatMagicLevelLegacyMax = 10;
inline constexpr std::int64_t kCheatMagicLevelNewGamePlusMax = 100;
inline constexpr std::int64_t kCheatMagicUpgradeAllLevel = 10;
inline constexpr std::int64_t kCheatMagicProficiencyPerLevel = 100;
inline constexpr std::int16_t kCheatMagicTypeMin = 0;
inline constexpr std::int16_t kCheatMagicTypeMax = 4;
inline constexpr std::size_t kCheatBattleEffectCount = 53U;
inline constexpr std::int64_t kCheatLegacyItemExperienceMax = 65'535;
inline constexpr std::size_t kCheatBackupRetentionCount = 10U;

NODISCARD constexpr std::int64_t cheat_magic_level_max(const bool new_game_plus) noexcept {
    return new_game_plus ? kCheatMagicLevelNewGamePlusMax : kCheatMagicLevelLegacyMax;
}

NODISCARD constexpr std::int64_t cheat_magic_level_from_proficiency(
    const std::int64_t proficiency) noexcept {
    return proficiency < 0 ? kCheatMagicLevelMin
                           : (proficiency / kCheatMagicProficiencyPerLevel + 1);
}

NODISCARD constexpr std::int64_t cheat_magic_proficiency_for_level(
    const std::int64_t level) noexcept {
    return level <= kCheatMagicLevelMin
        ? 0
        : (level - 1) * kCheatMagicProficiencyPerLevel;
}

// Matches text::game_strings::kItemCategoryLabels indices 0..7.
enum class CheatItemCategory : std::uint8_t {
    all = 0,
    medicine = 1,
    weapon = 2,
    armor = 3,
    manual = 4,
    hidden_weapon = 5,
    other = 6,
    heavenly_book = 7,
    count = 8,
};

inline constexpr std::size_t kCheatItemCategoryCount =
    static_cast<std::size_t>(CheatItemCategory::count);

NODISCARD constexpr CheatItemCategory classify_cheat_item(
    const std::int16_t item_id,
    const std::int16_t item_type,
    const std::int16_t equipment_type) noexcept {
    if (item_id >= kCheatFirstHeavenlyBookItemId &&
        item_id <= kCheatLastHeavenlyBookItemId) {
        return CheatItemCategory::heavenly_book;
    }
    if (item_type == 3) {
        return CheatItemCategory::medicine;
    }
    if (item_type == 1) {
        return equipment_type == 1 ? CheatItemCategory::armor
                                   : CheatItemCategory::weapon;
    }
    if (item_type == 2) {
        return CheatItemCategory::manual;
    }
    if (item_type == 4) {
        return CheatItemCategory::hidden_weapon;
    }
    return CheatItemCategory::other;
}

NODISCARD constexpr bool cheat_item_requires_story_warning(
    const CheatItemCategory category) noexcept {
    return category == CheatItemCategory::other ||
        category == CheatItemCategory::heavenly_book;
}

enum class CheatAttribute : std::uint8_t {
    level = 0,
    experience,
    hp,
    maximum_hp,
    mp,
    maximum_mp,
    mp_type,
    attack,
    defence,
    speed,
    fist,
    sword,
    knife,
    unusual,
    hidden_weapon,
    medicine,
    use_poison,
    detoxification,
    anti_poison,
    iq,
    morality,
    fame,
    attack_twice,
    count,
};

inline constexpr std::size_t kCheatAttributeCount =
    static_cast<std::size_t>(CheatAttribute::count);

inline constexpr std::array<CheatAttribute, kCheatAttributeCount> kCheatAttributes{{
    CheatAttribute::level,
    CheatAttribute::experience,
    CheatAttribute::hp,
    CheatAttribute::maximum_hp,
    CheatAttribute::mp,
    CheatAttribute::maximum_mp,
    CheatAttribute::mp_type,
    CheatAttribute::attack,
    CheatAttribute::defence,
    CheatAttribute::speed,
    CheatAttribute::fist,
    CheatAttribute::sword,
    CheatAttribute::knife,
    CheatAttribute::unusual,
    CheatAttribute::hidden_weapon,
    CheatAttribute::medicine,
    CheatAttribute::use_poison,
    CheatAttribute::detoxification,
    CheatAttribute::anti_poison,
    CheatAttribute::iq,
    CheatAttribute::morality,
    CheatAttribute::fame,
    CheatAttribute::attack_twice,
}};

struct CheatValueBounds {
    std::int64_t minimum{};
    std::int64_t maximum{};

    NODISCARD constexpr bool contains(const std::int64_t value) const noexcept {
        return value >= minimum && value <= maximum;
    }

    NODISCARD constexpr std::int64_t span() const noexcept {
        return maximum >= minimum ? (maximum - minimum) : 0;
    }

    NODISCARD constexpr bool operator==(const CheatValueBounds&) const = default;
};

// Centralized Phase 4A bounds (single source of truth shared by UI and service).
// See docs/開發記錄.md for the upstream rule, save domain, and safety margin rationale.
NODISCARD constexpr CheatValueBounds cheat_attribute_bounds(
    const CheatAttribute attribute,
    const bool new_game_plus,
    const std::int64_t role_maximum_hp,
    const std::int64_t role_maximum_mp) noexcept {
    switch (attribute) {
    case CheatAttribute::level:
        // Legacy Z.DAT exp table covers levels 1..30; NG+ allows higher levels.
        return {1, new_game_plus ? 99 : 30};
    case CheatAttribute::experience:
        // Legacy RoleRecord experience is uint16_t (0..65535; battle_setup clamps at 65535).
        return {0, new_game_plus ? 9'999'999 : 65'535};
    case CheatAttribute::maximum_hp:
        // Legacy Z.DAT 0x250F6 caps item-boosted max HP at 999.
        return {1, new_game_plus ? 9'999 : 999};
    case CheatAttribute::hp:
        return {0, std::max<std::int64_t>(0, role_maximum_hp)};
    case CheatAttribute::maximum_mp:
        // Legacy Z.DAT 0x253BE caps item-boosted max MP at 999.
        return {0, new_game_plus ? 9'999 : 999};
    case CheatAttribute::mp:
        return {0, std::max<std::int64_t>(0, role_maximum_mp)};
    case CheatAttribute::mp_type:
        // runtime_snapshot.cpp enforces 0..2 (yin / yang / balanced).
        return {kCheatMpTypeMin, kCheatMpTypeMax};
    case CheatAttribute::attack:
    case CheatAttribute::defence:
    case CheatAttribute::hidden_weapon:
    case CheatAttribute::medicine:
    case CheatAttribute::use_poison:
    case CheatAttribute::detoxification:
    case CheatAttribute::anti_poison:
        return {0, new_game_plus ? 999 : 100};
    case CheatAttribute::speed:
    case CheatAttribute::fist:
    case CheatAttribute::sword:
    case CheatAttribute::knife:
    case CheatAttribute::unusual:
    case CheatAttribute::iq:
    case CheatAttribute::morality:
        // Upstream level-up / practice / scene / NG+ item checks clamp or require 0..100.
        return {0, 100};
    case CheatAttribute::fame:
        // Story threshold is 200; %4 display width fits 0..999 with huge int16 headroom.
        return {0, 999};
    case CheatAttribute::attack_twice:
        // runtime_snapshot.cpp enforces 0..1.
        return {kCheatAttackTwiceMin, kCheatAttackTwiceMax};
    case CheatAttribute::count:
        return {0, 0};
    }
    return {0, 0};
}

NODISCARD inline std::int64_t role_attribute_value(
    const RoleState& role, const CheatAttribute attribute) noexcept {
    switch (attribute) {
    case CheatAttribute::level: return role.level;
    case CheatAttribute::experience: return role.experience;
    case CheatAttribute::hp: return role.hp;
    case CheatAttribute::maximum_hp: return role.maximum_hp;
    case CheatAttribute::mp: return role.mp;
    case CheatAttribute::maximum_mp: return role.maximum_mp;
    case CheatAttribute::mp_type: return role.mp_type;
    case CheatAttribute::attack: return role.attack;
    case CheatAttribute::defence: return role.defence;
    case CheatAttribute::speed: return role.speed;
    case CheatAttribute::fist: return role.fist;
    case CheatAttribute::sword: return role.sword;
    case CheatAttribute::knife: return role.knife;
    case CheatAttribute::unusual: return role.unusual;
    case CheatAttribute::hidden_weapon: return role.hidden_weapon;
    case CheatAttribute::medicine: return role.medicine;
    case CheatAttribute::use_poison: return role.use_poison;
    case CheatAttribute::detoxification: return role.detoxification;
    case CheatAttribute::anti_poison: return role.anti_poison;
    case CheatAttribute::iq: return role.iq;
    case CheatAttribute::morality: return role.morality;
    case CheatAttribute::fame: return role.fame;
    case CheatAttribute::attack_twice: return role.attack_twice;
    case CheatAttribute::count: return 0;
    }
    return 0;
}

inline void set_role_attribute_value(
    RoleState& role,
    const CheatAttribute attribute,
    const std::int64_t value) noexcept {
    switch (attribute) {
    case CheatAttribute::level: role.level = value; break;
    case CheatAttribute::experience: role.experience = value; break;
    case CheatAttribute::hp: role.hp = value; break;
    case CheatAttribute::maximum_hp: role.maximum_hp = value; break;
    case CheatAttribute::mp: role.mp = value; break;
    case CheatAttribute::maximum_mp: role.maximum_mp = value; break;
    case CheatAttribute::mp_type: role.mp_type = value; break;
    case CheatAttribute::attack: role.attack = value; break;
    case CheatAttribute::defence: role.defence = value; break;
    case CheatAttribute::speed: role.speed = value; break;
    case CheatAttribute::fist: role.fist = value; break;
    case CheatAttribute::sword: role.sword = value; break;
    case CheatAttribute::knife: role.knife = value; break;
    case CheatAttribute::unusual: role.unusual = value; break;
    case CheatAttribute::hidden_weapon: role.hidden_weapon = value; break;
    case CheatAttribute::medicine: role.medicine = value; break;
    case CheatAttribute::use_poison: role.use_poison = value; break;
    case CheatAttribute::detoxification: role.detoxification = value; break;
    case CheatAttribute::anti_poison: role.anti_poison = value; break;
    case CheatAttribute::iq: role.iq = value; break;
    case CheatAttribute::morality: role.morality = value; break;
    case CheatAttribute::fame: role.fame = value; break;
    case CheatAttribute::attack_twice: role.attack_twice = value; break;
    case CheatAttribute::count: break;
    }
}

}  // namespace openlegend::model
