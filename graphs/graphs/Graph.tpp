#pragma once

inline std::expected<Path, const char*> Path::Create(int edgeCount) {
    if (edgeCount < 0) return std::unexpected("Размер должен быть неотрицательным.");
    if (edgeCount == INT_MAX) return std::unexpected("Превышен допустимый размер контейнера.");
    Path path;
    if (auto sized = path.vertices.Resize(edgeCount + 1); !sized) return std::unexpected(sized.error());
    if (auto sized = path.edges.Resize(edgeCount); !sized) return std::unexpected(sized.error());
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
    // The tail's link points to the first edge of the ring.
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
std::expected<EdgeId, const char*> Graph<TVertex, TEdge, TDirection>::AppendEdge(
    VertexId from, VertexId to, const TEdge& value) {
    const EdgeId id(EdgeCount());
    if (auto added = edges.Append(Edge(from, to, value)); !added) return std::unexpected(added.error());
    LinkOutgoing(from, id);
    if constexpr (!TDirection::IsDirected) {
        if (from != to) LinkOutgoing(to, id);
    }
    return id;
}

template <class TVertex, class TEdge, class TDirection>
auto Graph<TVertex, TEdge, TDirection>::Clone() const -> std::expected<Graph, const char*> {
    Graph copy;
    if (auto reserved = copy.vertices.Reserve(VertexCount()); !reserved) return std::unexpected(reserved.error());
    if (auto reserved = copy.edges.Reserve(EdgeCount()); !reserved) return std::unexpected(reserved.error());
    for (int i = 0; i < VertexCount(); ++i) {
        if (auto added = copy.AddVertex(vertices[i].value); !added) return std::unexpected(added.error());
    }
    for (int i = 0; i < EdgeCount(); ++i) {
        const auto& edge = edges[i];
        const auto added = copy.AppendEdge(edge.endpoints.from, edge.endpoints.to, edge.value);
        if (!added) return std::unexpected(added.error());
    }
    return copy;
}

template <class TVertex, class TEdge, class TDirection>
std::expected<VertexId, const char*> Graph<TVertex, TEdge, TDirection>::AddVertex(const TVertex& value) {
    const VertexId id(VertexCount());
    if (auto added = vertices.Append(Vertex(value)); !added) return std::unexpected(added.error());
    return id;
}

template <class TVertex, class TEdge, class TDirection>
std::expected<EdgeId, const char*> Graph<TVertex, TEdge, TDirection>::AddEdge(
    VertexId from, VertexId to, const TEdge& value) {
    if (!from.Fits(VertexCount())) return std::unexpected("Вершина с таким ID отсутствует.");
    if (!to.Fits(VertexCount())) return std::unexpected("Вершина с таким ID отсутствует.");
    return AppendEdge(from, to, value);
}

template <class TVertex, class TEdge, class TDirection>
int Graph<TVertex, TEdge, TDirection>::VertexCount() const noexcept { return vertices.GetSize(); }

template <class TVertex, class TEdge, class TDirection>
int Graph<TVertex, TEdge, TDirection>::EdgeCount() const noexcept { return edges.GetSize(); }

template <class TVertex, class TEdge, class TDirection>
std::expected<const TVertex*, const char*> Graph<TVertex, TEdge, TDirection>::VertexData(VertexId id) const noexcept {
    if (!id.Fits(VertexCount())) return std::unexpected("Запись не найдена.");
    return &vertices[id.Index()].value;
}

template <class TVertex, class TEdge, class TDirection>
std::expected<const TEdge*, const char*> Graph<TVertex, TEdge, TDirection>::EdgeData(EdgeId id) const noexcept {
    if (!id.Fits(EdgeCount())) return std::unexpected("Запись не найдена.");
    return &edges[id.Index()].value;
}

template <class TVertex, class TEdge, class TDirection>
std::expected<const EdgeEndpoints*, const char*> Graph<TVertex, TEdge, TDirection>::Endpoints(EdgeId id) const noexcept {
    if (!id.Fits(EdgeCount())) return std::unexpected("Запись не найдена.");
    return &edges[id.Index()].endpoints;
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
std::expected<void, const char*> Graph<TVertex, TEdge, TDirection>::ForEachVertex(F&& callback) const {
    for (int i = 0; i < VertexCount(); ++i) {
        const std::expected<void, const char*> step = callback(VertexId(i));
        if (!step) return step;
    }
    return {};
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
std::expected<void, const char*> Graph<TVertex, TEdge, TDirection>::ForEachEdge(F&& callback) const {
    for (int i = 0; i < EdgeCount(); ++i) {
        const auto endpoints = edges[i].endpoints;
        const std::expected<void, const char*> step = callback(EdgeId(i), endpoints.from, endpoints.to);
        if (!step) return step;
    }
    return {};
}

template <class TVertex, class TEdge, class TDirection>
template <class F>
std::expected<void, const char*> Graph<TVertex, TEdge, TDirection>::ForEachOutgoing(
    VertexId vertex, F&& callback) const {
    if (!vertex.Fits(VertexCount())) return std::unexpected("Вершина с таким ID отсутствует.");
    const auto& tail = vertices[vertex.Index()].lastOutgoing;
    if (!tail) return {};
    const auto& last = edges[tail->Index()];
    EdgeId next = last.next[last.OutgoingSlot(vertex)];
    while (true) {
        const EdgeId id = next;
        const auto& edge = edges[id.Index()];
        const int slot = edge.OutgoingSlot(vertex);
        const auto neighbor = slot == 0 ? edge.endpoints.to : edge.endpoints.from;
        const std::expected<void, const char*> step = callback(neighbor, id);
        if (!step) return step;
        if (id == *tail) return {};
        next = edge.next[slot];
    }
}
