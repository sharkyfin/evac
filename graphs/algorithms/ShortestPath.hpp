#pragma once

#include "algorithms/Weight.hpp"
#include "graphs/Graph.hpp"
#include "heaps/BinaryHeap.hpp"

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
    bool operator()(const DistanceEntry<Cost>& first, const DistanceEntry<Cost>& second) const {
        return first.distance > second.distance ||
            (first.distance == second.distance && first.vertex.Index() > second.vertex.Index());
    }
};

template <class Cost>
using DistanceQueue = BinaryHeap<DistanceEntry<Cost>, DistanceGreater<Cost>>;

template <class G, class Cost, class Weight>
std::expected<void, const char*> RelaxOutgoing(const G& graph, VertexId current, Weight& weight,
    const DynamicArray<bool>& settled, ShortestPaths<Cost>& paths, DistanceQueue<Cost>* queue = nullptr,
    DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report) {
    const Cost distance = paths.distance[current.Index()].value;
    return graph.ForEachOutgoing(current, [&](VertexId neighbor, EdgeId edge) -> std::expected<void, const char*> {
        if (!neighbor.Fits(settled.GetSize())) return std::unexpected("Нарушена согласованность данных графа.");
        const int next = neighbor.Index();
        if (settled[next]) return {};

        Cost edgeCost{};
        if (auto read = ReadWeight(graph.EdgeData(edge), weight, edgeCost); !read) return read;
        Cost candidate{};
        if (!TryAddDistance(distance, edgeCost, candidate)) {
            if (overflowPolicy == DistanceOverflowPolicy::Skip) return {};
            return std::unexpected("Значение веса слишком велико.");
        }

        auto& previous = paths.distance[next];
        if (previous.known && candidate >= previous.value) return {};
        if (queue) {
            if (auto added = queue->Add({neighbor, candidate}); !added) return added;
        }
        previous = {candidate, true};
        paths.predecessor[next] = {current, edge};
        return {};
    });
}

struct IgnoreSettledVertex {
    std::expected<void, const char*> operator()(VertexId) const noexcept { return {}; }
};

template <class G, class Cost, class Weight, class OnSettle>
std::expected<void, const char*> ScanDense(const G& graph, Weight& weight, ShortestPaths<Cost>& paths,
    DynamicArray<bool>& settled, OnSettle& onSettle) {
    const int count = paths.distance.GetSize();
    for (int step = 0; step < count; ++step) {
        int closest = 0;
        bool found = false;
        for (int i = 0; i < count; ++i) {
            if (settled[i] || !paths.distance[i].known) continue;
            if (!found || paths.distance[i].value < paths.distance[closest].value) {
                closest = i;
                found = true;
            }
        }
        if (!found) break;
        const VertexId current(closest);
        settled[closest] = true;
        if (auto recorded = onSettle(current); !recorded) return recorded;
        const auto relaxed = RelaxOutgoing(graph, current, weight, settled, paths);
        if (!relaxed) return relaxed;
    }
    return {};
}

template <class G, class Cost, class Weight, class OnSettle, class Stop>
std::expected<void, const char*> ScanHeap(const G& graph, Weight& weight, ShortestPaths<Cost>& paths,
    DynamicArray<bool>& settled, OnSettle& onSettle, DistanceOverflowPolicy overflowPolicy, Stop stop) {
    DistanceQueue<Cost> queue;
    if (auto added = queue.Add({paths.start, Cost{}}); !added) return added;
    while (!queue.IsEmpty()) {
        const auto entry = queue.Pop();
        if (!entry) return std::unexpected(entry.error());
        if (settled[entry->vertex.Index()]) continue;
        settled[entry->vertex.Index()] = true;
        if (auto recorded = onSettle(entry->vertex); !recorded) return recorded;
        if (stop(entry->vertex)) break;
        const auto relaxed = RelaxOutgoing(graph, entry->vertex, weight, settled, paths, &queue, overflowPolicy);
        if (!relaxed) return relaxed;
    }
    return {};
}

template <class Cost, class G>
std::expected<ShortestPaths<Cost>, const char*> PreparePaths(const G& graph, VertexId start,
    DynamicArray<bool>& settled) {
    const int count = graph.VertexCount();
    if (!start.Fits(count)) return std::unexpected("Вершина с таким ID отсутствует.");
    ShortestPaths<Cost> paths;
    paths.start = start;
    paths.edgeCount = graph.EdgeCount();
    if (auto sized = paths.distance.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = paths.predecessor.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = settled.Resize(count); !sized) return std::unexpected(sized.error());
    paths.distance[start.Index()].known = true;

    return paths;
}

template <class Cost, class G, class Weight, class OnSettle>
std::expected<ShortestPaths<Cost>, const char*> FindShortestPaths(const G& graph, VertexId start, Weight& weight,
    OnSettle& onSettle, bool useHeap, DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report) {
    const int count = graph.VertexCount();
    if (!start.Fits(count)) return std::unexpected("Вершина с таким ID отсутствует.");
    const auto validated = graph.ForEachEdge([&](EdgeId edge, VertexId, VertexId) {
        Cost cost{};
        return ReadWeight(graph.EdgeData(edge), weight, cost);
    });
    if (!validated) return std::unexpected(validated.error());

    DynamicArray<bool> settled;
    auto prepared = PreparePaths<Cost>(graph, start, settled);
    if (!prepared) return prepared;
    auto& paths = *prepared;
    const auto scanned = useHeap ? ScanHeap(graph, weight, paths, settled, onSettle, overflowPolicy, [](VertexId) { return false; })
                                 : ScanDense(graph, weight, paths, settled, onSettle);
    if (!scanned) return std::unexpected(scanned.error());
    return prepared;
}

template <class G, class Weight, class OnSettle = IgnoreSettledVertex>
auto DijkstraDense(const G& graph, VertexId start, Weight&& weight, OnSettle&& onSettle = {}) {
    using Cost = decltype(auto(weight(**graph.EdgeData(EdgeId{}))));
    return FindShortestPaths<Cost>(graph, start, weight, onSettle, false);
}

template <class G, class Weight, class OnSettle = IgnoreSettledVertex>
auto DijkstraHeap(const G& graph, VertexId start, Weight&& weight, OnSettle&& onSettle = {},
    DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report) {
    using Cost = decltype(auto(weight(**graph.EdgeData(EdgeId{}))));
    return FindShortestPaths<Cost>(graph, start, weight, onSettle, true, overflowPolicy);
}

template <class Cost>
std::expected<int, const char*> PathLength(const ShortestPaths<Cost>& paths, VertexId target) {
    const int count = paths.distance.GetSize();
    const auto start = paths.start;
    if (!start.Fits(count) || paths.predecessor.GetSize() != count || !paths.distance[start.Index()].known) {
        return std::unexpected("Повреждена цепочка предшественников.");
    }
    if (!target.Fits(count)) return std::unexpected("Вершина с таким ID отсутствует.");
    if (!paths.distance[target.Index()].known) return std::unexpected("Путь отсутствует.");

    int length = 0;
    for (VertexId current = target; current != start; ++length) {
        if (length == count - 1 || !current.Fits(count) || !paths.distance[current.Index()].known) {
            return std::unexpected("Повреждена цепочка предшественников.");
        }
        const auto& predecessor = paths.predecessor[current.Index()];
        if (!predecessor.edge.Fits(paths.edgeCount)) return std::unexpected("Повреждена цепочка предшественников.");
        current = predecessor.vertex;
    }

    return length;
}

template <class Cost>
void WritePath(const ShortestPaths<Cost>& paths, VertexId target, Path& path, int first, int last) {
    VertexId current = target;
    for (int i = last; i > first; --i) {
        const auto& predecessor = paths.predecessor[current.Index()];
        path.vertices[i] = current;
        path.edges[i - 1] = predecessor.edge;
        current = predecessor.vertex;
    }
    path.vertices[first] = paths.start;
}

template <class Cost>
std::expected<Path, const char*> RestorePath(const ShortestPaths<Cost>& paths, VertexId target) {
    const auto length = PathLength(paths, target);
    if (!length) return std::unexpected(length.error());
    auto path = Path::Create(*length);
    if (path) WritePath(paths, target, *path, 0, *length);
    return path;
}

// Для графа с заранее проверенными неотрицательными весами. Расстояние до
// первой извлечённой цели окончательное. Остальные метки наружу не выдаём.
template <class G, class Weight, class Goal, class OnSettle>
std::expected<Path, const char*> DijkstraNearest(const G& graph, VertexId start, Weight weight,
                                                 Goal goal, OnSettle onSettle) {
    using Cost = decltype(auto(weight(**graph.EdgeData(EdgeId{}))));
    DynamicArray<bool> settled;
    auto paths = PreparePaths<Cost>(graph, start, settled);
    if (!paths) return std::unexpected(paths.error());
    VertexId target(-1);
    auto stop = [&](VertexId v) {
        if (!goal(v)) return false;
        target = v;
        return true;
    };
    auto found = ScanHeap(graph, weight, *paths, settled, onSettle, DistanceOverflowPolicy::Report, stop);
    if (!found) return std::unexpected(found.error());
    if (!target.Fits(graph.VertexCount())) return Path{};
    return RestorePath(*paths, target);
}

