#pragma once

#include <expected>
#include <limits.h>

#include "sequences/ArraySequence.hpp"
#include "sequences/DynamicArray.hpp"

struct Directed {
    static constexpr bool IsDirected = true;
};

struct Undirected {
    static constexpr bool IsDirected = false;
};

class VertexId {
private:
    int value{0};

public:
    VertexId() = default;
    explicit constexpr VertexId(int value) : value(value) {}
    constexpr int Index() const noexcept { return value; }
    constexpr bool Fits(int count) const noexcept { return value >= 0 && value < count; }
    constexpr bool operator==(VertexId other) const noexcept { return value == other.value; }
    constexpr bool operator!=(VertexId other) const noexcept { return value != other.value; }
};

class EdgeId {
private:
    int value{0};

public:
    EdgeId() = default;
    explicit constexpr EdgeId(int value) : value(value) {}
    constexpr int Index() const noexcept { return value; }
    constexpr bool Fits(int count) const noexcept { return value >= 0 && value < count; }
    constexpr bool operator==(EdgeId other) const noexcept { return value == other.value; }
    constexpr bool operator!=(EdgeId other) const noexcept { return value != other.value; }
};

struct EdgeEndpoints {
    VertexId from;
    VertexId to;
};

struct Path {
    ArraySequence<VertexId> vertices;
    ArraySequence<EdgeId> edges;

    static std::expected<Path, const char*> Create(int edgeCount);
};

struct Predecessor {
    VertexId vertex;
    EdgeId edge;
};

template <class TVertex, class TEdge, class TDirection>
class Graph {
private:
    struct Vertex {
        TVertex value;
        std::expected<EdgeId, const char*> lastOutgoing{std::unexpected("Запись не найдена.")};

        explicit Vertex(const TVertex& value);
    };

    struct Edge {
        TEdge value;
        EdgeEndpoints endpoints;
        EdgeId next[TDirection::IsDirected ? 1 : 2];

        Edge(VertexId from, VertexId to, const TEdge& value);
        int OutgoingSlot(VertexId owner) const noexcept;
    };

    DynamicArray<Vertex> vertices;
    DynamicArray<Edge> edges;

    void LinkOutgoing(VertexId owner, EdgeId id) noexcept;
    std::expected<EdgeId, const char*> AppendEdge(VertexId from, VertexId to, const TEdge& value);

public:
    enum { IsDirected = TDirection::IsDirected };

    Graph() = default;
    Graph(const Graph&) = delete;
    Graph& operator=(const Graph&) = delete;
    Graph(Graph&&) noexcept = default;
    Graph& operator=(Graph&&) noexcept = default;

    std::expected<Graph, const char*> Clone() const;

    std::expected<VertexId, const char*> AddVertex(const TVertex& value);
    std::expected<EdgeId, const char*> AddEdge(VertexId from, VertexId to, const TEdge& value);

    int VertexCount() const noexcept;
    int EdgeCount() const noexcept;

    std::expected<const TVertex*, const char*> VertexData(VertexId id) const noexcept;
    std::expected<const TEdge*, const char*> EdgeData(EdgeId id) const noexcept;
    std::expected<const EdgeEndpoints*, const char*> Endpoints(EdgeId id) const noexcept;

    template <class F>
    std::expected<void, const char*> ForEachVertex(F&& callback) const;

    template <class F>
    std::expected<void, const char*> ForEachEdge(F&& callback) const;

    template <class F>
    std::expected<void, const char*> ForEachOutgoing(VertexId vertex, F&& callback) const;
};

template <class TVertex, class TEdge>
using DirectedGraph = Graph<TVertex, TEdge, Directed>;

template <class TVertex, class TEdge>
using UndirectedGraph = Graph<TVertex, TEdge, Undirected>;

#include "Graph.tpp"
