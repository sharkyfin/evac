template <class T>
Result<const T*> Sequence<T>::GetFirst() const {
    if (this->IsEmpty()) return Fail(ErrorCode::Empty, "Контейнер пуст.");
    return Get(0);
}

template <class T>
Result<const T*> Sequence<T>::GetLast() const {
    if (this->IsEmpty()) return Fail(ErrorCode::Empty, "Контейнер пуст.");
    return Get(this->GetCount() - 1);
}
