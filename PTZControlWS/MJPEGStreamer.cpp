#include "MJPEGStreamer.h"
#include <iostream>
#include <sstream>
#include <gdiplus.h>
#include <atlbase.h>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

// GUIDs are in strmiids.lib

// GDI+ encoder helper
static int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
{
    UINT num = 0;
    UINT size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;

    ImageCodecInfo* pImageCodecInfo = (ImageCodecInfo*)(malloc(size));
    if (pImageCodecInfo == NULL) return -1;

    GetImageEncoders(num, size, pImageCodecInfo);
    for (UINT j = 0; j < num; ++j)
    {
        if (wcscmp(pImageCodecInfo[j].MimeType, format) == 0)
        {
            *pClsid = pImageCodecInfo[j].Clsid;
            free(pImageCodecInfo);
            return j;
        }
    }
    free(pImageCodecInfo);
    return -1;
}

MJPEGStreamer::MJPEGStreamer()
    : m_streaming(false)
    , m_running(false)
    , m_port(8080)
    , m_cameraIndex(0)
    , m_serverSocket(INVALID_SOCKET)
    , m_pGraph(nullptr)
    , m_pCapture(nullptr)
    , m_pControl(nullptr)
    , m_pSourceFilter(nullptr)
    , m_pGrabberFilter(nullptr)
    , m_pNullRenderer(nullptr)
    , m_pGrabber(nullptr)
    , m_frameWidth(0)
    , m_frameHeight(0)
    , m_gdiplusToken(0)
{
}

MJPEGStreamer::~MJPEGStreamer()
{
    Stop();
}

// IUnknown implementation
STDMETHODIMP MJPEGStreamer::QueryInterface(REFIID riid, void **ppv)
{
    if (riid == IID_ISampleGrabberCB || riid == IID_IUnknown)
    {
        *ppv = static_cast<ISampleGrabberCB*>(this);
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) MJPEGStreamer::AddRef() { return 1; }
STDMETHODIMP_(ULONG) MJPEGStreamer::Release() { return 1; }

// ISampleGrabberCB implementation
STDMETHODIMP MJPEGStreamer::SampleCB(double SampleTime, IMediaSample *pSample)
{
    return S_OK;
}

STDMETHODIMP MJPEGStreamer::BufferCB(double SampleTime, BYTE *pBuffer, long BufferLen)
{
    if (!m_running || !pBuffer || BufferLen <= 0)
        return S_OK;

    // Encode to JPEG
    std::vector<BYTE> jpegData = EncodeFrameToJPEG(pBuffer, m_frameWidth, m_frameHeight);
    
    if (!jpegData.empty())
    {
        std::lock_guard<std::mutex> lock(m_frameMutex);
        m_latestFrame = std::move(jpegData);
    }

    return S_OK;
}

std::vector<BYTE> MJPEGStreamer::EncodeFrameToJPEG(BYTE* pBuffer, long width, long height)
{
    std::vector<BYTE> result;
    
    if (!pBuffer || width <= 0 || height <= 0)
        return result;

    // Create bitmap from BGR buffer (DirectShow provides BGR24)
    // Note: DirectShow gives us bottom-up image, we need to flip it
    Bitmap bitmap(width, height, PixelFormat24bppRGB);
    
    BitmapData bmpData;
    Rect rect(0, 0, width, height);
    
    if (bitmap.LockBits(&rect, ImageLockModeWrite, PixelFormat24bppRGB, &bmpData) == Ok)
    {
        // Copy and flip the image vertically
        BYTE* dest = (BYTE*)bmpData.Scan0;
        int stride = bmpData.Stride;
        int srcStride = width * 3;
        
        for (int y = 0; y < height; y++)
        {
            // Copy from bottom to top (flip)
            memcpy(dest + y * stride, pBuffer + (height - 1 - y) * srcStride, srcStride);
        }
        
        bitmap.UnlockBits(&bmpData);
    }

    // Encode to JPEG
    CLSID jpegClsid;
    if (GetEncoderClsid(L"image/jpeg", &jpegClsid) < 0)
        return result;

    // Set JPEG quality
    EncoderParameters encoderParams;
    encoderParams.Count = 1;
    encoderParams.Parameter[0].Guid = EncoderQuality;
    encoderParams.Parameter[0].Type = EncoderParameterValueTypeLong;
    encoderParams.Parameter[0].NumberOfValues = 1;
    ULONG quality = 80;
    encoderParams.Parameter[0].Value = &quality;

    IStream* pStream = nullptr;
    if (SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &pStream)))
    {
        if (bitmap.Save(pStream, &jpegClsid, &encoderParams) == Ok)
        {
            STATSTG stats;
            if (SUCCEEDED(pStream->Stat(&stats, STATFLAG_DEFAULT)))
            {
                ULONG size = (ULONG)stats.cbSize.QuadPart;
                result.resize(size);
                
                LARGE_INTEGER li = {};
                pStream->Seek(li, STREAM_SEEK_SET, NULL);
                ULONG bytesRead = 0;
                pStream->Read(result.data(), size, &bytesRead);
            }
        }
        pStream->Release();
    }

    return result;
}

bool MJPEGStreamer::InitializeCapture(int cameraIndex)
{
    HRESULT hr;

    // Create filter graph
    hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER,
                          IID_IGraphBuilder, (void**)&m_pGraph);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to create filter graph" << std::endl;
        return false;
    }

    // Create capture graph builder
    hr = CoCreateInstance(CLSID_CaptureGraphBuilder2, NULL, CLSCTX_INPROC_SERVER,
                          IID_ICaptureGraphBuilder2, (void**)&m_pCapture);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to create capture graph builder" << std::endl;
        return false;
    }

    hr = m_pCapture->SetFiltergraph(m_pGraph);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to set filter graph" << std::endl;
        return false;
    }

    // Enumerate video devices
    CComPtr<ICreateDevEnum> pDevEnum;
    hr = CoCreateInstance(CLSID_SystemDeviceEnum, NULL, CLSCTX_INPROC_SERVER,
                          IID_ICreateDevEnum, (void**)&pDevEnum);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to create device enumerator" << std::endl;
        return false;
    }

    CComPtr<IEnumMoniker> pEnum;
    hr = pDevEnum->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &pEnum, 0);
    if (hr != S_OK)
    {
        std::cerr << "[MJPEG] No video devices found" << std::endl;
        return false;
    }

    // Find the camera by index
    CComPtr<IMoniker> pMoniker;
    int currentIndex = 0;
    while (pEnum->Next(1, &pMoniker, NULL) == S_OK)
    {
        if (currentIndex == cameraIndex)
        {
            hr = pMoniker->BindToObject(NULL, NULL, IID_IBaseFilter, (void**)&m_pSourceFilter);
            if (SUCCEEDED(hr))
            {
                // Get camera name for logging
                CComPtr<IPropertyBag> pPropBag;
                if (SUCCEEDED(pMoniker->BindToStorage(0, 0, IID_IPropertyBag, (void**)&pPropBag)))
                {
                    VARIANT varName;
                    VariantInit(&varName);
                    if (SUCCEEDED(pPropBag->Read(L"FriendlyName", &varName, 0)))
                    {
                        std::wcout << L"[MJPEG] Using camera: " << varName.bstrVal << std::endl;
                        VariantClear(&varName);
                    }
                }
                break;
            }
        }
        currentIndex++;
        pMoniker.Release();
    }

    if (!m_pSourceFilter)
    {
        std::cerr << "[MJPEG] Camera index " << cameraIndex << " not found" << std::endl;
        return false;
    }

    // Add source filter to graph
    hr = m_pGraph->AddFilter(m_pSourceFilter, L"Video Capture");
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to add source filter" << std::endl;
        return false;
    }

    // Create Sample Grabber
    hr = CoCreateInstance(CLSID_SampleGrabber, NULL, CLSCTX_INPROC_SERVER,
                          IID_IBaseFilter, (void**)&m_pGrabberFilter);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to create sample grabber" << std::endl;
        return false;
    }

    hr = m_pGraph->AddFilter(m_pGrabberFilter, L"Sample Grabber");
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to add sample grabber" << std::endl;
        return false;
    }

    // Get ISampleGrabber interface
    hr = m_pGrabberFilter->QueryInterface(IID_ISampleGrabber, (void**)&m_pGrabber);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to get ISampleGrabber" << std::endl;
        return false;
    }

    // Set media type for grabber (RGB24)
    AM_MEDIA_TYPE mt = {};
    mt.majortype = MEDIATYPE_Video;
    mt.subtype = MEDIASUBTYPE_RGB24;
    hr = m_pGrabber->SetMediaType(&mt);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to set media type" << std::endl;
        return false;
    }

    // Create Null Renderer
    hr = CoCreateInstance(CLSID_NullRenderer, NULL, CLSCTX_INPROC_SERVER,
                          IID_IBaseFilter, (void**)&m_pNullRenderer);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to create null renderer" << std::endl;
        return false;
    }

    hr = m_pGraph->AddFilter(m_pNullRenderer, L"Null Renderer");
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to add null renderer" << std::endl;
        return false;
    }

    // Connect: Source -> Grabber -> Null
    hr = m_pCapture->RenderStream(&PIN_CATEGORY_CAPTURE, &MEDIATYPE_Video,
                                   m_pSourceFilter, m_pGrabberFilter, m_pNullRenderer);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to render stream (hr=0x" << std::hex << hr << ")" << std::endl;
        return false;
    }

    // Get the actual media type to know frame dimensions
    AM_MEDIA_TYPE connectedMt;
    hr = m_pGrabber->GetConnectedMediaType(&connectedMt);
    if (SUCCEEDED(hr))
    {
        if (connectedMt.formattype == FORMAT_VideoInfo && connectedMt.pbFormat)
        {
            VIDEOINFOHEADER* pVih = (VIDEOINFOHEADER*)connectedMt.pbFormat;
            m_frameWidth = pVih->bmiHeader.biWidth;
            m_frameHeight = abs(pVih->bmiHeader.biHeight);
            std::cout << "[MJPEG] Frame size: " << m_frameWidth << "x" << m_frameHeight << std::endl;
        }
        if (connectedMt.pbFormat)
            CoTaskMemFree(connectedMt.pbFormat);
    }

    // Set callback
    hr = m_pGrabber->SetCallback(this, 1); // 1 = BufferCB
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to set callback" << std::endl;
        return false;
    }

    // Get media control
    hr = m_pGraph->QueryInterface(IID_IMediaControl, (void**)&m_pControl);
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to get media control" << std::endl;
        return false;
    }

    // Start capture
    hr = m_pControl->Run();
    if (FAILED(hr))
    {
        std::cerr << "[MJPEG] Failed to start capture" << std::endl;
        return false;
    }

    std::cout << "[MJPEG] Camera capture initialized" << std::endl;
    return true;
}

void MJPEGStreamer::ReleaseCapture()
{
    if (m_pControl)
    {
        m_pControl->Stop();
        m_pControl->Release();
        m_pControl = nullptr;
    }

    if (m_pGrabber)
    {
        m_pGrabber->SetCallback(nullptr, 0);
        m_pGrabber->Release();
        m_pGrabber = nullptr;
    }

    if (m_pNullRenderer)
    {
        m_pNullRenderer->Release();
        m_pNullRenderer = nullptr;
    }

    if (m_pGrabberFilter)
    {
        m_pGrabberFilter->Release();
        m_pGrabberFilter = nullptr;
    }

    if (m_pSourceFilter)
    {
        m_pSourceFilter->Release();
        m_pSourceFilter = nullptr;
    }

    if (m_pCapture)
    {
        m_pCapture->Release();
        m_pCapture = nullptr;
    }

    if (m_pGraph)
    {
        m_pGraph->Release();
        m_pGraph = nullptr;
    }
}

bool MJPEGStreamer::Start(int cameraIndex, int port)
{
    if (m_streaming) return false;

    m_port = port;
    m_cameraIndex = cameraIndex;

    // Initialize GDI+
    GdiplusStartupInput gdiplusStartupInput;
    GdiplusStartup(&m_gdiplusToken, &gdiplusStartupInput, NULL);

    // Initialize camera capture
    if (!InitializeCapture(cameraIndex))
    {
        std::cerr << "[MJPEG] Failed to initialize camera capture" << std::endl;
        GdiplusShutdown(m_gdiplusToken);
        return false;
    }

    m_running = true;

    // Start HTTP server thread
    m_serverThread = std::thread(&MJPEGStreamer::HttpServerThread, this);

    m_streaming = true;
    std::cout << "[MJPEG] Streaming started on port " << m_port << std::endl;
    return true;
}

void MJPEGStreamer::Stop()
{
    if (!m_streaming) return;

    m_running = false;
    m_streaming = false;

    if (m_serverSocket != INVALID_SOCKET)
    {
        closesocket(m_serverSocket);
        m_serverSocket = INVALID_SOCKET;
    }

    if (m_serverThread.joinable())
        m_serverThread.join();

    ReleaseCapture();

    if (m_gdiplusToken)
    {
        GdiplusShutdown(m_gdiplusToken);
        m_gdiplusToken = 0;
    }

    std::cout << "[MJPEG] Streaming stopped" << std::endl;
}

std::string MJPEGStreamer::GetStreamUrl() const
{
    return "http://localhost:" + std::to_string(m_port) + "/stream.mjpeg";
}

void MJPEGStreamer::HttpServerThread()
{
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);

    m_serverSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_serverSocket == INVALID_SOCKET)
    {
        std::cerr << "[MJPEG] Failed to create socket" << std::endl;
        return;
    }

    int opt = 1;
    setsockopt(m_serverSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(m_port);

    if (bind(m_serverSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR)
    {
        std::cerr << "[MJPEG] Failed to bind socket" << std::endl;
        closesocket(m_serverSocket);
        return;
    }

    if (listen(m_serverSocket, SOMAXCONN) == SOCKET_ERROR)
    {
        std::cerr << "[MJPEG] Failed to listen on socket" << std::endl;
        closesocket(m_serverSocket);
        return;
    }

    std::cout << "[MJPEG] HTTP server listening on port " << m_port << std::endl;

    while (m_running)
    {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(m_serverSocket, &readSet);

        timeval timeout{};
        timeout.tv_sec = 1;

        int result = select(0, &readSet, nullptr, nullptr, &timeout);
        if (result > 0 && FD_ISSET(m_serverSocket, &readSet))
        {
            SOCKET clientSocket = accept(m_serverSocket, nullptr, nullptr);
            if (clientSocket != INVALID_SOCKET)
            {
                std::thread([this, clientSocket]() {
                    HandleClient(clientSocket);
                }).detach();
            }
        }
    }

    WSACleanup();
}

void MJPEGStreamer::HandleClient(SOCKET clientSocket)
{
    std::cout << "[MJPEG] Client connected" << std::endl;

    // Read HTTP request
    char buffer[4096];
    int received = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
    if (received <= 0)
    {
        closesocket(clientSocket);
        return;
    }

    // Send HTTP response header
    std::string header =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
        "Cache-Control: no-cache\r\n"
        "Connection: close\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "\r\n";

    send(clientSocket, header.c_str(), (int)header.length(), 0);

    // Stream frames
    while (m_running)
    {
        std::vector<BYTE> frame;
        {
            std::lock_guard<std::mutex> lock(m_frameMutex);
            if (m_latestFrame.empty())
            {
                Sleep(16); // ~60 FPS max
                continue;
            }
            frame = m_latestFrame;
        }

        std::ostringstream frameHeader;
        frameHeader << "--frame\r\n"
                    << "Content-Type: image/jpeg\r\n"
                    << "Content-Length: " << frame.size() << "\r\n"
                    << "\r\n";

        std::string headerStr = frameHeader.str();
        if (send(clientSocket, headerStr.c_str(), (int)headerStr.length(), 0) == SOCKET_ERROR)
            break;

        if (send(clientSocket, (const char*)frame.data(), (int)frame.size(), 0) == SOCKET_ERROR)
            break;

        if (send(clientSocket, "\r\n", 2, 0) == SOCKET_ERROR)
            break;

        Sleep(33); // ~30 FPS
    }

    closesocket(clientSocket);
    std::cout << "[MJPEG] Client disconnected" << std::endl;
}

