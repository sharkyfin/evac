#pragma once

#include "sequences/Sequence.hpp"
#include "sequences/DynamicArray.hpp"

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
        explicit Enumerator(const DynamicArray<T>& values)
            : values(values) {}

        Result<bool> MoveNext() override {
            hasCurrent = position < values.GetSize();
            if (hasCurrent) ++position;
            return hasCurrent;
        }

        Result<const T*> CurrentRef() const override {
            if (!hasCurrent) return Fail(ErrorCode::InvalidState, "Результат ещё не готов.");
            return values.Get(position - 1);
        }
    };

public:
    ArraySequence() = default;
    explicit ArraySequence(DynamicArray<T>&& source) : values(Move(source)) {}

    static Result<ArraySequence> From(const ICollectible<T>& source) {
        ArraySequence result;
        if (auto reserved = result.Reserve(source.GetCount()); !reserved) return std::unexpected(reserved.error());
        auto enumerator = source.GetEnumerator();
        if (!enumerator) return std::unexpected(enumerator.error());
        while (true) {
            const auto next = (*enumerator)->MoveNext();
            if (!next) return std::unexpected(next.error());
            if (!*next) return result;
            const auto value = (*enumerator)->CurrentRef();
            if (!value) return std::unexpected(value.error());
            if (auto added = result.Append(**value); !added) return std::unexpected(added.error());
        }
    }

    Result<ArraySequence> Clone() const {
        auto copy = values.Clone();
        if (!copy) return std::unexpected(copy.error());
        return ArraySequence(Move(*copy));
    }

    int GetCount() const override { return values.GetSize(); }
    Result<const T*> Get(int index) const override { return values.Get(index); }
    Result<T*> Get(int index) { return values.Get(index); }
    const T& operator[](int index) const noexcept { return values[index]; }
    T& operator[](int index) noexcept { return values[index]; }

    Status Reserve(int capacity) { return values.Reserve(capacity); }
    Status Resize(int count) { return values.Resize(count); }
    Status Append(T value) { return values.Append(Move(value)); }
    Status InsertAt(int index, T value) { return values.InsertAt(index, Move(value)); }
    Status RemoveAt(int index) { return values.RemoveAt(index); }
    void Reset() noexcept { values.Reset(); }
    void Clear() { values.Clear(); }
    void Reverse() { values.Reverse(); }

    template <class Compare = Less<T>>
    void Sort(Compare compare = Compare()) {
        values.Sort(compare);
    }

    Result<UniquePtr<IEnumerator<T>>> GetEnumerator() const override {
        auto enumerator = MakeUnique<Enumerator>(values);
        if (!enumerator) return std::unexpected(enumerator.error());
        return UniquePtr<IEnumerator<T>>(Move(*enumerator));
    }
};
