// Copyright (c) 2026 Arda Ceylan. All rights reserved.
// Licensed under the Apache License, Version 2.0 (the "License").
// SPDX-License-Identifier: Apache-2.0

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <mutex>
#include <string>
#include <vector>

#ifdef _DEBUG
#include <crtdbg.h>
#endif

#include "AudioSessionMuter.h"
#include "Config.h"
#include "AppUI.h"
#include "Utils.h"
#include "resource.h"

#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "Dwmapi.lib")

#define WM_TRAYICON           (WM_USER + 100)
#define WM_APP_MUTE_NOTIFY    (WM_APP + 1)
#define WM_APP_DEVICE_CHANGED (WM_APP + 2)

#define ID_TRAY_SHOW           1001
#define ID_TRAY_AUTOSTART      1002
#define ID_TRAY_UNMUTE_ON_EXIT 1003
#define ID_TRAY_EXIT           1004

#define IDT_DEVICE_REFRESH     2001

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif

struct MuteNotificationPayload {
    std::wstring devName;
    std::wstring procName;
    DWORD pid = 0;
};

static HWND             g_hWnd = nullptr;
static NOTIFYICONDATAW  g_nid = {};
static bool             g_isWindowVisible = false;
static UINT             g_wmShowDashboard = 0;

static AppUI*           g_pGlobalAppUI = nullptr;
static AppConfig*       g_pGlobalConfig = nullptr;

// Leak-free thread-safe notification queue (avoids raw new/delete across PostMessage)
static std::mutex                           g_notifyMutex;
static std::vector<MuteNotificationPayload> g_notifyQueue;

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

void ApplyWindowDpiSizeAndCenter(HWND hWnd) {
    UINT dpi = GetDpiForWindow(hWnd);
    if (dpi == 0) dpi = 96;

    int winW = MulDiv(AppUI::kBaseWindowWidth, static_cast<int>(dpi), 96);
    int winH = MulDiv(AppUI::kBaseWindowHeight, static_cast<int>(dpi), 96);

    RECT workArea{};
    HMONITOR hMon = MonitorFromWindow(hWnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
    } else {
        workArea = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }

    int posX = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
    int posY = workArea.top  + ((workArea.bottom - workArea.top) - winH) / 2;
    SetWindowPos(hWnd, nullptr, posX, posY, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
}

void ShowDashboard() {
    if (!g_hWnd) return;

    if (g_pGlobalAppUI) {
        g_pGlobalAppUI->SyncUIFromConfig();
        if (!g_pGlobalAppUI->HasVisualResources()) {
            g_pGlobalAppUI->EnsureVisualResources(g_hWnd);
        }
    }

    ShowWindow(g_hWnd, SW_SHOW);
    UpdateWindow(g_hWnd);
    SetForegroundWindow(g_hWnd);
    g_isWindowVisible = true;
}

void HideToTray() {
    if (!g_hWnd) return;

    ShowWindow(g_hWnd, SW_HIDE);
    g_isWindowVisible = false;

    // Truly release GDI+, offscreen backbuffer DIB, child EDIT, and UI caches
    if (g_pGlobalAppUI) {
        g_pGlobalAppUI->ReleaseVisualResources();
    }
}

void InitTrayIcon(HWND hWnd) {
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hWnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP_ICON));
    if (!g_nid.hIcon) {
        g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    wcscpy_s(g_nid.szTip, L"SonarCord - Audio Session Muter");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

void RemoveTrayIcon() {
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

void ShowTrayNotification(const std::wstring& title, const std::wstring& message) {
    if (!g_pGlobalConfig || !g_pGlobalConfig->showNotifications) return;

    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags |= NIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, message.c_str(), _TRUNCATE);
    nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void ShowTrayMenu(HWND hWnd) {
    POINT pt{};
    GetCursorPos(&pt);
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AppendMenuW(hMenu, MF_STRING, ID_TRAY_SHOW, g_isWindowVisible ? L"Hide Dashboard" : L"Show Dashboard");

    bool autoStart = AppConfig::IsAutoStartEnabled();
    AppendMenuW(hMenu, MF_STRING | (autoStart ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_AUTOSTART, L"Start with Windows");

    bool unmuteOnExit = g_pGlobalConfig ? g_pGlobalConfig->unmuteOnExit : true;
    AppendMenuW(hMenu, MF_STRING | (unmuteOnExit ? MF_CHECKED : MF_UNCHECKED), ID_TRAY_UNMUTE_ON_EXIT, L"Unmute on Exit");

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, ID_TRAY_EXIT, L"Exit");

    SetForegroundWindow(hWnd);
    int cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hWnd, nullptr);
    DestroyMenu(hMenu);

    if (cmd == ID_TRAY_SHOW) {
        if (g_isWindowVisible) {
            HideToTray();
        } else {
            ShowDashboard();
        }
    } else if (cmd == ID_TRAY_AUTOSTART) {
        bool newStatus = !AppConfig::IsAutoStartEnabled();
        AppConfig::SetAutoStart(newStatus);
        if (g_pGlobalConfig) {
            g_pGlobalConfig->startWithWindows = newStatus;
            g_pGlobalConfig->Save();
        }
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->SyncUIFromConfig();
        }
    } else if (cmd == ID_TRAY_UNMUTE_ON_EXIT) {
        if (g_pGlobalConfig) {
            g_pGlobalConfig->unmuteOnExit = !g_pGlobalConfig->unmuteOnExit;
            g_pGlobalConfig->Save();
        }
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->SyncUIFromConfig();
        }
    } else if (cmd == ID_TRAY_EXIT) {
        PostQuitMessage(0);
    }
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, PWSTR lpCmdLine, int /*nShowCmd*/) {
#ifdef _DEBUG
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

    // Enable Per-Monitor V2 DPI Awareness for crisp UI on all displays
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    g_wmShowDashboard = RegisterWindowMessageW(L"SonarCord_ShowDashboard_Msg");

    // 0. Single Instance Check via Named Mutex
    Utils::ScopedHandle singleInstanceMutex(CreateMutexW(nullptr, TRUE, L"Local\\SonarCord_SingleInstance_Mutex"));
    if (singleInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existingWnd = FindWindowW(L"SonarCordClass", nullptr);
        if (existingWnd) {
            PostMessageW(existingWnd, g_wmShowDashboard, 0, 0);
        }
        return 0;
    }

    // 1. Load Configuration
    AppConfig config;
    config.Load();
    g_pGlobalConfig = &config;

    // 2. Initialize Audio Session Muter (WASAPI COM only — lightweight headless core)
    AudioSessionMuter muter;
    if (!muter.Initialize()) {
        MessageBoxW(nullptr, L"Failed to initialize Audio Session Muter!", L"SonarCord Error", MB_ICONERROR);
        return 1;
    }

    muter.SetNotificationCallback([](const std::wstring& devName, const std::wstring& procName, DWORD pid) {
        if (!g_hWnd) return;
        {
            std::lock_guard<std::mutex> lock(g_notifyMutex);
            if (g_notifyQueue.size() < 32) {
                g_notifyQueue.push_back({ devName, procName, pid });
            }
        }
        PostMessageW(g_hWnd, WM_APP_MUTE_NOTIFY, 0, 0);
    });

    muter.SetDeviceChangedCallback([]() {
        if (g_hWnd) {
            PostMessageW(g_hWnd, WM_APP_DEVICE_CHANGED, 0, 0);
        }
    });

    // 3. Register and Create Win32 Window (no D3D11, no GDI+ loaded yet!)
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = 0;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR | LR_SHARED
    ));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"SonarCordClass";

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"Failed to register window class!", L"SonarCord Error", MB_ICONERROR);
        muter.Shutdown(config.unmuteOnExit);
        return 1;
    }

    g_hWnd = CreateWindowW(
        wc.lpszClassName, L"SonarCord",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, AppUI::kBaseWindowWidth, AppUI::kBaseWindowHeight,
        nullptr, nullptr, wc.hInstance, nullptr
    );

    if (!g_hWnd) {
        MessageBoxW(nullptr, L"Failed to create window!", L"SonarCord Error", MB_ICONERROR);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        muter.Shutdown(config.unmuteOnExit);
        return 1;
    }

    // Apply DPI-aware window dimensions & center on monitor
    ApplyWindowDpiSizeAndCenter(g_hWnd);

    // Dark Titlebar (DWM Dark Mode)
    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(g_hWnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    COLORREF captionColor = RGB(20, 22, 28);
    DwmSetWindowAttribute(g_hWnd, DWMWA_CAPTION_COLOR, &captionColor, sizeof(captionColor));

    // 4. Initialize Non-Visual UI Controller (zero GDI+ usage yet)
    AppUI appUI(&muter, &config);
    appUI.Initialize();
    g_pGlobalAppUI = &appUI;

    // 5. Initialize System Tray Icon
    InitTrayIcon(g_hWnd);

    // 6. Check Start Minimized (when true, gdiplus.dll is not even loaded!)
    std::wstring cmdLine(lpCmdLine ? lpCmdLine : L"");
    bool startMinimized = (cmdLine.find(L"--minimized") != std::wstring::npos) || config.startMinimized;

    if (startMinimized) {
        ShowWindow(g_hWnd, SW_HIDE);
        g_isWindowVisible = false;
    } else {
        ShowDashboard();
    }

    // 7. Pure Event-Driven Message Loop (0.0% CPU at idle, both hidden and visible)
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 8. Clean Shutdown (strict destruction order, zero leaks)
    appUI.ReleaseVisualResources();
    g_pGlobalAppUI = nullptr;
    g_pGlobalConfig = nullptr;

    RemoveTrayIcon();
    DestroyWindow(g_hWnd);
    g_hWnd = nullptr;
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    muter.Shutdown(config.unmuteOnExit);

    {
        std::lock_guard<std::mutex> lock(g_notifyMutex);
        g_notifyQueue.clear();
        g_notifyQueue.shrink_to_fit();
    }

    return 0;
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_wmShowDashboard != 0 && msg == g_wmShowDashboard) {
        ShowDashboard();
        return 0;
    }

    switch (msg) {
    case WM_ERASEBKGND:
        return 1; // Fully double-buffered in WM_PAINT (prevents white flash)

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hWnd, &ps);
        if (g_pGlobalAppUI && g_pGlobalAppUI->HasVisualResources()) {
            g_pGlobalAppUI->Paint(hdc);
        }
        EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT:
        if (g_pGlobalAppUI) {
            if (HBRUSH hBr = g_pGlobalAppUI->OnCtlColorEdit(reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam))) {
                return reinterpret_cast<LRESULT>(hBr);
            }
        }
        break;

    case WM_SETCURSOR:
        if (g_pGlobalAppUI && g_pGlobalAppUI->OnSetCursor(hWnd, LOWORD(lParam))) {
            return TRUE;
        }
        break;

    case WM_MOUSEMOVE:
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        }
        return 0;

    case WM_MOUSELEAVE:
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->OnMouseLeave();
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->OnLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        }
        return 0;

    case WM_LBUTTONUP:
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->OnLButtonUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        }
        return 0;

    case WM_MOUSEWHEEL: {
        if (g_pGlobalAppUI) {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hWnd, &pt);
            g_pGlobalAppUI->OnMouseWheel(pt.x, pt.y, GET_WHEEL_DELTA_WPARAM(wParam), false);
        }
        return 0;
    }

    case WM_KEYDOWN:
        if (g_pGlobalAppUI && g_pGlobalAppUI->OnKeyDown(wParam)) {
            return 0;
        }
        break;

    case WM_DPICHANGED: {
        UINT newDpi = HIWORD(wParam);
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
            SetWindowPos(
                hWnd, nullptr,
                suggested->left, suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
        }
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->OnDpiChanged(newDpi);
        }
        return 0;
    }

    case WM_APP_MUTE_NOTIFY: {
        std::vector<MuteNotificationPayload> pending;
        {
            std::lock_guard<std::mutex> lock(g_notifyMutex);
            pending.swap(g_notifyQueue);
        }
        for (const auto& payload : pending) {
            std::wstring msgText = payload.procName + L" muted on " + payload.devName;
            ShowTrayNotification(L"SonarCord", msgText);
        }
        if (g_pGlobalAppUI) {
            g_pGlobalAppUI->NotifyActivityUpdated();
        }
        return 0;
    }

    case WM_APP_DEVICE_CHANGED:
        // Debounce rapid-fire hotplug events (coalesce multiple events into 1 refresh after 250ms)
        SetTimer(hWnd, IDT_DEVICE_REFRESH, 250, nullptr);
        return 0;

    case WM_TIMER:
        if (wParam == IDT_DEVICE_REFRESH) {
            KillTimer(hWnd, IDT_DEVICE_REFRESH);
            if (g_pGlobalAppUI) {
                g_pGlobalAppUI->RefreshDevices();
            }
            return 0;
        }
        if (g_pGlobalAppUI && g_pGlobalAppUI->OnTimer(wParam)) {
            return 0;
        }
        return 0;

    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            HideToTray();
        } else if (g_pGlobalAppUI && g_pGlobalAppUI->HasVisualResources()) {
            g_pGlobalAppUI->OnSizeChanged();
        }
        return 0;

    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_MINIMIZE) {
            HideToTray();
            return 0;
        }
        break;

    case WM_CLOSE:
        HideToTray();
        return 0;

    case WM_TRAYICON:
        if (lParam == WM_LBUTTONUP) {
            if (g_isWindowVisible) {
                HideToTray();
            } else {
                ShowDashboard();
            }
        } else if (lParam == WM_RBUTTONUP) {
            ShowTrayMenu(hWnd);
        }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}
