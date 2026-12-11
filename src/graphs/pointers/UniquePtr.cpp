template <class T, class Deleter>
UniquePtr<T, Deleter>::UniquePtr(T* pointer) noexcept : ptr(pointer) {}

template <class T, class Deleter>
UniquePtr<T, Deleter>::UniquePtr(UniquePtr&& other) noexcept : ptr(other.release()), deleter(Move(other.deleter)) {}

template <class T, class Deleter>
template <class U, class OtherDeleter>
UniquePtr<T, Deleter>::UniquePtr(UniquePtr<U, OtherDeleter>&& other) noexcept : ptr(other.release()), deleter(Move(other.get_deleter())) {}

template <class T, class Deleter>
UniquePtr<T, Deleter>::~UniquePtr() {
    if (ptr) {
        deleter(ptr);
    }
}

template <class T, class Deleter>
auto UniquePtr<T, Deleter>::operator=(UniquePtr&& other) noexcept -> UniquePtr& {
    if (this != &other) {
        reset(other.release());
        deleter = Move(other.deleter);
    }
    return *this;
}

template <class T, class Deleter>
T* UniquePtr<T, Deleter>::get() const noexcept { return ptr; }

template <class T, class Deleter>
Deleter& UniquePtr<T, Deleter>::get_deleter() noexcept { return deleter; }

template <class T, class Deleter>
UniquePtr<T, Deleter>::operator bool() const noexcept { return ptr != nullptr; }

template <class T, class Deleter>
T& UniquePtr<T, Deleter>::operator*() const { return *ptr; }

template <class T, class Deleter>
T* UniquePtr<T, Deleter>::operator->() const noexcept { return ptr; }

template <class T, class Deleter>
T* UniquePtr<T, Deleter>::release() noexcept {
    T* old = ptr;
    ptr = nullptr;
    return old;
}

template <class T, class Deleter>
void UniquePtr<T, Deleter>::reset(T* newPtr) noexcept {
    if (ptr != newPtr) {
        T* old = ptr;
        ptr = newPtr;
        if (old) {
            deleter(old);
        }
    }
}

template <class T, class Deleter>
void UniquePtr<T, Deleter>::swap(UniquePtr& other) noexcept {
    Swap(ptr, other.ptr);
    Swap(deleter, other.deleter);
}

template <class T, class Deleter>
UniquePtr<T[], Deleter>::UniquePtr(T* pointer) noexcept : ptr(pointer) {}

template <class T, class Deleter>
UniquePtr<T[], Deleter>::UniquePtr(UniquePtr&& other) noexcept : ptr(other.release()), deleter(Move(other.deleter)) {}

template <class T, class Deleter>
UniquePtr<T[], Deleter>::~UniquePtr() {
    if (ptr) {
        deleter(ptr);
    }
}

template <class T, class Deleter>
auto UniquePtr<T[], Deleter>::operator=(UniquePtr&& other) noexcept -> UniquePtr& {
    if (this != &other) {
        reset(other.release());
        deleter = Move(other.deleter);
    }
    return *this;
}

template <class T, class Deleter>
T* UniquePtr<T[], Deleter>::get() const noexcept { return ptr; }

template <class T, class Deleter>
T& UniquePtr<T[], Deleter>::operator[](int index) const { return ptr[index]; }

template <class T, class Deleter>
T* UniquePtr<T[], Deleter>::release() noexcept {
    T* old = ptr;
    ptr = nullptr;
    return old;
}

template <class T, class Deleter>
void UniquePtr<T[], Deleter>::reset(T* newPtr) noexcept {
    if (ptr != newPtr) {
        T* old = ptr;
        ptr = newPtr;
        if (old) {
            deleter(old);
        }
    }
}

template <class T, class Deleter>
void UniquePtr<T[], Deleter>::swap(UniquePtr& other) noexcept {
    Swap(ptr, other.ptr);
    Swap(deleter, other.deleter);
}

template <class T, class Deleter>
bool operator==(const UniquePtr<T, Deleter>& ptr, decltype(nullptr)) noexcept {
    return ptr.get() == nullptr;
}

template <class T, class... Args>
Result<UniquePtr<T>> MakeUnique(Args&&... args) {
    UniquePtr<T> value(new (std::nothrow) T(static_cast<Args&&>(args)...));
    if (!value) return Fail(ErrorCode::Allocation, "Не удалось выделить память.");
    return value;
}
