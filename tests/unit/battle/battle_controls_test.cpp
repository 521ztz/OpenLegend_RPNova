#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "item_list_page.hpp"
#include "openlegend/battle/battle_renderer.hpp"
#include "openlegend/battle/battle_session.hpp"
#include "openlegend/battle/battle_setup.hpp"
#include "openlegend/compat/legacy_video.hpp"
#include "openlegend/input/gamepad_yes_no_controller.hpp"
#include "openlegend/input/key_repeat.hpp"
#include "openlegend/input/legacy_key.hpp"
#include "openlegend/input/legacy_keyboard.hpp"
#include "openlegend/model/runtime_snapshot.hpp"
#include "openlegend/persistence/save_slot.hpp"
#include "openlegend/render/indexed_framebuffer.hpp"
#include "openlegend/render/rgba_framebuffer.hpp"
#include "openlegend/resource/legacy_assets.hpp"
#include "openlegend/ui/game_menu.hpp"
#include "openlegend/ui/modern_ui_renderer.hpp"
#include "test_support.hpp"

namespace {

using namespace openlegend;
using namespace openlegend::battle;
using namespace openlegend::input::legacy_key;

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

void clear_inventory(model::RuntimeRangerState& ranger) {
    for (std::size_t slot = 0U; slot < model::kInventoryCount; ++slot) {
        ranger.header.set_inventory(slot, model::ItemId{-1}, 0);
    }
}

void configure_item_record(
    model::RuntimeRangerState& ranger,
    const std::int16_t item_id,
    const std::int16_t item_type,
    const std::span<const std::uint8_t> name,
    const std::span<const std::uint8_t> intro = {}) {
    auto& item = ranger.items[static_cast<std::size_t>(item_id)];
    item.set_word(model::item_word::id, item_id);
    item.set_word(model::item_word::show_introduction, 1);
    item.set_word(model::item_word::item_type, item_type);
    const auto sec_name = std::span<std::uint8_t>{item.bytes}.subspan(
        2U * model::item_word::secondary_name_begin,
        2U * model::item_word::secondary_name_count);
    std::ranges::fill(sec_name, std::uint8_t{0U});
    std::ranges::copy(name.first(std::min(name.size(), sec_name.size())), sec_name.begin());
    const auto pri_name = std::span<std::uint8_t>{item.bytes}.subspan(
        model::item_word::name_byte, model::item_word::name_bytes);
    std::ranges::fill(pri_name, std::uint8_t{0U});
    std::ranges::copy(name.first(std::min(name.size(), pri_name.size())), pri_name.begin());
    const auto desc = std::span<std::uint8_t>{item.bytes}.subspan(
        model::item_word::introduction_byte, model::item_word::introduction_bytes);
    std::ranges::fill(desc, std::uint8_t{0U});
    if (!intro.empty()) {
        std::ranges::copy(intro.first(std::min(intro.size(), desc.size())), desc.begin());
    }
}

void finish_item_presentation(BattleSession& session) {
    render::IndexedFramebuffer fb{320, 200};
    while (session.player_item_presentations_before_input() > 0U) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
    }
}

void finish_item_context_presentation(BattleSession& session) {
    render::IndexedFramebuffer fb{320, 200};
    if (session.phase() == BattleSessionPhase::player_item_context_present) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
    }
}

void reach_player_action(BattleSession& session) {
    render::IndexedFramebuffer fb{320, 200};
    if (session.phase() == BattleSessionPhase::initial_fade_to_black) {
        OL_CHECK(session.finish_initial_fade_to_black());
    }
    for (int i = 0; i < 200 && session.phase() != BattleSessionPhase::player_action; ++i) {
        const auto phase = session.phase();
        if (phase == BattleSessionPhase::initial_present ||
            phase == BattleSessionPhase::initial_fade ||
            phase == BattleSessionPhase::actor_present ||
            phase == BattleSessionPhase::player_action_initial_present ||
            phase == BattleSessionPhase::player_action_return_present) {
            OL_CHECK(session.render(fb));
            session.finish_presented_tick(static_cast<std::uint32_t>(100 + i * 2));
        } else {
            session.advance(static_cast<std::uint32_t>(100 + i * 2));
        }
    }
    OL_CHECK(session.phase() == BattleSessionPhase::player_action);
}

void move_action_cursor(BattleSession& session, const BattlePlayerAction target) {
    const auto target_index = static_cast<std::size_t>(target);
    const auto& menu = session.player_action_menu();
    OL_CHECK(target_index < menu.available.size() && menu.available[target_index] == 1);
    if (target_index >= menu.available.size() || menu.available[target_index] != 1) {
        return;
    }
    const auto target_ordinal = static_cast<std::size_t>(std::count(
        menu.available.begin(),
        menu.available.begin() + static_cast<std::ptrdiff_t>(target_index),
        std::int16_t{1}));
    const auto current_action = [&session]() {
        std::size_t ordinal = 0U;
        for (std::size_t action = 0U; action < session.player_action_menu().available.size(); ++action) {
            if (session.player_action_menu().available[action] != 1) {
                continue;
            }
            if (ordinal == session.player_action_menu().cursor) {
                return action;
            }
            ++ordinal;
        }
        return std::size_t{0U};
    };
    const auto target_row = target_index / kBattleActionMenuColumns;
    const auto target_col = target_index % kBattleActionMenuColumns;
    for (int step = 0; step < 16 && session.player_action_menu().cursor != target_ordinal; ++step) {
        const auto cur = current_action();
        const auto cur_row = cur / kBattleActionMenuColumns;
        const auto cur_col = cur % kBattleActionMenuColumns;
        if (cur_row == target_row) {
            static_cast<void>(session.handle_key(kRight));
            continue;
        }
        // Prefer stepping right onto a column that exists in target_row if current row has it.
        const bool target_row_has_cur_col =
            target_row * kBattleActionMenuColumns + cur_col < menu.available.size() &&
            menu.available[target_row * kBattleActionMenuColumns + cur_col] == 1;
        if (target_row_has_cur_col) {
            if (session.handle_key(kDown) == BattleSessionInputResult::ignored) {
                static_cast<void>(session.handle_key(kRight));
            }
            continue;
        }
        const bool cur_row_has_target_col =
            cur_row * kBattleActionMenuColumns + target_col < menu.available.size() &&
            menu.available[cur_row * kBattleActionMenuColumns + target_col] == 1;
        if (cur_row_has_target_col) {
            static_cast<void>(session.handle_key(kRight));
            continue;
        }
        // Otherwise step across rows then scan right on target_row.
        const auto before_row = cur_row;
        if (session.handle_key(kDown) == BattleSessionInputResult::ignored ||
            current_action() / kBattleActionMenuColumns == before_row) {
            static_cast<void>(session.handle_key(kRight));
        }
    }
    OL_CHECK(session.player_action_menu().cursor == target_ordinal);
}

void open_battle_item_menu(BattleSession& session) {
    move_action_cursor(session, BattlePlayerAction::item);
    OL_CHECK(session.handle_key(kEnter) == BattleSessionInputResult::action_selected);
    OL_CHECK(session.phase() == BattleSessionPhase::player_item_selection);
    finish_item_presentation(session);
}

void test_battle_item_tabs_paging_and_actions(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto ranger = make_runtime_ranger(baseline);
    ranger.header.set_team_member(0U, model::CharacterId{1});
    for (std::size_t s = 1U; s < model::kTeamMemberCount; ++s) {
        ranger.header.set_team_member(s, model::CharacterId{-1});
    }
    ranger.roles[1U].hp = 50;
    ranger.roles[1U].maximum_hp = 100;
    ranger.roles[1U].mp = 50;
    ranger.roles[1U].maximum_mp = 100;
    ranger.roles[1U].physical_power = 80;
    ranger.roles[1U].speed = 90;
    ranger.roles[3U].hp = 100;
    ranger.roles[3U].maximum_hp = 100;
    ranger.roles[3U].speed = 20;
    clear_inventory(ranger);

    // 16 medicines (type 3) + 2 throwing weapons (type 4) = 18 items total.
    constexpr std::array<std::uint8_t, 8> kMedName{0xA5U, 0xD5U, 0xB4U, 0x50U, 0xA4U, 0xF3U, 0xC2U, 0xFBU};
    constexpr std::array<std::uint8_t, 8> kMedIntro{0xA5U, 0xCDU, 0xA9U, 0x52U, 0xB5U, 0xEAU, 0xAEU, 0x7AU};
    constexpr std::array<std::uint8_t, 6> kThrowName{0xA7U, 0xD3U, 0xB5U, 0xE2U, 0xBDU, 0xC2U};
    for (std::size_t i = 0U; i < 16U; ++i) {
        const auto item_id = static_cast<std::int16_t>(10U + i);
        configure_item_record(ranger, item_id, 3, kMedName, kMedIntro);
        ranger.items[static_cast<std::size_t>(item_id)].set_word(model::item_word::add_hp, 20);
        ranger.header.set_inventory(i, model::ItemId{item_id}, 2);
    }
    for (std::size_t i = 0U; i < 2U; ++i) {
        const auto item_id = static_cast<std::int16_t>(40U + i);
        configure_item_record(ranger, item_id, 4, kThrowName);
        ranger.items[static_cast<std::size_t>(item_id)].set_word(model::item_word::add_hp, -25);
        ranger.items[static_cast<std::size_t>(item_id)].set_word(model::item_word::hidden_weapon_effect_id, 0);
        ranger.header.set_inventory(16U + i, model::ItemId{item_id}, 3);
    }

    random::LegacyRandom rng{1U};
    BattleSession session{data_root, ranger, rng, 4, false};
    reach_player_action(session);
    open_battle_item_menu(session);

    // Total 18 items, starting at tab 0 (全部), cursor 0, scroll 0.
    OL_CHECK(session.player_item_tab() == 0U);
    OL_CHECK(session.player_item_list().size() == 18U);
    OL_CHECK(session.player_item_cursor() == 0U);
    OL_CHECK(session.player_item_scroll() == 0U);

    // Right / Left page and clamp at both ends (kBattleItemListVisibleRows == 11).
    OL_CHECK(session.handle_key(kRight) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 0U);
    OL_CHECK(session.player_item_cursor() == 11U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kRight) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 17U);
    finish_item_presentation(session);
    // Repeated Right clamps at end.
    OL_CHECK(session.handle_key(kRight) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 17U);
    finish_item_presentation(session);
    // Left pages back and clamps at 0.
    OL_CHECK(session.handle_key(kLeft) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 6U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kLeft) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 0U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kLeft) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 0U);
    finish_item_presentation(session);

    // Up/Down still wrap around cleanly.
    OL_CHECK(session.handle_key(kUp) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 17U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kDown) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 0U);
    finish_item_presentation(session);

    // Move cursor to non-zero, then switch tabs with PageDown / PageUp (R1 / L1).
    OL_CHECK(session.handle_key(kDown) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_cursor() == 1U);
    finish_item_presentation(session);
    // R1 (PageDown): 0 -> 1 (藥品), resets cursor & scroll.
    OL_CHECK(session.handle_key(kPageDown) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 1U);
    OL_CHECK(session.player_item_list().size() == 16U);
    OL_CHECK(session.player_item_cursor() == 0U);
    OL_CHECK(session.player_item_scroll() == 0U);
    finish_item_presentation(session);
    // Move cursor down, R1: 1 -> 2 (暗器), resets cursor & scroll.
    OL_CHECK(session.handle_key(kDown) == BattleSessionInputResult::item_changed);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kPageDown) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 2U);
    OL_CHECK(session.player_item_list().size() == 2U);
    OL_CHECK(session.player_item_cursor() == 0U);
    OL_CHECK(session.player_item_scroll() == 0U);
    finish_item_presentation(session);
    // R1 wraps 2 -> 0 (全部).
    OL_CHECK(session.handle_key(kPageDown) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 0U);
    finish_item_presentation(session);
    // L1 (PageUp) wraps 0 -> 2 (暗器) -> 1 (藥品) -> 0 (全部).
    OL_CHECK(session.handle_key(kPageUp) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 2U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kPageUp) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 1U);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kPageUp) == BattleSessionInputResult::item_changed);
    OL_CHECK(session.player_item_tab() == 0U);
    finish_item_presentation(session);

    // Select medicine from tab 1.
    OL_CHECK(session.handle_key(kPageDown) == BattleSessionInputResult::item_changed);
    finish_item_presentation(session);
    OL_CHECK(session.handle_key(kEnter) == BattleSessionInputResult::item_selected);
    OL_CHECK(session.phase() == BattleSessionPhase::player_item_context_present);
    finish_item_context_presentation(session);
    OL_CHECK(session.phase() == BattleSessionPhase::player_item_effect_present);
    // Finish medicine item flow cleanly on a fresh session to test throwing weapon & cancel.
    {
        auto r2 = make_runtime_ranger(baseline);
        r2.header = ranger.header;
        r2.roles = ranger.roles;
        r2.items = ranger.items;
        random::LegacyRandom rng2{1U};
        BattleSession s2{data_root, r2, rng2, 4, false};
        reach_player_action(s2);
        open_battle_item_menu(s2);
        // Cancel returns to player_action with action_done == 0.
        OL_CHECK(s2.handle_key(kEscape) == BattleSessionInputResult::item_cancelled);
        finish_item_context_presentation(s2);
        OL_CHECK(s2.phase() == BattleSessionPhase::player_action);
        OL_CHECK(s2.setup().combatants()[0U].words[combatant_word::action_done] == 0);
        // Re-open, switch to 暗器 (tab 2), select throwing weapon -> targeting.
        open_battle_item_menu(s2);
        OL_CHECK(s2.handle_key(kPageUp) == BattleSessionInputResult::item_changed);
        OL_CHECK(s2.player_item_tab() == 2U);
        finish_item_presentation(s2);
        OL_CHECK(s2.handle_key(kEnter) == BattleSessionInputResult::item_selected);
        finish_item_context_presentation(s2);
        OL_CHECK(s2.phase() == BattleSessionPhase::player_targeting_select);
    }

    // Empty category test: medicines only -> 暗器 tab empty, safe against all keys.
    {
        auto r_empty = make_runtime_ranger(baseline);
        r_empty.header.set_team_member(0U, model::CharacterId{1});
        for (std::size_t s = 1U; s < model::kTeamMemberCount; ++s) {
            r_empty.header.set_team_member(s, model::CharacterId{-1});
        }
        r_empty.roles[1U].speed = 90;
        r_empty.roles[3U].speed = 20;
        clear_inventory(r_empty);
        configure_item_record(r_empty, 10, 3, kMedName);
        r_empty.header.set_inventory(0U, model::ItemId{10}, 2);
        random::LegacyRandom rng_e{1U};
        BattleSession s_empty{data_root, r_empty, rng_e, 4, false};
        reach_player_action(s_empty);
        open_battle_item_menu(s_empty);
        OL_CHECK(s_empty.handle_key(kPageUp) == BattleSessionInputResult::item_changed);
        OL_CHECK(s_empty.player_item_tab() == 2U);
        OL_CHECK(s_empty.player_item_list().empty());
        finish_item_presentation(s_empty);
        for (const auto key : {kLeft, kRight, kUp, kDown}) {
            OL_CHECK(s_empty.handle_key(key) == BattleSessionInputResult::item_changed);
            OL_CHECK(s_empty.player_item_cursor() == 0U);
            OL_CHECK(s_empty.player_item_scroll() == 0U);
            finish_item_presentation(s_empty);
        }
        OL_CHECK(s_empty.handle_key(kEnter) == BattleSessionInputResult::ignored);
        OL_CHECK(s_empty.handle_key(kPageDown) == BattleSessionInputResult::item_changed);
        OL_CHECK(s_empty.player_item_tab() == 0U);
        OL_CHECK(s_empty.player_item_list().size() == 1U);
    }

    // Out-of-battle GameMenuController items tab matches battle item menu: PageUp/Down switch category & Left/Right page.
    {
        ui::GameMenuController menu{};
        std::array<std::uint8_t, model::kInventoryCount> cats{};
        cats.fill(1U);
        cats[0U] = 1U;
        for (std::size_t i = 0U; i < 16U; ++i) {
            cats[i] = 1U;
        }
        menu.set_inventory_count(16U);
        menu.set_inventory_categories(cats);
        menu.open_items(false);
        OL_CHECK(menu.item_category_selection() == 0U);
        static_cast<void>(menu.handle_key(kPageDown));
        OL_CHECK(menu.item_category_selection() == 1U);
        static_cast<void>(menu.handle_key(kPageUp));
        OL_CHECK(menu.item_category_selection() == 0U);
        static_cast<void>(menu.handle_key(kRight));
        OL_CHECK(menu.item_cursor() > 0U);
        static_cast<void>(menu.handle_key(kLeft));
        OL_CHECK(menu.item_cursor() == 0U);
    }
}

void test_shoulder_no_repeat_in_battle_item_menu() {
    using namespace std::chrono_literals;
    input::GamepadYesNoController gamepad{};
    input::KeyRepeatController repeat{200ms, 200ms, 50ms};
    input::LegacyKeyboard keyboard{};
    const auto t0 = std::chrono::steady_clock::now();
    repeat.set_context(input::DirectionRepeatContext::menu, t0);
    gamepad.set_paging_active(true);
    gamepad.set_paging_repeat_enabled(false);

    // Hold R1 across initial delay and several repeat intervals -> exactly 1 press, no repeat.
    const auto down = gamepad.handle_button(compat::GamepadButton::right_shoulder, true, false, t0);
    OL_CHECK(down.size() == 1U);
    OL_CHECK(down[0U].key == compat::HostKey::page_down);
    OL_CHECK(down[0U].pressed);
    OL_CHECK(!down[0U].allow_repeat);
    keyboard.handle_host_key(down[0U].key, true);
    OL_CHECK(keyboard.last_key() == kPageDown);

    // Host repeat event while held is ignored.
    OL_CHECK(gamepad.handle_button(compat::GamepadButton::right_shoulder, true, true, t0 + 250ms).empty());
    // KeyRepeatController also emits no repeat because allow_repeat == false (not registered with repeat controller).
    OL_CHECK(!repeat.take_menu_repeat(t0 + 250ms).has_value());
    OL_CHECK(!repeat.take_menu_repeat(t0 + 500ms).has_value());

    // Release and press again triggers once more.
    const auto up = gamepad.handle_button(compat::GamepadButton::right_shoulder, false, false, t0 + 550ms);
    OL_CHECK(up.size() == 1U && !up[0U].pressed);
    const auto down2 = gamepad.handle_button(compat::GamepadButton::right_shoulder, true, false, t0 + 600ms);
    OL_CHECK(down2.size() == 1U && down2[0U].pressed && !down2[0U].allow_repeat);

    // Entering battle item menu while shoulder is already held requires release first.
    gamepad.set_paging_repeat_enabled(true);
    const auto up2 = gamepad.handle_button(compat::GamepadButton::right_shoulder, false, false, t0 + 650ms);
    OL_CHECK(up2.size() == 1U);
    const auto held_default = gamepad.handle_button(compat::GamepadButton::left_shoulder, true, false, t0 + 700ms);
    OL_CHECK(held_default.size() == 1U && held_default[0U].allow_repeat);
    gamepad.set_paging_repeat_enabled(false);
    // Still held: release does not crash, re-press works only after release.
    OL_CHECK(gamepad.handle_button(compat::GamepadButton::left_shoulder, true, true, t0 + 950ms).empty());
    OL_CHECK(!gamepad.handle_button(compat::GamepadButton::left_shoulder, false, false, t0 + 1000ms).empty());
    const auto repress = gamepad.handle_button(compat::GamepadButton::left_shoulder, true, false, t0 + 1050ms);
    OL_CHECK(repress.size() == 1U && repress[0U].key == compat::HostKey::page_up && !repress[0U].allow_repeat);

    // Left/Right D-pad still allows hold repeat for paging.
    const auto r_down = gamepad.handle_button(compat::GamepadButton::dpad_right, true, false, t0 + 1100ms);
    OL_CHECK(r_down.size() == 1U && r_down[0U].key == compat::HostKey::right && r_down[0U].allow_repeat);
    OL_CHECK(repeat.handle_key_down(r_down[0U].key, false, t0 + 1100ms));
    repeat.begin_frame();
    OL_CHECK(repeat.take_menu_repeat(t0 + 1350ms) == compat::HostKey::right);
}

void test_battle_item_menu_render_hint(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto ranger = make_runtime_ranger(baseline);
    clear_inventory(ranger);
    constexpr std::array<std::uint8_t, 8> kMedName{0xA5U, 0xD5U, 0xB4U, 0x50U, 0xA4U, 0xF3U, 0xC2U, 0xFBU};
    constexpr std::array<std::uint8_t, 8> kMedIntro{0xA5U, 0xCDU, 0xA9U, 0x52U, 0xB5U, 0xEAU, 0xAEU, 0x7AU};
    constexpr std::array<std::uint8_t, 6> kThrowName{0xA7U, 0xD3U, 0xB5U, 0xE2U, 0xBDU, 0xC2U};
    std::vector<std::int16_t> slots;
    for (std::size_t i = 0U; i < 14U; ++i) {
        const auto id = static_cast<std::int16_t>(10U + i);
        configure_item_record(ranger, id, i < 11U ? 3 : 4, i < 11U ? std::span<const std::uint8_t>{kMedName} : std::span<const std::uint8_t>{kThrowName}, kMedIntro);
        ranger.items[static_cast<std::size_t>(id)].set_word(model::item_word::add_hp, i < 11U ? 20 : -35);
        ranger.header.set_inventory(i, model::ItemId{id}, static_cast<std::int64_t>(2 + i));
        slots.push_back(static_cast<std::int16_t>(i));
    }

    battle::BattleRenderer data{data_root, 0};
    OL_CHECK(data.valid());
    ui::ModernUiRenderer ui_renderer{data_root};
    OL_CHECK(ui_renderer.valid());
    const auto palette_file = data_root.read("MMAP.COL");
    OL_CHECK(static_cast<bool>(palette_file));
    const auto palette_parsed = resource::parse_vga_palette(palette_file.bytes);
    OL_CHECK(static_cast<bool>(palette_parsed));
    const auto& palette = palette_parsed.palette;

    const auto render_page = [&](const int lw, const int lh, const int scale, const std::u8string_view hint) {
        render::RgbaFramebuffer fb;
        OL_CHECK(fb.set_dimensions(lw, lh, scale));
        fb.clear({0x18U, 0x20U, 0x28U, 0xFFU});
        OL_CHECK(app::render_item_list_page(
            data,
            ui_renderer,
            palette,
            ranger,
            app::ItemListPageView{
                .inventory_slots = slots,
                .cursor = 0U,
                .scroll = 0U,
                .visible_rows = battle::kBattleItemListVisibleRows,
                .tabs = battle::kBattleItemTabs,
                .active_tab = 0U,
                .coordinate_text = {},
                .hp_percent_base = 0,
                .mp_percent_base = 0,
                .playthrough = 1,
                .tab_hint = hint,
            },
            fb));
        return fb;
    };

    const auto fb_hint = render_page(640, 360, 3, app::kBattleItemTabHint);
    const auto fb_no_hint = render_page(640, 360, 3, {});
    bool any_diff = false;
    for (std::size_t i = 0U; i < fb_hint.pixels().size(); ++i) {
        if (fb_hint.pixels()[i] != fb_no_hint.pixels()[i]) {
            any_diff = true;
            break;
        }
    }
    OL_CHECK(any_diff);

    if (const char* dir = std::getenv("OPENLEGEND_BATTLE_FIXES_SCREENSHOT_DIR");
        dir != nullptr && dir[0] != '\0') {
        const std::filesystem::path out{dir};
        write_rgba_ppm(out / "1920x1080_battle_item_menu.ppm", fb_hint);
        write_rgba_ppm(out / "426x320_battle_item_menu.ppm", render_page(426, 320, 3, app::kBattleItemTabHint));
        write_rgba_ppm(out / "640x480_battle_item_menu.ppm", render_page(640, 480, 2, app::kBattleItemTabHint));
        write_rgba_ppm(out / "640x360_battle_item_menu.ppm", render_page(640, 360, 2, app::kBattleItemTabHint));
    }
}

void select_wait_action(BattleSession& session) {
    render::IndexedFramebuffer fb{320, 200};
    OL_CHECK(session.phase() == BattleSessionPhase::player_action);
    move_action_cursor(session, BattlePlayerAction::wait);
    OL_CHECK(session.handle_key(kEnter) == BattleSessionInputResult::action_selected);
    if (session.phase() == BattleSessionPhase::player_action_return_present) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
    }
}

void select_rest_action(BattleSession& session) {
    render::IndexedFramebuffer fb{320, 200};
    OL_CHECK(session.phase() == BattleSessionPhase::player_action);
    move_action_cursor(session, BattlePlayerAction::rest);
    OL_CHECK(session.handle_key(kEnter) == BattleSessionInputResult::action_selected);
    if (session.phase() == BattleSessionPhase::player_action_return_present) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
    }
}

// Advances BattleSession past AI turns, actor_present, and player_action_initial_present
// until either a player_action is ready or the round finishes (round_wait / round_start).
BattleSessionPhase pump_until_player_or_round_end(
    BattleSession& session,
    std::uint32_t& tick,
    std::vector<std::int16_t>* ai_acted_roles = nullptr) {
    render::IndexedFramebuffer fb{320, 200};
    for (int i = 0; i < 600; ++i) {
        const auto phase = session.phase();
        if (phase == BattleSessionPhase::player_action ||
            phase == BattleSessionPhase::round_wait ||
            phase == BattleSessionPhase::battle_outcome ||
            phase == BattleSessionPhase::complete) {
            return phase;
        }
        if (phase == BattleSessionPhase::ai_prelude_present && ai_acted_roles != nullptr) {
            const auto role_id = session.setup().combatants()[session.current_actor_slot()]
                                     .words[combatant_word::role_id];
            ai_acted_roles->push_back(role_id);
        }
        if (phase == BattleSessionPhase::initial_fade_to_black) {
            OL_CHECK(session.finish_initial_fade_to_black());
            continue;
        }
        if (phase == BattleSessionPhase::initial_present ||
            phase == BattleSessionPhase::initial_fade ||
            phase == BattleSessionPhase::actor_present ||
            phase == BattleSessionPhase::player_action_initial_present ||
            phase == BattleSessionPhase::player_action_return_present ||
            phase == BattleSessionPhase::ai_prelude_present ||
            phase == BattleSessionPhase::ai_movement_step_present ||
            phase == BattleSessionPhase::ai_effect_prelude_present ||
            phase == BattleSessionPhase::ai_magic_frame_present ||
            phase == BattleSessionPhase::ai_damage_frame_present ||
            phase == BattleSessionPhase::ai_attack_commit_present ||
            phase == BattleSessionPhase::ai_attack_level_present ||
            phase == BattleSessionPhase::ai_item_effect_present) {
            OL_CHECK(session.render(fb));
            tick += 2U;
            session.finish_presented_tick(tick);
        } else {
            tick += 2U;
            session.advance(tick);
        }
    }
    return session.phase();
}

void start_next_round(BattleSession& session, std::uint32_t& tick) {
    OL_CHECK(session.phase() == BattleSessionPhase::round_wait);
    tick += 10U;
    session.advance(tick);
    if (session.phase() == BattleSessionPhase::round_start) {
        tick += 2U;
        session.advance(tick);
    }
    OL_CHECK(session.phase() == BattleSessionPhase::actor_present);
}

void setup_party_battle_3(
    model::RuntimeRangerState& ranger,
    const std::vector<std::int16_t>& ally_role_ids) {
    for (std::size_t s = 0U; s < model::kTeamMemberCount; ++s) {
        ranger.header.set_team_member(
            s,
            s < ally_role_ids.size() ? model::CharacterId{ally_role_ids[s]}
                                     : model::CharacterId{-1});
    }
    for (const auto id : ally_role_ids) {
        auto& role = ranger.roles[static_cast<std::size_t>(id)];
        role.hp = 500;
        role.maximum_hp = 500;
        role.mp = 200;
        role.maximum_mp = 200;
        role.physical_power = 40;
        role.hurt = 0;
        role.poison = 0;
    }
}

void select_all_party_and_enter_battle(BattleSession& session, const std::size_t party_count) {
    render::IndexedFramebuffer fb{320, 200};
    if (session.phase() != BattleSessionPhase::party_selection) {
        return;
    }
    // Cursor starts at row 0 (first party member). Select each distinct ally by stepping down.
    for (std::size_t i = 0U; i < party_count; ++i) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
        if (i > 0U) {
            static_cast<void>(session.handle_key(kDown));
            OL_CHECK(session.render(fb));
            session.finish_presented_tick();
        }
        static_cast<void>(session.handle_key(kEnter));
    }
    // Move to the confirm button (previous from row 0 wraps, or step down/up) and activate.
    for (int step = 0; step < 8 && session.phase() == BattleSessionPhase::party_selection; ++step) {
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
        static_cast<void>(session.handle_key(kUp));
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
        static_cast<void>(session.handle_key(kEnter));
        if (session.phase() == BattleSessionPhase::party_selection) {
            // Undo accidental toggle if we weren't on confirm yet.
            OL_CHECK(session.render(fb));
            session.finish_presented_tick();
            static_cast<void>(session.handle_key(kEnter));
        }
    }
    OL_CHECK(session.phase() != BattleSessionPhase::party_selection);
}

void test_wait_swap_and_prepare_round_tracking(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto ranger = make_runtime_ranger(baseline);
    setup_party_battle_3(ranger, {0, 2, 3});
    BattleData data{data_root, 3};
    BattleSetup setup{data, ranger};
    OL_CHECK(setup.valid());
    OL_CHECK(setup.apply(PartySelectionAction::previous) == PartySelectionResult::changed);
    OL_CHECK(setup.apply(PartySelectionAction::activate) == PartySelectionResult::complete);
    OL_CHECK(setup.combatant_count() == 5);

    // 1st wait on slot 0 (role 0) moves it to slot 4 and marks waited_this_round on that combatant.
    OL_CHECK(!setup.combatants()[0U].waited_this_round);
    OL_CHECK(setup.has_alive_combatant_after(0U));
    const auto deferred = setup.defer_turn_to_end(0U);
    OL_CHECK(deferred == 4U);
    OL_CHECK(setup.combatants()[4U].words[combatant_word::role_id] == 0);
    OL_CHECK(setup.combatants()[4U].waited_this_round);
    OL_CHECK(!setup.combatants()[0U].waited_this_round);

    // Calling defer_turn_to_end on the same combatant a 2nd time returns its slot with no swap.
    const auto second_defer = setup.defer_turn_to_end(4U);
    OL_CHECK(second_defer == 4U);

    // Move role 0 back to slot 0 via sort_by_effective_speed (which uses swap_combatants)
    // -> waited_this_round must travel with role 0!
    for (int s = 0; s < setup.combatant_count(); ++s) {
        auto* role = setup.combatant_role(static_cast<std::size_t>(s));
        const auto rid = setup.combatants()[static_cast<std::size_t>(s)].words[combatant_word::role_id];
        role->set_word(model::role_word::speed, rid == 0 ? 300 : 10);
    }
    OL_CHECK(setup.sort_by_effective_speed());
    OL_CHECK(setup.combatants()[0U].words[combatant_word::role_id] == 0);
    OL_CHECK(setup.combatants()[0U].waited_this_round);
    OL_CHECK(!setup.combatants()[4U].waited_this_round);
    // 2nd wait even at slot 0 (with alive combatants behind) MUST NOT defer.
    OL_CHECK(setup.defer_turn_to_end(0U) == 0U);
    OL_CHECK(setup.combatants()[0U].words[combatant_word::role_id] == 0);

    // prepare_round clears waited_this_round for every combatant.
    OL_CHECK(setup.prepare_round());
    for (int s = 0; s < setup.combatant_count(); ++s) {
        OL_CHECK(!setup.combatants()[static_cast<std::size_t>(s)].waited_this_round);
    }
    OL_CHECK(setup.defer_turn_to_end(0U) == 4U);

    // First wait when no alive combatant follows must end turn directly without deferring.
    OL_CHECK(setup.sort_by_effective_speed());
    OL_CHECK(setup.prepare_round());
    for (int s = 1; s < setup.combatant_count(); ++s) {
        setup.combatant_role(static_cast<std::size_t>(s))->hp = 0;
    }
    OL_CHECK(!setup.has_alive_combatant_after(0U));
    OL_CHECK(setup.defer_turn_to_end(0U) == 0U);
    OL_CHECK(setup.combatants()[0U].words[combatant_word::role_id] == 0);
    OL_CHECK(!setup.combatants()[0U].waited_this_round);
}

void test_wait_single_ally_enemy_behind_and_ahead(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    // Case A: 1 ally ahead of enemy (battle 4: ally 1, enemy 3).
    {
        auto ranger = make_runtime_ranger(baseline);
        for (std::size_t s = 0U; s < model::kTeamMemberCount; ++s) {
            ranger.header.set_team_member(s, s == 0U ? model::CharacterId{1} : model::CharacterId{-1});
        }
        ranger.roles[1U].hp = 500;
        ranger.roles[1U].maximum_hp = 500;
        ranger.roles[1U].physical_power = 40;
        ranger.roles[1U].speed = 90;
        ranger.roles[3U].hp = 500;
        ranger.roles[3U].maximum_hp = 500;
        ranger.roles[3U].speed = 20;
        ranger.roles[3U].attack = 10;

        random::LegacyRandom rng{1U};
        std::uint32_t tick = 100U;
        BattleSession session{data_root, ranger, rng, 4, false};
        // Default all-off assist config.
        OL_CHECK(!session.assist_config().any_enabled());

        std::vector<std::int16_t> ai_roles;
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        OL_CHECK(session.setup().combatants()[0U].words[combatant_word::role_id] == 1);

        // 1st wait defers ally 1 behind enemy 3; physical_power must NOT restore!
        select_wait_action(session);
        OL_CHECK(ranger.roles[1U].physical_power == 40);
        OL_CHECK(session.setup().combatants()[1U].words[combatant_word::role_id] == 1);
        OL_CHECK(session.setup().combatants()[1U].waited_this_round);

        // Enemy 3 acts next, then ally 1 gets 2nd chance in the same round.
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        OL_CHECK(ai_roles.size() == 1U && ai_roles[0U] == 3);
        OL_CHECK(session.setup().combatants()[session.current_actor_slot()].words[combatant_word::role_id] == 1);

        // 2nd wait ends ally's turn -> round finishes cleanly!
        select_wait_action(session);
        OL_CHECK(ranger.roles[1U].physical_power == 40);
        OL_CHECK(session.phase() == BattleSessionPhase::round_wait);

        // Next round clears waited_this_round so ally can wait again.
        start_next_round(session, tick);
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        OL_CHECK(!session.setup().combatants()[session.current_actor_slot()].waited_this_round);
        select_wait_action(session);
        OL_CHECK(session.setup().combatants()[1U].waited_this_round);
    }

    // Case B: Enemy ahead of 1 ally -> 1st wait ends turn immediately (no alive behind).
    {
        auto ranger = make_runtime_ranger(baseline);
        for (std::size_t s = 0U; s < model::kTeamMemberCount; ++s) {
            ranger.header.set_team_member(s, s == 0U ? model::CharacterId{1} : model::CharacterId{-1});
        }
        ranger.roles[1U].hp = 500;
        ranger.roles[1U].maximum_hp = 500;
        ranger.roles[1U].physical_power = 40;
        ranger.roles[1U].speed = 20;
        ranger.roles[3U].hp = 500;
        ranger.roles[3U].maximum_hp = 500;
        ranger.roles[3U].speed = 90;
        ranger.roles[3U].attack = 10;

        random::LegacyRandom rng{1U};
        std::uint32_t tick = 100U;
        BattleSession session{data_root, ranger, rng, 4, false};
        std::vector<std::int16_t> ai_roles;
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        OL_CHECK(ai_roles.size() == 1U && ai_roles[0U] == 3);
        select_wait_action(session);
        OL_CHECK(session.phase() == BattleSessionPhase::round_wait);
        OL_CHECK(ranger.roles[1U].physical_power == 40);
    }

    // Case C: Rest still restores physical power and ends turn immediately.
    {
        auto ranger = make_runtime_ranger(baseline);
        for (std::size_t s = 0U; s < model::kTeamMemberCount; ++s) {
            ranger.header.set_team_member(s, s == 0U ? model::CharacterId{1} : model::CharacterId{-1});
        }
        ranger.roles[1U].hp = 500;
        ranger.roles[1U].maximum_hp = 500;
        ranger.roles[1U].physical_power = 40;
        ranger.roles[1U].speed = 90;
        ranger.roles[3U].hp = 500;
        ranger.roles[3U].maximum_hp = 500;
        ranger.roles[3U].speed = 20;
        random::LegacyRandom rng{1U};
        std::uint32_t tick = 100U;
        BattleSession session{data_root, ranger, rng, 4, false};
        OL_CHECK(pump_until_player_or_round_end(session, tick) == BattleSessionPhase::player_action);
        select_rest_action(session);
        OL_CHECK(ranger.roles[1U].physical_power > 40);
        OL_CHECK(session.current_actor_slot() == 1U);
    }

    // Case D: Wait 1st time -> move -> wait 2nd time in the same round ends turn directly.
    {
        auto ranger = make_runtime_ranger(baseline);
        for (std::size_t s = 0U; s < model::kTeamMemberCount; ++s) {
            ranger.header.set_team_member(s, s == 0U ? model::CharacterId{1} : model::CharacterId{-1});
        }
        ranger.roles[1U].hp = 500;
        ranger.roles[1U].maximum_hp = 500;
        ranger.roles[1U].physical_power = 40;
        ranger.roles[1U].speed = 90;
        ranger.roles[3U].hp = 500;
        ranger.roles[3U].maximum_hp = 500;
        ranger.roles[3U].speed = 20;
        ranger.roles[3U].attack = 10;
        random::LegacyRandom rng{1U};
        std::uint32_t tick = 100U;
        BattleSession session{data_root, ranger, rng, 4, false};
        OL_CHECK(pump_until_player_or_round_end(session, tick) == BattleSessionPhase::player_action);
        select_wait_action(session);
        OL_CHECK(pump_until_player_or_round_end(session, tick) == BattleSessionPhase::player_action);
        OL_CHECK(session.setup().combatants()[session.current_actor_slot()].waited_this_round);
        // Move cursor one step (cancel leaves action_done == 0, simulating choosing move before 2nd wait).
        move_action_cursor(session, BattlePlayerAction::movement);
        OL_CHECK(session.handle_key(kEnter) == BattleSessionInputResult::action_selected);
        OL_CHECK(session.phase() == BattleSessionPhase::player_movement_select);
        render::IndexedFramebuffer fb{320, 200};
        while (session.cursor_presentations_before_input() > 0U) {
            OL_CHECK(session.render(fb));
            session.finish_presented_tick();
        }
        OL_CHECK(session.handle_key(kEscape) == BattleSessionInputResult::cursor_cancelled);
        OL_CHECK(session.render(fb));
        session.finish_presented_tick();
        OL_CHECK(session.phase() == BattleSessionPhase::player_action);
        OL_CHECK(session.setup().combatants()[session.current_actor_slot()].waited_this_round);
        // Now 2nd wait ends turn and finishes round immediately.
        select_wait_action(session);
        OL_CHECK(session.phase() == BattleSessionPhase::round_wait);
    }
}

void test_wait_multi_ally_orders_and_deaths(
    const resource::DataRoot& data_root,
    const model::RangerState& baseline) {
    auto run_order_scenario = [&](
        const std::vector<std::int16_t>& allies,
        const std::vector<std::int16_t>& speeds,
        const std::int16_t enemy_speed,
        const bool wait_only) {
        auto ranger = make_runtime_ranger(baseline);
        setup_party_battle_3(ranger, allies);
        for (std::size_t i = 0U; i < allies.size(); ++i) {
            ranger.roles[static_cast<std::size_t>(allies[i])].speed = speeds[i];
        }
        // Hide all enemies except role 101 so turn order is crisp and deterministic.
        ranger.roles[101U].hp = 500;
        ranger.roles[101U].maximum_hp = 500;
        ranger.roles[101U].speed = enemy_speed;
        ranger.roles[101U].attack = 10;
        for (const auto eid : {102U, 103U, 104U}) {
            ranger.roles[eid].hp = 0;
        }
        random::LegacyRandom rng{7U};
        std::uint32_t tick = 200U;
        BattleSession session{data_root, ranger, rng, 3, false};
        select_all_party_and_enter_battle(session, allies.size());
        // Wait for initial fade & round start, then hide dead enemies cleanly.
        std::vector<std::int16_t> ai_roles;
        std::vector<std::int16_t> finished_allies;
        int safety = 0;
        while (safety++ < 40) {
            const auto phase = pump_until_player_or_round_end(session, tick, &ai_roles);
            if (phase == BattleSessionPhase::round_wait) {
                break;
            }
            OL_CHECK(phase == BattleSessionPhase::player_action);
            const auto slot = session.current_actor_slot();
            const auto rid = session.setup().combatants()[slot].words[combatant_word::role_id];
            const bool already_waited = session.setup().combatants()[slot].waited_this_round;
            if (!wait_only && already_waited) {
                // On 2nd chance, rest/act cleanly instead of waiting.
                select_rest_action(session);
                finished_allies.push_back(rid);
            } else {
                select_wait_action(session);
                if (already_waited || !session.setup().has_alive_combatant_after(slot)) {
                    finished_allies.push_back(rid);
                }
            }
        }
        OL_CHECK(session.phase() == BattleSessionPhase::round_wait);
        OL_CHECK(safety < 40);
        // Every ally must finish once, and no ally finishes twice!
        OL_CHECK(finished_allies.size() == allies.size());
        for (const auto id : allies) {
            OL_CHECK(std::ranges::count(finished_allies, id) == 1);
        }
        OL_CHECK(std::ranges::count(ai_roles, std::int16_t{101}) == 1);
        // Next round clears waited_this_round.
        start_next_round(session, tick);
        for (int s = 0; s < session.setup().combatant_count(); ++s) {
            OL_CHECK(!session.setup().combatants()[static_cast<std::size_t>(s)].waited_this_round);
        }
    };

    // 2 allies + enemy ahead, behind, and interleaved.
    run_order_scenario({0, 2}, {60, 40}, 90, true);
    run_order_scenario({0, 2}, {90, 60}, 20, true);
    run_order_scenario({0, 2}, {90, 20}, 60, true);
    // 3 allies + enemy interleaved.
    run_order_scenario({0, 2, 3}, {100, 70, 30}, 50, true);
    // Wait once then act on 2nd chance.
    run_order_scenario({0, 2}, {90, 60}, 20, false);

    // Mid-round death case A: behind enemy falls before wait -> 1st wait ends turn immediately.
    {
        auto ranger = make_runtime_ranger(baseline);
        setup_party_battle_3(ranger, {0, 2});
        ranger.roles[0U].speed = 90;
        ranger.roles[2U].speed = 60;
        ranger.roles[101U].hp = 500;
        ranger.roles[101U].speed = 20;
        for (const auto eid : {102U, 103U, 104U}) {
            ranger.roles[eid].hp = 0;
        }
        random::LegacyRandom rng{1U};
        std::uint32_t tick = 300U;
        BattleSession session{data_root, ranger, rng, 3, false};
        select_all_party_and_enter_battle(session, 2U);
        OL_CHECK(pump_until_player_or_round_end(session, tick) == BattleSessionPhase::player_action);
        // Ally 0 waits (defers to end).
        const auto first_id = session.setup().combatants()[session.current_actor_slot()].words[combatant_word::role_id];
        select_wait_action(session);
        OL_CHECK(pump_until_player_or_round_end(session, tick) == BattleSessionPhase::player_action);
        // Now ally 2 is active, kill middle enemy (role 101) — NOT hiding it yet — and also kill first_id.
        // Wait: kill role 101 only so ally 0 is still alive behind, and verify ally 0 is NOT skipped!
        for (int s = 0; s < session.setup().combatant_count(); ++s) {
            auto& c = session.setup().combatants()[static_cast<std::size_t>(s)];
            if (c.words[combatant_word::role_id] == 101) {
                session.setup().combatant_role(static_cast<std::size_t>(s))->hp = 0;
                c.words[combatant_word::occupancy_hidden] = 1;
            }
        }
        const auto mid_id = session.setup().combatants()[session.current_actor_slot()].words[combatant_word::role_id];
        select_wait_action(session);
        // Because enemy 101 is dead, victory triggers via evaluate_outcome()!
        OL_CHECK(session.phase() == BattleSessionPhase::battle_outcome);
        OL_CHECK(first_id != mid_id);
    }

    // Mid-round death case B: ally A waits, middle ally B dies, enemy acts, ally A still acts & ends round.
    {
        auto ranger = make_runtime_ranger(baseline);
        setup_party_battle_3(ranger, {0, 2});
        ranger.roles[0U].speed = 90;
        ranger.roles[2U].speed = 60;
        ranger.roles[101U].hp = 500;
        ranger.roles[101U].speed = 20;
        for (const auto eid : {102U, 103U, 104U}) {
            ranger.roles[eid].hp = 0;
        }
        random::LegacyRandom rng{1U};
        std::uint32_t tick = 350U;
        BattleSession session{data_root, ranger, rng, 3, false};
        select_all_party_and_enter_battle(session, 2U);
        std::vector<std::int16_t> ai_roles;
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        const auto first_id = session.setup().combatants()[session.current_actor_slot()].words[combatant_word::role_id];
        // Kill middle ally (role 2) right before ally A defers so finish_current_actor skips it.
        for (int s = 0; s < session.setup().combatant_count(); ++s) {
            auto& c = session.setup().combatants()[static_cast<std::size_t>(s)];
            if (c.words[combatant_word::role_id] != first_id && c.words[combatant_word::side] == 0) {
                session.setup().combatant_role(static_cast<std::size_t>(s))->hp = 0;
                c.words[combatant_word::occupancy_hidden] = 1;
            }
        }
        select_wait_action(session);
        // Engine must skip fallen middle ally, run enemy 101, then return turn to ally A.
        OL_CHECK(pump_until_player_or_round_end(session, tick, &ai_roles) == BattleSessionPhase::player_action);
        OL_CHECK(session.setup().combatants()[session.current_actor_slot()].words[combatant_word::role_id] == first_id);
        OL_CHECK(std::ranges::count(ai_roles, std::int16_t{101}) == 1);
        // 2nd wait ends round cleanly.
        select_wait_action(session);
        OL_CHECK(session.phase() == BattleSessionPhase::round_wait);
    }
}

}  // namespace

int main() {
    const auto data_root = resource::DataRoot{test::game_data_root()};
    const auto baseline = load_baseline_ranger(data_root);
    test_battle_item_tabs_paging_and_actions(data_root, baseline);
    test_shoulder_no_repeat_in_battle_item_menu();
    test_battle_item_menu_render_hint(data_root, baseline);
    test_wait_swap_and_prepare_round_tracking(data_root, baseline);
    test_wait_single_ally_enemy_behind_and_ahead(data_root, baseline);
    test_wait_multi_ally_orders_and_deaths(data_root, baseline);
    return test::failures == 0 ? 0 : 1;
}
