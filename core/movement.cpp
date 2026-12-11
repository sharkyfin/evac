#include "movement.hpp"

namespace evac {
namespace {
int stairDirection(const Cell& firstStep) {
    return firstStep.rise == 1 ? 1 : -1;
}

void waitForPassage(Agent& agent) {
    agent.navigation.reason = Reason::Conflict;
    agent.state = State::Waiting;
    ++agent.motion.blockedTicks;
    ++agent.metrics.conflicts;
}

Status avoidTemporarily(Agent& agent, VertexId cell, int tick, int until) {
    if (auto result = agent.knowledge.avoid(cell, until); !result) return result;
    agent.navigation.invalidate(tick);
    return {};
}
} // namespace

Status Movement::advanceTransit(Agent& agent) {
    if (!agent.moving()) return {};
    auto& transit = *agent.motion.transit;
    if (impassable(world.cells[transit.target.Index()])) return cancelTransit(agent, transit.target);
    if (--transit.remaining > 0) return {};
    return completeTransit(agent, transit.target);
}

Status Movement::cancelTransit(Agent& agent, VertexId target) {
    const auto& destination = building.cell(building.point(target));
    if (building.tile(agent.motion.at) == Tile::Stair && destination.tile == Tile::Flight)
        world.passages[int(destination.passage)].flow -= stairDirection(destination);
    world.cells[target.Index()].occupant.reset();
    if (auto result = agent.knowledge.block(target, clock); !result) return result;
    agent.navigation.invalidate(clock);
    agent.motion.transit.reset();
    agent.state = State::Waiting;
    return {};
}

Status Movement::completeTransit(Agent& agent, VertexId target) {
    auto& motion = agent.motion;
    const Point from = building.point(motion.at), to = building.point(target);
    const auto& source = building.cell(from);
    if (source.tile == Tile::Flight && building.cell(to).tile == Tile::Stair) {
        auto& flow = world.passages[int(source.passage)].flow;
        flow += flow > 0 ? -1 : 1;
        if (motion.stairEntry.Fits(building.graph().VertexCount()) && motion.stairEntry != target)
            agent.knowledge.level.crossed(motion.stairDirection);
        motion.stairEntry = VertexId(-1);
        motion.stairDirection = 0;
    }
    world.cells[motion.at.Index()].occupant.reset();
    agent.metrics.distance += building.cost(from, to);
    motion.previous = motion.at;
    motion.at = target;
    if (telemetry) ++telemetry[target.Index()].visits;
    motion.transit.reset();
    return recordArrival(agent, source.tile, building.cell(to).tile);
}

Status Movement::recordArrival(Agent& agent, Tile source, Tile destination) {
    auto& motion = agent.motion;
    const auto target = motion.at;
    auto& wayfinding = agent.navigation;
    const unsigned slot = wayfinding.steps % 4;
    const bool shortCycle = (wayfinding.steps >= 2 && wayfinding.recent[(wayfinding.steps - 2) % 4] == target) ||
                            (wayfinding.steps >= 4 && wayfinding.recent[slot] == target);
    if (shortCycle) {
        ++agent.metrics.cycles;
        agent.knowledge.reviewed(target, clock);
    }
    if (world.alarm && agent.metrics.goalReached < 0 && wayfinding.target() == target &&
        agent.state == State::Following) agent.metrics.goalReached = clock;
    wayfinding.recent[slot] = target;
    ++wayfinding.steps;
    wayfinding.glance = source == Tile::Door || (source == Tile::Flight && destination == Tile::Stair);
    wayfinding.scans = 0;
    const bool revisiting = agent.knowledge.visitedAt(target) != Memory::never;
    agent.metrics.revisits += revisiting;
    if (!revisiting || wayfinding.routeReason() == Reason::ExitRoute)
        agent.knowledge.lastProgress = clock;
    if (auto result = agent.knowledge.visit(target, clock); !result) return result;
    if (!world.alarm && destination != Tile::Flight)
        motion.readyAt = clock + int(deterministicRoll(config.seed, clock, int(agent.id)) % 14);
    else if (agent.state == State::Stumble) {
        motion.readyAt = clock + 4;
        // После вытеснения даём встречному человеку освободить проход.
        if (auto held = agent.knowledge.avoid(motion.previous, clock + 30); !held) return held;
    } else if (wayfinding.reason == Reason::Conflict && !stair(source)) {
        // Уступив дорогу, оставляем только что освобождённую клетку встречному.
        if (auto held = agent.knowledge.avoid(motion.previous, clock + 15); !held) return held;
    }
    agent.state = State::Idle;
    return {};
}

void Movement::startTransit(Agent& agent, VertexId target, bool pushed) {
    const Point from = building.point(agent.motion.at), to = building.point(target);
    const int speed = agent.traits.speed;
    const int duration = (building.cost(from, to) * 100 + speed - 1) / speed; // 10 тактов/с
    agent.motion.transit = Transit{target, duration, duration};
    agent.motion.blockedTicks = 0;
    const int heading = directionTo(from, to);
    if (heading >= 0) agent.motion.heading = heading;
    agent.motion.gaze = agent.motion.heading * 2;
    if (building.tile(agent.motion.at) == Tile::Stair && building.tile(target) == Tile::Flight) {
        agent.motion.stairEntry = agent.motion.at;
        agent.motion.stairDirection = stairDirection(building.cell(to));
    }
    world.cells[target.Index()].occupant = agent.id;

    auto& route = agent.navigation;
    if (pushed) {
        route.clear();
        route.reason = Reason::Push;
        agent.state = State::Stumble;
    } else {
        route.advance();
        agent.state = route.reason == Reason::Explore || route.reason == Reason::LocalStep
            ? State::Exploring : State::Following;
    }
}

Status Movement::validateIntent(const Intent& intent) const {
    const int index = int(intent.agent);
    if (index < 0 || index >= people.GetSize() || !intent.target.Fits(building.graph().VertexCount()))
        return Fail(ErrorCode::InvalidState, "Повреждено намерение перемещения.");

    bool adjacent = false;
    auto scan = building.graph().ForEachOutgoing(people[index].motion.at, [&](VertexId neighbor, EdgeId) -> Status {
        adjacent |= neighbor == intent.target;
        return {};
    });
    if (!scan) return scan;
    if (!adjacent) return Fail(ErrorCode::InvalidState, "Цель шага не смежна с источником.");
    return {};
}

bool Movement::reserveStairEntry(VertexId from, VertexId target) {
    const Tile source = building.tile(from);
    const Point point = building.point(target);
    const auto& destination = building.cell(point);
    if (destination.tile == Tile::Stair && source != Tile::Flight) {
        const int flow = world.passages[int(destination.passage)].flow;
        const bool upperLanding = point.floor > building.lowerFloor(destination.passage);
        return upperLanding ? flow <= 0 : flow >= 0;
    }
    if (source != Tile::Stair || destination.tile != Tile::Flight) return true;

    auto& passage = world.passages[int(destination.passage)];
    const int direction = stairDirection(destination);
    // Встречная заявка закрывает вход новым попутчикам до выхода группы.
    const bool oppositeFlow = direction * passage.flow < 0;
    if (oppositeFlow) passage.drainUntil = clock + 150;
    if (passage.flow && (oppositeFlow || clock < passage.drainUntil)) return false;
    if (!world.cells[target.Index()].occupant) {
        passage.flow += direction;
        passage.drainUntil = 0;
    }
    return true;
}

Result<std::optional<VertexId>> Movement::findSideStep(const Agent& agent) const {
    const auto from = agent.motion.at;
    std::optional<VertexId> side;
    auto scan = building.graph().ForEachOutgoing(from, [&](VertexId neighbor, EdgeId) -> Status {
        const auto& cell = world.cells[neighbor.Index()];
        if (cell.occupant || impassable(cell) || stair(building.tile(neighbor))) return {};
        if (building.point(neighbor).floor != building.point(from).floor) return {};
        if (agent.knowledge.recall(neighbor).avoidUntil > clock) return {};
        if (!side || *side == agent.motion.previous) side = neighbor;
        return {};
    });
    if (!scan) return std::unexpected(scan.error());
    return side;
}

Status Movement::yieldOnStairs(Agent& agent, VertexId target) {
    ++stats.conflicts;
    if (telemetry) ++telemetry[target.Index()].conflicts;
    if (building.tile(agent.motion.at) == Tile::Stair) {
        auto side = findSideStep(agent);
        if (!side) return std::unexpected(side.error());
        if (*side) {
            agent.navigation.clear();
            startTransit(agent, **side);
            agent.navigation.reason = Reason::Conflict;
            return {};
        }
    }
    const int blocked = agent.motion.blockedTicks;
    if (blocked > 12 && blocked % 25 == 0)
        if (auto result = avoidTemporarily(agent, target, clock, clock + 15); !result) return result;
    waitForPassage(agent);
    return {};
}

bool Movement::needsSideStep(const Agent& agent, const Agent& occupant) const {
    if (!occupant.navigation.next()) return true;
    // Идём по очереди до свободной клетки или замыкания цепочки на самом агенте.
    // Ограничение нужно, если впереди замкнулся чужой цикл.
    const Agent* ahead = &occupant;
    for (int i = 0; i < people.GetSize(); ++i) {
        const auto next = ahead->navigation.next();
        if (!next || ahead->moving()) return false;
        if (*next == agent.motion.at) return true;
        const auto owner = world.cells[next->Index()].occupant;
        if (!owner) return false;
        ahead = &people[int(*owner)];
    }
    return false;
}

Status Movement::handleOccupiedCell(Agent& agent, VertexId target, Agent& occupant) {
    const Tile from = building.tile(agent.motion.at), to = building.tile(target);
    const bool faceToFace = !occupant.moving() && occupant.navigation.next() == agent.motion.at;
    // После закрытия выхода с марша люди могут возвращаться навстречу очереди.
    // Сначала освобождаем площадку, затем по одному отступаем к ней.
    if (faceToFace && to == Tile::Flight && agent.motion.blockedTicks >= 6) {
        auto& passage = world.passages[int(building.cell(building.point(target)).passage)];
        passage.drainUntil = clock + 150;
        if (from == Tile::Stair) return yieldOnStairs(agent, target);
        if (from == Tile::Flight && target != agent.motion.previous)
            if (auto step = avoidTemporarily(agent, target, clock, clock + 15); !step) return step;
    }
    ++stats.conflicts;
    if (telemetry) ++telemetry[target.Index()].conflicts;
    const int turn = clock + int(agent.id);
    const int blocked = agent.motion.blockedTicks;
    const bool canYield = !stair(from) && !stair(to) && !occupant.moving();
    if (canYield && to != Tile::Pad && blocked >= 12 && turn % 7 == 0 &&
        occupant.motion.blockedTicks >= 6 && needsSideStep(agent, occupant)) {
        auto side = findSideStep(agent);
        if (!side) return std::unexpected(side.error());
        if (*side) {
            agent.navigation.invalidate(clock);
            startTransit(agent, **side);
            agent.navigation.reason = Reason::Conflict;
            ++agent.metrics.conflicts;
            return {};
        }
    }

    const bool mayPush = canYield && agent.traits.selfishness >= 75 && blocked >= 3 &&
                         occupant.state != State::AtPad && occupant.motion.readyAt <= clock;
    if (mayPush && turn % 5 == 0) {
        ++stats.attempts;
        auto escape = findSideStep(occupant);
        if (!escape) return std::unexpected(escape.error());
        if (*escape) {
            startTransit(occupant, **escape, true);
            ++stats.pushes;
        }
    }
    waitForPassage(agent);
    return {};
}

Status Movement::resolveIntent(const Intent& intent) {
    auto& agent = people[int(intent.agent)];
    if (agent.moving()) return {}; // В этом такте его уже вытеснили.

    const auto& cell = world.cells[intent.target.Index()];
    if (impassable(cell)) {
        if (auto result = agent.knowledge.block(intent.target, clock); !result) return result;
        agent.navigation.invalidate(clock);
        waitForPassage(agent);
        return {};
    }
    if (!reserveStairEntry(agent.motion.at, intent.target)) return yieldOnStairs(agent, intent.target);
    if (cell.occupant) return handleOccupiedCell(agent, intent.target, people[int(*cell.occupant)]);
    startTransit(agent, intent.target);
    return {};
}

Status Movement::resolveIntents(DynamicArray<Intent>& intents) {
    // Проверяем весь набор до первого изменения занятости.
    for (int i = 0; i < intents.GetSize(); ++i)
        if (auto result = validateIntent(intents[i]); !result) return result;
    intents.Sort([](const Intent& left, const Intent& right) {
        return left.priority != right.priority ? left.priority > right.priority : left.agent < right.agent;
    });
    for (int i = 0; i < intents.GetSize(); ++i)
        if (auto result = resolveIntent(intents[i]); !result) return result;
    return {};
}
} // namespace evac
