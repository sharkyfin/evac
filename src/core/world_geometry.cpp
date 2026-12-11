constexpr Point::Point(int x, int y, FloorId f) : x(x), y(y), floor(f) {}

constexpr Point::Point(int x, int y, int f) : Point(x, y, FloorId(f)) {}

constexpr int Point::level() const { return static_cast<int>(floor); }

constexpr bool stair(Tile t) {
    return t == Tile::Stair || t == Tile::Flight;
}

constexpr bool solid(Tile t) {
    return t == Tile::Void || t == Tile::Helipad || (t >= Tile::LabBench && t <= Tile::Counter) ||
           (t >= Tile::Wall && t <= Tile::Plant) || (t >= Tile::Sofa && t <= Tile::Shaft);
}
