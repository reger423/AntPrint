#include "colony.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace antprint {
namespace {

Point mix(Point a, Point b, float t) noexcept {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}

} // namespace

bool Mosaic::valid() const noexcept {
    return width > 0 && height > 0 && width <= kMaxResolution && height <= kMaxResolution &&
           pixels.size() == static_cast<std::size_t>(width * height) &&
           std::any_of(pixels.begin(), pixels.end(), [](Pixel pixel) { return pixel.visible(); });
}

bool Colony::set_mosaic(Mosaic mosaic) {
    if (!mosaic.valid()) return false;
    mosaic_ = std::move(mosaic);
    restart();
    return true;
}

float Colony::random_unit() noexcept {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ >> 8) * (1.0f / 16777216.0f);
}

void Colony::restart() {
    if (mosaic_.pixels.empty()) return;

    random_ = 0xA471C5E3u;
    elapsed_ = 0;
    lastPlacement_ = 0;
    repaired_ = false;
    total_ = placed_ = 0;
    pending_.clear();
    tiles_.assign(mosaic_.pixels.size(), {});
    const int longest = std::max(width(), height());
    unit_ = std::max(0.25f, static_cast<float>(longest) / kDefaultResolution);
    cargoSide_ = std::clamp((longest + kDefaultResolution / 2) / kDefaultResolution, 1, kMaxCargoSide);
    blocksAcross_ = (width() + cargoSide_ - 1) / cargoSide_;
    queuedBlocks_.assign(blocksAcross_ * ((height() + cargoSide_ - 1) / cargoSide_), 0);

    // The first wave starts near the center so a face becomes recognizable early.
    std::vector<std::pair<float, int>> ranked;
    ranked.reserve(tiles_.size());
    for (int y = 0; y < height(); ++y) {
        for (int x = 0; x < width(); ++x) {
            const int index = y * width() + x;
            auto& tile = tiles_[index];
            tile.color = mosaic_.pixels[index];
            if (!tile.color.visible()) continue;
            tile.state = TileState::Waiting;
            const float dx = (x + 0.5f) / width() - 0.52f;
            const float dy = (y + 0.5f) / height() - 0.53f;
            ranked.emplace_back(std::hypot(dx, dy) + 0.18f * random_unit(), index);
        }
    }
    std::sort(ranked.begin(), ranked.end());
    for (const auto& order : ranked) queue_tile(order.second, false);
    total_ = static_cast<int>(ranked.size());

    depots_ = {{{-5.25f * unit_, 0.66f * height()}, {width() + 5.25f * unit_, 0.36f * height()}}};
    for (std::size_t i = 0; i < workers_.size(); ++i) {
        Worker& worker = workers_[i];
        const Point depot = depots_[i % depots_.size()];
        const float phase = 2.0f * std::numbers::pi_v<float> * random_unit();
        const float radius = (0.55f + 1.65f * std::sqrt(random_unit())) * unit_;
        worker = {};
        worker.position = worker.home = {depot.x + radius * std::cos(phase),
                                         depot.y + radius * std::sin(phase)};
        worker.facing = {std::cos(phase), std::sin(phase)};
        worker.phase = phase;
        worker.speed = std::lerp(30.0f, 45.0f, random_unit()) * unit_;
        worker.delay = 0.05f + 0.58f * random_unit();
    }
}

void Colony::queue_tile(int index, bool priority) {
    const int block = (index / width() / cargoSide_) * blocksAcross_ + index % width() / cargoSide_;
    if (queuedBlocks_[block]) return;
    queuedBlocks_[block] = 1;
    if (priority) pending_.push_front(block);
    else pending_.push_back(block);
}

bool Colony::pick_cargo(Worker& worker, Point& destination) {
    if (pending_.empty()) return false;
    const int block = pending_.front();
    pending_.pop_front();
    queuedBlocks_[block] = 0;

    // On dense sheets, one worker can carry a small block of neighboring tiles.
    const int left = (block % blocksAcross_) * cargoSide_;
    const int top = (block / blocksAcross_) * cargoSide_;
    const int right = std::min(left + cargoSide_, width());
    const int bottom = std::min(top + cargoSide_, height());
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            const int index = y * width() + x;
            if (tiles_[index].state != TileState::Waiting) continue;
            tiles_[index].state = TileState::Carried;
            worker.cargo[worker.cargoCount++] = index;
            destination.x += x + 0.5f;
            destination.y += y + 0.5f;
        }
    }
    if (!worker.cargoCount) return false;
    destination.x /= worker.cargoCount;
    destination.y /= worker.cargoCount;
    return true;
}

void Colony::start_trip(Worker& worker, Point destination, WorkerState state) {
    worker.state = state;
    worker.from = worker.position;
    worker.to = destination;
    worker.elapsed = 0;
    const float dx = destination.x - worker.from.x;
    const float dy = destination.y - worker.from.y;
    const float distance = std::hypot(dx, dy);
    worker.duration = std::max(0.16f, distance / worker.speed);
    if (state == WorkerState::Returning) worker.duration *= 0.85f;
    const float bend = (random_unit() - 0.5f) * std::min(8.0f * unit_, distance * 0.58f);
    const float inv = 1.0f / std::max(distance, 0.01f);
    const Point midpoint = mix(worker.from, destination, 0.5f);
    worker.control = {midpoint.x - dy * inv * bend, midpoint.y + dx * inv * bend};
}

void Colony::tick(float seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || total_ == 0) return;
    seconds = std::min(seconds, 0.25f);
    elapsed_ += seconds;

    for (auto& worker : workers_) {
        if (worker.state == WorkerState::Idle) {
            worker.delay = std::max(0.0f, worker.delay - seconds);
            Point destination{};
            if (worker.delay > 0 || !pick_cargo(worker, destination)) continue;
            start_trip(worker, destination, WorkerState::Delivering);
        }

        worker.elapsed += seconds;
        const float t = std::min(1.0f, worker.elapsed / worker.duration);
        const Point left = mix(worker.from, worker.control, t);
        const Point right = mix(worker.control, worker.to, t);
        worker.position = mix(left, right, t);
        const float dx = right.x - left.x;
        const float dy = right.y - left.y;
        const float distance = std::hypot(dx, dy);
        if (distance > 0.001f) worker.facing = {dx / distance, dy / distance};
        if (t < 1.0f) continue;

        if (worker.state == WorkerState::Delivering) {
            for (int i = 0; i < worker.cargoCount; ++i) {
                auto& tile = tiles_[worker.cargo[i]];
                tile.state = TileState::Placed;
                tile.placedAt = elapsed_;
            }
            placed_ += worker.cargoCount;
            lastPlacement_ = elapsed_;
            repaired_ = repaired_ || finished();
            worker.cargoCount = 0;
            start_trip(worker, worker.home, WorkerState::Returning);
        } else {
            worker.state = WorkerState::Idle;
            worker.delay = 0.03f + 0.18f * random_unit();
        }
    }
}

bool Colony::erase_at(Point p, float radius) {
    return erase_stroke(p, p, radius);
}

bool Colony::erase_stroke(Point from, Point to, float radius) {
    if (placed_ == 0 || !std::isfinite(from.x) || !std::isfinite(from.y) ||
        !std::isfinite(to.x) || !std::isfinite(to.y) ||
        !std::isfinite(radius) || radius <= 0) return false;

    // Test each tile against the swept circular brush once, even when the pointer skips across the board.
    const auto bound = [](double value, int lo, int hi) {
        return static_cast<int>(std::clamp(std::floor(value), static_cast<double>(lo), static_cast<double>(hi)));
    };
    const double r = radius;
    const int top = bound(std::min(from.y, to.y) - r, 0, height());
    const int bottom = bound(std::max(from.y, to.y) + r, -1, height() - 1);
    const double vx = static_cast<double>(to.x) - from.x;
    const double vy = static_cast<double>(to.y) - from.y;
    const double travelSquared = vx * vx + vy * vy;
    const double inverseTravel = travelSquared > 0 ? 1.0 / travelSquared : 0.0;
    const double inverseY = vy != 0 ? 1.0 / vy : 0.0;
    const double radiusSquared = r * r;
    bool changed = false;
    for (int y = top; y <= bottom; ++y) {
        const double dy = y + 0.5 - from.y;
        double x0 = from.x;
        double x1 = to.x;
        if (vy != 0) {
            // Bound the candidates per row, not by the entire diagonal's bounding box.
            const double a = (dy - r) * inverseY;
            const double b = (dy + r) * inverseY;
            const double first = std::max(0.0, std::min(a, b));
            const double last = std::min(1.0, std::max(a, b));
            if (first > last) continue;
            x0 = from.x + vx * first;
            x1 = from.x + vx * last;
        } else if (std::abs(dy) > r) {
            continue;
        }
        const int left = bound(std::min(x0, x1) - r, 0, width());
        const int right = bound(std::max(x0, x1) + r, -1, width() - 1);
        for (int x = left; x <= right; ++x) {
            const int index = y * width() + x;
            auto& tile = tiles_[index];
            if (tile.state != TileState::Placed) continue;
            const double dx = x + 0.5 - from.x;
            const double t = std::clamp((dx * vx + dy * vy) * inverseTravel, 0.0, 1.0);
            const double brushX = dx - t * vx;
            const double brushY = dy - t * vy;
            if (brushX * brushX + brushY * brushY > radiusSquared) continue;
            tile.state = TileState::Waiting;
            queue_tile(index, true);
            --placed_;
            changed = true;
        }
    }
    return changed;
}

} // namespace antprint
