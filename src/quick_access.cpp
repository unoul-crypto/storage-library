#include "game_storage/quick_access.hpp"

#include <algorithm>
#include <stdexcept>

namespace game_storage {
namespace {
bool valid(const QuickAccessTarget& target) {
    return !target.storage_key.empty() && target.item != 0;
}

bool valid(const QuickAccessBinding& binding) {
    if (binding.target.storage_key.empty() || binding.action_id.empty()) return false;
    return binding.rule_id.empty() ? binding.target.item != 0 : binding.target.item == 0;
}

auto find_action(const ActionList& list, const std::string& id) {
    return std::find_if(list.actions.begin(), list.actions.end(),
                        [&](const ActionInfo& action) { return action.id == id; });
}
}

QuickAccessBinding QuickAccessBinding::by_rule(std::string storage_key, std::string rule_id,
                                              std::string action_id) {
    return {{std::move(storage_key), 0}, std::move(action_id), std::move(rule_id)};
}

QuickAccess::QuickAccess(std::size_t slots, Resolver resolve, ActionFilter filter)
    : resolve_(std::move(resolve)), filter_(std::move(filter)), slots_(slots) {
    if (!resolve_) throw std::invalid_argument("Quick access requires a storage resolver");
}

std::optional<QuickAccessBinding> QuickAccess::binding(std::size_t slot) const {
    return slots_.at(slot);
}

bool QuickAccess::bind(std::size_t slot, QuickAccessBinding binding, const Context& context) {
    auto& destination = slots_.at(slot);
    if (!valid(binding)) return false;
    const auto* storage = resolve_binding(binding, context);
    if (!storage || inspect_binding(binding, *storage, context).result.status != ActionStatus::ready) return false;
    destination = std::move(binding);
    return true;
}

void QuickAccess::clear(std::size_t slot) {
    slots_.at(slot).reset();
}

void QuickAccess::swap_slots(std::size_t first, std::size_t second) {
    slots_.at(first).swap(slots_.at(second));
}

void QuickAccess::restore(std::size_t slot, QuickAccessBinding binding) {
    if (!valid(binding))
        throw std::invalid_argument("Invalid quick access binding");
    slots_.at(slot) = std::move(binding);
}

void QuickAccess::set_rule(std::string id, ItemRule match) {
    if (id.empty() || !match) throw std::invalid_argument("Quick access requires a rule ID and matcher");
    rules_.insert_or_assign(std::move(id), std::move(match));
}

void QuickAccess::remap(const QuickAccessTarget& from, const QuickAccessTarget& to) {
    if (!valid(to)) throw std::invalid_argument("Invalid quick access target");
    auto replacement = slots_;
    for (auto& slot : replacement)
        if (slot && slot->rule_id.empty() && slot->target == from) slot->target = to;
    slots_.swap(replacement);
}

Storage* QuickAccess::resolve(const QuickAccessTarget& target, const Context& context) const {
    return valid(target) ? resolve_(target.storage_key, context) : nullptr;
}

Storage* QuickAccess::resolve_binding(const QuickAccessBinding& binding, const Context& context) const {
    if (binding.rule_id.empty()) return resolve(binding.target, context);
    if (binding.target.storage_key.empty() || binding.target.item != 0) return nullptr;
    return resolve_(binding.target.storage_key, context);
}

ActionList QuickAccess::choices(const QuickAccessTarget& target, const Context& context) const {
    const auto* storage = resolve(target, context);
    const auto item = storage ? storage->item(target.item) : std::nullopt;
    return item ? item_choices(*item, *storage, context) : ActionList{ActionStatus::item_not_found, {}};
}

ActionList QuickAccess::item_choices(const Item& item, const Storage& storage, const Context& context) const {
    auto list = storage.actions(item.id(), context);
    if (list.status == ActionStatus::ready) {
        list.actions.erase(std::remove_if(list.actions.begin(), list.actions.end(), [&](const ActionInfo& action) {
            return !action.has_handler || (filter_ && !filter_(item, storage, action, context));
        }), list.actions.end());
    }
    return list;
}

ActionList QuickAccess::binding_choices(const QuickAccessBinding& binding, const Context& context) const {
    if (binding.rule_id.empty()) return choices(binding.target, context);
    const auto* storage = resolve_binding(binding, context);
    const auto rule = rules_.find(binding.rule_id);
    if (!storage || rule == rules_.end()) return {ActionStatus::item_not_found, {}};

    ActionList combined{ActionStatus::item_not_found, {}};
    std::map<std::string, std::size_t> indices;
    for (const auto& item : storage->items()) {
        if (!rule->second(item, *storage, context)) continue;
        auto list = item_choices(item, *storage, context);
        if (list.status != ActionStatus::ready) continue;
        combined.status = ActionStatus::ready;
        for (auto& action : list.actions) {
            const auto [it, inserted] = indices.emplace(action.id, combined.actions.size());
            if (inserted) combined.actions.push_back(std::move(action));
            else if (action.enabled) combined.actions[it->second] = std::move(action);
        }
    }
    return combined;
}

std::vector<Item> QuickAccess::matching_items(const QuickAccessBinding& binding, const Context& context) const {
    const auto* storage = resolve_binding(binding, context);
    if (!storage) return {};
    if (binding.rule_id.empty()) {
        const auto item = storage->item(binding.target.item);
        return item ? std::vector<Item>{*item} : std::vector<Item>{};
    }
    const auto rule = rules_.find(binding.rule_id);
    if (rule == rules_.end()) return {};
    auto items = storage->items();
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Item& item) {
        return !rule->second(item, *storage, context);
    }), items.end());
    return items;
}

QuickAccessState QuickAccess::inspect(std::size_t slot, const Context& context) const {
    const auto assigned = binding(slot);
    if (!assigned) return {{ActionStatus::action_not_found, {}}, {}, {}};
    const auto* storage = resolve_binding(*assigned, context);
    if (!storage) return {{ActionStatus::item_not_found, {}}, {}, {}};
    return inspect_binding(*assigned, *storage, context);
}

QuickAccessState QuickAccess::inspect_binding(const QuickAccessBinding& binding, const Storage& storage,
                                              const Context& context) const {
    QuickAccessState unavailable{{ActionStatus::item_not_found, {}}, {}, {}};
    if (binding.rule_id.empty()) {
        const auto item = storage.item(binding.target.item);
        return item ? inspect_item(*item, binding.action_id, storage, context) : unavailable;
    }
    const auto rule = rules_.find(binding.rule_id);
    if (rule == rules_.end()) return unavailable;
    for (const auto& item : storage.items()) {
        if (!rule->second(item, storage, context)) continue;
        auto candidate = inspect_item(item, binding.action_id, storage, context);
        if (candidate.result.status == ActionStatus::ready) return candidate;
        if (!unavailable.item) unavailable = std::move(candidate);
    }
    return unavailable;
}

QuickAccessState QuickAccess::inspect_item(const Item& item, const std::string& action_id,
                                           const Storage& storage, const Context& context) const {
    auto list = storage.actions(item.id(), context);
    if (list.status != ActionStatus::ready) return {{list.status, {}}, item, {}};
    const auto action = find_action(list, action_id);
    if (action == list.actions.end()) return {{ActionStatus::action_not_found, {}}, item, {}};
    ActionStatus status = ActionStatus::ready;
    std::string reason;
    if (filter_ && !filter_(item, storage, *action, context)) {
        status = ActionStatus::disabled;
        reason = "Action unavailable for quick access";
    } else if (!action->enabled) {
        status = ActionStatus::disabled;
        reason = action->disabled_reason;
    } else if (!action->has_handler) {
        status = ActionStatus::missing_handler;
    }
    ActionResult result{status, std::move(reason)};
    return {std::move(result), item, std::move(*action)};
}

ActionResult QuickAccess::activate(std::size_t slot, const Context& context) const {
    const auto assigned = binding(slot);
    if (!assigned) return {ActionStatus::action_not_found, {}};
    auto* storage = resolve_binding(*assigned, context);
    if (!storage) return {ActionStatus::item_not_found, {}};
    if (!filter_ && assigned->rule_id.empty())
        return storage->execute_action(assigned->target.item, assigned->action_id, context);
    const auto state = inspect_binding(*assigned, *storage, context);
    if (state.result.status != ActionStatus::ready) return state.result;
    return storage->execute_action(state.item->id(), assigned->action_id, context);
}
} // namespace game_storage
