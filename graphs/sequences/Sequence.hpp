#pragma once

#include "core/ICollectible.hpp"

template <class T>
class Sequence : public ICollectible<T> {
public:
    virtual Result<const T*> Get(int index) const = 0;

    Result<const T*> GetFirst() const {
        if (this->IsEmpty()) return Fail(ErrorCode::Empty, "Контейнер пуст.");
        return Get(0);
    }

    Result<const T*> GetLast() const {
        if (this->IsEmpty()) return Fail(ErrorCode::Empty, "Контейнер пуст.");
        return Get(this->GetCount() - 1);
    }
};
