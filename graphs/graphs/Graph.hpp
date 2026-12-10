#pragma once

#include "core/Result.hpp"
#include <limits.h>
#include <optional>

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
};

struct EdgeEndpoints {
    VertexId from;
    VertexId to;
};

struct Path {
    ArraySequence<VertexId> vertices;
    ArraySequence<EdgeId> edges;

    static Result<Path> Create(int edgeCount);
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
        std::optional<EdgeId> lastOutgoing;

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

public:
    enum { IsDirected = TDirection::IsDirected };

    Graph() = default;
    Graph(const Graph&) = delete;
    Graph& operator=(const Graph&) = delete;
    Graph(Graph&&) noexcept = default;
    Graph& operator=(Graph&&) noexcept = default;

    Result<Graph> Clone() const;

    Result<VertexId> AddVertex(const TVertex& value);
    Result<EdgeId> AddEdge(VertexId from, VertexId to, const TEdge& value);

    int VertexCount() const noexcept;
    int EdgeCount() const noexcept;

    Result<const TVertex*> VertexData(VertexId id) const noexcept;
    Result<const TEdge*> EdgeData(EdgeId id) const noexcept;
    Result<const EdgeEndpoints*> Endpoints(EdgeId id) const noexcept;

    template <class F>
    Status ForEachVertex(F&& callback) const;

    template <class F>
    Status ForEachEdge(F&& callback) const;

    template <class F>
    Status ForEachOutgoing(VertexId vertex, F&& callback) const;
};

template <class TVertex, class TEdge>
using DirectedGraph = Graph<TVertex, TEdge, Directed>;

template <class TVertex, class TEdge>
using UndirectedGraph = Graph<TVertex, TEdge, Undirected>;

#include "Graph.tpp"
