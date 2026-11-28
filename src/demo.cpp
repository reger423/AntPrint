#include "colony.hpp"

#include <initializer_list>

namespace antprint {
namespace {

constexpr Pixel rgb(unsigned color) noexcept {
    return {static_cast<std::uint8_t>(color >> 16), static_cast<std::uint8_t>(color >> 8),
            static_cast<std::uint8_t>(color), 255};
}

bool ellipse(Point p, float x, float y, float rx, float ry) noexcept {
    const float dx = (p.x - x) / rx;
    const float dy = (p.y - y) / ry;
    return dx * dx + dy * dy <= 1.0f;
}

bool polygon(Point p, std::initializer_list<Point> points) noexcept {
    bool inside = false;
    auto prev = points.end() - 1;
    for (auto curr = points.begin(); curr != points.end(); prev = curr++) {
        if ((curr->y > p.y) != (prev->y > p.y) &&
            p.x < (prev->x - curr->x) * (p.y - curr->y) / (prev->y - curr->y) + curr->x) {
            inside = !inside;
        }
    }
    return inside;
}

} // namespace

Mosaic demo_mosaic() {
    constexpr int side = kDefaultResolution;
    Mosaic mosaic{side, side, std::vector<Pixel>(side * side)};
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const Point p{x + 0.5f, y + 0.5f};
            Pixel pixel{};

            // Hand-drawn pixel shapes: a cat, a green moon, and a few stars.
            if (ellipse(p, 18, 17.6f, 14.2f, 14.2f)) pixel = rgb(0x315e56);
            if (ellipse(p, 17.1f, 15.1f, 12.3f, 10.8f)) pixel = rgb(0x41796a);
            if (ellipse(p, 15.3f, 12.2f, 10.1f, 7.4f)) pixel = rgb(0x4e8a74);
            if (ellipse(p, 9.0f, 30.1f, 1.2f, 0.7f) || (x == 6 && y == 25) ||
                (x == 28 && y == 28) || (x == 28 && y == 13)) pixel = rgb(0x649b80);
            if (ellipse(p, 18.6f, 29.2f, 7.9f, 4.7f)) pixel = rgb(0x171f34);
            if (ellipse(p, 18.3f, 29.9f, 6.4f, 3.8f)) pixel = rgb(0x353a56);

            if (polygon(p, {{7, 19}, {8, 6}, {10, 6}, {15, 12}, {21, 12}, {26, 6},
                            {28, 6}, {29, 19}, {28, 24}, {25, 27}, {21, 29}, {15, 29},
                            {11, 27}, {8, 24}})) pixel = rgb(0x171f34);
            if (polygon(p, {{9, 18}, {9, 8}, {14, 14}, {22, 14}, {27, 8}, {27, 18},
                            {28, 22}, {25, 26}, {21, 28}, {15, 28}, {11, 26}, {8, 22}})) {
                pixel = rgb(0x343b59);
            }
            if (polygon(p, {{10, 10}, {13, 14}, {10, 16}}) ||
                polygon(p, {{26, 10}, {23, 14}, {26, 16}})) pixel = rgb(0xcd8c91);
            if (ellipse(p, 17.2f, 19.4f, 8.6f, 4.2f)) pixel = rgb(0x404b70);
            if (ellipse(p, 13.3f, 19.5f, 3.1f, 2.9f) || ellipse(p, 22.7f, 19.5f, 3.1f, 2.9f)) {
                pixel = rgb(0xd3a149);
            }
            if (ellipse(p, 13.3f, 19.2f, 2.5f, 2.0f) || ellipse(p, 22.7f, 19.2f, 2.5f, 2.0f)) {
                pixel = rgb(0xf8d27c);
            }
            if (ellipse(p, 13.6f, 19.4f, 1.14f, 2.1f) || ellipse(p, 22.9f, 19.4f, 1.14f, 2.1f)) {
                pixel = rgb(0x171f34);
            }
            if ((x == 13 && y == 18) || (x == 22 && y == 18)) pixel = rgb(0xffefbb);
            if (ellipse(p, 16.1f, 24.3f, 2.65f, 1.85f) || ellipse(p, 19.9f, 24.3f, 2.65f, 1.85f)) {
                pixel = rgb(0xded1bc);
            }
            if (polygon(p, {{16, 22}, {20, 22}, {18, 24}})) pixel = rgb(0xffa3a2);
            if (x == 17 && y == 25) pixel = rgb(0x5e475c);
            if ((y == 23 && ((x >= 7 && x <= 11) || (x >= 24 && x <= 28))) ||
                (y == 25 && ((x >= 8 && x <= 11) || (x >= 24 && x <= 27)))) pixel = rgb(0x929ab6);

            if (polygon(p, {{11, 27}, {18, 28.8f}, {25, 27}, {23, 30}, {19, 33}, {15, 31}})) {
                pixel = rgb(0xc75e6f);
            }
            if (polygon(p, {{13, 28}, {18, 29}, {23, 28}, {19, 32}, {16, 30}})) pixel = rgb(0xff967d);
            if (x == 18 && y == 30) pixel = rgb(0xffd28b);

            if ((x == 5 && y == 6) || (x == 31 && y == 9) || (x == 31 && y == 26)) pixel = rgb(0xffd281);
            if (x == 2 && y == 19) pixel = rgb(0x94baa6);
            if (x == 32 && y >= 17 && y <= 20) pixel = rgb(0x75ae95);
            if (y == 18 && x >= 31 && x <= 33) pixel = rgb(0xaedbbb);
            if ((x == 30 && y == 4) || (x == 5 && y == 30) || (x == 3 && y == 13)) pixel = rgb(0x75ae95);

            mosaic.pixels[y * side + x] = pixel;
        }
    }
    return mosaic;
}

} // namespace antprint
