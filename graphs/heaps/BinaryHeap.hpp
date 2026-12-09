#pragma once

#include "sequences/ArraySequence.hpp"

template <class T, class Compare = Less<T>>
class BinaryHeap : public ICollectible<T> {
private:
    ArraySequence<T> values;
    Compare compare;

    void Up(int index);

    void Down(int index);

    std::expected<void, const char*> EraseAt(int index);

public:
    BinaryHeap(Compare compare = Compare());

    static std::expected<BinaryHeap, const char*> From(const ICollectible<T>& source, Compare compare = Compare());

    int GetCount() const override;
    const Compare& GetCompare() const noexcept;
    void Clear();

    std::expected<void, const char*> Add(T value);

    std::expected<const T*, const char*> Peek() const;

    std::expected<T, const char*> Pop();

    bool Contains(const T& value) const;

    std::expected<void, const char*> Remove(const T& value);

    bool IsValid() const;

    std::expected<UniquePtr<IEnumerator<T>>, const char*> GetEnumerator() const override;
};

#include "BinaryHeap.tpp"
