#include "colony.hpp"
#include "imaging.hpp"
#include "resource.h"
#include "self_test.hpp"
#include "view.hpp"
#include "windows_support.hpp"

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

namespace antprint {
namespace {

using Clock = std::chrono::steady_clock;
constexpr wchar_t kWindowClass[] = L"AntPrint.MainWindow";
constexpr auto kFrameInterval = std::chrono::microseconds(16667);
constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW;
constexpr DWORD kWindowExStyle = WS_EX_APPWINDOW;
constexpr Point kOutside{-10000.0f, -10000.0f};

class FrameWait {
public:
    FrameWait() : timer_(CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_MODIFY_STATE | SYNCHRONIZE)) {}
    ~FrameWait() { if (timer_) CloseHandle(timer_); }

    bool until(Clock::time_point deadline) {
        constexpr auto idle = Clock::time_point::max();
        if (deadline == idle) {
            return MsgWaitForMultipleObjectsEx(0, nullptr, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_FAILED;
        }
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) return true;
        if (timer_) {
            if (armedFor_ != deadline) {
                using TimerTicks = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;
                LARGE_INTEGER due{};
                due.QuadPart = -std::chrono::ceil<TimerTicks>(remaining).count();
                if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) armedFor_ = deadline;
            }
            if (armedFor_ == deadline) {
                const DWORD wake = MsgWaitForMultipleObjectsEx(1, &timer_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                if (wake == WAIT_OBJECT_0) armedFor_ = idle;
                return wake != WAIT_FAILED;
            }
        }
        // Older Windows 10 builds can wait on the message queue without a high-resolution timer.
        const auto timeout = static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count());
        return MsgWaitForMultipleObjectsEx(0, nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_FAILED;
    }

    FrameWait(const FrameWait&) = delete;
    FrameWait& operator=(const FrameWait&) = delete;

private:
    HANDLE timer_{};
    Clock::time_point armedFor_{Clock::time_point::max()};
};

std::wstring_view error_message(ImageError e) noexcept {
    switch (e) {
        case ImageError::Unsupported: return L"Выберите изображение в формате PNG или JPG.";
        case ImageError::TooLarge: return L"Картинка слишком большая. Попробуйте уменьшить её.";
        case ImageError::Transparent: return L"В картинке нет видимых пикселей.";
        default: return L"Не удалось открыть картинку. Проверьте файл и попробуйте снова.";
    }
}

class App {
public:
    explicit App(IWICImagingFactory* imaging) : imaging_(imaging) {}

    bool create(HINSTANCE instance, int show, const std::wstring& startupImage) {
        if (!view_.initialize()) return false;
        show_demo();
        arrow_ = LoadCursorW(nullptr, IDC_ARROW);
        hand_ = LoadCursorW(nullptr, IDC_HAND);
        cross_ = LoadCursorW(nullptr, IDC_CROSS);

        WNDCLASSEXW cls{};
        cls.cbSize = sizeof(cls);
        cls.style = CS_HREDRAW | CS_VREDRAW;
        cls.lpfnWndProc = &route;
        cls.hInstance = instance;
        cls.hCursor = arrow_;
        cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_ANTPRINT));
        cls.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_ANTPRINT), IMAGE_ICON,
                                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                    LR_SHARED));
        cls.lpszClassName = kWindowClass;
        if (!RegisterClassExW(&cls)) return false;

        const UINT systemDpi = GetDpiForSystem();
        RECT preferred{0, 0, MulDiv(1096, systemDpi, 96), MulDiv(728, systemDpi, 96)};
        AdjustWindowRectExForDpi(&preferred, kWindowStyle, FALSE, kWindowExStyle, systemDpi);
        int width = preferred.right - preferred.left;
        int height = preferred.bottom - preferred.top;
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
        RECT work{};
        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
            width = std::min(width, static_cast<int>(work.right - work.left));
            height = std::min(height, static_cast<int>(work.bottom - work.top));
            x = work.left + (work.right - work.left - width) / 2;
            y = work.top + (work.bottom - work.top - height) / 2;
        }

        if (!CreateWindowExW(kWindowExStyle, kWindowClass, L"AntPrint", kWindowStyle, x, y, width, height,
                             nullptr, nullptr, instance, this)) return false;

        const BOOL dark = TRUE;
        if (FAILED(DwmSetWindowAttribute(window_, 20, &dark, sizeof(dark)))) {
            DwmSetWindowAttribute(window_, 19, &dark, sizeof(dark));
        }
        DragAcceptFiles(window_, TRUE);
        if (!startupImage.empty()) load_image(startupImage);
        update_layout();
        lastTick_ = Clock::now();
        ShowWindow(window_, show);
        UpdateWindow(window_);
        return true;
    }

    int run() {
        FrameWait wait;
        auto nextFrame = Clock::now();
        MSG msg{};
        for (;;) {
            // A busy mouse queue must not starve the simulation or painting (WM_TIMER/WM_PAINT are low priority).
            for (int i = 0; i < 64 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
                if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                if (Clock::now() >= nextFrame) break;
            }

            const auto now = Clock::now();
            if (now >= nextFrame) {
                step(now);
                if (!minimized_ && dirty_) render();
                nextFrame = now + kFrameInterval;
            }

            auto deadline = Clock::time_point::max();
            if (!minimized_) {
                if (dirty_ || animating()) deadline = nextFrame;
                if (!notice_.empty()) deadline = std::min(deadline, std::max(nextFrame, noticeUntil_));
            }
            if (!wait.until(deadline)) return 3;
        }
    }

private:
    static LRESULT CALLBACK route(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            self->window_ = hwnd;
            self->dpi_ = GetDpiForWindow(hwnd);
            if (!self->dpi_) self->dpi_ = 96;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return self ? self->on_message(message, wparam, lparam) : DefWindowProcW(hwnd, message, wparam, lparam);
    }

    LRESULT on_message(UINT message, WPARAM wparam, LPARAM lparam) {
        switch (message) {
            case WM_PAINT: paint(); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_SIZE: {
                const bool minimized = wparam == SIZE_MINIMIZED;
                if (minimized_ != minimized) lastTick_ = Clock::now();
                minimized_ = minimized;
                if (minimized_) return 0;
                view_.resize(LOWORD(lparam), HIWORD(lparam));
                update_layout();
                refresh();
                return 0;
            }
            case WM_GETMINMAXINFO: {
                auto* minmax = reinterpret_cast<MINMAXINFO*>(lparam);
                RECT minimum{0, 0, MulDiv(kMinimumWidth, dpi_, 96), MulDiv(kMinimumHeight, dpi_, 96)};
                AdjustWindowRectExForDpi(&minimum, kWindowStyle, FALSE, kWindowExStyle, dpi_);
                minmax->ptMinTrackSize.x = minimum.right - minimum.left;
                minmax->ptMinTrackSize.y = minimum.bottom - minimum.top;
                return 0;
            }
            case WM_DPICHANGED: {
                dpi_ = HIWORD(wparam);
                const auto& proposed = *reinterpret_cast<const RECT*>(lparam);
                SetWindowPos(window_, nullptr, proposed.left, proposed.top, proposed.right - proposed.left,
                             proposed.bottom - proposed.top, SWP_NOZORDER | SWP_NOACTIVATE);
                update_layout();
                refresh();
                return 0;
            }
            case WM_MOUSEMOVE: mouse_move(mouse_point(lparam)); return 0;
            case WM_MOUSELEAVE:
                tracking_ = false;
                if (!erasing_) cursor_ = kOutside;
                hot_ = Button::None;
                sliderHot_ = false;
                refresh();
                return 0;
            case WM_LBUTTONDOWN: mouse_down(mouse_point(lparam)); return 0;
            case WM_LBUTTONUP: mouse_up(mouse_point(lparam)); return 0;
            case WM_CAPTURECHANGED:
                pressed_ = Button::None;
                erasing_ = false;
                resizing_ = false;
                refresh();
                return 0;
            case WM_CANCELMODE:
                if (GetCapture() == window_) ReleaseCapture();
                return 0;
            case WM_SETCURSOR:
                if (LOWORD(lparam) == HTCLIENT) {
                    POINT cursor{};
                    if (GetCursorPos(&cursor) && ScreenToClient(window_, &cursor)) {
                        set_cursor({to_dip(cursor.x), to_dip(cursor.y)});
                        return TRUE;
                    }
                }
                break;
            case WM_KEYDOWN:
                if (!(lparam & (1LL << 30)) && key_down(wparam)) return 0;
                break;
            case WM_DROPFILES: read_drop(reinterpret_cast<HDROP>(wparam)); return 0;
            case WM_DESTROY:
                minimized_ = true;
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(window_, message, wparam, lparam);
    }

    [[nodiscard]] float to_dip(LONG value) const noexcept {
        return static_cast<float>(value) * 96.0f / static_cast<float>(dpi_);
    }

    [[nodiscard]] Point mouse_point(LPARAM pos) const noexcept {
        return {to_dip(GET_X_LPARAM(pos)), to_dip(GET_Y_LPARAM(pos))};
    }

    void update_layout() {
        if (!window_ || minimized_) return;
        RECT rect{};
        GetClientRect(window_, &rect);
        layout_ = Layout::make(to_dip(rect.right), to_dip(rect.bottom), colony_);
    }

    void refresh() noexcept { dirty_ = true; }

    void paint() {
        PAINTSTRUCT paint{};
        BeginPaint(window_, &paint);
        if (!minimized_) render(paint.hdc);
        EndPaint(window_, &paint);
    }

    void render(HDC paintDC = nullptr) {
        dirty_ = false;
        const int edge = resizing_ ? previewResolution_ : resolution_;
        const auto scene = Scene{colony_, source_, notice_, image_.original, fit_image(image_.original, edge),
            speedIndex_, edge, paused_, demo_, erasing_, resizing_, sliderHot_, noticeOk_, cursor_, hot_, pressed_};
        if (!view_.draw(window_, static_cast<float>(dpi_), layout_, scene)) {
            const HDC dc = paintDC ? paintDC : GetDC(window_);
            if (!dc) return;
            RECT rect{};
            GetClientRect(window_, &rect);
            SetDCBrushColor(dc, RGB(16, 22, 20));
            FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(240, 244, 236));
            DrawTextW(dc, L"Не удалось запустить отрисовку Direct2D.", -1, &rect,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (!paintDC) ReleaseDC(window_, dc);
        }
    }

    bool animating() const noexcept {
        return !paused_ && !opening_ && (!colony_.finished() || colony_.elapsed() - colony_.last_placement() < 0.21f ||
            std::any_of(colony_.workers().begin(), colony_.workers().end(), [](const Worker& worker) {
                return worker.state != WorkerState::Idle;
            }));
    }

    void step(Clock::time_point now) {
        const float seconds = std::chrono::duration<float>(now - lastTick_).count();
        lastTick_ = now;
        if (minimized_) return;

        if (!notice_.empty() && now >= noticeUntil_) {
            notice_.clear();
            refresh();
        }
        if (animating()) {
            colony_.tick(std::clamp(seconds, 0.0f, 0.06f) * kSpeeds[speedIndex_]);
            refresh();
        }
    }

    void set_cursor(Point p) const {
        const bool clickable = layout_.hit(p) != Button::None || layout_.over_resolution(p);
        SetCursor(clickable ? hand_ : layout_.over_mosaic(p) ? cross_ : arrow_);
    }

    void mouse_move(Point p) {
        if (!tracking_) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window_, 0};
            tracking_ = TrackMouseEvent(&track) != FALSE;
        }
        if (p.x == cursor_.x && p.y == cursor_.y) return;
        if (resizing_) {
            const int next = layout_.resolution_at(p);
            if (next != previewResolution_) {
                previewResolution_ = next;
                refresh();
            }
            cursor_ = p;
            return;
        }
        const auto hot = layout_.hit(p);
        const bool slider = layout_.over_resolution(p);
        const bool changed = erasing_ && colony_.erase_stroke(layout_.to_world(cursor_), layout_.to_world(p), layout_.brush_radius());
        const bool redraw = changed || layout_.over_mosaic(p) || layout_.over_mosaic(cursor_) || hot != hot_ || slider != sliderHot_;
        cursor_ = p;
        hot_ = hot;
        sliderHot_ = slider;
        if (redraw) refresh();
    }

    void mouse_down(Point p) {
        cursor_ = p;
        sliderHot_ = layout_.over_resolution(p);
        if (sliderHot_) {
            resizing_ = true;
            erasing_ = false;
            pressed_ = hot_ = Button::None;
            previewResolution_ = layout_.resolution_at(p);
            SetCapture(window_);
            refresh();
            return;
        }
        pressed_ = hot_ = layout_.hit(p);
        erasing_ = pressed_ == Button::None && layout_.over_mosaic(p);
        if (erasing_) colony_.erase_at(layout_.to_world(p), layout_.brush_radius());
        if (erasing_ || pressed_ != Button::None) SetCapture(window_);
        refresh();
    }

    void mouse_up(Point p) {
        if (resizing_) {
            resizing_ = false;
            cursor_ = p;
            sliderHot_ = layout_.over_resolution(p);
            hot_ = layout_.hit(p);
            if (GetCapture() == window_) ReleaseCapture();
            change_resolution(layout_.resolution_at(p));
            refresh();
            return;
        }
        const auto action = pressed_;
        mouse_move(p);
        pressed_ = Button::None;
        erasing_ = false;
        if (GetCapture() == window_) ReleaseCapture();
        if (action != Button::None && action == hot_) activate(action);
        refresh();
    }

    bool key_down(WPARAM key) {
        if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
            if (key == 'O') { activate(Button::Open); return true; }
            if (key == 'S') { activate(Button::Save); return true; }
            return false;
        }
        switch (key) {
            case VK_SPACE: activate(Button::Pause); return true;
            case 'R': activate(Button::Restart); return true;
            case 'D': activate(Button::Demo); return true;
            case '1': activate(Button::Slow); return true;
            case '2': activate(Button::Normal); return true;
            case '3': activate(Button::Fast); return true;
            case '4': activate(Button::Turbo); return true;
            case VK_ADD:
            case VK_OEM_PLUS: change_resolution(resolution_ + 1); return true;
            case VK_SUBTRACT:
            case VK_OEM_MINUS: change_resolution(resolution_ - 1); return true;
            case VK_ESCAPE: notice_.clear(); refresh(); return true;
            default: return false;
        }
    }

    void activate(Button action) {
        switch (action) {
            case Button::Open: open_file(); break;
            case Button::Save: save_file(); break;
            case Button::Demo: show_demo(); break;
            case Button::Restart: colony_.restart(); paused_ = false; notice_.clear(); lastTick_ = Clock::now(); break;
            case Button::Pause: paused_ = !paused_; lastTick_ = Clock::now(); break;
            case Button::Slow: speedIndex_ = 0; break;
            case Button::Normal: speedIndex_ = 1; break;
            case Button::Fast: speedIndex_ = 2; break;
            case Button::Turbo: speedIndex_ = 3; break;
            default: break;
        }
        refresh();
    }

    void show_demo() {
        auto demo = demo_mosaic();
        const ImageSize size{demo.width, demo.height};
        set_image({size, size, std::move(demo.pixels)}, L"Лунный кот", true);
    }

    void load_image(const std::wstring& path) {
        ImageSource source;
        const auto error = read_image(imaging_, path, source);
        if (error != ImageError::None) {
            warn(error_message(error));
            return;
        }
        const auto separator = path.find_last_of(L"\\/");
        const auto name = separator == std::wstring::npos ? path : path.substr(separator + 1);
        set_image(std::move(source), name, false);
    }

    void set_image(ImageSource source, std::wstring name, bool demo) {
        int edge = resolution_;
        auto mosaic = sample_image(source, edge);
        if (!mosaic.valid() && edge != kMaxResolution) {
            edge = kMaxResolution;
            mosaic = sample_image(source, edge);
        }
        if (!colony_.set_mosaic(std::move(mosaic))) {
            warn(L"В картинке слишком мало видимых пикселей для мозаики.");
            return;
        }
        image_ = std::move(source);
        source_ = std::move(name);
        demo_ = demo;
        resolution_ = edge;
        paused_ = false;
        notice_.clear();
        lastTick_ = Clock::now();
        update_layout();
        refresh();
    }

    void change_resolution(int edge) {
        edge = std::clamp(edge, kMinResolution, kMaxResolution);
        if (edge == resolution_) return;
        if (!colony_.set_mosaic(sample_image(image_, edge))) {
            warn(L"На этом размере нет видимых плиток. Попробуйте увеличить размер.");
            return;
        }
        resolution_ = edge;
        notice_.clear();
        lastTick_ = Clock::now();
        update_layout();
        refresh();
    }

    HRESULT show_dialog(IFileDialog& dialog) {
        opening_ = true;
        const HRESULT result = dialog.Show(window_);
        opening_ = false;
        lastTick_ = Clock::now();
        return result;
    }

    static std::wstring selected_path(IFileDialog& dialog) {
        ComPtr<IShellItem> item;
        PWSTR path{};
        if (FAILED(dialog.GetResult(item.put())) ||
            FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return {};
        std::wstring selected(path);
        CoTaskMemFree(path);
        return selected;
    }

    void open_file() {
        if (opening_) return;
        ComPtr<IFileOpenDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                    reinterpret_cast<void**>(dialog.put())))) {
            warn(L"Не удалось открыть выбор файла. Можно перетащить картинку в окно.");
            return;
        }
        constexpr COMDLG_FILTERSPEC filters[]{{L"Изображения PNG и JPG", L"*.png;*.jpg;*.jpeg"},
                                               {L"PNG", L"*.png"}, {L"JPEG", L"*.jpg;*.jpeg"}};
        DWORD options{};
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
        }
        dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
        dialog->SetTitle(L"Что будут печатать муравьи?");

        const HRESULT picked = show_dialog(*dialog.get());
        if (picked == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
        const auto selected = SUCCEEDED(picked) ? selected_path(*dialog.get()) : std::wstring{};
        if (!selected.empty()) load_image(selected);
        else warn(L"Не удалось получить путь к картинке.");
    }

    void save_file() {
        if (opening_ || !colony_.total()) return;
        ComPtr<IFileSaveDialog> dialog;
        if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileSaveDialog,
                                    reinterpret_cast<void**>(dialog.put())))) {
            warn(L"Не удалось открыть окно сохранения.");
            return;
        }
        constexpr COMDLG_FILTERSPEC filter{L"Пиксельная картинка PNG", L"*.png"};
        DWORD options{};
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                               FOS_STRICTFILETYPES | FOS_NOCHANGEDIR);
        }
        dialog->SetFileTypes(1, &filter);
        dialog->SetDefaultExtension(L"png");
        dialog->SetTitle(L"Сохранить пиксельную картинку");
        const auto extension = source_.find_last_of(L'.');
        const auto stem = demo_ ? std::wstring(L"AntPrint") : source_.substr(0, extension ? extension : source_.size());
        const auto w = std::to_wstring(colony_.width()), h = std::to_wstring(colony_.height());
        const auto suggested = stem.substr(0, 180) + L"-" + w + L"x" + h + L".png";
        dialog->SetFileName(suggested.c_str());
        const HRESULT picked = show_dialog(*dialog.get());
        if (picked == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
        const auto selected = SUCCEEDED(picked) ? selected_path(*dialog.get()) : std::wstring{};
        if (selected.empty() || !save_png(imaging_, selected, colony_.mosaic())) {
            warn(L"Не удалось сохранить PNG. Проверьте путь и попробуйте снова.");
            return;
        }
        notify(L"PNG сохранён · " + w + L" × " + h, true);
    }

    void read_drop(HDROP drop) {
        const UINT size = DragQueryFileW(drop, 0, nullptr, 0);
        std::wstring path;
        if (size > 0) {
            path.resize(size + 1);
            path.resize(DragQueryFileW(drop, 0, path.data(), size + 1));
        }
        DragFinish(drop);
        if (!path.empty()) load_image(path);
    }

    void warn(std::wstring_view message) {
        notify(message, false);
    }

    void notify(std::wstring_view message, bool ok) {
        notice_ = message;
        noticeOk_ = ok;
        noticeUntil_ = Clock::now() + std::chrono::seconds(6);
        refresh();
    }

    IWICImagingFactory* imaging_;
    HWND window_{};
    HCURSOR arrow_{}, hand_{}, cross_{};
    UINT dpi_{96};
    View view_;
    Colony colony_;
    ImageSource image_;
    Layout layout_;
    std::wstring source_, notice_;
    Clock::time_point noticeUntil_{}, lastTick_{};
    int speedIndex_{1};
    int resolution_{kDefaultResolution}, previewResolution_{kDefaultResolution};
    bool demo_{true}, paused_{}, erasing_{}, tracking_{}, opening_{};
    bool resizing_{}, sliderHot_{}, noticeOk_{};
    bool minimized_{}, dirty_{true};
    Point cursor_{kOutside};
    Button hot_{}, pressed_{};
};

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

} // namespace
} // namespace antprint

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show) {
    using namespace antprint;

    int count{};
    LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count);
    const bool testing = args && count >= 2 && std::wstring_view(args[1]) == L"--self-test";
    const Apartment apartment;
    ComPtr<IWICImagingFactory> imaging;
    if (FAILED(apartment.result) || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_IWICImagingFactory, reinterpret_cast<void**>(imaging.put())))) {
        if (args) LocalFree(args);
        if (!testing) MessageBoxW(nullptr, L"Не удалось инициализировать компоненты Windows.", L"AntPrint", MB_ICONERROR);
        return 1;
    }
    if (testing) {
        const int code = self_test(imaging.get(), {args + 2, static_cast<std::size_t>(count - 2)});
        LocalFree(args);
        return code;
    }
    const std::wstring startupImage = args && count >= 2 ? args[1] : L"";
    if (args) LocalFree(args);

    App app(imaging.get());
    if (!app.create(instance, show, startupImage)) {
        MessageBoxW(nullptr, L"Не удалось создать окно AntPrint.", L"AntPrint", MB_ICONERROR);
        return 2;
    }
    return app.run();
}
