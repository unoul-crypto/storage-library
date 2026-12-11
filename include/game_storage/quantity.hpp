#pragma once

#include "storage.hpp"

namespace game_storage {

// Exact signed integers or binary floating-point quantities.
class Quantity {
public:
    Quantity() noexcept = default;
    template<class T, std::enable_if_t<std::is_integral_v<T> && std::is_signed_v<T>, int> = 0>
    Quantity(T value) noexcept : number_(static_cast<std::int64_t>(value)) {}
    Quantity(double value) noexcept;

    std::optional<std::int64_t> integer() const noexcept;
    double as_double() const noexcept;
    Value to_value() const;
    std::string to_string() const;

    friend bool operator==(Quantity a, Quantity b) noexcept { return a.number_ == b.number_; }
    friend bool operator!=(Quantity a, Quantity b) noexcept { return !(a == b); }
    friend bool operator<(Quantity a, Quantity b) noexcept;
    friend bool operator>(Quantity a, Quantity b) noexcept { return b < a; }

private:
    std::variant<std::int64_t, double> number_{std::int64_t{0}};
};

} // namespace game_storage
