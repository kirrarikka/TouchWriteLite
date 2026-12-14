#include "overlay.h"

#include <objidl.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <shellscalingapi.h>

#include "settings.h"

namespace {
constexpr int kBaseWidth = 385;
constexpr int kBaseHeight = 238;
constexpr wchar_t kDragClass[] = L"TouchWriteLite.OverlayDrag";
constexpr int kDragAreaHeight = 22;

void DrawTextLine(HDC dc, std::wstring_view text, RECT rect, HFONT font, COLORREF color, UINT format) {
    if (!font) return;
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    RECT copy = rect;
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &copy, format | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

bool IsHighContrastEnabled() {
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool IsDarkAppTheme() {
    DWORD lightTheme = 1;
    DWORD size = sizeof(lightTheme);
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr,
                         reinterpret_cast<LPBYTE>(&lightTheme), &size);
        RegCloseKey(key);
    }
    return lightTheme == 0;
}

int CALLBACK FontFoundProc(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lParam) {
    *reinterpret_cast<bool*>(lParam) = true;
    return 0;
}

bool FontFamilyExists(const wchar_t* family) {
    HDC dc = GetDC(nullptr);
    if (!dc) return false;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    wcsncpy_s(lf.lfFaceName, family, _TRUNCATE);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, FontFoundProc, reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(nullptr, dc);
    return found;
}

COLORREF BlendColor(COLORREF from, COLORREF to, int percent) {
    const int amount = std::clamp(percent, 0, 100);
    const auto mix = [amount](BYTE a, BYTE b) {
        return static_cast<BYTE>((static_cast<int>(a) * (100 - amount) +
                                  static_cast<int>(b) * amount + 50) / 100);
    };
    return RGB(mix(GetRValue(from), GetRValue(to)),
               mix(GetGValue(from), GetGValue(to)),
               mix(GetBValue(from), GetBValue(to)));
}

Gdiplus::Color VectorColor(COLORREF color, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
}

void ConfigureVectorGraphics(Gdiplus::Graphics& graphics) {
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    graphics.SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);
    graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
}

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, float radius) {
    const float limited = std::clamp(radius, 0.0f, std::min(rect.Width, rect.Height) / 2.0f);
    if (limited <= 0.01f) {
        path.AddRectangle(rect);
        return;
    }
    const float diameter = limited * 2.0f;
    path.StartFigure();
    path.AddArc(rect.X, rect.Y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(rect.GetRight() - diameter, rect.Y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(rect.GetRight() - diameter, rect.GetBottom() - diameter,
                diameter, diameter, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundedRect(HDC dc, RECT rect, int radius, COLORREF fill,
                     COLORREF border, int borderWidth = 1) {
    if (!dc || rect.right <= rect.left || rect.bottom <= rect.top) return;
    Gdiplus::Graphics graphics(dc);
    if (graphics.GetLastStatus() != Gdiplus::Ok) {
        HBRUSH brush = CreateSolidBrush(fill);
        HPEN pen = borderWidth > 0 ? CreatePen(PS_SOLID, std::max(1, borderWidth), border)
                                   : static_cast<HPEN>(GetStockObject(NULL_PEN));
        HGDIOBJ oldBrush = SelectObject(dc, brush);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        const int diameter = std::max(0, radius) * 2;
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, diameter, diameter);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        if (borderWidth > 0) DeleteObject(pen);
        DeleteObject(brush);
        return;
    }

    ConfigureVectorGraphics(graphics);
    Gdiplus::GraphicsPath path;
    const Gdiplus::RectF bounds(static_cast<float>(rect.left), static_cast<float>(rect.top),
                                static_cast<float>(rect.right - rect.left),
                                static_cast<float>(rect.bottom - rect.top));
    AddRoundedRectPath(path, bounds, static_cast<float>(radius));
    Gdiplus::SolidBrush fillBrush(VectorColor(fill));
    graphics.FillPath(&fillBrush, &path);
    if (borderWidth > 0) {
        Gdiplus::Pen borderPen(VectorColor(border), static_cast<float>(std::max(1, borderWidth)));
        borderPen.SetAlignment(Gdiplus::PenAlignmentInset);
        graphics.DrawPath(&borderPen, &path);
    }
}

void FillCircle(HDC dc, int centerX, int centerY, int radius, COLORREF fill, BYTE alpha = 255) {
    if (!dc || radius <= 0) return;
    Gdiplus::Graphics graphics(dc);
    if (graphics.GetLastStatus() != Gdiplus::Ok) {
        HBRUSH brush = CreateSolidBrush(fill);
        HPEN pen = static_cast<HPEN>(GetStockObject(NULL_PEN));
        HGDIOBJ oldBrush = SelectObject(dc, brush);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        Ellipse(dc, centerX - radius, centerY - radius, centerX + radius + 1, centerY + radius + 1);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        DeleteObject(brush);
        return;
    }
    ConfigureVectorGraphics(graphics);
    Gdiplus::SolidBrush brush(VectorColor(fill, alpha));
    const float diameter = static_cast<float>(radius * 2 + 1);
    graphics.FillEllipse(&brush, static_cast<float>(centerX - radius),
                         static_cast<float>(centerY - radius), diameter, diameter);
}

std::wstring CompactTargetLabel(std::wstring_view label) {
    constexpr std::wstring_view prefix = L"目标：";
    if (label.starts_with(prefix)) label.remove_prefix(prefix.size());
    return label.empty() ? L"未选中" : std::wstring(label);
}

std::wstring FriendlyStatus(std::wstring_view status) {
    if (status.empty() || status == L"手写模式" || status == L"书写中" ||
        status == L"触控板原始输入已连接") {
        return {};
    }
    if (status == L"请先点击输入框") return L"请先选择输入框";
    if (status == L"在触控板上书写一个汉字") return L"在触控板上书写";
    if (status == L"已识别，按空格立即确认") return L"已识别，按空格上屏";
    if (status == L"已输入，继续书写") return L"已输入 · 继续书写";
    if (status == L"没有识别出文字，请重写") return L"未识别，请重写";
    if (status == L"上屏失败，请点击输入框后按空格重试") return L"上屏失败，请选择输入框后重试";
    return std::wstring(status);
}

std::wstring ShortCountdown(std::wstring_view status) {
    constexpr std::wstring_view prefix = L"已识别，";
    if (!status.starts_with(prefix)) return {};
    const size_t second = status.find(L" 秒", prefix.size());
    if (second == std::wstring_view::npos) return {};
    return std::wstring(status.substr(prefix.size(), second - prefix.size() + 1)) + L"秒后自动输入";
}
}

Overlay::~Overlay() {
    Destroy();
}

bool Overlay::Create(std::wstring* error) {
    if (hwnd_) return true;
    HINSTANCE instance = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kOverlayClass;
    wc.style = 0;
    if (!GetClassInfoExW(instance, kOverlayClass, &wc)) {
        if (!RegisterClassExW(&wc)) {
            if (error) *error = L"创建手写面板窗口类失败：" + FormatError(GetLastError());
            return false;
        }
    }

    WNDCLASSEXW dragClass{};
    dragClass.cbSize = sizeof(dragClass);
    dragClass.lpfnWndProc = DragWindowProc;
    dragClass.hInstance = instance;
    dragClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    dragClass.lpszClassName = kDragClass;
    dragClass.style = 0;
    if (!GetClassInfoExW(instance, kDragClass, &dragClass)) {
        if (!RegisterClassExW(&dragClass)) {
            if (error) *error = L"创建面板拖动柄失败：" + FormatError(GetLastError());
            return false;
        }
    }

    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                            kOverlayClass, kAppName, WS_POPUP,
                            0, 0, kBaseWidth, kBaseHeight, nullptr, nullptr, instance, this);
    if (!hwnd_) {
        if (error) *error = L"创建手写面板失败：" + FormatError(GetLastError());
        return false;
    }
    SetLayeredWindowAttributes(hwnd_, 0, PanelAlpha(), LWA_ALPHA);
    RefreshTheme();

    dragHwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
                                kDragClass, L"", WS_POPUP,
                                0, 0, 1, 1, nullptr, nullptr, instance, this);
    if (!dragHwnd_) {
        if (error) *error = L"创建面板拖动柄失败：" + FormatError(GetLastError());
        Destroy();
        return false;
    }
    SetLayeredWindowAttributes(dragHwnd_, 0, DragAlpha(), LWA_ALPHA);

    Gdiplus::GdiplusStartupInput gdiplusInput;
    if (Gdiplus::GdiplusStartup(&gdiplusToken_, &gdiplusInput, nullptr) != Gdiplus::Ok) {
        gdiplusToken_ = 0;
        if (error) *error = L"无法初始化矢量渲染引擎。";
        Destroy();
        return false;
    }
    return true;
}

void Overlay::Destroy() {
    ReleaseBackBuffer();
    if (dragHwnd_) {
        DestroyWindow(dragHwnd_);
        dragHwnd_ = nullptr;
    }
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (titleFont_) DeleteObject(titleFont_);
    if (targetFont_) DeleteObject(targetFont_);
    if (candidateFont_) DeleteObject(candidateFont_);
    if (bodyFont_) DeleteObject(bodyFont_);
    if (hintFont_) DeleteObject(hintFont_);
    titleFont_ = targetFont_ = candidateFont_ = bodyFont_ = hintFont_ = nullptr;
    if (gdiplusToken_) {
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusToken_ = 0;
    }
    previewMode_ = false;
    dragging_ = false;
}

void Overlay::Show() {
    if (!hwnd_ || !dragHwnd_) return;
    previewMode_ = false;
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE,
                      GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    RefreshTheme();
    PositionWindow();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    ShowWindow(dragHwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(dragHwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, FALSE);
    InvalidateRect(dragHwnd_, nullptr, FALSE);
}

void Overlay::ShowPreview() {
    if (!hwnd_) return;
    previewMode_ = true;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
    RefreshTheme();
    PositionWindow();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    if (dragHwnd_) ShowWindow(dragHwnd_, SW_HIDE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Overlay::Hide() {
    if (dragHwnd_) ShowWindow(dragHwnd_, SW_HIDE);
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

void Overlay::Update(OverlayView view) {
    strokes_ = std::move(view.strokes);
    candidates_ = std::move(view.candidates);
    status_ = std::move(view.status);
    targetLabel_ = std::move(view.targetLabel);
    targetReady_ = view.targetReady;
    antiMistouchLocked_ = view.antiMistouchLocked;
    statusDot_ = view.statusDot;
    busy_ = view.busy;
    touchpadAspect_ = std::clamp(view.touchpadAspect, 1.0, 4.0);
    cursor_ = view.cursor;
    fingerCursors_ = std::move(view.fingerCursors);
    rawSampleCount_ = view.rawSampleCount;
    lastRawSampleTick_ = view.lastRawSampleTick;
    panelShownTick_ = view.panelShownTick;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Overlay::SetAppearance(int scalePercent, int transparencyPercent, int cornerRadius,
                            int pointerSizePercent, int pointerTransparencyPercent) {
    const int nextScale = std::clamp(scalePercent, kMinPanelScalePercent, kMaxPanelScalePercent);
    const int nextTransparency = std::clamp(transparencyPercent, kMinPanelTransparencyPercent,
                                            kMaxPanelTransparencyPercent);
    const int nextCornerRadius = std::clamp(cornerRadius, kMinPanelCornerRadius, kMaxPanelCornerRadius);
    const int nextPointerSize = std::clamp(pointerSizePercent, kMinPointerSizePercent,
                                           kMaxPointerSizePercent);
    const int nextPointerTransparency = std::clamp(pointerTransparencyPercent,
                                                   kMinPointerTransparencyPercent,
                                                   kMaxPointerTransparencyPercent);
    const bool scaleChanged = nextScale != panelScalePercent_;
    const bool transparencyChanged = nextTransparency != panelTransparencyPercent_;
    const bool cornerChanged = nextCornerRadius != panelCornerRadius_;
    const bool pointerChanged = nextPointerSize != pointerSizePercent_ ||
                                nextPointerTransparency != pointerTransparencyPercent_;

    panelScalePercent_ = nextScale;
    panelTransparencyPercent_ = nextTransparency;
    panelCornerRadius_ = nextCornerRadius;
    pointerSizePercent_ = nextPointerSize;
    pointerTransparencyPercent_ = nextPointerTransparency;
    if (!hwnd_ || (!scaleChanged && !transparencyChanged && !cornerChanged && !pointerChanged)) return;

    if (transparencyChanged) {
        SetLayeredWindowAttributes(hwnd_, 0, PanelAlpha(), LWA_ALPHA);
        if (dragHwnd_) SetLayeredWindowAttributes(dragHwnd_, 0, DragAlpha(), LWA_ALPHA);
    }

    // Resize only when geometry changed. Changing alpha alone must not move or rebuild the window.
    if (scaleChanged) {
        PositionWindow();
    } else if (cornerChanged) {
        ApplyWindowRegion();
        if (!previewMode_) {
            RECT panel{};
            if (GetWindowRect(hwnd_, &panel)) {
                PositionDragHandle(panel.left, panel.top, panel.right - panel.left,
                                   panel.bottom - panel.top);
            }
        }
    }

    InvalidateRect(hwnd_, nullptr, FALSE);
    if (dragHwnd_ && !previewMode_) InvalidateRect(dragHwnd_, nullptr, FALSE);
}

void Overlay::SetThemeMode(ThemeMode mode) {
    themeMode_ = mode;
    themeReady_ = false;
    RefreshTheme();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (dragHwnd_) InvalidateRect(dragHwnd_, nullptr, FALSE);
}
BYTE Overlay::PanelAlpha() const {
    const int alpha = static_cast<int>(std::lround(255.0 * (100 - panelTransparencyPercent_) / 100.0));
    return static_cast<BYTE>(std::clamp(alpha, 0, 255));
}

BYTE Overlay::DragAlpha() const {
    // The drag strip is intentionally invisible; alpha 1 still keeps it mouse-hittable.
    return 1;
}

int Overlay::Scale(int value) const {
    return std::max(1, static_cast<int>(std::lround(value * layoutScale_)));
}

void Overlay::EnsureBackBuffer(HDC source, int width, int height) {
    if (!source || width <= 0 || height <= 0) return;
    if (!backBufferDc_) backBufferDc_ = CreateCompatibleDC(source);
    if (!backBufferDc_) return;
    if (backBufferBitmap_ && backBufferWidth_ == width && backBufferHeight_ == height) return;

    if (backBufferBitmap_) {
        SelectObject(backBufferDc_, backBufferOriginalBitmap_);
        DeleteObject(backBufferBitmap_);
        backBufferBitmap_ = nullptr;
        backBufferOriginalBitmap_ = nullptr;
    }
    // Render vectors directly at the physical pixel size of the window. This avoids
    // the soft, resampled look caused by drawing into a fixed supersampled bitmap.
    HBITMAP bitmap = CreateCompatibleBitmap(source, width, height);
    if (!bitmap) return;
    HGDIOBJ original = SelectObject(backBufferDc_, bitmap);
    if (!original || original == HGDI_ERROR) {
        DeleteObject(bitmap);
        return;
    }
    backBufferBitmap_ = bitmap;
    backBufferOriginalBitmap_ = original;
    backBufferWidth_ = width;
    backBufferHeight_ = height;
}

void Overlay::ReleaseBackBuffer() {
    if (backBufferDc_) {
        if (backBufferBitmap_) SelectObject(backBufferDc_, backBufferOriginalBitmap_);
        if (backBufferBitmap_) DeleteObject(backBufferBitmap_);
        DeleteDC(backBufferDc_);
    }
    backBufferDc_ = nullptr;
    backBufferBitmap_ = nullptr;
    backBufferOriginalBitmap_ = nullptr;
    backBufferWidth_ = 0;
    backBufferHeight_ = 0;
}
void Overlay::RefreshTheme() {
    highContrast_ = IsHighContrastEnabled();
    darkTheme_ = !highContrast_ &&
                  (themeMode_ == ThemeMode::dark ||
                   (themeMode_ == ThemeMode::system && IsDarkAppTheme()));
    if (highContrast_) {
        theme_.window = GetSysColor(COLOR_WINDOW);
        theme_.surface = GetSysColor(COLOR_WINDOW);
        theme_.surfaceMuted = GetSysColor(COLOR_WINDOW);
        theme_.border = GetSysColor(COLOR_WINDOWFRAME);
        theme_.text = GetSysColor(COLOR_WINDOWTEXT);
        theme_.secondary = GetSysColor(COLOR_WINDOWTEXT);
        theme_.muted = GetSysColor(COLOR_GRAYTEXT);
        theme_.accent = GetSysColor(COLOR_HIGHLIGHT);
        theme_.accentText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        theme_.success = GetSysColor(COLOR_WINDOWTEXT);
        theme_.warning = GetSysColor(COLOR_HIGHLIGHT);
        theme_.danger = GetSysColor(COLOR_HIGHLIGHT);
        theme_.ink = GetSysColor(COLOR_WINDOWTEXT);
        theme_.dragFill = GetSysColor(COLOR_BTNFACE);
        theme_.dragBorder = GetSysColor(COLOR_BTNSHADOW);
        theme_.dragText = GetSysColor(COLOR_BTNTEXT);
    } else if (darkTheme_) {
        theme_.window = RGB(30, 31, 34);
        theme_.surface = RGB(39, 40, 44);
        theme_.surfaceMuted = RGB(46, 48, 53);
        theme_.border = RGB(59, 62, 68);
        theme_.text = RGB(243, 244, 247);
        theme_.secondary = RGB(184, 188, 195);
        theme_.muted = RGB(135, 140, 149);
        theme_.accent = RGB(105, 169, 255);
        theme_.accentText = RGB(8, 22, 40);
        theme_.success = RGB(94, 205, 142);
        theme_.warning = RGB(255, 184, 92);
        theme_.danger = RGB(255, 111, 111);
        theme_.ink = RGB(241, 243, 247);
        theme_.dragFill = RGB(46, 48, 53);
        theme_.dragBorder = RGB(72, 75, 82);
        theme_.dragText = RGB(225, 225, 225);
    } else {
        theme_.window = RGB(246, 247, 249);
        theme_.surface = RGB(255, 255, 255);
        theme_.surfaceMuted = RGB(241, 243, 246);
        theme_.border = RGB(222, 225, 230);
        theme_.text = RGB(28, 30, 34);
        theme_.secondary = RGB(98, 102, 110);
        theme_.muted = RGB(131, 136, 144);
        theme_.accent = RGB(0, 95, 184);
        theme_.accentText = RGB(255, 255, 255);
        theme_.success = RGB(18, 130, 78);
        theme_.warning = RGB(166, 88, 0);
        theme_.danger = RGB(196, 43, 28);
        theme_.ink = RGB(20, 22, 26);
        theme_.dragFill = RGB(250, 250, 250);
        theme_.dragBorder = RGB(211, 211, 211);
        theme_.dragText = RGB(70, 70, 70);
    }
    themeReady_ = true;
    BOOL dark = darkTheme_ ? TRUE : FALSE;
    if (hwnd_) {
        DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    }
    if (dragHwnd_) DwmSetWindowAttribute(dragHwnd_, 20, &dark, sizeof(dark));
}
void Overlay::EnsureFonts() {
    if (titleFont_) return;
    const int dpi = std::max(48, static_cast<int>(std::lround(96.0 * layoutScale_)));
    const wchar_t* family = FontFamilyExists(L"Microsoft YaHei UI")
        ? L"Microsoft YaHei UI"
        : (FontFamilyExists(L"Microsoft YaHei") ? L"Microsoft YaHei" : L"Segoe UI");
    titleFont_ = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    targetFont_ = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    candidateFont_ = CreateFontW(-MulDiv(15, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    bodyFont_ = CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
    hintFont_ = CreateFontW(-MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family);
}
void Overlay::PositionWindow() {
    if (!hwnd_) return;
    dpi_ = GetDpiForWindow(hwnd_);
    if (!dpi_) dpi_ = 96;

    RECT current{};
    const bool keepPreviewCenter = previewMode_ && IsWindowVisible(hwnd_) &&
                                   GetWindowRect(hwnd_, &current);
    POINT anchor{};
    if (keepPreviewCenter) {
        anchor = POINT{(current.left + current.right) / 2, (current.top + current.bottom) / 2};
    } else if (hasCustomPosition_) {
        anchor = customPosition_;
    } else {
        GetCursorPos(&anchor);
    }

    HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    RECT work = info.rcWork;
    UINT monitorDpiX = 96;
    UINT monitorDpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &monitorDpiX, &monitorDpiY)) && monitorDpiX) {
        dpi_ = monitorDpiX;
    }

    const double dpiScale = static_cast<double>(dpi_) / 96.0;
    const double requestedScale = panelScalePercent_ / 100.0;
    const int gap = std::max(8, static_cast<int>(std::lround(24.0 * dpiScale)));
    const int availableWidth = std::max(1, static_cast<int>(work.right - work.left) - gap * 2);
    const int availableHeight = std::max(1, static_cast<int>(work.bottom - work.top) - gap * 2);
    const double fit = std::min({
        1.0,
        static_cast<double>(availableWidth) / (kBaseWidth * dpiScale * requestedScale),
        static_cast<double>(availableHeight) / (kBaseHeight * dpiScale * requestedScale)});
    const double previousScale = layoutScale_;
    layoutScale_ = dpiScale * requestedScale * fit;

    if (std::abs(previousScale - layoutScale_) > 0.01 && titleFont_) {
        DeleteObject(titleFont_);
        DeleteObject(targetFont_);
        DeleteObject(candidateFont_);
        DeleteObject(bodyFont_);
        DeleteObject(hintFont_);
        titleFont_ = targetFont_ = candidateFont_ = bodyFont_ = hintFont_ = nullptr;
    }

    const int width = std::max(1, static_cast<int>(std::lround(kBaseWidth * layoutScale_)));
    const int height = std::max(1, static_cast<int>(std::lround(kBaseHeight * layoutScale_)));
    int x = work.left + (work.right - work.left - width) / 2;
    int y = work.bottom - height - gap;
    if (keepPreviewCenter) {
        x = anchor.x - width / 2;
        y = anchor.y - height / 2;
    } else if (hasCustomPosition_) {
        x = customPosition_.x;
        y = customPosition_.y;
    }
    const int minX = static_cast<int>(work.left) + gap;
    const int minY = static_cast<int>(work.top) + gap;
    const int maxX = std::max(minX, static_cast<int>(work.right) - gap - width);
    const int maxY = std::max(minY, static_cast<int>(work.bottom) - gap - height);
    x = std::clamp(x, minX, maxX);
    y = std::clamp(y, minY, maxY);

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_NOREDRAW);
    ApplyWindowRegion();
    if (previewMode_) {
        if (dragHwnd_) ShowWindow(dragHwnd_, SW_HIDE);
    } else {
        PositionDragHandle(x, y, width, height);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Overlay::ApplyWindowRegion() {
    if (!hwnd_) return;
    RECT client{};
    if (!GetClientRect(hwnd_, &client)) return;
    const int width = std::max(1, static_cast<int>(client.right));
    const int height = std::max(1, static_cast<int>(client.bottom));
    const int diameter = std::max(0, Scale(panelCornerRadius_)) * 2;
    HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
    if (!region) return;
    if (!SetWindowRgn(hwnd_, region, FALSE)) {
        DeleteObject(region);
        return;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Overlay::PositionDragHandle(int panelX, int panelY, int panelWidth, int panelHeight) {
    if (!dragHwnd_) return;
    const int width = std::max(1, panelWidth);
    const int height = std::max(12, Scale(kDragAreaHeight));
    SetWindowPos(dragHwnd_, HWND_TOPMOST, panelX, panelY, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    HRGN region = CreateRectRgn(0, 0, width + 1, height + 1);
    if (!region) return;
    const int diameter = std::max(0, Scale(panelCornerRadius_)) * 2;
    HRGN panelShape = CreateRoundRectRgn(0, 0, width + 1, std::max(1, panelHeight) + 1,
                                         diameter, diameter);
    if (panelShape) {
        CombineRgn(region, region, panelShape, RGN_AND);
        DeleteObject(panelShape);
    }
    if (!SetWindowRgn(dragHwnd_, region, TRUE)) DeleteObject(region);
}

void Overlay::SavePanelPosition() {
    if (!hwnd_ || previewMode_) return;
    RECT window{};
    if (!GetWindowRect(hwnd_, &window)) return;
    customPosition_ = POINT{window.left, window.top};
    hasCustomPosition_ = true;
}

RECT Overlay::WritingRect(int width, int height) const {
    const int horizontalInset = std::max(Scale(14), Scale(panelCornerRadius_) / 2);
    RECT bounds{horizontalInset, Scale(55), width - horizontalInset, height - Scale(18)};
    const int maxWidth = std::max(1, static_cast<int>(bounds.right - bounds.left));
    const int maxHeight = std::max(1, static_cast<int>(bounds.bottom - bounds.top));
    int writingWidth = maxWidth;
    int writingHeight = static_cast<int>(std::lround(writingWidth / touchpadAspect_));
    if (writingHeight > maxHeight) {
        writingHeight = maxHeight;
        writingWidth = static_cast<int>(std::lround(writingHeight * touchpadAspect_));
    }
    writingWidth = std::clamp(writingWidth, 1, maxWidth);
    writingHeight = std::clamp(writingHeight, 1, maxHeight);
    const int left = bounds.left + (maxWidth - writingWidth) / 2;
    const int top = bounds.top + (maxHeight - writingHeight) / 2;
    return RECT{left, top, left + writingWidth, top + writingHeight};
}

POINT Overlay::MapPoint(PointD point, RECT writing) const {
    const double x = std::clamp(point.x, 0.0, 1.0);
    const double y = std::clamp(point.y, 0.0, 1.0);
    return POINT{
        writing.left + static_cast<LONG>(std::lround(x * std::max(0, static_cast<int>(writing.right - writing.left) - 1))),
        writing.top + static_cast<LONG>(std::lround(y * std::max(0, static_cast<int>(writing.bottom - writing.top) - 1)))};
}

void Overlay::PaintWritingSurface(HDC dc, int width, int height) {
    RECT writing = WritingRect(width, height);
    const int writingWidth = std::max(1, static_cast<int>(writing.right - writing.left));
    const int writingHeight = std::max(1, static_cast<int>(writing.bottom - writing.top));
    const int requestedRadius = std::max(0, Scale(panelCornerRadius_));
    const int radius = std::min(requestedRadius, std::min(writingWidth, writingHeight) / 2);
    FillRoundedRect(dc, writing, radius, theme_.surface, theme_.border, std::max(1, Scale(1)));
}
void Overlay::PaintInk(HDC dc, RECT writing) {
    if (strokes_.empty()) return;

    Gdiplus::Graphics graphics(dc);
    if (graphics.GetLastStatus() != Gdiplus::Ok) return;
    ConfigureVectorGraphics(graphics);
    const float inset = static_cast<float>(Scale(2));
    const float clipWidth = static_cast<float>(std::max(1, static_cast<int>(writing.right - writing.left) - Scale(4)));
    const float clipHeight = static_cast<float>(std::max(1, static_cast<int>(writing.bottom - writing.top) - Scale(4)));
    graphics.SetClip(Gdiplus::RectF(static_cast<float>(writing.left) + inset,
                                    static_cast<float>(writing.top) + inset,
                                    clipWidth, clipHeight),
                     Gdiplus::CombineModeIntersect);

    const float strokeWidth = std::max(2.0f, static_cast<float>(Scale(3)));
    Gdiplus::Pen activePen(VectorColor(theme_.accent), strokeWidth);
    Gdiplus::Pen donePen(VectorColor(theme_.ink), strokeWidth);
    for (Gdiplus::Pen* pen : {&activePen, &donePen}) {
        pen->SetLineJoin(Gdiplus::LineJoinRound);
        pen->SetStartCap(Gdiplus::LineCapRound);
        pen->SetEndCap(Gdiplus::LineCapRound);
    }
    Gdiplus::SolidBrush activeBrush(VectorColor(theme_.accent));
    Gdiplus::SolidBrush doneBrush(VectorColor(theme_.ink));

    for (const auto& stroke : strokes_) {
        if (stroke.points.empty()) continue;
        std::vector<Gdiplus::PointF> points;
        points.reserve(stroke.points.size());
        for (const auto& point : stroke.points) {
            const POINT mapped = MapPoint(point, writing);
            points.emplace_back(static_cast<float>(mapped.x), static_cast<float>(mapped.y));
        }

        Gdiplus::Pen& pen = stroke.active ? activePen : donePen;
        if (points.size() == 1) {
            Gdiplus::SolidBrush& brush = stroke.active ? activeBrush : doneBrush;
            const float radius = strokeWidth / 2.0f;
            graphics.FillEllipse(&brush, points[0].X - radius, points[0].Y - radius,
                                 strokeWidth, strokeWidth);
        } else if (points.size() >= 4) {
            Gdiplus::GraphicsPath path;
            path.AddCurve(points.data(), static_cast<INT>(points.size()), 0.5f);
            if (path.GetLastStatus() == Gdiplus::Ok) {
                graphics.DrawPath(&pen, &path);
            } else {
                graphics.DrawLines(&pen, points.data(), static_cast<INT>(points.size()));
            }
        } else {
            graphics.DrawLines(&pen, points.data(), static_cast<INT>(points.size()));
        }
    }
}

void Overlay::PaintCursor(HDC dc, RECT writing) {
    auto drawCursor = [&](const OverlayCursor& cursor, bool compact) {
        if (!cursor.visible) return;
        const POINT point = MapPoint(cursor.position, writing);
        const int baseRadius = compact ? 4 : (cursor.pressed ? 6 : 4);
        const int radius = std::max(2, Scale(static_cast<int>(std::lround(
            baseRadius * pointerSizePercent_ / 100.0))));
        const int visiblePercent = std::clamp(100 - pointerTransparencyPercent_, 0, 100);
        const BYTE alpha = static_cast<BYTE>(std::clamp(
            static_cast<int>(std::lround(255.0 * visiblePercent / 100.0)), 0, 255));
        const COLORREF dotColor = cursor.pressed ? theme_.accent : theme_.secondary;
        FillCircle(dc, point.x, point.y, radius, dotColor, alpha);
    };

    if (!fingerCursors_.empty()) {
        for (const auto& cursor : fingerCursors_) drawCursor(cursor, true);
        return;
    }
    drawCursor(cursor_, false);
}
void Overlay::PaintTargetStatusDot(HDC dc, RECT targetRect) {
    if (targetLabel_.empty() || !targetFont_) return;

    COLORREF dotColor = theme_.text;
    bool showDot = statusDot_ != OverlayStatusDot::none;
    switch (statusDot_) {
    case OverlayStatusDot::writingReady:
        dotColor = theme_.success;
        break;
    case OverlayStatusDot::awaitingSelection:
        dotColor = theme_.accent;
        break;
    case OverlayStatusDot::writingNoTarget:
        dotColor = theme_.danger;
        break;
    case OverlayStatusDot::none:
        break;
    }

    const std::wstring label = CompactTargetLabel(targetLabel_);
    SIZE textSize{};
    HGDIOBJ oldFont = SelectObject(dc, targetFont_);
    GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()), &textSize);
    SelectObject(dc, oldFont);

    const int dotReserve = showDot ? Scale(14) : 0;
    const int maxTextWidth = std::max(1, static_cast<int>(targetRect.right - targetRect.left) - dotReserve);
    const int textWidth = std::min(static_cast<int>(textSize.cx), maxTextWidth);
    const int textLeft = targetRect.right - textWidth;
    if (showDot) {
        const int radius = std::max(2, Scale(3));
        const int centerX = textLeft - Scale(7);
        const int centerY = targetRect.top + (targetRect.bottom - targetRect.top) / 2;
        FillCircle(dc, centerX, centerY, radius, dotColor);
    }

    RECT textRect{textLeft, targetRect.top, targetRect.right, targetRect.bottom};
    DrawTextLine(dc, label, textRect, targetFont_, theme_.text,
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

std::wstring Overlay::RawInputLabel() const {
    if (previewMode_) return L"外观预览";
    const uint64_t now = GetTickCount64();
    if (fingerCursors_.size() >= 2) {
        return std::to_wstring(fingerCursors_.size()) + L" 指接触";
    }
    if (rawSampleCount_ == 0 && panelShownTick_ &&
        now - panelShownTick_ > kRawInputWarningDelayMs) {
        return L"未收到触控输入";
    }
    return {};
}

void Overlay::Paint(HDC dc) {
    if (!themeReady_) RefreshTheme();
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int width = client.right;
    const int height = client.bottom;

    EnsureBackBuffer(dc, width, height);
    if (!backBufferDc_ || !backBufferBitmap_) return;
    HDC memory = backBufferDc_;
    const int savedState = SaveDC(memory);

    FillRoundedRect(memory, client, Scale(panelCornerRadius_), theme_.window,
                    theme_.border, std::max(1, Scale(1)));

    EnsureFonts();
    SetBkMode(memory, TRANSPARENT);
    const COLORREF quietText = BlendColor(theme_.muted, theme_.secondary, 48);

    const int contentInset = std::max(Scale(14), Scale(panelCornerRadius_) / 2);
    const int rightEdge = width - contentInset;
    const int titleTop = Scale(5);
    const int titleBottom = Scale(25);
    const int targetWidth = std::min(Scale(148), std::max(Scale(92), (width - contentInset * 2) / 2));
    RECT targetRect{std::max(contentInset, rightEdge - targetWidth), titleTop,
                    rightEdge, titleBottom};
    RECT titleRect{contentInset, titleTop,
                   std::max(contentInset + 1, static_cast<int>(targetRect.left) - Scale(8)), titleBottom};
    DrawTextLine(memory, L"触控板手写", titleRect, titleFont_, theme_.text,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    PaintTargetStatusDot(memory, targetRect);

    RECT candidateRow{contentInset, Scale(29), rightEdge, Scale(53)};
    if (!candidates_.empty()) {
        const int chipGap = Scale(5);
        const int chipPadding = Scale(7);
        int left = candidateRow.left;
        for (size_t i = 0; i < candidates_.size() && i < 9; ++i) {
            const std::wstring number = std::to_wstring(i + 1);
            SIZE numberSize{};
            SIZE candidateSize{};
            HGDIOBJ oldFont = SelectObject(memory, hintFont_);
            GetTextExtentPoint32W(memory, number.c_str(), static_cast<int>(number.size()), &numberSize);
            SelectObject(memory, candidateFont_);
            GetTextExtentPoint32W(memory, candidates_[i].c_str(),
                                  static_cast<int>(candidates_[i].size()), &candidateSize);
            SelectObject(memory, oldFont);

            const int chipWidth = chipPadding * 2 + numberSize.cx + Scale(5) + candidateSize.cx;
            if (left + chipWidth > candidateRow.right) break;
            RECT chip{left, candidateRow.top, left + chipWidth, candidateRow.bottom};
            if (i == 0) {
                const COLORREF accentFill = BlendColor(theme_.surface, theme_.accent, darkTheme_ ? 22 : 16);
                const COLORREF accentBorder = BlendColor(theme_.border, theme_.accent, 42);
                FillRoundedRect(memory, chip, Scale(8), accentFill, accentBorder,
                                std::max(1, Scale(1)));
            }

            RECT numberRect{chip.left + chipPadding, chip.top,
                            chip.left + chipPadding + numberSize.cx, chip.bottom};
            RECT textRect{numberRect.right + Scale(5), chip.top,
                          chip.right - chipPadding, chip.bottom};
            DrawTextLine(memory, number, numberRect, hintFont_,
                         i == 0 ? theme_.accent : theme_.muted,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawTextLine(memory, candidates_[i], textRect, candidateFont_,
                         i == 0 ? theme_.text : theme_.secondary,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            left += chipWidth + chipGap;
        }
    } else {
        std::wstring hint;
        COLORREF hintColor = quietText;
        if (antiMistouchLocked_) {
            hint = L"键盘输入中 · 手写已暂停";
            hintColor = theme_.secondary;
        } else if (!targetReady_) {
            hint = L"请先选择输入框";
            hintColor = theme_.warning;
        } else {
            hint = busy_ ? L"正在识别…" : L"候选字会显示在这里";
        }
        DrawTextLine(memory, hint, candidateRow, hintFont_, hintColor,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    PaintWritingSurface(memory, width, height);
    RECT writing = WritingRect(width, height);
    const bool emptyCanvas = strokes_.empty() && fingerCursors_.empty() && !cursor_.visible;
    if (emptyCanvas && targetReady_ && !busy_ && !antiMistouchLocked_) {
        std::wstring hint = FriendlyStatus(status_);
        if (hint.empty() || hint == L"在触控板上书写") hint = L"在触控板上书写";
        DrawTextLine(memory, hint, writing, hintFont_, quietText,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    PaintInk(memory, writing);
    PaintCursor(memory, writing);

    if (antiMistouchLocked_) {
        const std::wstring lockHint = L"防误触已锁定 · 轻点触控板下方中央解锁";
        SIZE lockSize{};
        HGDIOBJ oldFont = SelectObject(memory, hintFont_);
        GetTextExtentPoint32W(memory, lockHint.c_str(), static_cast<int>(lockHint.size()), &lockSize);
        SelectObject(memory, oldFont);
        const int writingWidth = std::max(1, static_cast<int>(writing.right - writing.left));
        const int pillWidth = std::min(writingWidth - Scale(12), static_cast<int>(lockSize.cx) + Scale(20));
        const int pillHeight = Scale(23);
        RECT pill{
            writing.left + (writingWidth - pillWidth) / 2,
            writing.bottom - Scale(8) - pillHeight,
            writing.left + (writingWidth - pillWidth) / 2 + pillWidth,
            writing.bottom - Scale(8)};
        const COLORREF pillFill = BlendColor(theme_.surface, theme_.window, 36);
        const COLORREF pillBorder = BlendColor(theme_.border, theme_.accent, 24);
        FillRoundedRect(memory, pill, Scale(10), pillFill, pillBorder, std::max(1, Scale(1)));
        DrawTextLine(memory, lockHint, pill, hintFont_, theme_.secondary,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    RECT footer{contentInset, height - Scale(16), rightEdge, height - Scale(2)};
    RECT footerLeft = footer;
    footerLeft.right = footer.left + (footer.right - footer.left) / 2;
    RECT footerRight = footer;
    footerRight.left = footerLeft.right;
    const std::wstring footerHint = antiMistouchLocked_
        ? L"轻点触控板下方中央解锁"
        : (busy_ ? L"正在识别…" : L"单指书写 · Esc 隐藏");
    DrawTextLine(memory, footerHint, footerLeft, hintFont_, quietText,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    std::wstring footerStatus = antiMistouchLocked_ ? L"防误触" : ShortCountdown(status_);
    if (footerStatus.empty()) footerStatus = RawInputLabel();
    const uint64_t now = GetTickCount64();
    const bool rawWarning = !antiMistouchLocked_ && !previewMode_ && rawSampleCount_ == 0 &&
                            panelShownTick_ && now - panelShownTick_ > kRawInputWarningDelayMs;
    const COLORREF statusColor = rawWarning ? theme_.warning : quietText;
    if (!footerStatus.empty()) {
        DrawTextLine(memory, footerStatus, footerRight, hintFont_, statusColor,
                     DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    GdiFlush();
    RestoreDC(memory, savedState);
    BitBlt(dc, 0, 0, width, height, memory, 0, 0, SRCCOPY);
}
void Overlay::PaintDragHandle(HDC) {
    // Intentionally blank. The top-edge drag strip is kept nearly transparent.
}LRESULT CALLBACK Overlay::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Overlay* self = reinterpret_cast<Overlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Overlay*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->HandleMessage(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Overlay::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd_, &paint);
        Paint(dc);
        EndPaint(hwnd_, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return previewMode_ ? HTCLIENT : HTTRANSPARENT;
    case WM_SETCURSOR:
        if (previewMode_ && LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
        if (previewMode_) {
            GetCursorPos(&dragStartCursor_);
            GetWindowRect(hwnd_, &dragStartPanelRect_);
            dragging_ = true;
            SetCapture(hwnd_);
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (previewMode_ && dragging_ && (wParam & MK_LBUTTON)) {
            POINT cursor{};
            GetCursorPos(&cursor);
            const int x = dragStartPanelRect_.left + cursor.x - dragStartCursor_.x;
            const int y = dragStartPanelRect_.top + cursor.y - dragStartCursor_.y;
            SetWindowPos(hwnd_, HWND_TOPMOST, x, y, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (previewMode_ && dragging_) {
            dragging_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (previewMode_ && dragging_) {
            dragging_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    case WM_THEMECHANGED:
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        RefreshTheme();
        if (titleFont_) {
            DeleteObject(titleFont_);
            DeleteObject(targetFont_);
            DeleteObject(candidateFont_);
            DeleteObject(bodyFont_);
            DeleteObject(hintFont_);
            titleFont_ = targetFont_ = candidateFont_ = bodyFont_ = hintFont_ = nullptr;
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (dragHwnd_) InvalidateRect(dragHwnd_, nullptr, FALSE);
        return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        if (titleFont_) {
            DeleteObject(titleFont_);
            DeleteObject(targetFont_);
            DeleteObject(candidateFont_);
            DeleteObject(bodyFont_);
            DeleteObject(hintFont_);
            titleFont_ = targetFont_ = candidateFont_ = bodyFont_ = hintFont_ = nullptr;
        }
        PositionWindow();
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(hwnd_, message, wParam, lParam);
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

LRESULT CALLBACK Overlay::DragWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Overlay* self = reinterpret_cast<Overlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Overlay*>(create->lpCreateParams);
        self->dragHwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->HandleDragMessage(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Overlay::HandleDragMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(dragHwnd_, &paint);
        PaintDragHandle(dc);
        EndPaint(dragHwnd_, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
        if (hwnd_) {
            POINT cursor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(dragHwnd_, &cursor);
            dragging_ = true;
            dragStartCursor_ = cursor;
            GetWindowRect(hwnd_, &dragStartPanelRect_);
            SetCapture(dragHwnd_);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_ && hwnd_ && (wParam & MK_LBUTTON)) {
            POINT cursor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(dragHwnd_, &cursor);
            int x = dragStartPanelRect_.left + cursor.x - dragStartCursor_.x;
            int y = dragStartPanelRect_.top + cursor.y - dragStartCursor_.y;
            int width = dragStartPanelRect_.right - dragStartPanelRect_.left;
            int height = dragStartPanelRect_.bottom - dragStartPanelRect_.top;
            SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
            const int dragHeight = std::max(12, Scale(kDragAreaHeight));
            SetWindowPos(dragHwnd_, HWND_TOPMOST, x, y, width, dragHeight, SWP_NOACTIVATE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            dragging_ = false;
            SavePanelPosition();
        }
        if (GetCapture() == dragHwnd_) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        if (dragging_) {
            dragging_ = false;
            SavePanelPosition();
        }
        return 0;
    case WM_DPICHANGED:
        PositionWindow();
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(dragHwnd_, message, wParam, lParam);
    }
}




