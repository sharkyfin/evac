template <class T>
ArraySequence<T>::Enumerator::Enumerator(const DynamicArray<T>& values) : values(values) {}

template <class T>
Result<bool> ArraySequence<T>::Enumerator::MoveNext() {
    hasCurrent = position < values.GetSize();
    if (hasCurrent) ++position;
    return hasCurrent;
}

template <class T>
Result<const T*> ArraySequence<T>::Enumerator::CurrentRef() const {
    if (!hasCurrent) return Fail(ErrorCode::InvalidState, "Результат ещё не готов.");
    return values.Get(position - 1);
}

template <class T>
ArraySequence<T>::ArraySequence(DynamicArray<T>&& source) : values(Move(source)) {}

template <class T>
auto ArraySequence<T>::From(const ICollectible<T>& source) -> Result<ArraySequence> {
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

template <class T>
auto ArraySequence<T>::Clone() const -> Result<ArraySequence> {
    auto copy = values.Clone();
    if (!copy) return std::unexpected(copy.error());
    return ArraySequence(Move(*copy));
}

template <class T>
int ArraySequence<T>::GetCount() const { return values.GetSize(); }

template <class T>
Result<const T*> ArraySequence<T>::Get(int index) const { return values.Get(index); }

template <class T>
Result<T*> ArraySequence<T>::Get(int index) { return values.Get(index); }

template <class T>
const T& ArraySequence<T>::operator[](int index) const noexcept { return values[index]; }

template <class T>
T& ArraySequence<T>::operator[](int index) noexcept { return values[index]; }

template <class T>
Status ArraySequence<T>::Reserve(int capacity) { return values.Reserve(capacity); }

template <class T>
Status ArraySequence<T>::Resize(int count) { return values.Resize(count); }

template <class T>
Status ArraySequence<T>::Append(T value) { return values.Append(Move(value)); }

template <class T>
Status ArraySequence<T>::InsertAt(int index, T value) { return values.InsertAt(index, Move(value)); }

template <class T>
Status ArraySequence<T>::RemoveAt(int index) { return values.RemoveAt(index); }

template <class T>
void ArraySequence<T>::Reset() noexcept { values.Reset(); }

template <class T>
void ArraySequence<T>::Clear() { values.Clear(); }

template <class T>
void ArraySequence<T>::Reverse() { values.Reverse(); }

template <class T>
template <class Compare>
void ArraySequence<T>::Sort(Compare compare) {
    values.Sort(compare);
}

template <class T>
Result<UniquePtr<IEnumerator<T>>> ArraySequence<T>::GetEnumerator() const {
    auto enumerator = MakeUnique<Enumerator>(values);
    if (!enumerator) return std::unexpected(enumerator.error());
    return UniquePtr<IEnumerator<T>>(Move(*enumerator));
}
