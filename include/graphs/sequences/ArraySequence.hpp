#pragma once

#include "graphs/sequences/Sequence.hpp"
#include "graphs/sequences/DynamicArray.hpp"

template <class T>
class ArraySequence : public Sequence<T> {
private:
    DynamicArray<T> values;

    class Enumerator : public IEnumerator<T> {
    private:
        const DynamicArray<T>& values;
        int position{0};
        bool hasCurrent{false};

    public:
        explicit Enumerator(const DynamicArray<T>& values);

        Result<bool> MoveNext() override;

        Result<const T*> CurrentRef() const override;
    };

public:
    ArraySequence() = default;
    explicit ArraySequence(DynamicArray<T>&& source);

    static Result<ArraySequence> From(const ICollectible<T>& source);

    Result<ArraySequence> Clone() const;

    int GetCount() const override;
    Result<const T*> Get(int index) const override;
    Result<T*> Get(int index);
    const T& operator[](int index) const noexcept;
    T& operator[](int index) noexcept;

    Status Reserve(int capacity);
    Status Resize(int count);
    Status Append(T value);
    Status InsertAt(int index, T value);
    Status RemoveAt(int index);
    void Reset() noexcept;
    void Clear();
    void Reverse();

    template <class Compare = Less<T>>
    void Sort(Compare compare = Compare());

    Result<UniquePtr<IEnumerator<T>>> GetEnumerator() const override;
};

#include "graphs/sequences/ArraySequence.cpp"
