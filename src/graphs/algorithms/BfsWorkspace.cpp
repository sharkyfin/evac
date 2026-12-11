#include "graphs/algorithms/Traversal.hpp"

Result<BfsTraversal> PrepareBfs(int count) {
    BfsTraversal result;
    if (auto sized = result.predecessor.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = result.visited.Resize(count); !sized) return std::unexpected(sized.error());
    if (auto sized = result.order.Resize(count); !sized) return std::unexpected(sized.error());
    return result;
}

Result<Path> BfsWorkspace::Route(VertexId target, int edges) const {
    if (!target.Fits(traversal.visited.GetSize()))
        return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
    if (!traversal.visited[target.Index()]) return Path{};
    return RestoreChain(traversal.predecessor, edges, source, target);
}
