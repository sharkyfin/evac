#pragma once

#include "graphs/core/Result.hpp"
#include <float.h>
#include <limits.h>

template <class Cost>
struct Distance {
    Cost value{};
    bool known{false};
};

// Перегрузки явно задают поддерживаемые типы стоимости.
template <class T> T MaximumCost(T) = delete;
constexpr char MaximumCost(char);
constexpr signed char MaximumCost(signed char);
constexpr unsigned char MaximumCost(unsigned char);
constexpr short MaximumCost(short);
constexpr unsigned short MaximumCost(unsigned short);
constexpr int MaximumCost(int);
constexpr unsigned int MaximumCost(unsigned int);
constexpr long MaximumCost(long);
constexpr unsigned long MaximumCost(unsigned long);
constexpr long long MaximumCost(long long);
constexpr unsigned long long MaximumCost(unsigned long long);
constexpr float MaximumCost(float);
constexpr double MaximumCost(double);
constexpr long double MaximumCost(long double);

template <class Cost>
bool IsValidWeight(Cost weight);

template <class Edge, class Weight, class Cost>
Status ReadWeight(const Result<Edge*>& edge,
    Weight& weight, Cost& value);

// Оба значения уже проверены на конечность и неотрицательность.
template <class Cost>
bool TryAddDistance(Cost distance, Cost weight, Cost& sum);

#include "graphs/algorithms/Weight.cpp"
