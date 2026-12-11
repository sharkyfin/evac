#pragma once

#include "graphs/Graph.hpp"

struct BfsTraversal {
    ArraySequence<VertexId> order;
    DynamicArray<bool> visited;
    DynamicArray<Predecessor> predecessor;
};

struct NeverStop {
    bool operator()(VertexId) const noexcept;
};

// Начальные вершины уже отмечены. Массив порядка обхода служит очередью.
template <class G, class Stop = NeverStop>
Status TraverseBreadthFirst(const G& graph, BfsTraversal& result,
    int& count, Stop stop = {});

Result<BfsTraversal> PrepareBfs(int count);

template <class G>
Result<BfsTraversal> BFS(const G& graph, VertexId start);

// Порядок обхода хранит список меток, которые нужно сбросить между поисками.
class BfsWorkspace {
    BfsTraversal traversal;
    int count{};
    VertexId source;

public:
    template <class G, class Stop>
    [[nodiscard]] Status Search(const G& graph, VertexId start, Stop stop);

    [[nodiscard]] Result<Path> Route(VertexId target, int edges) const;
};

#include "graphs/algorithms/Traversal.cpp"
