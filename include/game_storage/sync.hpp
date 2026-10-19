#pragma once

#include "storage.hpp"

namespace game_storage::sync {

// A complete entry state used by an incremental update. IDs are preserved.
struct ItemState {
    ItemId id = 0;
    std::string type;
    Parameters item_data;
    Parameters properties;
};

// Only explicitly returned fields enter the client snapshot. Source IDs are preserved.
struct ProjectedItem {
    Parameters item_data;
    Parameters properties;
    std::string type;
};

struct ClientViewFilter {
    // nullopt hides the entry. An absent callback hides all entries.
    std::function<std::optional<ProjectedItem>(const Item&, const Storage&, const Context&)> project_item;
    // An absent callback exposes no storage parameters.
    std::function<Parameters(const Storage&, const Context&)> project_parameters;
};

// Server-side state for one client/storage stream. No retained source or callbacks.
class ClientView {
public:
    // Re-evaluates filters even when the source revision is unchanged.
    // Returns true and advances once only when the projected snapshot changes.
    // Callbacks must not mutate source/view or reenter refresh. Exceptions preserve the view.
    bool refresh(const Storage& source, const ClientViewFilter& filter, const Context& context = {});
    const Storage& storage() const noexcept { return storage_; }
    std::uint64_t revision() const noexcept { return storage_.revision(); }
    std::string to_json() const { return storage_.to_json(); }

private:
    Storage storage_;
};

struct Delta {
    std::uint64_t base_revision = 0, target_revision = 0;
    std::uint64_t base_checksum = 0, target_checksum = 0;
    std::vector<ItemId> removed;
    std::vector<ItemState> upserted;
    std::optional<Parameters> parameters;
    std::optional<std::vector<ItemId>> order;

    std::string to_json() const;
    static Delta from_json(std::string_view json);
};

enum class ApplyStatus { applied, revision_mismatch, state_mismatch, invalid_delta };

// before and after must be snapshots of the same storage timeline, in order.
Delta make_delta(const Storage& before, const Storage& after);
// Never changes storage on a non-applied result. Runtime action provider survives.
ApplyStatus apply_delta(Storage& storage, const Delta& delta);

} // namespace game_storage::sync
