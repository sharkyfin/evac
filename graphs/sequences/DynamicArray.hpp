#pragma once

#include "core/Result.hpp"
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

    Result<DynamicArray> Clone() const {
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

    Result<const T*> Get(int index) const {
        if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
        return buffer + index;
    }

    Result<T*> Get(int index) {
        if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
        return buffer + index;
    }

    const T& operator[](int index) const noexcept { return buffer[index]; }
    T& operator[](int index) noexcept { return buffer[index]; }

    Result<T*> Back() {
        if (count == 0) return Fail(ErrorCode::Empty, "Контейнер пуст.");
        return buffer + count - 1;
    }

    Status Reserve(int newCapacity) {
        if (newCapacity < 0) return Fail(ErrorCode::InvalidArgument, "Размер должен быть неотрицательным.");
        if (newCapacity <= capacity) return {};
        if (static_cast<unsigned int>(newCapacity) > SIZE_MAX / sizeof(T)) {
            return Fail(ErrorCode::Overflow, "Превышен допустимый размер контейнера.");
        }
        DynamicArray expanded;
        const auto bytes = sizeof(T) * static_cast<unsigned int>(newCapacity);
        expanded.buffer = static_cast<T*>(::operator new(bytes, std::align_val_t(alignof(T)), std::nothrow));
        if (!expanded.buffer) return Fail(ErrorCode::Allocation, "Не удалось выделить память.");
        expanded.capacity = newCapacity;
        while (expanded.count < count) {
            ::new (expanded.buffer + expanded.count) T(Move(buffer[expanded.count]));
            ++expanded.count;
        }
        Swap(expanded);
        return {};
    }

    Status Resize(int newSize) {
        if (auto reserved = Reserve(newSize); !reserved) return reserved;
        Truncate(newSize);
        while (count < newSize) {
            ::new (buffer + count) T();
            ++count;
        }
        return {};
    }

    Status Resize(int newSize, const T& defaultValue) {
        if (newSize < 0) return Fail(ErrorCode::InvalidArgument, "Размер должен быть неотрицательным.");
        const T fill = defaultValue;
        if (auto reserved = Reserve(newSize); !reserved) return reserved;
        Truncate(newSize);
        while (count < newSize) {
            ::new (buffer + count) T(fill);
            ++count;
        }
        return {};
    }

    Status ReserveForAppend() {
        if (count == INT_MAX) return Fail(ErrorCode::Overflow, "Превышен допустимый размер контейнера.");
        if (count < capacity) return {};
        const int nextCapacity = capacity == 0 ? 8 :
            (capacity > INT_MAX / 2 ? INT_MAX : capacity * 2);
        return Reserve(nextCapacity);
    }

    Status Append(T value) {
        if (auto reserved = ReserveForAppend(); !reserved) return reserved;
        ::new (buffer + count) T(Move(value));
        ++count;
        return {};
    }

    Status PopBack() {
        if (count == 0) return Fail(ErrorCode::Empty, "Контейнер пуст.");
        Truncate(count - 1);
        return {};
    }

    Status InsertAt(int index, T value) {
        if (index < 0 || index > count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
        if (index == count) return Append(Move(value));
        if (auto reserved = ReserveForAppend(); !reserved) return reserved;
        T last(Move(buffer[count - 1]));
        for (int i = count - 1; i > index; --i) buffer[i] = Move(buffer[i - 1]);
        buffer[index] = Move(value);
        ::new (buffer + count) T(Move(last));
        ++count;
        return {};
    }

    Status RemoveAt(int index) {
        if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
        for (int i = index; i + 1 < count; ++i) buffer[i] = Move(buffer[i + 1]);
        return PopBack();
    }

    void Reset() noexcept { Truncate(0); }

    void Clear() noexcept {
        Reset();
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
