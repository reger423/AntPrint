#include "imaging.hpp"
#include "windows_support.hpp"

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace antprint {
namespace {

constexpr int kSampleEdge = 384;

unsigned exif_orientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(reader.put()))) return 1;
    PROPVARIANT value{};
    if (FAILED(reader->GetMetadataByName(L"/app1/ifd/{ushort=274}", &value))) return 1;
    const unsigned orientation = value.vt == VT_UI2 ? value.uiVal : 1;
    PropVariantClear(&value);
    return orientation;
}

void orient(ImageSource& source, unsigned orientation) {
    if (orientation <= 1 || orientation > 8) return;
    const auto [width, height] = source.sampled;
    const int outWidth = orientation >= 5 ? height : width;
    std::vector<Pixel> result(source.pixels.size());
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int right = width - 1 - x;
            const int bottom = height - 1 - y;
            int outX = x, outY = y;
            switch (orientation) {
                case 2: outX = right; break;
                case 3: outX = right; outY = bottom; break;
                case 4: outY = bottom; break;
                case 5: outX = y; outY = x; break;
                case 6: outX = bottom; outY = x; break;
                case 7: outX = bottom; outY = right; break;
                case 8: outX = y; outY = right; break;
                default: break;
            }
            result[outY * outWidth + outX] = source.pixels[y * width + x];
        }
    }
    source.pixels = std::move(result);
    if (orientation >= 5) {
        std::swap(source.original.width, source.original.height);
        std::swap(source.sampled.width, source.sampled.height);
    }
}

} // namespace

ImageSize fit_image(ImageSize original, int edge) noexcept {
    if (original.width < 1 || original.height < 1 || edge < 1) return {};
    const int longest = std::max(original.width, original.height);
    const auto scale = [longest, edge](int value) {
        return std::max(1, static_cast<int>((static_cast<std::int64_t>(value) * edge + longest / 2) / longest));
    };
    return {scale(original.width), scale(original.height)};
}

Mosaic sample_image(const ImageSource& source, int edge) {
    const auto [inW, inH] = source.sampled;
    if (inW < 1 || inH < 1 || source.pixels.size() != static_cast<std::size_t>(inW) * inH) return {};
    const auto [w, h] = fit_image(source.original, std::clamp(edge, kMinResolution, kMaxResolution));
    if (!w || !h) return {};
    Mosaic result{w, h, std::vector<Pixel>(w * h)};
    const double stepX = static_cast<double>(inW) / w;
    const double stepY = static_cast<double>(inH) / h;
    const bool upscale = w >= inW && h >= inH;

    for (int y = 0; y < h; ++y) {
        const auto top = y * stepY;
        const auto bottom = (y + 1) * stepY;
        for (int x = 0; x < w; ++x) {
            auto& dst = result.pixels[y * w + x];
            if (upscale) {
                const int row = std::min(inH - 1, static_cast<int>((y + 0.5) * stepY));
                const int col = std::min(inW - 1, static_cast<int>((x + 0.5) * stepX));
                dst = source.pixels[row * inW + col];
            } else {
                // Average RGB weighted by alpha so transparent backgrounds don't leave a dark fringe.
                const auto left = x * stepX;
                const auto right = (x + 1) * stepX;
                double a = 0, r = 0, g = 0, b = 0;
                for (int iy = static_cast<int>(top); iy < std::min(inH, static_cast<int>(std::ceil(bottom))); ++iy) {
                    const double spanY = std::min(bottom, iy + 1.0) - std::max(top, static_cast<double>(iy));
                    for (int ix = static_cast<int>(left); ix < std::min(inW, static_cast<int>(std::ceil(right))); ++ix) {
                        const double spanX = std::min(right, ix + 1.0) - std::max(left, static_cast<double>(ix));
                        const Pixel p = source.pixels[iy * inW + ix];
                        const double weight = spanX * spanY * p.a;
                        a += weight;
                        r += p.r * weight;
                        g += p.g * weight;
                        b += p.b * weight;
                    }
                }
                const auto byte = [](double value) { return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L)); };
                if (a > 0) dst = {byte(r / a), byte(g / a), byte(b / a), byte(a / (stepX * stepY))};
            }
            if (!dst.visible()) dst = {};
        }
    }
    return result;
}

ImageError read_image(IWICImagingFactory* factory, const std::wstring& filename, ImageSource& output) {
    if (!factory || filename.empty()) return ImageError::Unreadable;
    ComPtr<IWICBitmapDecoder> decoder;
    const HRESULT opened = factory->CreateDecoderFromFilename(filename.c_str(), nullptr, GENERIC_READ,
                                                              WICDecodeMetadataCacheOnDemand, decoder.put());
    if (opened == WINCODEC_ERR_COMPONENTNOTFOUND) return ImageError::Unsupported;
    if (FAILED(opened)) return ImageError::Unreadable;

    GUID container{};
    if (FAILED(decoder->GetContainerFormat(&container))) return ImageError::Unreadable;
    const bool isJpeg = IsEqualGUID(container, GUID_ContainerFormatJpeg);
    if (!isJpeg && !IsEqualGUID(container, GUID_ContainerFormatPng)) return ImageError::Unsupported;

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.put()))) return ImageError::Unreadable;
    UINT inputWidth{}, inputHeight{};
    if (FAILED(frame->GetSize(&inputWidth, &inputHeight)) || !inputWidth || !inputHeight) {
        return ImageError::Unreadable;
    }
    if (inputWidth > 32768 || inputHeight > 32768 ||
        static_cast<std::uint64_t>(inputWidth) * inputHeight > 100'000'000) return ImageError::TooLarge;

    const ImageSize original{static_cast<int>(inputWidth), static_cast<int>(inputHeight)};
    // Keep a small in-memory reference so dragging the slider never reopens the original file.
    const auto sampled = fit_image(original, std::min(kSampleEdge, std::max(original.width, original.height)));
    const UINT width = sampled.width, height = sampled.height;
    IWICBitmapSource* source = frame.get();
    ComPtr<IWICBitmapScaler> scaler;
    if (width != inputWidth || height != inputHeight) {
        if (FAILED(factory->CreateBitmapScaler(scaler.put())) ||
            FAILED(scaler->Initialize(source, width, height, WICBitmapInterpolationModeFant))) {
            return ImageError::Unreadable;
        }
        source = scaler.get();
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.put())) ||
        FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr,
                                     0.0, WICBitmapPaletteTypeCustom))) return ImageError::Unreadable;

    ImageSource image{original, sampled, std::vector<Pixel>(width * height)};
    static_assert(sizeof(Pixel) == 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, width * height * 4,
                                     reinterpret_cast<BYTE*>(image.pixels.data())))) return ImageError::Unreadable;
    if (isJpeg) orient(image, exif_orientation(frame.get()));
    if (!std::any_of(image.pixels.begin(), image.pixels.end(), [](Pixel p) { return p.visible(); })) {
        return ImageError::Transparent;
    }
    output = std::move(image);
    return ImageError::None;
}

bool save_png(IWICImagingFactory* factory, const std::wstring& filename, const Mosaic& mosaic) {
    if (!factory || filename.empty() || !mosaic.valid()) return false;

    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.put())) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) ||
        FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(frame.put(), nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(mosaic.width, mosaic.height)) || FAILED(frame->SetPixelFormat(&format)) ||
        !IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) return false;

    std::vector<BYTE> bgra(mosaic.pixels.size() * 4);
    for (std::size_t i = 0; i < mosaic.pixels.size(); ++i) {
        const auto p = mosaic.pixels[i];
        if (!p.visible()) continue;
        bgra[4 * i] = p.b;
        bgra[4 * i + 1] = p.g;
        bgra[4 * i + 2] = p.r;
        bgra[4 * i + 3] = p.a;
    }
    if (FAILED(frame->WritePixels(mosaic.height, mosaic.width * 4, static_cast<UINT>(bgra.size()), bgra.data())) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;

    // Encode first, then replace atomically; a failed save never damages a previous PNG.
    STATSTG stat{};
    HGLOBAL bytes{};
    GUID id{};
    wchar_t suffix[40]{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || !stat.cbSize.QuadPart || stat.cbSize.QuadPart > MAXDWORD ||
        FAILED(GetHGlobalFromStream(stream.get(), &bytes)) || FAILED(CoCreateGuid(&id)) ||
        !StringFromGUID2(id, suffix, static_cast<int>(std::size(suffix)))) return false;
    const auto slash = filename.find_last_of(L"\\/");
    const auto temporary = (slash == std::wstring::npos ? std::wstring{} : filename.substr(0, slash + 1)) +
        L".antprint-" + suffix + L".tmp";
    const void* data = GlobalLock(bytes);
    if (!data) return false;
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        GlobalUnlock(bytes);
        return false;
    }
    const DWORD size = stat.cbSize.LowPart;
    DWORD written{};
    const bool saved = WriteFile(file, data, size, &written, nullptr) && written == size;
    const bool closed = CloseHandle(file) != FALSE;
    GlobalUnlock(bytes);
    if (saved && closed && MoveFileExW(temporary.c_str(), filename.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(temporary.c_str());
    return false;
}

} // namespace antprint
