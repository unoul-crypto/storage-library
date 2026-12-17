#include "game_storage/ui.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace game_storage::ui {
namespace {
Quantity picker_step(Quantity configured, Quantity maximum) {
    if (configured > 0) return configured;
    if (maximum.integer()) return 1;
    const double count = maximum.as_double();
    const double spacing = count - std::nextafter(count, 0.0);
    return std::max(spacing, count > 0.01 ? 0.01 : count / 100);
}

Quantity step_amount(Quantity current, Quantity maximum, Quantity step, bool increase) {
    const auto value = current.integer(), limit = maximum.integer(), increment = step.integer();
    if (value && limit && increment) {
        if (increase) return *value + std::min(*limit - *value, *increment);
        return std::max(*increment, *value - *increment);
    }
    const double delta = increase ? step.as_double() : -step.as_double();
    return std::clamp(Quantity(current.as_double() + delta), step, maximum);
}

Quantity slider_amount(Quantity step, Quantity maximum, double ratio) {
    if (ratio <= 0) return step;
    if (ratio >= 1) return maximum;
    const double position = step.as_double() + (maximum.as_double() - step.as_double()) * ratio;
    if (!(Quantity(position) < maximum)) return maximum;
    const auto increment = step.integer(), limit = maximum.integer();
    if (increment && limit) {
        const auto count = static_cast<std::int64_t>(position);
        return std::max(*increment, count - count % *increment);
    }
    const double units = position / step.as_double();
    if (!std::isfinite(units)) return position;
    return std::clamp(Quantity(std::floor(units) * step.as_double()), step, maximum);
}

float clamp(float v, float max) { return std::clamp(v, 0.0f, std::max(0.0f, max)); }
Rect popup(Rect area, Point anchor, float width, float height) {
    width = std::min(width, area.width);
    height = std::min(height, area.height);
    return {std::clamp(anchor.x, area.x, area.x + area.width - width),
            std::clamp(anchor.y, area.y, area.y + area.height - height), width, height};
}
Rect thumb(Rect track, float offset, float maximum, float viewport, bool horizontal) {
    if (maximum <= 0) return {};
    const float length = horizontal ? track.width : track.height;
    const float size = std::min(length, std::max(20.0f, length * viewport / (viewport + maximum)));
    const float position = (length - size) * offset / maximum;
    return horizontal ? Rect{track.x + position, track.y, size, track.height}
                      : Rect{track.x, track.y + position, track.width, size};
}
}
bool Rect::contains(Point p) const noexcept {
    return width > 0 && height > 0 && p.x >= x && p.y >= y && p.x < x + width && p.y < y + height;
}
View::View(Metrics metrics) : metrics_(metrics) {
    for (float value : {metrics.title_height, metrics.header_height, metrics.row_height,
                       metrics.scrollbar, metrics.wheel_step, metrics.tooltip_width,
                       metrics.tooltip_row_height, metrics.menu_width, metrics.menu_row_height}) {
        if (!std::isfinite(value) || value <= 0) throw std::invalid_argument("UI dimensions must be positive and finite");
    }
    if (!std::isfinite(metrics.gap) || metrics.gap < 0 ||
        !std::isfinite(metrics.tooltip_delay) || metrics.tooltip_delay < 0)
        throw std::invalid_argument("Invalid UI spacing or tooltip delay");
}
void View::set_panels(std::vector<Panel> panels) {
    if (panels.size() > 2) throw std::invalid_argument("A view supports at most two storages");
    for (const auto& panel : panels) {
        if (!panel.storage) throw std::invalid_argument("Panel storage is null");
        if (panel.table.quantity_step < 0 || !std::isfinite(panel.table.quantity_step.as_double()))
            throw std::invalid_argument("Quantity step must be nonnegative and finite");
        if (!std::isfinite(panel.footer_height) || panel.footer_height < 0)
            throw std::invalid_argument("Panel footer height must be nonnegative and finite");
        for (const auto& column : panel.table.columns)
            if (!std::isfinite(column.width) || column.width <= 0)
                throw std::invalid_argument("Column width must be positive and finite");
    }
    panels_ = std::move(panels);
    states_.assign(panels_.size(), {});
    hover_.reset(); menu_.reset(); drag_.reset(); item_drag_.reset(); pending_quantity_.reset();
    quick_menu_.reset(); quick_drag_.reset();
    last_action_.reset(); last_actions_.clear(); last_drop_.reset(); last_quick_actions_.clear();
    hover_time_ = 0; menu_offset_ = 0; frame_ = {};
}
void View::set_shared_footer_height(float height) {
    if (!std::isfinite(height) || height < 0)
        throw std::invalid_argument("Shared footer height must be nonnegative and finite");
    shared_footer_height_ = height;
}
void View::set_quick_bar(QuickBarConfig config) {
    if (!std::isfinite(config.height) || config.height <= 0)
        throw std::invalid_argument("Quick access bar height must be positive and finite");
    if (!std::isfinite(config.minimum_slot_width) || config.minimum_slot_width <= 0)
        throw std::invalid_argument("Quick access slot width must be positive and finite");
    quick_bar_ = std::move(config);
    if (quick_menu_) frame_.menu.reset();
    quick_menu_.reset();
    frame_.quick_bar.reset();
    quick_drag_.reset();
    frame_.quick_drag.reset();
    last_quick_actions_.clear();
}
void View::layout(Rect bounds, const Context& context) {
    frame_.panels.clear();
    frame_.shared_footer = {};
    if (panels_.empty()) return;
    if (frame_.quick_bar) bounds.height -= frame_.quick_bar->bounds.height;
    const float shared_height = std::min(shared_footer_height_, bounds.height);
    const float panel_height = bounds.height - shared_height;
    frame_.shared_footer = {bounds.x, bounds.y + panel_height, bounds.width, shared_height};
    const float gap = panels_.size() == 2 ? std::min(metrics_.gap, bounds.width) : 0;
    const float width = (bounds.width - gap) / static_cast<float>(panels_.size());
    for (std::size_t p = 0; p < panels_.size(); ++p) {
        const auto& panel = panels_[p];
        auto& state = states_[p];
        PanelFrame f;
        f.title = panel.title;
        f.bounds = {bounds.x + static_cast<float>(p) * (width + gap), bounds.y, width, panel_height};
        const float footer_height = std::min(panel.footer_height, panel_height);
        const float table_height = panel_height - footer_height;
        f.footer = {f.bounds.x, bounds.y + table_height, width, footer_height};
        const float title = std::min(metrics_.title_height, table_height);
        const float header = std::min(metrics_.header_height, table_height - title);
        const float bar_x = std::min(metrics_.scrollbar, width);
        const float bar_y = std::min(metrics_.scrollbar, table_height - title - header);
        f.header = {f.bounds.x, bounds.y + title, std::max(0.0f, width - bar_x), header};
        f.body = {f.bounds.x, f.header.y + header, f.header.width,
                  std::max(0.0f, table_height - title - header - bar_y)};
        f.horizontal_track = {f.body.x, f.body.y + f.body.height, f.body.width, bar_y};
        f.vertical_track = {f.body.x + f.body.width, f.body.y, bar_x, f.body.height};
        auto items = panel.storage->items();
        if (panel.table.order) {
            const auto ordered = panel.table.order(items, context);
            std::map<ItemId, Item> original;
            for (const auto& item : items) original.emplace(item.id(), item);
            items.clear();
            for (const auto& item : ordered) {
                const auto it = original.find(item.id());
                if (it != original.end()) { items.push_back(it->second); original.erase(it); }
            }
        }
        f.total_rows = items.size();
        state.order.clear();
        state.order.reserve(items.size());
        for (const auto& item : items) state.order.push_back(item.id());
        const std::set<ItemId> visible_ids(state.order.begin(), state.order.end());
        for (auto it = state.selected.begin(); it != state.selected.end();) {
            if (!visible_ids.count(*it))
                it = state.selected.erase(it);
            else ++it;
        }
        if (state.anchor && !state.selected.count(*state.anchor)) state.anchor.reset();
        if (state.primary && !state.selected.count(*state.primary)) state.primary.reset();
        if (!state.primary && !state.selected.empty()) state.primary = *state.selected.begin();
        for (ItemId id : state.order) if (state.selected.count(id)) f.selected_ids.push_back(id);
        f.selected = state.primary;
        f.columns = panel.table.columns;
        float content_width = 0;
        for (const auto& column : f.columns) content_width += column.width;
        f.max_x = std::max(0.0f, content_width - f.body.width);
        f.max_y = std::max(0.0f, static_cast<float>(items.size()) * metrics_.row_height - f.body.height);
        state.x = clamp(state.x, f.max_x); state.y = clamp(state.y, f.max_y);
        f.scroll_x = state.x; f.scroll_y = state.y;
        f.horizontal_thumb = thumb(f.horizontal_track, state.x, f.max_x, f.body.width, true);
        f.vertical_thumb = thumb(f.vertical_track, state.y, f.max_y, f.body.height, false);
        const auto first = static_cast<std::size_t>(state.y / metrics_.row_height);
        for (std::size_t r = first; r < items.size() && f.body.height > 0; ++r) {
            const float y = f.body.y + static_cast<float>(r) * metrics_.row_height - state.y;
            if (y >= f.body.y + f.body.height) break;
            RowFrame row{items[r].id(), {f.body.x, y, f.body.width, metrics_.row_height}, {}};
            for (const auto& column : f.columns)
                row.cells.push_back(column.content ? column.content(items[r], *panel.storage, context) : Cell{});
            f.rows.push_back(std::move(row));
        }
        frame_.panels.push_back(std::move(f));
    }
}
void View::layout_menu(Rect bounds, const Context& context) {
    frame_.menu.reset();
    if (!menu_) return;
    if (!states_[menu_->panel].selected.count(menu_->item)) { menu_.reset(); return; }
    const auto& panel = panels_[menu_->panel];
    const auto& selected = frame_.panels[menu_->panel].selected_ids;
    std::vector<ActionInfo> actions;
    std::map<std::string, std::size_t> indices;
    for (ItemId id : selected) {
        const auto catalog = panel.storage->actions(id, context);
        if (catalog.status != ActionStatus::ready) continue;
        for (const auto& action : catalog.actions) {
            const auto inserted = indices.emplace(action.id, actions.size());
            if (inserted.second) actions.push_back(action);
            else {
                auto& combined = actions[inserted.first->second];
                if (action.enabled) { combined.enabled = true; combined.disabled_reason.clear(); }
                else if (!combined.enabled && combined.disabled_reason.empty())
                    combined.disabled_reason = action.disabled_reason;
            }
        }
    }
    std::vector<MenuEntry> entries;
    for (const auto& action : actions)
        entries.push_back({{}, action, panel.table.action_label ? panel.table.action_label(action, context) : action.id});
    place_menu(bounds, std::move(entries));
}
void View::place_menu(Rect bounds, std::vector<MenuEntry> entries) {
    const auto count = entries.size();
    const auto slots = static_cast<std::size_t>(std::clamp(
        static_cast<double>(bounds.height) / metrics_.menu_row_height, 1.0,
        static_cast<double>(std::max<std::size_t>(1, count))));
    menu_offset_ = std::min(menu_offset_, count > slots ? count - slots : 0);
    const auto visible = std::min(slots, count);
    MenuFrame f;
    f.bounds = popup(bounds, menu_anchor_, metrics_.menu_width,
                     static_cast<float>(std::max<std::size_t>(1, visible)) * metrics_.menu_row_height);
    f.more_above = menu_offset_ > 0; f.more_below = menu_offset_ + visible < count;
    for (std::size_t i = 0; i < visible; ++i) {
        auto& entry = entries[menu_offset_ + i];
        const float row_y = static_cast<float>(i) * metrics_.menu_row_height;
        entry.bounds = {f.bounds.x, f.bounds.y + row_y, f.bounds.width,
                        std::min(metrics_.menu_row_height, f.bounds.height - row_y)};
        f.entries.push_back(std::move(entry));
    }
    frame_.menu = std::move(f);
}
void View::place_tooltip(Rect bounds, Point anchor, Tooltip content) {
    if (content.empty()) return;
    const float height = static_cast<float>(content.size()) * metrics_.tooltip_row_height;
    frame_.tooltip = TooltipFrame{popup(bounds, anchor, metrics_.tooltip_width, height),
                                 std::move(content), metrics_.tooltip_row_height};
}
const Frame& View::update(Rect bounds, const Input& input, const Context& context) {
    for (float v : {bounds.x, bounds.y, bounds.width, bounds.height, input.mouse.x, input.mouse.y,
                    input.seconds, input.wheel_x, input.wheel_y})
        if (!std::isfinite(v)) throw std::invalid_argument("UI input must be finite");
    bounds.width = std::max(0.0f, bounds.width); bounds.height = std::max(0.0f, bounds.height);
    frame_.tooltip.reset(); frame_.drag.reset(); frame_.quantity.reset(); frame_.quick_drag.reset();
    last_action_.reset(); last_actions_.clear(); last_drop_.reset(); last_quick_actions_.clear();
    layout_quick_bar(bounds, context);
    frame_.captures_pointer = ((!panels_.empty() || frame_.quick_bar) && bounds.contains(input.mouse)) ||
                              menu_.has_value() || quick_menu_.has_value() || quick_drag_.has_value() ||
                              drag_.has_value() || item_drag_.has_value() || pending_quantity_.has_value();
    layout(bounds, context);
    if (input.escape) {
        menu_.reset(); hover_.reset(); hover_time_ = 0; drag_.reset();
        item_drag_.reset(); pending_quantity_.reset();
        quick_menu_.reset();
        quick_drag_.reset();
    }
    if (pending_quantity_) {
        auto& pending = *pending_quantity_;
        const Rect box = popup(bounds, {bounds.x + (bounds.width - 300) / 2,
                                         bounds.y + (bounds.height - 140) / 2}, 300, 140);
        QuantityFrame q;
        q.bounds = box;
        q.minus = {box.x + 12, box.y + 48, 32, 32};
        q.plus = {box.x + box.width - 44, box.y + 48, 32, 32};
        q.track = {q.minus.x + q.minus.width + 12, box.y + 58,
                   std::max(0.0f, q.plus.x - q.minus.x - q.minus.width - 24), 12};
        q.confirm = {box.x + 12, box.y + box.height - 44, (box.width - 36) / 2, 32};
        q.cancel = {q.confirm.x + q.confirm.width + 12, q.confirm.y, q.confirm.width, 32};
        if (input.left_pressed) {
            if (q.minus.contains(input.mouse) || q.plus.contains(input.mouse)) {
                pending.value = step_amount(pending.value, pending.maximum, pending.step,
                                            q.plus.contains(input.mouse));
            } else if (q.track.contains(input.mouse)) {
                pending.sliding = true;
            } else if (q.confirm.contains(input.mouse)) {
                pending.drop.quantity = pending.value;
                last_drop_ = std::move(pending.drop);
                pending_quantity_.reset();
                return frame_;
            } else if (q.cancel.contains(input.mouse)) {
                pending_quantity_.reset();
                return frame_;
            }
        }
        if (input.enter) {
            pending.drop.quantity = pending.value;
            last_drop_ = std::move(pending.drop);
            pending_quantity_.reset();
            return frame_;
        }
        if (!input.left_down) pending.sliding = false;
        if (pending.sliding && q.track.width > 0) {
            const auto ratio = std::clamp((input.mouse.x - q.track.x) / q.track.width, 0.0f, 1.0f);
            pending.value = slider_amount(pending.step, pending.maximum, ratio);
        }
        q.value = pending.value; q.maximum = pending.maximum;
        const double range = pending.maximum.as_double() - pending.step.as_double();
        const double position = range > 0 ? (pending.value.as_double() - pending.step.as_double()) / range
                                          : (pending.value == pending.maximum ? 1 : 0);
        q.thumb = {q.track.x + std::max(0.0f, q.track.width - 12) * static_cast<float>(position),
                   q.track.y - 4, 12, 20};
        frame_.quantity = q;
        frame_.captures_pointer = true;
        return frame_;
    }
    if (handle_quick_input(bounds, input, context)) return frame_;
    layout_menu(bounds, context);
    if (menu_ && frame_.menu) {
        hover_.reset(); hover_time_ = 0;
        if (frame_.menu->bounds.contains(input.mouse)) {
            if (input.wheel_y != 0) {
                const auto step = static_cast<std::size_t>(std::max(1.0f, std::abs(input.wheel_y)));
                menu_offset_ = input.wheel_y > 0 ? (menu_offset_ > step ? menu_offset_ - step : 0) : menu_offset_ + step;
                layout_menu(bounds, context);
            }
            if (input.left_pressed) {
                // Copy before executing: handlers can change the underlying storage.
                const auto entries = frame_.menu->entries;
                for (const auto& entry : entries) if (entry.bounds.contains(input.mouse)) {
                    const auto target = *menu_;
                    const auto selected = frame_.panels[target.panel].selected_ids;
                    bool close_menu = false;
                    for (ItemId id : selected) {
                        const auto result = panels_[target.panel].storage->execute_action(id, entry.action.id, context);
                        last_actions_.push_back(ActionEvent{target.panel, id, entry.action.id, result});
                        last_action_ = last_actions_.back();
                        if (result.status != ActionStatus::disabled) close_menu = true;
                    }
                    if (close_menu) menu_.reset();
                    layout_quick_bar(bounds, context);
                    layout(bounds, context); layout_menu(bounds, context);
                    break;
                }
            }
            return frame_;
        }
        if (input.left_pressed || input.right_pressed) { menu_.reset(); frame_.menu.reset(); }
        return frame_; // Dismissal never clicks through to another table.
    }
    if (!input.left_down) drag_.reset();
    if (drag_) {
        const auto& f = frame_.panels[drag_->panel];
        const auto track = drag_->horizontal ? f.horizontal_track : f.vertical_track;
        const auto handle = drag_->horizontal ? f.horizontal_thumb : f.vertical_thumb;
        const float travel = drag_->horizontal ? track.width - handle.width : track.height - handle.height;
        const float position = drag_->horizontal ? input.mouse.x - track.x : input.mouse.y - track.y;
        const float maximum = drag_->horizontal ? f.max_x : f.max_y;
        auto& offset = drag_->horizontal ? states_[drag_->panel].x : states_[drag_->panel].y;
        offset = travel > 0 ? clamp((position - drag_->offset) / travel * maximum, maximum) : 0;
    }
    for (std::size_t p = 0; p < frame_.panels.size(); ++p) {
        const auto& f = frame_.panels[p];
        if (f.bounds.contains(input.mouse) && !f.footer.contains(input.mouse) && !drag_) {
            states_[p].y = clamp(states_[p].y - input.wheel_y * metrics_.wheel_step, f.max_y);
            states_[p].x = clamp(states_[p].x - input.wheel_x * metrics_.wheel_step, f.max_x);
            if (input.left_pressed) {
                for (bool horizontal : {true, false}) {
                    const auto track = horizontal ? f.horizontal_track : f.vertical_track;
                    const auto handle = horizontal ? f.horizontal_thumb : f.vertical_thumb;
                    const float max = horizontal ? f.max_x : f.max_y;
                    if (max <= 0 || !track.contains(input.mouse)) continue;
                    const float pointer = horizontal ? input.mouse.x : input.mouse.y;
                    const float start = horizontal ? handle.x : handle.y;
                    const float size = horizontal ? handle.width : handle.height;
                    const float grab = handle.contains(input.mouse) ? pointer - start : size / 2;
                    drag_ = Drag{p, horizontal, grab};
                    const float travel = horizontal ? track.width - size : track.height - size;
                    const float origin = horizontal ? track.x : track.y;
                    auto& offset = horizontal ? states_[p].x : states_[p].y;
                    offset = travel > 0 ? clamp((pointer - origin - grab) / travel * max, max) : 0;
                }
            }
        }
    }
    layout(bounds, context);
    std::optional<Target> hit;
    if (!drag_ && !item_drag_ && !input.escape) for (std::size_t p = 0; p < frame_.panels.size(); ++p) {
        auto& f = frame_.panels[p];
        if (!f.body.contains(input.mouse)) continue;
        for (const auto& row : f.rows) if (row.bounds.contains(input.mouse)) {
            hit = Target{p, row.id}; f.hovered = row.id;
            if (input.left_pressed || input.right_pressed) {
                auto& state = states_[p];
                if (input.right_pressed) {
                    if (!state.selected.count(row.id)) {
                        state.selected.clear(); state.selected.insert(row.id); state.anchor = row.id;
                    }
                } else if (input.shift) {
                    state.selected.insert(row.id);
                    if (state.anchor) {
                        const auto start = std::find(state.order.begin(), state.order.end(), *state.anchor);
                        const auto end = std::find(state.order.begin(), state.order.end(), row.id);
                        if (start != state.order.end() && end != state.order.end()) {
                            const auto low = std::min(start, end), high = std::max(start, end);
                            state.selected.insert(low, high + 1);
                        }
                    } else state.anchor = row.id;
                } else if (input.ctrl) {
                    state.selected.insert(row.id); state.anchor = row.id;
                } else if (!(input.left_down && state.selected.count(row.id) && state.selected.size() > 1)) {
                    state.selected.clear(); state.selected.insert(row.id); state.anchor = row.id;
                }
                state.primary = row.id;
                f.selected = row.id;
                f.selected_ids.clear();
                for (ItemId id : state.order) if (state.selected.count(id)) f.selected_ids.push_back(id);
                if (input.left_pressed && input.left_down)
                    item_drag_ = ItemDrag{p, input.mouse, f.selected_ids, false};
            }
            break;
        }
    }
    if (!hit || !hover_ || hit->panel != hover_->panel || hit->item != hover_->item ||
        input.wheel_y != 0 || input.wheel_x != 0) hover_time_ = 0;
    else hover_time_ += std::max(0.0f, input.seconds);
    hover_ = hit;
    if (item_drag_) {
        auto& dragging = *item_drag_;
        const float dx = input.mouse.x - dragging.origin.x, dy = input.mouse.y - dragging.origin.y;
        if ((input.left_down || input.left_released) && dx * dx + dy * dy >= 36) dragging.active = true;
        if (dragging.active) {
            DragFrame visual{dragging.panel, dragging.items, input.mouse, {}, {}, {}};
            const auto quick_slot = hit_quick_slot(input.mouse);
            if (dragging.items.size() == 1 && !panels_[dragging.panel].storage_key.empty())
                visual.quick_slot = quick_slot;
            for (std::size_t p = 0; p < frame_.panels.size(); ++p) {
                if (!frame_.panels[p].body.contains(input.mouse)) continue;
                visual.destination_panel = p;
                for (const auto& row : frame_.panels[p].rows)
                    if (row.bounds.contains(input.mouse)) { visual.target_item = row.id; break; }
                break;
            }
            frame_.drag = visual;
            frame_.tooltip.reset(); hover_time_ = 0;
            if (input.left_released || !input.left_down) {
                if (visual.quick_slot) {
                    assign_quick_slot(*visual.quick_slot, dragging, input.mouse, context);
                    layout_quick_bar(bounds, context);
                    layout_quick_menu(bounds, context);
                } else if (visual.destination_panel && *visual.destination_panel != dragging.panel &&
                    !dragging.items.empty()) {
                    DropEvent drop{dragging.panel, *visual.destination_panel, dragging.items,
                                   visual.target_item, {}};
                    if (drop.items.size() == 1 && panels_[dragging.panel].table.drag_quantity) {
                        const auto item = panels_[dragging.panel].storage->item(drop.items.front());
                        if (item) {
                            const auto maximum = panels_[dragging.panel].table.drag_quantity(
                                *item, *panels_[dragging.panel].storage, context);
                            Quantity step;
                            if (maximum > 0 && std::isfinite(maximum.as_double()))
                                step = picker_step(panels_[dragging.panel].table.quantity_step, maximum);
                            if (step > 0 && maximum > step)
                                pending_quantity_ = PendingQuantity{std::move(drop), maximum, maximum, step};
                            else last_drop_ = std::move(drop);
                        }
                    } else last_drop_ = std::move(drop);
                }
                frame_.drag.reset(); item_drag_.reset();
            }
            return frame_;
        }
        if (input.left_released || !input.left_down) item_drag_.reset();
    }
    if (hit && input.right_pressed) {
        menu_ = hit; menu_anchor_ = input.mouse; menu_offset_ = 0;
        hover_time_ = 0; layout_menu(bounds, context);
    } else if (hit && hover_time_ >= metrics_.tooltip_delay) {
        const auto& panel = panels_[hit->panel];
        const auto item = panel.storage->item(hit->item);
        if (item && panel.table.tooltip)
            place_tooltip(bounds, {input.mouse.x + 16, input.mouse.y + 20},
                          panel.table.tooltip(*item, *panel.storage, context));
    }
    return frame_;
}
} // namespace game_storage::ui
