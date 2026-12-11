#include <ctime>

template <class F>
Status KnownGraph::ForEachOutgoing(VertexId v, F&& visit) const {
    if (!v.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    if (!memory.knows(v)) return {};
    return graph().ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
        if (!memory.knows(e) || !passable(n)) return {};
        if (stayOnFloor && memory.recall(n).place == Place::Flight) return {};
        return visit(n, e);
    });
}

template <class Search>
auto SearchWorkspace::measure(Counters& stats, Search run) {
    if (!profile) return run();
    const auto start = std::clock();
    auto result = run();
    stats.searchMs += 1000. * (std::clock() - start) / CLOCKS_PER_SEC;
    return result;
}
