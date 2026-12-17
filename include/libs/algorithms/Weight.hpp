#pragma once

#include "libs/core/Result.hpp"
#include <concepts>
#include <limits>

template <class Cost>
struct Distance {
    Cost value{};
    bool known{false};
};

template <class T>
concept PathCost = std::same_as<T, char> || std::same_as<T, signed char> || std::same_as<T, unsigned char> ||
    std::same_as<T, short> || std::same_as<T, unsigned short> || std::same_as<T, int> || std::same_as<T, unsigned int> ||
    std::same_as<T, long> || std::same_as<T, unsigned long> || std::same_as<T, long long> ||
    std::same_as<T, unsigned long long> || std::same_as<T, float> || std::same_as<T, double> || std::same_as<T, long double>;

template <PathCost T>
constexpr T MaximumCost(T);

template <class Cost>
bool IsValidWeight(Cost weight);

template <class Edge, class Weight, class Cost>
Status ReadWeight(const Result<Edge*>& edge,
    Weight& weight, Cost& value);

// Оба значения уже проверены на конечность и неотрицательность.
template <class Cost>
bool TryAddDistance(Cost distance, Cost weight, Cost& sum);

#include "libs/algorithms/Weight.cpp"
