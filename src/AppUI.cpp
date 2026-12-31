// Copyright (c) 2026 Arda Ceylan. All rights reserved.
// Licensed under the Apache License, Version 2.0 (the "License").
// SPDX-License-Identifier: Apache-2.0

#include "AppUI.h"

#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

namespace {

// Exact dark theme palette converted from original ImGui style
constexpr COLORREF kRgbEditBg       = RGB(41, 43, 59);
constexpr COLORREF kRgbEditText     = RGB(235, 240, 247);
constexpr COLORREF kRgbEditHint     = RGB(122, 133, 153);

inline Color ColWindowBg()          { return Color(255, 20, 23, 28); }
inline Color ColChildBg()           { return Color(255, 31, 33, 43); }
inline Color ColPopupBg()           { return Color(250, 33, 36, 48); }
inline Color ColBorder()            { return Color(179, 48, 54, 71); }
inline Color ColBorderFocus()       { return Color(220, 80, 95, 235); }
inline Color ColText()              { return Color(255, 235, 240, 247); }
inline Color ColTextDisabled()      { return Color(255, 122, 133, 153); }
inline Color ColAccentBlue()        { return Color(255, 115, 166, 250); }
inline Color ColStatusGreen()       { return Color(255, 71, 224, 115); }
inline Color ColStatusLogGreen()    { return Color(255, 89, 224, 140); }
inline Color ColStatusAmber()       { return Color(255, 242, 153, 51); }
inline Color ColStatusNeutral()     { return Color(255, 179, 184, 204); }

inline Color ColFrameBg()           { return Color(255, 41, 43, 59); }
inline Color ColFrameBgHover()      { return Color(255, 51, 56, 77); }
inline Color ColFrameBgActive()     { return Color(255, 61, 66, 89); }

inline Color ColButton()            { return Color(255, 46, 51, 71); }
inline Color ColButtonHover()       { return Color(255, 64, 71, 97); }
inline Color ColButtonActive()      { return Color(255, 41, 46, 64); }

inline Color ColHeader()            { return Color(179, 56, 66, 102); }
inline Color ColHeaderHover()       { return Color(217, 71, 84, 133); }

inline Color ColScrollGrab()        { return Color(255, 64, 69, 89); }
inline Color ColScrollGrabHover()   { return Color(255, 82, 89, 115); }
inline Color ColScrollGrabActive()  { return Color(255, 102, 112, 140); }

inline Color LerpColor(const Color& a, const Color& b, float t) {
    t = (std::max)(0.0f, (std::min)(1.0f, t));
    auto lerp = [t](BYTE x, BYTE y) -> BYTE {
        return static_cast<BYTE>(std::lround(static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * t));
    };
    return Color(lerp(a.GetA(), b.GetA()), lerp(a.GetR(), b.GetR()), lerp(a.GetG(), b.GetG()), lerp(a.GetB(), b.GetB()));
}

void BuildRoundedRectPath(GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (w <= 0.0f || h <= 0.0f) return;
    float maxR = (std::min)(w, h) * 0.5f;
    r = (std::min)(r, maxR);
    float d = r * 2.0f;
    if (d <= 0.5f) {
        path.AddRectangle(RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundRect(Graphics& g, float x, float y, float w, float h, float r, const Color& fill) {
    GraphicsPath path;
    BuildRoundedRectPath(path, x, y, w, h, r);
    SolidBrush brush(fill);
    g.FillPath(&brush, &path);
}

void DrawRoundRect(Graphics& g, float x, float y, float w, float h, float r, const Color& stroke, float penWidth = 1.0f) {
    GraphicsPath path;
    BuildRoundedRectPath(path, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, r);
    Pen pen(stroke, penWidth);
    g.DrawPath(&pen, &path);
}

void FillAndStrokeRoundRect(Graphics& g, float x, float y, float w, float h, float r, const Color& fill, const Color& stroke, float penWidth = 1.0f) {
    GraphicsPath path;
    BuildRoundedRectPath(path, x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, r);
    SolidBrush brush(fill);
    Pen pen(stroke, penWidth);
    g.FillPath(&brush, &path);
    g.DrawPath(&pen, &path);
}

void DrawCircleFilled(Graphics& g, float cx, float cy, float radius, const Color& color) {
    SolidBrush brush(color);
    g.FillEllipse(&brush, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
}

void DrawCircleOutline(Graphics& g, float cx, float cy, float radius, const Color& color, float width) {
    Pen pen(color, width);
    g.DrawEllipse(&pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
}

} // namespace

// Holds all GDI+ objects; guaranteed destroyed before GdiplusShutdown
struct AppUI::GdiPlusState {
    std::unique_ptr<FontFamily> fontFamily;
    std::unique_ptr<Font> font;
    std::unique_ptr<StringFormat> sfLeft;
    std::unique_ptr<StringFormat> sfLeftEllipsis;
    std::unique_ptr<StringFormat> sfCenter;
    float emSizePx = 13.2f;
    float lineHeightPx = 17.5f;

    void CreateFonts(float dpiScale) {
        fontFamily = std::make_unique<FontFamily>(L"Segoe UI");
        if (!fontFamily || fontFamily->GetLastStatus() != Ok) {
            fontFamily.reset(FontFamily::GenericSansSerif()->Clone());
        }

        // Match ImGui's AddFontFromFileTTF(..., 17.5f) exact total (ascent + descent) height
        UINT16 em = fontFamily->GetEmHeight(FontStyleRegular);
        UINT16 asc = fontFamily->GetCellAscent(FontStyleRegular);
        UINT16 desc = fontFamily->GetCellDescent(FontStyleRegular);
        float targetTotalPx = 17.5f * dpiScale;
        if (asc + desc > 0 && em > 0) {
            emSizePx = targetTotalPx * static_cast<float>(em) / static_cast<float>(asc + desc);
        } else {
            emSizePx = 13.2f * dpiScale;
        }
        lineHeightPx = targetTotalPx;

        font = std::make_unique<Font>(fontFamily.get(), emSizePx, FontStyleRegular, UnitPixel);

        sfLeft = std::make_unique<StringFormat>(StringFormat::GenericTypographic());
        sfLeft->SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
        sfLeft->SetAlignment(StringAlignmentNear);
        sfLeft->SetLineAlignment(StringAlignmentCenter);

        sfLeftEllipsis = std::make_unique<StringFormat>(StringFormat::GenericTypographic());
        sfLeftEllipsis->SetFormatFlags(StringFormatFlagsNoWrap);
        sfLeftEllipsis->SetAlignment(StringAlignmentNear);
        sfLeftEllipsis->SetLineAlignment(StringAlignmentCenter);
        sfLeftEllipsis->SetTrimming(StringTrimmingEllipsisCharacter);

        sfCenter = std::make_unique<StringFormat>(StringFormat::GenericTypographic());
        sfCenter->SetFormatFlags(StringFormatFlagsNoWrap);
        sfCenter->SetAlignment(StringAlignmentCenter);
        sfCenter->SetLineAlignment(StringAlignmentCenter);
    }
};

AppUI::AppUI(AudioSessionMuter* muter, AppConfig* config)
    : m_pMuter(muter), m_pConfig(config) {
    QueryPerformanceFrequency(&m_qpcFreq);
}

AppUI::~AppUI() {
    ReleaseVisualResources();
}

void AppUI::Initialize() {
    SyncUIFromConfig();
    RefreshDevices();
}

void AppUI::SyncUIFromConfig() {
    if (!m_pConfig || !m_pMuter) return;

    m_isMuterEnabled = m_pConfig->isEnabled;
    m_pMuter->SetAllDeviceTargets(m_pConfig->deviceTargets);
    m_pMuter->SetEnabled(m_isMuterEnabled);

    m_startWithWindows = AppConfig::IsAutoStartEnabled();
    m_showNotifications = m_pConfig->showNotifications;
    m_startMinimized = m_pConfig->startMinimized;
    m_unmuteOnExit = m_pConfig->unmuteOnExit;

    // Snap toggle animation positions when hidden or syncing externally
    m_toggleAnim[static_cast<size_t>(ToggleId::Master)]           = m_isMuterEnabled ? 1.0f : 0.0f;
    m_toggleAnim[static_cast<size_t>(ToggleId::StartWithWindows)] = m_startWithWindows ? 1.0f : 0.0f;
    m_toggleAnim[static_cast<size_t>(ToggleId::Notifications)]    = m_showNotifications ? 1.0f : 0.0f;
    m_toggleAnim[static_cast<size_t>(ToggleId::UnmuteOnExit)]     = m_unmuteOnExit ? 1.0f : 0.0f;

    if (m_visualReady) {
        m_sessionsDirty = true;
        RefreshActiveSessions();
        SyncLogsFromMuter(true);
        Invalidate();
    }
}

void AppUI::SaveConfigFromUI() {
    if (!m_pConfig || !m_pMuter) return;

    m_pConfig->isEnabled = m_isMuterEnabled;
    m_pConfig->startWithWindows = m_startWithWindows;
    m_pConfig->showNotifications = m_showNotifications;
    m_pConfig->startMinimized = m_startMinimized;
    m_pConfig->unmuteOnExit = m_unmuteOnExit;

    if (m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size())) {
        m_pConfig->lastSelectedDevice = m_devices[m_selectedDeviceIndex].friendlyName;
    }

    if (!m_pConfig->Save()) {
        m_pMuter->AddLog("ERROR: Failed to save config to disk!");
    }

    AppConfig::SetAutoStart(m_startWithWindows);
    m_pMuter->SetEnabled(m_isMuterEnabled);
}

void AppUI::RefreshDevices() {
    if (!m_pMuter) return;

    m_pMuter->SyncManagedDevicesWithSystem();
    m_devices = m_pMuter->EnumerateRenderDevices();

    // Include configured/managed devices that are currently offline
    auto managedNames = m_pMuter->GetManagedDeviceNames();
    for (const auto& mName : managedNames) {
        bool alreadyInList = false;
        std::wstring lowerM = Utils::ToLower(mName);
        for (const auto& dev : m_devices) {
            std::wstring lowerDev = Utils::ToLower(dev.friendlyName);
            if (lowerDev == lowerM || lowerDev.find(lowerM) != std::wstring::npos) {
                alreadyInList = true;
                break;
            }
        }
        if (!alreadyInList) {
            AudioDeviceInfo offlineDev;
            offlineDev.friendlyName = mName;
            m_devices.push_back(std::move(offlineDev));
        }
    }

    std::wstring targetToFind;
    if (m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size())) {
        targetToFind = m_devices[m_selectedDeviceIndex].friendlyName;
    } else if (m_pConfig && !m_pConfig->lastSelectedDevice.empty()) {
        targetToFind = m_pConfig->lastSelectedDevice;
    }

    m_selectedDeviceIndex = -1;
    if (!targetToFind.empty()) {
        std::wstring lowerTarget = Utils::ToLower(targetToFind);
        for (int i = 0; i < static_cast<int>(m_devices.size()); ++i) {
            if (Utils::ToLower(m_devices[i].friendlyName) == lowerTarget) {
                m_selectedDeviceIndex = i;
                break;
            }
        }
        if (m_selectedDeviceIndex == -1) {
            for (int i = 0; i < static_cast<int>(m_devices.size()); ++i) {
                if (Utils::ToLower(m_devices[i].friendlyName).find(lowerTarget) != std::wstring::npos) {
                    m_selectedDeviceIndex = i;
                    break;
                }
            }
        }
    }

    if (m_selectedDeviceIndex == -1 && !m_devices.empty()) {
        m_selectedDeviceIndex = 0;
    }

    m_sessionsDirty = true;
    if (m_visualReady) {
        RefreshActiveSessions();
        SyncLogsFromMuter(true);
        ClampScrollOffsets();
        Invalidate();
    }
}

bool AppUI::EnsureVisualResources(HWND hWnd) {
    m_hWnd = hWnd;
    if (!m_hWnd) return false;

    m_dpi = GetDpiForWindow(m_hWnd);
    if (m_dpi == 0) m_dpi = 96;
    m_dpiScale = static_cast<float>(m_dpi) / 96.0f;

    if (!m_gdiplusInitialized) {
        GdiplusStartupInput input;
        if (GdiplusStartup(&m_gdiplusToken, &input, nullptr) != Ok) {
            return false;
        }
        m_gdiplusInitialized = true;
    }

    if (!m_gdip) {
        m_gdip = std::make_unique<GdiPlusState>();
        m_gdip->CreateFonts(m_dpiScale);
    }

    if (!m_editBgBrush) {
        m_editBgBrush.Reset(CreateSolidBrush(kRgbEditBg));
    }

    ComputeLayout();
    RebuildBackbuffer();
    CreateEditControl();

    m_visualReady = true;
    m_sessionsDirty = true;
    RefreshActiveSessions();
    SyncLogsFromMuter(true);

    // Start 1-second session polling timer ONLY while window is visible
    SetTimer(m_hWnd, kTimerSessionId, 1000, nullptr);
    Invalidate();
    return true;
}

void AppUI::ReleaseVisualResources() {
    StopAnimTimer();
    if (m_hWnd) {
        KillTimer(m_hWnd, kTimerSessionId);
        if (m_scrollDrag != ScrollDragTarget::None) {
            ReleaseCapture();
        }
    }

    m_comboOpen = false;
    m_hoverTarget = HoverTarget::None;
    m_hoverIndex = -1;
    m_pressedTarget = HoverTarget::None;
    m_pressedIndex = -1;
    m_scrollDrag = ScrollDragTarget::None;
    m_mouseTracking = false;

    DestroyEditControl();
    m_editFont.Reset();
    m_editBgBrush.Reset();

    // Release offscreen backbuffer (~1.2 MB at 100% DPI, ~5 MB at 200% DPI)
    if (m_memDC && m_oldBitmap) {
        SelectObject(m_memDC.Get(), m_oldBitmap);
        m_oldBitmap = nullptr;
    }
    m_backbuffer.Reset();
    m_memDC.Reset();
    m_bufWidth = 0;
    m_bufHeight = 0;

    // Destroy ALL GDI+ objects strictly before calling GdiplusShutdown
    m_gdip.reset();
    if (m_gdiplusInitialized) {
        GdiplusShutdown(m_gdiplusToken);
        m_gdiplusToken = 0;
        m_gdiplusInitialized = false;
    }

    // Free UI-only cached vectors while hidden in tray
    m_cachedSessions.clear();
    m_cachedSessions.shrink_to_fit();
    m_displayList.clear();
    m_displayList.shrink_to_fit();
    m_cachedLogs.clear();
    m_cachedLogs.shrink_to_fit();
    m_cachedLogRevision = 0;
    m_sessionsDirty = true;

    m_visualReady = false;
}

void AppUI::OnDpiChanged(UINT newDpi) {
    if (newDpi == 0) return;
    m_dpi = newDpi;
    m_dpiScale = static_cast<float>(m_dpi) / 96.0f;

    if (!m_visualReady) return;

    if (m_gdip) {
        m_gdip->CreateFonts(m_dpiScale);
    }
    SyncEditFont();
    ComputeLayout();
    RebuildBackbuffer();
    PositionEditControl();
    ClampScrollOffsets();
    Invalidate();
}

void AppUI::OnSizeChanged() {
    if (!m_visualReady) return;
    ComputeLayout();
    RebuildBackbuffer();
    PositionEditControl();
    ClampScrollOffsets();
    Invalidate();
}

void AppUI::RebuildBackbuffer() {
    if (!m_hWnd) return;
    RECT rc{};
    GetClientRect(m_hWnd, &rc);
    int w = (std::max)(1, static_cast<int>(rc.right - rc.left));
    int h = (std::max)(1, static_cast<int>(rc.bottom - rc.top));

    if (w == m_bufWidth && h == m_bufHeight && m_memDC && m_backbuffer) {
        return;
    }

    if (m_memDC && m_oldBitmap) {
        SelectObject(m_memDC.Get(), m_oldBitmap);
        m_oldBitmap = nullptr;
    }
    m_backbuffer.Reset();
    m_memDC.Reset();

    HDC screenDC = GetDC(m_hWnd);
    if (!screenDC) return;

    HDC memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(m_hWnd, screenDC);
    if (!memDC) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down 32-bit DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (!hBmp) {
        DeleteDC(memDC);
        return;
    }

    m_memDC.Reset(memDC);
    m_backbuffer.Reset(hBmp);
    m_oldBitmap = static_cast<HBITMAP>(SelectObject(m_memDC.Get(), m_backbuffer.Get()));
    m_bufWidth = w;
    m_bufHeight = h;
}

void AppUI::SyncEditFont() {
    float emPx = m_gdip ? m_gdip->emSizePx : (13.2f * m_dpiScale);
    int fontHeight = -static_cast<int>(std::lround(emPx));
    m_editFont.Reset(CreateFontW(
        fontHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"
    ));
    if (m_hEdit && m_editFont) {
        SendMessageW(m_hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_editFont.Get()), TRUE);
    }
}

void AppUI::CreateEditControl() {
    if (m_hEdit || !m_hWnd) return;

    m_hEdit = CreateWindowExW(
        0, L"EDIT", m_savedEditText.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL,
        0, 0, 100, 20,
        m_hWnd, nullptr, GetModuleHandleW(nullptr), nullptr
    );
    if (!m_hEdit) return;

    SendMessageW(m_hEdit, EM_SETLIMITTEXT, 127, 0);
    SyncEditFont();
    PositionEditControl();

    SetWindowLongPtrW(m_hEdit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    m_origEditProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(m_hEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&AppUI::EditSubclassProc))
    );
}

void AppUI::DestroyEditControl() {
    if (!m_hEdit) return;

    int len = GetWindowTextLengthW(m_hEdit);
    if (len > 0) {
        m_savedEditText.resize(static_cast<size_t>(len));
        GetWindowTextW(m_hEdit, m_savedEditText.data(), len + 1);
    } else {
        m_savedEditText.clear();
        m_savedEditText.shrink_to_fit();
    }

    if (m_origEditProc) {
        SetWindowLongPtrW(m_hEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m_origEditProc));
        m_origEditProc = nullptr;
    }
    DestroyWindow(m_hEdit);
    m_hEdit = nullptr;
}

void AppUI::PositionEditControl() {
    if (!m_hEdit) return;
    // Center single-line EDIT text vertically inside the rounded GDI+ input frame
    const RectF& box = m_layout.inputBox;
    int padX = static_cast<int>(std::lround(S(10.0f)));
    int textH = static_cast<int>(std::lround(m_gdip ? m_gdip->lineHeightPx : S(17.5f)));
    int editY = static_cast<int>(std::lround(box.y + (box.h - static_cast<float>(textH)) * 0.5f));
    int editX = static_cast<int>(std::lround(box.x)) + padX;
    int editW = (std::max)(10, static_cast<int>(std::lround(box.w)) - padX * 2);

    SetWindowPos(m_hEdit, nullptr, editX, editY, editW, textH + 2, SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK AppUI::EditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<AppUI*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    if (!self || !self->m_origEditProc) {
        return DefWindowProcW(hWnd, msg, wParam, lParam);
    }

    switch (msg) {
    case WM_KEYDOWN:
        if (wParam == VK_RETURN) {
            self->AddCustomProcessFromInput();
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            SetFocus(self->m_hWnd);
            return 0;
        }
        break;

    case WM_CHAR:
        if (wParam == L'\r' || wParam == L'\n') {
            return 0; // Suppress Windows system beep on Enter
        }
        break;

    case WM_SETFOCUS:
        if (self->m_comboOpen) {
            self->m_comboOpen = false;
        }
        [[fallthrough]];
    case WM_KILLFOCUS: {
        LRESULT res = CallWindowProcW(self->m_origEditProc, hWnd, msg, wParam, lParam);
        InvalidateRect(hWnd, nullptr, TRUE);
        self->Invalidate(); // Repaint focus border ring
        return res;
    }

    case WM_PAINT: {
        LRESULT res = CallWindowProcW(self->m_origEditProc, hWnd, msg, wParam, lParam);
        if (GetWindowTextLengthW(hWnd) == 0 && GetFocus() != hWnd) {
            HDC hdc = GetDC(hWnd);
            if (hdc) {
                RECT rc{};
                GetClientRect(hWnd, &rc);
                HFONT oldFont = self->m_editFont ? static_cast<HFONT>(SelectObject(hdc, self->m_editFont.Get())) : nullptr;
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, kRgbEditHint);
                DrawTextW(hdc, L"Enter process name (e.g. Discord.exe)", -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (oldFont) SelectObject(hdc, oldFont);
                ReleaseDC(hWnd, hdc);
            }
        }
        return res;
    }
    }

    return CallWindowProcW(self->m_origEditProc, hWnd, msg, wParam, lParam);
}

HBRUSH AppUI::OnCtlColorEdit(HDC hdc, HWND hCtrl) {
    if (hCtrl && hCtrl == m_hEdit && m_editBgBrush) {
        SetTextColor(hdc, kRgbEditText);
        SetBkColor(hdc, kRgbEditBg);
        return m_editBgBrush.Get();
    }
    return nullptr;
}

void AppUI::ComputeLayout() {
    RECT rc{};
    if (m_hWnd) {
        GetClientRect(m_hWnd, &rc);
    }
    float cw = static_cast<float>((std::max)(1L, rc.right - rc.left));
    float ch = static_cast<float>((std::max)(1L, rc.bottom - rc.top));
    m_layout.clientW = cw;
    m_layout.clientH = ch;

    float pad = S(14.0f);
    float gap = S(16.0f); // Matches ImGui ItemSpacing.y (8) + ImGui::Spacing() (8)
    float cardX = pad;
    float cardW = (std::max)(S(200.0f), cw - pad * 2.0f);
    float y = pad;

    // 1. HeaderCard (64px)
    m_layout.headerCard = { cardX, y, cardW, S(64.0f) };
    m_layout.masterToggle = { cardX + cardW - S(58.0f), y + S(12.0f), S(38.0f), S(20.0f) };
    y += m_layout.headerCard.h + gap;

    // 2. DeviceCard (68px)
    m_layout.deviceCard = { cardX, y, cardW, S(68.0f) };
    float refreshW = S(70.0f);
    float ctrlH = S(28.0f);
    float innerGap = S(8.0f);
    float comboX = cardX + S(12.0f);
    float comboY = y + S(30.0f);
    float comboW = cardW - S(24.0f) - refreshW - innerGap;
    m_layout.deviceCombo = { comboX, comboY, comboW, ctrlH };
    m_layout.refreshBtn = { comboX + comboW + innerGap, comboY, refreshW, ctrlH };
    y += m_layout.deviceCard.h + gap;

    // 3. AppsCard (150px)
    m_layout.appsCard = { cardX, y, cardW, S(150.0f) };
    m_layout.appsViewport = { cardX + S(10.0f), y + S(28.0f), cardW - S(20.0f), S(76.0f) };
    float addW = S(64.0f);
    float inputX = cardX + S(12.0f);
    float inputY = y + S(112.0f);
    float inputW = cardW - S(24.0f) - addW - innerGap;
    m_layout.inputBox = { inputX, inputY, inputW, ctrlH };
    m_layout.addBtn = { inputX + inputW + innerGap, inputY, addW, ctrlH };
    y += m_layout.appsCard.h + gap;

    // 4. SettingsCard (74px)
    m_layout.settingsCard = { cardX, y, cardW, S(74.0f) };
    float toggleW = S(38.0f);
    float toggleH = S(20.0f);
    float colW = (cardW - S(24.0f) - S(10.0f)) * 0.5f;
    float col1X = cardX + S(12.0f);
    float col2X = col1X + colW + S(16.0f);
    float row1Y = y + S(10.0f);
    float row2Y = y + S(42.0f);

    m_layout.startWithWinToggle  = { col1X, row1Y, toggleW, toggleH };
    m_layout.startWithWinRow     = { col1X, row1Y, colW, toggleH };
    m_layout.notificationsToggle = { col2X, row1Y, toggleW, toggleH };
    m_layout.notificationsRow    = { col2X, row1Y, cardX + cardW - S(12.0f) - col2X, toggleH };
    m_layout.unmuteOnExitToggle  = { col1X, row2Y, toggleW, toggleH };
    m_layout.unmuteOnExitRow     = { col1X, row2Y, colW, toggleH };
    y += m_layout.settingsCard.h + gap;

    // 5. ActivityCard (fills rest of window)
    float actH = (std::max)(S(96.0f), ch - pad - y);
    m_layout.activityCard = { cardX, y, cardW, actH };
    float clearW = S(48.0f);
    m_layout.clearBtn = { cardX + cardW - clearW - S(12.0f), y + S(6.0f), clearW, S(24.0f) };
    m_layout.logsViewport = { cardX + S(8.0f), y + S(36.0f), cardW - S(16.0f), (std::max)(S(40.0f), actH - S(44.0f)) };

    // Combo dropdown overlay geometry (floats cleanly below combo box)
    int itemCount = (std::max)(1, static_cast<int>(m_devices.size()));
    float itemH = S(26.0f);
    float popupPad = S(4.0f);
    float desiredH = static_cast<float>(itemCount) * itemH + popupPad * 2.0f;
    float maxH = (std::min)(S(200.0f), ch - (m_layout.deviceCombo.Bottom() + S(4.0f)) - pad);
    float popupH = (std::min)(desiredH, (std::max)(itemH + popupPad * 2.0f, maxH));
    m_layout.comboPopup = { m_layout.deviceCombo.x, m_layout.deviceCombo.Bottom() + S(4.0f), m_layout.deviceCombo.w, popupH };
    m_layout.comboViewport = {
        m_layout.comboPopup.x + popupPad,
        m_layout.comboPopup.y + popupPad,
        m_layout.comboPopup.w - popupPad * 2.0f,
        m_layout.comboPopup.h - popupPad * 2.0f
    };

    // Compute scrollbar tracks & thumbs
    auto computeScrollbar = [&](const RectF& vp, float contentH, float scrollY, RectF& track, RectF& thumb) {
        if (contentH <= vp.h + 0.5f) {
            track = {};
            thumb = {};
            return;
        }
        float sbW = S(6.0f);
        track = { vp.Right() - sbW - S(1.0f), vp.y + S(2.0f), sbW, vp.h - S(4.0f) };
        float ratio = vp.h / contentH;
        float thumbH = (std::max)(S(20.0f), track.h * ratio);
        float maxScroll = contentH - vp.h;
        float progress = (maxScroll > 0.0f) ? (scrollY / maxScroll) : 0.0f;
        progress = (std::max)(0.0f, (std::min)(1.0f, progress));
        thumb = { track.x, track.y + progress * (track.h - thumbH), sbW, thumbH };
    };

    computeScrollbar(m_layout.appsViewport,  GetAppsContentHeight(),  m_appsScrollY,  m_layout.appsScrollbarTrack,  m_layout.appsScrollbarThumb);
    computeScrollbar(m_layout.logsViewport,  GetLogsContentHeight(),  m_logsScrollY,  m_layout.logsScrollbarTrack,  m_layout.logsScrollbarThumb);
    computeScrollbar(m_layout.comboViewport, GetComboContentHeight(), m_comboScrollY, m_layout.comboScrollbarTrack, m_layout.comboScrollbarThumb);
}

float AppUI::GetAppsContentHeight() const {
    if (m_displayList.empty()) return 0.0f;
    float rowH = S(32.0f);
    float rowGap = S(6.0f);
    return static_cast<float>(m_displayList.size()) * (rowH + rowGap) - rowGap;
}

float AppUI::GetLogsContentHeight() const {
    if (m_cachedLogs.empty()) return 0.0f;
    float lineH = S(19.0f);
    return static_cast<float>(m_cachedLogs.size()) * lineH + S(4.0f);
}

float AppUI::GetComboContentHeight() const {
    return static_cast<float>(m_devices.size()) * S(26.0f);
}

void AppUI::ClampScrollOffsets() {
    auto clampOne = [](float& val, float contentH, float viewH) {
        float maxScroll = (std::max)(0.0f, contentH - viewH);
        val = (std::max)(0.0f, (std::min)(maxScroll, val));
    };
    clampOne(m_appsScrollY,  GetAppsContentHeight(),  m_layout.appsViewport.h);
    clampOne(m_logsScrollY,  GetLogsContentHeight(),  m_layout.logsViewport.h);
    clampOne(m_comboScrollY, GetComboContentHeight(), m_layout.comboViewport.h);
}

void AppUI::RefreshActiveSessions() {
    if (!m_pMuter) return;

    std::wstring currentDevName;
    if (m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size())) {
        currentDevName = m_devices[m_selectedDeviceIndex].friendlyName;
    }

    if (!currentDevName.empty()) {
        m_cachedSessions = m_pMuter->GetActiveSessions(currentDevName);
    } else {
        m_cachedSessions.clear();
    }
    m_sessionsDirty = false;
    RebuildDisplayList();
}

void AppUI::RebuildDisplayList() {
    m_displayList.clear();
    if (!m_pMuter || m_selectedDeviceIndex < 0 || m_selectedDeviceIndex >= static_cast<int>(m_devices.size())) {
        return;
    }

    const std::wstring& currentDevName = m_devices[m_selectedDeviceIndex].friendlyName;
    if (currentDevName.empty()) return;

    auto targetList = m_pMuter->GetDeviceTargets(currentDevName);

    // 1. Active sessions on this device
    for (const auto& sess : m_cachedSessions) {
        if (sess.processName == L"System/Unknown") continue;
        m_displayList.push_back({ sess.processName, sess.isTarget, true, sess.pid });
    }

    // 2. Configured targets that might not be currently active
    for (const auto& target : targetList) {
        bool alreadyInList = false;
        for (const auto& d : m_displayList) {
            if (Utils::ProcessNamesMatch(d.name, target)) {
                alreadyInList = true;
                break;
            }
        }
        if (!alreadyInList) {
            m_displayList.push_back({ target, true, false, 0 });
        }
    }
}

void AppUI::SyncLogsFromMuter(bool stickToBottom) {
    if (!m_pMuter) return;
    uint64_t rev = m_pMuter->GetLogRevision();
    if (rev == m_cachedLogRevision && !m_cachedLogs.empty()) {
        return;
    }

    float oldMax = (std::max)(0.0f, GetLogsContentHeight() - m_layout.logsViewport.h);
    bool wasAtBottom = stickToBottom || (m_logsScrollY >= oldMax - S(4.0f));

    m_pMuter->GetLogsInto(m_cachedLogs);
    m_cachedLogRevision = rev;

    float newMax = (std::max)(0.0f, GetLogsContentHeight() - m_layout.logsViewport.h);
    if (wasAtBottom) {
        m_logsScrollY = newMax;
    } else {
        m_logsScrollY = (std::max)(0.0f, (std::min)(newMax, m_logsScrollY));
    }
}

void AppUI::NotifyActivityUpdated() {
    if (!m_visualReady) return;
    SyncLogsFromMuter(false);
    Invalidate();
}

void AppUI::AddCustomProcessFromInput() {
    if (!m_hEdit || !m_pMuter || !m_pConfig) return;
    if (m_selectedDeviceIndex < 0 || m_selectedDeviceIndex >= static_cast<int>(m_devices.size())) return;

    int len = GetWindowTextLengthW(m_hEdit);
    if (len <= 0) return;

    std::wstring proc(static_cast<size_t>(len), L'\0');
    GetWindowTextW(m_hEdit, proc.data(), len + 1);
    std::wstring trimmed = Utils::Trim(proc);
    if (trimmed.empty()) return;

    const std::wstring& devName = m_devices[m_selectedDeviceIndex].friendlyName;
    if (devName.empty()) return;

    m_pMuter->AddTargetProcess(devName, trimmed);
    m_pConfig->deviceTargets[devName] = m_pMuter->GetDeviceTargets(devName);
    SaveConfigFromUI();

    SetWindowTextW(m_hEdit, L"");
    m_savedEditText.clear();
    m_sessionsDirty = true;
    RefreshActiveSessions();
    SyncLogsFromMuter(false);
    Invalidate();
}

void AppUI::Invalidate() {
    if (m_hWnd && m_visualReady) {
        InvalidateRect(m_hWnd, nullptr, FALSE);
    }
}

void AppUI::StartAnimTimer() {
    if (!m_animTimerRunning && m_hWnd) {
        QueryPerformanceCounter(&m_lastAnimTick);
        SetTimer(m_hWnd, kTimerAnimId, 16, nullptr);
        m_animTimerRunning = true;
    }
}

void AppUI::StopAnimTimer() {
    if (m_animTimerRunning && m_hWnd) {
        KillTimer(m_hWnd, kTimerAnimId);
        m_animTimerRunning = false;
    }
}

bool AppUI::StepAnimations() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    float dt = 0.016f;
    if (m_qpcFreq.QuadPart > 0) {
        dt = static_cast<float>(now.QuadPart - m_lastAnimTick.QuadPart) / static_cast<float>(m_qpcFreq.QuadPart);
        dt = (std::max)(0.001f, (std::min)(0.05f, dt));
    }
    m_lastAnimTick = now;

    const bool targets[static_cast<size_t>(ToggleId::Count)] = {
        m_isMuterEnabled,
        m_startWithWindows,
        m_showNotifications,
        m_unmuteOnExit
    };

    bool anyMoving = false;
    float factor = (std::min)(1.0f, dt * 16.0f);
    for (size_t i = 0; i < static_cast<size_t>(ToggleId::Count); ++i) {
        float targetT = targets[i] ? 1.0f : 0.0f;
        float diff = targetT - m_toggleAnim[i];
        if (std::fabs(diff) > 0.002f) {
            m_toggleAnim[i] += diff * factor;
            anyMoving = true;
        } else {
            m_toggleAnim[i] = targetT;
        }
    }

    if (!anyMoving) {
        StopAnimTimer();
    }
    return anyMoving;
}

bool AppUI::OnTimer(UINT_PTR timerId) {
    if (!m_visualReady) return false;

    if (timerId == kTimerAnimId) {
        StepAnimations();
        Invalidate();
        return true;
    }
    if (timerId == kTimerSessionId) {
        RefreshActiveSessions();
        SyncLogsFromMuter(false);
        Invalidate();
        return true;
    }
    return false;
}

void AppUI::Paint(HDC hdcPaint) {
    if (!m_visualReady || !m_gdip || !m_gdip->font) return;

    ComputeLayout();
    ClampScrollOffsets();
    ComputeLayout(); // Refresh scrollbar thumbs after clamp
    RebuildBackbuffer();
    if (!m_memDC || !m_backbuffer) return;

    Graphics g(m_memDC.Get());
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    const Font& font = *m_gdip->font;
    const StringFormat& sfLeft = *m_gdip->sfLeft;
    const StringFormat& sfEllipsis = *m_gdip->sfLeftEllipsis;
    const StringFormat& sfCenter = *m_gdip->sfCenter;

    auto measureWidth = [&](const std::wstring& s) -> float {
        if (s.empty()) return 0.0f;
        Gdiplus::RectF bounds;
        g.MeasureString(s.c_str(), static_cast<INT>(s.size()), &font, PointF(0.0f, 0.0f), &sfLeft, &bounds);
        return bounds.Width;
    };

    auto drawText = [&](const std::wstring& s, float x, float y, float w, float h, const Color& col, const StringFormat& sf) {
        SolidBrush b(col);
        g.DrawString(s.c_str(), static_cast<INT>(s.size()), &font, Gdiplus::RectF(x, y, w, h), &sf, &b);
    };

    auto drawToggle = [&](const RectF& r, ToggleId id, bool hovered) {
        float animT = m_toggleAnim[static_cast<size_t>(id)];
        Color offCol = hovered ? Color(255, 65, 70, 88) : Color(255, 48, 52, 66);
        Color onCol  = hovered ? Color(255, 95, 110, 245) : Color(255, 80, 95, 235);
        Color bg = LerpColor(offCol, onCol, animT);

        float radius = r.h * 0.5f;
        FillRoundRect(g, r.x, r.y, r.w, r.h, radius, bg);

        float knobR = radius - S(2.5f);
        float knobX = r.x + radius + animT * (r.w - radius * 2.0f);
        float knobY = r.y + radius;
        DrawCircleFilled(g, knobX, knobY, knobR, Color(255, 250, 250, 255));
    };

    auto drawButton = [&](const RectF& r, const std::wstring& label, HoverTarget target) {
        bool isPressed = (m_pressedTarget == target);
        bool isHover = (m_hoverTarget == target);
        Color bg = isPressed ? ColButtonActive() : (isHover ? ColButtonHover() : ColButton());
        FillAndStrokeRoundRect(g, r.x, r.y, r.w, r.h, S(6.0f), bg, ColBorder(), 1.0f);
        drawText(label, r.x, r.y, r.w, r.h, ColText(), sfCenter);
    };

    auto drawScrollbar = [&](const RectF& thumb, HoverTarget hoverT, ScrollDragTarget dragT) {
        if (thumb.w <= 0.0f || thumb.h <= 0.0f) return;
        Color col = (m_scrollDrag == dragT)
            ? ColScrollGrabActive()
            : ((m_hoverTarget == hoverT) ? ColScrollGrabHover() : ColScrollGrab());
        FillRoundRect(g, thumb.x, thumb.y, thumb.w, thumb.h, thumb.w * 0.5f, col);
    };

    // Clear entire window background
    g.Clear(ColWindowBg());

    const float cardR = S(8.0f);
    const float lineH = m_gdip->lineHeightPx;
    const int managedCount = m_pMuter ? m_pMuter->GetManagedDeviceCount() : 0;
    const int connectedCount = m_pMuter ? m_pMuter->GetConnectedManagedDeviceCount() : 0;

    // =========================================================================
    // 1. HEADER CARD
    // =========================================================================
    {
        const RectF& c = m_layout.headerCard;
        FillAndStrokeRoundRect(g, c.x, c.y, c.w, c.h, cardR, ColChildBg(), ColBorder());

        // Title & Version
        std::wstring title = L"SonarCord";
        float titleW = measureWidth(title);
        drawText(title, c.x + S(12.0f), c.y + S(10.0f), titleW + S(4.0f), lineH, ColAccentBlue(), sfLeft);
        drawText(L"v2.0", c.x + S(12.0f) + titleW + S(8.0f), c.y + S(10.0f), S(60.0f), lineH, ColTextDisabled(), sfLeft);

        // Status Line
        float statusY = c.y + S(34.0f);
        float dotX = c.x + S(16.0f);
        float dotY = statusY + lineH * 0.5f;
        std::wstring statusText;
        Color statusCol = ColStatusNeutral();
        bool filledDot = false;

        if (!m_isMuterEnabled) {
            statusText = L"Muter Inactive (Paused)";
        } else if (managedCount == 0) {
            statusText = L"No Devices Configured";
        } else if (connectedCount == managedCount) {
            wchar_t buf[96];
            std::swprintf(buf, 96, L"Active (%d/%d Devices Muted)", connectedCount, managedCount);
            statusText = buf;
            statusCol = ColStatusGreen();
            filledDot = true;
        } else {
            int offline = managedCount - connectedCount;
            wchar_t buf[96];
            std::swprintf(buf, 96, L"Waiting for %d Device%s", offline, offline > 1 ? L"s" : L"");
            statusText = buf;
            statusCol = ColStatusAmber();
            filledDot = true;
        }

        if (filledDot) {
            DrawCircleFilled(g, dotX, dotY, S(3.8f), statusCol);
        } else {
            DrawCircleOutline(g, dotX, dotY, S(3.6f), statusCol, S(1.3f));
        }
        drawText(statusText, c.x + S(28.0f), statusY, m_layout.masterToggle.x - (c.x + S(34.0f)), lineH, statusCol, sfEllipsis);

        // Master Toggle + Active/Paused Label
        drawToggle(m_layout.masterToggle, ToggleId::Master, m_hoverTarget == HoverTarget::MasterToggle);
        drawText(m_isMuterEnabled ? L"Active" : L"Paused",
            m_layout.masterToggle.x - S(8.0f), c.y + S(36.0f), m_layout.masterToggle.w + S(16.0f), lineH,
            ColTextDisabled(), sfCenter);
    }

    // =========================================================================
    // 2. DEVICE CARD
    // =========================================================================
    {
        const RectF& c = m_layout.deviceCard;
        FillAndStrokeRoundRect(g, c.x, c.y, c.w, c.h, cardR, ColChildBg(), ColBorder());

        std::wstring lbl = L"Audio Output Device";
        float lblW = measureWidth(lbl);
        drawText(lbl, c.x + S(12.0f), c.y + S(8.0f), lblW + S(4.0f), lineH, ColTextDisabled(), sfLeft);

        if (managedCount > 0) {
            wchar_t buf[96];
            std::swprintf(buf, 96, L"\u2022 %d Configured (%d Active)", managedCount, connectedCount);
            drawText(buf, c.x + S(12.0f) + lblW + S(8.0f), c.y + S(8.0f),
                c.w - S(24.0f) - lblW - S(8.0f), lineH, ColAccentBlue(), sfEllipsis);
        }

        // Device Combo Box
        const RectF& cb = m_layout.deviceCombo;
        Color cbBg = m_comboOpen ? ColFrameBgActive()
            : ((m_hoverTarget == HoverTarget::DeviceCombo) ? ColFrameBgHover() : ColFrameBg());
        FillAndStrokeRoundRect(g, cb.x, cb.y, cb.w, cb.h, S(6.0f), cbBg, m_comboOpen ? ColBorderFocus() : ColBorder());

        std::wstring preview = L"Select audio device...";
        bool hasManagedDot = false;
        bool previewConnected = false;
        if (m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size())) {
            preview = m_devices[m_selectedDeviceIndex].friendlyName;
            hasManagedDot = m_pMuter && m_pMuter->IsDeviceManaged(preview);
            previewConnected = m_pMuter && m_pMuter->IsDeviceConnected(preview);
        }

        float textX = cb.x + S(10.0f);
        if (hasManagedDot) {
            float dX = textX + S(3.5f);
            float dY = cb.y + cb.h * 0.5f;
            if (previewConnected) {
                DrawCircleFilled(g, dX, dY, S(3.6f), ColStatusGreen());
            } else {
                DrawCircleOutline(g, dX, dY, S(3.4f), ColStatusAmber(), S(1.3f));
            }
            textX += S(14.0f);
        }
        drawText(preview, textX, cb.y, cb.Right() - textX - S(24.0f), cb.h, ColText(), sfEllipsis);

        // Combo chevron arrow
        float arrowCX = cb.Right() - S(13.0f);
        float arrowCY = cb.y + cb.h * 0.5f;
        float aw = S(3.8f);
        float ah = S(2.2f);
        PointF pts[3] = {
            PointF(arrowCX - aw, arrowCY - ah),
            PointF(arrowCX,      arrowCY + ah),
            PointF(arrowCX + aw, arrowCY - ah)
        };
        Pen arrowPen(ColTextDisabled(), S(1.5f));
        arrowPen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        arrowPen.SetLineJoin(LineJoinRound);
        g.DrawLines(&arrowPen, pts, 3);

        // Refresh button
        drawButton(m_layout.refreshBtn, L"Refresh", HoverTarget::RefreshBtn);
    }

    // =========================================================================
    // 3. APPS CARD
    // =========================================================================
    {
        const RectF& c = m_layout.appsCard;
        FillAndStrokeRoundRect(g, c.x, c.y, c.w, c.h, cardR, ColChildBg(), ColBorder());

        std::wstring currentDevName;
        if (m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size())) {
            currentDevName = m_devices[m_selectedDeviceIndex].friendlyName;
        }

        bool isCurrentConnected = m_pMuter && !currentDevName.empty() && m_pMuter->IsDeviceConnected(currentDevName);
        int targetCount = (m_pMuter && !currentDevName.empty())
            ? static_cast<int>(m_pMuter->GetDeviceTargets(currentDevName).size())
            : 0;

        if (!currentDevName.empty()) {
            std::wstring shortDev = currentDevName;
            if (shortDev.length() > 22) shortDev = shortDev.substr(0, 20) + L"..";
            std::wstring hdr = L"Applications for [" + shortDev + L"]";
            float hdrW = measureWidth(hdr);
            drawText(hdr, c.x + S(12.0f), c.y + S(8.0f), hdrW + S(4.0f), lineH, ColTextDisabled(), sfLeft);

            float badgeX = c.x + S(12.0f) + hdrW + S(8.0f);
            float badgeW = (std::max)(S(20.0f), c.Right() - S(12.0f) - badgeX);
            if (targetCount > 0) {
                wchar_t buf[96];
                if (isCurrentConnected) {
                    std::swprintf(buf, 96, L"\u2022 %d %s Muted", targetCount, targetCount > 1 ? L"Apps" : L"App");
                    drawText(buf, badgeX, c.y + S(8.0f), badgeW, lineH, ColStatusGreen(), sfEllipsis);
                } else {
                    std::swprintf(buf, 96, L"\u2022 %d %s Muted (Waiting)", targetCount, targetCount > 1 ? L"Apps" : L"App");
                    drawText(buf, badgeX, c.y + S(8.0f), badgeW, lineH, ColStatusAmber(), sfEllipsis);
                }
            } else {
                drawText(L"\u2022 No rules", badgeX, c.y + S(8.0f), badgeW, lineH, ColTextDisabled(), sfEllipsis);
            }
        } else {
            drawText(L"Applications (Select a device above)", c.x + S(12.0f), c.y + S(8.0f), c.w - S(24.0f), lineH, ColTextDisabled(), sfEllipsis);
        }

        // Scrollable Apps Viewport
        const RectF& vp = m_layout.appsViewport;
        GraphicsState clipState = g.Save();
        g.SetClip(Gdiplus::RectF(vp.x, vp.y, vp.w, vp.h));

        if (currentDevName.empty()) {
            drawText(L"   Please select an audio device above.", vp.x, vp.y + S(22.0f), vp.w, lineH, ColTextDisabled(), sfEllipsis);
        } else if (m_displayList.empty()) {
            drawText(L"   No active audio streams. Add applications below.", vp.x, vp.y + S(22.0f), vp.w, lineH, ColTextDisabled(), sfEllipsis);
        } else {
            bool hasSb = (m_layout.appsScrollbarThumb.h > 0.0f);
            float rowW = vp.w - (hasSb ? S(11.0f) : S(4.0f));
            float rowH = S(32.0f);
            float rowGap = S(6.0f);
            float itemY = vp.y - m_appsScrollY;

            for (size_t i = 0; i < m_displayList.size(); ++i) {
                if (itemY + rowH >= vp.y && itemY <= vp.Bottom()) {
                    const auto& app = m_displayList[i];
                    bool isHovered = (!m_comboOpen && m_hoverTarget == HoverTarget::AppRow && m_hoverIndex == static_cast<int>(i));

                    Color rowBg, borderCol, textCol;
                    if (app.isTarget) {
                        rowBg     = isHovered ? Color(255, 56, 22, 28) : Color(255, 40, 18, 24);
                        borderCol = Color(180, 190, 50, 65);
                        textCol   = Color(255, 250, 250, 255);
                    } else {
                        rowBg     = isHovered ? Color(255, 28, 30, 42) : Color(255, 20, 22, 30);
                        borderCol = Color(120, 36, 40, 54);
                        textCol   = Color(255, 195, 200, 215);
                    }

                    FillAndStrokeRoundRect(g, vp.x, itemY, rowW, rowH, S(6.0f), rowBg, borderCol, 1.0f);

                    float circleX = vp.x + S(14.0f);
                    float circleY = itemY + rowH * 0.5f;
                    if (app.isTarget) {
                        DrawCircleFilled(g, circleX, circleY, S(4.5f), Color(255, 235, 60, 75));
                    } else {
                        DrawCircleOutline(g, circleX, circleY, S(4.0f), Color(255, 130, 140, 160), S(1.2f));
                    }

                    // Right-side status tag
                    std::wstring tag;
                    Color tagCol = ColTextDisabled();
                    if (app.isTarget) {
                        tag = L"Mute";
                        tagCol = Color(255, 235, 75, 90);
                    } else if (isHovered) {
                        tag = L"+ Click to mute";
                        tagCol = Color(255, 135, 145, 175);
                    }

                    float tagReserve = 0.0f;
                    if (!tag.empty()) {
                        float tagW = measureWidth(tag);
                        tagReserve = tagW + S(20.0f);
                        drawText(tag, vp.x + rowW - tagW - S(14.0f), itemY, tagW + S(4.0f), rowH, tagCol, sfLeft);
                    }

                    drawText(app.name, vp.x + S(28.0f), itemY, (std::max)(S(20.0f), rowW - S(34.0f) - tagReserve), rowH, textCol, sfEllipsis);
                }
                itemY += rowH + rowGap;
            }
        }

        drawScrollbar(m_layout.appsScrollbarThumb, HoverTarget::AppsScrollbar, ScrollDragTarget::Apps);
        g.Restore(clipState);

        // Input Box Rounded Frame (wraps native Win32 EDIT)
        bool editFocused = (m_hEdit && GetFocus() == m_hEdit);
        FillAndStrokeRoundRect(g, m_layout.inputBox.x, m_layout.inputBox.y, m_layout.inputBox.w, m_layout.inputBox.h,
            S(6.0f), ColFrameBg(), editFocused ? ColBorderFocus() : ColBorder());

        // + Add Button
        drawButton(m_layout.addBtn, L"+ Add", HoverTarget::AddBtn);
    }

    // =========================================================================
    // 4. SETTINGS CARD
    // =========================================================================
    {
        const RectF& c = m_layout.settingsCard;
        FillAndStrokeRoundRect(g, c.x, c.y, c.w, c.h, cardR, ColChildBg(), ColBorder());

        // Start with Windows
        drawToggle(m_layout.startWithWinToggle, ToggleId::StartWithWindows,
            m_hoverTarget == HoverTarget::StartWithWindowsToggle);
        drawText(L"Start with Windows",
            m_layout.startWithWinToggle.Right() + S(8.0f), m_layout.startWithWinToggle.y,
            m_layout.startWithWinRow.Right() - m_layout.startWithWinToggle.Right() - S(8.0f),
            m_layout.startWithWinToggle.h, ColText(), sfEllipsis);

        // Notifications
        drawToggle(m_layout.notificationsToggle, ToggleId::Notifications,
            m_hoverTarget == HoverTarget::NotificationsToggle);
        drawText(L"Notifications",
            m_layout.notificationsToggle.Right() + S(8.0f), m_layout.notificationsToggle.y,
            m_layout.notificationsRow.Right() - m_layout.notificationsToggle.Right() - S(8.0f),
            m_layout.notificationsToggle.h, ColText(), sfEllipsis);

        // Unmute on Exit
        drawToggle(m_layout.unmuteOnExitToggle, ToggleId::UnmuteOnExit,
            m_hoverTarget == HoverTarget::UnmuteOnExitToggle);
        drawText(L"Unmute on Exit",
            m_layout.unmuteOnExitToggle.Right() + S(8.0f), m_layout.unmuteOnExitToggle.y,
            m_layout.unmuteOnExitRow.Right() - m_layout.unmuteOnExitToggle.Right() - S(8.0f),
            m_layout.unmuteOnExitToggle.h, ColText(), sfEllipsis);
    }

    // =========================================================================
    // 5. ACTIVITY CARD
    // =========================================================================
    {
        const RectF& c = m_layout.activityCard;
        FillAndStrokeRoundRect(g, c.x, c.y, c.w, c.h, cardR, ColChildBg(), ColBorder());

        drawText(L"Recent Activity", c.x + S(12.0f), c.y + S(10.0f), S(160.0f), lineH, ColTextDisabled(), sfLeft);
        drawButton(m_layout.clearBtn, L"Clear", HoverTarget::ClearBtn);

        const RectF& vp = m_layout.logsViewport;
        GraphicsState clipState = g.Save();
        g.SetClip(Gdiplus::RectF(vp.x, vp.y, vp.w, vp.h));

        if (m_cachedLogs.empty()) {
            drawText(L"   No audio events yet.", vp.x, vp.y + S(40.0f), vp.w, lineH, ColTextDisabled(), sfEllipsis);
        } else {
            bool hasSb = (m_layout.logsScrollbarThumb.h > 0.0f);
            float contentW = vp.w - (hasSb ? S(11.0f) : S(4.0f));
            float rowH = S(19.0f);
            float ly = vp.y - m_logsScrollY;

            for (const auto& log : m_cachedLogs) {
                if (ly + rowH >= vp.y && ly <= vp.Bottom()) {
                    std::wstring ts = L"[" + Utils::Utf8ToWString(log.timestamp) + L"]";
                    float tsW = measureWidth(ts);
                    drawText(ts, vp.x + S(4.0f), ly, tsW + S(4.0f), rowH, ColTextDisabled(), sfLeft);

                    float msgX = vp.x + S(4.0f) + tsW + S(6.0f);
                    std::wstring msgW = Utils::Utf8ToWString(log.message);
                    if (log.isAction) {
                        DrawCircleFilled(g, msgX + S(3.5f), ly + rowH * 0.5f, S(3.2f), ColStatusLogGreen());
                        float textStart = msgX + S(12.0f);
                        drawText(msgW, textStart, ly, (std::max)(S(20.0f), vp.x + contentW - textStart), rowH, ColStatusLogGreen(), sfEllipsis);
                    } else {
                        drawText(msgW, msgX, ly, (std::max)(S(20.0f), vp.x + contentW - msgX), rowH, ColText(), sfEllipsis);
                    }
                }
                ly += rowH;
            }
        }

        drawScrollbar(m_layout.logsScrollbarThumb, HoverTarget::LogsScrollbar, ScrollDragTarget::Logs);
        g.Restore(clipState);
    }

    // =========================================================================
    // 6. FLOATING COMBO DROPDOWN OVERLAY (if open)
    // =========================================================================
    if (m_comboOpen) {
        const RectF& pop = m_layout.comboPopup;
        // Subtle drop shadow
        FillRoundRect(g, pop.x + S(2.0f), pop.y + S(4.0f), pop.w, pop.h, S(6.0f), Color(90, 0, 0, 0));
        FillAndStrokeRoundRect(g, pop.x, pop.y, pop.w, pop.h, S(6.0f), ColPopupBg(), ColBorder());

        const RectF& vp = m_layout.comboViewport;
        GraphicsState clipState = g.Save();
        g.SetClip(Gdiplus::RectF(vp.x, vp.y, vp.w, vp.h));

        bool hasSb = (m_layout.comboScrollbarThumb.h > 0.0f);
        float itemW = vp.w - (hasSb ? S(9.0f) : 0.0f);
        float itemH = S(26.0f);
        float iy = vp.y - m_comboScrollY;

        for (int i = 0; i < static_cast<int>(m_devices.size()); ++i) {
            if (iy + itemH >= vp.y && iy <= vp.Bottom()) {
                bool isSelected = (m_selectedDeviceIndex == i);
                bool isHovered = (m_hoverTarget == HoverTarget::ComboItem && m_hoverIndex == i);

                if (isHovered) {
                    FillRoundRect(g, vp.x, iy, itemW, itemH, S(4.0f), ColHeaderHover());
                } else if (isSelected) {
                    FillRoundRect(g, vp.x, iy, itemW, itemH, S(4.0f), ColHeader());
                }

                const std::wstring& devW = m_devices[i].friendlyName;
                bool isManaged = m_pMuter && m_pMuter->IsDeviceManaged(devW);
                bool isConnected = m_pMuter && m_pMuter->IsDeviceConnected(devW);

                Color textCol = ColStatusNeutral();
                if (isManaged) {
                    float dX = vp.x + S(10.0f);
                    float dY = iy + itemH * 0.5f;
                    if (isConnected) {
                        DrawCircleFilled(g, dX, dY, S(3.5f), ColStatusGreen());
                        textCol = ColStatusGreen();
                    } else {
                        DrawCircleOutline(g, dX, dY, S(3.3f), ColStatusAmber(), S(1.3f));
                        textCol = ColStatusAmber();
                    }
                }
                drawText(devW, vp.x + S(22.0f), iy, (std::max)(S(20.0f), itemW - S(26.0f)), itemH, textCol, sfEllipsis);
            }
            iy += itemH;
        }

        drawScrollbar(m_layout.comboScrollbarThumb, HoverTarget::ComboScrollbar, ScrollDragTarget::Combo);
        g.Restore(clipState);
    }

    // Blit offscreen DIB to window in a single atomic copy (zero flicker)
    BitBlt(hdcPaint, 0, 0, m_bufWidth, m_bufHeight, m_memDC.Get(), 0, 0, SRCCOPY);
}

void AppUI::UpdateHoverState(int x, int y) {
    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);

    HoverTarget newTarget = HoverTarget::None;
    int newIndex = -1;

    if (m_comboOpen) {
        if (m_layout.comboScrollbarTrack.w > 0.0f && m_layout.comboScrollbarTrack.Contains(fx, fy)) {
            newTarget = HoverTarget::ComboScrollbar;
        } else if (m_layout.comboViewport.Contains(fx, fy)) {
            float relY = (fy - m_layout.comboViewport.y) + m_comboScrollY;
            int idx = static_cast<int>(relY / S(26.0f));
            if (idx >= 0 && idx < static_cast<int>(m_devices.size())) {
                newTarget = HoverTarget::ComboItem;
                newIndex = idx;
            }
        } else if (m_layout.deviceCombo.Contains(fx, fy)) {
            newTarget = HoverTarget::DeviceCombo;
        }
    } else {
        if (m_layout.masterToggle.Contains(fx, fy)) {
            newTarget = HoverTarget::MasterToggle;
        } else if (m_layout.deviceCombo.Contains(fx, fy)) {
            newTarget = HoverTarget::DeviceCombo;
        } else if (m_layout.refreshBtn.Contains(fx, fy)) {
            newTarget = HoverTarget::RefreshBtn;
        } else if (m_layout.addBtn.Contains(fx, fy)) {
            newTarget = HoverTarget::AddBtn;
        } else if (m_layout.startWithWinRow.Contains(fx, fy)) {
            newTarget = HoverTarget::StartWithWindowsToggle;
        } else if (m_layout.notificationsRow.Contains(fx, fy)) {
            newTarget = HoverTarget::NotificationsToggle;
        } else if (m_layout.unmuteOnExitRow.Contains(fx, fy)) {
            newTarget = HoverTarget::UnmuteOnExitToggle;
        } else if (m_layout.clearBtn.Contains(fx, fy)) {
            newTarget = HoverTarget::ClearBtn;
        } else if (m_layout.appsScrollbarTrack.w > 0.0f && m_layout.appsScrollbarTrack.Contains(fx, fy)) {
            newTarget = HoverTarget::AppsScrollbar;
        } else if (m_layout.logsScrollbarTrack.w > 0.0f && m_layout.logsScrollbarTrack.Contains(fx, fy)) {
            newTarget = HoverTarget::LogsScrollbar;
        } else if (m_layout.appsViewport.Contains(fx, fy) && !m_displayList.empty()) {
            float relY = (fy - m_layout.appsViewport.y) + m_appsScrollY;
            float stride = S(32.0f) + S(6.0f);
            int idx = static_cast<int>(relY / stride);
            float within = relY - static_cast<float>(idx) * stride;
            if (idx >= 0 && idx < static_cast<int>(m_displayList.size()) && within <= S(32.0f)) {
                newTarget = HoverTarget::AppRow;
                newIndex = idx;
            }
        }
    }

    if (newTarget != m_hoverTarget || newIndex != m_hoverIndex) {
        m_hoverTarget = newTarget;
        m_hoverIndex = newIndex;
        Invalidate();
    }
}

void AppUI::OnMouseMove(int x, int y) {
    if (!m_visualReady) return;

    if (!m_mouseTracking && m_hWnd) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = m_hWnd;
        TrackMouseEvent(&tme);
        m_mouseTracking = true;
    }

    if (m_scrollDrag != ScrollDragTarget::None) {
        float fy = static_cast<float>(y);
        auto dragScroll = [&](const RectF& track, const RectF& thumb, float contentH, float viewH, float& scrollY) {
            float availTrack = track.h - thumb.h;
            float maxScroll = (std::max)(0.0f, contentH - viewH);
            if (availTrack > 0.0f && maxScroll > 0.0f) {
                float thumbTop = fy - m_scrollDragOffsetY - track.y;
                float ratio = (std::max)(0.0f, (std::min)(1.0f, thumbTop / availTrack));
                scrollY = ratio * maxScroll;
            }
        };

        if (m_scrollDrag == ScrollDragTarget::Apps) {
            dragScroll(m_layout.appsScrollbarTrack, m_layout.appsScrollbarThumb, GetAppsContentHeight(), m_layout.appsViewport.h, m_appsScrollY);
        } else if (m_scrollDrag == ScrollDragTarget::Logs) {
            dragScroll(m_layout.logsScrollbarTrack, m_layout.logsScrollbarThumb, GetLogsContentHeight(), m_layout.logsViewport.h, m_logsScrollY);
        } else if (m_scrollDrag == ScrollDragTarget::Combo) {
            dragScroll(m_layout.comboScrollbarTrack, m_layout.comboScrollbarThumb, GetComboContentHeight(), m_layout.comboViewport.h, m_comboScrollY);
        }
        Invalidate();
        return;
    }

    UpdateHoverState(x, y);
}

void AppUI::OnMouseLeave() {
    m_mouseTracking = false;
    if (m_hoverTarget != HoverTarget::None || m_hoverIndex != -1) {
        m_hoverTarget = HoverTarget::None;
        m_hoverIndex = -1;
        Invalidate();
    }
}

void AppUI::OnLButtonDown(int x, int y) {
    if (!m_visualReady) return;

    UpdateHoverState(x, y);
    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);

    // If user clicks outside the EDIT box, move focus back to main window
    if (m_hEdit && GetFocus() == m_hEdit && !m_layout.inputBox.Contains(fx, fy)) {
        SetFocus(m_hWnd);
    }

    // Check scrollbar dragging first
    auto tryStartScrollDrag = [&](const RectF& track, const RectF& thumb, float contentH, float viewH, float& scrollY, ScrollDragTarget dragT) -> bool {
        if (track.w <= 0.0f || !track.Contains(fx, fy)) return false;
        if (thumb.Contains(fx, fy)) {
            m_scrollDragOffsetY = fy - thumb.y;
        } else {
            m_scrollDragOffsetY = thumb.h * 0.5f;
            float availTrack = track.h - thumb.h;
            float maxScroll = (std::max)(0.0f, contentH - viewH);
            if (availTrack > 0.0f && maxScroll > 0.0f) {
                float ratio = (std::max)(0.0f, (std::min)(1.0f, (fy - m_scrollDragOffsetY - track.y) / availTrack));
                scrollY = ratio * maxScroll;
            }
        }
        m_scrollDrag = dragT;
        SetCapture(m_hWnd);
        Invalidate();
        return true;
    };

    if (m_comboOpen) {
        if (tryStartScrollDrag(m_layout.comboScrollbarTrack, m_layout.comboScrollbarThumb, GetComboContentHeight(), m_layout.comboViewport.h, m_comboScrollY, ScrollDragTarget::Combo)) {
            return;
        }
        if (m_hoverTarget == HoverTarget::ComboItem && m_hoverIndex >= 0 && m_hoverIndex < static_cast<int>(m_devices.size())) {
            m_selectedDeviceIndex = m_hoverIndex;
            m_comboOpen = false;
            m_appsScrollY = 0.0f;
            m_cachedSessions.clear();
            m_sessionsDirty = true;
            SaveConfigFromUI();
            RefreshActiveSessions();
            if (m_hEdit) ShowWindow(m_hEdit, SW_SHOW);
            UpdateHoverState(x, y);
            Invalidate();
            return;
        }
        // Clicked outside combo popup (or on combo button itself) -> close popup
        m_comboOpen = false;
        if (m_hEdit) ShowWindow(m_hEdit, SW_SHOW);
        UpdateHoverState(x, y);
        Invalidate();
        return;
    }

    if (tryStartScrollDrag(m_layout.appsScrollbarTrack, m_layout.appsScrollbarThumb, GetAppsContentHeight(), m_layout.appsViewport.h, m_appsScrollY, ScrollDragTarget::Apps)) {
        return;
    }
    if (tryStartScrollDrag(m_layout.logsScrollbarTrack, m_layout.logsScrollbarThumb, GetLogsContentHeight(), m_layout.logsViewport.h, m_logsScrollY, ScrollDragTarget::Logs)) {
        return;
    }

    // Clicking anywhere on the rounded input box focuses the native EDIT
    if (m_layout.inputBox.Contains(fx, fy) && m_hEdit) {
        SetFocus(m_hEdit);
        return;
    }

    m_pressedTarget = m_hoverTarget;
    m_pressedIndex = m_hoverIndex;

    if (m_pressedTarget == HoverTarget::DeviceCombo) {
        m_comboOpen = true;
        // Hide child EDIT if combo popup would visually overlap it
        if (m_hEdit && m_layout.comboPopup.Bottom() > m_layout.inputBox.y) {
            ShowWindow(m_hEdit, SW_HIDE);
        }
        m_pressedTarget = HoverTarget::None;
        UpdateHoverState(x, y);
        Invalidate();
        return;
    }

    if (m_pressedTarget != HoverTarget::None) {
        SetCapture(m_hWnd);
        Invalidate();
    }
}

void AppUI::OnLButtonUp(int x, int y) {
    if (!m_visualReady) return;

    if (m_scrollDrag != ScrollDragTarget::None) {
        m_scrollDrag = ScrollDragTarget::None;
        ReleaseCapture();
        UpdateHoverState(x, y);
        Invalidate();
        return;
    }

    HoverTarget pressed = m_pressedTarget;
    int pressedIdx = m_pressedIndex;
    m_pressedTarget = HoverTarget::None;
    m_pressedIndex = -1;
    if (GetCapture() == m_hWnd) {
        ReleaseCapture();
    }

    UpdateHoverState(x, y);

    if (pressed == HoverTarget::None || pressed != m_hoverTarget) {
        Invalidate();
        return;
    }

    switch (pressed) {
    case HoverTarget::MasterToggle:
        m_isMuterEnabled = !m_isMuterEnabled;
        SaveConfigFromUI();
        StartAnimTimer();
        SyncLogsFromMuter(false);
        break;

    case HoverTarget::RefreshBtn:
        RefreshDevices();
        SaveConfigFromUI();
        break;

    case HoverTarget::AppRow:
        if (pressedIdx == m_hoverIndex && pressedIdx >= 0 && pressedIdx < static_cast<int>(m_displayList.size()) &&
            m_selectedDeviceIndex >= 0 && m_selectedDeviceIndex < static_cast<int>(m_devices.size()) &&
            m_pMuter && m_pConfig) {
            const std::wstring currentDevName = m_devices[m_selectedDeviceIndex].friendlyName;
            const auto app = m_displayList[pressedIdx];
            if (app.isTarget) {
                m_pMuter->RemoveTargetProcess(currentDevName, app.name);
                auto updated = m_pMuter->GetDeviceTargets(currentDevName);
                if (updated.empty()) {
                    m_pConfig->deviceTargets.erase(currentDevName);
                    RefreshDevices();
                } else {
                    m_pConfig->deviceTargets[currentDevName] = std::move(updated);
                }
            } else {
                m_pMuter->AddTargetProcess(currentDevName, app.name);
                m_pConfig->deviceTargets[currentDevName] = m_pMuter->GetDeviceTargets(currentDevName);
            }
            SaveConfigFromUI();
            RefreshActiveSessions();
            SyncLogsFromMuter(false);
        }
        break;

    case HoverTarget::AddBtn:
        AddCustomProcessFromInput();
        break;

    case HoverTarget::StartWithWindowsToggle:
        m_startWithWindows = !m_startWithWindows;
        SaveConfigFromUI();
        StartAnimTimer();
        break;

    case HoverTarget::NotificationsToggle:
        m_showNotifications = !m_showNotifications;
        SaveConfigFromUI();
        StartAnimTimer();
        break;

    case HoverTarget::UnmuteOnExitToggle:
        m_unmuteOnExit = !m_unmuteOnExit;
        SaveConfigFromUI();
        StartAnimTimer();
        break;

    case HoverTarget::ClearBtn:
        if (m_pMuter) {
            m_pMuter->ClearLogs();
            m_cachedLogs.clear();
            m_cachedLogRevision = m_pMuter->GetLogRevision();
            m_logsScrollY = 0.0f;
        }
        break;

    default:
        break;
    }

    Invalidate();
}

void AppUI::OnMouseWheel(int x, int y, short delta, bool horizontal) {
    if (!m_visualReady || horizontal) return;

    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);
    float step = -static_cast<float>(delta) / 120.0f * S(32.0f);

    if (m_comboOpen) {
        if (m_layout.comboPopup.Contains(fx, fy)) {
            m_comboScrollY += step;
            ClampScrollOffsets();
            UpdateHoverState(x, y);
            Invalidate();
        }
        return;
    }

    if (m_layout.appsViewport.Contains(fx, fy)) {
        m_appsScrollY += step;
        ClampScrollOffsets();
        UpdateHoverState(x, y);
        Invalidate();
    } else if (m_layout.logsViewport.Contains(fx, fy)) {
        m_logsScrollY += step;
        ClampScrollOffsets();
        Invalidate();
    }
}

bool AppUI::OnKeyDown(WPARAM vk) {
    if (!m_visualReady) return false;
    if (m_comboOpen && vk == VK_ESCAPE) {
        m_comboOpen = false;
        if (m_hEdit) ShowWindow(m_hEdit, SW_SHOW);
        Invalidate();
        return true;
    }
    return false;
}

bool AppUI::OnSetCursor(HWND hWnd, UINT hitTest) {
    if (hitTest != HTCLIENT || !m_visualReady) return false;
    bool clickable = (m_hoverTarget != HoverTarget::None);
    SetCursor(LoadCursorW(nullptr, clickable ? IDC_HAND : IDC_ARROW));
    return true;
}
