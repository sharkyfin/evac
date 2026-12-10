#pragma once
#include "world.hpp"

namespace evac {
struct CellTelemetry {
    uint32_t visits{}, conflicts{}, evacuated{};
};

enum class SearchKind { None, Frontier, Dijkstra };
struct SearchTrace {
    static constexpr int capacity = 1024;
    SearchKind kind{};
    int tick{}, count{};
    VertexId target{-1};
    VertexId vertices[capacity];

    void begin(SearchKind algorithm, int now) {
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

    void select(int id) {
        agent = id;
        size = cursor = 0;
        search.begin(SearchKind::None, 0);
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
