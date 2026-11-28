#pragma once

#include <span>

struct IWICImagingFactory;

namespace antprint {

int self_test(IWICImagingFactory* factory, std::span<wchar_t* const> images);

} // namespace antprint
