#include <game_storage/raylib_renderer.hpp>
#include <game_storage/stacks.hpp>
#include <algorithm>
#include <memory>
#include <string>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

using namespace game_storage;
namespace gui = game_storage::ui;

gui::Rect move_button(gui::Rect footer) {
    return {footer.x + footer.width - 206, footer.y + 9, 192, std::max(0.0f, footer.height - 18)};
}

const std::vector<KeyboardKey> quick_keys{
    KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR, KEY_FIVE, KEY_SIX,
    KEY_SEVEN, KEY_EIGHT, KEY_NINE, KEY_ZERO, KEY_Q, KEY_E
};

struct Demo {
    Storage chest, bag;
    QuickAccess quick{quick_keys.size(), [this](const std::string& key, const Context&) -> Storage* {
        if (key == "chest") return &chest;
        if (key == "backpack") return &bag;
        return nullptr;
    }, [](const Item&, const Storage&, const ActionInfo& action, const Context&) {
        return action.id != "discard" && action.id != "sell";
    }};
    gui::View view;
    gui::RaylibRenderer renderer;
    StackOperations stacks{StackConfig{
        [](const Item& a, const Item& b) {
            return a.adapter_type() == b.adapter_type() && a.item_data() == b.item_data();
        }, "quantity", [](const Item&) { return std::int64_t{10}; }}};
    bool smoke = false;
    int frames = 0;

    explicit Demo(bool test) : smoke(test) {
        chest.set_parameter("capacity", 40);
        bag.set_parameter("capacity", 20);
        for (int i = 0; i < 35; ++i) {
            chest.add(Item(Parameters{{"name", std::string(i % 2 ? "Moonstone" : "Health potion")},
                            {"kind", i % 2 ? "Gemstone" : "Consumable"}, {"value", 10 + i * 3},
                            {"png", i % 2 ? "assets/gem.png" : "assets/potion.png"}},
                            Parameters{{"quantity", i % 4 + 1}}));
        }
        for (int i = 0; i < 12; ++i)
            bag.add(Item(Parameters{{"name", "Moonstone"}, {"kind", "Gemstone"},
                                    {"value", 24 + i}, {"png", "assets/gem.png"}},
                         Parameters{{"quantity", 1}}));
        for (int quantity : {1, 3})
            bag.add(Item({{"name", "Health potion"}, {"kind", "Consumable"}, {"value", 10},
                          {"png", "assets/potion.png"}}, {{"quantity", quantity}}));
        auto provider = [this](const Item& item, const Storage&, const Context&) {
            std::vector<Action> actions{
                {{"inspect", true, {}}, [](Storage& storage, ItemId id, const Context&) {
                    storage.set_item_data_value(id, "inspected", true);
                }},
                {{"sell", false, "Visit a merchant to sell"}, {}},
                {{"discard", true, {}}, [](Storage& storage, ItemId id, const Context&) { storage.extract(id); }}
            };
            if (item.item_data_value("kind") == std::optional<Value>{"Consumable"})
                actions.push_back({{"drink", true, {}}, [this](Storage& storage, ItemId id, const Context&) {
                    stacks.extract_quantity(storage, id, 1);
                }});
            return actions;
        };
        chest.set_action_provider(provider); bag.set_action_provider(provider);
        gui::TableConfig table;
        table.columns = {
            {"ITEM", 230, [](const Item& item, const Storage&, const Context&) {
                return gui::Cell{item.item_data_value("name")->as<std::string>(),
                                 item.item_data_value("png")->as<std::string>()};
            }},
            {"CATEGORY", 170, [](const Item& item, const Storage&, const Context&) {
                return gui::Cell{item.item_data_value("kind")->as<std::string>(), {}};
            }},
            {"VALUE", 100, [](const Item& item, const Storage&, const Context& context) {
                const auto multiplier = context.at("price_multiplier").as<std::int64_t>();
                return gui::Cell{std::to_string(item.item_data_value("value")->as<std::int64_t>() * multiplier) + " G", {}};
            }},
            {"QTY", 75, [this](const Item& item, const Storage&, const Context&) {
                return gui::Cell{stacks.quantity(item).value.to_string(), {}};
            }},
            {"NOTES", 220, [](const Item& item, const Storage&, const Context&) {
                return gui::Cell{item.item_data_value("inspected") ? "Inspected" : "Unknown properties", {}};
            }}
        };
        table.order = [](std::vector<Item> items, const Context&) {
            std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
                return a.item_data_value("name")->as<std::string>() < b.item_data_value("name")->as<std::string>();
            });
            return items;
        };
        table.tooltip = [this](const Item& item, const Storage&, const Context&) {
            return gui::Tooltip{{item.item_data_value("name")->as<std::string>(),
                                 item.item_data_value("png")->as<std::string>()},
                                {"Quantity: " + stacks.quantity(item).value.to_string(), {}},
                                {"Right-click for actions", {}}};
        };
        table.action_label = [](const ActionInfo& action, const Context&) {
            if (action.id == "inspect") return std::string("Inspect item");
            if (action.id == "sell") return std::string("Sell to merchant");
            if (action.id == "drink") return std::string("Drink potion");
            return std::string("Discard item");
        };
        table.drag_quantity = [this](const Item& item, const Storage&, const Context&) {
            const auto result = stacks.quantity(item);
            return result.status == StackStatus::success ? result.value : Quantity{1};
        };
        view.set_panels({{&chest, "01 / CHEST", table, 55, "chest"},
                         {&bag, "02 / BACKPACK", table, 55, "backpack"}});
        quick.set_rule("health_potion", [](const Item& item, const Storage&, const Context&) {
            return item.item_data_value("name") == std::optional<Value>{"Health potion"};
        });
        quick.bind(10, QuickAccessBinding::by_rule("backpack", "health_potion", "drink"));
        gui::QuickBarConfig quick_bar;
        quick_bar.access = &quick;
        quick_bar.minimum_slot_width = 170;
        quick_bar.item_content = [](const Item& item, const QuickAccessBinding&, const Context&) {
            return gui::Cell{item.item_data_value("name")->as<std::string>(),
                             item.item_data_value("png")->as<std::string>()};
        };
        quick_bar.action_label = table.action_label;
        quick_bar.key_labels = std::vector<std::string>{"1", "2", "3", "4", "5", "6",
                                                        "7", "8", "9", "0", "Q", "E"};
        quick_bar.drop_rule = [this](const Item& item, const Storage& storage, const Context&) -> std::string {
            if (&storage == &bag && item.item_data_value("name") == std::optional<Value>{"Health potion"})
                return "health_potion";
            return {};
        };
        quick_bar.rule_label = [](const QuickAccessBinding&, const Context&) {
            return "Any health potion";
        };
        quick_bar.stock_label = [this](const std::vector<Item>& items, const QuickAccessBinding&, const Context&) {
            double total = 0;
            for (const auto& item : items) {
                const auto quantity = stacks.quantity(item);
                if (quantity.status == StackStatus::success) total += quantity.value.as_double();
            }
            return "x" + Quantity(total).to_string();
        };
        quick_bar.unavailable_label = [](const QuickAccessBinding& binding, const ActionResult& state,
                                         const Context&) -> std::string {
            if (binding.rule_id == "health_potion" && state.status == ActionStatus::item_not_found)
                return "No potions";
            return {};
        };
        view.set_quick_bar(std::move(quick_bar));
        if (smoke) {
            const auto potion = chest.items().front().id();
            quick.bind(0, {{"chest", potion}, "drink"});
            quick.bind(11, {{"chest", potion}, "inspect"});
        }
        view.set_shared_footer_height(54);
        renderer.set_custom_drawer([this](std::optional<std::size_t> panel, gui::Rect area) {
            if (panel) {
                const Storage& storage = *(*panel == 0 ? &chest : &bag);
                const auto capacity = storage.parameter("capacity")->as<std::int64_t>();
                const float ratio = std::min(1.0f, static_cast<float>(storage.size()) / static_cast<float>(capacity));
                const auto label = std::to_string(storage.size()) + " / " + std::to_string(capacity) + " items";
                DrawText(label.c_str(), static_cast<int>(area.x + 12), static_cast<int>(area.y + 7), 16,
                         {230, 237, 244, 255});
                const float bar_width = std::max(0.0f, area.width - 24);
                DrawRectangle(static_cast<int>(area.x + 12), static_cast<int>(area.y + 34),
                              static_cast<int>(bar_width), 8, {17, 24, 35, 255});
                DrawRectangle(static_cast<int>(area.x + 12), static_cast<int>(area.y + 34),
                              static_cast<int>(bar_width * ratio), 8, {91, 215, 181, 255});
            } else {
                DrawText("CUSTOM AREA / GAME-OWNED CONTROLS", static_cast<int>(area.x + 14),
                         static_cast<int>(area.y + 18), 16, {151, 168, 188, 255});
                const auto button = move_button(area);
                DrawRectangleRec({button.x, button.y, button.width, button.height}, {37, 73, 84, 255});
                DrawText("MOVE SELECTED  >", static_cast<int>(button.x + 12),
                         static_cast<int>(button.y + 9), 16, {230, 237, 244, 255});
            }
        });
    }
    void tick() {
        auto input = gui::RaylibRenderer::poll_input(quick_keys);
        if (smoke) {
            input = {};
            input.mouse = {100, 211.0f + static_cast<float>(frames) * 44.0f};
            input.seconds = 0.6f;
            if (frames < 3) {
                input.left_pressed = true;
                input.ctrl = frames == 1;
                input.shift = frames == 2;
            }
        }
        const gui::Rect area{24, 118, static_cast<float>(GetScreenWidth()) - 48,
                             static_cast<float>(GetScreenHeight()) - 170};
        const Context context{{"price_multiplier", 2}};
        const bool menu_was_open = view.frame().menu.has_value() || view.frame().quantity.has_value();
        const auto& frame = view.update(area, input, context);
        if (view.last_drop()) {
            const auto drop = *view.last_drop();
            Storage& source = drop.source_panel == 0 ? chest : bag;
            Storage& destination = drop.destination_panel == 0 ? chest : bag;
            const auto capacity = destination.parameter("capacity")->as<std::int64_t>();
            for (ItemId id : drop.items) {
                if (static_cast<std::int64_t>(destination.size()) >= capacity) break;
                const auto count = stacks.quantity(source, id);
                if (count.status != StackStatus::success) continue;
                const auto amount = drop.quantity.value_or(count.value);
                const auto moved = stacks.transfer_quantity_to(source, id, amount, destination);
                if (moved.status != StackStatus::success) continue;
                const std::string from = drop.source_panel == 0 ? "chest" : "backpack";
                const std::string to = drop.destination_panel == 0 ? "chest" : "backpack";
                if (moved.item_id == id) quick.remap({from, id}, {to, id});
                if (drop.target_item && destination.contains(*drop.target_item)) {
                    const auto merged = stacks.merge(destination, moved.item_id, destination, *drop.target_item);
                    if (merged.status == StackStatus::success)
                        quick.remap({to, moved.item_id}, {to, merged.item_id});
                }
            }
        }
        if (!menu_was_open && input.left_pressed && frame.shared_footer.contains(input.mouse) &&
            move_button(frame.shared_footer).contains(input.mouse)) {
            const auto capacity = bag.parameter("capacity")->as<std::int64_t>();
            for (ItemId id : frame.panels[0].selected_ids) {
                if (static_cast<std::int64_t>(bag.size()) >= capacity) break;
                if (chest.transfer_to(id, bag) == TransferResult::transferred)
                    quick.remap({"chest", id}, {"backpack", id});
            }
            view.update(area, {}, context);
        }
        BeginDrawing();
        ClearBackground({12, 18, 28, 255});
        DrawText("STORAGE / EXPLORER", 24, 24, 28, {230, 237, 244, 255});
        DrawText("Two storages. Your data, presentation and actions.", 24, 66, 18, {151, 168, 188, 255});
        renderer.draw(frame, input.mouse);
        DrawText("Drag to slot: assign  /  1-0, Q, E: use slot  /  Right-click: actions  /  Ctrl or Shift: select", 24,
                 GetScreenHeight() - 32, 16, {151, 168, 188, 255});
        EndDrawing();
        ++frames;
        if (smoke && frames == 4) TakeScreenshot("storage-ui.png");
    }
};

#ifdef __EMSCRIPTEN__
std::unique_ptr<Demo> demo;
void web_frame() { demo->tick(); }
#endif
int main(int argc, char** argv) {
    const bool smoke = argc > 1 && std::string(argv[1]) == "--smoke";
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | (smoke ? FLAG_WINDOW_HIDDEN : 0));
    InitWindow(1120, 700, "Storage Library - Table Demo");
    SetExitKey(KEY_NULL); // Escape dismisses menus; the host owns application exit.
    SetTargetFPS(60);
#ifdef __EMSCRIPTEN__
    demo = std::make_unique<Demo>(smoke);
    emscripten_set_main_loop(web_frame, 0, 1);
#else
    {
        Demo app(smoke);
        while (!WindowShouldClose() && (!smoke || app.frames < 5)) app.tick();
    }
    CloseWindow();
#endif
    return 0;
}
