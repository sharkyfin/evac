#pragma once

#include "core/agent.hpp"
#include "core/diagnostics.hpp"
#include "libs/algorithms/ShortestPath.hpp"
#include "libs/algorithms/Traversal.hpp"
#include <ctime>

// Поиск использует общую нумерацию вершин здания, но обходит только знакомые агенту
// проходы. Так можно строить пути по личной карте без копирования графа.
class KnownGraph {
    const GridGraph& graph() const;
    const Knowledge& memory;
    int tick;
    bool stayOnFloor; // при поиске на этаже можно дойти до лестницы, но нельзя войти на марш

public:
    KnownGraph(const Knowledge& k, int t = 0, bool local = false);
    int bearing(VertexId from, VertexId to) const;
    int distanceSquared(VertexId from, VertexId to) const;
    int VertexCount() const;
    int EdgeCount() const;
    [[nodiscard]] Result<const int*> EdgeData(EdgeId e) const;
    bool passable(VertexId v) const;
    bool blocked(const NavigationState& route) const;
    template <class F>
    [[nodiscard]] Status ForEachOutgoing(VertexId v, F&& visit) const {
        if (!v.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
        if (!memory.knows(v)) return {};
        return graph().ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
            if (!memory.knows(e) || !passable(n)) return {};
            if (stayOnFloor && memory.recall(n).place == Place::Flight) return {};
            return visit(n, e);
        });
    }
};

// Эти признаки относятся ко всему пути до вершины. Смена предшественника может
// изменить их даже при той же конечной точке.
struct PathContext {
    int levelDelta{}; // суммарное смещение по этажам через знакомые лестницы
    uint8_t fork{}; // чем свежее воспоминание о развилке на пути, тем выше балл
    bool turnsBack{}; // первый шаг ведёт в клетку, откуда агент только что пришёл
};

// Агенты планируют по очереди и используют одни и те же рабочие массивы.
// Извлекаем путь до следующего поиска, пока тот не перезаписал предшественников.
struct SearchWorkspace {
    DynamicArray<PathContext> context;
    BfsWorkspace bfs;
    DijkstraWorkspace<int> dijkstra;
    bool profile{};
    AgentTrace trace;

    SearchTrace* beginSearch(AgentId id, int tick, Counters&, SearchKind kind = SearchKind::Dijkstra);

    template <class Search>
    auto measure(Counters& stats, Search run) {
        if (!profile) return run();
        const auto start = std::clock();
        auto result = run();
        stats.searchMs += 1000. * (std::clock() - start) / CLOCKS_PER_SEC;
        return result;
    }
};
[[nodiscard]] Status continueFlight(Agent&, const KnownGraph&);

// Выбирает дальнейшее действие. Успех без следующей вершины допустим, когда агент
// решил осмотреться или подождать. Возможность самого шага проверяется позже.
[[nodiscard]] Status planRoute(Agent&, bool alarm, int tick, Counters&, SearchWorkspace&,
                               Strategy strategy = Config::defaultStrategy);
