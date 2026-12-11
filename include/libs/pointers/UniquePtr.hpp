#pragma once

#include "libs/core/Result.hpp"
#include "libs/pointers/DefaultDelete.hpp"
#include "libs/pointers/PointerOperations.hpp"
#include <new>

template <class T, class Deleter = DefaultDelete<T>>
class UniquePtr {
private:
    T* ptr = nullptr;
    Deleter deleter{};

public:
    UniquePtr(T* pointer = nullptr) noexcept;

    UniquePtr(const UniquePtr&) = delete;

    UniquePtr(UniquePtr&& other) noexcept;

    template <class U, class OtherDeleter>
    UniquePtr(UniquePtr<U, OtherDeleter>&& other) noexcept;

    template <class U, class OtherDeleter>
    UniquePtr(UniquePtr<U[], OtherDeleter>&&) = delete;

    ~UniquePtr();

    UniquePtr& operator=(const UniquePtr&) = delete;

    UniquePtr& operator=(UniquePtr&& other) noexcept;

    T* get() const noexcept;

    Deleter& get_deleter() noexcept;

    operator bool() const noexcept;

    T& operator*() const;

    T* operator->() const noexcept;

    T* release() noexcept;

    void reset(T* newPtr = nullptr) noexcept;

    void swap(UniquePtr& other) noexcept;
};

template <class T, class Deleter>
class UniquePtr<T[], Deleter> {
private:
    T* ptr = nullptr;
    Deleter deleter{};

public:
    UniquePtr(T* pointer = nullptr) noexcept;

    template <class U>
    UniquePtr(U*) = delete;

    UniquePtr(const UniquePtr&) = delete;

    UniquePtr(UniquePtr&& other) noexcept;

    ~UniquePtr();

    UniquePtr& operator=(const UniquePtr&) = delete;

    UniquePtr& operator=(UniquePtr&& other) noexcept;

    T* get() const noexcept;

    T& operator[](int index) const;

    T* release() noexcept;

    void reset(T* newPtr = nullptr) noexcept;

    template <class U>
    void reset(U*) = delete;

    void swap(UniquePtr& other) noexcept;
};

template <class T, class Deleter>
bool operator==(const UniquePtr<T, Deleter>& ptr, decltype(nullptr)) noexcept;

template <class T, class... Args>
Result<UniquePtr<T>> MakeUnique(Args&&... args);

#include "libs/pointers/UniquePtr.cpp"
