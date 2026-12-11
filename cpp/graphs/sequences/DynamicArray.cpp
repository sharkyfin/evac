template <class T>
void DynamicArray<T>::Truncate(int newSize) noexcept {
    while (count > newSize) buffer[--count].~T();
}

template <class T>
DynamicArray<T>::DynamicArray(DynamicArray&& other) noexcept { Swap(other); }

template <class T>
auto DynamicArray<T>::operator=(DynamicArray&& other) noexcept -> DynamicArray& {
    if (this != &other) {
        Clear();
        Swap(other);
    }
    return *this;
}

template <class T>
DynamicArray<T>::~DynamicArray() { Clear(); }

template <class T>
auto DynamicArray<T>::Clone() const -> Result<DynamicArray> {
    DynamicArray copy;
    if (auto reserved = copy.Reserve(count); !reserved) return std::unexpected(reserved.error());
    while (copy.count < count) {
        ::new (copy.buffer + copy.count) T((*this)[copy.count]);
        ++copy.count;
    }
    return copy;
}

template <class T>
int DynamicArray<T>::GetSize() const noexcept { return count; }

template <class T>
int DynamicArray<T>::GetCapacity() const noexcept { return capacity; }

template <class T>
bool DynamicArray<T>::IsEmpty() const noexcept { return count == 0; }

template <class T>
Result<const T*> DynamicArray<T>::Get(int index) const {
    if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
    return buffer + index;
}

template <class T>
Result<T*> DynamicArray<T>::Get(int index) {
    if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
    return buffer + index;
}

template <class T>
const T& DynamicArray<T>::operator[](int index) const noexcept { return buffer[index]; }

template <class T>
T& DynamicArray<T>::operator[](int index) noexcept { return buffer[index]; }

template <class T>
Result<T*> DynamicArray<T>::Back() {
    if (count == 0) return Fail(ErrorCode::Empty, "Контейнер пуст.");
    return buffer + count - 1;
}

template <class T>
Status DynamicArray<T>::Reserve(int newCapacity) {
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

template <class T>
Status DynamicArray<T>::Resize(int newSize) {
    if (auto reserved = Reserve(newSize); !reserved) return reserved;
    Truncate(newSize);
    while (count < newSize) {
        ::new (buffer + count) T();
        ++count;
    }
    return {};
}

template <class T>
Status DynamicArray<T>::Resize(int newSize, const T& defaultValue) {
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

template <class T>
Status DynamicArray<T>::ReserveForAppend() {
    if (count == INT_MAX) return Fail(ErrorCode::Overflow, "Превышен допустимый размер контейнера.");
    if (count < capacity) return {};
    const int nextCapacity = capacity == 0 ? 8 :
        (capacity > INT_MAX / 2 ? INT_MAX : capacity * 2);
    return Reserve(nextCapacity);
}

template <class T>
Status DynamicArray<T>::Append(T value) {
    if (auto reserved = ReserveForAppend(); !reserved) return reserved;
    ::new (buffer + count) T(Move(value));
    ++count;
    return {};
}

template <class T>
Status DynamicArray<T>::PopBack() {
    if (count == 0) return Fail(ErrorCode::Empty, "Контейнер пуст.");
    Truncate(count - 1);
    return {};
}

template <class T>
Status DynamicArray<T>::InsertAt(int index, T value) {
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

template <class T>
Status DynamicArray<T>::RemoveAt(int index) {
    if (index < 0 || index >= count) return Fail(ErrorCode::OutOfRange, "Индекс вне диапазона.");
    for (int i = index; i + 1 < count; ++i) buffer[i] = Move(buffer[i + 1]);
    return PopBack();
}

template <class T>
void DynamicArray<T>::Reset() noexcept { Truncate(0); }

template <class T>
void DynamicArray<T>::Clear() noexcept {
    Reset();
    ::operator delete(buffer, std::align_val_t(alignof(T)));
    buffer = nullptr;
    capacity = 0;
}

template <class T>
void DynamicArray<T>::Swap(DynamicArray& other) noexcept {
    ::Swap(buffer, other.buffer);
    ::Swap(count, other.count);
    ::Swap(capacity, other.capacity);
}

template <class T>
template <class Compare>
void DynamicArray<T>::Sort(Compare compare) {
    if (count > 1) QuickSort(buffer, buffer + count, compare);
}

template <class T>
void DynamicArray<T>::Reverse() {
    if (count > 1) ::Reverse(buffer, buffer + count);
}
