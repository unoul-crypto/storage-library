#pragma once

#include "game_storage/storage.hpp"

namespace game_storage::detail {
// Shared by live storage and detached snapshots so their wire format stays identical.
std::string encode_storage_snapshot(std::uint64_t revision, const Parameters& parameters,
                                    const std::vector<Item>& items);
}
