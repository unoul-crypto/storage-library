#include "game_storage/threading.hpp"
#include "storage_serialization.hpp"

#include <stdexcept>

namespace game_storage {
namespace {
// Prevent nested locks (including AB/BA across wrappers) on the calling thread.
thread_local bool storage_access_active = false;
}

SynchronizedStorage::LockedAccess::LockedAccess(std::mutex& mutex)
    : lock_(mutex, std::defer_lock) {
    if (storage_access_active)
        throw std::logic_error("Nested synchronized storage access is not supported");
    lock_.lock();
    storage_access_active = true;
}

SynchronizedStorage::LockedAccess::~LockedAccess() {
    storage_access_active = false;
}

StorageSnapshot SynchronizedStorage::snapshot() const {
    LockedAccess access(mutex_);
    return StorageSnapshot(storage_.revision(), storage_.parameters(), storage_.items());
}

std::string StorageSnapshot::to_json() const {
    return detail::encode_storage_snapshot(revision_, parameters_, items_);
}

void StorageSnapshot::load_into(Storage& destination) const {
    destination.load_json(to_json());
}
} // namespace game_storage
