#pragma once

template <class T, class Compare>
void BinaryHeap<T, Compare>::Up(int index) {
    while (index > 0) {
        const int parent = (index - 1) / 2;
        if (!compare(values[parent], values[index])) break;
        Swap(values[parent], values[index]);
        index = parent;
    }
}

template <class T, class Compare>
void BinaryHeap<T, Compare>::Down(int index) {
    const int count = GetCount();
    while (index < count / 2) {
        int child = index * 2 + 1;
        if (child + 1 < count && compare(values[child], values[child + 1])) ++child;
        if (!compare(values[index], values[child])) break;
        Swap(values[index], values[child]);
        index = child;
    }
}

template <class T, class Compare>
std::expected<void, const char*> BinaryHeap<T, Compare>::EraseAt(int index) {
    const int last = GetCount() - 1;
    if (index != last) values[index] = Move(values[last]);
    if (auto removed = values.RemoveAt(last); !removed) return removed;
    if (index < GetCount()) {
        if (index > 0 && compare(values[(index - 1) / 2], values[index])) Up(index);
        else Down(index);
    }
    return {};
}

template <class T, class Compare>
BinaryHeap<T, Compare>::BinaryHeap(Compare compare) : compare(Move(compare)) {}

template <class T, class Compare>
std::expected<BinaryHeap<T, Compare>, const char*> BinaryHeap<T, Compare>::From(const ICollectible<T>& source,
    Compare compare) {
    auto sequence = ArraySequence<T>::From(source);
    if (!sequence) return std::unexpected(sequence.error());
    BinaryHeap result(Move(compare));
    result.values = Move(*sequence);
    for (int i = result.GetCount() / 2; i > 0; --i) result.Down(i - 1);
    return result;
}

template <class T, class Compare>
int BinaryHeap<T, Compare>::GetCount() const { return values.GetCount(); }

template <class T, class Compare>
const Compare& BinaryHeap<T, Compare>::GetCompare() const noexcept { return compare; }

template <class T, class Compare>
void BinaryHeap<T, Compare>::Clear() { values.Clear(); }

template <class T, class Compare>
std::expected<void, const char*> BinaryHeap<T, Compare>::Add(T value) {
    if (auto added = values.Append(Move(value)); !added) return added;
    Up(GetCount() - 1);
    return {};
}

template <class T, class Compare>
std::expected<const T*, const char*> BinaryHeap<T, Compare>::Peek() const { return values.GetFirst(); }

template <class T, class Compare>
std::expected<T, const char*> BinaryHeap<T, Compare>::Pop() {
    if (values.IsEmpty()) return std::unexpected("Контейнер пуст.");
    T result = Move(values[0]);
    if (auto erased = EraseAt(0); !erased) return std::unexpected(erased.error());
    return result;
}

template <class T, class Compare>
bool BinaryHeap<T, Compare>::Contains(const T& value) const {
    for (int i = 0; i < GetCount(); ++i) {
        if (values[i] == value) return true;
    }
    return false;
}

template <class T, class Compare>
std::expected<void, const char*> BinaryHeap<T, Compare>::Remove(const T& value) {
    for (int i = 0; i < GetCount(); ++i) {
        if (values[i] == value) return EraseAt(i);
    }
    return std::unexpected("Запись не найдена.");
}

template <class T, class Compare>
bool BinaryHeap<T, Compare>::IsValid() const {
    for (int i = 1; i < GetCount(); ++i) {
        if (compare(values[(i - 1) / 2], values[i])) return false;
    }
    return true;
}

template <class T, class Compare>
std::expected<UniquePtr<IEnumerator<T>>, const char*> BinaryHeap<T, Compare>::GetEnumerator() const { return values.GetEnumerator(); }
