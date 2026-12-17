#include "game_storage/ui.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace game_storage::ui {
namespace {
std::string shortcut_label(const QuickBarConfig& config, std::size_t slot) {
    if (config.key_labels)
        return slot < config.key_labels->size() ? (*config.key_labels)[slot] : std::string{};
    if (slot < 9) return std::to_string(slot + 1);
    return slot == 9 ? "0" : "";
}

std::string action_label(const QuickBarConfig& config, const ActionInfo& action, const Context& context) {
    return config.action_label ? config.action_label(action, context) : action.id;
}
}

void View::layout_quick_bar(Rect bounds, const Context& context) {
    frame_.quick_bar.reset();
    if (!quick_bar_.access || quick_bar_.access->size() == 0) return;
    const auto& model = *quick_bar_.access;
    const auto columns = static_cast<std::size_t>(std::clamp(
        std::floor(static_cast<double>(bounds.width) / quick_bar_.minimum_slot_width),
        1.0, static_cast<double>(model.size())));
    const auto rows = 1 + (model.size() - 1) / columns;
    const float height = std::min(bounds.height, quick_bar_.height * static_cast<float>(rows));
    const float row_height = height / static_cast<float>(rows);
    QuickBarFrame bar{{bounds.x, bounds.y + bounds.height - height, bounds.width, height}, {}};
    const float max_width = std::max(190.0f, quick_bar_.minimum_slot_width);
    const float width = std::min(max_width, bounds.width / static_cast<float>(columns));
    const float x = bounds.x + (bounds.width - width * static_cast<float>(columns)) / 2;
    bar.slots.reserve(model.size());
    for (std::size_t i = 0; i < model.size(); ++i) {
        QuickSlotFrame slot;
        slot.bounds = {x + width * static_cast<float>(i % columns),
                       bar.bounds.y + row_height * static_cast<float>(i / columns), width, row_height};
        slot.key_label = shortcut_label(quick_bar_, i);
        slot.binding = model.binding(i);
        if (slot.binding) {
            const auto state = model.inspect(i, context);
            slot.availability = state.result;
            slot.action_label = state.action ? action_label(quick_bar_, *state.action, context)
                                             : slot.binding->action_id;
            if (state.item && quick_bar_.item_content)
                slot.item = quick_bar_.item_content(*state.item, *slot.binding, context);
            else if (state.item)
                slot.item.text = "Item " + std::to_string(state.item->id());
            else slot.item.text = "Unavailable";
        }
        bar.slots.push_back(std::move(slot));
    }
    frame_.quick_bar = std::move(bar);
}

std::optional<std::size_t> View::hit_quick_slot(Point point) const {
    if (!frame_.quick_bar) return std::nullopt;
    const auto& slots = frame_.quick_bar->slots;
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (slots[i].bounds.contains(point)) return i;
    return std::nullopt;
}

void View::layout_quick_menu(Rect bounds, const Context& context) {
    frame_.menu.reset();
    if (!quick_menu_) return;
    const auto& menu = *quick_menu_;
    const auto list = quick_bar_.access->binding_choices(menu.binding, context);
    std::vector<MenuEntry> entries;
    for (const auto& action : list.actions)
        entries.push_back({{}, action, action_label(quick_bar_, action, context)});
    if (menu.can_clear) entries.push_back({{}, {}, "Clear slot", true});
    place_menu(bounds, std::move(entries));
}

void View::assign_quick_slot(std::size_t slot, const ItemDrag& drag, Point anchor, const Context& context) {
    const auto& panel = panels_[drag.panel];
    QuickAccessTarget target{panel.storage_key, drag.items.front()};
    auto& model = *quick_bar_.access;
    if (model.resolve(target, context) != panel.storage) return;
    QuickAccessBinding binding{target, {}};
    const auto item = panel.storage->item(target.item);
    if (!item) return;
    if (quick_bar_.drop_rule) {
        auto rule_id = quick_bar_.drop_rule(*item, *panel.storage, context);
        if (!rule_id.empty())
            binding = QuickAccessBinding::by_rule(target.storage_key, std::move(rule_id), {});
    }
    const auto list = model.binding_choices(binding, context);
    const ActionInfo* only_enabled = nullptr;
    for (const auto& action : list.actions) {
        if (!action.enabled) continue;
        if (only_enabled) {
            quick_menu_ = QuickMenu{slot, std::move(binding), false};
            menu_anchor_ = anchor;
            menu_offset_ = 0;
            return;
        }
        only_enabled = &action;
    }
    if (only_enabled) {
        binding.action_id = only_enabled->id;
        model.bind(slot, std::move(binding), context);
    }
}

void View::activate_quick_slot(std::size_t slot, const Context& context) {
    auto& model = *quick_bar_.access;
    if (slot >= model.size()) return;
    auto binding = model.binding(slot);
    if (!binding) return;
    const auto result = model.activate(slot, context);
    last_quick_actions_.push_back({slot, std::move(*binding), result});
}

bool View::handle_quick_input(Rect bounds, const Input& input, const Context& context) {
    if (!frame_.quick_bar || input.escape || menu_ || drag_ || item_drag_) return false;
    auto& model = *quick_bar_.access;
    if (quick_menu_) {
        layout_quick_menu(bounds, context);
        hover_.reset();
        hover_time_ = 0;
        const auto& menu = *frame_.menu;
        if (menu.bounds.contains(input.mouse) && input.wheel_y != 0) {
            const auto step = static_cast<std::size_t>(std::clamp(
                static_cast<double>(std::abs(input.wheel_y)), 1.0,
                static_cast<double>(std::max<std::size_t>(1, menu.entries.size()))));
            if (input.wheel_y > 0) menu_offset_ -= std::min(menu_offset_, step);
            else if (menu.more_below) menu_offset_ += step;
            layout_quick_menu(bounds, context);
        }
        if (input.left_pressed && frame_.menu->bounds.contains(input.mouse)) {
            for (const auto& entry : frame_.menu->entries) {
                if (!entry.bounds.contains(input.mouse) || !entry.action.enabled) continue;
                const auto& edit = *quick_menu_;
                if (entry.clears_slot) model.clear(edit.slot);
                else {
                    auto binding = edit.binding;
                    binding.action_id = entry.action.id;
                    if (!model.bind(edit.slot, std::move(binding), context)) break;
                }
                quick_menu_.reset();
                break;
            }
        } else if (input.left_pressed || input.right_pressed) {
            quick_menu_.reset();
        }
        if (!quick_menu_) {
            frame_.menu.reset();
            layout_quick_bar(bounds, context);
        }
        return true;
    }

    const auto slot = hit_quick_slot(input.mouse);
    if (slot && input.right_pressed) {
        if (const auto binding = model.binding(*slot)) {
            quick_menu_ = QuickMenu{*slot, *binding, true};
            menu_anchor_ = input.mouse;
            menu_offset_ = 0;
            layout_quick_menu(bounds, context);
        }
        hover_.reset();
        hover_time_ = 0;
        return true;
    }
    const auto clicked = input.left_pressed ? slot : std::nullopt;
    if (clicked) activate_quick_slot(*clicked, context);
    std::set<std::size_t> activated;
    if (clicked) activated.insert(*clicked);
    for (const auto key : input.quick_slots_pressed)
        if (activated.insert(key).second) activate_quick_slot(key, context);
    if (!last_quick_actions_.empty()) {
        layout_quick_bar(bounds, context);
        layout(bounds, context);
    }
    if (clicked || !last_quick_actions_.empty()) {
        hover_.reset();
        hover_time_ = 0;
        return true;
    }
    return false;
}
} // namespace game_storage::ui
