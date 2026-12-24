#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "battle_hud.hpp"
#include "openlegend/battle/battle_data.hpp"
#include "openlegend/battle/battle_renderer.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/battle/battle_setup.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/model/battle_assist.hpp"
#include "openlegend/model/poison.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/ui/cheat_menu.hpp"
#include "openlegend/ui/cheat_menu_renderer.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
#include "test_support.hpp"

namespace {

using namespace openlegend;

NODISCARD model::RangerState load_baseline_ranger(const resource::DataRoot& data_root) {
    const auto loaded = persistence::load_baseline_ranger(data_root.path());
    OL_CHECK(static_cast<bool>(loaded));
    return *loaded.ranger;
}

NODISCARD model::RuntimeRangerState make_runtime_ranger(const model::RangerState& baseline) {
    auto decoded = model::decode_legacy_ranger(baseline);
    OL_CHECK(decoded.has_value());
    return std::move(*decoded);
}

void setup_two_side_battle_roles(model::RuntimeRangerState& ranger) {
    // Ally slot 0 (role 1) vs Enemy slot 1 (role 3) in battle 4.
    auto& ally = ranger.roles[1U];
    ally.hp = 120;
    ally.maximum_hp = 200;
    ally.mp = 80;
    ally.maximum_mp = 150;
    ally.physical_power = 70;
    ally.hurt = 15;
    ally.poison = 20;
    ally.speed = 60;
    ally.attack = 40;
    ally.defence = 20;
    ally.use_poison = 80;
    ally.anti_poison = 10;
    ally.medicine = 80;
    ally.detoxification = 80;
    ally.hidden_weapon = 50;
    ally.magic_ids.fill(model::MagicId{0});
    ally.magic_levels.fill(0);
    ally.magic_ids[0U] = model::MagicId{1};
    ally.magic_levels[0U] = 0;

    auto& enemy = ranger.roles[3U];
    enemy.hp = 180;
    enemy.maximum_hp = 250;
    enemy.mp = 90;
    enemy.maximum_mp = 150;
    enemy.physical_power = 75;
    enemy.hurt = 10;
    enemy.poison = 12;
    enemy.speed = 50;
    enemy.attack = 85;
    enemy.defence = 20;
    enemy.use_poison = 80;
    enemy.anti_poison = 10;
    enemy.medicine = 80;
    enemy.detoxification = 80;
    enemy.hidden_weapon = 50;
    enemy.level = 10;
    enemy.magic_ids.fill(model::MagicId{0});
    enemy.magic_levels.fill(0);
    enemy.magic_ids[0U] = model::MagicId{1};
    enemy.magic_levels[0U] = 0;

    // Magic 1: normal HP attack with poison.
    auto& m1 = ranger.magics[1U];
    m1.set_word(model::magic_word::hurt_type, 0);
    m1.set_word(model::magic_word::need_mp, 15);
    m1.set_word(model::magic_word::with_poison, 40);
    m1.set_word(model::magic_word::attack_begin, 80);
    m1.set_word(model::magic_word::hurt_mp_begin, 0);
    m1.set_word(model::magic_word::add_mp_begin, 0);
    m1.set_word(model::magic_word::attack_area_type, 0);
    m1.set_word(model::magic_word::select_distance_begin, 5);
    m1.set_word(model::magic_word::attack_distance_begin, 0);

    // Magic 2: MP drain attack (hurt_type == 1).
    auto& m2 = ranger.magics[2U];
    m2.set_word(model::magic_word::hurt_type, 1);
    m2.set_word(model::magic_word::need_mp, 10);
    m2.set_word(model::magic_word::hurt_mp_begin, 30);
    m2.set_word(model::magic_word::add_mp_begin, 20);
    m2.set_word(model::magic_word::attack_begin, 0);
    m2.set_word(model::magic_word::attack_area_type, 0);
    m2.set_word(model::magic_word::select_distance_begin, 5);
    m2.set_word(model::magic_word::attack_distance_begin, 0);
    ally.magic_ids[1U] = model::MagicId{2};
    enemy.magic_ids[1U] = model::MagicId{2};
}

NODISCARD std::int16_t find_or_configure_throwing_item(model::RuntimeRangerState& ranger) {
    constexpr std::int16_t kItemId = 90;
    auto& item = ranger.items[static_cast<std::size_t>(kItemId)];
    item.set_word(model::item_word::id, kItemId);
    item.set_word(model::item_word::item_type, 4);
    item.set_word(model::item_word::add_hp, -25);
    item.set_word(model::item_word::add_poison, 30);
    item.set_word(model::item_word::hidden_weapon_effect_id, 0);
    return kItemId;
}

NODISCARD std::int16_t find_or_configure_medicine_item(model::RuntimeRangerState& ranger) {
    constexpr std::int16_t kItemId = 91;
    auto& item = ranger.items[static_cast<std::size_t>(kItemId)];
    item.set_word(model::item_word::id, kItemId);
    item.set_word(model::item_word::item_type, 3);
    item.set_word(model::item_word::add_hp, -40);
    item.set_word(model::item_word::add_maximum_hp, 20);
    item.set_word(model::item_word::add_mp, -30);
    item.set_word(model::item_word::add_maximum_mp, 15);
    item.set_word(model::item_word::add_physical_power, -25);
    item.set_word(model::item_word::add_poison, 35);
    return kItemId;
}

void write_rgba_ppm(
    const std::filesystem::path& path,
    const render::RgbaFramebuffer& fb) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    OL_CHECK(static_cast<bool>(out));
    const int w = fb.pixel_width();
    const int h = fb.pixel_height();
    out << "P6\n" << w << ' ' << h << "\n255\n";
    const auto pixels = fb.pixels();
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3U);
    for (int i = 0; i < w * h; ++i) {
        const auto s = static_cast<std::size_t>(i) * 4U;
        const auto d = static_cast<std::size_t>(i) * 3U;
        rgb[d + 0U] = pixels[s + 0U];
        rgb[d + 1U] = pixels[s + 1U];
        rgb[d + 2U] = pixels[s + 2U];
    }
    out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

void test_config_helpers_and_all_off_parity(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    model::BattleAssistConfig defaults{};
    OL_CHECK(!defaults.invincible);
    OL_CHECK(!defaults.lock_mp);
    OL_CHECK(!defaults.lock_physical_power);
    OL_CHECK(!defaults.one_hit_kill);
    OL_CHECK(defaults.exp_multiplier == 1);
    OL_CHECK(!defaults.any_enabled());
    OL_CHECK(!defaults.any_stat_lock_enabled());

    // Invalid multipliers normalize to 1.
    for (const std::int64_t bad : {-10, 0, 3, 4, 7, 11, 100}) {
        model::BattleAssistConfig c{};
        c.exp_multiplier = bad;
        OL_CHECK(c.normalized_exp_multiplier() == 1);
        OL_CHECK(!c.any_enabled());
    }
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(1, -1) == 1);
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(1, 1) == 2);
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(2, 1) == 5);
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(5, 1) == 10);
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(10, 1) == 10);
    OL_CHECK(model::BattleAssistConfig::step_exp_multiplier(10, -1) == 5);
    OL_CHECK(model::BattleAssistConfig::cycle_exp_multiplier(1) == 2);
    OL_CHECK(model::BattleAssistConfig::cycle_exp_multiplier(2) == 5);
    OL_CHECK(model::BattleAssistConfig::cycle_exp_multiplier(5) == 10);
    OL_CHECK(model::BattleAssistConfig::cycle_exp_multiplier(10) == 1);

    // Parity between default BattleSetup constructor and explicit all-off BattleAssistConfig.
    auto r1 = make_runtime_ranger(baseline);
    auto r2 = make_runtime_ranger(baseline);
    setup_two_side_battle_roles(r1);
    setup_two_side_battle_roles(r2);
    const auto throw_id = find_or_configure_throwing_item(r1);
    static_cast<void>(find_or_configure_throwing_item(r2));
    const auto med_id = find_or_configure_medicine_item(r1);
    static_cast<void>(find_or_configure_medicine_item(r2));
    r1.header.set_inventory(0U, model::ItemId{throw_id}, 5);
    r2.header.set_inventory(0U, model::ItemId{throw_id}, 5);
    r1.header.set_inventory(1U, model::ItemId{med_id}, 5);
    r2.header.set_inventory(1U, model::ItemId{med_id}, 5);

    battle::BattleData d1{data_root, 4};
    battle::BattleData d2{data_root, 4};
    model::NewGamePlusConfiguration cfg{};
    battle::BattleSetup s1{d1, r1, nullptr, cfg, 1, nullptr};
    battle::BattleSetup s2{d2, r2, nullptr, cfg, 1, nullptr, model::BattleAssistConfig{}};
    OL_CHECK(s1.valid() && s2.valid());
    OL_CHECK(s1.prepare_round() && s2.prepare_round());

    random::LegacyRandom rng1{777U};
    random::LegacyRandom rng2{777U};

    const auto hp1 = s1.apply_hp_damage(1U, 0U, 0, 1, 0, rng1);
    const auto hp2 = s2.apply_hp_damage(1U, 0U, 0, 1, 0, rng2);
    OL_CHECK(hp1.has_value() && hp2.has_value());
    OL_CHECK(hp1->damage == hp2->damage && hp1->poison_overflow_damage == hp2->poison_overflow_damage);

    const auto mp1 = s1.apply_mp_damage(1U, 0U, 1, rng1);
    const auto mp2 = s2.apply_mp_damage(1U, 0U, 1, rng2);
    OL_CHECK(mp1.has_value() && mp2.has_value() && *mp1 == *mp2);

    const auto p1 = s1.apply_poison_value(1U, 0U);
    const auto p2 = s2.apply_poison_value(1U, 0U);
    OL_CHECK(p1.has_value() && p2.has_value() && *p1 == *p2);

    const auto rs1 = s1.apply_round_status_damage();
    const auto rs2 = s2.apply_round_status_damage();
    OL_CHECK(rs1.has_value() && rs2.has_value() && rs1->entries.size() == rs2->entries.size());

    const battle::BattlePathCoord ally_pos{
        s1.combatants()[0U].words[battle::combatant_word::x],
        s1.combatants()[0U].words[battle::combatant_word::y]};
    const auto t1 = s1.apply_throwing_weapon_payload(1U, ally_pos, 0U, rng1);
    const auto t2 = s2.apply_throwing_weapon_payload(1U, ally_pos, 0U, rng2);
    OL_CHECK(t1.has_value() && t2.has_value() && t1->damage == t2->damage);

    OL_CHECK(s1.commit_attack_mp_cost(0U, 0, 1) && s2.commit_attack_mp_cost(0U, 0, 1));
    OL_CHECK(s1.finish_attack(0U) && s2.finish_attack(0U));
    OL_CHECK(s1.finish_poison_action(0U) && s2.finish_poison_action(0U));

    const auto med1 = s1.apply_medicine_value(0U, 0U, rng1);
    const auto med2 = s2.apply_medicine_value(0U, 0U, rng2);
    OL_CHECK(med1.has_value() && med2.has_value() && *med1 == *med2);

    const auto it1 = s1.apply_player_item_effect(0U, 1U, rng1);
    const auto it2 = s2.apply_player_item_effect(0U, 1U, rng2);
    OL_CHECK(it1.has_value() && it2.has_value() && it1->deltas == it2->deltas);

    OL_CHECK(rng1.state() == rng2.state());
    OL_CHECK(s1.combatant_role(0U)->hp == s2.combatant_role(0U)->hp);
    OL_CHECK(s1.combatant_role(0U)->mp == s2.combatant_role(0U)->mp);
    OL_CHECK(s1.combatant_role(0U)->physical_power == s2.combatant_role(0U)->physical_power);
    OL_CHECK(s1.combatant_role(0U)->hurt == s2.combatant_role(0U)->hurt);
    OL_CHECK(s1.combatant_role(0U)->poison == s2.combatant_role(0U)->poison);
    OL_CHECK(s1.evaluate_outcome() == s2.evaluate_outcome());
}

void test_invincible_covers_all_sites(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto ranger = make_runtime_ranger(baseline);
    setup_two_side_battle_roles(ranger);
    const auto throw_id = find_or_configure_throwing_item(ranger);
    const auto med_id = find_or_configure_medicine_item(ranger);
    ranger.header.set_inventory(0U, model::ItemId{throw_id}, 5);
    ranger.header.set_inventory(1U, model::ItemId{med_id}, 5);

    // Give enemy carried throwing weapon & item for AI paths.
    ranger.roles[3U].taking_items[0U] = model::ItemId{throw_id};
    ranger.roles[3U].taking_counts[0U] = 3;
    ranger.roles[3U].taking_items[1U] = model::ItemId{med_id};
    ranger.roles[3U].taking_counts[1U] = 3;

    model::BattleAssistConfig assist{};
    assist.invincible = true;

    battle::BattleData data{data_root, 4};
    model::NewGamePlusConfiguration cfg{};
    battle::BattleSetup setup{data, ranger, nullptr, cfg, 1, nullptr, assist};
    OL_CHECK(setup.valid());

    // Pre-Round-1 prepare_round fills ally hp/clears hurt+poison (including a 2nd side==0 ally), leaves mp/pp/enemy untouched.
    // Inject a 2nd side==0 combatant (story/fixed ally or newly joined member) using role 2.
    auto& ally2 = ranger.roles[2U];
    ally2.hp = 40;
    ally2.maximum_hp = 180;
    ally2.mp = 25;
    ally2.maximum_mp = 100;
    ally2.physical_power = 45;
    ally2.hurt = 30;
    ally2.poison = 25;
    setup.combatants()[2U].words[battle::combatant_word::role_id] = 2;
    setup.combatants()[2U].words[battle::combatant_word::side] = 0;
    setup.combatants()[2U].words[battle::combatant_word::x] = 25;
    setup.combatants()[2U].words[battle::combatant_word::y] = 25;
    const auto saved_count = setup.combatant_count();
    auto& mutable_count_check = setup;
    OL_CHECK(saved_count >= 2);
    static_cast<void>(mutable_count_check);

    OL_CHECK(setup.prepare_round());
    auto* ally = setup.combatant_role(0U);
    auto* enemy = setup.combatant_role(1U);
    OL_CHECK(ally->hp == ally->maximum_hp);
    OL_CHECK(ally->hurt == 0);
    OL_CHECK(ally->poison == 0);
    OL_CHECK(ally->mp == 80);             // untouched by invincible alone
    OL_CHECK(ally->physical_power == 70); // untouched by invincible alone
    OL_CHECK(enemy->hp == 180);
    OL_CHECK(enemy->hurt == 10);
    OL_CHECK(enemy->poison == 12);

    // Also verify enforce_all_ally_assist_locks() refills a second side==0 combatant when present in a multi-ally battle.
    {
        auto multi_ranger = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(multi_ranger);
        multi_ranger.roles[2U].hp = 35;
        multi_ranger.roles[2U].maximum_hp = 190;
        multi_ranger.roles[2U].mp = 20;
        multi_ranger.roles[2U].maximum_mp = 110;
        multi_ranger.roles[2U].physical_power = 40;
        multi_ranger.roles[2U].hurt = 22;
        multi_ranger.roles[2U].poison = 18;
        battle::BattleData multi_data{data_root, 1};
        battle::BattleSetup multi_setup{multi_data, multi_ranger, nullptr, cfg, 1, nullptr, assist};
        if (multi_setup.valid() && multi_setup.combatant_count() >= 2) {
            int side0_count = 0;
            for (int slot = 0; slot < multi_setup.combatant_count(); ++slot) {
                if (multi_setup.combatants()[static_cast<std::size_t>(slot)].words[battle::combatant_word::side] == 0) {
                    auto* r = multi_setup.combatant_role(static_cast<std::size_t>(slot));
                    if (r != nullptr) {
                        r->hp = 10;
                        r->hurt = 20;
                        r->poison = 15;
                        ++side0_count;
                    }
                }
            }
            OL_CHECK(multi_setup.prepare_round());
            int filled_count = 0;
            for (int slot = 0; slot < multi_setup.combatant_count(); ++slot) {
                if (multi_setup.combatants()[static_cast<std::size_t>(slot)].words[battle::combatant_word::side] == 0) {
                    auto* r = multi_setup.combatant_role(static_cast<std::size_t>(slot));
                    OL_CHECK(r != nullptr && r->hp == r->maximum_hp && r->hurt == 0 && r->poison == 0);
                    ++filled_count;
                }
            }
            OL_CHECK(filled_count == side0_count && side0_count >= 1);
        }
    }

    random::LegacyRandom rng{42U};

    // 1. Enemy magic attack with hurt & poison -> ally stays full, hurt=0, poison=0, never dead.
    const auto hp_res = setup.apply_hp_damage(1U, 0U, 0, 1, 0, rng);
    OL_CHECK(hp_res.has_value());
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);
    OL_CHECK(hp_res->poison_overflow_damage == 0);
    OL_CHECK(setup.evaluate_outcome() == battle::BattleOutcome::ongoing);

    // 2. Round status damage with pre-injected hurt/poison -> hp_after stays maximum_hp.
    ally->hp = 50;
    ally->hurt = 40;
    ally->poison = 60;
    const auto status_res = setup.apply_round_status_damage();
    OL_CHECK(status_res.has_value());
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);
    for (const auto& entry : status_res->entries) {
        if (entry.combatant_slot == 0U) {
            OL_CHECK(entry.hp_after == ally->maximum_hp);
            OL_CHECK(!entry.hp_floored);
        }
    }

    // 3. apply_poison_value & apply_poison_target -> displayed poison amount is 0.
    const auto pv = setup.apply_poison_value(1U, 0U);
    OL_CHECK(pv.has_value() && *pv == 0);
    OL_CHECK(ally->poison == 0 && ally->hp == ally->maximum_hp);
    const battle::BattlePathCoord ally_pos{
        setup.combatants()[0U].words[battle::combatant_word::x],
        setup.combatants()[0U].words[battle::combatant_word::y]};
    const auto pt = setup.apply_poison_target(1U, ally_pos);
    OL_CHECK(pt.has_value());
    OL_CHECK(setup.combatants()[0U].damage_value == 0);
    OL_CHECK(setup.combatants()[0U].poison_overflow_damage == 0);

    // 4. apply_throwing_weapon_payload (enemy -> ally).
    const auto tp = setup.apply_throwing_weapon_payload(1U, ally_pos, 0U, rng);
    OL_CHECK(tp.has_value());
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);
    OL_CHECK(tp->poison_overflow_damage == 0);
    OL_CHECK(setup.combatants()[0U].poison_overflow_damage == 0);

    // 5. apply_ai_throwing_weapon_target (enemy -> ally).
    battle::BattleAiChoice ai_throw{};
    ai_throw.action = battle::BattleAiAction::throwing_weapon;
    ai_throw.target_slot = 0;
    ai_throw.item_source = battle::BattleAiItemSource::carried;
    ai_throw.item_slot = 0;
    const auto at = setup.apply_ai_throwing_weapon_target(1U, ally_pos, ai_throw, rng, -1, false, false);
    OL_CHECK(at.has_value());
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);
    OL_CHECK(at->poison_overflow_damage == 0);

    // 6. apply_player_item_effect (damaging + poisoning + max_hp+20 item on ally).
    const auto old_max_hp = ally->maximum_hp;
    const auto pi = setup.apply_player_item_effect(0U, 1U, rng);
    OL_CHECK(pi.has_value());
    OL_CHECK(ally->maximum_hp == old_max_hp + 20);
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);

    // 7. apply_ai_item_effect on ally.
    battle::BattleAiChoice ai_item{};
    ai_item.action = battle::BattleAiAction::item;
    ai_item.target_slot = 0;
    ai_item.item_source = battle::BattleAiItemSource::carried;
    ai_item.item_slot = 1;
    const auto old_max_hp2 = ally->maximum_hp;
    const auto ai = setup.apply_ai_item_effect(1U, ai_item, rng, false);
    OL_CHECK(ai.has_value());
    OL_CHECK(ally->maximum_hp == old_max_hp2 + 20);
    OL_CHECK(ally->hp == ally->maximum_hp && ally->hurt == 0 && ally->poison == 0);

    // 8. Enemy still takes damage, hurt, and poison normally.
    const auto enemy_hp_before = enemy->hp;
    const auto e_hp = setup.apply_hp_damage(0U, 1U, 0, 1, 0, rng);
    OL_CHECK(e_hp.has_value());
    OL_CHECK(enemy->hp < enemy_hp_before);
}

void test_lock_mp_and_pp_and_out_of_battle_untouched(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto ranger = make_runtime_ranger(baseline);
    setup_two_side_battle_roles(ranger);
    const auto med_id = find_or_configure_medicine_item(ranger);
    ranger.header.set_inventory(0U, model::ItemId{med_id}, 5);
    ranger.roles[3U].taking_items[0U] = model::ItemId{med_id};
    ranger.roles[3U].taking_counts[0U] = 3;

    // Only lock_mp + lock_physical_power (invincible OFF -> hurt/poison/hp NOT cleared!).
    model::BattleAssistConfig assist{};
    assist.lock_mp = true;
    assist.lock_physical_power = true;

    battle::BattleData data{data_root, 4};
    model::NewGamePlusConfiguration cfg{};
    battle::BattleSetup setup{data, ranger, nullptr, cfg, 1, nullptr, assist};
    OL_CHECK(setup.valid());
    OL_CHECK(setup.prepare_round());

    auto* ally = setup.combatant_role(0U);
    auto* enemy = setup.combatant_role(1U);
    OL_CHECK(ally->mp == ally->maximum_mp);
    OL_CHECK(ally->physical_power == 100);
    OL_CHECK(ally->hp == 120);   // NOT refilled
    OL_CHECK(ally->hurt == 15);  // NOT cleared
    OL_CHECK(ally->poison == 20); // NOT cleared
    OL_CHECK(enemy->mp == 90);
    OL_CHECK(enemy->physical_power == 75);

    // commit_attack_mp_cost (cost_scale >= 2 because level / 2 * base_cost)
    OL_CHECK(setup.commit_attack_mp_cost(0U, 0, 2));
    OL_CHECK(ally->mp == ally->maximum_mp);
    OL_CHECK(setup.commit_attack_mp_cost(1U, 0, 2));
    OL_CHECK(enemy->mp < 90);

    // apply_mp_damage: enemy drains ally -> reported drain 0, ally MP stays full.
    random::LegacyRandom rng{99U};
    const auto drained_from_ally = setup.apply_mp_damage(1U, 0U, 1, rng);
    OL_CHECK(drained_from_ally.has_value() && *drained_from_ally == 0);
    OL_CHECK(ally->mp == ally->maximum_mp);

    // apply_mp_damage: ally drains enemy -> enemy loses MP, ally keeps full new maximum_mp.
    const auto enemy_mp_before = enemy->mp;
    const auto drained_from_enemy = setup.apply_mp_damage(0U, 1U, 1, rng);
    OL_CHECK(drained_from_enemy.has_value() && *drained_from_enemy > 0);
    OL_CHECK(enemy->mp < enemy_mp_before);
    OL_CHECK(ally->mp == ally->maximum_mp);

    // Physical power locks across move_one_marked_step, finish_attack, finish_poison/detox/medicine, apply_medicine_value.
    setup.combatants()[0U].round_value = ally->speed / 10;
    battle::BattlePathing pathing{data};
    const battle::BattlePathCoord ally_pos{
        setup.combatants()[0U].words[battle::combatant_word::x],
        setup.combatants()[0U].words[battle::combatant_word::y]};
    pathing.build(ally_pos, battle::BattlePathMode::movement);
    // Pick any adjacent reachable cell and move one step.
    for (const auto [dx, dy] : std::array<std::pair<int, int>, 4>{{{0, -1}, {1, 0}, {-1, 0}, {0, 1}}}) {
        const battle::BattlePathCoord target{
            static_cast<std::int16_t>(ally_pos.x + dx),
            static_cast<std::int16_t>(ally_pos.y + dy)};
        if (pathing.value(target) < battle::kBattlePathUnvisited &&
            pathing.mark_shortest_path(ally_pos, target)) {
            static_cast<void>(setup.move_one_marked_step(pathing, 0U));
            break;
        }
    }
    OL_CHECK(ally->physical_power == 100);
    OL_CHECK(setup.finish_attack(0U) && ally->physical_power == 100);
    OL_CHECK(setup.finish_poison_action(0U) && ally->physical_power == 100);
    OL_CHECK(setup.finish_detox_action(0U) && ally->physical_power == 100);
    OL_CHECK(setup.finish_medicine_action(0U) && ally->physical_power == 100);
    OL_CHECK(setup.apply_medicine_value(0U, 0U, rng).has_value() && ally->physical_power == 100);

    // Enemy PP decreases normally.
    OL_CHECK(setup.finish_attack(1U));
    OL_CHECK(enemy->physical_power == 72);

    // Items affecting max_mp / mp / physical_power.
    const auto old_max_mp = ally->maximum_mp;
    OL_CHECK(setup.apply_player_item_effect(0U, 0U, rng).has_value());
    OL_CHECK(ally->maximum_mp == old_max_mp + 15);
    OL_CHECK(ally->mp == ally->maximum_mp);
    OL_CHECK(ally->physical_power == 100);

    battle::BattleAiChoice ai_item{};
    ai_item.action = battle::BattleAiAction::item;
    ai_item.target_slot = 0;
    ai_item.item_source = battle::BattleAiItemSource::carried;
    ai_item.item_slot = 0;
    const auto old_max_mp2 = ally->maximum_mp;
    OL_CHECK(setup.apply_ai_item_effect(1U, ai_item, rng, false).has_value());
    OL_CHECK(ally->maximum_mp == old_max_mp2 + 15);
    OL_CHECK(ally->mp == ally->maximum_mp);
    OL_CHECK(ally->physical_power == 100);

    // Out-of-battle shared helpers MUST remain unchanged (normal deductions apply).
    model::RoleState oob_actor = *ally;
    oob_actor.physical_power = 80;
    oob_actor.mp = 50;
    oob_actor.hurt = 20;
    oob_actor.hp = 100;
    model::RoleState oob_target = oob_actor;
    random::LegacyRandom oob_rng{11U};
    const auto limits = setup.playthrough_limits();
    OL_CHECK(battle::apply_role_medicine_value(oob_actor, oob_target, oob_rng, limits).has_value());
    OL_CHECK(oob_actor.physical_power == 78);
    model::RoleState oob_item_target = oob_actor;
    OL_CHECK(battle::apply_role_item_effect(
        oob_actor, oob_item_target, ranger.items[static_cast<std::size_t>(med_id)],
        oob_rng, limits, data.original_maximum_hp(), false, data.original_maximum_mp()).has_value());
    OL_CHECK(oob_item_target.physical_power < 80);
    OL_CHECK(oob_item_target.mp < 50);

    // Turning locks OFF does not revert prior stats; subsequent battle deducts normally.
    battle::BattleData data_off{data_root, 4};
    battle::BattleSetup setup_off{data_off, ranger, nullptr, cfg, 1, nullptr, model::BattleAssistConfig{}};
    OL_CHECK(setup_off.valid() && setup_off.prepare_round());
    OL_CHECK(setup_off.combatant_role(0U)->mp == ally->maximum_mp);
    OL_CHECK(setup_off.combatant_role(0U)->physical_power == 100);
    OL_CHECK(setup_off.finish_attack(0U));
    OL_CHECK(setup_off.combatant_role(0U)->physical_power == 97);
}

void test_one_hit_kill_rules(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    // 1. Magic one-hit kill + defeat bonus + zero extra RNG calls.
    {
        auto r_off = make_runtime_ranger(baseline);
        auto r_on = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r_off);
        setup_two_side_battle_roles(r_on);
        // Low attack so natural damage < enemy HP.
        r_off.roles[1U].attack = 10;
        r_on.roles[1U].attack = 10;
        r_off.roles[3U].hp = 500;
        r_off.roles[3U].maximum_hp = 500;
        r_on.roles[3U].hp = 500;
        r_on.roles[3U].maximum_hp = 500;
        battle::BattleData d_off{data_root, 4};
        battle::BattleData d_on{data_root, 4};
        model::NewGamePlusConfiguration cfg{};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSetup s_off{d_off, r_off, nullptr, cfg, 1, nullptr, {}};
        battle::BattleSetup s_on{d_on, r_on, nullptr, cfg, 1, nullptr, assist};
        OL_CHECK(s_off.prepare_round() && s_on.prepare_round());
        random::LegacyRandom rng_off{55U};
        random::LegacyRandom rng_on{55U};
        const auto off_res = s_off.apply_hp_damage(0U, 1U, 0, 1, 0, rng_off);
        const auto on_res = s_on.apply_hp_damage(0U, 1U, 0, 1, 0, rng_on);
        OL_CHECK(off_res.has_value() && on_res.has_value());
        OL_CHECK(rng_off.state() == rng_on.state());  // zero extra RNG
        OL_CHECK(on_res->damage >= 501);
        OL_CHECK(s_on.combatant_role(1U)->hp == 0);
        // Defeat bonus 10 * target.level (10 * 10 = 100) must be included.
        OL_CHECK(s_on.combatants()[0U].reward_experience == 500 / 5 + 10 * 10);

        // Enemy attacking ally MUST NOT trigger one-hit kill.
        const auto ally_hp_before = s_on.combatant_role(0U)->hp;
        random::LegacyRandom e_rng{66U};
        const auto e_res = s_on.apply_hp_damage(1U, 0U, 0, 1, 0, e_rng);
        OL_CHECK(e_res.has_value());
        OL_CHECK(s_on.combatant_role(0U)->hp > 0 && s_on.combatant_role(0U)->hp < ally_hp_before);

        // Higher natural damage MUST be preserved when natural damage > target.hp + 1.
        r_off.roles[1U].attack = 800;
        r_on.roles[1U].attack = 800;
        r_off.roles[3U].hp = 50;
        r_off.roles[3U].hurt = 0;
        r_on.roles[3U].hp = 50;
        r_on.roles[3U].hurt = 0;
        random::LegacyRandom hi_rng_off{88U};
        random::LegacyRandom hi_rng_on{88U};
        const auto hi_off = s_off.apply_hp_damage(0U, 1U, 0, 1, 0, hi_rng_off);
        const auto hi_on = s_on.apply_hp_damage(0U, 1U, 0, 1, 0, hi_rng_on);
        OL_CHECK(hi_off.has_value() && hi_on.has_value());
        OL_CHECK(hi_off->damage > 51);
        OL_CHECK(hi_on->damage == hi_off->damage);
        OL_CHECK(hi_rng_off.state() == hi_rng_on.state());
    }

    // 2. Manual & AI throwing weapon one-hit kill (displayed damage == actual HP lost, zero extra RNG).
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        const auto throw_id = find_or_configure_throwing_item(r);
        r.header.set_inventory(0U, model::ItemId{throw_id}, 5);
        r.roles[3U].hp = 333;
        r.roles[3U].maximum_hp = 500;
        battle::BattleData d{data_root, 4};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSetup s{d, r, nullptr, {}, 1, nullptr, assist};
        OL_CHECK(s.prepare_round());
        const battle::BattlePathCoord enemy_pos{
            s.combatants()[1U].words[battle::combatant_word::x],
            s.combatants()[1U].words[battle::combatant_word::y]};
        random::LegacyRandom rng1{101U};
        random::LegacyRandom rng_ref{101U};
        const auto res = s.apply_throwing_weapon_payload(0U, enemy_pos, 0U, rng1);
        OL_CHECK(res.has_value());
        OL_CHECK(s.combatant_role(1U)->hp == 0);
        OL_CHECK(res->damage == 333);
        OL_CHECK(s.combatants()[1U].damage_value == 333);
        OL_CHECK(res->poison_overflow_damage == 0);
        OL_CHECK(rng1.state() == rng_ref.state());

        // AI throwing weapon path.
        s.combatant_role(1U)->hp = 444;
        battle::BattleAiChoice ai_throw{};
        ai_throw.action = battle::BattleAiAction::throwing_weapon;
        ai_throw.target_slot = 1;
        ai_throw.item_source = battle::BattleAiItemSource::inventory;
        ai_throw.item_slot = 0;
        const auto ai_res = s.apply_ai_throwing_weapon_target(0U, enemy_pos, ai_throw, rng1, 0, false, false);
        OL_CHECK(ai_res.has_value());
        OL_CHECK(s.combatant_role(1U)->hp == 0);
        OL_CHECK(ai_res->damage == 444);
        OL_CHECK(s.combatants()[1U].damage_value == 444);
        OL_CHECK(ai_res->poison_overflow_damage == 0);
        OL_CHECK(rng1.state() == rng_ref.state());
    }

    // 3. Non-triggering actions: MP-only magic, poison, medicine, detox, item.
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        const auto med_id = find_or_configure_medicine_item(r);
        r.header.set_inventory(0U, model::ItemId{med_id}, 5);
        r.roles[3U].hp = 300;
        r.roles[3U].maximum_hp = 500;
        battle::BattleData d{data_root, 4};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSetup s{d, r, nullptr, {}, 1, nullptr, assist};
        OL_CHECK(s.prepare_round());
        const battle::BattlePathCoord enemy_pos{
            s.combatants()[1U].words[battle::combatant_word::x],
            s.combatants()[1U].words[battle::combatant_word::y]};
        random::LegacyRandom rng{7U};
        // MP-only magic (slot 1 -> magic 2, hurt_type == 1)
        OL_CHECK(s.apply_attack_area(0U, 1, enemy_pos, 0, rng).has_value());
        OL_CHECK(s.combatant_role(1U)->hp == 300);
        // Medicine & detox (both on enemy cell -> no-op, and on ally cell -> never kills).
        OL_CHECK(s.apply_medicine_target(0U, enemy_pos, rng).has_value());
        OL_CHECK(s.combatant_role(1U)->hp == 300);
        OL_CHECK(s.apply_detox_target(0U, enemy_pos, rng).has_value());
        OL_CHECK(s.combatant_role(1U)->hp == 300);
        const battle::BattlePathCoord self_pos{
            s.combatants()[0U].words[battle::combatant_word::x],
            s.combatants()[0U].words[battle::combatant_word::y]};
        OL_CHECK(s.apply_medicine_target(0U, self_pos, rng).has_value());
        OL_CHECK(s.combatant_role(0U)->hp > 0);
        OL_CHECK(s.apply_detox_target(0U, self_pos, rng).has_value());
        OL_CHECK(s.combatant_role(0U)->hp > 0);
        // Item on enemy
        battle::BattleAiChoice use_item{};
        use_item.action = battle::BattleAiAction::item;
        use_item.target_slot = 1;
        use_item.item_source = battle::BattleAiItemSource::inventory;
        use_item.item_slot = 0;
        OL_CHECK(s.apply_ai_item_effect(0U, use_item, rng, false).has_value());
        OL_CHECK(s.combatant_role(1U)->hp > 0);
        // Teammate inside area attack is never killed.
        const battle::BattlePathCoord ally_pos{
            s.combatants()[0U].words[battle::combatant_word::x],
            s.combatants()[0U].words[battle::combatant_word::y]};
        r.magics[1U].set_word(model::magic_word::attack_distance_begin, 10);
        OL_CHECK(s.apply_attack_area(0U, 0, ally_pos, 0, rng).has_value());
        OL_CHECK(s.combatant_role(0U)->hp > 0);
    }

    // 4. Multi-enemy area attack kills hit enemies, leaves unhit enemy and teammates alive.
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.roles[1U].attack = 10;
        r.magics[1U].set_word(model::magic_word::attack_area_type, 3);
        r.magics[1U].set_word(model::magic_word::attack_distance_begin, 1);
        r.roles[3U].hp = 400;
        r.roles[3U].maximum_hp = 500;
        battle::BattleData d{data_root, 0};
        // Find any battle with >= 2 enemies.
        for (std::int16_t bid = 0; bid < 30; ++bid) {
            battle::BattleData probe{data_root, bid};
            if (!probe.valid()) {
                continue;
            }
            auto probe_r = make_runtime_ranger(baseline);
            setup_two_side_battle_roles(probe_r);
            model::BattleAssistConfig assist{};
            assist.one_hit_kill = true;
            battle::BattleSetup probe_s{probe, probe_r, nullptr, {}, 1, nullptr, assist};
            if (!probe_s.valid() || probe_s.waiting_for_party_selection()) {
                continue;
            }
            std::vector<std::size_t> enemies;
            std::optional<std::size_t> ally_slot;
            for (int sl = 0; sl < probe_s.combatant_count(); ++sl) {
                const auto u = static_cast<std::size_t>(sl);
                if (probe_s.combatants()[u].words[battle::combatant_word::side] == 0 && !ally_slot) {
                    ally_slot = u;
                } else if (probe_s.combatants()[u].words[battle::combatant_word::side] == 1) {
                    enemies.push_back(u);
                }
            }
            if (ally_slot.has_value() && enemies.size() >= 3U) {
                auto* a_role = probe_s.combatant_role(*ally_slot);
                a_role->magic_ids[0U] = model::MagicId{1};
                a_role->magic_levels[0U] = 0;
                a_role->mp = 100;
                a_role->maximum_mp = 100;
                a_role->attack = 10;
                probe_r.magics[1U].set_word(model::magic_word::hurt_type, 0);
                probe_r.magics[1U].set_word(model::magic_word::need_mp, 0);
                probe_r.magics[1U].set_word(model::magic_word::attack_area_type, 3);
                probe_r.magics[1U].set_word(model::magic_word::attack_distance_begin, 1);
                probe_r.magics[1U].set_word(model::magic_word::select_distance_begin, 40);
                // Place enemies[1] adjacent to enemies[0], enemies[2] far away.
                const auto e0x = probe_s.combatants()[enemies[0]].words[battle::combatant_word::x];
                const auto e0y = probe_s.combatants()[enemies[0]].words[battle::combatant_word::y];
                const auto e1x = static_cast<std::int16_t>(std::min(e0x + 1, 60));
                const auto e1y = e0y;
                const auto old_e1_idx = static_cast<std::size_t>(
                    probe_s.combatants()[enemies[1]].words[battle::combatant_word::y]) * battle::kBattleExtent +
                    static_cast<std::size_t>(probe_s.combatants()[enemies[1]].words[battle::combatant_word::x]);
                probe.occupancy()[old_e1_idx] = -1;
                probe_s.combatants()[enemies[1]].words[battle::combatant_word::x] = e1x;
                probe_s.combatants()[enemies[1]].words[battle::combatant_word::y] = e1y;
                probe.occupancy()[static_cast<std::size_t>(e1y) * battle::kBattleExtent +
                                  static_cast<std::size_t>(e1x)] = static_cast<std::int16_t>(enemies[1]);
                probe_s.combatant_role(enemies[0])->hp = 500;
                probe_s.combatant_role(enemies[1])->hp = 500;
                probe_s.combatant_role(enemies[2])->hp = 500;
                const auto far_dist =
                    std::abs(probe_s.combatants()[enemies[2]].words[battle::combatant_word::x] - e0x) +
                    std::abs(probe_s.combatants()[enemies[2]].words[battle::combatant_word::y] - e0y);
                if (far_dist <= 3) {
                    const auto fx = static_cast<std::int16_t>(e0x > 30 ? 5 : 55);
                    const auto fy = static_cast<std::int16_t>(e0y > 30 ? 5 : 55);
                    const auto old_e2_idx = static_cast<std::size_t>(
                        probe_s.combatants()[enemies[2]].words[battle::combatant_word::y]) * battle::kBattleExtent +
                        static_cast<std::size_t>(probe_s.combatants()[enemies[2]].words[battle::combatant_word::x]);
                    probe.occupancy()[old_e2_idx] = -1;
                    probe_s.combatants()[enemies[2]].words[battle::combatant_word::x] = fx;
                    probe_s.combatants()[enemies[2]].words[battle::combatant_word::y] = fy;
                    probe.occupancy()[static_cast<std::size_t>(fy) * battle::kBattleExtent +
                                      static_cast<std::size_t>(fx)] = static_cast<std::int16_t>(enemies[2]);
                }
                const auto ally_hp = a_role->hp;
                random::LegacyRandom area_rng{33U};
                const auto area_res = probe_s.apply_attack_area(
                    *ally_slot, 0, battle::BattlePathCoord{e0x, e0y}, 0, area_rng);
                OL_CHECK(area_res.has_value());
                OL_CHECK(probe_s.combatant_role(enemies[0])->hp == 0);
                OL_CHECK(probe_s.combatant_role(enemies[1])->hp == 0);
                OL_CHECK(probe_s.combatant_role(enemies[2])->hp == 500);
                OL_CHECK(a_role->hp == ally_hp);
                break;
            }
        }
    }
}

void test_exp_multiplier_rules(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    for (const std::int64_t mult : model::kBattleAssistExpMultipliers) {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.roles[1U].experience = 0;
        r.roles[1U].item_experience = 0;
        r.roles[1U].make_item_experience = 0;
        r.roles[3U].experience = 100;
        battle::BattleData d{data_root, 4};
        model::BattleAssistConfig assist{};
        assist.exp_multiplier = mult;
        battle::BattleSetup s{d, r, nullptr, {}, 1, nullptr, assist};
        OL_CHECK(s.valid());
        s.combatants()[0U].reward_experience = 120;
        s.combatants()[1U].reward_experience = 120;
        const auto ally_res = s.apply_post_battle_experience(0U, battle::BattleOutcome::victory, true);
        const auto enemy_res = s.apply_post_battle_experience(1U, battle::BattleOutcome::victory, true);
        OL_CHECK(ally_res.has_value() && enemy_res.has_value());
        const auto expected_reward = 120 * mult;
        const auto expected_training = *model::training_experience_reward(expected_reward, d.practice_rules());
        OL_CHECK(ally_res->experience_gained == expected_reward);
        OL_CHECK(s.combatant_role(0U)->experience == expected_reward);
        OL_CHECK(s.combatant_role(0U)->item_experience == expected_training);
        OL_CHECK(s.combatant_role(0U)->make_item_experience == expected_training);
        // Enemy is NOT multiplied.
        OL_CHECK(enemy_res->experience_gained == 120);
        OL_CHECK(s.combatant_role(1U)->experience == 220);
    }

    // Legacy 65535 cap + zero reward stays zero.
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.roles[1U].experience = 60'000;
        r.roles[1U].item_experience = 60'000;
        r.roles[1U].make_item_experience = 60'000;
        battle::BattleData d{data_root, 4};
        model::BattleAssistConfig assist{};
        assist.exp_multiplier = 10;
        battle::BattleSetup s{d, r, nullptr, {}, 1, nullptr, assist};
        s.combatants()[0U].reward_experience = 2000;
        const auto capped = s.apply_post_battle_experience(0U, battle::BattleOutcome::victory, true);
        OL_CHECK(capped.has_value());
        OL_CHECK(capped->experience_gained == 20'000);
        OL_CHECK(s.combatant_role(0U)->experience == 65'535);
        OL_CHECK(s.combatant_role(0U)->item_experience == 65'535);
        OL_CHECK(s.combatant_role(0U)->make_item_experience == 65'535);

        s.combatants()[0U].reward_experience = 0;
        s.combatant_role(0U)->experience = 500;
        const auto zero = s.apply_post_battle_experience(0U, battle::BattleOutcome::victory, false);
        OL_CHECK(zero.has_value() && zero->experience_gained == 0);
        OL_CHECK(s.combatant_role(0U)->experience == 500);
    }

    // NG+ un-capped exp multiplier.
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.roles[1U].experience = 60'000;
        battle::BattleData d{data_root, 4};
        model::NewGamePlusConfiguration cfg{};
        cfg.enabled = true;
        model::BattleAssistConfig assist{};
        assist.exp_multiplier = 10;
        battle::BattleSetup s{d, r, nullptr, cfg, 1, nullptr, assist};
        s.combatants()[0U].reward_experience = 2000;
        const auto ng = s.apply_post_battle_experience(0U, battle::BattleOutcome::victory, true);
        OL_CHECK(ng.has_value());
        OL_CHECK(ng->experience_gained == 20'000);
        OL_CHECK(s.combatant_role(0U)->experience == 80'000);
    }
}

void test_badge_formatting_and_1080p_render(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    model::BattleAssistConfig c{};
    OL_CHECK(app::format_battle_assist_badge(c).empty());
    c.invincible = true;
    OL_CHECK(app::format_battle_assist_badge(c) == u8"無敵");
    c.lock_mp = true;
    c.lock_physical_power = true;
    c.one_hit_kill = true;
    c.exp_multiplier = 10;
    OL_CHECK(app::format_battle_assist_badge(c) == u8"無敵 鎖內 鎖體 必殺 經驗×10");

    // Render longest badge on real 1920x1080 battle HUD with all HUD panels visible.
    auto ranger = make_runtime_ranger(baseline);
    setup_two_side_battle_roles(ranger);
    random::LegacyRandom rng{123U};
    battle::BattleSession session{
        data_root, ranger, rng, 4, true, {}, nullptr, nullptr, nullptr, {}, 1, &baseline, -1, c};
    OL_CHECK(session.valid());
    OL_CHECK(session.assist_config() == c);

    // Advance session into battlefield view.
    render::IndexedFramebuffer indexed{640, 360};
    for (int i = 0; i < 64 && session.phase() != battle::BattleSessionPhase::player_action &&
         session.phase() != battle::BattleSessionPhase::ai_prelude_present &&
         session.phase() != battle::BattleSessionPhase::ai_action; ++i) {
        static_cast<void>(session.render(indexed));
        session.finish_presented_tick();
        session.advance(static_cast<std::uint32_t>(i * 10));
    }

    auto hud_view = session.hud_view();
    hud_view.battlefield = true;
    hud_view.battle_assist = c;
    if (!hud_view.combatants.empty() && !hud_view.current.has_value()) {
        hud_view.current = 0U;
    }
    if (hud_view.combatants.size() > 1U) {
        hud_view.inspected = 1U;
    }
    hud_view.action_labels = {u8"移動", u8"武功", u8"用毒", u8"解毒", u8"醫療", u8"物品", u8"休息", u8"待機", u8"狀態", u8"自動"};
    hud_view.action_available = std::vector<bool>(10U, true);
    hud_view.action_cursor = 1U;

    battle::BattleRenderer renderer{data_root, 0};
    OL_CHECK(renderer.valid());
    ui::ModernUiRenderer ui_renderer{data_root};
    OL_CHECK(ui_renderer.valid());
    // Use 640x360 logical with scale=3 -> 1920x1080 physical output.
    render::RgbaFramebuffer fb_on;
    OL_CHECK(fb_on.set_dimensions(640, 360, 3));
    fb_on.clear({0x20U, 0x28U, 0x30U, 0xFFU});
    OL_CHECK(app::render_battle_hud(renderer, ui_renderer, indexed.palette(), hud_view, fb_on));

    auto hud_off = hud_view;
    hud_off.battle_assist = {};
    render::RgbaFramebuffer fb_off;
    OL_CHECK(fb_off.set_dimensions(640, 360, 3));
    fb_off.clear({0x20U, 0x28U, 0x30U, 0xFFU});
    OL_CHECK(app::render_battle_hud(renderer, ui_renderer, indexed.palette(), hud_off, fb_off));
    OL_CHECK(fb_on.pixels().size() == fb_off.pixels().size());
    bool any_diff = false;
    for (std::size_t i = 0U; i < fb_on.pixels().size(); ++i) {
        if (fb_on.pixels()[i] != fb_off.pixels()[i]) {
            any_diff = true;
            break;
        }
    }
    OL_CHECK(any_diff);

    if (const char* dir = std::getenv("OPENLEGEND_PHASE4C1_SCREENSHOT_DIR");
        dir != nullptr && dir[0] != '\0') {
        const std::filesystem::path out_dir{dir};
        write_rgba_ppm(out_dir / "1920x1080_battle_badge_longest.ppm", fb_on);
        write_rgba_ppm(out_dir / "1920x1080_battle_badge_off.ppm", fb_off);

        // Also capture 1920x1080 with 10-magic menu open alongside longest badge.
        auto hud_magic = hud_view;
        hud_magic.action_labels.clear();
        hud_magic.action_available.clear();
        const std::array<std::uint8_t, 8> sample_magic_name{0xA7, 0xD3, 0xA4, 0x6A, 0xBC, 0x78, 0x00, 0x00};
        for (int m = 0; m < 10; ++m) {
            hud_magic.magics.push_back(battle::BattleHudMagic{
                .name = std::span<const std::uint8_t>{sample_magic_name.data(), 6U},
                .level = m + 1,
                .power = 200 + m * 50,
                .mp_cost = 10 + m * 5,
                .available = m < 8,
            });
        }
        hud_magic.magic_cursor = 2U;
        render::RgbaFramebuffer fb_magic;
        OL_CHECK(fb_magic.set_dimensions(640, 360, 3));
        fb_magic.clear({0x20U, 0x28U, 0x30U, 0xFFU});
        OL_CHECK(app::render_battle_hud(renderer, ui_renderer, indexed.palette(), hud_magic, fb_magic));
        write_rgba_ppm(out_dir / "1920x1080_battle_badge_magic_menu.ppm", fb_magic);

        // Also capture Nova 426x320@3 = 1278x960.
        render::RgbaFramebuffer fb_nova;
        OL_CHECK(fb_nova.set_dimensions(426, 320, 3));
        fb_nova.clear({0x20U, 0x28U, 0x30U, 0xFFU});
        OL_CHECK(app::render_battle_hud(renderer, ui_renderer, indexed.palette(), hud_view, fb_nova));
        write_rgba_ppm(out_dir / "426x320_battle_badge_longest.ppm", fb_nova);
    }
}

}  // namespace

void test_active_poison_one_hit_kill_and_assist_hint(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    using namespace openlegend::input::legacy_key;

    auto move_to_action = [](battle::BattleSession& session, const battle::BattlePlayerAction target) {
        const auto target_index = static_cast<std::size_t>(target);
        const auto& menu = session.player_action_menu();
        OL_CHECK(target_index < menu.available.size() && menu.available[target_index] == 1);
        const auto target_ordinal = static_cast<std::size_t>(std::count(
            menu.available.begin(),
            menu.available.begin() + static_cast<std::ptrdiff_t>(target_index),
            std::int16_t{1}));
        const auto current_action = [&session]() {
            std::size_t ord = 0U;
            for (std::size_t a = 0U; a < session.player_action_menu().available.size(); ++a) {
                if (session.player_action_menu().available[a] != 1) {
                    continue;
                }
                if (ord == session.player_action_menu().cursor) {
                    return a;
                }
                ++ord;
            }
            return std::size_t{0U};
        };
        const auto target_row = target_index / battle::kBattleActionMenuColumns;
        const auto target_col = target_index % battle::kBattleActionMenuColumns;
        for (int step = 0; step < 16 && session.player_action_menu().cursor != target_ordinal; ++step) {
            const auto cur = current_action();
            const auto cur_row = cur / battle::kBattleActionMenuColumns;
            const auto cur_col = cur % battle::kBattleActionMenuColumns;
            if (cur_row == target_row) {
                static_cast<void>(session.handle_key(kRight));
                continue;
            }
            const bool target_row_has_cur_col =
                target_row * battle::kBattleActionMenuColumns + cur_col < menu.available.size() &&
                menu.available[target_row * battle::kBattleActionMenuColumns + cur_col] == 1;
            if (target_row_has_cur_col) {
                if (session.handle_key(kDown) == battle::BattleSessionInputResult::ignored) {
                    static_cast<void>(session.handle_key(kRight));
                }
                continue;
            }
            const bool cur_row_has_target_col =
                cur_row * battle::kBattleActionMenuColumns + target_col < menu.available.size() &&
                menu.available[cur_row * battle::kBattleActionMenuColumns + target_col] == 1;
            if (cur_row_has_target_col) {
                static_cast<void>(session.handle_key(kRight));
                continue;
            }
            const auto before_row = cur_row;
            if (session.handle_key(kDown) == battle::BattleSessionInputResult::ignored ||
                current_action() / battle::kBattleActionMenuColumns == before_row) {
                static_cast<void>(session.handle_key(kRight));
            }
        }
        OL_CHECK(session.player_action_menu().cursor == target_ordinal);
    };

    // 1. Setup-level checks: normal poison, high anti_poison (poison==0), enemy poison, ally target, all-off parity.
    {
        auto r_on = make_runtime_ranger(baseline);
        auto r_off = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r_on);
        setup_two_side_battle_roles(r_off);
        r_on.roles[1U].use_poison = 80;
        r_off.roles[1U].use_poison = 80;
        r_on.roles[3U].hp = 321;
        r_on.roles[3U].maximum_hp = 500;
        r_on.roles[3U].poison = 10;
        r_on.roles[3U].anti_poison = 10;
        r_off.roles[3U].hp = 321;
        r_off.roles[3U].maximum_hp = 500;
        r_off.roles[3U].poison = 10;
        r_off.roles[3U].anti_poison = 10;

        battle::BattleData d_on{data_root, 4};
        battle::BattleData d_off{data_root, 4};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSetup s_on{d_on, r_on, nullptr, {}, 1, nullptr, assist};
        battle::BattleSetup s_off{d_off, r_off, nullptr, {}, 1, nullptr, {}};
        OL_CHECK(s_on.prepare_round() && s_off.prepare_round());

        const auto expected_poison = model::poison_application(
            r_on.roles[1U].use_poison, r_on.roles[3U].anti_poison, 4,
            r_on.roles[3U].poison, r_on.roles[3U].maximum_hp);
        OL_CHECK(expected_poison.has_value());

        const battle::BattlePathCoord enemy_pos{
            s_on.combatants()[1U].words[battle::combatant_word::x],
            s_on.combatants()[1U].words[battle::combatant_word::y]};
        const auto on_res = s_on.apply_poison_target(0U, enemy_pos);
        const auto off_res = s_off.apply_poison_target(0U, enemy_pos);
        OL_CHECK(on_res.has_value() && on_res->hit_count == 1 && on_res->effect_kind == 2);
        OL_CHECK(off_res.has_value() && off_res->hit_count == 1 && off_res->effect_kind == 2);
        // ON: enemy HP == 0, poison overflow == HP before, poison amount stays original.
        OL_CHECK(s_on.combatant_role(1U)->hp == 0);
        OL_CHECK(s_on.combatants()[1U].poison_overflow_damage == 321);
        OL_CHECK(s_on.combatants()[1U].damage_value == expected_poison->applied_amount);
        // Verify battle_render_plan emits red HP damage_text for poison_overflow_damage == 321.
        battle::BattleRenderState rs{};
        rs.damage_kind = 2;
        rs.damage_text_offset = 0;
        const auto plan = s_on.battle_render_plan(rs, {});
        OL_CHECK(plan.has_value());
        bool found_hp_damage_321 = false;
        for (const auto& cmd : plan->commands) {
            if (cmd.kind == battle::BattleRenderCommandKind::damage_text &&
                cmd.overlay_variant == -1 && cmd.value == 321) {
                found_hp_damage_321 = true;
                break;
            }
        }
        OL_CHECK(found_hp_damage_321);
        // OFF: unchanged upstream behavior.
        OL_CHECK(s_off.combatant_role(1U)->hp == std::max<std::int64_t>(321 - expected_poison->hp_damage, 0));
        OL_CHECK(s_off.combatants()[1U].poison_overflow_damage == expected_poison->hp_damage);

        // High anti_poison enemy (poison amount == 0, hp_damage == 0): STILL one-hit killed!
        s_on.combatant_role(1U)->hp = 222;
        s_on.combatant_role(1U)->anti_poison = 100;
        s_on.combatant_role(1U)->poison = 0;
        s_on.combatants()[1U].words[battle::combatant_word::occupancy_hidden] = 0;
        d_on.occupancy()[static_cast<std::size_t>(enemy_pos.y) * battle::kBattleExtent +
                         static_cast<std::size_t>(enemy_pos.x)] = 1;
        const auto high_res = s_on.apply_poison_value(0U, 1U);
        OL_CHECK(high_res.has_value() && *high_res == 0);
        OL_CHECK(s_on.combatant_role(1U)->hp == 0);
        OL_CHECK(s_on.combatants()[1U].poison_overflow_damage == 222);

        // Enemy poisoning ally does NOT trigger one-hit kill.
        const auto ally_hp_before = s_on.combatant_role(0U)->hp;
        OL_CHECK(s_on.apply_poison_value(1U, 0U).has_value());
        OL_CHECK(s_on.combatant_role(0U)->hp > 0 && s_on.combatant_role(0U)->hp <= ally_hp_before);

        // Same-side targeting is ignored.
        const battle::BattlePathCoord ally_pos{
            s_on.combatants()[0U].words[battle::combatant_word::x],
            s_on.combatants()[0U].words[battle::combatant_word::y]};
        const auto same_side = s_on.apply_poison_target(0U, ally_pos);
        OL_CHECK(same_side.has_value() && same_side->hit_count == 0);
        OL_CHECK(s_on.combatant_role(0U)->hp > 0);
    }

    // 2. Manual active poison through BattleSession -> animation completes -> reward_experience +1 only -> victory!
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.header.set_team_member(0U, model::CharacterId{1});
        for (std::size_t s = 1U; s < model::kTeamMemberCount; ++s) {
            r.header.set_team_member(s, model::CharacterId{-1});
        }
        r.roles[1U].speed = 90;
        r.roles[1U].use_poison = 90;
        r.roles[1U].physical_power = 80;
        r.roles[3U].speed = 20;
        r.roles[3U].hp = 400;
        r.roles[3U].maximum_hp = 500;
        r.roles[3U].anti_poison = 10;
        r.roles[3U].poison = 0;

        random::LegacyRandom rng{7U};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSession session{
            data_root, r, rng, 4, true, {}, nullptr, nullptr, nullptr, {}, 1, &baseline, -1, assist};
        render::IndexedFramebuffer fb{320, 200};
        if (session.phase() == battle::BattleSessionPhase::initial_fade_to_black) {
            OL_CHECK(session.finish_initial_fade_to_black());
        }
        std::uint32_t tick = 100U;
        for (int i = 0; i < 200 && session.phase() != battle::BattleSessionPhase::player_action; ++i) {
            const auto p = session.phase();
            if (p == battle::BattleSessionPhase::initial_present ||
                p == battle::BattleSessionPhase::initial_fade ||
                p == battle::BattleSessionPhase::actor_present ||
                p == battle::BattleSessionPhase::player_action_initial_present ||
                p == battle::BattleSessionPhase::player_action_return_present) {
                OL_CHECK(session.render(fb));
                tick += 2U;
                session.finish_presented_tick(tick);
            } else {
                tick += 2U;
                session.advance(tick);
            }
        }
        OL_CHECK(session.phase() == battle::BattleSessionPhase::player_action);
        // Move enemy adjacent to ally so poison range definitely covers it.
        const auto ax = session.setup().combatants()[0U].words[battle::combatant_word::x];
        const auto ay = session.setup().combatants()[0U].words[battle::combatant_word::y];
        const auto ex = session.setup().combatants()[1U].words[battle::combatant_word::x];
        const auto ey = session.setup().combatants()[1U].words[battle::combatant_word::y];
        const auto reward_before = session.setup().combatants()[0U].reward_experience;

        move_to_action(session, battle::BattlePlayerAction::use_poison);
        OL_CHECK(session.handle_key(kEnter) == battle::BattleSessionInputResult::action_selected);
        OL_CHECK(session.phase() == battle::BattleSessionPhase::player_targeting_select);
        while (session.cursor_presentations_before_input() > 0U) {
            OL_CHECK(session.render(fb));
            tick += 2U;
            session.finish_presented_tick(tick);
        }
        // Step cursor from ally toward enemy.
        for (int step = 0; step < 12; ++step) {
            const auto cur = session.render_state().primary_cursor;
            if (cur.x == ex && cur.y == ey) {
                break;
            }
            const auto key = cur.x < ex ? kRight : cur.x > ex ? kLeft : cur.y < ey ? kDown : kUp;
            static_cast<void>(session.handle_key(key));
            while (session.cursor_presentations_before_input() > 0U) {
                OL_CHECK(session.render(fb));
                tick += 2U;
                session.finish_presented_tick(tick);
            }
        }
        static_cast<void>(ax);
        static_cast<void>(ay);
        OL_CHECK(session.handle_key(kEnter) == battle::BattleSessionInputResult::cursor_selected);
        for (int i = 0; i < 400 && session.phase() != battle::BattleSessionPhase::battle_outcome; ++i) {
            const auto p = session.phase();
            if (p == battle::BattleSessionPhase::player_effect_prelude_present ||
                p == battle::BattleSessionPhase::player_magic_frame_present ||
                p == battle::BattleSessionPhase::player_damage_frame_present ||
                p == battle::BattleSessionPhase::player_action_return_present) {
                OL_CHECK(session.render(fb));
                tick += 2U;
                session.finish_presented_tick(tick);
            } else {
                tick += 2U;
                session.advance(tick);
            }
        }
        OL_CHECK(session.phase() == battle::BattleSessionPhase::battle_outcome);
        OL_CHECK(session.outcome() == battle::BattleOutcome::victory);
        OL_CHECK(session.setup().combatant_role(1U)->hp == 0);
        OL_CHECK(session.setup().combatants()[1U].words[battle::combatant_word::occupancy_hidden] == 1);
        OL_CHECK(session.setup().combatants()[0U].reward_experience == reward_before + 1);
    }

    // 3. Auto-battle active poison path through BattleSession -> victory.
    {
        auto r = make_runtime_ranger(baseline);
        setup_two_side_battle_roles(r);
        r.header.set_team_member(0U, model::CharacterId{1});
        for (std::size_t s = 1U; s < model::kTeamMemberCount; ++s) {
            r.header.set_team_member(s, model::CharacterId{-1});
        }
        r.roles[1U].speed = 90;
        r.roles[1U].use_poison = 95;
        r.roles[1U].attack = 10;
        r.roles[1U].physical_power = 80;
        r.roles[1U].magic_ids.fill(model::MagicId{0});
        r.roles[3U].speed = 20;
        r.roles[3U].hp = 400;
        r.roles[3U].maximum_hp = 500;
        r.roles[3U].anti_poison = 5;
        r.roles[3U].poison = 0;

        random::LegacyRandom rng{1U};
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        battle::BattleSession session{
            data_root, r, rng, 4, true, {}, nullptr, nullptr, nullptr, {}, 1, &baseline, -1, assist};
        render::IndexedFramebuffer fb{320, 200};
        if (session.phase() == battle::BattleSessionPhase::initial_fade_to_black) {
            OL_CHECK(session.finish_initial_fade_to_black());
        }
        std::uint32_t tick = 200U;
        for (int i = 0; i < 200 && session.phase() != battle::BattleSessionPhase::player_action; ++i) {
            const auto p = session.phase();
            if (p == battle::BattleSessionPhase::initial_present ||
                p == battle::BattleSessionPhase::initial_fade ||
                p == battle::BattleSessionPhase::actor_present ||
                p == battle::BattleSessionPhase::player_action_initial_present ||
                p == battle::BattleSessionPhase::player_action_return_present) {
                OL_CHECK(session.render(fb));
                tick += 2U;
                session.finish_presented_tick(tick);
            } else {
                tick += 2U;
                session.advance(tick);
            }
        }
        OL_CHECK(session.phase() == battle::BattleSessionPhase::player_action);
        move_to_action(session, battle::BattlePlayerAction::automatic);
        OL_CHECK(session.handle_key(kEnter) == battle::BattleSessionInputResult::action_selected);
        bool poison_hit_seen = false;
        for (int i = 0; i < 600 && session.phase() != battle::BattleSessionPhase::battle_outcome; ++i) {
            const auto p = session.phase();
            if (p == battle::BattleSessionPhase::ai_damage_frame_present &&
                session.render_state().damage_kind == 2) {
                poison_hit_seen = true;
            }
            if (p == battle::BattleSessionPhase::automatic_present ||
                p == battle::BattleSessionPhase::actor_present ||
                p == battle::BattleSessionPhase::player_action_return_present ||
                p == battle::BattleSessionPhase::ai_prelude_present ||
                p == battle::BattleSessionPhase::ai_movement_step_present ||
                p == battle::BattleSessionPhase::ai_effect_prelude_present ||
                p == battle::BattleSessionPhase::ai_magic_frame_present ||
                p == battle::BattleSessionPhase::ai_damage_frame_present ||
                p == battle::BattleSessionPhase::ai_attack_commit_present ||
                p == battle::BattleSessionPhase::ai_attack_level_present ||
                p == battle::BattleSessionPhase::ai_item_effect_present) {
                OL_CHECK(session.render(fb));
                tick += 2U;
                session.finish_presented_tick(tick);
            } else {
                tick += 2U;
                session.advance(tick);
            }
        }
        OL_CHECK(poison_hit_seen);
        OL_CHECK(session.phase() == battle::BattleSessionPhase::battle_outcome);
        OL_CHECK(session.outcome() == battle::BattleOutcome::victory);
        OL_CHECK(session.setup().combatant_role(1U)->hp == 0);
    }

    // 4. CheatMenuRenderer assist row 3 (一擊必殺) footer screenshot hook.
    {
        ui::CheatMenuController menu{};
        auto sample_r = make_runtime_ranger(baseline);
        model::BattleAssistConfig assist{};
        assist.one_hit_kill = true;
        menu.open(
            {ui::CheatPartyMemberEntry{.role_index = 1U, .name = u8"主角"}},
            0U,
            sample_r.roles[1U],
            0,
            false,
            {},
            {},
            {},
            assist);
        static_cast<void>(menu.handle_key(kPageUp));  // tab 0 -> tab 4 (assist)
        OL_CHECK(menu.tab() == ui::CheatMenuTab::assist);
        static_cast<void>(menu.handle_key(kDown));  // enter content row 0
        for (int i = 0; i < 3; ++i) {
            static_cast<void>(menu.handle_key(kDown));  // row 3 (一擊必殺)
        }
        OL_CHECK(menu.assist_cursor() == 3U);

        ui::ModernUiRenderer ui_renderer{data_root};
        OL_CHECK(ui_renderer.valid());
        ui::CheatMenuRenderer renderer{};
        const auto palette_file = data_root.read("MMAP.COL");
        OL_CHECK(static_cast<bool>(palette_file));
        const auto palette_parsed = resource::parse_vga_palette(palette_file.bytes);
        OL_CHECK(static_cast<bool>(palette_parsed));
        const auto& palette = palette_parsed.palette;

        render::RgbaFramebuffer fb_1080;
        OL_CHECK(fb_1080.set_dimensions(640, 360, 3));
        fb_1080.clear({0x10U, 0x16U, 0x1CU, 0xFFU});
        OL_CHECK(renderer.render(menu, text::YesNoPromptStyle::gamepad_ab,
            palette, ui_renderer, fb_1080));

        if (const char* dir = std::getenv("OPENLEGEND_BATTLE_FIXES_SCREENSHOT_DIR");
            dir != nullptr && dir[0] != '\0') {
            const std::filesystem::path out_dir{dir};
            write_rgba_ppm(out_dir / "1920x1080_cheat_assist_one_hit_kill.ppm", fb_1080);

            render::RgbaFramebuffer fb_nova;
            OL_CHECK(fb_nova.set_dimensions(426, 320, 3));
            fb_nova.clear({0x10U, 0x16U, 0x1CU, 0xFFU});
            OL_CHECK(renderer.render(menu, text::YesNoPromptStyle::gamepad_ab,
                palette, ui_renderer, fb_nova));
            write_rgba_ppm(out_dir / "426x320_cheat_assist_one_hit_kill.ppm", fb_nova);
        }
    }
}

int main() {
    const auto data_root = openlegend::resource::DataRoot{openlegend::test::game_data_root()};
    const auto baseline = load_baseline_ranger(data_root);
    test_config_helpers_and_all_off_parity(data_root, baseline);
    test_invincible_covers_all_sites(data_root, baseline);
    test_lock_mp_and_pp_and_out_of_battle_untouched(data_root, baseline);
    test_one_hit_kill_rules(data_root, baseline);
    test_active_poison_one_hit_kill_and_assist_hint(data_root, baseline);
    test_exp_multiplier_rules(data_root, baseline);
    test_badge_formatting_and_1080p_render(data_root, baseline);
    return openlegend::test::failures == 0 ? 0 : 1;
}
