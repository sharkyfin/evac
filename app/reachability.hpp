#pragma once
#include "simulation.hpp"

namespace evac {
// Контрольный BFS выполняется только при выгрузке, когда симуляция уже завершена.
// Непроходимые вершины помечены заранее, текущую занятость людьми не учитываем.
inline Result<DynamicArray<int>> physicalExitDistances(const Simulation& sim) {
    const auto& b = sim.layout();
    const auto& cells = sim.state().cells;
    auto bfs = PrepareBfs(cells.GetSize());
    if (!bfs) return std::unexpected(bfs.error());
    DynamicArray<int> steps;
    if (auto sized = steps.Resize(cells.GetSize()); !sized) return std::unexpected(sized.error());
    int count = 0;
    for (int i = 0; i < cells.GetSize(); ++i) {
        const auto tile = b.tile(VertexId(i));
        const bool exit = (tile == Tile::Exit || tile == Tile::Pad) && !impassable(cells[i]);
        steps[i] = exit ? 0 : -1;
        bfs->visited[i] = exit || impassable(cells[i]);
        if (exit) bfs->order[count++] = VertexId(i);
    }
    const int exits = count;
    if (auto result = TraverseBreadthFirst(b.graph(), *bfs, count); !result) return std::unexpected(result.error());
    for (int j = exits; j < count; ++j) {
        const int i = bfs->order[j].Index();
        steps[i] = steps[bfs->predecessor[i].vertex.Index()] + 1;
    }
    return steps;
}

} // namespace evac
