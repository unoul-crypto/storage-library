#include <game_storage/threading.hpp>
#ifdef GAME_STORAGE_TEST_SYNC
#include <game_storage/sync.hpp>
#endif

#include <atomic>
#include <exception>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace game_storage;
namespace {
int checks = 0;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void check(bool condition, const char* message) { ++checks; require(condition, message); }

class ThreadErrors {
public:
    template<class Function> void run(Function&& function) noexcept {
        try { function(); }
        catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!error_) error_ = std::current_exception();
        }
    }
    void rethrow() const { if (error_) std::rethrow_exception(error_); } // After joins only.
private:
    std::mutex mutex_;
    std::exception_ptr error_;
};

void snapshots_and_callbacks() {
    SynchronizedStorage owner(Parameters{{"label", "Chest"}});
    Item item({{"nested", Value::Object{{"x", 1}}}}, {{"quantity", 2}});
    owner.write([&](Storage& storage) {
        storage.add(item);
        storage.set_item_adapter_type(item.id(), "game.item");
    });
    const auto snapshot = owner.snapshot();
    check(snapshot.revision() == 2 && snapshot.items().front().id() == item.id(),
          "Snapshot preserves revision and identity");
    check(snapshot.to_json() == owner.read([](const Storage& storage) { return storage.to_json(); }),
          "Snapshot uses the core JSON format exactly");
    owner.write([&](Storage& storage) {
        storage.set_entry_property(item.id(), "quantity", 5);
        storage.set_parameter("label", "Bag");
    });
    check(snapshot.items().front().entry_property("quantity") == std::optional<Value>{2} &&
          snapshot.parameters().at("label") == Value("Chest"), "Snapshot is detached from later writes");
    auto copied_item = snapshot.items().front();
    copied_item.set_item_data_value("nested", Value::Object{{"x", 9}});
    check(snapshot.items().front().item_data_value("nested")->as<Value::Object>().at("x") == Value(1),
          "Nested snapshot data has no mutable aliases");

    Storage restored;
    int provider_calls = 0;
    restored.set_action_provider([&](const Item&, const Storage&, const Context&) {
        ++provider_calls; return std::vector<Action>{};
    });
    snapshot.load_into(restored);
    restored.actions(item.id());
    check(restored.to_json() == snapshot.to_json() && provider_calls == 1,
          "Restoring a snapshot keeps data, revision, saved type and destination provider");

    owner.write([](Storage& storage) {
        storage.set_action_provider([](const Item&, const Storage&, const Context&) {
            return std::vector<Action>{{{"mark", true, {}},
                [](Storage& target, ItemId id, const Context&) { target.set_entry_property(id, "marked", true); }}};
        });
    });
    const auto action = owner.write([&](Storage& storage) { return storage.execute_action(item.id(), "mark"); });
    check(action.status == ActionStatus::executed && owner.snapshot().items().front().entry_property("marked") ==
          std::optional<Value>{true}, "Handlers can mutate the supplied Storage while the wrapper is locked");

    bool threw = false;
    try {
        owner.write([](Storage& storage) {
            storage.set_parameter("committed", true);
            throw std::runtime_error("Game error");
        });
    } catch (const std::runtime_error&) { threw = true; }
    check(threw && owner.read([](const Storage& storage) { return storage.parameter("committed"); }) ==
          std::optional<Value>{true}, "Exceptions release the lock but do not roll back completed writes");

    threw = false;
    try { owner.read([&](const Storage&) { owner.snapshot(); }); }
    catch (const std::logic_error&) { threw = true; }
    check(threw, "Reentering the same wrapper throws instead of waiting forever");
    SynchronizedStorage other;
    threw = false;
    try { owner.write([&](Storage&) { other.read([](const Storage&) {}); }); }
    catch (const std::logic_error&) { threw = true; }
    check(threw && other.read([](const Storage& storage) { return storage.size(); }) == 0,
          "Nested cross-wrapper locks are rejected and access guard recovers");
}

void concurrent_updates_and_snapshots() {
    SynchronizedStorage owner(Parameters{{"count", 0}});
    Item item(Parameters{}, Parameters{{"count", 0}});
    owner.write([&](Storage& storage) { storage.add(item); });
    std::promise<void> start;
    const auto gate = start.get_future().share();
    ThreadErrors errors;
    std::vector<std::thread> writers;
    constexpr int writer_count = 4, iterations = 300;
    for (int w = 0; w < writer_count; ++w) {
        writers.emplace_back([&] { errors.run([&] {
            gate.wait();
            for (int i = 0; i < iterations; ++i) {
                owner.write([&](Storage& storage) {
                    const auto next = storage.parameter("count")->as<std::int64_t>() + 1;
                    storage.set_parameter("count", next);
                    std::this_thread::yield();
                    storage.set_entry_property(item.id(), "count", next);
                });
            }
        }); });
    }
    std::thread reader([&] { errors.run([&] {
        gate.wait();
        for (int i = 0; i < 600; ++i) {
            const auto snapshot = owner.snapshot();
            const auto count = snapshot.parameters().at("count").as<std::int64_t>();
            require(snapshot.items().size() == 1 &&
                    snapshot.items().front().entry_property("count") == std::optional<Value>{Value(count)} &&
                    snapshot.revision() == 1 + 2 * static_cast<std::uint64_t>(count),
                    "Reader observed a partial write or an inconsistent revision");
        }
    }); });
    start.set_value();
    for (auto& thread : writers) thread.join();
    reader.join();
    errors.rethrow();
    const auto final = owner.snapshot();
    check(final.parameters().at("count") == Value(writer_count * iterations) &&
          final.revision() == 1 + 2 * writer_count * iterations,
          "Concurrent read-modify-write callbacks lose no updates and snapshots remain consistent");
}

void competing_extractions() {
    SynchronizedStorage owner;
    Item item;
    owner.write([&](Storage& storage) { storage.add(item); });
    std::promise<void> start;
    const auto gate = start.get_future().share();
    std::atomic<int> winners{0};
    ThreadErrors errors;
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i) workers.emplace_back([&] { errors.run([&] {
        gate.wait();
        const bool won = owner.write([&](Storage& storage) {
            if (!storage.contains(item.id())) return false;
            std::this_thread::yield();
            require(storage.extract(item.id()).has_value(), "Item vanished between check and extraction");
            return true;
        });
        if (won) ++winners;
    }); });
    start.set_value();
    for (auto& thread : workers) thread.join();
    errors.rethrow();
    check(winners == 1 && owner.snapshot().revision() == 2,
          "Check and extraction under one lock succeeds for exactly one caller");
}

#ifdef GAME_STORAGE_TEST_SYNC
void background_sync() {
    SynchronizedStorage owner;
    Item item({{"name", "Potion"}, {"secret", "SERVER_ONLY"}});
    owner.write([&](Storage& storage) { storage.add(item); });
    const auto before = owner.snapshot();
    owner.write([&](Storage& storage) { storage.set_item_data_value(item.id(), "name", "Elixir"); });
    const auto after = owner.snapshot();
    ThreadErrors errors;
    std::thread worker([before, after, &errors] { errors.run([&] {
        Storage source, baseline, receiver;
        sync::ClientView view;
        sync::ClientViewFilter filter;
        filter.project_item = [](const Item& current, const Storage&, const Context&) {
            return sync::ProjectedItem{{{"name", *current.item_data_value("name")}}, {}, {}};
        };
        before.load_into(source);
        view.refresh(source, filter);
        baseline.load_json(view.to_json()); receiver.load_json(view.to_json());
        after.load_into(source);
        view.refresh(source, filter);
        const auto wire = sync::make_delta(baseline, view.storage()).to_json();
        require(wire.find("SERVER_ONLY") == std::string::npos &&
                sync::apply_delta(receiver, sync::Delta::from_json(wire)) == sync::ApplyStatus::applied &&
                receiver.to_json() == view.to_json(), "Detached snapshots failed background filtered synchronization");
    }); });
    owner.write([&](Storage& storage) { storage.extract(item.id()); });
    worker.join();
    errors.rethrow();
    check(owner.snapshot().items().empty(), "Worker synchronizes snapshots while the live source changes");
}
#endif
} // namespace

int main() {
    try {
        snapshots_and_callbacks(); concurrent_updates_and_snapshots(); competing_extractions();
#ifdef GAME_STORAGE_TEST_SYNC
        background_sync();
#endif
        std::cout << "Passed " << checks << " threading checks\n";
    } catch (const std::exception& error) {
        std::cerr << "Check " << checks << " failed: " << error.what() << '\n';
        return 1;
    }
}
