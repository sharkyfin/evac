template <PathCost T>
constexpr T MaximumCost(T) { return std::numeric_limits<T>::max(); }

template <class Cost>
bool IsValidWeight(Cost weight) {
    // NaN не проходит сравнения, бесконечность превышает конечный максимум.
    return weight >= 0 && weight <= MaximumCost(weight);
}

template <class Edge, class Weight, class Cost>
Status ReadWeight(const Result<Edge*>& edge,
    Weight& weight, Cost& value) {
    if (!edge) return std::unexpected(edge.error());
    value = weight(**edge);
    if (!IsValidWeight(value)) return Fail(ErrorCode::InvalidArgument, "Веса должны быть конечными и неотрицательными.");
    return {};
}

template <class Cost>
bool TryAddDistance(Cost distance, Cost weight, Cost& sum) {
    constexpr bool integer = std::numeric_limits<Cost>::is_integer;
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
