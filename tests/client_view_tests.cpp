#include <game_storage/sync.hpp>

#include <iostream>
#include <limits>
#include <stdexcept>

using namespace game_storage;
namespace net = game_storage::sync;
namespace {
int checks = 0;
void check(bool condition, const char* message) {
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

bool flag(const Context& context, const std::string& key) {
    const auto it = context.find(key);
    return it != context.end() && it->second == Value(true);
}

net::ClientViewFilter public_filter() {
    net::ClientViewFilter filter;
    filter.project_item = [](const Item& item, const Storage&, const Context& context)
        -> std::optional<net::ProjectedItem> {
        if (item.item_data_value("hidden") == std::optional<Value>{true} && !flag(context, "reveal"))
            return std::nullopt;
        net::ProjectedItem result;
        result.item_data = {{"name", *item.item_data_value("name")}};
        if (flag(context, "details")) {
            result.properties = {{"quantity", *item.entry_property("quantity")}};
            result.type = "client.item";
        }
        return result;
    };
    filter.project_parameters = [](const Storage& source, const Context&) {
        return Parameters{{"label", *source.parameter("label")}};
    };
    return filter;
}

void filtering_and_revisions() {
    Storage server({{"label", "Chest"}, {"secret", "PRIVATE_STORAGE"}});
    Item visible({{"name", "Potion"}, {"secret", "PRIVATE_ITEM"}},
                 {{"quantity", 3}, {"secret", "PRIVATE_PROPERTY"}});
    Item hidden({{"name", "PRIVATE_HIDDEN_ITEM"}, {"hidden", true}}, {{"quantity", 8}});
    server.add(visible); server.add(hidden);
    server.set_item_adapter_type(visible.id(), "PRIVATE_ADAPTER");
    const auto original = server.to_json();
    const auto filter = public_filter();
    net::ClientView view;
    check(view.revision() == 0 && view.storage().size() == 0, "New view starts empty at revision zero");
    check(!view.refresh(server, {}) && view.revision() == 0,
          "Absent filters expose nothing even for a populated source");
    check(view.refresh(server, filter) && view.revision() == 1,
          "First visible state advances the independent view revision once");
    check(view.storage().contains(visible.id()) && !view.storage().contains(hidden.id()),
          "Filtering hides entire entries and preserves visible IDs");
    check(view.to_json().find("PRIVATE_") == std::string::npos,
          "Full client snapshot excludes private data, properties, parameters, and type");
    check(view.storage().item(visible.id())->entry_properties().empty() &&
          view.storage().item(visible.id())->adapter_type().empty(), "Unreturned item fields stay empty");
    check(server.to_json() == original, "Projection leaves the source unchanged");
    const auto first_snapshot = view.to_json();
    check(!view.refresh(server, filter) && view.to_json() == first_snapshot,
          "Identical refresh preserves revision and snapshot");

    server.set_parameter("secret", "PRIVATE_STORAGE_CHANGED");
    server.set_item_data_value(visible.id(), "secret", "PRIVATE_ITEM_CHANGED");
    server.set_entry_property(visible.id(), "quantity", 9);
    server.set_entry_property(hidden.id(), "quantity", 10);
    check(!view.refresh(server, filter) && view.to_json() == first_snapshot,
          "Server changes invisible to this client do not change its revision");
    Storage baseline;
    baseline.load_json(first_snapshot);
    const auto unchanged = net::make_delta(baseline, view.storage());
    check(unchanged.base_revision == unchanged.target_revision &&
          unchanged.upserted.empty() && !unchanged.parameters,
          "Hidden changes do not enter delta contents or revision");

    const auto source_revision = server.revision();
    check(view.refresh(server, filter, {{"details", true}}) && view.revision() == 2 &&
          server.revision() == source_revision, "Permission changes refresh without a source mutation");
    check(view.storage().item(visible.id())->entry_property("quantity") == std::optional<Value>{9} &&
          view.storage().item(visible.id())->adapter_type() == "client.item",
          "Projection supplies permitted properties and a client adapter type");
    const auto packet = net::make_delta(baseline, view.storage()).to_json();
    check(packet.find("PRIVATE_") == std::string::npos, "Filtered delta excludes private fields");
    Storage receiver;
    receiver.load_json(first_snapshot);
    check(net::apply_delta(receiver, net::Delta::from_json(packet)) == net::ApplyStatus::applied &&
          receiver.to_json() == view.to_json(), "Filtered snapshots and deltas reconstruct identical client state");

    baseline.load_json(view.to_json());
    check(view.refresh(server, filter) && view.revision() == 3,
          "Revoking field permissions advances view revision");
    const auto revoked = net::make_delta(baseline, view.storage());
    check(net::apply_delta(receiver, revoked) == net::ApplyStatus::applied &&
          receiver.item(visible.id())->entry_properties().empty() &&
          receiver.item(visible.id())->adapter_type().empty(),
          "Delta removes fields and type that are no longer permitted");

    net::ClientView privileged;
    check(privileged.refresh(server, filter, {{"reveal", true}, {"details", true}}) &&
          privileged.revision() == 1 && privileged.storage().contains(hidden.id()) &&
          !view.storage().contains(hidden.id()), "Client views keep independent policies and revision histories");
    Storage privileged_baseline, privileged_receiver;
    privileged_baseline.load_json(privileged.to_json());
    privileged_receiver.load_json(privileged.to_json());
    check(privileged.refresh(server, filter, {{"details", true}}), "Item permission can be revoked");
    const auto hidden_again = net::make_delta(privileged_baseline, privileged.storage());
    check(hidden_again.removed == std::vector<ItemId>{hidden.id()} &&
          net::apply_delta(privileged_receiver, hidden_again) == net::ApplyStatus::applied &&
          !privileged_receiver.contains(hidden.id()), "Revoking visibility removes the item on the client");

    server.set_parameter("label", "Bag");
    server.set_item_data_value(visible.id(), "name", "Elixir");
    check(view.refresh(server, filter) && view.revision() == 4,
          "Multiple visible source changes count as one refresh revision");
    baseline.load_json(view.to_json());
    receiver.load_json(view.to_json());
    check(view.refresh(server, {}) && view.revision() == 5, "Clearing policy removes all projected data");
    check(net::apply_delta(receiver, net::make_delta(baseline, view.storage())) == net::ApplyStatus::applied &&
          receiver.size() == 0 && receiver.parameters().empty(), "Empty policy clears receiver items and parameters");
}

void ordering_and_failures() {
    Storage source;
    Item a, hidden, b;
    source.add(a); source.add(hidden); source.add(b);
    net::ClientViewFilter filter;
    filter.project_item = [hidden_id = hidden.id()](const Item& item, const Storage&, const Context&)
        -> std::optional<net::ProjectedItem> {
        if (item.id() == hidden_id) return std::nullopt;
        return net::ProjectedItem{};
    };
    net::ClientView view;
    view.refresh(source, filter);
    check(view.storage().items()[0].id() == a.id() && view.storage().items()[1].id() == b.id(),
          "Visible items retain source order across hidden entries");
    Storage baseline, receiver;
    baseline.load_json(view.to_json()); receiver.load_json(view.to_json());
    const auto moved = source.extract(a.id());
    source.add(*moved);
    check(view.refresh(source, filter) && view.revision() == 2, "Visible order change advances revision");
    const auto reordered = net::make_delta(baseline, view.storage());
    check(reordered.order && net::apply_delta(receiver, reordered) == net::ApplyStatus::applied &&
          receiver.items()[0].id() == b.id(), "Order changes synchronize through existing delta API");

    const auto previous = view.to_json();
    auto failing = filter;
    failing.project_parameters = [](const Storage&, const Context&) { return Parameters{{"new", true}}; };
    failing.project_item = [a_id = a.id()](const Item& item, const Storage&, const Context&)
        -> std::optional<net::ProjectedItem> {
        if (item.id() == a_id) throw std::runtime_error("Game filter failed");
        return net::ProjectedItem{{{"new", true}}, {}, {}};
    };
    bool threw = false;
    try { view.refresh(source, failing); } catch (const std::runtime_error&) { threw = true; }
    check(threw && view.to_json() == previous, "Late item callback failure leaves data and revision unchanged");
    failing = filter;
    failing.project_parameters = [](const Storage&, const Context&) -> Parameters {
        throw std::runtime_error("Parameter filter failed");
    };
    threw = false;
    try { view.refresh(source, failing); } catch (const std::runtime_error&) { threw = true; }
    check(threw && view.to_json() == previous, "Parameter callback failure preserves view");
    failing.project_parameters = [](const Storage&, const Context&) {
        return Parameters{{"invalid", std::numeric_limits<double>::infinity()}};
    };
    threw = false;
    try { view.refresh(source, failing); } catch (const std::invalid_argument&) { threw = true; }
    check(threw && view.to_json() == previous, "Invalid projected data cannot partially commit");
    source.set_item_data_value(a.id(), "hidden_invalid", std::numeric_limits<double>::infinity());
    check(!view.refresh(source, filter), "Excluded nonserializable source fields never enter the snapshot");
}
} // namespace

int main() {
    try {
        filtering_and_revisions(); ordering_and_failures();
        std::cout << "Passed " << checks << " client view checks\n";
    } catch (const std::exception& error) {
        std::cerr << "Check " << checks << " failed: " << error.what() << '\n';
        return 1;
    }
}
