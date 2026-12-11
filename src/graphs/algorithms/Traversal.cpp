inline bool NeverStop::operator()(VertexId) const noexcept { return false; }

template <class G, class Stop>
Status TraverseBreadthFirst(const G& graph, BfsTraversal& result,
    int& count, Stop stop) {
    const int size = graph.VertexCount();
    if (count < 0 || count > size || result.visited.GetSize() != size ||
        result.predecessor.GetSize() != size || result.order.GetCount() != size)
        return Fail(ErrorCode::InvalidArgument, "Размер рабочей области BFS не совпадает с графом.");
    for (int head = 0; head < count; ++head) {
        const VertexId current = result.order[head];
        if (stop(current)) break;
        const auto scanned = graph.ForEachOutgoing(current, [&](VertexId neighbor, EdgeId edge)
            -> Status {
            if (!neighbor.Fits(result.visited.GetSize())) {
                return Fail(ErrorCode::InvalidTopology, "Нарушена согласованность данных графа.");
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

template <class G>
Result<BfsTraversal> BFS(const G& graph, VertexId start) {
    if (!start.Fits(graph.VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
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

template <class G, class Stop>
Status BfsWorkspace::Search(const G& graph, VertexId start, Stop stop) {
    const int size = graph.VertexCount();
    if (!start.Fits(size)) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    if (size != traversal.visited.GetSize()) {
        auto fresh = PrepareBfs(size);
        if (!fresh) return std::unexpected(fresh.error());
        traversal = Move(*fresh);
    } else {
        for (int i = 0; i < count; ++i) traversal.visited[traversal.order[i].Index()] = false;
    }
    source = start;
    count = 1;
    traversal.order[0] = start;
    traversal.visited[start.Index()] = true;
    return TraverseBreadthFirst(graph, traversal, count, stop);
}
