# AntPrint — The Ant Print Shop

Drop in a photo or a meme and watch 60 pixel ants build it one tile at a time. Erase part of the mosaic and the ants will carry the missing tiles back into place.

## Download and run

1. Download [**AntPrint.exe**](https://github.com/reger423/AntPrint/releases/latest/download/AntPrint.exe).
2. Double-click the file. The built-in Moon Cat demo starts automatically.

AntPrint runs on **Windows 10 and 11 (x64)**. No installer, internet connection, or extra files are required. The current interface is in Russian; you can use the shortcuts below.

## Controls

| Action | How to use it |
| --- | --- |
| Open an image | Drop a PNG or JPG into the window, or press `Ctrl+O`. |
| Change the mosaic resolution | Use the slider above the canvas, or press `+` or `-` to adjust it by one pixel. |
| Erase tiles | Hold the left mouse button and drag across the mosaic. |
| Save the mosaic | Click the PNG button below the canvas, or press `Ctrl+S`. |
| Pause or resume | Press `Space`. |
| Restart the current mosaic | Press `R`. |
| Return to the built-in demo | Press `D`. |
| Change the animation speed | Press `1`, `2`, `3`, or `4` for 0.5×, 1×, 2×, or 4× speed. |

The resolution slider sets the longer side of the mosaic to **8–128 pixels** and preserves the image's aspect ratio. For example, a 736×414 photo can become a 64×36 or 128×72 mosaic.

PNG export saves the **complete mosaic** at the selected resolution, even if the ants are still working or some tiles have been erased. The exported image keeps transparency and contains no ants or grid lines. The original file is not modified.

## Build from source

AntPrint is written in C++20 using Win32, Direct2D, DirectWrite, and Windows Imaging Component. To build with MSVC, you need CMake 3.20+, Visual C++ Build Tools, and the Windows SDK.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The executable is created at `build\Release\AntPrint.exe`. You can also build with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) using `.\tools\build-llvm.cmd C:\tools\llvm-mingw`.
