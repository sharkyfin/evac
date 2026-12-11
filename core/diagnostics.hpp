#pragma once
#include "cognition.hpp"

namespace evac {
struct CellTelemetry {
    uint32_t visits{}, conflicts{}, evacuated{};
};

enum class SearchKind { Dijkstra, BreadthFirst };

struct SearchTrace {
    static constexpr int capacity = 1024;
    SearchKind kind{};
    int tick{-1}, count{};
    VertexId target{-1};
    VertexId vertices[capacity];

    void begin(int now, SearchKind algorithm = SearchKind::Dijkstra) {
        kind = algorithm;
        tick = now;
        target = VertexId(-1);
        count = 0;
    }
    void visit(VertexId vertex) {
        if (count < capacity) vertices[count] = vertex;
        ++count;
    }
};

struct AgentTrace {
    static constexpr int capacity = 128;
    int agent{-1}, size{}, cursor{};
    VertexId history[capacity];
    SearchTrace search;
    Candidate choices[4];
    int choiceCount{};

    void select(int id) {
        agent = id;
        size = cursor = choiceCount = 0;
        search.begin(-1);
    }
    void visit(VertexId vertex) {
        if (size && history[(cursor + capacity - 1) % capacity] == vertex) return;
        history[cursor] = vertex;
        cursor = (cursor + 1) % capacity;
        if (size < capacity) ++size;
    }
    VertexId position(int index) const { return history[(cursor + capacity - size + index) % capacity]; }
};
} // namespace evac
