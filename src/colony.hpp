#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace antprint {

inline constexpr int kMinResolution = 8;
inline constexpr int kDefaultResolution = 36;
inline constexpr int kMaxResolution = 128;
inline constexpr int kWorkerCount = 60;
inline constexpr int kMaxCargoSide = 4;
inline constexpr int kMaxCargo = kMaxCargoSide * kMaxCargoSide;

struct Point {
    float x{};
    float y{};
};

struct Pixel {
    std::uint8_t r{}, g{}, b{}, a{};
    [[nodiscard]] bool visible() const noexcept { return a >= 32; }
};

struct Mosaic {
    int width{}, height{};
    std::vector<Pixel> pixels;
    [[nodiscard]] bool valid() const noexcept;
};

enum class TileState { Transparent, Waiting, Carried, Placed };

struct Tile {
    Pixel color;
    TileState state{};
    float placedAt{};
};

enum class WorkerState { Idle, Delivering, Returning };

struct Worker {
    Point position, facing, home;
    Point from, control, to;
    float elapsed{}, duration{}, speed{}, phase{}, delay{};
    std::array<int, kMaxCargo> cargo{};
    int cargoCount{};
    WorkerState state{};
};

class Colony {
public:
    bool set_mosaic(Mosaic mosaic);
    void restart();
    void tick(float seconds);
    bool erase_at(Point position, float radius);
    bool erase_stroke(Point from, Point to, float radius);

    [[nodiscard]] int width() const noexcept { return mosaic_.width; }
    [[nodiscard]] int height() const noexcept { return mosaic_.height; }
    [[nodiscard]] int total() const noexcept { return total_; }
    [[nodiscard]] int placed() const noexcept { return placed_; }
    [[nodiscard]] bool finished() const noexcept { return total_ != 0 && placed_ == total_; }
    [[nodiscard]] bool repairing() const noexcept { return repaired_ && !finished(); }
    [[nodiscard]] float elapsed() const noexcept { return elapsed_; }
    [[nodiscard]] float last_placement() const noexcept { return lastPlacement_; }
    [[nodiscard]] float unit() const noexcept { return unit_; }
    [[nodiscard]] const Mosaic& mosaic() const noexcept { return mosaic_; }
    [[nodiscard]] const std::vector<Tile>& tiles() const noexcept { return tiles_; }
    [[nodiscard]] const std::array<Worker, kWorkerCount>& workers() const noexcept { return workers_; }
    [[nodiscard]] const std::array<Point, 2>& depots() const noexcept { return depots_; }

private:
    float random_unit() noexcept;
    void queue_tile(int index, bool priority);
    bool pick_cargo(Worker& worker, Point& destination);
    void start_trip(Worker& worker, Point destination, WorkerState state);

    Mosaic mosaic_;
    std::vector<Tile> tiles_;
    std::deque<int> pending_;
    std::vector<std::uint8_t> queuedBlocks_;
    std::array<Worker, kWorkerCount> workers_{};
    std::array<Point, 2> depots_{};
    std::uint32_t random_{0xA471C5E3u};
    int total_{}, placed_{};
    int cargoSide_{1}, blocksAcross_{};
    float elapsed_{}, lastPlacement_{}, unit_{1};
    bool repaired_{};
};

Mosaic demo_mosaic();

} // namespace antprint
