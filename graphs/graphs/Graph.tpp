#pragma once

inline Result<Path> Path::Create(int edgeCount) {
    if (edgeCount < 0) return Fail(ErrorCode::InvalidArgument, "Размер должен быть неотрицательным.");
    if (edgeCount == INT_MAX) return Fail(ErrorCode::Overflow, "Превышен допустимый размер контейнера.");
    Path path;
    if (auto sized = path.vertices.Resize(edgeCount + 1); !sized) return std::unexpected(sized.error());
    if (auto sized = path.edges.Resize(edgeCount); !sized) return std::unexpected(sized.error());
    return path;
}

// Принимает только достижимую цель. Маршрут владеет собственной копией цепочки.
[[nodiscard]] inline Result<Path> RestoreChain(const DynamicArray<Predecessor>& predecessors,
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

template <class TVertex, class TEdge, class TDirection>
Graph<TVertex, TEdge, TDirection>::Vertex::Vertex(const TVertex& value) : value(value) {}

template <class TVertex, class TEdge, class TDirection>
Graph<TVertex, TEdge, TDirection>::Edge::Edge(VertexId from, VertexId to, const TEdge& value)
    : value(value), endpoints{from, to} {}

template <class TVertex, class TEdge, class TDirection>
int Graph<TVertex, TEdge, TDirection>::Edge::OutgoingSlot(VertexId owner) const noexcept {
    return (TDirection::IsDirected || endpoints.from == owner) ? 0 : 1;
}

template <class TVertex, class TEdge, class TDirection>
void Graph<TVertex, TEdge, TDirection>::LinkOutgoing(VertexId owner, EdgeId id) noexcept {
    auto& tail = vertices[owner.Index()].lastOutgoing;
    auto& edge = edges[id.Index()];
    auto& next = edge.next[edge.OutgoingSlot(owner)];
    // Хвост кольца указывает на первое ребро списка.
    if (!tail) {
        next = id;
    } else {
        auto& previous = edges[tail->Index()];
        auto& previousNext = previous.next[previous.OutgoingSlot(owner)];
        next = previousNext;
        previousNext = id;
    }
    tail = id;
}

template <class TVertex, class TEdge, class TDirection>
auto Graph<TVertex, TEdge, TDirection>::Clone() const -> Result<Graph> {
    // Кольца смежности хранят только ID, поэтому копирование сохраняет все связи.
    auto points = vertices.Clone();
    if (!points) return std::unexpected(points.error());
    auto links = edges.Clone();
    if (!links) return std::unexpected(links.error());
    Graph copy;
    copy.vertices = Move(*points);
    copy.edges = Move(*links);
    return copy;
}

template <class TVertex, class TEdge, class TDirection>
Result<VertexId> Graph<TVertex, TEdge, TDirection>::AddVertex(const TVertex& value) {
    const VertexId id(VertexCount());
    if (auto added = vertices.Append(Vertex(value)); !added) return std::unexpected(added.error());
    return id;
}

template <class TVertex, class TEdge, class TDirection>
Result<EdgeId> Graph<TVertex, TEdge, TDirection>::AddEdge(
    VertexId from, VertexId to, const TEdge& value) {
    if (!from.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    if (!to.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    const EdgeId id(EdgeCount());
    if (auto added = edges.Append(Edge(from, to, value)); !added) return std::unexpected(added.error());
    LinkOutgoing(from, id);
    if constexpr (!TDirection::IsDirected) {
        if (from != to) LinkOutgoing(to, id);
    }
    return id;
}

template <class TVertex, class TEdge, class TDirection>
int Graph<TVertex, TEdge, TDirection>::VertexCount() const noexcept { return vertices.GetSize(); }

template <class TVertex, class TEdge, class TDirection>
int Graph<TVertex, TEdge, TDirection>::EdgeCount() const noexcept { return edges.GetSize(); }

template <class TVertex, class TEdge, class TDirection>
Result<const TVertex*> Graph<TVertex, TEdge, TDirection>::VertexData(VertexId id) const noexcept {
    if (!id.Fits(VertexCount())) return Fail(ErrorCode::NotFound, "Запись не найдена.");
    return &vertices[id.Index()].value;
}

template <class TVertex, class TEdge, class TDirection>
Result<const TEdge*> Graph<TVertex, TEdge, TDirection>::EdgeData(EdgeId id) const noexcept {
    if (!id.Fits(EdgeCount())) return Fail(ErrorCode::NotFound, "Запись не найдена.");
    return &edges[id.Index()].value;
}

template <class TVertex, class TEdge, class TDirection>
Result<const EdgeEndpoints*> Graph<TVertex, TEdge, TDirection>::Endpoints(EdgeId id) const noexcept {
    if (!id.Fits(EdgeCount())) return Fail(ErrorCode::NotFound, "Запись не найдена.");
    return &edges[id.Index()].endpoints;
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
Status Graph<TVertex, TEdge, TDirection>::ForEachVertex(F&& callback) const {
    for (int i = 0; i < VertexCount(); ++i) {
        const Status step = callback(VertexId(i));
        if (!step) return step;
    }
    return {};
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
Status Graph<TVertex, TEdge, TDirection>::ForEachEdge(F&& callback) const {
    for (int i = 0; i < EdgeCount(); ++i) {
        const auto endpoints = edges[i].endpoints;
        const Status step = callback(EdgeId(i), endpoints.from, endpoints.to);
        if (!step) return step;
    }
    return {};
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
Status Graph<TVertex, TEdge, TDirection>::ForEachOutgoing(
    VertexId vertex, F&& callback) const {
    if (!vertex.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    const auto& tail = vertices[vertex.Index()].lastOutgoing;
    if (!tail) return {};
    const auto& last = edges[tail->Index()];
    EdgeId next = last.next[last.OutgoingSlot(vertex)];
    while (true) {
        const EdgeId id = next;
        const auto& edge = edges[id.Index()];
        const int slot = edge.OutgoingSlot(vertex);
        const auto neighbor = slot == 0 ? edge.endpoints.to : edge.endpoints.from;
        const Status step = callback(neighbor, id);
        if (!step) return step;
        if (id == *tail) return {};
        next = edge.next[slot];
    }
}
