#include "self_test.hpp"
#include "colony.hpp"
#include "imaging.hpp"

#include <cmath>
#include <utility>

namespace antprint {
namespace {

bool consistent(const Colony& colony) {
    std::vector<int> deliveries(colony.tiles().size());
    for (const auto& worker : colony.workers()) {
        if (!std::isfinite(worker.position.x) || !std::isfinite(worker.position.y)) return false;
        if (worker.state == WorkerState::Delivering) {
            if (worker.cargoCount < 1 || worker.cargoCount > kMaxCargo) return false;
            for (int i = 0; i < worker.cargoCount; ++i) {
                const auto tile = worker.cargo[i];
                if (tile < 0 || tile >= static_cast<int>(deliveries.size())) return false;
                ++deliveries[tile];
            }
        } else if (worker.cargoCount != 0) {
            return false;
        }
    }

    int placed = 0;
    int total = 0;
    for (std::size_t i = 0; i < colony.tiles().size(); ++i) {
        const auto& tile = colony.tiles()[i];
        if ((tile.state != TileState::Transparent) != tile.color.visible()) return false;
        if (deliveries[i] != (tile.state == TileState::Carried ? 1 : 0)) return false;
        total += tile.state != TileState::Transparent;
        placed += tile.state == TileState::Placed;
    }
    return total == colony.total() && placed == colony.placed();
}

bool finish(Colony& colony, float step = 0.016f) {
    for (int i = 0; i < 3600 && !colony.finished(); ++i) {
        colony.tick(step);
        if (!consistent(colony)) return false;
    }
    return colony.finished();
}

} // namespace

int self_test(IWICImagingFactory* factory, std::span<wchar_t* const> images) {
    Colony colony;
    if (!colony.set_mosaic(demo_mosaic()) || colony.total() < 550 || !consistent(colony)) return 10;
    if (!finish(colony) || colony.repairing()) return 11;

    const Point center{18.0f, 19.0f};
    if (!colony.erase_at(center, 2.4f) || colony.finished() || !colony.repairing()) return 12;
    const int remaining = colony.placed();
    if (colony.erase_at(center, 2.4f) || remaining == colony.total() || colony.placed() != remaining) return 13;
    if (!finish(colony, 0.04f) || colony.repairing()) return 14;

    colony.restart();
    if (colony.placed() != 0 || colony.finished() || colony.repairing() || !consistent(colony)) return 15;
    if (colony.set_mosaic({0, 0, {}}) || colony.set_mosaic({1, 1, {{0, 0, 0, 0}}})) return 16;
    if (!colony.set_mosaic({3, 1, {{20, 40, 60, 255}, {30, 50, 70, 0}, {40, 60, 80, 255}}}) ||
        colony.total() != 2 || !finish(colony) || colony.erase_at({1.5f, 0.5f}, 0.45f)) return 17;
    if (!colony.erase_at({0.5f, 0.5f}, 0.45f) || colony.placed() != 1 || !finish(colony)) return 18;

    constexpr int side = 12;
    if (!colony.set_mosaic({side, side, std::vector<Pixel>(side * side, {40, 60, 80, 255})}) ||
        !finish(colony) || colony.erase_stroke({-8, -2}, {30, -2}, 0.45f)) return 22;
    if (!colony.erase_stroke({-8, -8}, {30, 30}, 0.45f) || colony.placed() != side * (side - 1) ||
        colony.erase_stroke({30, 30}, {-8, -8}, 0.45f)) return 23;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            if ((colony.tiles()[y * side + x].state == TileState::Waiting) != (x == y)) return 24;
        }
    }
    if (!finish(colony, 0.04f)) return 25;

    if (fit_image({736, 414}, 36) != ImageSize{36, 20} || fit_image({736, 414}, 64) != ImageSize{64, 36} ||
        fit_image({736, 414}, 128) != ImageSize{128, 72} || fit_image({1, 2000}, 8) != ImageSize{1, 8}) return 30;
    ImageSource alpha{{16, 8}, {16, 8}, std::vector<Pixel>(16 * 8, {20, 200, 10, 0})};
    for (std::size_t i = 0; i < alpha.pixels.size(); i += 2) alpha.pixels[i] = {220, 50, 72, 255};
    const auto sampled = sample_image(alpha, 8);
    if (sampled.width != 8 || sampled.height != 4 || !sampled.valid()) return 31;
    for (const auto p : sampled.pixels) {
        if (p.r != 220 || p.g != 50 || p.b != 72 || p.a != 128) return 32;
    }

    if (!colony.set_mosaic({kMaxResolution, kMaxResolution,
            std::vector<Pixel>(kMaxResolution * kMaxResolution, {66, 181, 204, 255})}) ||
        !finish(colony, 0.04f) || colony.elapsed() > 40.0f) return 33;
    if (!colony.erase_stroke({-10, -10}, {140, 140}, 0.45f) || colony.placed() != colony.total() - kMaxResolution ||
        !finish(colony, 0.04f)) return 34;

    for (const auto* path : images) {
        ImageSource image;
        if (read_image(factory, path, image) != ImageError::None || !colony.set_mosaic(sample_image(image, kDefaultResolution))) {
            return 20;
        }
        if (!finish(colony, 0.032f)) return 21;
    }
    return 0;
}

} // namespace antprint
