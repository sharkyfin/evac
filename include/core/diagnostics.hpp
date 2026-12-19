#pragma once
#include "core/cognition.hpp"

// Суммарные счётчики для карты активности. Включаются отдельно от наблюдения за агентом.
struct CellTelemetry {
    uint32_t visits{}, conflicts{}, evacuated{};
};

enum class SearchKind { Dijkstra, BreadthFirst };

// Порядок обхода вершин во время поиска, включая проверенные тупики. Счётчик
// охватывает весь поиск, а для показа сохраняется только начало обхода.
struct SearchTrace {
    static constexpr int capacity = 1024;
    SearchKind kind{};
    int tick{-1}, count{};
    VertexId target{-1};
    VertexId vertices[capacity];

    void begin(int now, SearchKind algorithm = SearchKind::Dijkstra);
    void visit(VertexId vertex);
};

// Данные инспектора для одного агента. След хранит последние достигнутые позиции,
// а варианты целей относятся к последнему поиску.
struct AgentTrace {
    static constexpr int capacity = 128;
    int agent{-1}, size{}, cursor{};
    VertexId history[capacity];
    SearchTrace search;
    Candidate choices[Cognition::choiceLimit];
    int choiceCount{};

    void select(int id);
    void visit(VertexId vertex);
    VertexId position(int index) const;
};
