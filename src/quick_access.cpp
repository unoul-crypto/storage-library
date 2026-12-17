#include "game_storage/quick_access.hpp"

#include <algorithm>
#include <stdexcept>

namespace game_storage {
namespace {
bool valid(const QuickAccessTarget& target) {
    return !target.storage_key.empty() && target.item != 0;
}

auto find_action(const ActionList& list, const std::string& id) {
    return std::find_if(list.actions.begin(), list.actions.end(),
                        [&](const ActionInfo& action) { return action.id == id; });
}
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
    const auto list = choices(binding.target, context);
    const auto action = find_action(list, binding.action_id);
    if (action == list.actions.end() || !action->enabled || !action->has_handler) return false;
    destination = std::move(binding);
    return true;
}

void QuickAccess::clear(std::size_t slot) {
    slots_.at(slot).reset();
}

void QuickAccess::restore(std::size_t slot, QuickAccessBinding binding) {
    if (!valid(binding.target) || binding.action_id.empty())
        throw std::invalid_argument("Invalid quick access binding");
    slots_.at(slot) = std::move(binding);
}

void QuickAccess::remap(const QuickAccessTarget& from, const QuickAccessTarget& to) {
    if (!valid(to)) throw std::invalid_argument("Invalid quick access target");
    auto replacement = slots_;
    for (auto& slot : replacement)
        if (slot && slot->target == from) slot->target = to;
    slots_.swap(replacement);
}

Storage* QuickAccess::resolve(const QuickAccessTarget& target, const Context& context) const {
    return valid(target) ? resolve_(target.storage_key, context) : nullptr;
}

ActionList QuickAccess::choices(const QuickAccessTarget& target, const Context& context) const {
    const auto* storage = resolve(target, context);
    auto list = storage ? storage->actions(target.item, context) : ActionList{ActionStatus::item_not_found, {}};
    if (list.status == ActionStatus::ready && !list.actions.empty()) {
        const auto item = storage->item(target.item);
        if (!item) return {ActionStatus::item_not_found, {}};
        list.actions.erase(std::remove_if(list.actions.begin(), list.actions.end(), [&](const ActionInfo& action) {
            return !action.has_handler || (filter_ && !filter_(*item, *storage, action, context));
        }), list.actions.end());
    }
    return list;
}

QuickAccessState QuickAccess::inspect(std::size_t slot, const Context& context) const {
    const auto assigned = binding(slot);
    if (!assigned) return {{ActionStatus::action_not_found, {}}, {}, {}};
    const auto* storage = resolve(assigned->target, context);
    if (!storage) return {{ActionStatus::item_not_found, {}}, {}, {}};
    return inspect_binding(*assigned, *storage, context);
}

QuickAccessState QuickAccess::inspect_binding(const QuickAccessBinding& binding, const Storage& storage,
                                              const Context& context) const {
    auto item = storage.item(binding.target.item);
    if (!item) return {{ActionStatus::item_not_found, {}}, {}, {}};
    auto list = storage.actions(binding.target.item, context);
    if (list.status != ActionStatus::ready) return {{list.status, {}}, std::move(item), {}};
    const auto action = find_action(list, binding.action_id);
    if (action == list.actions.end()) return {{ActionStatus::action_not_found, {}}, std::move(item), {}};
    ActionStatus status = ActionStatus::ready;
    std::string reason;
    if (filter_ && !filter_(*item, storage, *action, context)) {
        status = ActionStatus::disabled;
        reason = "Action unavailable for quick access";
    } else if (!action->enabled) {
        status = ActionStatus::disabled;
        reason = action->disabled_reason;
    } else if (!action->has_handler) {
        status = ActionStatus::missing_handler;
    }
    ActionResult result{status, std::move(reason)};
    return {std::move(result), std::move(item), std::move(*action)};
}

ActionResult QuickAccess::activate(std::size_t slot, const Context& context) const {
    const auto assigned = binding(slot);
    if (!assigned) return {ActionStatus::action_not_found, {}};
    auto* storage = resolve(assigned->target, context);
    if (!storage) return {ActionStatus::item_not_found, {}};
    if (filter_) {
        auto state = inspect_binding(*assigned, *storage, context);
        if (state.result.status != ActionStatus::ready) return state.result;
    }
    return storage->execute_action(assigned->target.item, assigned->action_id, context);
}
} // namespace game_storage
