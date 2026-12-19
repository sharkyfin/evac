#include "core/diagnostics.hpp"

void SearchTrace::begin(int now, SearchKind algorithm) {
    kind = algorithm;
    tick = now;
    target = VertexId(-1);
    count = 0;
}

void SearchTrace::visit(VertexId vertex) {
    if (count < capacity) vertices[count] = vertex;
    ++count;
}

void AgentTrace::select(int id) {
    agent = id;
    size = cursor = choiceCount = 0;
    search.begin(-1);
}

void AgentTrace::visit(VertexId vertex) {
    // За время ожидания может пройти много тактов, но на следе это всё ещё одна точка.
    if (size && history[(cursor + capacity - 1) % capacity] == vertex) return;
    history[cursor] = vertex;
    cursor = (cursor + 1) % capacity;
    if (size < capacity) ++size;
}

VertexId AgentTrace::position(int index) const { return history[(cursor + capacity - size + index) % capacity]; }
