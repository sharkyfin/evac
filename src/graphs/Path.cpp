#include "graphs/Graph.hpp"

Result<Path> Path::Create(int edgeCount) {
    if (edgeCount < 0) return Fail(ErrorCode::InvalidArgument, "Размер должен быть неотрицательным.");
    if (edgeCount == INT_MAX) return Fail(ErrorCode::Overflow, "Превышен допустимый размер контейнера.");
    Path path;
    if (auto sized = path.vertices.Resize(edgeCount + 1); !sized) return std::unexpected(sized.error());
    if (auto sized = path.edges.Resize(edgeCount); !sized) return std::unexpected(sized.error());
    return path;
}

// Принимает только достижимую цель. Маршрут владеет собственной копией цепочки.
[[nodiscard]] Result<Path> RestoreChain(const DynamicArray<Predecessor>& predecessors,
                                              int edgeCount, VertexId start, VertexId target) {
    const int count = predecessors.GetSize();
    if (!start.Fits(count) || !target.Fits(count))
        return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    int length = 0;
    for (auto v = target; v != start; v = predecessors[v.Index()].vertex) {
        if (++length >= count || !v.Fits(count) || !predecessors[v.Index()].edge.Fits(edgeCount))
            return Fail(ErrorCode::InvalidState, "Повреждена цепочка предшественников.");
    }
    auto path = Path::Create(length);
    if (!path) return path;
    for (int i = length; i > 0; --i) {
        const auto prev = predecessors[target.Index()];
        path->vertices[i] = target;
        path->edges[i - 1] = prev.edge;
        target = prev.vertex;
    }
    path->vertices[0] = start;
    return path;
}
