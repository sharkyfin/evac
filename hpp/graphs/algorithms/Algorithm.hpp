#pragma once

#include <PointerOperations.hpp>

template <class T, class Compare>
void InsertionSort(T* first, T* last, Compare comp);

template <class T, class Compare>
void QuickSort(T* first, T* last, Compare comp);

template <class T>
void Reverse(T* first, T* last);

#include "graphs/algorithms/Algorithm.cpp"
