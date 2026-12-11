#include "core/navigation.hpp"
#include <algorithm>
#include <bit>
#include <cstdlib>

Penalties perceivedPenalty(const Memory& m, int tick, int waiting) {
    if (m.observed == Memory::never) return {};
    const int age = tick - m.observed;
    const bool stale = age >= 300;
    return {m.smoke * (stale ? 5 : 24),
            m.occupied && age <= 20 ? 8 + std::min(waiting, 30) : 0,
            stale ? (m.forbidden ? 90 : 2) : 0};
}

constexpr int minCommit = 16, queueReview = 36, noMotion = 100;
constexpr int localBudget = 256, floorBudget = 1024, goalBudget = 4096, planBudget = 65536;
constexpr int changeGoalCost = 25, reverseSearchCost = 50;
constexpr int label = 16, up = 17, down = 18, doorway = 19;
constexpr int streetPrior = 1;

static Reason reasonFor(Goal goal) {
    switch (goal) {
    case Goal::Exit: return Reason::ExitRoute;
    case Goal::Approach: return Reason::ApproachExit;
    case Goal::Return: return Reason::Return;
    case Goal::Stair: return Reason::Stairs;
    case Goal::Door: return Reason::Door;
    case Goal::Sign: return Reason::Landmark;
    case Goal::Scan: return Reason::Scan;
    case Goal::Wait: return Reason::Wait;
    default: return Reason::Explore;
    }
}

static bool exploratory(Goal goal) {
    return goal == Goal::Explore || goal == Goal::Backtrack || goal == Goal::Approach;
}
static bool remember(Goal goal) {
    return exploratory(goal) || goal == Goal::Sign || goal == Goal::Stair || goal == Goal::Door || goal == Goal::Scan;
}
static bool eligibleExit(const Memory& m, int tick, int padRetry) {
    return m.exit && (!m.pad || tick >= padRetry);
}

struct Ranking {
    Candidate best[4];
    int count{};

    void offer(Candidate candidate) {
        // A confirmed exit wins lexicographically. Equal utility keeps stable settlement order.
        int pos = 0;
        while (pos < count && best[pos].kind == Goal::Exit) ++pos;
        if (candidate.kind == Goal::Exit) pos = 0;
        else while (pos < count && best[pos].value.score() >= candidate.value.score()) ++pos;
        if (pos == 4) return;
        if (count < 4) ++count;
        for (int i = count - 1; i > pos; --i) best[i] = best[i-1];
        best[pos] = candidate;
    }
};

// All scores are in tenths of a second. Only the relative level along confirmed stairs is propagated.
static int floorValue(const LevelBelief& belief, int delta, int direction) {
    if (!belief.level) return direction ? 100 : -30 * std::abs(delta);
    const int gap = belief.street.value_or(streetPrior) - *belief.level;
    const int change = std::abs(gap) - std::abs(gap - delta - direction);
    return std::clamp(change, -2, 2) * (belief.street ? 380 : 310);
}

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
        const auto cost = (int64_t(base) * 100 + speed - 1) / speed + penalty(to).sum();
        return cost < 0 || cost > INT_MAX ? -1 : int(cost);
    }
    PathContext extend(VertexId v, const Memory& m, VertexId parent, PathContext path) const {
        if (parent == here) path.turnsBack = v == a.motion.previous;
        const auto step = penalty(v);
        path.cost.risk += step.risk;
        path.cost.queue += step.queue;
        path.cost.stale += step.stale;
        if (m.place == Place::Flight) path.levelDelta += k.recall(parent).stairDirection();
        if (m.place == Place::Junction || m.place == Place::Door || m.place == Place::Hall)
            path.fork = std::max(path.fork, mind.forkBonus(v));
        return path;
    }

    void offer(Goal kind, Sector key, const Memory& m, const PathContext& path,
               int cost, int evidence, int gain = 0, int level = 0) {
        const auto* branch = remember(kind) ? mind.branches.find(key) : nullptr;
        if (branch && !branch->available(tick, k.localRevision(key.at))) {
            const bool improved = kind == Goal::Scan && branch->state == BranchState::Exhausted &&
                (k.sight > branch->sight || (branch->dark && !k.dark));
            if (!improved) return;
        }
        const int attempts = branch ? branch->attempts : 0;
        const bool same = mind.intent.kind == kind && mind.intent.key == key;
        Utility value{evidence, gain, level, m.visited == Memory::never ? 16 : 0,
                      cost - path.cost.sum(), path.cost.risk, path.cost.queue, path.cost.stale,
                      std::min(5, attempts) * (kind == Goal::Stair ? 16 : 50),
                      !same && mind.intent.kind != Goal::None ? changeGoalCost : 0};
        if (path.turnsBack && exploratory(kind)) value.change += reverseSearchCost;
        if (branch && branch->gained && attempts) value.gain += std::min(20, branch->gained / attempts);
        const Candidate candidate{kind, key, value, m.observed == Memory::never ? -1 : tick - m.observed};
        ranking.offer(candidate);
    }

    void boundary(VertexId v, const Memory& m, const PathContext& path, int cost) {
        const int mask = int(m.unseenDirections());
        if (!mask || m.place == Place::Flight) return;
        const bool passage = m.circulation();
        const int semantic = m.place == Place::Junction ? 195 : passage ? 130 : m.place == Place::Door ? 30 : 0;
        int gain = 12 * std::popcount(unsigned(mask));
        if (passage && (mask & (1 << a.motion.heading))) gain += 25;
        if (passage && v != here && m.visited == Memory::never) gain += 40;
        const int level = floorValue(k.level, path.levelDelta, 0);
        Goal kind = v == here ? Goal::Scan : Goal::Explore;
        if (v != here && path.fork && (mind.loop || mind.widening || tick - k.lastFact > 100)) {
            kind = Goal::Backtrack;
            gain += path.fork;
        }
        if (v != here && graph.passable(k.lastExit) && k.level.relative + path.levelDelta == k.lastExitLevel &&
            eligibleExit(k.recall(k.lastExit), tick, a.motion.padRetryAfter)) {
            kind = Goal::Approach;
            gain += std::max(0, 150 - std::min(150, graph.distanceSquared(v, k.lastExit)));
        }
        offer(kind, {v, mask}, m, path, cost, semantic, gain, level);
    }

    void consider(VertexId v, const Memory& m, const PathContext& path, int cost) {
        if (eligibleExit(m, tick, a.motion.padRetryAfter) && v != here) {
            offer(Goal::Exit, {v}, m, path, cost, 1000);
            done = true;
            return;
        }
        if (k.knowsPlan()) return;
        if (v == k.returnTo && v != here) offer(Goal::Return, {v}, m, path, cost, 900);
        if (origin.place == Place::Door && m.circulation() && v != here && cost <= 12 &&
            k.recall(a.motion.previous).place == Place::Room)
            offer(Goal::Door, {v, doorway}, m, path, cost, 350);
        if (m.stairDirection()) {
            const int direction = m.stairDirection();
            const int level = floorValue(k.level, path.levelDelta, direction);
            offer(Goal::Stair, {v, direction > 0 ? up : down}, m, path, cost, 285, 0, level);
        }
        if (!k.unreadSigns.IsEmpty() && k.canApproachLandmark(v, tick))
            offer(v == here ? Goal::Scan : Goal::Sign, {v, label}, m, path, cost, 435);
        if (v != here && (origin.place == Place::Room || origin.place == Place::Unknown) && m.place == Place::Door)
            offer(Goal::Door, {v, doorway}, m, path, cost, path.turnsBack ? 0 : 255);
        if (v != here && origin.smoke >= 2 && m.smoke < origin.smoke && m.freshness(tick) == Observation::Current)
            offer(Goal::Retreat, {v}, m, path, cost, 475);
        boundary(v, m, path, cost);
    }

    bool hasDestination() const { return k.exits || graph.passable(k.returnTo); }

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
    auto* trace = workspace.traceFor(d.a.id);
    if (trace) trace->begin(d.tick);
    ++stats.dijkstra;
    const int limit = d.budget();
    auto weight = [&](VertexId, VertexId to, EdgeId, int base) { return d.weight(to, base); };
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

static std::optional<Cause> reconsider(const Agent& a, const KnownGraph& graph, int tick) {
    const auto& c = a.cognition;
    const auto& k = a.knowledge;
    const auto& route = a.navigation;
    const auto& goal = c.intent;
    const int age = tick - c.lastSearch;
    if (k.news == Cue::Exit || (goal.kind == Goal::Approach && k.mapChanged)) return Cause::Evidence;
    if (graph.blocked(route)) return Cause::Obstruction;
    // A repeated segment on the way to a fresh target is productive backtracking.
    if (c.loop && !route.next() && goal.kind != Goal::Wait) return Cause::Loop;
    if (goal.kind == Goal::Wait && tick < route.nextGoalSearch && !k.mapChanged && !k.smokeChanged) return {};
    if (route.reason == Reason::Push) return Cause::Push;
    if (!route.next()) return c.lastSearch < 0 ? Cause::Start : Cause::Arrival;
    if (k.smokeChanged && (age >= minCommit || k.recall(*route.next()).smoke >= 2 || k.recall(a.motion.at).smoke >= 2))
        return Cause::Risk;
    if (tick - goal.progress > noMotion && age >= queueReview) return Cause::Timeout;
    if (age >= queueReview &&
        (a.motion.blockedTicks >= 20 || (k.crowdChanged && k.recall(*route.next()).occupied && a.motion.blockedTicks >= 12))) return Cause::Queue;
    if (k.exits && k.mapChanged && age >= minCommit && (!k.knowsPlan() || k.reopened)) return Cause::Shortcut;
    if (goal.kind == Goal::Exit || goal.kind == Goal::Return) return {};
    if (k.news == Cue::Stair && (goal.kind != Goal::Stair || age >= minCommit)) return Cause::Evidence;
    if (age >= minCommit && (k.news != Cue::None ||
        (exploratory(goal.kind) && !k.recall(goal.key.at).unseenDirections()))) return Cause::Evidence;
    if (goal.kind == Goal::Sign && !k.canApproachLandmark(goal.key.at, tick)) return Cause::Evidence;
    return {};
}

static Status selectGoal(Agent& a, const Candidate& choice, int tick, Cause why, int length) {
    auto& c = a.cognition;
    auto& intent = c.intent;
    const auto& k = a.knowledge;
    if (intent.kind != choice.kind || intent.key != choice.key) {
        if (auto s = c.finish(Outcome::Superseded, k, tick); !s) return s;
        if (remember(choice.kind)) {
            auto branch = c.branches.edit(choice.key);
            if (!branch) return std::unexpected(branch.error());
            auto& b = **branch;
            ++b.attempts;
            b.state = BranchState::Partial;
            b.revision = k.localRevision(choice.key.at);
        }
        intent = {choice.kind, choice.key, choice.value.score(), tick, tick, length, k.revision};
    }
    intent.score = choice.value.score();
    c.cause = why;
    c.lastSearch = tick;
    ++c.searches;
    c.loop = false;
    return {};
}

static void recordDecision(const Decision& d, const Path& path, AgentTrace& trace) {
    trace.choiceCount = d.ranking.count;
    std::copy_n(d.ranking.best, trace.choiceCount, trace.choices);
    trace.search.target = trace.choiceCount ? trace.choices[0].key.at : d.here;
    if (!d.k.knowsPlan() || !trace.choiceCount) return;

    // Employees skip the exploration context. Only the inspector needs a cost breakdown.
    auto& value = trace.choices[0].value;
    for (int i = 1; i < path.vertices.GetCount(); ++i) {
        const auto penalty = d.penalty(path.vertices[i]);
        value.travel -= penalty.sum();
        value.risk += penalty.risk;
        value.queue += penalty.queue;
        value.stale += penalty.stale;
    }
}

static Status followDecision(Agent& a, const Decision& d, Cause why, SearchWorkspace& workspace) {
    auto& c = a.cognition;
    auto& n = a.navigation;
    const auto& r = d.ranking;
    const auto chosen = r.count ? r.best[0] : Candidate{Goal::Wait, {d.here}, {}};
    auto path = workspace.dijkstra.Route(chosen.key.at);
    if (!path) return std::unexpected(path.error());
    if (workspace.traceFor(a.id)) recordDecision(d, *path, *workspace.observer);
    if (d.needsWiderSearch()) c.widening = std::min(c.widening + 1, 23);
    if (auto s = selectGoal(a, chosen, d.tick, why, path->edges.GetCount()); !s) return s;
    a.knowledge.acknowledge();
    n.invalidate(d.tick);
    n.reason = reasonFor(chosen.kind);
    if (chosen.kind == Goal::Wait) {
        n.nextGoalSearch = d.tick + 30;
        return {};
    }
    if (chosen.kind == Goal::Scan) return {};
    if (a.metrics.firstGoal < 0 && !exploratory(chosen.kind)) a.metrics.firstGoal = d.tick;
    if (chosen.kind == Goal::Stair && chosen.key.at == d.here) {
        auto result = d.graph.ForEachOutgoing(d.here, [&](VertexId v, EdgeId edge) -> Status {
            if (d.k.recall(v).place != Place::Flight || n.next()) return {};
            c.landing = d.here;
            return n.followStep(d.here, v, edge, Reason::Stairs);
        });
        if (!result || n.next()) return result;
        n.reason = Reason::Wait;
        return c.finish(Outcome::Blocked, d.k, d.tick);
    }
    return n.follow(Move(*path), n.reason);
}

static Status finishCrossing(Agent& a, int tick) {
    auto& c = a.cognition;
    const auto& k = a.knowledge;
    c.enteredStair = false;
    if (c.landing == a.motion.at) return c.finish(Outcome::Returned, k, tick);
    if (auto s = c.finish(Outcome::Reached, k, tick); !s) return s;
    // Both landings remain traversable, but neither is a new exploration goal.
    for (auto v : {c.landing, a.motion.at}) {
        auto slot = c.branches.edit({v, k.recall(v).stairDirection() > 0 ? up : down});
        if (!slot) return std::unexpected(slot.error());
        auto& branch = **slot;
        if (v == a.motion.at) ++branch.attempts;
        branch.state = BranchState::Exhausted;
        branch.revision = k.localRevision(v);
    }
    return {};
}

static Status updateProgress(Agent& a, int tick) {
    auto& c = a.cognition;
    auto& n = a.navigation;
    auto& k = a.knowledge;
    auto& goal = c.intent;
    if (k.lastFact > c.lastDiscovery) {
        c.lastDiscovery = k.lastFact;
        c.widening = 0;
    }
    if (auto s = c.arrive(k, a.motion.previous, a.motion.at, n.steps, tick, n.reason == Reason::Push); !s) return s;
    if (goal.kind == Goal::Stair && k.recall(a.motion.at).place == Place::Flight &&
        a.motion.stairEntry == goal.key.at) c.enteredStair = true;
    if (c.enteredStair && k.recall(a.motion.at).place != Place::Flight) return finishCrossing(a, tick);
    if (goal.kind == Goal::None) return {};
    const int remaining = n.path().vertices.GetCount() - n.cursor();
    if (n.target() == goal.key.at && remaining < goal.remaining) {
        goal.remaining = remaining;
        goal.progress = tick;
    }
    if (goal.kind == Goal::Door && goal.key.at == a.motion.at)
        return c.finish(Outcome::Exhausted, k, tick);
    if (goal.kind == Goal::Scan && !n.scans)
        return c.finish(Outcome::Exhausted, k, tick);
    if (goal.kind != Goal::Wait && goal.key.at == a.motion.at && goal.kind != Goal::Stair && goal.kind != Goal::Scan)
        return c.finish(Outcome::Reached, k, tick);
    return {};
}

Status planCognitive(Agent& a, int tick, Counters& stats, SearchWorkspace& workspace) {
    auto& k = a.knowledge;
    auto& c = a.cognition;
    auto& n = a.navigation;
    if (auto s = updateProgress(a, tick); !s) return s;
    const KnownGraph graph(k, tick);
    if (k.recall(a.motion.at).place == Place::Flight) {
        // After several steps of retreat 'previous' points back towards the obstruction.
        // An informed agent stuck in the reverse queue can now try the reopened passage.
        if (k.exits && n.routeReason() == Reason::Stairs && a.motion.blockedTicks >= 30 &&
            tick - c.lastSearch >= queueReview) {
            Decision recovery(a, tick);
            ++stats.replans;
            c.lastSearch = tick;
            if (auto s = searchCandidates(recovery, stats, workspace); !s) return s;
            if (recovery.done) return followDecision(a, recovery, Cause::Queue, workspace);
        }
        if (n.next() && graph.passable(*n.next()) &&
            (n.routeReason() == Reason::ExitRoute || *n.next() != a.motion.previous || a.motion.blockedTicks < 30)) {
            n.reason = n.routeReason();
            return {};
        }
        if (n.next()) n.invalidate(tick);
        else n.clear();
        return continueFlight(a, graph);
    }
    auto cause = reconsider(a, graph, tick);
    if (!cause) {
        n.reason = n.next() ? n.routeReason() : Reason::Wait;
        return {};
    }
    if (*cause == Cause::Loop || *cause == Cause::Timeout || *cause == Cause::Obstruction) {
        if (*cause == Cause::Loop) c.widening = std::min(c.widening + 1, 23);
        const auto outcome = *cause == Cause::Obstruction ? Outcome::Blocked : Outcome::Stale;
        if (auto s = c.finish(outcome, k, tick); !s) return s;
    }
    ++stats.replans;
    Decision decision(a, tick);
    if (auto s = searchCandidates(decision, stats, workspace); !s) return s;
    return followDecision(a, decision, *cause, workspace);
}
