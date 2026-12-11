#pragma once

#include "libs/core/Result.hpp"
#include <limits.h>
#include <stdint.h>
#include <new>

#include "libs/pointers/PointerOperations.hpp"
#include "libs/core/Functional.hpp"
#include "libs/algorithms/Algorithm.hpp"

template <class T>
class DynamicArray {
private:
    T* buffer{nullptr};
    int count{0};
    int capacity{0};

    void Truncate(int newSize) noexcept;

public:
    DynamicArray() = default;
    DynamicArray(const DynamicArray&) = delete;
    DynamicArray& operator=(const DynamicArray&) = delete;

    DynamicArray(DynamicArray&& other) noexcept;

    DynamicArray& operator=(DynamicArray&& other) noexcept;

    ~DynamicArray();

    Result<DynamicArray> Clone() const;

    int GetSize() const noexcept;
    int GetCapacity() const noexcept;
    bool IsEmpty() const noexcept;

    Result<const T*> Get(int index) const;

    Result<T*> Get(int index);

    const T& operator[](int index) const noexcept;
    T& operator[](int index) noexcept;

    Result<T*> Back();

    Status Reserve(int newCapacity);

    Status Resize(int newSize);

    Status Resize(int newSize, const T& defaultValue);

    Status ReserveForAppend();

    Status Append(T value);

    Status PopBack();

    Status InsertAt(int index, T value);

    Status RemoveAt(int index);

    void Reset() noexcept;

    void Clear() noexcept;

    void Swap(DynamicArray& other) noexcept;

    template <class Compare = Less<T>>
    void Sort(Compare compare = Compare());

    void Reverse();
};

#include "libs/sequences/DynamicArray.cpp"
