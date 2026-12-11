#include "game_storage/quantity.hpp"

#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace game_storage {
namespace {
constexpr double integer_upper_bound = 0x1p63;
}

Quantity::Quantity(double value) noexcept : number_(value) {
    if (value >= -integer_upper_bound && value < integer_upper_bound && std::trunc(value) == value)
        number_ = static_cast<std::int64_t>(value);
}

std::optional<std::int64_t> Quantity::integer() const noexcept {
    if (const auto* n = std::get_if<std::int64_t>(&number_)) return *n;
    return std::nullopt;
}

double Quantity::as_double() const noexcept {
    if (const auto n = integer()) return static_cast<double>(*n);
    return std::get<double>(number_);
}

Value Quantity::to_value() const {
    if (const auto n = integer()) return *n;
    return std::get<double>(number_);
}

std::string Quantity::to_string() const {
    if (const auto n = integer()) return std::to_string(*n);
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(12) << std::get<double>(number_);
    return stream.str();
}

bool operator<(Quantity a, Quantity b) noexcept {
    const auto left = a.integer(), right = b.integer();
    if (left && right) return *left < *right;
    // Inside the signed integer range, nonintegral doubles have magnitudes
    // below 2^52. Outside it, account for INT64_MAX rounding up to 2^63.
    if (left && b.as_double() >= integer_upper_bound) return true;
    return a.as_double() < b.as_double();
}
} // namespace game_storage
