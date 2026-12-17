# Quick access

`game_storage::quick_access` manages game-owned slots and uses the existing
storage action providers. It requires only the core and can be used without the
table or raylib.

```cmake
find_package(game_storage 0.18 CONFIG REQUIRED COMPONENTS quick_access)
target_link_libraries(my_game PRIVATE game_storage::quick_access)
```

```cpp
#include <game_storage/quick_access.hpp>
using namespace game_storage;

QuickAccess bar(5, [&](const std::string& key, const Context&) -> Storage* {
    return key == "backpack" ? &backpack : nullptr;
}, [](const Item&, const Storage&, const ActionInfo& action, const Context&) {
    return action.id == "equip" || action.id == "light";
});

QuickAccessTarget target{"backpack", lantern_id};
auto choices = bar.choices(target, context);
if (bar.bind(0, {target, "equip"}, context))
    bar.activate(0, context);
```

The resolver maps stable game-defined keys to storages that are accessible in
the current context. Return null while a storage is inaccessible. Keys
distinguish storages that contain the same item ID after copying or loading.
An optional filter controls which actions the quick bar can use. Providers,
resolvers, and filters may be called repeatedly, so keep catalog and permission
checks free of side effects. Keep resolved storages alive for the call.

An item binding stores the storage key, item ID, and action ID. Two slots can refer
to the same item with different actions. `inspect` reports current availability.
`activate` rechecks access and calls `Storage::execute_action` when allowed.
An unavailable action or item leaves the binding in place. Save the fields from
`binding(slot)` in your own save data and load them with `restore(slot, binding)`.
The storage JSON contains storage data. Save the quick bar separately.

Splitting a stack leaves the slot with the original ID. For a merge or full
transfer, the game can call `remap(old_target, surviving_target)` after success.
Remapping keeps the action ID and rechecks it against the current item on use.

## Rule bindings

Register a matcher under a stable rule ID. For example, a slot can use any medkit
in the backpack:

```cpp
bar.set_rule("medkit", [](const Item& item, const Storage&, const Context&) {
    return item.item_data_value("type") == std::optional<Value>{"medkit"};
});
bar.restore(0, QuickAccessBinding::by_rule("backpack", "medkit", "use"));
```

The storage resolver still controls access. Each activation looks up the current
items in insertion order and uses the first match whose assigned action has an
enabled handler and passes the quick access filter. The game defines what the
action does, including reducing or removing a stack. Once a stack is gone, the
same slot uses the next eligible stack. When stock returns, the slot becomes
available again.

A rule binding saves the storage key, rule ID, and action ID. Its item ID is zero.
The game registers the matcher code, and can restore bindings before the rule or
items are available. Use `bind` to validate a new assignment against current
items, or `restore` to set the assignment even when the backpack is empty.
Rules keep their storage key when concrete bindings are remapped after transfers.

## Built-in bar

Set `Panel::storage_key` to the corresponding resolver key and attach the model
with `View::set_quick_bar`. A table is needed for drag assignment. The bar can
also run by itself, including when a game closes its storage tables.

```cpp
view.set_panels({{&backpack, "Backpack", table, 0, "backpack"}});
game_storage::ui::QuickBarConfig quick;
quick.access = &bar;
quick.item_content = [](const Item& item, const QuickAccessBinding&, const Context&) {
    return game_storage::ui::Cell{item.item_data_value("name")->as<std::string>(), {}};
};
quick.action_label = table.action_label;
view.set_quick_bar(std::move(quick));
```

- Drag one row onto a slot. If a rule is offered, the player chooses between
  the specific item and the rule first. One eligible enabled action binds
  immediately after choosing the binding type. Multiple enabled actions open an
  action menu. Cancel with Escape or click outside either menu. A slot keeps its
  previous assignment until a new one succeeds.
- Click a slot or press its shortcut to run the assigned action. A right click
  opens a menu to change the action or clear the slot. The current binding
  survives temporary loss of the item or action.
- Set `QuickBarConfig::drop_rule` to return a registered rule ID that matches the
  dragged item. The rule searches the storage the item came from. Set
  `rule_label` to display a choice such as `Any medkit in backpack`. An empty
  rule ID offers just the specific item. Editing the action of a rule slot keeps
  its rule.
- Set `QuickBarConfig::stock_label` to format the current stock, for example
  `x4` or `2.5 L`. The callback receives the matching items across all stacks
  in the resolved storage, including items whose action is temporarily disabled.
  With an item binding, the list contains at most one item. The game can use
  `QuickAccess::matching_items` to build the same display in its own UI.
- An unavailable slot shows the action's reason or a default label. Hovering
  also shows the reason in a tooltip. Use `QuickBarConfig::unavailable_label`
  to provide game-specific text such as `No medkits`. Return an empty string
  to use the default behavior.
- Drag an assigned slot to an empty slot to move it. Drop it on an occupied
  slot to swap assignments. Keys stay with their slot positions. Escape or a
  drop outside the bar cancels the gesture. Custom UIs can use
  `QuickAccess::swap_slots` with the same model, including unavailable bindings.
- Set the slot count in the `QuickAccess` constructor. The bar wraps into
  additional rows to fit the available width. Use `QuickBarConfig::minimum_slot_width`
  and `height` to control the preferred slot width and row height.
- The default raylib input maps the top-row keys 1 through 9 and 0 to slots 0
  through 9. Pass your own list of raylib keys to replace these shortcuts.
  With custom input, set `Input::quick_slots_pressed` to the pressed slot indices.
  `View::last_quick_actions()` gives activation results for the current update.

For example, with a 12-slot model, this assigns Q and E to the last two slots.
The key list and display labels are indexed from zero. Use `KEY_NULL` and an
empty label to leave a slot clickable without a shortcut.

```cpp
const std::vector<KeyboardKey> keys{
    KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR, KEY_FIVE, KEY_SIX,
    KEY_SEVEN, KEY_EIGHT, KEY_NINE, KEY_ZERO, KEY_Q, KEY_E
};
quick.key_labels = std::vector<std::string>{"1", "2", "3", "4", "5", "6",
                                            "7", "8", "9", "0", "Q", "E"};
view.set_quick_bar(std::move(quick));
// Each frame:
auto input = game_storage::ui::RaylibRenderer::poll_input(keys);
```

In the two-storage demo, Q starts bound to any health potion in the backpack.
The backpack has two stacks so you can use the same shortcut after one runs out.
