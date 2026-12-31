// Copyright (c) 2026 Arda Ceylan. All rights reserved.
// Licensed under the Apache License, Version 2.0 (the "License").
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "AudioSessionMuter.h"
#include "Config.h"
#include "Utils.h"

class AppUI {
public:
    static constexpr int kBaseWindowWidth  = 480;
    static constexpr int kBaseWindowHeight = 650;

    static constexpr UINT_PTR kTimerAnimId    = 2002;
    static constexpr UINT_PTR kTimerSessionId = 2003;

    AppUI(AudioSessionMuter* muter, AppConfig* config);
    ~AppUI();

    AppUI(const AppUI&) = delete;
    AppUI& operator=(const AppUI&) = delete;

    // Non-visual initialization (safe to call even when starting minimized — zero GDI+ usage)
    void Initialize();
    void SyncUIFromConfig();
    void RefreshDevices();

    // Visual resource lifecycle (lazy init on Show, full release on HideToTray)
    bool EnsureVisualResources(HWND hWnd);
    void ReleaseVisualResources();
    bool HasVisualResources() const noexcept { return m_visualReady; }

    // DPI & Layout updates
    void OnDpiChanged(UINT newDpi);
    void OnSizeChanged();

    // Win32 Event Handlers
    void Paint(HDC hdcPaint);
    void OnMouseMove(int x, int y);
    void OnMouseLeave();
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnMouseWheel(int x, int y, short delta, bool horizontal);
    bool OnKeyDown(WPARAM vk);
    bool OnTimer(UINT_PTR timerId);
    HBRUSH OnCtlColorEdit(HDC hdc, HWND hCtrl);
    bool OnSetCursor(HWND hWnd, UINT hitTest);

    // Triggered by audio engine when a new log arrives while visible
    void NotifyActivityUpdated();

private:
    struct RectF {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;

        float Right() const noexcept { return x + w; }
        float Bottom() const noexcept { return y + h; }
        bool Contains(float px, float py) const noexcept {
            return px >= x && px < (x + w) && py >= y && py < (y + h);
        }
    };

    struct DisplayApp {
        std::wstring name;
        bool isTarget = false;
        bool isActive = false;
        DWORD pid = 0;
    };

    enum class ToggleId {
        Master = 0,
        StartWithWindows = 1,
        Notifications = 2,
        UnmuteOnExit = 3,
        Count = 4
    };

    enum class HoverTarget {
        None,
        MasterToggle,
        DeviceCombo,
        RefreshBtn,
        AppRow,
        AddBtn,
        StartWithWindowsToggle,
        NotificationsToggle,
        UnmuteOnExitToggle,
        ClearBtn,
        ComboItem,
        AppsScrollbar,
        LogsScrollbar,
        ComboScrollbar
    };

    enum class ScrollDragTarget {
        None,
        Apps,
        Logs,
        Combo
    };

    struct LayoutMetrics {
        float clientW = 464.0f;
        float clientH = 611.0f;

        RectF headerCard;
        RectF masterToggle;

        RectF deviceCard;
        RectF deviceCombo;
        RectF refreshBtn;

        RectF appsCard;
        RectF appsViewport;
        RectF appsScrollbarTrack;
        RectF appsScrollbarThumb;
        RectF inputBox;
        RectF addBtn;

        RectF settingsCard;
        RectF startWithWinToggle;
        RectF startWithWinRow;
        RectF notificationsToggle;
        RectF notificationsRow;
        RectF unmuteOnExitToggle;
        RectF unmuteOnExitRow;

        RectF activityCard;
        RectF clearBtn;
        RectF logsViewport;
        RectF logsScrollbarTrack;
        RectF logsScrollbarThumb;

        RectF comboPopup;
        RectF comboViewport;
        RectF comboScrollbarTrack;
        RectF comboScrollbarThumb;
    };

    struct GdiPlusState; // Defined in AppUI.cpp to keep <gdiplus.h> isolated & delay-loaded

    float S(float px) const noexcept { return px * m_dpiScale; }
    void ComputeLayout();
    void RebuildBackbuffer();
    void CreateEditControl();
    void DestroyEditControl();
    void PositionEditControl();
    void SyncEditFont();
    void SaveConfigFromUI();
    void RefreshActiveSessions();
    void RebuildDisplayList();
    void SyncLogsFromMuter(bool stickToBottom);
    void AddCustomProcessFromInput();
    void Invalidate();
    void StartAnimTimer();
    void StopAnimTimer();
    bool StepAnimations();

    void UpdateHoverState(int x, int y);
    float GetAppsContentHeight() const;
    float GetLogsContentHeight() const;
    float GetComboContentHeight() const;
    void ClampScrollOffsets();

    // Edit subclass procedure (Enter key submit + dark placeholder hint)
    static LRESULT CALLBACK EditSubclassProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    AudioSessionMuter* m_pMuter = nullptr;
    AppConfig* m_pConfig = nullptr;

    HWND m_hWnd = nullptr;
    HWND m_hEdit = nullptr;
    WNDPROC m_origEditProc = nullptr;
    bool m_visualReady = false;
    bool m_mouseTracking = false;

    UINT m_dpi = 96;
    float m_dpiScale = 1.0f;
    int m_bufWidth = 0;
    int m_bufHeight = 0;

    // GDI / GDI+ resources (strictly destroyed before GdiplusShutdown)
    ULONG_PTR m_gdiplusToken = 0;
    bool m_gdiplusInitialized = false;
    std::unique_ptr<GdiPlusState> m_gdip;
    Utils::ScopedDC m_memDC;
    Utils::ScopedHBitmap m_backbuffer;
    HBITMAP m_oldBitmap = nullptr;
    Utils::ScopedHFont m_editFont;
    Utils::ScopedHBrush m_editBgBrush;

    // Application state
    std::vector<AudioDeviceInfo> m_devices;
    int m_selectedDeviceIndex = -1;
    std::wstring m_savedEditText;

    bool m_isMuterEnabled = false;
    bool m_startWithWindows = false;
    bool m_showNotifications = true;
    bool m_startMinimized = false;
    bool m_unmuteOnExit = true;

    // Cached state (cleared & shrunk on HideToTray)
    std::vector<ActiveSessionInfo> m_cachedSessions;
    std::vector<DisplayApp> m_displayList;
    bool m_sessionsDirty = true;

    std::vector<LogEntry> m_cachedLogs;
    uint64_t m_cachedLogRevision = 0;

    // Toggle animation states & timing
    float m_toggleAnim[static_cast<size_t>(ToggleId::Count)] = { 0.0f, 0.0f, 1.0f, 1.0f };
    bool m_animTimerRunning = false;
    LARGE_INTEGER m_qpcFreq{};
    LARGE_INTEGER m_lastAnimTick{};

    // Interactive state
    LayoutMetrics m_layout{};
    HoverTarget m_hoverTarget = HoverTarget::None;
    int m_hoverIndex = -1;
    HoverTarget m_pressedTarget = HoverTarget::None;
    int m_pressedIndex = -1;
    bool m_comboOpen = false;

    // Scroll state (in physical pixels)
    float m_appsScrollY = 0.0f;
    float m_logsScrollY = 0.0f;
    float m_comboScrollY = 0.0f;
    ScrollDragTarget m_scrollDrag = ScrollDragTarget::None;
    float m_scrollDragOffsetY = 0.0f;
};
