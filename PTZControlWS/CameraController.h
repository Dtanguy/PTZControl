#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atlbase.h>
#include <atlcom.h>
#include <Ks.h>
#include <KsProxy.h>
#include <vidcap.h>
#include <string>
#include <vector>

#include "ExtensionUnitDefines.h"

#define DEFAULT_MOTOR_INTERVAL_TIMER 70

struct CameraInfo {
    std::wstring name;
    std::wstring devicePath;
};

class CameraController
{
public:
    CameraController();
    ~CameraController();

    HRESULT OpenDevice(const std::wstring& devicePath, DWORD wVID = 0, DWORD wPID = 0);
    void CloseDevice();
    bool IsOpen() const { return m_spKsControl != nullptr; }

    HRESULT GetProperty(LOGITECH_XU_PROPERTYSET lPropertySet, ULONG ulPropertyId, ULONG ulSize, VOID* pValue);
    HRESULT SetProperty(LOGITECH_XU_PROPERTYSET lPropertySet, ULONG ulPropertyId, ULONG ulSize, VOID* pValue);
    void GetVidPid(DWORD& vid, DWORD& pid);

    int GetCurrentZoom();
    int Zoom(int direction);
    void MoveTilt(int yDirection);
    void MovePan(int xDirection);
    void Tilt(int yDirection);
    void Pan(int xDirection);

    void GotoHome();
    void SavePreset(int iNum);
    void GotoPreset(int iNum);

    static std::vector<CameraInfo> ListDevices();
    static const int NUM_PRESETS = 8;

    bool UseLogitechMotionControl() const { return m_bUseLogitechMotionControl; }
    void UseLogitechMotionControl(bool val) { m_bUseLogitechMotionControl = val; }

    int GetMotorIntervalTimer() const { return m_iMotorIntervalTimer; }
    void SetMotorIntervalTimer(int val) { m_iMotorIntervalTimer = val; }

private:
    bool DeviceMatches(CComPtr<IMoniker> pMoniker, const wchar_t* devicePath, DWORD wVID, DWORD wPID);
    HRESULT OpenDevice(CComPtr<IMoniker> pMoniker);
    bool ParseDevicePath(const wchar_t* devicePath, DWORD& vid, DWORD& pid);
    HRESULT InitializeXUNodesArray(CComPtr<IKsControl> pKsControl);
    bool IsExtensionUnitSupported(CComPtr<IKsControl> pKsControl, const GUID& guidExtension, unsigned int nodeId);

private:
    CComPtr<IKsControl> m_spKsControl;
    CComQIPtr<IAMCameraControl> m_spAMCameraControl;
    CComQIPtr<IKsPropertySet> m_spsPropertySet;
    CComQIPtr<ICameraControl> m_spCameraControl;

    DWORD m_dwXUDeviceInformationNodeId;
    DWORD m_dwXUVideoPipeControlNodeId;
    DWORD m_dwXUTestDebugNodeId;
    DWORD m_dwXUPeripheralControlNodeId;
    DWORD m_dwVid;
    DWORD m_dwPid;

    bool m_bMechanicalPanTilt;
    long m_lDigitalTiltMin, m_lDigitalTiltMax;
    long m_lDigitalPanMin, m_lDigitalPanMax;

    bool m_bUseLogitechMotionControl;
    int m_iMotorIntervalTimer;
};

