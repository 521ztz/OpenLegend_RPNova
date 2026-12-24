#include "openlegend/attributes.hpp"
#include "openlegend/ui/death_menu.hpp"

#include <algorithm>

#include "openlegend/input/legacy_key.hpp"
#include "openlegend/ui/save_list.hpp"

namespace openlegend::ui {
namespace {

NODISCARD constexpr bool confirms(const std::uint8_t key) noexcept {
    return key == input::legacy_key::enter || key == input::legacy_key::space ||
        key == input::legacy_key::keypad_insert;
}

}  // namespace

DeathMenuResult DeathMenuController::handle_key(
    const std::uint8_t translated_key) noexcept {
    if (translated_key == 0U) {
        return {};
    }
    if (screen_ == DeathMenuScreen::delete_confirmation) {
        if (translated_key == input::legacy_key::yes) {
            screen_ = DeathMenuScreen::load_slots;
            return {DeathMenuCommand::delete_slot, slot_selection_, autosave_selected_};
        }
        if (translated_key == input::legacy_key::no) {
            screen_ = DeathMenuScreen::load_slots;
        }
        return {};
    }
    if (screen_ == DeathMenuScreen::quit_confirmation) {
        if (translated_key == input::legacy_key::yes) {
            return {DeathMenuCommand::exit_game, 0U};
        }
        if (translated_key == input::legacy_key::no) {
            screen_ = DeathMenuScreen::main;
            main_selection_ = 1U;
        }
        return {};
    }
    if (screen_ == DeathMenuScreen::main) {
        if (translated_key == input::legacy_key::down ||
            translated_key == input::legacy_key::up) {
            main_selection_ = main_selection_ == 0U ? 1U : 0U;
            return {};
        }
        if (!confirms(translated_key)) {
            return {};
        }
        if (main_selection_ == 0U) {
            screen_ = DeathMenuScreen::load_slots;
            slot_selection_ = 0U;
            autosave_selected_ = false;
        } else {
            screen_ = DeathMenuScreen::quit_confirmation;
        }
        return {};
    }

    if (translated_key == input::legacy_key::down) {
        move_load_list_down(autosave_selected_, slot_selection_);
        return {};
    }
    if (translated_key == input::legacy_key::up) {
        move_load_list_up(autosave_selected_, slot_selection_);
        return {};
    }
    if (translated_key == input::legacy_key::home) {
        autosave_selected_ = false;
        slot_selection_ = 0U;
        return {};
    }
    if (translated_key == input::legacy_key::end) {
        autosave_selected_ = false;
        slot_selection_ = static_cast<std::uint16_t>(kSaveSlotCount - 1U);
        return {};
    }
    if (translated_key == input::legacy_key::page_down) {
        move_load_list_page_down(autosave_selected_, slot_selection_);
        return {};
    }
    if (translated_key == input::legacy_key::page_up) {
        move_load_list_page_up(autosave_selected_, slot_selection_);
        return {};
    }
    if (translated_key == input::legacy_key::delete_save) {
        screen_ = DeathMenuScreen::delete_confirmation;
        return {};
    }
    if (translated_key == input::legacy_key::escape) {
        autosave_selected_ = false;
        screen_ = DeathMenuScreen::main;
        main_selection_ = 0U;
        return {};
    }
    if (confirms(translated_key)) {
        return {DeathMenuCommand::load_slot, slot_selection_, autosave_selected_};
    }
    return {};
}

void DeathMenuController::reset() noexcept {
    screen_ = DeathMenuScreen::main;
    main_selection_ = 0U;
    slot_selection_ = 0U;
    autosave_selected_ = false;
}

}  // namespace openlegend::ui
