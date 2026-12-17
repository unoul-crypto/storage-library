# Quick access

`game_storage::quick_access` manages game-owned slots and uses the existing
storage action providers. It requires only the core and can be used without the
table or raylib.

```cmake
find_package(game_storage 0.16 CONFIG REQUIRED COMPONENTS quick_access)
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

Each slot stores the storage key, item ID, and action ID. Two slots can refer
to the same item with different actions. `inspect` reports current availability.
`activate` rechecks access and calls `Storage::execute_action` when allowed.
An unavailable action or item leaves the binding in place. Save the fields from
`binding(slot)` in your own save data and load them with `restore(slot, binding)`.
The storage JSON contains storage data. Save the quick bar separately.

Splitting a stack leaves the slot with the original ID. For a merge or full
transfer, the game can call `remap(old_target, surviving_target)` after success.
Remapping keeps the action ID and rechecks it against the current item on use.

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

- Drag one row onto a slot. One eligible enabled action binds immediately.
  Multiple enabled actions open a choice menu. Cancel with Escape or click
  outside the menu. A slot keeps its previous assignment until a new one
  succeeds. The game receives no transfer event for this drop.
- Click a slot or press its shortcut to run the assigned action. A right click
  opens a menu to change the action or clear the slot. The current binding
  survives temporary loss of the item or action.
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

See the two-storage demo for drag assignment and remapping on transfers.
