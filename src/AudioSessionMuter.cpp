// Copyright (c) 2026 Arda Ceylan. All rights reserved.
// Licensed under the Apache License, Version 2.0 (the "License").
// SPDX-License-Identifier: Apache-2.0

#include "AudioSessionMuter.h"
#include <algorithm>
#include <cstdio>

AudioSessionMuter::AudioSessionMuter() = default;

AudioSessionMuter::~AudioSessionMuter() {
    Shutdown(false);
}

bool AudioSessionMuter::Initialize() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        m_comInitialized = true;
    } else if (hr == RPC_E_CHANGED_MODE) {
        m_comInitialized = false; // COM was initialized elsewhere in MTA mode
    } else {
        AddLog("ERROR: Failed to initialize COM!");
        return false;
    }

    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, IID_PPV_ARGS(&m_pEnumerator));
    if (FAILED(hr) || !m_pEnumerator) {
        AddLog("ERROR: Failed to create MMDeviceEnumerator!");
        if (m_comInitialized) {
            CoUninitialize();
            m_comInitialized = false;
        }
        return false;
    }

    // Register audio endpoint listener (detects hotplugged / virtual audio devices)
    if (!m_pEndpointHandler) {
        m_pEndpointHandler = new AudioEndpointNotificationHandler(this);
        m_pEnumerator->RegisterEndpointNotificationCallback(m_pEndpointHandler);
    }

    AddLog("Audio controller initialized.");
    return true;
}

void AudioSessionMuter::Shutdown(bool unmuteOnExit) {
    // Move COM objects out under lock, then unregister/release outside lock to prevent callback deadlocks
    std::vector<std::pair<ComPtr<IAudioSessionManager2>, AudioSessionNotificationHandler*>> sessionHandlersToRelease;
    ComPtr<IMMDeviceEnumerator> enumeratorToRelease;
    AudioEndpointNotificationHandler* endpointHandlerToRelease = nullptr;
    bool shouldUninitCom = false;

    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);

        if (unmuteOnExit) {
            UnmuteAllTargets();
        }

        // Detach parent pointers first so in-flight WASAPI callbacks exit immediately
        for (auto& [name, dev] : m_managedDevices) {
            if (dev.pNotificationHandler) {
                dev.pNotificationHandler->DetachParent();
                sessionHandlersToRelease.emplace_back(std::move(dev.pSessionManager), dev.pNotificationHandler);
                dev.pNotificationHandler = nullptr;
            }
            dev.pSessionManager.Reset();
            dev.pDevice.Reset();
            dev.isConnected = false;
        }
        m_managedDevices.clear();

        if (m_pEndpointHandler) {
            m_pEndpointHandler->DetachParent();
            endpointHandlerToRelease = m_pEndpointHandler;
            m_pEndpointHandler = nullptr;
        }

        enumeratorToRelease = std::move(m_pEnumerator);
        m_onMutedCallback = nullptr;
        m_onDeviceChangedCallback = nullptr;

        shouldUninitCom = m_comInitialized;
        m_comInitialized = false;
    }

    for (auto& [mgr, handler] : sessionHandlersToRelease) {
        if (mgr && handler) {
            mgr->UnregisterSessionNotification(handler);
        }
        if (handler) {
            handler->Release();
        }
    }
    sessionHandlersToRelease.clear();

    if (enumeratorToRelease && endpointHandlerToRelease) {
        enumeratorToRelease->UnregisterEndpointNotificationCallback(endpointHandlerToRelease);
    }
    if (endpointHandlerToRelease) {
        endpointHandlerToRelease->Release();
    }
    enumeratorToRelease.Reset();

    if (shouldUninitCom) {
        CoUninitialize();
    }
}

void AudioSessionMuter::SetEnabled(bool enable) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (m_isEnabled == enable) return;
    m_isEnabled = enable;
    if (m_isEnabled) {
        AddLog("Muter enabled - Watching audio sessions.");
        ScanAndMuteAllManagedDevices();
    } else {
        AddLog("Muter paused - Restoring audio for target sessions.");
        UnmuteAllTargets();
    }
}

bool AudioSessionMuter::IsEnabled() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_isEnabled;
}

std::wstring AudioSessionMuter::GetProcessNameFromPid(DWORD pid) {
    if (pid == 0) return {};
    Utils::ScopedHandle hProcess(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProcess) return {};

    WCHAR processPath[MAX_PATH];
    DWORD size = MAX_PATH;
    if (QueryFullProcessImageNameW(hProcess.Get(), 0, processPath, &size)) {
        return Utils::ExtractFileName(std::wstring_view(processPath, size));
    }
    return {};
}

std::vector<AudioDeviceInfo> AudioSessionMuter::EnumerateRenderDevices() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::vector<AudioDeviceInfo> devices;
    if (!m_pEnumerator) return devices;

    ComPtr<IMMDeviceCollection> pCollection;
    HRESULT hr = m_pEnumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &pCollection);
    if (FAILED(hr) || !pCollection) return devices;

    UINT count = 0;
    pCollection->GetCount(&count);
    devices.reserve(count);

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> pDevice;
        if (SUCCEEDED(pCollection->Item(i, &pDevice)) && pDevice) {
            LPWSTR pstrId = nullptr;
            pDevice->GetId(&pstrId);

            ComPtr<IPropertyStore> pProps;
            std::wstring friendlyName = L"Unknown Device";
            if (SUCCEEDED(pDevice->OpenPropertyStore(STGM_READ, &pProps)) && pProps) {
                PROPVARIANT varName;
                PropVariantInit(&varName);
                if (SUCCEEDED(pProps->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.pwszVal) {
                    friendlyName = varName.pwszVal;
                }
                PropVariantClear(&varName);
            }

            AudioDeviceInfo info;
            info.id = pstrId ? pstrId : L"";
            info.friendlyName = std::move(friendlyName);
            devices.push_back(std::move(info));

            if (pstrId) CoTaskMemFree(pstrId);
        }
    }
    return devices;
}

void AudioSessionMuter::AttachDeviceInternal(ManagedDevice& dev, const std::wstring& knownDeviceId) {
    if (!m_pEnumerator || dev.friendlyName.empty()) return;

    ComPtr<IMMDevice> pMatchedDevice;

    // Fast path: directly open known device ID without re-enumerating endpoints
    if (!knownDeviceId.empty()) {
        m_pEnumerator->GetDevice(knownDeviceId.c_str(), &pMatchedDevice);
    }

    // Fallback: single-pass endpoint scan (exact match preferred, first substring match cached)
    if (!pMatchedDevice) {
        std::wstring lowerTarget = Utils::ToLower(dev.friendlyName);
        ComPtr<IMMDeviceCollection> pCollection;
        if (SUCCEEDED(m_pEnumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &pCollection)) && pCollection) {
            UINT count = 0;
            pCollection->GetCount(&count);
            ComPtr<IMMDevice> pSubstringFallback;

            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> pDevice;
                if (SUCCEEDED(pCollection->Item(i, &pDevice)) && pDevice) {
                    ComPtr<IPropertyStore> pProps;
                    if (SUCCEEDED(pDevice->OpenPropertyStore(STGM_READ, &pProps)) && pProps) {
                        PROPVARIANT varName;
                        PropVariantInit(&varName);
                        if (SUCCEEDED(pProps->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.pwszVal) {
                            std::wstring lowerName = Utils::ToLower(varName.pwszVal);
                            if (lowerName == lowerTarget) {
                                pMatchedDevice = pDevice;
                                PropVariantClear(&varName);
                                break;
                            }
                            if (!pSubstringFallback && lowerName.find(lowerTarget) != std::wstring::npos) {
                                pSubstringFallback = pDevice;
                            }
                        }
                        PropVariantClear(&varName);
                    }
                }
            }

            if (!pMatchedDevice) {
                pMatchedDevice = std::move(pSubstringFallback);
            }
        }
    }

    if (!pMatchedDevice) {
        dev.isConnected = false;
        return;
    }

    DetachDeviceInternal(dev);

    dev.pDevice = std::move(pMatchedDevice);
    HRESULT hr = dev.pDevice->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, NULL,
        reinterpret_cast<void**>(dev.pSessionManager.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !dev.pSessionManager) {
        dev.pDevice.Reset();
        dev.isConnected = false;
        return;
    }

    dev.pNotificationHandler = new AudioSessionNotificationHandler(this, dev.friendlyName);
    dev.pSessionManager->RegisterSessionNotification(dev.pNotificationHandler);

    dev.isConnected = true;
    AddLog("Attached to device: " + Utils::WStringToUtf8(dev.friendlyName));

    if (m_isEnabled) {
        ScanAndMuteDevice(dev.friendlyName);
    }
}

void AudioSessionMuter::DetachDeviceInternal(ManagedDevice& dev) {
    if (dev.pNotificationHandler) {
        dev.pNotificationHandler->DetachParent();
        if (dev.pSessionManager) {
            dev.pSessionManager->UnregisterSessionNotification(dev.pNotificationHandler);
        }
        dev.pNotificationHandler->Release();
        dev.pNotificationHandler = nullptr;
    }
    dev.pSessionManager.Reset();
    dev.pDevice.Reset();
    dev.isConnected = false;
}

void AudioSessionMuter::SyncManagedDevicesWithSystem() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto sysDevs = EnumerateRenderDevices();

    for (auto& [name, dev] : m_managedDevices) {
        if (dev.targetProcesses.empty()) continue;

        std::wstring matchedId;
        std::wstring lowerTarget = Utils::ToLower(name);
        for (const auto& s : sysDevs) {
            std::wstring lowerSys = Utils::ToLower(s.friendlyName);
            if (lowerSys == lowerTarget) {
                matchedId = s.id;
                break;
            }
            if (matchedId.empty() && lowerSys.find(lowerTarget) != std::wstring::npos) {
                matchedId = s.id;
            }
        }

        if (!matchedId.empty()) {
            if (!dev.isConnected || !dev.pSessionManager) {
                AttachDeviceInternal(dev, matchedId);
            }
        } else {
            if (dev.isConnected) {
                DetachDeviceInternal(dev);
                AddLog("Device offline: " + Utils::WStringToUtf8(name));
            }
        }
    }
}

void AudioSessionMuter::SetDeviceTargets(const std::wstring& devName, const std::vector<std::wstring>& targets) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (devName.empty()) return;

    if (targets.empty()) {
        auto it = m_managedDevices.find(devName);
        if (it != m_managedDevices.end()) {
            if (m_isEnabled && it->second.isConnected) {
                UnmuteTargetsForDeviceInternal(devName, it->second, it->second.targetProcesses);
            }
            DetachDeviceInternal(it->second);
            m_managedDevices.erase(it);
            AddLog("Removed device configuration: " + Utils::WStringToUtf8(devName));
        }
    } else {
        ManagedDevice& dev = m_managedDevices[devName];
        dev.friendlyName = devName;
        dev.targetProcesses = targets;

        if (!dev.isConnected || !dev.pSessionManager) {
            AttachDeviceInternal(dev);
        } else if (m_isEnabled) {
            ScanAndMuteDevice(devName);
        }
    }
}

void AudioSessionMuter::AddTargetProcess(const std::wstring& devName, const std::wstring& procName) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (devName.empty() || procName.empty()) return;

    std::vector<std::wstring> targets = GetDeviceTargets(devName);
    for (const auto& t : targets) {
        if (Utils::ProcessNamesMatch(t, procName)) return; // Already exists
    }
    targets.push_back(procName);
    SetDeviceTargets(devName, targets);
}

void AudioSessionMuter::RemoveTargetProcess(const std::wstring& devName, const std::wstring& procName) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (devName.empty() || procName.empty()) return;

    std::vector<std::wstring> targets = GetDeviceTargets(devName);
    auto it = std::remove_if(targets.begin(), targets.end(), [&](const std::wstring& item) {
        return Utils::ProcessNamesMatch(item, procName);
    });

    if (it != targets.end()) {
        targets.erase(it, targets.end());
        if (m_isEnabled) {
            UnmuteProcessForDevice(devName, procName);
        }
        SetDeviceTargets(devName, targets);
    }
}

std::vector<std::wstring> AudioSessionMuter::GetDeviceTargets(const std::wstring& devName) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = m_managedDevices.find(devName);
    if (it != m_managedDevices.end()) {
        return it->second.targetProcesses;
    }
    return {};
}

void AudioSessionMuter::SetAllDeviceTargets(const std::map<std::wstring, std::vector<std::wstring>>& configMap) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    std::vector<std::wstring> toRemove;
    for (const auto& [name, dev] : m_managedDevices) {
        auto cfgIt = configMap.find(name);
        if (cfgIt == configMap.end() || cfgIt->second.empty()) {
            toRemove.push_back(name);
        }
    }
    for (const auto& name : toRemove) {
        SetDeviceTargets(name, {});
    }

    for (const auto& [name, targets] : configMap) {
        if (!targets.empty()) {
            SetDeviceTargets(name, targets);
        }
    }

    SyncManagedDevicesWithSystem();
}

bool AudioSessionMuter::IsDeviceManaged(const std::wstring& devName) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = m_managedDevices.find(devName);
    return (it != m_managedDevices.end() && !it->second.targetProcesses.empty());
}

bool AudioSessionMuter::IsDeviceConnected(const std::wstring& devName) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = m_managedDevices.find(devName);
    if (it != m_managedDevices.end()) {
        return it->second.isConnected && (it->second.pSessionManager != nullptr);
    }
    return false;
}

int AudioSessionMuter::GetManagedDeviceCount() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    int count = 0;
    for (const auto& [name, dev] : m_managedDevices) {
        if (!dev.targetProcesses.empty()) count++;
    }
    return count;
}

int AudioSessionMuter::GetConnectedManagedDeviceCount() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    int count = 0;
    for (const auto& [name, dev] : m_managedDevices) {
        if (!dev.targetProcesses.empty() && dev.isConnected && dev.pSessionManager) {
            count++;
        }
    }
    return count;
}

std::vector<std::wstring> AudioSessionMuter::GetManagedDeviceNames() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::vector<std::wstring> names;
    names.reserve(m_managedDevices.size());
    for (const auto& [name, dev] : m_managedDevices) {
        if (!dev.targetProcesses.empty()) {
            names.push_back(name);
        }
    }
    return names;
}

std::vector<ActiveSessionInfo> AudioSessionMuter::GetActiveSessions(const std::wstring& devName) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::vector<ActiveSessionInfo> results;
    if (devName.empty() || !m_pEnumerator) return results;

    ComPtr<IAudioSessionManager2> pMgr;
    auto it = m_managedDevices.find(devName);
    if (it != m_managedDevices.end() && it->second.pSessionManager) {
        pMgr = it->second.pSessionManager;
    } else {
        // Fallback: unmanaged/disconnected device preview
        std::wstring lowerTarget = Utils::ToLower(devName);
        ComPtr<IMMDeviceCollection> pCollection;
        if (SUCCEEDED(m_pEnumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &pCollection)) && pCollection) {
            UINT count = 0;
            pCollection->GetCount(&count);
            ComPtr<IMMDevice> pFallback;
            for (UINT i = 0; i < count; ++i) {
                ComPtr<IMMDevice> pDev;
                if (SUCCEEDED(pCollection->Item(i, &pDev)) && pDev) {
                    ComPtr<IPropertyStore> pProps;
                    if (SUCCEEDED(pDev->OpenPropertyStore(STGM_READ, &pProps)) && pProps) {
                        PROPVARIANT varName;
                        PropVariantInit(&varName);
                        if (SUCCEEDED(pProps->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.pwszVal) {
                            std::wstring lowerName = Utils::ToLower(varName.pwszVal);
                            if (lowerName == lowerTarget) {
                                pDev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, NULL,
                                    reinterpret_cast<void**>(pMgr.ReleaseAndGetAddressOf()));
                                PropVariantClear(&varName);
                                break;
                            }
                            if (!pFallback && lowerName.find(lowerTarget) != std::wstring::npos) {
                                pFallback = pDev;
                            }
                        }
                        PropVariantClear(&varName);
                    }
                }
            }
            if (!pMgr && pFallback) {
                pFallback->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, NULL,
                    reinterpret_cast<void**>(pMgr.ReleaseAndGetAddressOf()));
            }
        }
    }

    if (!pMgr) return results;

    std::vector<std::wstring> targets = GetDeviceTargets(devName);

    ComPtr<IAudioSessionEnumerator> pSessionEnum;
    if (SUCCEEDED(pMgr->GetSessionEnumerator(&pSessionEnum)) && pSessionEnum) {
        int sessionCount = 0;
        pSessionEnum->GetCount(&sessionCount);
        results.reserve(static_cast<size_t>((std::max)(0, sessionCount)));

        for (int i = 0; i < sessionCount; ++i) {
            ComPtr<IAudioSessionControl> pSessionControl;
            if (SUCCEEDED(pSessionEnum->GetSession(i, &pSessionControl)) && pSessionControl) {
                ComPtr<IAudioSessionControl2> pSessionControl2;
                if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pSessionControl2))) && pSessionControl2) {
                    DWORD pid = 0;
                    pSessionControl2->GetProcessId(&pid);

                    std::wstring procName = GetProcessNameFromPid(pid);
                    if (procName.empty()) procName = L"System/Unknown";

                    BOOL isMuted = FALSE;
                    ComPtr<ISimpleAudioVolume> pVolume;
                    if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pVolume))) && pVolume) {
                        pVolume->GetMute(&isMuted);
                    }

                    ActiveSessionInfo info;
                    info.pid = pid;
                    info.processName = std::move(procName);
                    info.isMuted = (isMuted != FALSE);

                    for (const auto& target : targets) {
                        if (Utils::ProcessNamesMatch(info.processName, target)) {
                            info.isTarget = true;
                            break;
                        }
                    }

                    results.push_back(std::move(info));
                }
            }
        }
    }
    return results;
}

void AudioSessionMuter::ScanAndMuteAllManagedDevices() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_isEnabled) return;

    for (const auto& [name, dev] : m_managedDevices) {
        if (dev.isConnected && dev.pSessionManager) {
            ScanAndMuteDevice(name);
        }
    }
}

void AudioSessionMuter::ScanAndMuteDevice(const std::wstring& devName) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (!m_isEnabled) return;

    auto it = m_managedDevices.find(devName);
    if (it == m_managedDevices.end() || !it->second.isConnected || !it->second.pSessionManager) return;

    ComPtr<IAudioSessionEnumerator> pSessionEnum;
    HRESULT hr = it->second.pSessionManager->GetSessionEnumerator(&pSessionEnum);
    if (FAILED(hr) || !pSessionEnum) {
        DetachDeviceInternal(it->second);
        AddLog("Device connection lost: " + Utils::WStringToUtf8(devName));
        return;
    }

    int sessionCount = 0;
    pSessionEnum->GetCount(&sessionCount);
    for (int i = 0; i < sessionCount; ++i) {
        ComPtr<IAudioSessionControl> pSessionControl;
        if (SUCCEEDED(pSessionEnum->GetSession(i, &pSessionControl)) && pSessionControl) {
            ProcessSessionForDevice(devName, pSessionControl.Get());
        }
    }
}

void AudioSessionMuter::UnmuteTargetsForDeviceInternal(const std::wstring& devName, ManagedDevice& dev, const std::vector<std::wstring>& targets) {
    if (!dev.pSessionManager || targets.empty()) return;

    ComPtr<IAudioSessionEnumerator> pSessionEnum;
    HRESULT hr = dev.pSessionManager->GetSessionEnumerator(&pSessionEnum);
    if (FAILED(hr) || !pSessionEnum) {
        DetachDeviceInternal(dev);
        return;
    }

    int sessionCount = 0;
    pSessionEnum->GetCount(&sessionCount);
    for (int i = 0; i < sessionCount; ++i) {
        ComPtr<IAudioSessionControl> pSessionControl;
        if (SUCCEEDED(pSessionEnum->GetSession(i, &pSessionControl)) && pSessionControl) {
            ComPtr<IAudioSessionControl2> pSessionControl2;
            if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pSessionControl2))) && pSessionControl2) {
                DWORD pid = 0;
                pSessionControl2->GetProcessId(&pid);
                if (pid != 0) {
                    std::wstring actualName = GetProcessNameFromPid(pid);
                    if (actualName.empty()) continue;

                    bool matched = false;
                    for (const auto& target : targets) {
                        if (Utils::ProcessNamesMatch(actualName, target)) {
                            matched = true;
                            break;
                        }
                    }

                    if (matched) {
                        ComPtr<ISimpleAudioVolume> pVolume;
                        if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pVolume))) && pVolume) {
                            BOOL isMuted = FALSE;
                            pVolume->GetMute(&isMuted);
                            if (isMuted) {
                                pVolume->SetMute(FALSE, NULL);
                                AddLog("UNMUTED: " + Utils::WStringToUtf8(actualName) + " on " + Utils::WStringToUtf8(devName), true);
                            }
                        }
                    }
                }
            }
        }
    }
}

void AudioSessionMuter::UnmuteProcessForDevice(const std::wstring& devName, const std::wstring& procName) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    auto it = m_managedDevices.find(devName);
    if (it == m_managedDevices.end() || !it->second.pSessionManager) return;

    std::vector<std::wstring> singleTarget{ procName };
    UnmuteTargetsForDeviceInternal(devName, it->second, singleTarget);
}

void AudioSessionMuter::UnmuteAllTargets() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    for (auto& [devName, dev] : m_managedDevices) {
        UnmuteTargetsForDeviceInternal(devName, dev, dev.targetProcesses);
    }
}

void AudioSessionMuter::ProcessSessionForDevice(const std::wstring& devName, IAudioSessionControl* pSessionControl) {
    if (!pSessionControl) return;

    std::function<void(const std::wstring&, const std::wstring&, DWORD)> callbackToInvoke;
    std::wstring matchedName;
    DWORD matchedPid = 0;

    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        if (!m_isEnabled) return;

        auto it = m_managedDevices.find(devName);
        if (it == m_managedDevices.end() || !it->second.isConnected) return;

        ComPtr<IAudioSessionControl2> pSessionControl2;
        if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pSessionControl2))) && pSessionControl2) {
            DWORD pid = 0;
            pSessionControl2->GetProcessId(&pid);

            std::wstring actualProcName;
            if (IsMatchingProcess(pid, it->second.targetProcesses, actualProcName)) {
                ComPtr<ISimpleAudioVolume> pVolume;
                if (SUCCEEDED(pSessionControl->QueryInterface(IID_PPV_ARGS(&pVolume))) && pVolume) {
                    BOOL isMuted = FALSE;
                    pVolume->GetMute(&isMuted);
                    if (!isMuted) {
                        pVolume->SetMute(TRUE, NULL);
                        std::string msg = "MUTED: " + Utils::WStringToUtf8(actualProcName) + " on " +
                            Utils::WStringToUtf8(devName) + " (PID: " + std::to_string(pid) + ")";
                        AddLog(msg, true);

                        matchedName = std::move(actualProcName);
                        matchedPid = pid;
                        callbackToInvoke = m_onMutedCallback;
                    }
                }
            }
        }
    }

    if (callbackToInvoke && matchedPid != 0) {
        callbackToInvoke(devName, matchedName, matchedPid);
    }
}

bool AudioSessionMuter::IsMatchingProcess(DWORD pid, const std::vector<std::wstring>& targets, std::wstring& outProcName) {
    if (pid == 0 || targets.empty()) return false;

    std::wstring fileName = GetProcessNameFromPid(pid);
    if (fileName.empty()) return false;

    for (const auto& target : targets) {
        if (Utils::ProcessNamesMatch(fileName, target)) {
            outProcName = std::move(fileName);
            return true;
        }
    }
    return false;
}

void AudioSessionMuter::OnAudioEndpointsChanged() {
    std::function<void()> devCallback;
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        devCallback = m_onDeviceChangedCallback;
    }

    if (devCallback) {
        devCallback();
    }
}

std::string AudioSessionMuter::GetCurrentTimestamp() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return std::string(buf);
}

void AudioSessionMuter::AddLog(const std::string& message, bool isAction) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    LogEntry entry;
    entry.timestamp = GetCurrentTimestamp();
    entry.message = message;
    entry.isAction = isAction;

    if (m_logs.size() < kMaxLogs) {
        m_logs.push_back(std::move(entry));
        m_logCount = m_logs.size();
    } else {
        m_logs[m_logHead] = std::move(entry);
        m_logHead = (m_logHead + 1) % kMaxLogs;
        m_logCount = kMaxLogs;
    }
    m_logRevision++;
}

void AudioSessionMuter::GetLogsInto(std::vector<LogEntry>& out) const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    out.clear();
    out.reserve(m_logCount);
    const size_t total = m_logs.size();
    for (size_t i = 0; i < m_logCount; ++i) {
        out.push_back(m_logs[(m_logHead + i) % total]);
    }
}

std::vector<LogEntry> AudioSessionMuter::GetLogs() const {
    std::vector<LogEntry> out;
    GetLogsInto(out);
    return out;
}

uint64_t AudioSessionMuter::GetLogRevision() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_logRevision;
}

void AudioSessionMuter::ClearLogs() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_logs.clear();
    m_logs.shrink_to_fit();
    m_logHead = 0;
    m_logCount = 0;
    m_logRevision++;
}

HRESULT STDMETHODCALLTYPE AudioSessionNotificationHandler::OnSessionCreated(IAudioSessionControl* NewSession) {
    if (auto* parent = m_pParent.load(std::memory_order_acquire)) {
        parent->ProcessSessionForDevice(m_deviceName, NewSession);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE AudioEndpointNotificationHandler::OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState) {
    if (auto* parent = m_pParent.load(std::memory_order_acquire)) {
        parent->OnAudioEndpointsChanged();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE AudioEndpointNotificationHandler::OnDeviceAdded(LPCWSTR pwstrDeviceId) {
    if (auto* parent = m_pParent.load(std::memory_order_acquire)) {
        parent->OnAudioEndpointsChanged();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE AudioEndpointNotificationHandler::OnDeviceRemoved(LPCWSTR pwstrDeviceId) {
    if (auto* parent = m_pParent.load(std::memory_order_acquire)) {
        parent->OnAudioEndpointsChanged();
    }
    return S_OK;
}
