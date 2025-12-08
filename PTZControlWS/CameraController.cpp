#include "CameraController.h"

#include <comdef.h>
#define NO_DSHOW_STRSAFE
#include <DShow.h>
#include <KsMedia.h>
#include <set>
#include <algorithm>

#pragma comment(lib, "strmiids.lib")

#define NONODE 0xFFFFFFFF

static void PrecisionSleep(int mSec)
{
    LARGE_INTEGER li;
    QueryPerformanceFrequency(&li);

    LARGE_INTEGER liStart;
    QueryPerformanceCounter(&liStart);

    LARGE_INTEGER liEnd;
    liEnd.QuadPart = liStart.QuadPart + (li.QuadPart * mSec) / 1000;

    LARGE_INTEGER liNow;
    do {
        QueryPerformanceCounter(&liNow);
    } while (liNow.QuadPart < liEnd.QuadPart);
}

CameraController::CameraController()
{
    CloseDevice();
}

CameraController::~CameraController()
{
    CloseDevice();
}

HRESULT CameraController::OpenDevice(const std::wstring& devicePath, DWORD wVID, DWORD wPID)
{
    CComPtr<ICreateDevEnum> pSysDevEnum;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, NULL, CLSCTX_INPROC_SERVER, 
                                   __uuidof(ICreateDevEnum), (void**)&pSysDevEnum);
    if (FAILED(hr))
        return hr;

    CComPtr<IEnumMoniker> pEnumCat;
    hr = pSysDevEnum->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &pEnumCat, 0);
    if (hr == S_OK)
    {
        hr = HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);

        CComPtr<IMoniker> pMoniker;
        ULONG cFetched;
        while (pEnumCat->Next(1, &pMoniker, &cFetched) == S_OK)
        {
            if (DeviceMatches(pMoniker, devicePath.empty() ? nullptr : devicePath.c_str(), wVID, wPID))
            {
                hr = OpenDevice(pMoniker);
                break;
            }
            pMoniker = nullptr;
        }
    }

    return hr;
}

void CameraController::CloseDevice()
{
    m_spKsControl = nullptr;
    m_spAMCameraControl = nullptr;
    m_spsPropertySet = nullptr;
    m_spCameraControl = nullptr;

    m_dwXUDeviceInformationNodeId =
    m_dwXUVideoPipeControlNodeId =
    m_dwXUTestDebugNodeId =
    m_dwXUPeripheralControlNodeId = NONODE;

    m_bUseLogitechMotionControl = false;
    m_iMotorIntervalTimer = DEFAULT_MOTOR_INTERVAL_TIMER;

    m_bMechanicalPanTilt = false;
    m_lDigitalTiltMin = m_lDigitalTiltMax = m_lDigitalPanMin = m_lDigitalPanMax = -1;
    m_dwVid = m_dwPid = 0;
}

HRESULT CameraController::GetProperty(LOGITECH_XU_PROPERTYSET lPropertySet, ULONG ulPropertyId, ULONG ulSize, VOID* pValue)
{
    if (!m_spKsControl)
        return E_FAIL;

    KSP_NODE extprop{};
    extprop.Property.Id = ulPropertyId;
    extprop.Property.Flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_TOPOLOGY;

    switch (lPropertySet)
    {
    case XU_DEVICE_INFORMATION:
        extprop.NodeId = m_dwXUDeviceInformationNodeId;
        extprop.Property.Set = LOGITECH_XU_DEVICE_INFORMATION;
        break;
    case XU_VIDEOPIPE_CONTROL:
        extprop.NodeId = m_dwXUVideoPipeControlNodeId;
        extprop.Property.Set = LOGITECH_XU_VIDEOPIPE_CONTROL;
        break;
    case XU_TEST_DEBUG:
        extprop.NodeId = m_dwXUTestDebugNodeId;
        extprop.Property.Set = LOGITECH_XU_TEST_DEBUG;
        break;
    case XU_PERIPHERAL_CONTROL:
        extprop.NodeId = m_dwXUPeripheralControlNodeId;
        extprop.Property.Set = LOGITECH_XU_PERIPHERAL_CONTROL;
        break;
    }

    return m_spKsControl->KsProperty((PKSPROPERTY)&extprop, sizeof(extprop), pValue, ulSize, &ulSize);
}

HRESULT CameraController::SetProperty(LOGITECH_XU_PROPERTYSET lPropertySet, ULONG ulPropertyId, ULONG ulSize, VOID* pValue)
{
    if (!m_spKsControl)
        return E_FAIL;

    KSP_NODE extprop{};
    extprop.Property.Id = ulPropertyId;
    extprop.Property.Flags = KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_TOPOLOGY;

    switch (lPropertySet)
    {
    case XU_DEVICE_INFORMATION:
        extprop.NodeId = m_dwXUDeviceInformationNodeId;
        extprop.Property.Set = LOGITECH_XU_DEVICE_INFORMATION;
        break;
    case XU_VIDEOPIPE_CONTROL:
        extprop.NodeId = m_dwXUVideoPipeControlNodeId;
        extprop.Property.Set = LOGITECH_XU_VIDEOPIPE_CONTROL;
        break;
    case XU_TEST_DEBUG:
        extprop.NodeId = m_dwXUTestDebugNodeId;
        extprop.Property.Set = LOGITECH_XU_TEST_DEBUG;
        break;
    case XU_PERIPHERAL_CONTROL:
        extprop.NodeId = m_dwXUPeripheralControlNodeId;
        extprop.Property.Set = LOGITECH_XU_PERIPHERAL_CONTROL;
        break;
    }

    ULONG ulBytesReturned;
    return m_spKsControl->KsProperty((PKSPROPERTY)&extprop, sizeof(extprop), pValue, ulSize, &ulBytesReturned);
}

bool CameraController::DeviceMatches(CComPtr<IMoniker> pMoniker, const wchar_t* devicePath, DWORD wVID, DWORD wPID)
{
    bool match = false;
    CComPtr<IPropertyBag> pPropBag;
    CComVariant varPath;

    HRESULT hr = pMoniker->BindToStorage(NULL, NULL, __uuidof(IPropertyBag), (void**)&pPropBag);
    if (FAILED(hr))
        return false;

    hr = pPropBag->Read(L"DevicePath", &varPath, 0);
    if (FAILED(hr) || varPath.bstrVal == NULL)
        return false;

    if (devicePath != nullptr)
    {
        m_dwVid = m_dwPid = 0;
        if (FAILED(varPath.ChangeType(VT_BSTR)))
            return false;

        if (_wcsicmp(varPath.bstrVal, devicePath) == 0)
        {
            std::wstring path(varPath.bstrVal);
            std::transform(path.begin(), path.end(), path.begin(), ::towlower);
            ParseDevicePath(path.c_str(), m_dwVid, m_dwPid);
            match = true;
        }
    }

    if (!match && (wVID || wPID))
    {
        std::wstring path(varPath.bstrVal);
        std::transform(path.begin(), path.end(), path.begin(), ::towlower);
        DWORD vid = 0, pid = 0;
        if (ParseDevicePath(path.c_str(), vid, pid))
        {
            match = (wVID == 0 || vid == wVID) && (wPID == 0 || pid == wPID);
            if (match)
            {
                m_dwVid = vid;
                m_dwPid = pid;
            }
        }
    }

    return match;
}

HRESULT CameraController::OpenDevice(CComPtr<IMoniker> pMoniker)
{
    CComPtr<IKsControl> pKsControl;

    HRESULT hr = pMoniker->BindToObject(NULL, NULL, __uuidof(IKsControl), (void**)&pKsControl);
    if (FAILED(hr))
        return hr;

    hr = InitializeXUNodesArray(pKsControl);
    if (SUCCEEDED(hr))
    {
        m_spKsControl = pKsControl;
        m_spAMCameraControl = pKsControl;
        m_spsPropertySet = pKsControl;
        m_spCameraControl = pKsControl;
    }

    if (m_spAMCameraControl != nullptr)
    {
        long lValue = 0, lMin = 0, lMax = 0, lSteppingSize = 0, lDefaults = 0, lFlags = 0;
        HRESULT hResult = m_spAMCameraControl->Get(KSPROPERTY_CAMERACONTROL_PAN_RELATIVE, &lValue, &lFlags);
        m_bMechanicalPanTilt = SUCCEEDED(hResult);

        hResult = m_spAMCameraControl->GetRange(CameraControl_Pan, &lMin, &lMax, &lSteppingSize, &lDefaults, &lFlags);
        if (S_OK == hResult)
        {
            m_lDigitalPanMin = lMin;
            m_lDigitalPanMax = lMax;
        }

        lMin = lMax = lSteppingSize = lDefaults = lFlags = 0;
        hResult = m_spAMCameraControl->GetRange(CameraControl_Tilt, &lMin, &lMax, &lSteppingSize, &lDefaults, &lFlags);
        if (S_OK == hResult)
        {
            m_lDigitalTiltMin = lMin;
            m_lDigitalTiltMax = lMax;
        }
    }

    return hr;
}

bool CameraController::ParseDevicePath(const wchar_t* devicePath, DWORD& vid, DWORD& pid)
{
    return swscanf_s(devicePath, L"\\\\?\\usb#vid_%04x&pid_%04x", &vid, &pid) == 2;
}

void CameraController::GetVidPid(DWORD& vid, DWORD& pid)
{
    vid = m_dwVid;
    pid = m_dwPid;
}

void CameraController::GotoHome()
{
    DWORD dwValue = 0;
    SetProperty(XU_VIDEOPIPE_CONTROL, XU_VIDEO_FW_ZOOM_CONTROL, sizeof(dwValue), &dwValue);

    dwValue = 3;
    SetProperty(XU_PERIPHERAL_CONTROL, XU_PERIPHERALCONTROL_PANTILT_MODE_CONTROL, sizeof(DWORD), &dwValue);
}

void CameraController::SavePreset(int iNum)
{
    if (iNum < 0 || iNum >= NUM_PRESETS)
        return;

    DWORD dwValue = iNum + 4;
    SetProperty(XU_PERIPHERAL_CONTROL, XU_PERIPHERALCONTROL_PANTILT_MODE_CONTROL, sizeof(DWORD), &dwValue);
}

void CameraController::GotoPreset(int iNum)
{
    if (iNum < 0 || iNum >= NUM_PRESETS)
        return;

    DWORD dwValue = iNum + 12;
    SetProperty(XU_PERIPHERAL_CONTROL, XU_PERIPHERALCONTROL_PANTILT_MODE_CONTROL, sizeof(DWORD), &dwValue);
}

int CameraController::GetCurrentZoom()
{
    if (!m_spAMCameraControl)
        return -1;

    long oldZoom = 0, oldFlags = CameraControl_Flags_Manual;
    m_spAMCameraControl->Get(CameraControl_Zoom, &oldZoom, &oldFlags);
    return oldZoom;
}

int CameraController::Zoom(int direction)
{
    if (!m_spAMCameraControl)
        return -1;

    long lZoomMin = 0, lZoomMax = 0, lZoomDefault = 0, lZoomStep = 0, lFlags = CameraControl_Flags_Manual;
    m_spAMCameraControl->GetRange(CameraControl_Zoom, &lZoomMin, &lZoomMax, &lZoomStep, &lZoomDefault, &lFlags);

    long lOldZoom = GetCurrentZoom();
    if (lOldZoom < lZoomMin || lOldZoom > lZoomMax)
        lOldZoom = lZoomDefault;

    int iStep = (lZoomMax - lZoomMin) / 150;
    if (iStep == 0)
        iStep = 1;

    long lNewZoom = lOldZoom + lZoomStep * direction * iStep;
    m_spAMCameraControl->Set(CameraControl_Zoom, lNewZoom, CameraControl_Flags_Manual);
    return lNewZoom;
}

void CameraController::Tilt(int yDirection)
{
    if (m_spAMCameraControl)
        m_spAMCameraControl->Set(KSPROPERTY_CAMERACONTROL_TILT_RELATIVE, yDirection != 0 ? (yDirection < 0 ? -1 : 1) : 0, 0);
}

void CameraController::MoveTilt(int yDirection)
{
    if (m_bUseLogitechMotionControl && m_dwXUPeripheralControlNodeId != NONODE)
    {
        DWORD dwValue = MAKELONG(MAKEWORD(0, 0), MAKEWORD(0, yDirection < 0 ? 1 : -1));
        SetProperty(XU_PERIPHERAL_CONTROL, XU_PERIPHERALCONTROL_PANTILT_RELATIVE_CONTROL, sizeof(DWORD), &dwValue);
    }
    else
    {
        if (!m_spAMCameraControl)
            return;

        if (m_bMechanicalPanTilt)
        {
            if (yDirection != 0)
            {
                Tilt(yDirection);
                PrecisionSleep(m_iMotorIntervalTimer);
                Tilt(0);
            }
        }
        else
        {
            long lValue = 0, lFlags = 0;
            if (yDirection != 0)
            {
                HRESULT hResult = m_spAMCameraControl->Get(CameraControl_Tilt, &lValue, &lFlags);
                if (S_OK == hResult)
                {
                    lValue += yDirection;
                    if (yDirection > 0 && lValue > m_lDigitalTiltMax)
                        lValue = m_lDigitalTiltMax;
                    if (yDirection < 0 && lValue < m_lDigitalTiltMin)
                        lValue = m_lDigitalTiltMin;
                    m_spAMCameraControl->Set(CameraControl_Tilt, lValue, lFlags);
                }
            }
        }
    }
}

void CameraController::Pan(int xDirection)
{
    if (m_spAMCameraControl)
        m_spAMCameraControl->Set(KSPROPERTY_CAMERACONTROL_PAN_RELATIVE, xDirection != 0 ? (xDirection < 0 ? -1 : 1) : 0, 0);
}

void CameraController::MovePan(int xDirection)
{
    if (m_bUseLogitechMotionControl)
    {
        DWORD dwValue = MAKELONG(MAKEWORD(0, xDirection), MAKEWORD(0, 0));
        SetProperty(XU_PERIPHERAL_CONTROL, XU_PERIPHERALCONTROL_PANTILT_RELATIVE_CONTROL, sizeof(DWORD), &dwValue);
    }
    else
    {
        if (!m_spAMCameraControl)
            return;

        if (m_bMechanicalPanTilt)
        {
            if (xDirection != 0)
            {
                Pan(xDirection);
                PrecisionSleep(m_iMotorIntervalTimer);
                Pan(0);
            }
        }
        else
        {
            long lValue = 0, lFlags = 0;
            if (xDirection != 0)
            {
                HRESULT hResult = m_spAMCameraControl->Get(CameraControl_Pan, &lValue, &lFlags);
                if (S_OK == hResult)
                {
                    lValue += xDirection;
                    if (xDirection > 0 && lValue > m_lDigitalPanMax)
                        lValue = m_lDigitalPanMax;
                    if (xDirection < 0 && lValue < m_lDigitalPanMin)
                        lValue = m_lDigitalPanMin;
                    m_spAMCameraControl->Set(CameraControl_Pan, lValue, lFlags);
                }
            }
        }
    }
}

HRESULT CameraController::InitializeXUNodesArray(CComPtr<IKsControl> pKsControl)
{
    CComPtr<IKsTopologyInfo> pKsTopologyInfo;
    pKsControl->QueryInterface(IID_PPV_ARGS(&pKsTopologyInfo));
    if (!pKsTopologyInfo)
        return E_NOINTERFACE;

    DWORD dwNumNodes = 0;
    HRESULT hr = pKsTopologyInfo->get_NumNodes(&dwNumNodes);
    if (FAILED(hr))
        return hr;

    hr = E_FAIL;
    for (unsigned int nodeId = 0; nodeId < dwNumNodes; nodeId++)
    {
        GUID guidNodeType;
        hr = pKsTopologyInfo->get_NodeType(nodeId, &guidNodeType);
        if (FAILED(hr))
            continue;

        if (!IsEqualGUID(guidNodeType, KSNODETYPE_DEV_SPECIFIC))
            continue;

        if (IsExtensionUnitSupported(pKsControl, LOGITECH_XU_DEVICE_INFORMATION, nodeId))
            m_dwXUDeviceInformationNodeId = nodeId;
        else if (IsExtensionUnitSupported(pKsControl, LOGITECH_XU_VIDEOPIPE_CONTROL, nodeId))
            m_dwXUVideoPipeControlNodeId = nodeId;
        else if (IsExtensionUnitSupported(pKsControl, LOGITECH_XU_TEST_DEBUG, nodeId))
            m_dwXUTestDebugNodeId = nodeId;
        else if (IsExtensionUnitSupported(pKsControl, LOGITECH_XU_PERIPHERAL_CONTROL, nodeId))
            m_dwXUPeripheralControlNodeId = nodeId;
    }

    return hr;
}

bool CameraController::IsExtensionUnitSupported(CComPtr<IKsControl> pKsControl, const GUID& guidExtension, unsigned int nodeId)
{
    KSP_NODE extProp{};
    extProp.Property.Set = guidExtension;
    extProp.Property.Id = 0;
    extProp.Property.Flags = KSPROPERTY_TYPE_SETSUPPORT | KSPROPERTY_TYPE_TOPOLOGY;
    extProp.NodeId = nodeId;
    extProp.Reserved = 0;
    ULONG ulBytesReturned = 0;
    return SUCCEEDED(pKsControl->KsProperty((PKSPROPERTY)&extProp, sizeof(extProp), NULL, 0, &ulBytesReturned));
}

std::vector<CameraInfo> CameraController::ListDevices()
{
    std::vector<CameraInfo> devices;

    CComPtr<ICreateDevEnum> pSysDevEnum;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, NULL, CLSCTX_INPROC_SERVER, 
                                   IID_ICreateDevEnum, (void**)&pSysDevEnum);
    if (SUCCEEDED(hr))
    {
        CComPtr<IEnumMoniker> pIEnumMoniker;
        hr = pSysDevEnum->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &pIEnumMoniker, 0);
        if (SUCCEEDED(hr) && pIEnumMoniker)
        {
            ULONG pFetched = 0;
            CComPtr<IMoniker> pImoniker;
            while (S_OK == pIEnumMoniker->Next(1, &pImoniker, &pFetched))
            {
                CComPtr<IPropertyBag> pPropBag;
                hr = pImoniker->BindToStorage(0, 0, IID_IPropertyBag, (void**)&pPropBag);
                if (SUCCEEDED(hr) && pPropBag != nullptr)
                {
                    CComVariant varCameraName, varDevicePath;
                    pPropBag->Read(L"FriendlyName", &varCameraName, 0);
                    pPropBag->Read(L"DevicePath", &varDevicePath, 0);

                    if (SUCCEEDED(varCameraName.ChangeType(VT_BSTR)) &&
                        SUCCEEDED(varDevicePath.ChangeType(VT_BSTR)))
                    {
                        CameraInfo info;
                        info.name = varCameraName.bstrVal;
                        info.devicePath = varDevicePath.bstrVal;
                        devices.push_back(info);
                    }
                }
                pImoniker = nullptr;
            }
        }
    }

    return devices;
}

