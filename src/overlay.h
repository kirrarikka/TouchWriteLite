#pragma once

#include "common.h"
#include "settings.h"

struct OverlayCursor {
    bool visible{};
    bool pressed{};
    PointD position{0.5, 0.5};
};

enum class OverlayStatusDot {
    none,
    writingReady,
    awaitingSelection,
    writingNoTarget,
};

struct OverlayView {
    std::vector<Stroke> strokes;
    std::vector<std::wstring> candidates;
    std::wstring status;
    std::wstring targetLabel;
    bool targetReady{};
    bool antiMistouchLocked{};
    OverlayStatusDot statusDot{OverlayStatusDot::none};
    bool busy{};
    double touchpadAspect{1.8};
    OverlayCursor cursor;
    std::vector<OverlayCursor> fingerCursors;
    uint64_t rawSampleCount{};
    uint64_t lastRawSampleTick{};
    uint64_t panelShownTick{};
};

class Overlay {
public:
    Overlay() = default;
    ~Overlay();

    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool Create(std::wstring* error = nullptr);
    void Destroy();
    void Show();
    void ShowPreview();
    void Hide();
    void Update(OverlayView view);
    void SetAppearance(int scalePercent, int transparencyPercent, int cornerRadius,
                       int pointerSizePercent, int pointerTransparencyPercent);
    void SetThemeMode(ThemeMode mode);

    HWND Handle() const { return hwnd_; }
    HWND DragHandle() const { return dragHwnd_; }
    bool Visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

private:
    struct ThemeColors {
        COLORREF window{};
        COLORREF surface{};
        COLORREF surfaceMuted{};
        COLORREF border{};
        COLORREF text{};
        COLORREF secondary{};
        COLORREF muted{};
        COLORREF accent{};
        COLORREF accentText{};
        COLORREF success{};
        COLORREF warning{};
        COLORREF danger{};
        COLORREF ink{};
        COLORREF dragFill{};
        COLORREF dragBorder{};
        COLORREF dragText{};
    };
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK DragWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleDragMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void Paint(HDC dc);
    void PaintDragHandle(HDC dc);
    void EnsureFonts();
    void EnsureBackBuffer(HDC source, int width, int height);
    void ReleaseBackBuffer();
    void RefreshTheme();
    void PositionWindow();
    void ApplyWindowRegion();
    void PositionDragHandle(int panelX, int panelY, int panelWidth, int panelHeight);
    void SavePanelPosition();
    BYTE PanelAlpha() const;
    BYTE DragAlpha() const;
    int Scale(int value) const;
    RECT WritingRect(int width, int height) const;
    POINT MapPoint(PointD point, RECT writing) const;
    void PaintWritingSurface(HDC dc, int width, int height);
    void PaintInk(HDC dc, RECT writing);
    void PaintCursor(HDC dc, RECT writing);
    void PaintTargetStatusDot(HDC dc, RECT targetRect);
    std::wstring RawInputLabel() const;

    HWND hwnd_{};
    HWND dragHwnd_{};
    std::vector<Stroke> strokes_;
    std::vector<std::wstring> candidates_;
    std::wstring status_;
    std::wstring targetLabel_;
    bool targetReady_{};
    bool antiMistouchLocked_{};
    OverlayStatusDot statusDot_{OverlayStatusDot::none};
    bool busy_{};
    double touchpadAspect_{1.8};
    OverlayCursor cursor_;
    std::vector<OverlayCursor> fingerCursors_;
    uint64_t rawSampleCount_{};
    uint64_t lastRawSampleTick_{};
    uint64_t panelShownTick_{};
    HFONT titleFont_{};
    HFONT targetFont_{};
    HFONT candidateFont_{};
    HFONT bodyFont_{};
    HFONT hintFont_{};
    ULONG_PTR gdiplusToken_{};
    HDC backBufferDc_{};
    HBITMAP backBufferBitmap_{};
    HGDIOBJ backBufferOriginalBitmap_{};
    int backBufferWidth_{};
    int backBufferHeight_{};
    ThemeColors theme_;
    ThemeMode themeMode_{ThemeMode::system};
    bool darkTheme_{};
    bool highContrast_{};
    bool themeReady_{};
    UINT dpi_{96};
    int panelScalePercent_{79};
    int panelTransparencyPercent_{10};
    int panelCornerRadius_{24};
    int pointerSizePercent_{kDefaultPointerSizePercent};
    int pointerTransparencyPercent_{kDefaultPointerTransparencyPercent};
    double layoutScale_{1.0};
    bool hasCustomPosition_{};
    POINT customPosition_{};
    bool previewMode_{};
    bool dragging_{};
    POINT dragStartCursor_{};
    RECT dragStartPanelRect_{};
};
