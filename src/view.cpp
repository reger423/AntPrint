#include "view.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace antprint {
namespace {

constexpr unsigned kBackground = 0x101614;
constexpr unsigned kPanel = 0x181f1c;
constexpr unsigned kOutline = 0x303c35;
constexpr unsigned kField = 0x111917;
constexpr unsigned kText = 0xf0f4ec;
constexpr unsigned kMuted = 0xaab9ad;
constexpr unsigned kQuiet = 0x899d90;
constexpr unsigned kMint = 0xc9f697;
constexpr unsigned kAmber = 0xffd286;
constexpr unsigned kWarm = 0xbe985c;
constexpr unsigned kControl = 0x232d27;
constexpr UINT kDotPeriod = 19;
constexpr UINT kSpriteSize = 32;
constexpr int kStrideFrames = 5;
constexpr float kSpriteBody = 12.0f;
constexpr float kSliderInset = 8.0f;

constexpr D2D1_RECT_F area(float l, float t, float r, float b) noexcept { return {l, t, r, b}; }
constexpr float rect_width(D2D1_RECT_F b) noexcept { return b.right - b.left; }
constexpr float rect_height(D2D1_RECT_F b) noexcept { return b.bottom - b.top; }
constexpr D2D1_RECT_F inset(D2D1_RECT_F b, float v) noexcept {
    return {b.left + v, b.top + v, b.right - v, b.bottom - v};
}
constexpr bool contains(D2D1_RECT_F b, Point p) noexcept {
    return p.x >= b.left && p.x < b.right && p.y >= b.top && p.y < b.bottom;
}
constexpr Point center(D2D1_RECT_F b) noexcept {
    return {(b.left + b.right) * 0.5f, (b.top + b.bottom) * 0.5f};
}
constexpr D2D1_POINT_2F d2d(Point p) noexcept { return {p.x, p.y}; }

unsigned pixel_rgb(Pixel p) noexcept {
    return (static_cast<unsigned>(p.r) << 16) | (static_cast<unsigned>(p.g) << 8) | p.b;
}

std::wstring dimensions(ImageSize size) {
    return std::to_wstring(size.width) + L" × " + std::to_wstring(size.height);
}

constexpr std::uint32_t bgra(Pixel pixel) noexcept {
    const unsigned a = pixel.a;
    const auto multiply = [a](unsigned c) { return (c * a + 127u) / 255u; };
    return (a << 24) | (multiply(pixel.r) << 16) | (multiply(pixel.g) << 8) | multiply(pixel.b);
}

float placement_flash(const Colony& colony, const Tile& tile) noexcept {
    return std::max(0.0f, 1.0f - (colony.elapsed() - tile.placedAt) / 0.19f) * 0.42f;
}

std::uint32_t warm_flash(std::uint32_t base, float flash) noexcept {
    if (flash <= 0) return base;
    const auto channel = [&](int shift, float light) {
        return static_cast<std::uint32_t>(std::lerp(static_cast<float>((base >> shift) & 255u), light, flash) + 0.5f);
    };
    return (channel(24, 255) << 24) | (channel(16, 255) << 16) | (channel(8, 238) << 8) | channel(0, 208);
}

void ant_ink(ID2D1RenderTarget& painter, ID2D1SolidColorBrush& brush, Point position, Point forward,
             float size, float gait, float opacity) {
    const auto at = [&](float ahead, float across) -> D2D1_POINT_2F {
        return {position.x + size * (forward.x * ahead - forward.y * across),
                position.y + size * (forward.y * ahead + forward.x * across)};
    };
    const auto ink = [&](unsigned color) {
        brush.SetColor(D2D1::ColorF(color, opacity));
        return &brush;
    };
    const float stroke = std::clamp(size / 5.0f, 1.0f, 2.0f);
    auto* legs = ink(0x997c50);
    for (int i = -1; i <= 1; ++i) {
        const float ahead = static_cast<float>(i) * 0.37f;
        const float bend = i == 0 ? -gait : gait;
        painter.DrawLine(at(ahead, 0), at(ahead + bend, 0.83f), legs, 0.8f * stroke);
        painter.DrawLine(at(ahead, 0), at(ahead - bend, -0.83f), legs, 0.8f * stroke);
    }
    painter.FillEllipse(D2D1::Ellipse(at(-0.50f, 0), size * 0.48f, size * 0.48f), ink(0x644c32));
    auto* body = ink(kWarm);
    painter.FillEllipse(D2D1::Ellipse(at(-0.49f, 0), size * 0.34f, size * 0.34f), body);
    painter.FillEllipse(D2D1::Ellipse(at(0.05f, 0), size * 0.31f, size * 0.31f), body);
    painter.FillEllipse(D2D1::Ellipse(at(0.51f, 0), size * 0.29f, size * 0.29f), ink(0xe8bb77));
    auto* antennae = ink(0xbd975f);
    painter.DrawLine(at(0.59f, 0.13f), at(0.93f, 0.49f), antennae, 0.7f * stroke);
    painter.DrawLine(at(0.59f, -0.13f), at(0.93f, -0.49f), antennae, 0.7f * stroke);
}

std::wstring_view status_text(const Scene& scene) noexcept {
    if (scene.paused) return L"ПАУЗА";
    if (scene.colony.finished()) return L"ГОТОВО";
    if (scene.colony.repairing()) return L"ВОССТАНАВЛИВАЕТ";
    return L"ПЕЧАТАЕТ";
}

unsigned status_color(const Scene& scene) noexcept {
    if (scene.paused) return kMuted;
    return scene.colony.finished() ? kMint : kAmber;
}

constexpr std::array<Button, 4> kSpeedButtons{Button::Slow, Button::Normal, Button::Fast, Button::Turbo};
constexpr std::array<std::wstring_view, 4> kSpeedLabels{L"½×", L"1×", L"2×", L"4×"};

} // namespace

Layout Layout::make(float w, float h, const Colony& colony) {
    Layout l;
    l.width = w;
    l.height = h;
    l.pad = std::clamp(w * 0.023f, 15.0f, 26.0f);
    const float rail = std::clamp(w * 0.246f, 222.0f, 284.0f);
    const float right = w - l.pad;
    const float bottom = h - 37.0f;
    constexpr float top = 87.0f;
    l.board = area(l.pad, top, right - rail - 14, bottom);
    l.panel = area(right - rail, top, right, bottom);
    l.field = area(l.board.left + 13, top + 57, l.board.right - 13, bottom - 44);
    const float boardEdge = l.board.right - 16;
    const float sliderRight = boardEdge - 108;
    const float sliderWidth = std::clamp(rect_width(l.board) * 0.22f, 120.0f, 196.0f);
    l.resolution = area(sliderRight - sliderWidth, top + 12, sliderRight, top + 44);
    l.save = area(boardEdge - 143, bottom - 36, boardEdge, bottom - 9);

    const float mw = static_cast<float>(colony.width());
    const float mh = static_cast<float>(colony.height());
    l.unit = colony.unit();
    l.tileSize = std::max(1.0f, std::min((rect_width(l.field) - 30) / (mw + 16 * l.unit),
                                        (rect_height(l.field) - 30) / (mh + 7 * l.unit)));
    const auto middle = center(l.field);
    const float halfW = mw * l.tileSize * 0.5f;
    const float halfH = mh * l.tileSize * 0.5f;
    l.mosaic = area(middle.x - halfW, middle.y - halfH, middle.x + halfW, middle.y + halfH);

    const float left = l.panel.left + 17, edge = l.panel.right - 17;
    const float mid = (left + edge) * 0.5f;
    l.panelTargets[0] = {Button::Open, area(left, top + 190, edge, top + 230)};
    l.panelTargets[1] = {Button::Demo, area(left, top + 238, mid - 4, top + 272)};
    l.panelTargets[2] = {Button::Restart, area(mid + 4, top + 238, edge, top + 272)};
    const float key = (edge - left - 18.0f) * 0.25f;
    for (std::size_t i = 0; i < kSpeedButtons.size(); ++i) {
        const float x = left + static_cast<float>(i) * (key + 6.0f);
        l.panelTargets[i + 3] = {kSpeedButtons[i], area(x, top + 326, x + key, top + 360)};
    }
    l.panelTargets.back() = {Button::Pause, area(left, top + 376, edge, top + 413)};
    return l;
}

Point Layout::to_world(Point p) const noexcept {
    return {(p.x - mosaic.left) / tileSize, (p.y - mosaic.top) / tileSize};
}

Point Layout::to_screen(Point p) const noexcept {
    return {mosaic.left + p.x * tileSize, mosaic.top + p.y * tileSize};
}

bool Layout::over_mosaic(Point p) const noexcept { return contains(mosaic, p); }

bool Layout::over_resolution(Point p) const noexcept { return contains(resolution, p); }

float Layout::resolution_thumb(int edge) const noexcept {
    const float fraction = static_cast<float>(edge - kMinResolution) / (kMaxResolution - kMinResolution);
    return std::lerp(resolution.left + kSliderInset, resolution.right - kSliderInset, fraction);
}

int Layout::resolution_at(Point p) const noexcept {
    const float span = std::max(1.0f, rect_width(resolution) - 2 * kSliderInset);
    const float fraction = std::clamp((p.x - resolution.left - kSliderInset) / span, 0.0f, 1.0f);
    return kMinResolution + static_cast<int>(std::lround(fraction * (kMaxResolution - kMinResolution)));
}

float Layout::brush_radius() const noexcept { return std::clamp(21.0f / tileSize, 0.55f, 8.0f); }

Button Layout::hit(Point p) const noexcept {
    if (contains(save, p)) return Button::Save;
    for (const auto& target : panelTargets) if (contains(target.bounds, p)) return target.button;
    return Button::None;
}

bool View::initialize() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.put())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(textFactory_.put())))) return false;

    constexpr std::array<float, static_cast<std::size_t>(Font::Count)> sizes{34, 20, 15, 13, 11, 42, 12};
    constexpr std::array weights{DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_WEIGHT_NORMAL,
                                 DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_WEIGHT_LIGHT,
                                 DWRITE_FONT_WEIGHT_NORMAL};
    for (std::size_t i = 0; i < fonts_.size(); ++i) {
        const wchar_t* family = i == static_cast<std::size_t>(Font::Mono) ? L"Consolas" : L"Segoe UI";
        if (FAILED(textFactory_->CreateTextFormat(family, nullptr, weights[i], DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, sizes[i], L"ru-ru", fonts_[i].put()))) {
            return false;
        }
        fonts_[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        fonts_[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(textFactory_->CreateEllipsisTrimmingSign(fonts_[i].get(), ellipsis.put()))) {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fonts_[i]->SetTrimming(&trimming, ellipsis.get());
        }
    }
    return true;
}

void View::discard_target() noexcept {
    mosaicTexture_.reset();
    workerAtlas_.reset();
    fieldDots_.reset();
    brush_.reset();
    target_.reset();
}

bool View::ensure_target(HWND window, float dpi) {
    if (target_) {
        if (dpi != targetDpi_) {
            target_->SetDpi(dpi, dpi);
            targetDpi_ = dpi;
        }
        return true;
    }
    RECT rect{};
    GetClientRect(window, &rect);
    if (rect.right <= 0 || rect.bottom <= 0) return false;
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE), dpi, dpi);
    const auto windowProperties = D2D1::HwndRenderTargetProperties(window,
        D2D1::SizeU(static_cast<UINT>(rect.right), static_cast<UINT>(rect.bottom)), D2D1_PRESENT_OPTIONS_IMMEDIATELY);
    if (FAILED(factory_->CreateHwndRenderTarget(properties, windowProperties, target_.put())) ||
        FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(kText), brush_.put()))) {
        discard_target();
        return false;
    }
    targetDpi_ = dpi;
    make_field_dots();
    make_worker_atlas();
    return true;
}

void View::make_field_dots() {
    std::array<std::uint32_t, kDotPeriod * kDotPeriod> pixels{};
    pixels[0] = bgra({0x50, 0x66, 0x5a, 107});
    ComPtr<ID2D1Bitmap> bitmap;
    const auto format = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (SUCCEEDED(target_->CreateBitmap(D2D1::SizeU(kDotPeriod, kDotPeriod), pixels.data(),
                                         kDotPeriod * sizeof(pixels[0]), format, bitmap.put()))) {
        const auto repeat = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP,
                                                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        target_->CreateBitmapBrush(bitmap.get(), repeat, fieldDots_.put());
    }
}

void View::make_worker_atlas() {
    constexpr auto pixels = D2D1_SIZE_U{kSpriteSize * kStrideFrames, kSpriteSize};
    constexpr auto size = D2D1_SIZE_F{static_cast<float>(pixels.width), static_cast<float>(pixels.height)};
    const auto alpha = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    ComPtr<ID2D1BitmapRenderTarget> sprite;
    ComPtr<ID2D1SolidColorBrush> ink;
    if (FAILED(target_->CreateCompatibleRenderTarget(&size, &pixels, &alpha,
            D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, sprite.put())) ||
        FAILED(sprite->CreateSolidColorBrush(D2D1::ColorF(kWarm), ink.put()))) return;

    sprite->BeginDraw();
    sprite->Clear(D2D1::ColorF(0, 0.0f));
    for (int i = 0; i < kStrideFrames; ++i) {
        ant_ink(*sprite.get(), *ink.get(), {(i + 0.5f) * kSpriteSize, kSpriteSize * 0.5f}, {1, 0},
                kSpriteBody, std::lerp(-0.26f, 0.26f, static_cast<float>(i) / (kStrideFrames - 1)), 1.0f);
    }
    if (SUCCEEDED(sprite->EndDraw())) sprite->GetBitmap(workerAtlas_.put());
}

bool View::draw_mosaic(const Layout& l, const Colony& colony) {
    if (colony.placed() == 0) return true;
    const auto extent = D2D1::SizeU(colony.width(), colony.height());
    std::array<std::uint32_t, kMaxResolution * kMaxResolution> pixels{};
    const auto& tiles = colony.tiles();
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const auto& tile = tiles[i];
        if (tile.state == TileState::Placed) pixels[i] = warm_flash(bgra(tile.color), placement_flash(colony, tile));
    }

    // One tiny bitmap for the whole mosaic. The hover ring doesn't touch the texture.
    const auto pitch = static_cast<UINT>(extent.width * sizeof(pixels[0]));
    if (!mosaicTexture_ || mosaicTexture_->GetPixelSize().width != extent.width ||
        mosaicTexture_->GetPixelSize().height != extent.height) {
        const auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                   D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(target_->CreateBitmap(extent, pixels.data(), pitch, props, mosaicTexture_.put()))) return false;
        mosaicPixels_ = pixels;
    } else if (pixels != mosaicPixels_) {
        if (FAILED(mosaicTexture_->CopyFromMemory(nullptr, pixels.data(), pitch))) return false;
        mosaicPixels_ = pixels;
    }
    target_->DrawBitmap(mosaicTexture_.get(), l.mosaic, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    return true;
}

void View::resize(UINT w, UINT h) noexcept {
    if (target_ && w && h && FAILED(target_->Resize(D2D1::SizeU(w, h)))) discard_target();
}

ID2D1SolidColorBrush* View::tint(unsigned color, float opacity) {
    brush_->SetColor(D2D1::ColorF(color, opacity));
    return brush_.get();
}

void View::label(std::wstring_view text, D2D1_RECT_F bounds, Font font, unsigned color, DWRITE_TEXT_ALIGNMENT align) {
    const float w = rect_width(bounds), h = rect_height(bounds);
    if (text.empty() || w <= 0 || h <= 0) return;
    auto& format = fonts_[static_cast<std::size_t>(font)];
    if (textIndex_ < cachedText_.size()) {
        auto& item = cachedText_[textIndex_++];
        if (!item.layout || item.text != text || item.font != font || item.width != w || item.height != h ||
            item.alignment != align) {
            if (SUCCEEDED(textFactory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                                          format.get(), w, h, item.layout.put()))) {
                item.text = text;
                item.font = font;
                item.width = w;
                item.height = h;
                item.alignment = align;
                item.layout->SetTextAlignment(align);
            }
        }
        if (item.layout) {
            target_->DrawTextLayout({bounds.left, bounds.top}, item.layout.get(), tint(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            return;
        }
    }
    format->SetTextAlignment(align);
    target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format.get(), bounds, tint(color),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void View::box(D2D1_RECT_F bounds, float radius, unsigned color, float opacity) {
    if (rect_width(bounds) <= 0 || rect_height(bounds) <= 0) return;
    if (radius > 0) target_->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), tint(color, opacity));
    else target_->FillRectangle(bounds, tint(color, opacity));
}

void View::frame(D2D1_RECT_F bounds, float radius, unsigned color, float stroke, float opacity) {
    if (radius > 0) target_->DrawRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), tint(color, opacity), stroke);
    else target_->DrawRectangle(bounds, tint(color, opacity), stroke);
}

void View::line(Point from, Point to, unsigned color, float stroke, float opacity) {
    target_->DrawLine(d2d(from), d2d(to), tint(color, opacity), stroke);
}

void View::dot(Point p, float radius, unsigned color, float opacity) {
    target_->FillEllipse(D2D1::Ellipse(d2d(p), radius, radius), tint(color, opacity));
}

void View::ring(Point p, float radius, unsigned color, float stroke, float opacity) {
    target_->DrawEllipse(D2D1::Ellipse(d2d(p), radius, radius), tint(color, opacity), stroke);
}

void View::header(const Layout& l, const Scene& s) {
    const float x = l.pad;
    box(area(x, 21, x + 46, 67), 13, kMint);
    const float cx = x + 23, cy = 44;
    for (int i = -1; i <= 1; ++i) {
        const float y = cy + i * 4.0f;
        line({cx - 2, y}, {cx - 10, y + i * 3.0f}, 0x293925, 1.5f);
        line({cx + 2, y}, {cx + 10, y + i * 3.0f}, 0x293925, 1.5f);
    }
    dot({cx, cy - 6}, 3.5f, 0x20321d);
    dot({cx, cy}, 3.7f, 0x20321d);
    dot({cx, cy + 6}, 5.3f, 0x20321d);
    line({cx - 1.5f, cy - 7.0f}, {cx - 5, cy - 12}, 0x293925, 1.25f);
    line({cx + 1.5f, cy - 7.0f}, {cx + 5, cy - 12}, 0x293925, 1.25f);
    label(L"AntPrint", area(x + 61, 13, x + 310, 54), Font::Title, kText);
    label(L"МУРАВЬИНАЯ ТИПОГРАФИЯ", area(x + 63, 54, x + 330, 71), Font::Label, kQuiet);

    const float right = l.width - l.pad;
    const auto chip = area(right - 163, 31, right, 58);
    box(chip, 8, kControl);
    frame(chip, 8, kOutline);
    dot({chip.left + 13, 44.5f}, 3.3f, status_color(s));
    label(status_text(s), area(chip.left + 24, chip.top, chip.right - 6, chip.bottom), Font::Label, status_color(s));
}

void View::worker(const Layout& l, const Colony& c, const Worker& w) {
    const Point position = l.to_screen(w.position);
    const float size = std::clamp(l.tileSize * l.unit * 0.48f, 3.2f, 6.0f);
    const Point forward = w.facing;
    const Point side{-forward.y, forward.x};
    const auto at = [&](float ahead, float across) -> Point {
        return {position.x + size * (forward.x * ahead + side.x * across),
                position.y + size * (forward.y * ahead + side.y * across)};
    };
    const bool idle = w.state == WorkerState::Idle;
    const float opacity = idle ? 0.48f : 0.98f;
    const float gait = idle ? 0.0f : std::sin(c.elapsed() * 43.0f + w.phase) * 0.26f;
    if (workerAtlas_) {
        const int stride = std::clamp(static_cast<int>(std::lround((gait + 0.26f) * ((kStrideFrames - 1) / 0.52f))),
                                      0, kStrideFrames - 1);
        const float left = static_cast<float>(stride * kSpriteSize);
        const float r = size * (kSpriteSize * 0.5f / kSpriteBody);
        target_->SetTransform(D2D1::Matrix3x2F(forward.x, forward.y, -forward.y, forward.x, position.x, position.y));
        target_->DrawBitmap(workerAtlas_.get(), area(-r, -r, r, r), opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                            area(left, 0, left + kSpriteSize, kSpriteSize));
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
    } else {
        ant_ink(*target_.get(), *brush_.get(), position, forward, size, gait, opacity);
    }

    if (w.state == WorkerState::Delivering && w.cargoCount > 0) {
        const auto p = at(1.25f, 0);
        const float half = std::clamp(l.tileSize * l.unit * 0.235f, 2.0f, 4.0f);
        const auto carried = area(p.x - half, p.y - half, p.x + half, p.y + half);
        box(carried, 0.9f, pixel_rgb(c.tiles()[w.cargo[0]].color));
        frame(carried, 0.9f, 0xffe5b1, 0.7f, 0.65f);
    }
}

void View::board(const Layout& l, const Scene& s) {
    const auto& c = s.colony;
    box(l.board, 14, kPanel);
    frame(l.board, 14, kOutline);
    const float x = l.board.left + 17, y = l.board.top;
    const float edge = l.board.right - 16;
    label(L"Поле печати", area(x, y + 9, l.resolution.left - 60, y + 44), Font::Heading, kText);
    label(L"Размер", area(l.resolution.left - 52, y + 12, l.resolution.left, y + 44), Font::Small, kMuted);
    const auto sheet = area(edge - 96, y + 14, edge, y + 42);
    box(sheet, 6, kControl);
    label(dimensions(s.previewSize), sheet, Font::Mono, s.resizing ? kMint : kText, DWRITE_TEXT_ALIGNMENT_CENTER);
    const float cy = center(l.resolution).y;
    const float left = l.resolution.left + kSliderInset;
    const float right = l.resolution.right - kSliderInset;
    const float thumb = l.resolution_thumb(s.resolutionEdge);
    box(area(left, cy - 2, right, cy + 2), 2.0f, 0x46584c);
    box(area(left, cy - 2, thumb, cy + 2), 2.0f, 0x9ac677);
    if (s.sliderHot || s.resizing) dot({thumb, cy}, 10, kMint, 0.18f);
    dot({thumb, cy}, 6, kMint);

    box(l.field, 9, kField);
    frame(l.field, 9, 0x37453b);
    target_->PushAxisAlignedClip(inset(l.field, 3), D2D1_ANTIALIAS_MODE_ALIASED);
    if (fieldDots_) {
        fieldDots_->SetTransform(D2D1::Matrix3x2F::Translation(l.field.left + 17, l.field.top + 17));
        target_->FillRectangle(inset(l.field, 6), fieldDots_.get());
    }
    const auto tiled = draw_mosaic(l, c);
    const float gap = std::clamp(l.tileSize * 0.035f, 0.1f, 0.62f);
    frame(l.mosaic, 0, 0x4a5e52, 0.9f, 0.55f);
    for (int iy = 1; iy < c.height(); ++iy) {
        const float gy = l.mosaic.top + static_cast<float>(iy) * l.tileSize;
        line({l.mosaic.left, gy}, {l.mosaic.right, gy}, iy % 6 == 0 ? 0x24332a : 0x19241e, gap * 2);
    }
    for (int ix = 1; ix < c.width(); ++ix) {
        const float gx = l.mosaic.left + static_cast<float>(ix) * l.tileSize;
        line({gx, l.mosaic.top}, {gx, l.mosaic.bottom}, ix % 6 == 0 ? 0x24332a : 0x19241e, gap * 2);
    }
    if (!tiled) {
        // Keep drawing if the render target cannot allocate or update the tiny texture.
        for (int iy = 0; iy < c.height(); ++iy) {
            for (int ix = 0; ix < c.width(); ++ix) {
                const auto& tile = c.tiles()[iy * c.width() + ix];
                if (tile.state != TileState::Placed) continue;
                const auto p = l.to_screen({static_cast<float>(ix), static_cast<float>(iy)});
                const auto tileBounds = area(p.x + gap, p.y + gap, p.x + l.tileSize - gap, p.y + l.tileSize - gap);
                box(tileBounds, 0, pixel_rgb(tile.color), tile.color.a / 255.0f);
                if (const auto flash = placement_flash(c, tile); flash > 0) box(tileBounds, 0, 0xffeed0, flash);
            }
        }
    }

    for (std::size_t i = 0; i < c.depots().size(); ++i) {
        const auto at = l.to_screen(c.depots()[i]);
        const float radius = l.tileSize * l.unit * 2.34f;
        dot(at, radius, 0x25322a, 0.70f);
        ring(at, radius, 0x6c6551, 1.0f);
        ring(at, radius * 0.69f, 0x77704f, 0.8f, 0.50f);
        dot(at, std::clamp(l.tileSize * l.unit * 0.54f, 2.5f, 6.0f), kAmber, 0.80f);
        if (l.field.bottom > at.y + radius + 26) {
            label(i == 0 ? L"СКЛАД A" : L"СКЛАД B", area(at.x - 44, at.y + radius + 3, at.x + 44, at.y + radius + 23),
                  Font::Label, kQuiet, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
    for (const auto& w : c.workers()) if (w.state != WorkerState::Delivering) worker(l, c, w);
    for (const auto& w : c.workers()) if (w.state == WorkerState::Delivering) worker(l, c, w);

    if (l.over_mosaic(s.cursor)) {
        const float radius = l.brush_radius() * l.tileSize;
        dot(s.cursor, radius, kAmber, s.erasing ? 0.15f : 0.06f);
        ring(s.cursor, radius, kAmber, s.erasing ? 1.6f : 1.1f, 0.81f);
    }
    if (!s.notice.empty()) {
        const auto alert = area(l.field.left + 12, l.field.bottom - 47, l.field.right - 12, l.field.bottom - 10);
        box(alert, 8, s.noticeOk ? 0x283c2b : 0x3b2d28);
        frame(alert, 8, s.noticeOk ? 0x557354 : 0x75534a);
        label(s.notice, area(alert.left + 12, alert.top, alert.right - 9, alert.bottom), Font::Small,
              s.noticeOk ? kMint : 0xffd8b5);
    }
    target_->PopAxisAlignedClip();

    const float foot = l.board.bottom - 22;
    ring({x + 5, foot}, 4.0f, kAmber, 1.1f);
    label(L"ЛКМ · стереть плитки", area(x + 16, foot - 12, l.save.left - 8, foot + 12), Font::Small, kMuted);
    const auto save = s.pressed == Button::Save ? inset(l.save, 1.0f) : l.save;
    box(save, 6, s.hot == Button::Save ? 0x3c5538 : 0x2c412f);
    frame(save, 6, 0x5a7852);
    const auto mark = Point{save.left + 15, center(save).y};
    line({mark.x, mark.y - 5}, {mark.x, mark.y + 2}, kMint, 1.2f);
    line({mark.x - 3, mark.y - 1}, {mark.x, mark.y + 2}, kMint, 1.2f);
    line({mark.x + 3, mark.y - 1}, {mark.x, mark.y + 2}, kMint, 1.2f);
    line({mark.x - 4, mark.y + 5}, {mark.x + 4, mark.y + 5}, kMint, 1.2f);
    label(L"Сохранить PNG", area(save.left + 27, save.top, save.right - 5, save.bottom), Font::Small, kMint);
}

void View::panel(const Layout& l, const Scene& s) {
    box(l.panel, 14, kPanel);
    frame(l.panel, 14, kOutline);
    const float x = l.panel.left + 17, y = l.panel.top, edge = l.panel.right - 17;
    const auto row = [&](float top, float bottom) { return area(x, y + top, edge, y + bottom); };
    const auto divider = [&](float dy) { line({x, y + dy}, {edge, y + dy}, kOutline); };
    const auto& c = s.colony;
    const float progress = c.total() > 0 ? static_cast<float>(c.placed()) / static_cast<float>(c.total()) : 0.0f;

    label(L"КОЛОНИЯ", row(14, 35), Font::Label, kQuiet);
    const std::wstring percent = std::to_wstring(c.total() ? 100 * c.placed() / c.total() : 0) + L"%";
    label(percent, row(32, 84), Font::Value, kText);
    const std::wstring workers = std::to_wstring(kWorkerCount) + L" муравьёв";
    label(workers, area(x + 108, y + 51, edge, y + 80), Font::Small, kMuted,
          DWRITE_TEXT_ALIGNMENT_TRAILING);
    const auto track = row(92, 99);
    box(track, 3.5f, 0x344237);
    if (progress > 0) {
        box(area(x, track.top, x + std::max(2.0f, rect_width(track) * progress), track.bottom), 3.5f, kMint);
    }
    const std::wstring count = std::to_wstring(c.placed()) + L" / " + std::to_wstring(c.total()) + L" плиток";
    label(count, row(107, 128), Font::Mono, kMuted);

    divider(137);
    label(s.demo ? L"ДЕМОНСТРАЦИЯ" : L"ИСХОДНИК", area(x, y + 145, edge - 98, y + 164), Font::Label, kQuiet);
    label(dimensions(s.originalSize), area(edge - 97, y + 145, edge, y + 164), Font::Mono, kQuiet,
          DWRITE_TEXT_ALIGNMENT_TRAILING);
    label(s.source, row(164, 185), Font::Small, kText);
    divider(288);
    label(L"СКОРОСТЬ ПЕЧАТИ", row(296, 319), Font::Label, kQuiet);

    for (const auto& hit : l.panelTargets) {
        std::wstring_view caption;
        bool selected = false;
        unsigned fill = kControl;
        unsigned text = kText;
        switch (hit.button) {
            case Button::Open: caption = L"Открыть картинку"; break;
            case Button::Demo: caption = L"Демо"; break;
            case Button::Restart: caption = L"Заново"; break;
            case Button::Pause: caption = s.paused ? L"Продолжить" : L"Пауза"; break;
            default:
                for (std::size_t i = 0; i < kSpeedButtons.size(); ++i) {
                    if (hit.button == kSpeedButtons[i]) {
                        caption = kSpeedLabels[i];
                        selected = s.speedIndex == static_cast<int>(i);
                        break;
                    }
                }
                break;
        }
        const bool primary = hit.button == Button::Open;
        if (primary) {
            fill = s.hot == hit.button ? 0xe0ffb8 : kMint;
            text = 0x20311f;
        } else if (selected) {
            fill = s.hot == hit.button ? 0x456244 : 0x354c34;
            text = kMint;
        } else if (s.hot == hit.button) {
            fill = 0x354239;
        }
        const auto bounds = s.pressed == hit.button ? inset(hit.bounds, 1.0f) : hit.bounds;
        box(bounds, 7.0f, fill);
        if (!primary) frame(bounds, 7.0f, selected ? 0x72975c : kOutline);
        label(caption, bounds, primary ? Font::Body : Font::Small, text, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    if (rect_height(l.panel) >= 485) {
        const float bottom = l.panel.bottom;
        line({x, bottom - 60}, {edge, bottom - 60}, kOutline);
        dot({x + 3, bottom - 39}, 2.25f, kQuiet);
        label(L"Перетащите файл в окно", area(x + 13, bottom - 49, edge, bottom - 28), Font::Small, kMuted);
        label(L"или нажмите Ctrl+O", area(x + 13, bottom - 29, edge, bottom - 10), Font::Small, kQuiet);
    }
}

bool View::draw(HWND window, float dpi, const Layout& l, const Scene& s) {
    if (!ensure_target(window, dpi)) return false;
    textIndex_ = 0;
    target_->BeginDraw();
    target_->Clear(D2D1::ColorF(kBackground));
    header(l, s);
    board(l, s);
    panel(l, s);
    const float foot = l.height - 18;
    dot({l.pad + 4, foot}, 2.7f, 0x90bf74);
    label(L"Офлайн · без установки", area(l.pad + 14, foot - 11, l.pad + 242, foot + 11), Font::Small, kQuiet);
    label(L"Ctrl+O · открыть     Ctrl+S · PNG     Пробел · пауза     R · заново", area(l.pad + 248, foot - 11, l.width - l.pad, foot + 11),
          Font::Small, kQuiet, DWRITE_TEXT_ALIGNMENT_TRAILING);
    const HRESULT end = target_->EndDraw();
    if (FAILED(end)) discard_target();
    return SUCCEEDED(end) || end == D2DERR_RECREATE_TARGET;
}

} // namespace antprint
