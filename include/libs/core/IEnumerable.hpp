#pragma once

#include "libs/pointers/UniquePtr.hpp"
#include "libs/core/IEnumerator.hpp"

template <class T>
class IEnumerable {
public:
    virtual ~IEnumerable() = default;
    virtual Result<UniquePtr<IEnumerator<T>>> GetEnumerator() const = 0;
};
