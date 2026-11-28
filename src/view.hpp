#pragma once

#include "colony.hpp"
#include "imaging.hpp"
#include "windows_support.hpp"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <array>
#include <string>
#include <string_view>

namespace antprint {

inline constexpr int kMinimumWidth = 760;
inline constexpr int kMinimumHeight = 550;
inline constexpr std::array<float, 4> kSpeeds{0.5f, 1.0f, 2.0f, 4.0f};

enum class Button { None, Open, Demo, Restart, Slow, Normal, Fast, Turbo, Pause, Save };

struct HitTarget {
    Button button;
    D2D1_RECT_F bounds;
};

struct Layout {
    float width{}, height{}, pad{};
    D2D1_RECT_F board{}, panel{}, field{}, mosaic{}, resolution{}, save{};
    float tileSize{}, unit{};
    std::array<HitTarget, 8> panelTargets{};

    static Layout make(float width, float height, const Colony& colony);
    [[nodiscard]] Point to_world(Point p) const noexcept;
    [[nodiscard]] Point to_screen(Point p) const noexcept;
    [[nodiscard]] bool over_mosaic(Point p) const noexcept;
    [[nodiscard]] bool over_resolution(Point p) const noexcept;
    [[nodiscard]] float resolution_thumb(int edge) const noexcept;
    [[nodiscard]] int resolution_at(Point p) const noexcept;
    [[nodiscard]] float brush_radius() const noexcept;
    [[nodiscard]] Button hit(Point p) const noexcept;
};

struct Scene {
    const Colony& colony;
    std::wstring_view source;
    std::wstring_view notice;
    ImageSize originalSize{}, previewSize{};
    int speedIndex{}, resolutionEdge{};
    bool paused{}, demo{}, erasing{}, resizing{}, sliderHot{}, noticeOk{};
    Point cursor{};
    Button hot{}, pressed{};
};

class View {
public:
    bool initialize();
    void resize(UINT width, UINT height) noexcept;
    bool draw(HWND window, float dpi, const Layout& layout, const Scene& scene);

private:
    enum class Font { Title, Heading, Body, Small, Label, Value, Mono, Count };
    struct CachedText {
        ComPtr<IDWriteTextLayout> layout;
        std::wstring text;
        float width{}, height{};
        Font font{};
        DWRITE_TEXT_ALIGNMENT alignment{};
    };

    bool ensure_target(HWND window, float dpi);
    void discard_target() noexcept;
    void make_field_dots();
    void make_worker_atlas();
    bool draw_mosaic(const Layout& layout, const Colony& colony);
    void header(const Layout& layout, const Scene& scene);
    void board(const Layout& layout, const Scene& scene);
    void panel(const Layout& layout, const Scene& scene);
    void worker(const Layout& layout, const Colony& colony, const Worker& worker);
    void label(std::wstring_view text, D2D1_RECT_F bounds, Font font, unsigned color,
               DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING);
    void box(D2D1_RECT_F bounds, float radius, unsigned color, float opacity = 1.0f);
    void frame(D2D1_RECT_F bounds, float radius, unsigned color, float width = 1.0f, float opacity = 1.0f);
    void line(Point from, Point to, unsigned color, float width = 1.0f, float opacity = 1.0f);
    void dot(Point center, float radius, unsigned color, float opacity = 1.0f);
    void ring(Point center, float radius, unsigned color, float width = 1.0f, float opacity = 1.0f);
    ID2D1SolidColorBrush* tint(unsigned color, float opacity = 1.0f);

    ComPtr<ID2D1Factory> factory_;
    ComPtr<IDWriteFactory> textFactory_;
    ComPtr<ID2D1HwndRenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1BitmapBrush> fieldDots_;
    ComPtr<ID2D1Bitmap> workerAtlas_, mosaicTexture_;
    float targetDpi_{};
    std::array<std::uint32_t, kMaxResolution * kMaxResolution> mosaicPixels_{};
    std::array<ComPtr<IDWriteTextFormat>, static_cast<std::size_t>(Font::Count)> fonts_;
    std::array<CachedText, 32> cachedText_;
    std::size_t textIndex_{};
};

} // namespace antprint
