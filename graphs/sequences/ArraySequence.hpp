#pragma once

#include <string.h>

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

        std::expected<void, const char*> MoveNext() override {
            hasCurrent = position < values.GetSize();
            if (!hasCurrent) return std::unexpected("Конец последовательности.");
            ++position;
            return {};
        }

        std::expected<const T*, const char*> CurrentRef() const override {
            if (!hasCurrent) return std::unexpected("Результат ещё не готов.");
            return values.Get(position - 1);
        }
    };

public:
    ArraySequence() = default;
    explicit ArraySequence(DynamicArray<T>&& source) : values(Move(source)) {}

    static std::expected<ArraySequence, const char*> From(const ICollectible<T>& source) {
        ArraySequence result;
        if (auto reserved = result.Reserve(source.GetCount()); !reserved) return std::unexpected(reserved.error());
        auto enumerator = source.GetEnumerator();
        if (!enumerator) return std::unexpected(enumerator.error());
        while (true) {
            const auto next = (*enumerator)->MoveNext();
            if (!next) {
                if (strcmp(next.error(), "Конец последовательности.") == 0) return result;
                return std::unexpected(next.error());
            }
            const auto value = (*enumerator)->CurrentRef();
            if (!value) return std::unexpected(value.error());
            if (auto added = result.Append(**value); !added) return std::unexpected(added.error());
        }
    }

    std::expected<ArraySequence, const char*> Clone() const {
        auto copy = values.Clone();
        if (!copy) return std::unexpected(copy.error());
        return ArraySequence(Move(*copy));
    }

    int GetCount() const override { return values.GetSize(); }
    std::expected<const T*, const char*> Get(int index) const override { return values.Get(index); }
    std::expected<T*, const char*> Get(int index) { return values.Get(index); }
    const T& operator[](int index) const noexcept { return values[index]; }
    T& operator[](int index) noexcept { return values[index]; }

    std::expected<void, const char*> Reserve(int capacity) { return values.Reserve(capacity); }
    std::expected<void, const char*> Resize(int count) { return values.Resize(count); }
    std::expected<void, const char*> Append(T value) { return values.Append(Move(value)); }
    std::expected<void, const char*> InsertAt(int index, T value) { return values.InsertAt(index, Move(value)); }
    std::expected<void, const char*> RemoveAt(int index) { return values.RemoveAt(index); }
    void Clear() { values.Clear(); }
    void Reverse() { values.Reverse(); }

    template <class Compare = Less<T>>
    void Sort(Compare compare = Compare()) {
        values.Sort(compare);
    }

    std::expected<UniquePtr<IEnumerator<T>>, const char*> GetEnumerator() const override {
        auto enumerator = MakeUnique<Enumerator>(values);
        if (!enumerator) return std::unexpected(enumerator.error());
        return UniquePtr<IEnumerator<T>>(Move(*enumerator));
    }
};
