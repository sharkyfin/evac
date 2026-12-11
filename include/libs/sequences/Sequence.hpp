#pragma once

#include "libs/core/ICollectible.hpp"

template <class T>
class Sequence : public ICollectible<T> {
public:
    virtual Result<const T*> Get(int index) const = 0;

    Result<const T*> GetFirst() const;

    Result<const T*> GetLast() const;
};

#include "libs/sequences/Sequence.cpp"
