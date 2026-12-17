#include <game_storage/quick_access.hpp>

#include <iostream>
#include <stdexcept>

using namespace game_storage;
namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void bindings_and_availability() {
    Storage original;
    Item item;
    original.add(item);
    original.set_action_provider([](const Item&, const Storage&, const Context& ctx) {
        const bool powered = ctx.count("power") != 0;
        const auto mark = [](Storage& storage, ItemId id, const Context&) {
            storage.set_entry_property(id, "used", true);
        };
        return std::vector<Action>{{{"equip", true, {}}, mark},
                                   {{"light", powered, "Needs power"}, mark},
                                   {{"discard", true, {}}, mark},
                                   {{"missing", true, {}}, {}}};
    });
    Storage copied = original;
    QuickAccess bar(3, [&](const std::string& key, const Context& ctx) -> Storage* {
        if (key == "original") return &original;
        if (key == "copy" && !ctx.count("locked")) return &copied;
        return nullptr;
    }, [](const Item&, const Storage&, const ActionInfo& action, const Context& context) {
        return action.id != "discard" && !context.count("restricted");
    });
    const QuickAccessTarget target{"copy", item.id()};
    check(bar.choices(target).actions.size() == 2, "Only eligible actions with handlers appear");
    check(bar.bind(0, {target, "equip"}) &&
          bar.bind(1, {target, "light"}, {{"power", true}}), "Two slots may bind different actions of one item");
    check(!bar.bind(0, {target, "discard"}) && !bar.bind(0, {target, "light"}) &&
          bar.binding(0)->action_id == "equip", "Rejected assignment leaves the old binding");
    check(bar.inspect(1).result.status == ActionStatus::disabled &&
          bar.activate(1).status == ActionStatus::disabled && bar.binding(1).has_value(),
          "A slot rechecks dynamic eligibility of its action at activation");
    check(bar.activate(1, {{"locked", true}, {"power", true}}).status == ActionStatus::item_not_found,
          "Resolver can remove access to a storage");
    check(bar.inspect(0, {{"restricted", true}}).result.status == ActionStatus::disabled &&
          bar.activate(0, {{"restricted", true}}).status == ActionStatus::disabled &&
          !copied.item(item.id())->entry_property("used"), "A stricter filter blocks existing bindings");
    check(bar.activate(0).status == ActionStatus::executed &&
          copied.item(item.id())->entry_property("used") == std::optional<Value>{true} &&
          !original.item(item.id())->entry_property("used"), "Storage keys disambiguate copied item IDs");
    const auto taken = copied.extract(item.id());
    check(bar.inspect(1).result.status == ActionStatus::item_not_found && bar.binding(1).has_value(),
          "A missing item does not erase the binding");
    copied.add(*taken);
    check(bar.activate(1, {{"power", true}}).status == ActionStatus::executed,
          "A binding works again when its item and action become available");
    bar.remap(target, {"original", item.id()});
    check(bar.binding(0)->target.storage_key == "original" &&
          bar.binding(1)->action_id == "light", "Remap moves only target identities");
    bar.clear(0);
    bar.restore(2, {{"later", item.id()}, "equip"});
    check(!bar.binding(0) && bar.inspect(2).result.status == ActionStatus::item_not_found &&
          bar.binding(2).has_value(), "Can clear a slot and restore an unavailable binding");
}
void rule_follows_usable_items() {
    Storage backpack, chest;
    const Item first({{"type", "medkit"}}), second({{"type", "medkit"}});
    const Item blocked({{"type", "medkit"}, {"expired", true}});
    const Item stone({{"type", "stone"}});
    backpack.add(stone);
    backpack.add(blocked);
    backpack.add(first);
    backpack.add(second);
    chest.add(first);
    backpack.set_action_provider([](const Item& item, const Storage&, const Context&) {
        return std::vector<Action>{{{"use", !item.item_data_value("expired"), "Expired"},
            [](Storage& source, ItemId id, const Context&) { source.extract(id); }}};
    });
    QuickAccess bar(1, [&](const std::string& key, const Context& context) -> Storage* {
        if (key == "backpack" && !context.count("locked")) return &backpack;
        if (key == "chest") return &chest;
        return nullptr;
    });
    const auto saved = QuickAccessBinding::by_rule("backpack", "medkit", "use");
    bar.restore(0, saved);
    check(bar.inspect(0).result.status == ActionStatus::item_not_found, "Unknown rule stays dormant");
    bar.set_rule("medkit", [](const Item& item, const Storage&, const Context&) {
        return item.item_data_value("type") == std::optional<Value>{"medkit"};
    });
    const auto choices = bar.binding_choices(saved).actions;
    const auto stock = bar.matching_items(saved);
    check(stock.size() == 3 && stock.front().id() == blocked.id() &&
          bar.matching_items(saved, {{"locked", true}}).empty(),
          "Stock includes disabled matches in the authorized storage only");
    check(choices.size() == 1 && choices.front().enabled &&
          bar.inspect(0).item->id() == first.id(), "Rule skips disabled and unrelated items");
    check(bar.activate(0, {{"locked", true}}).status == ActionStatus::item_not_found &&
          backpack.contains(first.id()), "Rule obeys storage access");
    check(bar.activate(0).status == ActionStatus::executed && !backpack.contains(first.id()) &&
          bar.inspect(0).item->id() == second.id(), "Rule continues with the next stack");
    bar.remap({"backpack", second.id()}, {"chest", first.id()});
    check(bar.activate(0).status == ActionStatus::executed && !backpack.contains(second.id()) &&
          bar.binding(0)->target.storage_key == "backpack" && chest.contains(first.id()),
          "Remap keeps rules scoped to their original storage");
    check(bar.activate(0).status == ActionStatus::disabled && backpack.contains(blocked.id()) &&
          backpack.contains(stone.id()), "A dormant rule never consumes a wrong or disabled item");
    backpack.add(first);
    check(bar.activate(0).status == ActionStatus::executed && !backpack.contains(first.id()),
          "Adding stock reactivates the saved rule");
}
}

int main() {
    try { bindings_and_availability(); rule_follows_usable_items(); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
