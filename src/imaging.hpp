#pragma once

#include "colony.hpp"

#include <string>

struct IWICImagingFactory;

namespace antprint {

struct ImageSize {
    int width{}, height{};
    bool operator==(const ImageSize&) const = default;
};

struct ImageSource {
    ImageSize original, sampled;
    std::vector<Pixel> pixels;
};

enum class ImageError { None, Unreadable, Unsupported, TooLarge, Transparent };

ImageSize fit_image(ImageSize original, int edge) noexcept;
Mosaic sample_image(const ImageSource& source, int edge);
ImageError read_image(IWICImagingFactory* factory, const std::wstring& filename, ImageSource& output);
bool save_png(IWICImagingFactory* factory, const std::wstring& filename, const Mosaic& mosaic);

} // namespace antprint
