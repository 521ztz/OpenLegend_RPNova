#include "openlegend/ui/settings_menu.hpp"

#include "openlegend/input/legacy_key.hpp"

namespace openlegend::ui {

void SettingsMenuController::open() noexcept {
    selection_ = 0U;
    save_error_ = false;
    resolution_error_ = false;
}

bool SettingsMenuController::item_locked(const SettingsMenuItem item) const noexcept {
    switch (item) {
    case SettingsMenuItem::display_resolution:
        return display_locked_;
    case SettingsMenuItem::wall_slide:
        return locks_.wall_slide;
    case SettingsMenuItem::dpad_mode:
        return locks_.dpad_mode;
    case SettingsMenuItem::swap_ab:
        return locks_.swap_ab;
    case SettingsMenuItem::speed_multiplier:
        return locks_.speed_multiplier;
    case SettingsMenuItem::count:
        return false;
    }
    return false;
}

SettingsMenuCommand SettingsMenuController::handle_key(
    const std::uint8_t translated_key) noexcept {
    constexpr auto kItemCount = static_cast<std::uint8_t>(SettingsMenuItem::count);
    if (translated_key == input::legacy_key::escape) {
        return SettingsMenuCommand::close;
    }
    if (translated_key == input::legacy_key::up) {
        selection_ = selection_ == 0U
            ? static_cast<std::uint8_t>(kItemCount - 1U)
            : static_cast<std::uint8_t>(selection_ - 1U);
        return SettingsMenuCommand::none;
    }
    if (translated_key == input::legacy_key::down) {
        selection_ = static_cast<std::uint8_t>((selection_ + 1U) % kItemCount);
        return SettingsMenuCommand::none;
    }
    if (translated_key == input::legacy_key::left ||
        translated_key == input::legacy_key::right ||
        translated_key == input::legacy_key::enter ||
        translated_key == input::legacy_key::space ||
        translated_key == input::legacy_key::keypad_insert) {
        const auto item = static_cast<SettingsMenuItem>(selection_);
        if (item_locked(item)) {
            return SettingsMenuCommand::locked_attempt;
        }
        if (item == SettingsMenuItem::display_resolution) {
            const auto presets = render::display_resolution_presets();
            if (presets.empty()) {
                return SettingsMenuCommand::none;
            }
            const auto current =
                render::find_display_resolution_preset(display_width_, display_height_)
                    .value_or(render::kDefaultDisplayResolutionPresetIndex);
            const auto next = translated_key == input::legacy_key::left
                ? (current == 0U ? presets.size() - 1U : current - 1U)
                : (current + 1U) % presets.size();
            display_width_ = presets[next].width;
            display_height_ = presets[next].height;
            resolution_error_ = false;
            return SettingsMenuCommand::display_resolution_changed;
        }
        switch (item) {
        case SettingsMenuItem::display_resolution:
            break;
        case SettingsMenuItem::wall_slide:
            values_.wall_slide_enabled = !values_.wall_slide_enabled;
            break;
        case SettingsMenuItem::dpad_mode:
            values_.dpad_mode = values_.dpad_mode == input::DpadMode::legacy_4way
                ? input::DpadMode::isometric_8way
                : input::DpadMode::legacy_4way;
            break;
        case SettingsMenuItem::swap_ab:
            values_.swap_ab = !values_.swap_ab;
            break;
        case SettingsMenuItem::speed_multiplier: {
            auto current = values_.speed_multiplier;
            if (current < input::kMinSpeedMultiplier ||
                current > input::kMaxSpeedMultiplier) {
                current = input::kDefaultSpeedMultiplier;
            }
            if (translated_key == input::legacy_key::left) {
                values_.speed_multiplier = current == input::kMinSpeedMultiplier
                    ? input::kMaxSpeedMultiplier
                    : static_cast<std::uint8_t>(current - 1U);
            } else {
                values_.speed_multiplier = current == input::kMaxSpeedMultiplier
                    ? input::kMinSpeedMultiplier
                    : static_cast<std::uint8_t>(current + 1U);
            }
            break;
        }
        case SettingsMenuItem::count:
            return SettingsMenuCommand::none;
        }
        save_error_ = false;
        return SettingsMenuCommand::changed;
    }
    return SettingsMenuCommand::none;
}

}  // namespace openlegend::ui
