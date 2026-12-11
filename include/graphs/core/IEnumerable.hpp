#pragma once

#include "graphs/pointers/UniquePtr.hpp"
#include "graphs/core/IEnumerator.hpp"

template <class T>
class IEnumerable {
public:
    virtual ~IEnumerable() = default;
    virtual Result<UniquePtr<IEnumerator<T>>> GetEnumerator() const = 0;
};
