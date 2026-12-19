#include "core/decision.hpp"
#include <algorithm>
#include <bit>
#include <climits>
#include <cstdlib>

Penalties perceivedPenalty(const Memory& m, int tick, int waiting) {
    if (m.observed == Memory::never) return {};
    const int age = tick - m.observed;
    // В модели очередь меняется быстрее, чем рассеивается дым. Занятость учитываем
    // лишь две секунды, а старые сведения об опасности сохраняют часть веса.
    const bool stale = m.freshness(tick) == Observation::Stale;
    return {m.smoke * (stale ? 5 : 24),
            m.occupied && age <= 20 ? 8 + std::min(waiting, 30) : 0,
            stale ? (m.forbidden ? 90 : 2) : 0};
}

constexpr int minCommit = 16, queueReview = 36, noMotion = 100;
constexpr int localBudget = 256, floorBudget = 1024, goalBudget = 4096, planBudget = 65536;
constexpr int changeGoalCost = 25, reverseSearchCost = 50;

static Reason reasonFor(Goal goal) {
    switch (goal) {
    case Goal::Exit: return Reason::ExitRoute;
    case Goal::Return: return Reason::Return;
    case Goal::Stair: return Reason::Stairs;
    case Goal::Door: return Reason::Door;
    case Goal::Sign: return Reason::Landmark;
    case Goal::Scan: return Reason::Scan;
    case Goal::Wait: return Reason::Wait;
    default: return Reason::Explore;
    }
}

// Храним несколько лучших вариантов по ходу поиска. Для выбора цели не нужно
// собирать и сортировать все достижимые вершины здания.
struct Ranking {
    Candidate best[Cognition::choiceLimit];
    int count{};

    void offer(Candidate candidate) {
        // Достижимый выход важнее любой разведки. При равных баллах остальных целей
        // сохраняем порядок, в котором их нашёл алгоритм Дейкстры.
        int pos = 0;
        if (candidate.kind != Goal::Exit)
            while (pos < count && best[pos].value.score() >= candidate.value.score()) ++pos;
        if (pos == Cognition::choiceLimit) return;
        if (count < Cognition::choiceLimit) ++count;
        for (int i = count - 1; i > pos; --i) best[i] = best[i-1];
        best[pos] = candidate;
    }
};

// В бункере путь на улицу может вести вверх. Сравниваем, на сколько этажей приблизимся
// к улице за весь путь, включая лестницу, на которую только собираемся ступить.
static int floorValue(const LevelBelief& belief, int delta, int direction) {
    if (!belief.level) return direction ? 100 : -30 * std::abs(delta);
    const int gap = belief.street.value_or(LevelBelief::streetPrior) - *belief.level;
    const int change = std::abs(gap) - std::abs(gap - delta - direction);
    return std::clamp(change, -2, 2) * (belief.street ? 380 : 310);
}

// Один поиск глазами конкретного агента. Пока сравниваем варианты, его память
// и прежняя цель остаются неизменными.
struct Decision {
    const Agent& a;
    const Knowledge& k;
    const Cognition& mind;
    KnownGraph graph;
    int tick;
    VertexId here;
    Memory origin;
    Ranking ranking{};
    int settled{};
    bool done{};

    Decision(const Agent& agent, int now)
        : a(agent), k(a.knowledge), mind(a.cognition), graph(k, now), tick(now),
          here(a.motion.at), origin(k.recall(here)) {}

    Penalties penalty(VertexId to) const {
        return perceivedPenalty(k.observed(to), tick, a.navigation.next() == to ? a.motion.blockedTicks : 0);
    }
    int weight(VertexId to, int base) const {
        const int speed = std::max(1, a.traits.speed ? a.traits.speed : walkingSpeed.mean);
        // Длина ребра в дециметрах, скорость в см/с. Округляем вверх до целого такта,
        // как при реальном шаге, и только потом прибавляем штрафы.
        const auto cost = (int64_t(base) * 100 + speed - 1) / speed + penalty(to).sum();
        return cost < 0 || cost > INT_MAX ? -1 : int(cost);
    }
    PathContext extend(VertexId v, const Memory& m, VertexId parent, PathContext path) const {
        if (parent == here) path.turnsBack = v == a.motion.previous;
        if (m.place == Place::Flight) path.levelDelta += k.recall(parent).stairDirection();
        if (m.place == Place::Junction || m.place == Place::Door || m.place == Place::Hall)
            path.fork = std::max(path.fork, mind.forkBonus(v));
        return path;
    }

    void offer(Goal kind, Sector key, const Memory& m, const PathContext& path,
               int cost, int evidence, int gain = 0, int level = 0) {
        const auto* branch = key.direction ? mind.branches.find(key) : nullptr;
        if (branch && !branch->available(tick, k.localRevision(key.at))) {
            // Уже проверенный сектор иногда стоит открыть заново. Например, вернулся свет
            // или с указателя стало понятно, что эта лестница ведёт к улице.
            const bool betterSight = kind == Goal::Scan && (k.sight > branch->sight || (branch->dark && !k.dark));
            const bool usefulStair = kind == Goal::Stair && k.news == Cue::Stair &&
                k.level.source == LevelSource::Observed && m.stairDirection() == k.level.towardsStreet();
            if (branch->retry != Branch::exhausted || !(betterSight || usefulStair)) return;
        }
        const int attempts = branch ? branch->attempts : 0;
        const bool same = mind.intent.kind == kind && mind.intent.key == key;
        Utility value{evidence, gain, level, m.visited == Memory::never ? 16 : 0,
                      cost, 0, 0, 0,
                      std::min(5, attempts) * (kind == Goal::Stair ? 16 : 50),
                      !same && mind.intent.kind != Goal::None ? changeGoalCost : 0};
        if (path.turnsBack && kind == Goal::Explore) value.change += reverseSearchCost;
        if (branch && branch->gained && attempts) value.gain += std::min(20, branch->gained / attempts);
        const Candidate candidate{kind, key, value, m.observed == Memory::never ? -1 : tick - m.observed};
        ranking.offer(candidate);
    }

    // Идём до знакомой точки, из которой можно узнать что-то новое. Если уже стоим
    // в ней, достаточно повернуть голову. За пределы известного графа путь не строим.
    void boundary(VertexId v, const Memory& m, const PathContext& path, int cost) {
        if (!k.needsScan(v, tick)) return;
        const int mask = int(m.unseenDirections());
        const bool passage = m.circulation();
        constexpr int corridorValue = 130;
        int semantic = m.place == Place::Junction ? 195 : passage ? corridorValue : m.place == Place::Door ? 30 : 0;
        if (m.place == Place::Room && origin.circulation() && k.level.level && !k.level.towardsStreet() && !k.exits)
            semantic -= corridorValue;
        int gain = 12 * std::popcount(unsigned(mask));
        if (passage && (mask & (1 << a.motion.heading))) gain += 25;
        if (passage && v != here && m.visited == Memory::never) gain += 40;
        const int level = floorValue(k.level, path.levelDelta, 0);
        if (v != here && (mind.loop || mind.widening || tick - k.lastFact > 100))
            gain += path.fork;
        if (v != here && graph.passable(k.lastExit) && k.level.relative + path.levelDelta == k.lastExitLevel &&
            a.motion.canUseExit(k.recall(k.lastExit), tick))
            gain += std::max(0, 150 - graph.distanceSquared(v, k.lastExit));
        offer(v == here ? Goal::Scan : Goal::Explore, {v, mask}, m, path, cost, semantic, gain, level);
    }

    void consider(VertexId v, const Memory& m, const PathContext& path, int cost) {
        // К этому моменту стоимость пути до вершины окончательна. Первый доступный
        // выход уже самый дешёвый с учётом риска и очередей, поиск можно завершить.
        if (v != here && a.motion.canUseExit(m, tick)) {
            offer(Goal::Exit, {v}, m, path, cost, 1000);
            done = true;
            return;
        }
        if (k.knowsPlan()) return;
        if (v == k.returnTo && v != here)
            offer(Goal::Return, {v, Sector::arrival}, m, path, cost, 575, 0, floorValue(k.level, path.levelDelta, 0));
        if (origin.place == Place::Door && m.circulation() && v != here && cost <= 12 &&
            k.recall(a.motion.previous).place == Place::Room)
            offer(Goal::Door, {v, Sector::doorway}, m, path, cost, 350);
        if (const int direction = m.stairDirection()) {
            const int level = floorValue(k.level, path.levelDelta, direction);
            offer(Goal::Stair, Sector::stairs(v, direction), m, path, cost, 285, 0, level);
        }
        if (k.canApproachLandmark(v, tick))
            offer(v == here ? Goal::Scan : Goal::Sign, {v, Sector::sign}, m, path, cost, 435);
        if (v != here && (origin.place == Place::Room || origin.place == Place::Unknown) && m.place == Place::Door)
            offer(Goal::Door, {v, Sector::doorway}, m, path, cost, path.turnsBack ? 0 : 255);
        if (v != here && origin.smoke >= 2 && m.smoke < origin.smoke && m.freshness(tick) == Observation::Current)
            offer(Goal::Retreat, {v}, m, path, cost, 475);
        boundary(v, m, path, cost);
    }

    bool hasDestination() const { return k.exits || graph.passable(k.returnTo); }

    // Ограничиваем число обработанных вершин за один поиск. Если местной разведки
    // не хватило, следующая попытка сможет охватить большую часть здания.
    int budget() const {
        int base = k.firstStair >= 0 ? floorBudget : localBudget;
        if (hasDestination()) base = goalBudget;
        if (k.knowsPlan()) base = planBudget;
        return int(std::min<int64_t>(INT_MAX, int64_t(base) << std::min(mind.widening, 23)));
    }

    bool needsWiderSearch() const {
        if (done || settled < budget()) return false;
        return hasDestination() || !ranking.count || ranking.best[0].value.score() <= 0;
    }
};

static Status searchCandidates(Decision& d, Counters& stats, SearchWorkspace& workspace) {
    if (!d.k.knowsPlan())
        if (auto sized = workspace.context.Resize(d.graph.VertexCount()); !sized) return sized;
    auto* trace = workspace.beginSearch(d.a.id, d.tick, stats);
    const int limit = d.budget();
    auto weight = [&](VertexId, VertexId to, EdgeId, int base) { return d.weight(to, base); };
    // Один обход даёт и стоимость пути, и набор целей. Когда доходим до вершины,
    // путь к её предшественнику уже известен, так что достаточно учесть последний шаг.
    auto record = [&](VertexId v, int cost, Predecessor pred) -> Status {
        ++stats.settled;
        ++d.settled;
        if (trace) trace->visit(v);
        if (d.k.knowsPlan()) {
            if (d.k.familiarExit(v, d.tick >= d.a.motion.padRetryAfter)) d.consider(v, d.k.recall(v), {}, cost);
            return {};
        }
        const auto m = d.k.recall(v);
        auto& path = workspace.context[v.Index()];
        path = v == d.here ? PathContext{} : d.extend(v, m, pred.vertex, workspace.context[pred.vertex.Index()]);
        d.consider(v, m, path, cost);
        return {};
    };
    return workspace.measure(stats, [&] {
        return workspace.dijkstra.Search(d.graph, d.here, weight, [&](VertexId) {
            return d.done || d.settled >= limit;
        }, record);
    });
}

// Новый выход или перекрытый путь требуют решения сразу. Краткую остановку
// в очереди можно переждать, иначе агент менял бы путь при каждом заторе.
static std::optional<Cause> reconsider(const Agent& a, int tick) {
    const auto& c = a.cognition;
    const auto& k = a.knowledge;
    const KnownGraph graph(k, tick);
    const auto& route = a.navigation;
    const auto& goal = c.intent;
    const auto next = route.next();
    const int age = tick - c.lastSearch;
    if (k.news == Cue::Exit || (goal.kind == Goal::Explore && k.mapChanged && graph.passable(k.lastExit))) return Cause::Evidence;
    if (graph.blocked(route)) return Cause::Obstruction;
    if (route.reason == Reason::Push) return Cause::Push;
    if (!next) {
        if (c.loop && goal.kind != Goal::Wait) return Cause::Loop;
        if (k.news == Cue::None && !k.smokeChanged && (goal.kind == Goal::Scan ||
            (goal.kind == Goal::Wait && tick < route.nextGoalSearch && !k.mapChanged))) return {};
        return c.lastSearch < 0 ? Cause::Start : Cause::Arrival;
    }
    if (k.smokeChanged && (age >= minCommit || k.recall(*next).smoke >= 2 || k.recall(a.motion.at).smoke >= 2))
        return Cause::Risk;
    if (tick - goal.progress > noMotion && age >= queueReview) return Cause::Timeout;
    // Повторно проверяем ту же очередь при изменении обстановки или по таймеру без движения.
    if (age >= queueReview && a.motion.blockedTicks >= 20 &&
        (a.motion.blockedTicks <= age || k.crowdChanged)) return Cause::Queue;
    if (k.exits && k.mapChanged && age >= minCommit && (!k.knowsPlan() || k.reopened)) return Cause::Shortcut;
    if (goal.kind == Goal::Exit) return {};
    if (k.news == Cue::Stair && (goal.kind != Goal::Stair || age >= minCommit)) return Cause::Evidence;
    if (age >= minCommit && (k.news != Cue::None ||
        (goal.kind == Goal::Explore && !k.recall(goal.key.at).unseenDirections()))) return Cause::Evidence;
    if (goal.kind == Goal::Sign && !k.canApproachLandmark(goal.key.at, tick)) return Cause::Evidence;
    return {};
}

static Status recordAttempt(Agent& a, Sector key, int retry) {
    if (!key.direction) return {};
    auto slot = a.cognition.branches.edit(key);
    if (!slot) return std::unexpected(slot.error());
    auto& branch = **slot;
    ++branch.attempts;
    branch.retry = retry;
    branch.revision = a.knowledge.localRevision(key.at);
    return {};
}

static Status selectGoal(Agent& a, const Candidate& choice, int tick, Cause why) {
    auto& c = a.cognition;
    auto& intent = c.intent;
    const auto& k = a.knowledge;
    // Новый путь к прежней цели не считается ещё одной попыткой проверить этот сектор.
    if (intent.kind != choice.kind || intent.key != choice.key) {
        c.finish(Outcome::Superseded, k, tick);
        if (auto noted = recordAttempt(a, choice.key, 0); !noted) return noted;
        intent = {choice.kind, choice.key, 0, tick, tick, k.revision};
    }
    intent.score = choice.value.score();
    c.cause = why;
    c.lastSearch = tick;
    c.loop = false;
    return {};
}

// Инспектор показывает время ходьбы и штрафы отдельно. Вычитаем штрафы из полной
// стоимости пути при разборе, иначе они дважды уменьшат итоговый балл.
static Status recordDecision(const Decision& d, SearchWorkspace& workspace, const Path& chosen) {
    auto& trace = workspace.trace;
    if (trace.agent != int(d.a.id)) return {};
    trace.choiceCount = d.ranking.count;
    trace.search.target = trace.choiceCount ? d.ranking.best[0].key.at : d.here;
    for (int i = 0; i < trace.choiceCount; ++i) {
        auto& candidate = trace.choices[i];
        candidate = d.ranking.best[i];
        auto& value = candidate.value;
        auto alternative = i ? workspace.dijkstra.Route(candidate.key.at) : Result<Path>{};
        if (!alternative) return std::unexpected(alternative.error());
        const auto& path = i ? *alternative : chosen;
        for (int j = 1; j < path.vertices.GetCount(); ++j) {
            const auto penalty = d.penalty(path.vertices[j]);
            value.travel -= penalty.sum();
            value.risk += penalty.risk;
            value.queue += penalty.queue;
            value.stale += penalty.stale;
        }
    }
    return {};
}

static Status followDecision(Agent& a, const Decision& d, Cause why, SearchWorkspace& workspace) {
    auto& c = a.cognition;
    auto& n = a.navigation;
    const auto& r = d.ranking;
    const auto chosen = r.count ? r.best[0] : Candidate{Goal::Wait, {d.here}, {}};
    auto path = chosen.key.at == d.here ? Result<Path>{Path{}} : workspace.dijkstra.Route(chosen.key.at);
    if (!path) return std::unexpected(path.error());
    if (auto s = recordDecision(d, workspace, *path); !s) return s;
    if (d.needsWiderSearch()) c.widening = std::min(c.widening + 1, 23);
    if (auto s = selectGoal(a, chosen, d.tick, why); !s) return s;
    a.knowledge.acknowledge();
    n.invalidate(d.tick);
    n.reason = reasonFor(chosen.kind);
    if (chosen.kind == Goal::Wait) {
        n.nextGoalSearch = d.tick + 30;
        return {};
    }
    if (chosen.kind == Goal::Scan) return {};
    if (chosen.kind == Goal::Stair && chosen.key.at == d.here) {
        auto result = d.graph.ForEachOutgoing(d.here, [&](VertexId v, EdgeId edge) -> Status {
            if (d.k.recall(v).place != Place::Flight || n.next()) return {};
            return n.followStep(d.here, v, edge, Reason::Stairs);
        });
        if (!result || n.next()) return result;
        n.reason = Reason::Wait;
        c.finish(Outcome::Blocked, d.k, d.tick);
        return {};
    }
    return n.follow(Move(*path), n.reason);
}

static Status finishCrossing(Agent& a, int tick) {
    auto& c = a.cognition;
    const auto& k = a.knowledge;
    const auto landing = a.motion.at;
    const bool returned = c.intent.key.at == landing;
    c.finish(returned ? Outcome::Returned : Outcome::Reached, k, tick);
    // После успешного перехода помечаем обратное направление, чтобы агент
    // сразу же не выбрал ту же лестницу и не вернулся на исходный этаж.
    if (returned) return {};
    return recordAttempt(a, Sector::stairs(landing, k.recall(landing).stairDirection()), Branch::exhausted);
}

static Status updateProgress(Agent& a, int tick, bool onFlight) {
    auto& c = a.cognition;
    auto& n = a.navigation;
    auto& k = a.knowledge;
    auto& goal = c.intent;
    if (k.lastFact > c.lastSearch) c.widening = 0;
    const bool moved = n.steps != c.steps;
    if (auto s = c.arrive(k, a.motion.previous, a.motion.at, n.steps, tick, n.reason == Reason::Push); !s) return s;
    if (onFlight && goal.kind == Goal::Stair && a.motion.stairEntry == goal.key.at) c.enteredStair = true;
    if (c.enteredStair && !onFlight) return finishCrossing(a, tick);
    if (goal.kind == Goal::None) return {};
    if (moved && n.target() == goal.key.at) goal.progress = tick;
    if (goal.kind == Goal::Scan) {
        if (!n.scans) c.finish(Outcome::Exhausted, k, tick);
    } else if (goal.key.at == a.motion.at && goal.kind != Goal::Wait && goal.kind != Goal::Stair)
        c.finish(goal.kind == Goal::Door ? Outcome::Exhausted : Outcome::Reached, k, tick);
    return {};
}

static Status planOnStairs(Agent& a, int tick, Counters& stats, SearchWorkspace& workspace) {
    auto& c = a.cognition;
    auto& n = a.navigation;
    const bool stuck = a.motion.blockedTicks >= 30;
    // После отступления предыдущая клетка ведёт обратно к затору. Проверяем, открылся ли путь к выходу.
    if (stuck && a.knowledge.exits && n.routeReason() == Reason::Stairs && tick - c.lastSearch >= queueReview) {
        Decision recovery(a, tick);
        ++stats.replans;
        c.lastSearch = tick;
        if (auto s = searchCandidates(recovery, stats, workspace); !s) return s;
        if (recovery.done) return followDecision(a, recovery, Cause::Queue, workspace);
    }
    const KnownGraph graph(a.knowledge, tick);
    const auto next = n.next();
    if (next && graph.passable(*next) &&
        (!stuck || *next != a.motion.previous || n.routeReason() == Reason::ExitRoute)) {
        n.reason = n.routeReason();
        return {};
    }
    if (next) n.invalidate(tick);
    else n.clear();
    return continueFlight(a, graph);
}

Status planCognitive(Agent& a, int tick, Counters& stats, SearchWorkspace& workspace) {
    const auto& k = a.knowledge;
    auto& c = a.cognition;
    auto& n = a.navigation;
    const bool onFlight = k.recall(a.motion.at).place == Place::Flight;
    if (auto s = updateProgress(a, tick, onFlight); !s) return s;
    if (onFlight) return planOnStairs(a, tick, stats, workspace);

    const auto cause = reconsider(a, tick);
    if (!cause) {
        n.reason = n.next() ? n.routeReason() : reasonFor(c.intent.kind);
        return {};
    }
    if (*cause == Cause::Loop || *cause == Cause::Timeout || *cause == Cause::Obstruction) {
        if (*cause == Cause::Loop) c.widening = std::min(c.widening + 1, 23);
        const auto outcome = *cause == Cause::Obstruction ? Outcome::Blocked : Outcome::Stale;
        c.finish(outcome, k, tick);
    }
    ++stats.replans;
    Decision decision(a, tick);
    if (auto s = searchCandidates(decision, stats, workspace); !s) return s;
    return followDecision(a, decision, *cause, workspace);
}
