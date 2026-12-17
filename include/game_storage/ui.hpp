#pragma once

#include "quantity.hpp"
#include "quick_access.hpp"
#include <set>

namespace game_storage::ui {

struct Point { float x = 0, y = 0; };
struct Rect {
    float x = 0, y = 0, width = 0, height = 0;
    bool contains(Point p) const noexcept;
};

// PNG is an application-defined asset key (a path with the default renderer).
struct Cell { std::string text; std::string png; };
using Tooltip = std::vector<Cell>;
struct Column {
    std::string title;
    float width = 180;
    std::function<Cell(const Item&, const Storage&, const Context&)> content;
};
struct TableConfig {
    std::vector<Column> columns;
    // May reorder or filter the supplied snapshots. Foreign/duplicate IDs are ignored.
    std::function<std::vector<Item>(std::vector<Item>, const Context&)> order;
    std::function<Tooltip(const Item&, const Storage&, const Context&)> tooltip;
    std::function<std::string(const ActionInfo&, const Context&)> action_label;
    // Optional stack size for a single dragged row. Values at or below the step skip the picker.
    std::function<Quantity(const Item&, const Storage&, const Context&)> drag_quantity;
    // Zero chooses the default step for the quantity. Set a positive step for measured goods.
    Quantity quantity_step = 0;
};
struct Panel {
    Storage* storage = nullptr; // Must outlive the view and its update calls.
    std::string title;
    TableConfig table;
    float footer_height = 0; // Reserved for game-owned UI below this table.
    std::string storage_key; // Stable QuickAccess resolver key, when drag binding is enabled.
};
struct QuickBarConfig {
    QuickAccess* access = nullptr; // Game-owned, must outlive the view.
    float height = 68; // Preferred height per row.
    std::function<Cell(const Item&, const QuickAccessBinding&, const Context&)> item_content;
    std::function<std::string(const ActionInfo&, const Context&)> action_label;
    std::optional<std::vector<std::string>> key_labels; // Defaults to 1 through 9 and 0.
    float minimum_slot_width = 120; // Wrap into another row when this width no longer fits.
    // Optional rule offered alongside the concrete item on drop.
    std::function<std::string(const Item&, const Storage&, const Context&)> drop_rule;
    std::function<std::string(const std::vector<Item>&, const QuickAccessBinding&, const Context&)> stock_label;
    // Empty result uses the action's reason or a default for the current status.
    std::function<std::string(const QuickAccessBinding&, const ActionResult&, const Context&)> unavailable_label;
    std::function<std::string(const QuickAccessBinding&, const Context&)> rule_label;
};
struct Metrics {
    float title_height = 40, header_height = 32, row_height = 44;
    float scrollbar = 14, gap = 16, wheel_step = 44;
    float tooltip_delay = 0.45f, tooltip_width = 320;
    float tooltip_row_height = 44, menu_width = 300, menu_row_height = 48;
};
struct Input {
    Point mouse;
    float wheel_y = 0, wheel_x = 0, seconds = 0;
    bool left_pressed = false, left_down = false;
    bool right_pressed = false, escape = false;
    bool ctrl = false, shift = false;
    bool left_released = false, enter = false;
    std::vector<std::size_t> quick_slots_pressed;
};
struct RowFrame { ItemId id; Rect bounds; std::vector<Cell> cells; };
struct PanelFrame {
    std::string title;
    Rect bounds, header, body, horizontal_track, horizontal_thumb, vertical_track, vertical_thumb;
    Rect footer; // Game-owned region; no built-in behavior.
    std::vector<Column> columns;
    std::vector<RowFrame> rows; // Only rows intersecting the viewport.
    std::size_t total_rows = 0;
    float scroll_x = 0, scroll_y = 0, max_x = 0, max_y = 0;
    std::optional<ItemId> selected, hovered;
    std::vector<ItemId> selected_ids; // Selected items in the current display order.
};
struct TooltipFrame { Rect bounds; Tooltip content; float row_height = 44; };
enum class QuickBindingChoice { item, rule };
struct MenuEntry {
    Rect bounds;
    ActionInfo action;
    std::string label;
    bool clears_slot = false;
    std::optional<QuickBindingChoice> binding_choice{};
};
struct MenuFrame {
    Rect bounds;
    std::vector<MenuEntry> entries;
    bool more_above = false, more_below = false;
};
struct DragFrame {
    std::size_t source_panel;
    std::vector<ItemId> items;
    Point pointer;
    std::optional<std::size_t> destination_panel;
    std::optional<ItemId> target_item;
    std::optional<std::size_t> quick_slot;
};
struct QuantityFrame {
    Rect bounds, minus, plus, track, thumb, confirm, cancel;
    Quantity value = 1, maximum = 1;
};
struct QuickSlotFrame {
    Rect bounds;
    std::string key_label;
    std::optional<QuickAccessBinding> binding;
    ActionResult availability{ActionStatus::action_not_found, {}};
    Cell item;
    std::string action_label;
    std::string stock_label;
    std::string unavailable_label;
};
struct QuickBarFrame { Rect bounds; std::vector<QuickSlotFrame> slots; };
struct QuickDragFrame { std::size_t source; std::optional<std::size_t> destination; Point pointer; };
struct Frame {
    std::vector<PanelFrame> panels;
    Rect shared_footer; // Full-width game-owned region below both panels (or one panel).
    std::optional<TooltipFrame> tooltip;
    std::optional<MenuFrame> menu;
    std::optional<DragFrame> drag;
    std::optional<QuantityFrame> quantity;
    bool captures_pointer = false;
    std::optional<QuickBarFrame> quick_bar;
    std::optional<QuickDragFrame> quick_drag;
};
struct ActionEvent { std::size_t panel; ItemId item; std::string action; ActionResult result; };
struct QuickActionEvent { std::size_t slot; QuickAccessBinding binding; ActionResult result; };
struct DropEvent {
    std::size_t source_panel, destination_panel;
    std::vector<ItemId> items;
    std::optional<ItemId> target_item;
    std::optional<Quantity> quantity; // Set for a single stack after confirmation.
};

// No window, graphics API, asset loading, or game loop ownership.
class View {
public:
    explicit View(Metrics metrics = {});
    void set_panels(std::vector<Panel> panels); // Zero, one, or two; resets UI state.
    void set_shared_footer_height(float height); // Zero disables the shared region.
    void set_quick_bar(QuickBarConfig config); // A null model disables the bar.
    const Frame& update(Rect bounds, const Input& input, const Context& context = {});
    const Frame& frame() const noexcept { return frame_; }
    const std::optional<ActionEvent>& last_action() const noexcept { return last_action_; }
    const std::vector<ActionEvent>& last_actions() const noexcept { return last_actions_; }
    const std::optional<DropEvent>& last_drop() const noexcept { return last_drop_; }
    const std::vector<QuickActionEvent>& last_quick_actions() const noexcept { return last_quick_actions_; }

private:
    struct State {
        float x = 0, y = 0;
        std::set<ItemId> selected;
        std::optional<ItemId> anchor, primary;
        std::vector<ItemId> order;
    };
    struct Target { std::size_t panel; ItemId item; };
    struct Drag { std::size_t panel; bool horizontal; float offset; };
    struct ItemDrag { std::size_t panel; Point origin; std::vector<ItemId> items; bool active = false; };
    struct PendingQuantity { DropEvent drop; Quantity value, maximum, step; bool sliding = false; };
    struct QuickMenu {
        std::size_t slot;
        QuickAccessBinding binding;
        bool can_clear;
        std::optional<QuickAccessBinding> rule_choice{};
    };
    struct QuickDrag { std::size_t slot; Point origin; bool active = false; };
    Metrics metrics_;
    float shared_footer_height_ = 0;
    std::vector<Panel> panels_;
    std::vector<State> states_;
    Frame frame_;
    std::optional<Target> hover_, menu_;
    std::optional<Drag> drag_;
    std::optional<ItemDrag> item_drag_;
    std::optional<PendingQuantity> pending_quantity_;
    QuickBarConfig quick_bar_;
    std::optional<QuickMenu> quick_menu_;
    std::optional<QuickDrag> quick_drag_;
    Point menu_anchor_;
    float hover_time_ = 0;
    std::size_t menu_offset_ = 0;
    std::optional<ActionEvent> last_action_;
    std::vector<ActionEvent> last_actions_;
    std::optional<DropEvent> last_drop_;
    std::vector<QuickActionEvent> last_quick_actions_;
    void layout(Rect bounds, const Context& context);
    void layout_menu(Rect bounds, const Context& context);
    void place_menu(Rect bounds, std::vector<MenuEntry> entries);
    void place_tooltip(Rect bounds, Point anchor, Tooltip content);
    void layout_quick_bar(Rect bounds, const Context& context);
    void layout_quick_menu(Rect bounds, const Context& context);
    std::optional<std::size_t> hit_quick_slot(Point point) const;
    void assign_quick_slot(std::size_t slot, const ItemDrag& drag, Point anchor, const Context& context);
    bool assign_or_choose_action(std::size_t slot, QuickAccessBinding binding, const Context& context);
    bool handle_quick_input(Rect bounds, const Input& input, const Context& context);
    void activate_quick_slot(std::size_t slot, const Context& context);
};

} // namespace game_storage::ui
