#pragma once

#include "graphs/sequences/ArraySequence.hpp"

template <class T, class Compare = Less<T>>
class BinaryHeap : public ICollectible<T> {
private:
    ArraySequence<T> values;
    Compare compare;

    void Up(int index);

    void Down(int index);

    Status EraseAt(int index);

public:
    BinaryHeap(Compare compare = Compare());

    static Result<BinaryHeap> From(const ICollectible<T>& source, Compare compare = Compare());

    int GetCount() const override;
    const Compare& GetCompare() const noexcept;
    void Reset() noexcept;
    void Clear();

    Status Add(T value);

    Result<const T*> Peek() const;

    Result<T> Pop();

    bool Contains(const T& value) const;

    Status Remove(const T& value);

    bool IsValid() const;

    Result<UniquePtr<IEnumerator<T>>> GetEnumerator() const override;
};

#include "graphs/heaps/BinaryHeap.cpp"
