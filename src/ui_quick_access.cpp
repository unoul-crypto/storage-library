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
std::string unavailable_label(const QuickBarConfig& config, const QuickAccessBinding& binding,
                              const ActionResult& result, const Context& context) {
    if (result.status == ActionStatus::ready) return {};
    if (config.unavailable_label) {
        auto label = config.unavailable_label(binding, result, context);
        if (!label.empty()) return label;
    }
    if (!result.reason.empty()) return result.reason;
    if (result.status == ActionStatus::item_not_found)
        return binding.rule_id.empty() ? "Item unavailable" : "No matching items available";
    return "Action unavailable";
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
            slot.unavailable_label = unavailable_label(quick_bar_, *slot.binding, state.result, context);
            if (quick_bar_.stock_label)
                slot.stock_label = quick_bar_.stock_label(model.matching_items(*slot.binding, context),
                                                         *slot.binding, context);
            slot.action_label = state.action ? action_label(quick_bar_, *state.action, context)
                                             : slot.binding->action_id;
            if (state.item && quick_bar_.item_content)
                slot.item = quick_bar_.item_content(*state.item, *slot.binding, context);
            else if (state.item)
                slot.item.text = "Item " + std::to_string(state.item->id());
            else if (!slot.binding->rule_id.empty() && quick_bar_.rule_label)
                slot.item.text = quick_bar_.rule_label(*slot.binding, context);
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
    std::vector<MenuEntry> entries;
    if (menu.rule_choice) {
        const auto& rule = *menu.rule_choice;
        auto label = quick_bar_.rule_label ? quick_bar_.rule_label(rule, context) : "Any matching item";
        entries.push_back({{}, {}, "This item", false, QuickBindingChoice::item});
        entries.push_back({{}, {}, std::move(label), false, QuickBindingChoice::rule});
    } else {
        const auto list = quick_bar_.access->binding_choices(menu.binding, context);
        for (const auto& action : list.actions)
            entries.push_back({{}, action, action_label(quick_bar_, action, context)});
    }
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
    menu_anchor_ = anchor;
    menu_offset_ = 0;
    if (quick_bar_.drop_rule) {
        auto rule_id = quick_bar_.drop_rule(*item, *panel.storage, context);
        if (!rule_id.empty()) {
            auto rule = QuickAccessBinding::by_rule(target.storage_key, std::move(rule_id), {});
            // Only offer registered rules that match the dragged item.
            const auto matches = model.matching_items(rule, context);
            const auto matches_dropped = std::any_of(matches.begin(), matches.end(), [&](const Item& candidate) {
                return candidate.id() == target.item;
            });
            if (matches_dropped) {
                quick_menu_ = QuickMenu{slot, std::move(binding), false, std::move(rule)};
                return;
            }
        }
    }
    assign_or_choose_action(slot, std::move(binding), context);
}

bool View::assign_or_choose_action(std::size_t slot, QuickAccessBinding binding, const Context& context) {
    auto& model = *quick_bar_.access;
    const auto list = model.binding_choices(binding, context);
    const ActionInfo* only_enabled = nullptr;
    for (const auto& action : list.actions) {
        if (!action.enabled) continue;
        if (only_enabled) {
            only_enabled = nullptr;
            break;
        }
        only_enabled = &action;
    }
    if (only_enabled) {
        binding.action_id = only_enabled->id;
        if (model.bind(slot, binding, context)) return true;
    }
    quick_menu_ = QuickMenu{slot, std::move(binding), false};
    menu_offset_ = 0;
    return false;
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
                const auto edit = *quick_menu_;
                if (entry.binding_choice) {
                    auto binding = *entry.binding_choice == QuickBindingChoice::rule ? *edit.rule_choice : edit.binding;
                    if (assign_or_choose_action(edit.slot, std::move(binding), context)) quick_menu_.reset();
                    else layout_quick_menu(bounds, context);
                    break;
                }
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
    if (quick_drag_) {
        const auto& drag = *quick_drag_;
        const float dx = input.mouse.x - drag.origin.x, dy = input.mouse.y - drag.origin.y;
        if ((input.left_down || input.left_released) && dx * dx + dy * dy >= 36)
            quick_drag_->active = true;
        if (input.left_released || !input.left_down) {
            if (drag.active && slot && *slot != drag.slot && model.binding(drag.slot))
                model.swap_slots(drag.slot, *slot);
            else if (!drag.active && input.left_released && slot == drag.slot)
                activate_quick_slot(drag.slot, context);
            quick_drag_.reset();
            layout_quick_bar(bounds, context);
            if (!last_quick_actions_.empty()) layout(bounds, context);
        } else if (drag.active) {
            frame_.quick_drag = QuickDragFrame{drag.slot, slot, input.mouse};
        }
        hover_.reset();
        hover_time_ = 0;
        return true;
    }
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
    if (input.left_pressed && input.left_down && slot) {
        if (model.binding(*slot)) quick_drag_ = QuickDrag{*slot, input.mouse};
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
    if (slot) {
        const auto& display = frame_.quick_bar->slots[*slot];
        if (!display.unavailable_label.empty())
            place_tooltip(bounds, {input.mouse.x + 16, input.mouse.y + 20}, {{display.unavailable_label, {}}});
        hover_.reset();
        hover_time_ = 0;
        return true;
    }
    return false;
}
} // namespace game_storage::ui
