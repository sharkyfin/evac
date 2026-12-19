#include "core/agent.hpp"

bool MotionState::canUseExit(const Memory& cell, int tick) const {
    return cell.exit && (!cell.pad || tick >= padRetryAfter);
}

bool NavigationState::recentlyVisited(VertexId v) const {
    for (unsigned i = 0; i < steps && i < 4; ++i)
        if (recent[i] == v) return true;
    return false;
}

const Path& NavigationState::path() const { return route; }

int NavigationState::cursor() const { return nextIndex; }

Reason NavigationState::routeReason() const { return plannedReason; }

VertexId NavigationState::target() const {
    return route.vertices.IsEmpty() ? VertexId(-1) : route.vertices[route.vertices.GetCount() - 1];
}

std::optional<VertexId> NavigationState::next() const {
    if (nextIndex < route.vertices.GetCount()) return route.vertices[nextIndex];
    return std::nullopt;
}

void NavigationState::advance() {
    if (nextIndex < route.vertices.GetCount()) ++nextIndex;
}

void NavigationState::clear() {
    route.vertices.Reset();
    route.edges.Reset();
    nextIndex = 0;
    plannedReason = Reason::Routine;
}

// После сброса разрешаем новый поиск уже на этом такте. Обычная очистка пути сохраняет сроки.
void NavigationState::invalidate(int tick) {
    replannedAt = nextGoalSearch = tick;
    clear();
}

Status NavigationState::follow(Path path, Reason why) {
    if (path.vertices.GetCount() - 1 != path.edges.GetCount())
        return Fail(ErrorCode::InvalidState, "Некорректная форма маршрута.");
    route = Move(path);
    nextIndex = 1;
    reason = plannedReason = why;
    return {};
}

bool Agent::moving() const { return motion.transit.has_value(); }

std::optional<VertexId> Agent::destination() const {
    if (motion.transit) return motion.transit->target;
    return std::nullopt;
}

Status NavigationState::followStep(VertexId from, VertexId to, EdgeId edge, Reason why) {
    // Сначала обеспечиваем место для обеих вершин. Если расширить массив рёбер не удастся,
    // старый путь всё ещё будет содержать согласованные списки вершин и рёбер.
    if (auto reserved = route.vertices.Reserve(2); !reserved) return reserved;
    if (auto sized = route.edges.Resize(1); !sized) return sized;
    if (auto sized = route.vertices.Resize(2); !sized) return sized;
    route.vertices[0] = from;
    route.vertices[1] = to;
    route.edges[0] = edge;
    nextIndex = 1;
    plannedReason = reason = why;
    return {};
}
