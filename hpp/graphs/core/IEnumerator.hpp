#pragma once

#include "graphs/core/Result.hpp"

template <class T>
class IEnumerator {
public:
    virtual ~IEnumerator() = default;
    [[nodiscard]] virtual Result<bool> MoveNext() = 0;
    virtual Result<const T*> CurrentRef() const = 0;
};
