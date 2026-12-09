#pragma once

#include <expected>

template <class T>
class IEnumerator {
public:
    virtual ~IEnumerator() = default;
    virtual std::expected<void, const char*> MoveNext() = 0;
    virtual std::expected<const T*, const char*> CurrentRef() const = 0;
};
