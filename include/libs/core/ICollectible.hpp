#pragma once

#include "libs/core/IEnumerable.hpp"

template <class T>
class ICollectible : public IEnumerable<T> {
public:
    ~ICollectible() override = default;
    virtual int GetCount() const = 0;

    bool IsEmpty() const;
};

#include "libs/core/ICollectible.cpp"
