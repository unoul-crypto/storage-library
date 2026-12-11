#include "game_storage/stacks.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace game_storage {
namespace {
bool positive(Quantity value) {
    return value > 0 && std::isfinite(value.as_double());
}

bool same_amount(Quantity a, Quantity b) {
    if (a == b) return true;
    if (a.integer() && b.integer()) return false;
    const auto low = std::min(a.as_double(), b.as_double());
    const auto high = std::max(a.as_double(), b.as_double());
    return low >= std::numeric_limits<double>::min() && low < high && high < 0x1p52 &&
           std::nextafter(low, high) == high;
}

QuantityResult subtract(Quantity total, Quantity amount) {
    if (const auto t = total.integer()) {
        if (const auto a = amount.integer()) return {StackStatus::success, *t - *a};
    }
    const auto t = total.as_double(), a = amount.as_double();
    const Quantity remaining = t - a;
    if (Quantity(t) != total || Quantity(a) != amount ||
        !positive(remaining) || !(remaining < total))
        return {StackStatus::quantity_precision_loss, 0};
    return {StackStatus::success, remaining};
}

QuantityResult add(Quantity a, Quantity b) {
    if (const auto left = a.integer()) {
        if (const auto right = b.integer()) {
            if (*left > std::numeric_limits<std::int64_t>::max() - *right)
                return {StackStatus::quantity_overflow, 0};
            return {StackStatus::success, *left + *right};
        }
    }
    const auto left = a.as_double(), right = b.as_double();
    const Quantity combined = left + right;
    if (!std::isfinite(combined.as_double())) return {StackStatus::quantity_overflow, 0};
    if (Quantity(left) != a || Quantity(right) != b || !(combined > a && combined > b))
        return {StackStatus::quantity_precision_loss, 0};
    return {StackStatus::success, combined};
}

void require_revisions(const Storage& storage, unsigned count) {
    if (storage.revision() > std::numeric_limits<std::uint64_t>::max() - count)
        throw std::overflow_error("Storage revision space exhausted");
}

StackStatus map_transfer(TransferResult status) {
    switch (status) {
    case TransferResult::transferred: return StackStatus::success;
    case TransferResult::item_not_found: return StackStatus::item_not_found;
    case TransferResult::duplicate_id: return StackStatus::duplicate_id;
    case TransferResult::same_storage: return StackStatus::same_storage;
    }
    return StackStatus::item_not_found;
}
}

StackOperations::StackOperations(StackConfig config) : config_(std::move(config)) {
    if (!config_.can_stack) throw std::invalid_argument("Stack compatibility callback is required");
    if (config_.quantity_property.empty()) throw std::invalid_argument("Quantity property must not be empty");
}

QuantityResult StackOperations::quantity(const Item& item) const {
    const auto value = item.entry_property(config_.quantity_property);
    if (!value) return {StackStatus::success, 1};
    Quantity count;
    if (const auto* integer = std::get_if<std::int64_t>(&value->data)) count = *integer;
    if (const auto* decimal = std::get_if<double>(&value->data)) count = *decimal;
    return positive(count) ? QuantityResult{StackStatus::success, count}
                           : QuantityResult{StackStatus::invalid_quantity, 0};
}

QuantityResult StackOperations::quantity(const Storage& storage, ItemId id) const {
    const auto item = storage.item(id);
    if (!item) return {StackStatus::item_not_found, 0};
    return quantity(*item);
}

QuantityResult StackOperations::max_quantity(const Item& item) const {
    if (!config_.max_quantity) return {StackStatus::success, std::numeric_limits<double>::max()};
    const auto limit = config_.max_quantity(item);
    return positive(limit) ? QuantityResult{StackStatus::success, limit}
                           : QuantityResult{StackStatus::invalid_stack_limit, 0};
}

StackResult StackOperations::extract_quantity(Storage& storage, ItemId id,
                                               Quantity amount) const {
    if (!positive(amount)) return {StackStatus::invalid_amount};
    const auto source = storage.item(id);
    if (!source) return {StackStatus::item_not_found};
    const auto count = quantity(*source);
    if (count.status != StackStatus::success) return {count.status};
    if (same_amount(amount, count.value)) {
        auto extracted = storage.extract(id);
        return {StackStatus::success, id, std::move(extracted)};
    }
    if (amount > count.value) return {StackStatus::insufficient_quantity};

    return move_part(storage, *source, count.value, amount, nullptr);
}

StackResult StackOperations::split(Storage& storage, ItemId id, Quantity amount) const {
    if (!positive(amount)) return {StackStatus::invalid_amount};
    const auto source = storage.item(id);
    if (!source) return {StackStatus::item_not_found};
    const auto count = quantity(*source);
    if (count.status != StackStatus::success) return {count.status};
    if (same_amount(amount, count.value)) return {StackStatus::not_partial};
    if (amount > count.value) return {StackStatus::insufficient_quantity};
    return move_part(storage, *source, count.value, amount, &storage);
}

StackResult StackOperations::transfer_quantity_to(Storage& source_storage, ItemId id,
                                                   Quantity amount,
                                                   Storage& destination) const {
    if (!positive(amount)) return {StackStatus::invalid_amount};
    if (&source_storage == &destination) return {StackStatus::same_storage};
    const auto source = source_storage.item(id);
    if (!source) return {StackStatus::item_not_found};
    const auto count = quantity(*source);
    if (count.status != StackStatus::success) return {count.status};
    if (same_amount(amount, count.value)) {
        const auto limit = max_quantity(*source);
        if (limit.status != StackStatus::success) return {limit.status};
        if (count.value > limit.value && !same_amount(count.value, limit.value))
            return {StackStatus::stack_limit_exceeded};
        const auto status = map_transfer(source_storage.transfer_to(id, destination));
        return {status, status == StackStatus::success ? id : 0};
    }
    if (amount > count.value) return {StackStatus::insufficient_quantity};
    return move_part(source_storage, *source, count.value, amount, &destination);
}

StackResult StackOperations::move_part(Storage& storage, const Item& source, Quantity total,
                                      Quantity amount, Storage* destination) const {
    const auto limit = max_quantity(source);
    if (limit.status != StackStatus::success) return {limit.status};
    if (amount > limit.value) {
        if (!same_amount(amount, limit.value)) return {StackStatus::stack_limit_exceeded};
        amount = limit.value;
    }
    const auto remainder = subtract(total, amount);
    if (remainder.status != StackStatus::success) return {remainder.status};

    Item part = source.new_instance();
    part.set_entry_property(config_.quantity_property, amount.to_value());
    auto source_data = source.item_data();
    auto remaining = source.entry_properties();
    remaining.insert_or_assign(config_.quantity_property, remainder.value.to_value());
    require_revisions(storage, destination == &storage ? 2 : 1);
    StackResult result{StackStatus::success, part.id()};
    if (!destination) result.extracted.emplace(part);
    else if (destination->add(part) != AddResult::added) return {StackStatus::duplicate_id};
    storage.replace_item_content(source.id(), std::move(source_data), std::move(remaining));
    return result;
}

StackResult StackOperations::merge(Storage& source_storage, ItemId source_id,
                                   Storage& destination, ItemId destination_id) const {
    if (&source_storage == &destination && source_id == destination_id)
        return {StackStatus::same_item};
    const auto source = source_storage.item(source_id);
    if (!source) return {StackStatus::item_not_found};
    const auto target = destination.item(destination_id);
    if (!target) return {StackStatus::destination_not_found};
    const auto source_count = quantity(*source);
    if (source_count.status != StackStatus::success) return {source_count.status};
    const auto target_count = quantity(*target);
    if (target_count.status != StackStatus::success) return {target_count.status};
    if (!config_.can_stack(*source, *target)) return {StackStatus::incompatible};
    auto sum = add(source_count.value, target_count.value);
    if (sum.status != StackStatus::success) return {sum.status};
    const auto limit = max_quantity(*target);
    if (limit.status != StackStatus::success) return {limit.status};
    if (sum.value > limit.value) {
        if (!same_amount(sum.value, limit.value)) return {StackStatus::stack_limit_exceeded};
        sum.value = limit.value;
    }

    auto target_data = target->item_data();
    auto combined = target->entry_properties();
    combined.insert_or_assign(config_.quantity_property, sum.value.to_value());
    require_revisions(destination, &source_storage == &destination ? 2 : 1);
    auto removed = source_storage.extract(source_id);
    if (!removed) return {StackStatus::item_not_found};
    destination.replace_item_content(destination_id, std::move(target_data), std::move(combined));
    return {StackStatus::success, destination_id};
}

} // namespace game_storage
