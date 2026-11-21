#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <variant>

#include <glm.hpp>

namespace rayx::misc {

template<class... Ts> struct overload : Ts... { using Ts::operator()...; };

template <typename ...Ts>
struct variant_cat;

template <typename ...Ts>
struct variant_cat<std::variant<Ts...>> {
    using type = std::variant<Ts...>;
};

template <typename ...Ts, typename ...Us>
struct variant_cat<std::variant<Ts...>, std::variant<Us...>> {
    using type = std::variant<Ts..., Us...>;
};

template <typename ...Ts, typename ...Us, typename ...Vars>
struct variant_cat<std::variant<Ts...>, std::variant<Us...>, Vars...> {
    using type = typename variant_cat<std::variant<Ts..., Us...>, Vars...>::type;
};

template <typename ...Vars>
using variant_cat_t = typename variant_cat<Vars...>::type;



template <typename T, typename Variant>
struct variant_contains;

template <typename T, typename ...Ts>
struct variant_contains<T, std::variant<Ts...>> : std::disjunction<std::is_same<T, Ts>...> {};

template <typename T, typename ...Ts>
inline constexpr bool variant_contains_v = variant_contains<T, std::variant<Ts...>>::value;



std::string to_lower(std::string s) {
    // TODO: this only supports ASCII characters, we should use a proper unicode library to support UTF-8 characters.
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

}
