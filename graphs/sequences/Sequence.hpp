#pragma once

#include "core/ICollectible.hpp"

template <class T>
class Sequence : public ICollectible<T> {
public:
    virtual std::expected<const T*, const char*> Get(int index) const = 0;

    std::expected<const T*, const char*> GetFirst() const {
        if (this->IsEmpty()) return std::unexpected("Контейнер пуст.");
        return Get(0);
    }

    std::expected<const T*, const char*> GetLast() const {
        if (this->IsEmpty()) return std::unexpected("Контейнер пуст.");
        return Get(this->GetCount() - 1);
    }
};
