# Optional synchronization module

`game_storage::sync` compares two snapshots of the same storage timeline and
produces an incremental `Delta`. It depends only on the core. Enable it with
`GAME_STORAGE_BUILD_SYNC=ON` (the standalone default), or disable it when no
synchronization is needed.

```cmake
find_package(game_storage 0.12 CONFIG REQUIRED COMPONENTS sync)
target_link_libraries(my_game PRIVATE game_storage::sync)
```

Include `<game_storage/sync.hpp>`. The game owns networking, storage identity,
permissions, and decisions about which state is authoritative. This module
handles state comparison and checked application; it never executes actions or
game rules on the receiving side.

## Filter state for a client

Use a server-side `sync::ClientView` for each client/storage stream. A
`ClientViewFilter` explicitly constructs the data that client may receive:

```cpp
using namespace game_storage;

sync::ClientViewFilter filter;
filter.project_item = [](const Item& item, const Storage&, const Context& context)
    -> std::optional<sync::ProjectedItem> {
    if (item.item_data_value("private") == std::optional<Value>{true} &&
        !context.at("is_owner").as<bool>())
        return std::nullopt;

    sync::ProjectedItem result;
    for (const auto& key : {"name", "png"})
        if (const auto value = item.item_data_value(key)) result.item_data[key] = *value;
    if (const auto quantity = item.entry_property("quantity"))
        result.properties["quantity"] = *quantity;
    // result.type is empty by default; set a client adapter type if needed.
    return result;
};
filter.project_parameters = [](const Storage& source, const Context&) {
    Parameters result;
    if (const auto label = source.parameter("label")) result["label"] = *label;
    return result;
};

sync::ClientView view;
Context permissions{{"is_owner", false}};
view.refresh(server, filter, permissions); // server is the game's source Storage.
const std::string initial_snapshot = view.to_json();
// Send this filtered snapshot to the client, which loads it using Storage::load_json.
// After acknowledgement, keep the exact filtered baseline:
Storage confirmed;
confirmed.load_json(initial_snapshot);

// After data or permissions change, refresh even if server.revision() is unchanged:
view.refresh(server, filter, permissions);
const std::string sent_snapshot = view.to_json();
const auto packet = sync::make_delta(confirmed, view.storage()).to_json();
// Send packet; apply with the same sync::apply_delta API below.
// After acknowledgement, advance the baseline to sent_snapshot.
```

Returning `nullopt` hides an entire item; returning an empty `ProjectedItem` keeps
its ID visible with empty dictionaries and type. An absent `project_item`
callback hides all items. An absent `project_parameters` callback exposes no
storage parameters. Returned dictionaries completely define the client data;
there is no automatic copy of unreturned fields. They may contain computed
values and reconstructed nested dictionaries. Returning a whole nested value
also exposes all of its contents. The source ID and relative item order are
preserved; the saved adapter type is included only if explicitly returned in
`ProjectedItem::type`. A client adapter must accept the projected schema.

Each view begins with an empty snapshot at revision 0. `refresh` returns `true`
and advances that revision once if the visible data or order changes. Hidden
source changes and identical refreshes return `false` and leave the snapshot,
revision, and checksums unchanged. Several visible changes in one refresh count
as one revision. Changing permissions or the supplied filter can advance the view
without any source mutation. Newly hidden items produce removals; fields omitted
by a new projection disappear when its updated entries are applied on the client.

Always use the view's `to_json()` and `storage()` for both full snapshots and
deltas in this stream. Its revisions and checksums describe only the projected
state. An unfiltered server snapshot is not a valid baseline for a client view.
`storage()` exposes a read-only reference valid for the view's lifetime; its data
is replaced on a successful refresh. Copy snapshots through JSON when retaining
baselines or awaiting acknowledgement. Retain the view across updates; recreating
it starts a new revision history, requiring a fresh full snapshot and invalidation
of old pending packets in the game's protocol.

Callbacks receive the source storage and caller-supplied context, are evaluated
on every refresh, and must not mutate the source or view or reenter `refresh`.
The view does not retain callbacks or source references. It commits the entire
projected snapshot only after filtering and validation succeed. Callback errors,
invalid output, and revision overflow throw and leave the previous view unchanged.
Refresh successfully before sending data after a permission change; a failed
refresh still holds the previous permissions' snapshot. The source is never
changed by the view. Filtering data out of later updates cannot erase information
that a client has already received.

## Send an update

For clients allowed to receive the entire source storage, keep a baseline snapshot
for each client. A `Storage` can load one from JSON
without sharing mutable data with the server's live storage:

```cpp
using namespace game_storage;

Storage server;
Storage baseline;
baseline.load_json(server.to_json());

// Later, after game-validated changes to server:
const std::string target_snapshot = server.to_json();
Storage target;
target.load_json(target_snapshot);
const auto delta = sync::make_delta(baseline, target);
const std::string packet = delta.to_json();
// Send packet using the game's transport, tagged with the game's storage ID.

// Once that client confirms the update, replace its baseline:
baseline.load_json(target_snapshot);
```

Retain the target snapshot until acknowledgement. If the server changes again before
acknowledgement, recompute from the client's last confirmed baseline. Retain
per-client baselines only for the interval needed; when unavailable, send a full
`Storage::to_json()` snapshot.

## Receive an update

```cpp
const auto received = sync::Delta::from_json(packet);
switch (sync::apply_delta(client_storage, received)) {
case sync::ApplyStatus::applied:
    break;
case sync::ApplyStatus::revision_mismatch:
case sync::ApplyStatus::state_mismatch:
case sync::ApplyStatus::invalid_delta:
    // Request an authoritative full snapshot or a fresh delta.
    break;
}
```

`revision_mismatch` means the local revision differs from the packet's base.
`state_mismatch` means revisions match but the full base snapshot's checksum
differs, as can happen with a different storage or timeline. `invalid_delta`
means the packet cannot reconstruct its claimed target. None of these results
changes the receiving storage. An applied delta also preserves the local runtime
action provider. Parsing malformed JSON throws `std::invalid_argument`; handle
that at the network boundary. Allocation failures and invalid local data may
also throw. Use full snapshots to recover when delta application fails.

The packet contains base and target revisions, checksums, removed IDs, complete
states for added or changed entries, an optional replacement for storage
parameters, and an optional item order. Missing optional fields in the C++
`Delta` mean "unchanged"; the wire format represents them as `null`. IDs,
revisions, and checksums are decimal strings in JSON, preserving 64-bit values
in browser clients. Deltas can span multiple primitive operations. An unchanged
snapshot produces an empty delta.

The checksums detect accidental divergence; they are **not** authentication or
protection against malicious clients. The server must still validate requests
and send only authorized state. The game should also cap incoming packet size.
`make_delta` requires ordered snapshots from the
same timeline. Revisions alone do not identify a storage, so the game must use
its own stable storage ID in the surrounding protocol. The module is synchronous
and follows the core's single-threaded usage model.

To prepare filtered updates on a worker while the game changes live storage, use
the optional [threading module](threading.md). Its `SynchronizedStorage::snapshot()`
captures a coherent source state; `StorageSnapshot::load_into` restores that state
into a worker-owned `Storage`. Keep the worker's `ClientView` and client baselines
across snapshots so their independent revision histories continue.
