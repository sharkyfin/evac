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
Status RelaxOutgoing(const G& graph, VertexId current, Weight& weight,
    const DynamicArray<bool>& settled, ShortestPaths<Cost>& paths, DistanceQueue<Cost>* queue = nullptr,
    DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report, DynamicArray<VertexId>* touched = nullptr) {
    const Cost distance = paths.distance[current.Index()].value;
    return graph.ForEachOutgoing(current, [&](VertexId neighbor, EdgeId edge) -> Status {
        if (!neighbor.Fits(settled.GetSize())) return Fail(ErrorCode::InvalidTopology, "Нарушена согласованность данных графа.");
        const int next = neighbor.Index();
        if (settled[next]) return {};

        Cost edgeCost{};
        auto directed = [&](const auto& base) {
            if constexpr (requires { weight(current, neighbor, edge, base); })
                return weight(current, neighbor, edge, base);
            else return weight(base);
        };
        if (auto read = ReadWeight(graph.EdgeData(edge), directed, edgeCost); !read) return read;
        Cost candidate{};
        if (!TryAddDistance(distance, edgeCost, candidate)) {
            if (overflowPolicy == DistanceOverflowPolicy::Skip) return {};
            return Fail(ErrorCode::Overflow, "Значение веса слишком велико.");
        }

        auto& previous = paths.distance[next];
        if (previous.known && candidate >= previous.value) return {};
        if (touched && !previous.known) {
            if (auto added = touched->Append(neighbor); !added) return added;
        }
        if (queue) {
            if (auto added = queue->Add({neighbor, candidate}); !added) return added;
        }
        previous = {candidate, true};
        paths.predecessor[next] = {current, edge};
        return {};
    });
}

struct IgnoreSettledVertex {
    Status operator()(VertexId) const noexcept { return {}; }
};

template <class G, class Cost, class Weight, class OnSettle>
Status ScanDense(const G& graph, Weight& weight, ShortestPaths<Cost>& paths,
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
Status ScanHeap(const G& graph, Weight& weight, ShortestPaths<Cost>& paths,
    DynamicArray<bool>& settled, OnSettle& onSettle, DistanceOverflowPolicy overflowPolicy, Stop stop,
    DistanceQueue<Cost>& queue, DynamicArray<VertexId>* touched = nullptr) {
    if (auto added = queue.Add({paths.start, Cost{}}); !added) return added;
    while (!queue.IsEmpty()) {
        const auto entry = queue.Pop();
        if (!entry) return std::unexpected(entry.error());
        if (settled[entry->vertex.Index()]) continue;
        settled[entry->vertex.Index()] = true;
        if (auto recorded = onSettle(entry->vertex); !recorded) return recorded;
        if (stop(entry->vertex)) break;
        const auto relaxed = RelaxOutgoing(graph, entry->vertex, weight, settled, paths, &queue, overflowPolicy, touched);
        if (!relaxed) return relaxed;
    }
    return {};
}

template <class Cost, class G>
Result<ShortestPaths<Cost>> PreparePaths(const G& graph, VertexId start,
    DynamicArray<bool>& settled) {
    const int count = graph.VertexCount();
    if (!start.Fits(count)) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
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
Result<ShortestPaths<Cost>> FindShortestPaths(const G& graph, VertexId start, Weight& weight,
    OnSettle& onSettle, bool useHeap, DistanceOverflowPolicy overflowPolicy = DistanceOverflowPolicy::Report) {
    const int count = graph.VertexCount();
    if (!start.Fits(count)) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    const auto validated = graph.ForEachEdge([&](EdgeId edge, VertexId, VertexId) {
        Cost cost{};
        return ReadWeight(graph.EdgeData(edge), weight, cost);
    });
    if (!validated) return std::unexpected(validated.error());

    DynamicArray<bool> settled;
    auto prepared = PreparePaths<Cost>(graph, start, settled);
    if (!prepared) return prepared;
    auto& paths = *prepared;
    DistanceQueue<Cost> queue;
    const auto scanned = useHeap ? ScanHeap(graph, weight, paths, settled, onSettle, overflowPolicy, [](VertexId) { return false; }, queue)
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
[[nodiscard]] Result<Path> RestorePath(const ShortestPaths<Cost>& paths, VertexId target) {
    if (!target.Fits(paths.distance.GetSize()))
        return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    if (!paths.distance[target.Index()].known) return Path{};
    return RestoreChain(paths.predecessor, paths.edgeCount, paths.start, target);
}

// Повторный запуск очищает только созданные ранее метки, в том числе после досрочного выхода.
template <class Cost>
class DijkstraWorkspace {
    ShortestPaths<Cost> paths;
    DynamicArray<bool> settled;
    DynamicArray<VertexId> touched;
    DistanceQueue<Cost> queue;

public:
    [[nodiscard]] Result<Path> Route(VertexId target) const {
        if (!target.Fits(settled.GetSize())) return Fail(ErrorCode::OutOfRange, "Unknown target");
        if (!settled[target.Index()]) return Path{};
        return RestorePath(paths, target);
    }
    template <class G, class Weight, class Stop, class OnSettle>
    [[nodiscard]] Status Search(const G& graph, VertexId start, Weight weight, Stop stop, OnSettle record) {
        if (!start.Fits(graph.VertexCount()))
            return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
        if (paths.distance.GetSize() != graph.VertexCount()) {
            DynamicArray<bool> freshSettled;
            auto fresh = PreparePaths<Cost>(graph, start, freshSettled);
            if (!fresh) return std::unexpected(fresh.error());
            paths = Move(*fresh);
            paths.distance[start.Index()].known = false;
            settled = Move(freshSettled);
        } else {
            for (int i = 0; i < touched.GetSize(); ++i) {
                const int v = touched[i].Index();
                paths.distance[v].known = settled[v] = false;
            }
        }
        touched.Reset();
        queue.Reset();
        if (auto added = touched.Append(start); !added) return std::unexpected(added.error());
        paths.start = start;
        paths.edgeCount = graph.EdgeCount();
        paths.distance[start.Index()] = {Cost{}, true};
        auto onSettle = [&](VertexId v) {
            const int i = v.Index();
            return record(v, paths.distance[i].value, v == start ? Predecessor{} : paths.predecessor[i]);
        };
        return ScanHeap(graph, weight, paths, settled, onSettle, DistanceOverflowPolicy::Report,
                        stop, queue, &touched);
    }

    template <class G, class Weight, class Goal, class OnSettle>
    [[nodiscard]] Result<Path> Nearest(const G& graph, VertexId start, Weight weight, Goal goal,
                                       OnSettle onSettle) {
        std::optional<VertexId> target;
        auto found = Search(graph, start, weight, [&](VertexId v) {
            if (!goal(v)) return false;
            target = v;
            return true;
        }, [&](VertexId v, Cost, Predecessor) { return onSettle(v); });
        if (!found) return std::unexpected(found.error());
        return target ? Route(*target) : Result<Path>(Path{});
    }
};
