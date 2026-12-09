#include "movement.hpp"

namespace evac {
void Movement::advance(Agent& a) {
    if (!a.moving())
        return;
    auto& target = world.cells[a.to->Index()];
    const auto& source = building.cell(building.point(a.at));
    const auto& dest = building.cell(building.point(*a.to));
    if (impassable(target)) {
        if (source.tile == Tile::Stair && dest.tile == Tile::Flight)
            world.cells[dest.passage.Index()].flow -= dest.rise == 1 ? 1 : -1;
        target.occupant.reset();
        a.knowledge.nodes[a.to->Index()].forbidden = true;
        a.forgetRoute();
        a.to.reset();
        a.remaining = 0;
        a.state = State::Waiting;
        return;
    }
    if (--a.remaining > 0)
        return;
    if (source.tile == Tile::Flight && dest.tile == Tile::Stair) {
        auto& flow = world.cells[source.passage.Index()].flow;
        flow += flow > 0 ? -1 : 1;
    }
    world.cells[a.at.Index()].occupant.reset();
    a.distance += building.cost(building.point(a.at), building.point(*a.to));
    a.previous = a.at;
    a.at = *a.to;
    a.to.reset();
    a.knowledge.nodes[a.at.Index()].visited = clock;
    if (a.state == State::Stumble)
        a.ready = clock + 4;
    a.state = State::Idle;
    if (!world.alarm && building.tile(a.at) != Tile::Flight)
        a.ready = clock + int(ballot(config.seed, clock, int(a.id)) % 14);
}
void Movement::start(Agent& a, VertexId target, bool push) {
    Point p = building.point(a.at), q = building.point(target);
    int length = building.cost(p, q);
    a.to = target;
    a.duration = (length * 100 + a.traits.speed - 1) / a.traits.speed; // 10 тактов/с
    a.remaining = a.duration;
    a.wait = 0;
    for (int i = 0; i < 4; ++i)
        if (dx[i] == q.x - p.x && dy[i] == q.y - p.y)
            a.heading = i;
    world.cells[target.Index()].occupant = a.id;
    if (push) {
        a.forgetRoute();
        a.state = State::Stumble;
        a.reason = Reason::Push;
    } else {
        ++a.cursor;
        a.state = a.reason == Reason::ExitRoute ? State::Following : State::Exploring;
    }
}
Status Movement::resolve(DynamicArray<Intent>& intents) {
    // Намерения уже собраны. Захваты только добавляются, исходная клетка остаётся занятой.
    for (int i = 0; i < intents.GetSize(); ++i) {
        const auto intent = intents[i];
        if (int(intent.agent) < 0 || int(intent.agent) >= people.GetSize() ||
            !intent.target.Fits(building.graph.VertexCount()))
            return std::unexpected("Повреждено намерение перемещения.");
        bool adjacent = false;
        auto scan =
            building.graph.ForEachOutgoing(people[int(intent.agent)].at, [&](VertexId n, EdgeId) -> Status {
                adjacent |= n == intent.target;
                return {};
            });
        if (!scan)
            return scan;
        if (!adjacent)
            return std::unexpected("Цель шага не смежна с источником.");
    }
    intents.Sort([](const Intent& a, const Intent& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.agent < b.agent;
    });
    for (int i = 0; i < intents.GetSize(); ++i) {
        auto intent = intents[i];
        auto& a = people[int(intent.agent)];
        if (a.moving())
            continue; // В этом такте его уже вытеснили.
        auto& next = world.cells[intent.target.Index()];
        const auto& from = building.cell(building.point(a.at));
        const auto& dest = building.cell(building.point(intent.target));
        bool yield = false;
        if (from.tile == Tile::Stair && dest.tile == Tile::Flight && !impassable(next)) {
            auto& passage = world.cells[dest.passage.Index()];
            int direction = dest.rise == 1 ? 1 : -1;
            // Встречная заявка закрывает вход новым попутчикам до выхода группы.
            if (direction * passage.flow < 0)
                passage.drainUntil = clock + 150;
            yield = passage.flow && (direction * passage.flow < 0 || clock < passage.drainUntil);
            if (!yield && !next.occupant) {
                passage.flow += direction;
                passage.drainUntil = 0;
            }
        }
        if (dest.tile == Tile::Stair && from.tile != Tile::Flight) {
            const auto& passage = world.cells[dest.passage.Index()];
            bool upper = building.point(intent.target).level() > building.point(dest.passage).level();
            yield = upper ? passage.flow > 0 : passage.flow < 0;
        }
        if (impassable(next)) {
            a.knowledge.nodes[intent.target.Index()].forbidden = true;
            a.forgetRoute();
        } else if (yield) {
            ++stats.conflicts;
            if (from.tile == Tile::Stair) {
                // Освобождаем встречный порог обычным шагом вбок. Выходящая
                // группа ждёт полного завершения этого шага.
                std::optional<VertexId> side;
                auto scan = building.graph.ForEachOutgoing(a.at, [&](VertexId v, EdgeId) -> Status {
                    const auto& c = world.cells[v.Index()];
                    if (!side && !stair(building.tile(v)) && !c.occupant && !impassable(c))
                        side = v;
                    return {};
                });
                if (!scan)
                    return scan;
                if (side) {
                    a.forgetRoute();
                    start(a, *side, false);
                    a.reason = Reason::Conflict;
                    continue;
                }
            }
            if (a.wait > 12 && a.wait % 25 == 0) {
                a.knowledge.nodes[intent.target.Index()].avoidUntil = clock + 15;
                a.forgetRoute();
            }
        } else if (!next.occupant) {
            start(a, intent.target, false);
            continue;
        } else {
            ++stats.conflicts;
            // После длительной очереди пробуем обход по памяти. Истекающая отметка
            // принадлежит только участнику столкновения и не изменяет карту.
            if (from.tile != Tile::Flight && dest.tile != Tile::Flight && dest.tile != Tile::Pad &&
                a.wait >= 24 && (clock + int(a.id)) % 37 == 0) {
                a.knowledge.nodes[intent.target.Index()].avoidUntil = clock + 12;
                a.forgetRoute();
            }
            auto& other = people[int(*next.occupant)];
            if (!stair(dest.tile) && !stair(from.tile) && a.traits.selfishness >= 75 && a.wait >= 3 &&
                !other.moving() && other.state != State::AtPad && other.ready <= clock &&
                (clock + int(a.id)) % 5 == 0) {
                ++stats.attempts;
                std::optional<VertexId> escape;
                auto found = building.graph.ForEachOutgoing(other.at, [&](VertexId n, EdgeId) -> Status {
                    const auto& c = world.cells[n.Index()];
                    if (!escape && !stair(building.tile(n)) && !c.occupant && !impassable(c) &&
                        building.point(n).floor == building.point(other.at).floor)
                        escape = n;
                    return {};
                });
                if (!found)
                    return found;
                if (escape) {
                    start(other, *escape, true);
                    ++stats.pushes;
                }
            }
        }
        a.reason = Reason::Conflict;
        a.state = State::Waiting;
        ++a.wait;
    }
    return {};
}
} // namespace evac
