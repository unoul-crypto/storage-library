#pragma once

#include "storage.hpp"
#include <mutex>

namespace game_storage {

// Detached data only, with no action provider. Copies own all nested values.
class StorageSnapshot {
public:
    std::uint64_t revision() const noexcept { return revision_; }
    const Parameters& parameters() const noexcept { return parameters_; }
    const std::vector<Item>& items() const noexcept { return items_; }
    std::string to_json() const;
    // Destination must be owned by the caller or protected by its own wrapper.
    void load_into(Storage& destination) const;

private:
    friend class SynchronizedStorage;
    StorageSnapshot(std::uint64_t revision, Parameters parameters, std::vector<Item> items)
        : revision_(revision), parameters_(std::move(parameters)), items_(std::move(items)) {}
    std::uint64_t revision_;
    Parameters parameters_;
    std::vector<Item> items_;
};

// Owns its Storage. All access to the live state goes through this wrapper.
class SynchronizedStorage {
public:
    explicit SynchronizedStorage(Parameters parameters = {}) : storage_(std::move(parameters)) {}
    SynchronizedStorage(const SynchronizedStorage&) = delete;
    SynchronizedStorage& operator=(const SynchronizedStorage&) = delete;
    SynchronizedStorage(SynchronizedStorage&&) = delete;
    SynchronizedStorage& operator=(SynchronizedStorage&&) = delete;

    // Callbacks run under an exclusive lock, including action providers/handlers.
    // Do not retain aliases to Storage or enter another wrapper from a callback.
    template<class Function>
    auto read(Function&& function) const -> std::invoke_result_t<Function, const Storage&> {
        using Result = std::invoke_result_t<Function, const Storage&>;
        static_assert(!std::is_reference_v<Result> && !std::is_pointer_v<Result>,
                      "Return owning values, not aliases to locked storage");
        LockedAccess access(mutex_);
        return std::invoke(std::forward<Function>(function), std::as_const(storage_));
    }

    template<class Function>
    auto write(Function&& function) -> std::invoke_result_t<Function, Storage&> {
        using Result = std::invoke_result_t<Function, Storage&>;
        static_assert(!std::is_reference_v<Result> && !std::is_pointer_v<Result>,
                      "Return owning values, not aliases to locked storage");
        LockedAccess access(mutex_);
        return std::invoke(std::forward<Function>(function), storage_);
    }

    StorageSnapshot snapshot() const;

private:
    class LockedAccess {
    public:
        explicit LockedAccess(std::mutex& mutex);
        ~LockedAccess();
        LockedAccess(const LockedAccess&) = delete;
        LockedAccess& operator=(const LockedAccess&) = delete;
    private:
        std::unique_lock<std::mutex> lock_;
    };
    mutable std::mutex mutex_;
    Storage storage_;
};

} // namespace game_storage
