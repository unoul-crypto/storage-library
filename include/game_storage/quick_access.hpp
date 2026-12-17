#pragma once

#include "storage.hpp"

namespace game_storage {

struct QuickAccessTarget {
    std::string storage_key;
    ItemId item = 0;

    friend bool operator==(const QuickAccessTarget& a, const QuickAccessTarget& b) {
        return a.item == b.item && a.storage_key == b.storage_key;
    }
};

struct QuickAccessBinding {
    QuickAccessTarget target;
    std::string action_id;
    std::string rule_id{};

    // A rule uses a storage key and a registered matcher instead of an item ID.
    static QuickAccessBinding by_rule(std::string storage_key, std::string rule_id, std::string action_id);
};

struct QuickAccessState {
    ActionResult result{ActionStatus::action_not_found, {}};
    std::optional<Item> item;
    std::optional<ActionInfo> action;
};

// Game-owned slots, independent of the table, input system, and renderer.
// Callbacks follow the core's single-threaded, non-reentrant contract.
class QuickAccess {
public:
    using Resolver = std::function<Storage*(const std::string&, const Context&)>;
    using ActionFilter = std::function<bool(const Item&, const Storage&, const ActionInfo&, const Context&)>;
    using ItemRule = std::function<bool(const Item&, const Storage&, const Context&)>;

    QuickAccess(std::size_t slots, Resolver resolve, ActionFilter filter = {});
    std::size_t size() const noexcept { return slots_.size(); }
    // Slot indices are zero-based. Out-of-range indices throw std::out_of_range.
    std::optional<QuickAccessBinding> binding(std::size_t slot) const;
    // Replaces a slot only when the chosen action is eligible and enabled.
    bool bind(std::size_t slot, QuickAccessBinding binding, const Context& context = {});
    void clear(std::size_t slot);
    // Swaps assignments, including empty and temporarily unavailable slots.
    void swap_slots(std::size_t first, std::size_t second);
    // Restore saved bindings, including temporarily unavailable ones.
    void restore(std::size_t slot, QuickAccessBinding binding);
    // Registers or replaces a matcher. Its ID can be saved with a binding.
    void set_rule(std::string id, ItemRule match);
    // Redirect concrete bindings after a merge or transfer; rule bindings stay put.
    void remap(const QuickAccessTarget& from, const QuickAccessTarget& to);

    Storage* resolve(const QuickAccessTarget& target, const Context& context = {}) const;
    ActionList choices(const QuickAccessTarget& target, const Context& context = {}) const;
    // For rules, combines actions across matching items, in storage order.
    ActionList binding_choices(const QuickAccessBinding& binding, const Context& context = {}) const;
    // Current stock in the resolved storage, independent of action availability.
    std::vector<Item> matching_items(const QuickAccessBinding& binding, const Context& context = {}) const;
    QuickAccessState inspect(std::size_t slot, const Context& context = {}) const;
    ActionResult activate(std::size_t slot, const Context& context = {}) const;

private:
    QuickAccessState inspect_binding(const QuickAccessBinding& binding, const Storage& storage,
                                     const Context& context) const;
    QuickAccessState inspect_item(const Item& item, const std::string& action_id,
                                  const Storage& storage, const Context& context) const;
    ActionList item_choices(const Item& item, const Storage& storage, const Context& context) const;
    Storage* resolve_binding(const QuickAccessBinding& binding, const Context& context) const;
    Resolver resolve_;
    ActionFilter filter_;
    std::map<std::string, ItemRule> rules_;
    std::vector<std::optional<QuickAccessBinding>> slots_;
};

} // namespace game_storage
