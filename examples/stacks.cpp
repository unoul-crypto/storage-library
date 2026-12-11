#include <game_storage/stacks.hpp>
#include <iostream>

using namespace game_storage;

int main() {
    Storage chest, backpack;
    Item fuel(Parameters{{"type", "fuel"}}, Parameters{{"quantity", 10}});
    chest.add(fuel);

    StackOperations stacks({[](const Item& a, const Item& b) {
        return a.adapter_type() == b.adapter_type() && a.item_data() == b.item_data();
    }});

    const auto moved = stacks.transfer_quantity_to(chest, fuel.id(), 2.5, backpack);
    const auto left = stacks.quantity(chest, fuel.id());
    const auto carried = stacks.quantity(backpack, moved.item_id);
    std::cout << "Chest: " << left.value.to_string() << ", backpack: " << carried.value.to_string() << '\n';
    return moved.status == StackStatus::success && left.value == 7.5 && carried.value == 2.5 ? 0 : 1;
}
