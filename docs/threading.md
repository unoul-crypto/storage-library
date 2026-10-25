# Optional threading module

Enable `GAME_STORAGE_BUILD_THREADING=ON` and link `game_storage::threading`.
The option defaults to OFF. This module depends on the core and CMake's
`Threads::Threads`; it does not require UI, stacks, sync, or an event system.

```sh
cmake -S . -B build/threaded -DGAME_STORAGE_BUILD_THREADING=ON
cmake --build build/threaded --config Release
ctest --test-dir build/threaded -C Release --output-on-failure
```

For an installed package built with the option enabled:

```cmake
find_package(game_storage 0.13 CONFIG REQUIRED COMPONENTS threading)
target_link_libraries(my_game PRIVATE game_storage::threading)
```

## Protect access to live storage

`SynchronizedStorage` owns its `Storage`. Call `read` for const access and `write`
for mutable access. Both acquire the same exclusive mutex for the complete
callback, including construction of its return value. Group related checks and
changes inside one callback:

```cpp
#include <game_storage/threading.hpp>
using namespace game_storage;

SynchronizedStorage shared(Parameters{{"label", "Chest"}});
Item potion({{"name", "Potion"}});
shared.write([&](Storage& storage) { storage.add(potion); });

const auto taken = shared.write([id = potion.id()](Storage& storage) {
    if (!storage.contains(id)) return std::optional<Item>{};
    return storage.extract(id);
});
const auto items = shared.read([](const Storage& storage) { return storage.items(); });
```

The core's revision rules still apply: one `write` callback may perform several
mutations and advance revision several times. Other wrapper calls cannot observe
its intermediate state. A callback exception releases the mutex and propagates;
completed changes remain, so `write` is not a rollback transaction.

Action providers and handlers invoked inside a callback run under that lock. They
may use the supplied raw `Storage` normally. Do not call `read`, `write`, or
`snapshot` on any wrapper from inside a wrapper callback: nested access on the
same thread throws `std::logic_error`, including access to another wrapper. This
avoids recursive locking and opposite lock ordering. Combined transfers between
two protected wrappers are not part of this module yet.

Callbacks must not retain pointers, references, views, iterators, or closures
that provide later access to the live `Storage`. Return owning values. Direct
pointer/reference returns are rejected at compile time; aliases hidden inside
other objects remain the caller's responsibility. Avoid waiting for other threads
or running long tasks under the lock. Captured game data and callback arguments
need their own synchronization if other threads modify them. The wrapper must
outlive all calls; it cannot be copied or moved.

## Capture one coherent state

`snapshot()` copies items, storage parameters, and revision under a single lock
and returns an owning `StorageSnapshot`. It preserves item IDs, saved adapter
types, nested data, and insertion order. It does not copy runtime action providers.

```cpp
const auto frozen = shared.snapshot();
const auto revision = frozen.revision();
const auto& parameters = frozen.parameters();
const auto& items = frozen.items();

// These operations use only detached data, with no lock on shared:
const std::string json = frozen.to_json();
Storage local;
frozen.load_into(local);
```

The snapshot's accessors expose const references to its own data. Snapshot copies
are independent; concurrent reads of a stable snapshot are supported. Publish it
through the game's thread-safe queue or capture it by value when starting a worker.
Do not assign or destroy an instance while another thread accesses that instance.

Serialization takes place after the source lock is released, uses the same JSON
format as `Storage::to_json`, and may reject values such as nonfinite doubles.
`load_into` restores the saved revision and replaces a caller-owned destination
atomically using the core loader; its existing runtime action provider survives.
The destination must be thread-local or protected by a `write` callback.

For background synchronization, keep a worker-owned `Storage`, `ClientView`, and
per-client confirmed baseline across updates. For each queued snapshot, load it
into that local storage, refresh the client view with a coherent copy of the
client permissions, and build its delta. This lets the game thread continue
changing the live source. Server snapshots contain all data; apply the client
filter before sending data to a restricted client. See [sync](sync.md).

## WebAssembly builds

Use a separate build directory for threaded WebAssembly. With this module enabled,
CMake propagates `-pthread` through core compilation and final linking. The game
must compile its other linked code for pthreads too. Choose a worker pool with
`-sPTHREAD_POOL_SIZE=...` or arrange asynchronous worker startup; avoid blocking
the browser UI thread. Browser deployment requires appropriate COOP/COEP headers.
These requirements come from [Emscripten's pthreads documentation](https://emscripten.org/docs/porting/pthreads.html).

The test target preallocates eight workers and enables runtime exit. CI executes
its concurrency tests in Node and also keeps the regular non-threaded WebAssembly
build. Passing Node tests does not configure a game's browser hosting headers.
