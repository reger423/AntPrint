cmake_minimum_required(VERSION 3.20)
project(AntPrint VERSION 0.2.0 LANGUAGES CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "AntPrint targets 64-bit Windows. Select an x64 Windows toolchain.")
endif()

enable_language(RC)
add_executable(AntPrint WIN32
    src/main.cpp
    src/view.cpp
    src/colony.cpp
    src/demo.cpp
    src/imaging.cpp
    src/self_test.cpp
    src/AntPrint.rc
)
target_include_directories(AntPrint PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(AntPrint PRIVATE cxx_std_20)
set_target_properties(AntPrint PROPERTIES CXX_EXTENSIONS OFF)
target_compile_definitions(AntPrint PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_link_libraries(AntPrint PRIVATE d2d1 dwrite dwmapi windowscodecs ole32 uuid shell32 gdi32 user32)

if(MSVC)
    target_compile_options(AntPrint PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8>")
    target_link_options(AntPrint PRIVATE /MANIFEST:NO)
    set_target_properties(AntPrint PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(AntPrint PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
    target_link_options(AntPrint PRIVATE -static -municode)
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME ColonySelfTest COMMAND AntPrint --self-test)
endif()
