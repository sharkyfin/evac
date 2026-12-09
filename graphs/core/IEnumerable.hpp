#pragma once

#include "pointers/UniquePtr.hpp"
#include "core/IEnumerator.hpp"

template <class T>
class IEnumerable {
public:
    virtual ~IEnumerable() = default;
    virtual std::expected<UniquePtr<IEnumerator<T>>, const char*> GetEnumerator() const = 0;
};
