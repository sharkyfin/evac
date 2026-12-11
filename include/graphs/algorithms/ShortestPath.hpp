#pragma once

#include "graphs/algorithms/Weight.hpp"
#include "graphs/Graph.hpp"
#include "graphs/heaps/BinaryHeap.hpp"

template <class Cost>
struct ShortestPaths {
    VertexId start;
    int edgeCount{0};
    DynamicArray<Distance<Cost>> distance;
    DynamicArray<Predecessor> predecessor;
};

enum class DistanceOverflowPolicy { Report, Skip };

template <class Cost>
struct DistanceEntry {
    VertexId vertex;
    Cost distance{};
};

template <class Cost>
struct DistanceGreater {
    bool operator()(const DistanceEntry<Cost>& first, const DistanceEntry<Cost>& second) const;
};

template <class Cost>
using DistanceQueue = BinaryHeap<DistanceEntry<Cost>, DistanceGreater<Cost>>;

struct IgnoreSettledVertex {
    Status operator()(VertexId) const noexcept;
};

template <class G, class Weight, class OnSettle = IgnoreSettledVertex>
auto DijkstraDense(const G& graph, VertexId start, Weight&& weight, OnSettle&& onSettle = {});

template <class G, class Weight, class OnSettle = IgnoreSettledVertex>
auto DijkstraHeap(const G& graph, VertexId start, Weight&& weight, OnSettle&& onSettle = {},
    DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report);

template <class Cost>
[[nodiscard]] Result<Path> RestorePath(const ShortestPaths<Cost>& paths, VertexId target);

// Повторный запуск очищает только созданные ранее метки, в том числе после досрочного выхода.
template <class Cost>
class DijkstraWorkspace {
    ShortestPaths<Cost> paths;
    DynamicArray<bool> settled;
    DynamicArray<VertexId> touched;
    DistanceQueue<Cost> queue;

public:
    [[nodiscard]] Result<Path> Route(VertexId target) const;
    template <class G, class Weight, class Stop, class OnSettle>
    [[nodiscard]] Status Search(const G& graph, VertexId start, Weight weight, Stop stop, OnSettle record);

    template <class G, class Weight, class Goal, class OnSettle>
    [[nodiscard]] Result<Path> Nearest(const G& graph, VertexId start, Weight weight, Goal goal,
                                       OnSettle onSettle);
};

#include "graphs/algorithms/ShortestPath.cpp"
