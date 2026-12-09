#pragma once

#include <expected>
#include <limits.h>
#include <stdint.h>
#include <new>

#include "pointers/PointerOperations.hpp"
#include "core/Functional.hpp"
#include "algorithms/Algorithm.hpp"

template <class T>
class DynamicArray {
private:
    T* buffer{nullptr};
    int count{0};
    int capacity{0};

    void Truncate(int newSize) noexcept {
        while (count > newSize) buffer[--count].~T();
    }

public:
    DynamicArray() = default;
    DynamicArray(const DynamicArray&) = delete;
    DynamicArray& operator=(const DynamicArray&) = delete;

    DynamicArray(DynamicArray&& other) noexcept { Swap(other); }

    DynamicArray& operator=(DynamicArray&& other) noexcept {
        if (this != &other) {
            Clear();
            Swap(other);
        }
        return *this;
    }

    ~DynamicArray() { Clear(); }

    std::expected<DynamicArray, const char*> Clone() const {
        DynamicArray copy;
        if (auto reserved = copy.Reserve(count); !reserved) return std::unexpected(reserved.error());
        while (copy.count < count) {
            ::new (copy.buffer + copy.count) T((*this)[copy.count]);
            ++copy.count;
        }
        return copy;
    }

    int GetSize() const noexcept { return count; }
    int GetCapacity() const noexcept { return capacity; }
    bool IsEmpty() const noexcept { return count == 0; }

    std::expected<const T*, const char*> Get(int index) const {
        if (index < 0 || index >= count) return std::unexpected("Индекс вне диапазона.");
        return buffer + index;
    }

    std::expected<T*, const char*> Get(int index) {
        if (index < 0 || index >= count) return std::unexpected("Индекс вне диапазона.");
        return buffer + index;
    }

    const T& operator[](int index) const noexcept { return buffer[index]; }
    T& operator[](int index) noexcept { return buffer[index]; }

    std::expected<T*, const char*> Back() {
        if (count == 0) return std::unexpected("Контейнер пуст.");
        return buffer + count - 1;
    }

    std::expected<void, const char*> Reserve(int newCapacity) {
        if (newCapacity < 0) return std::unexpected("Размер должен быть неотрицательным.");
        if (newCapacity <= capacity) return {};
        if (static_cast<unsigned int>(newCapacity) > SIZE_MAX / sizeof(T)) {
            return std::unexpected("Превышен допустимый размер контейнера.");
        }
        DynamicArray expanded;
        const auto bytes = sizeof(T) * static_cast<unsigned int>(newCapacity);
        expanded.buffer = static_cast<T*>(::operator new(bytes, std::align_val_t(alignof(T)), std::nothrow));
        if (!expanded.buffer) return std::unexpected("Не удалось выделить память.");
        expanded.capacity = newCapacity;
        while (expanded.count < count) {
            ::new (expanded.buffer + expanded.count) T(Move(buffer[expanded.count]));
            ++expanded.count;
        }
        Swap(expanded);
        return {};
    }

    std::expected<void, const char*> Resize(int newSize) {
        if (auto reserved = Reserve(newSize); !reserved) return reserved;
        Truncate(newSize);
        while (count < newSize) {
            ::new (buffer + count) T();
            ++count;
        }
        return {};
    }

    std::expected<void, const char*> Resize(int newSize, const T& defaultValue) {
        if (newSize < 0) return std::unexpected("Размер должен быть неотрицательным.");
        const T fill = defaultValue;
        if (auto reserved = Reserve(newSize); !reserved) return reserved;
        Truncate(newSize);
        while (count < newSize) {
            ::new (buffer + count) T(fill);
            ++count;
        }
        return {};
    }

    std::expected<void, const char*> ReserveForAppend() {
        if (count == INT_MAX) return std::unexpected("Превышен допустимый размер контейнера.");
        if (count < capacity) return {};
        const int nextCapacity = capacity == 0 ? 8 :
            (capacity > INT_MAX / 2 ? INT_MAX : capacity * 2);
        return Reserve(nextCapacity);
    }

    std::expected<void, const char*> Append(T value) {
        if (auto reserved = ReserveForAppend(); !reserved) return reserved;
        ::new (buffer + count) T(Move(value));
        ++count;
        return {};
    }

    std::expected<void, const char*> PopBack() {
        if (count == 0) return std::unexpected("Контейнер пуст.");
        Truncate(count - 1);
        return {};
    }

    std::expected<void, const char*> InsertAt(int index, T value) {
        if (index < 0 || index > count) return std::unexpected("Индекс вне диапазона.");
        if (index == count) return Append(Move(value));
        if (auto reserved = ReserveForAppend(); !reserved) return reserved;
        T last(Move(buffer[count - 1]));
        for (int i = count - 1; i > index; --i) buffer[i] = Move(buffer[i - 1]);
        buffer[index] = Move(value);
        ::new (buffer + count) T(Move(last));
        ++count;
        return {};
    }

    std::expected<void, const char*> RemoveAt(int index) {
        if (index < 0 || index >= count) return std::unexpected("Индекс вне диапазона.");
        for (int i = index; i + 1 < count; ++i) buffer[i] = Move(buffer[i + 1]);
        return PopBack();
    }

    void Clear() noexcept {
        Truncate(0);
        ::operator delete(buffer, std::align_val_t(alignof(T)));
        buffer = nullptr;
        capacity = 0;
    }

    void Swap(DynamicArray& other) noexcept {
        ::Swap(buffer, other.buffer);
        ::Swap(count, other.count);
        ::Swap(capacity, other.capacity);
    }

    template <class Compare = Less<T>>
    void Sort(Compare compare = Compare()) {
        if (count > 1) QuickSort(buffer, buffer + count, compare);
    }

    void Reverse() {
        if (count > 1) ::Reverse(buffer, buffer + count);
    }
};
