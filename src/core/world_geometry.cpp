constexpr Point::Point(int x, int y, FloorId f) : x(x), y(y), floor(f) {}

constexpr Point::Point(int x, int y, int f) : Point(x, y, FloorId(f)) {}

constexpr int Point::level() const { return static_cast<int>(floor); }

// Два встречных пролёта и общая поворотная площадка.
void Stairwell::forEachStep(int floor, auto visit) const {
    for (int d = 1; d <= run; ++d) {
        visit(at(-1, d, floor), 2 * d - 1);
        visit(at(1, d, floor), risers - (2 * d - 1));
    }
    for (int lane = -1; lane <= 1; ++lane) visit(at(lane, run + 1, floor), risers / 2);
}

constexpr bool stair(Tile t) {
    return t == Tile::Stair || t == Tile::Flight;
}

constexpr bool solid(Tile t) {
    return t == Tile::Void || t == Tile::Helipad || (t >= Tile::LabBench && t <= Tile::Counter) ||
           (t >= Tile::Wall && t <= Tile::Plant) || (t >= Tile::Sofa && t <= Tile::Shaft);
}
