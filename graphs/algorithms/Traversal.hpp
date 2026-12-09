#pragma once

#include "graphs/Graph.hpp"

struct BfsTraversal {
    ArraySequence<VertexId> order;
    DynamicArray<bool> visited;
    DynamicArray<Predecessor> predecessor;
};

// Начальные вершины уже отмечены. Массив порядка обхода служит очередью.
template <class G>
std::expected<void, const char*> TraverseBreadthFirst(const G& graph, BfsTraversal& result,
    int& count) {
    for (int head = 0; head < count; ++head) {
        const VertexId current = result.order[head];
        const auto scanned = graph.ForEachOutgoing(current, [&](VertexId neighbor, EdgeId edge)
            -> std::expected<void, const char*> {
            if (!neighbor.Fits(result.visited.GetSize())) {
                return std::unexpected("Нарушена согласованность данных графа.");
            }
            if (result.visited[neighbor.Index()]) return {};
            result.order[count++] = neighbor;
            result.visited[neighbor.Index()] = true;
            result.predecessor[neighbor.Index()] = Predecessor{current, edge};
            return {};
        });
        if (!scanned) return scanned;
    }
    return {};
}

inline std::expected<BfsTraversal, const char*> PrepareBfs(int count) {
    BfsTraversal result;
    if (auto sized = result.predecessor.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = result.visited.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = result.order.Resize(count); !sized) return std::unexpected(sized.error());
    return result;
}

template <class G>
std::expected<BfsTraversal, const char*> BFS(const G& graph, VertexId start) {
    if (!start.Fits(graph.VertexCount())) return std::unexpected("Вершина с таким ID отсутствует.");
    auto result = PrepareBfs(graph.VertexCount());
    if (!result) return result;
    int count = 1;
    result->order[0] = start;
    result->visited[start.Index()] = true;
    const auto walked = TraverseBreadthFirst(graph, *result, count);
    if (!walked) return std::unexpected(walked.error());
    if (auto sized = result->order.Resize(count); !sized) return std::unexpected(sized.error());
    return result;
}
