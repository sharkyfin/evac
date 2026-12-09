#pragma once

#include <expected>
#include <float.h>
#include <limits.h>

template <class Cost>
struct Distance {
    Cost value{};
    bool known{false};
};

// Overloads keep supported cost types explicit, without type traits.
template <class T> T MaximumCost(T) = delete;
constexpr char MaximumCost(char) { return CHAR_MAX; }
constexpr signed char MaximumCost(signed char) { return SCHAR_MAX; }
constexpr unsigned char MaximumCost(unsigned char) { return UCHAR_MAX; }
constexpr short MaximumCost(short) { return SHRT_MAX; }
constexpr unsigned short MaximumCost(unsigned short) { return USHRT_MAX; }
constexpr int MaximumCost(int) { return INT_MAX; }
constexpr unsigned int MaximumCost(unsigned int) { return UINT_MAX; }
constexpr long MaximumCost(long) { return LONG_MAX; }
constexpr unsigned long MaximumCost(unsigned long) { return ULONG_MAX; }
constexpr long long MaximumCost(long long) { return LLONG_MAX; }
constexpr unsigned long long MaximumCost(unsigned long long) { return ULLONG_MAX; }
constexpr float MaximumCost(float) { return FLT_MAX; }
constexpr double MaximumCost(double) { return DBL_MAX; }
constexpr long double MaximumCost(long double) { return LDBL_MAX; }

template <class Cost>
bool IsValidWeight(Cost weight) {
    // NaN fails both ordered comparisons; infinity exceeds the finite maximum.
    return weight >= 0 && weight <= MaximumCost(weight);
}

template <class Edge, class Weight, class Cost>
std::expected<void, const char*> ReadWeight(const std::expected<Edge*, const char*>& edge,
    Weight& weight, Cost& value) {
    if (!edge) return std::unexpected(edge.error());
    value = weight(**edge);
    if (!IsValidWeight(value)) return std::unexpected("Веса должны быть конечными и неотрицательными.");
    return {};
}

// Both inputs have already been checked as finite and nonnegative.
template <class Cost>
bool TryAddDistance(Cost distance, Cost weight, Cost& sum) {
    constexpr bool integer = Cost(1) / Cost(2) == Cost(0);
    if constexpr (integer) {
        if (weight > MaximumCost(weight) - distance) return false;
    }
    const Cost total = static_cast<Cost>(distance + weight);
    if constexpr (!integer) {
        if (total > MaximumCost(total)) return false;
    }
    sum = total;
    return true;
}
