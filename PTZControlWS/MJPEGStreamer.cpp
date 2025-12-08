#include "MJPEGStreamer.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <sstream>
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ws2_32.lib")

using namespace Gdiplus;

// GDI+ encoder helper
int GetEncoderClsid(const WCHAR* format, CLSID* pClsid)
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
{
}

MJPEGStreamer::~MJPEGStreamer()
{
    Stop();
}

bool MJPEGStreamer::Start(int cameraIndex, int port)
{
    if (m_streaming) return false;

    m_port = port;
    m_cameraIndex = cameraIndex;
    m_running = true;

    // Start HTTP server thread
    m_serverThread = std::thread(&MJPEGStreamer::HttpServerThread, this);
    
    // Start capture thread
    m_captureThread = std::thread(&MJPEGStreamer::CaptureThread, this);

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
    
    if (m_captureThread.joinable())
        m_captureThread.join();

    // Release DirectShow
    if (m_pControl) m_pControl->Stop();
    if (m_pControl) m_pControl->Release();
    if (m_pSourceFilter) m_pSourceFilter->Release();
    if (m_pCapture) m_pCapture->Release();
    if (m_pGraph) m_pGraph->Release();

    m_pControl = nullptr;
    m_pSourceFilter = nullptr;
    m_pCapture = nullptr;
    m_pGraph = nullptr;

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
                Sleep(33); // ~30 FPS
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

void MJPEGStreamer::CaptureThread()
{
    // Initialize GDI+
    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

    std::cout << "[MJPEG] Capture thread started" << std::endl;

    // Simple fallback: Generate test pattern
    // In production, you'd capture from DirectShow camera
    const int width = 640;
    const int height = 480;

    while (m_running)
    {
        // Create a test pattern bitmap
        Bitmap bitmap(width, height, PixelFormat24bppRGB);
        Graphics graphics(&bitmap);
        
        // Draw test pattern
        static int frame = 0;
        SolidBrush bgBrush(Color(20, 20, 40));
        graphics.FillRectangle(&bgBrush, 0, 0, width, height);
        
        // Draw grid
        Pen gridPen(Color(0, 255, 0), 1);
        for (int x = 0; x < width; x += 50)
            graphics.DrawLine(&gridPen, x, 0, x, height);
        for (int y = 0; y < height; y += 50)
            graphics.DrawLine(&gridPen, 0, y, width, y);
        
        // Draw crosshair
        Pen crosshairPen(Color(255, 0, 64), 2);
        graphics.DrawLine(&crosshairPen, width/2 - 30, height/2, width/2 + 30, height/2);
        graphics.DrawLine(&crosshairPen, width/2, height/2 - 30, width/2, height/2 + 30);
        graphics.DrawEllipse(&crosshairPen, width/2 - 40, height/2 - 40, 80, 80);
        
        // Draw text
        Font font(L"Consolas", 16);
        SolidBrush textBrush(Color(0, 255, 0));
        std::wstring text = L"PTZ CAMERA STREAM\nFrame: " + std::to_wstring(frame++);
        graphics.DrawString(text.c_str(), -1, &font, PointF(20, 20), &textBrush);

        // Encode to JPEG
        CLSID jpegClsid;
        GetEncoderClsid(L"image/jpeg", &jpegClsid);

        IStream* pStream = nullptr;
        CreateStreamOnHGlobal(NULL, TRUE, &pStream);
        
        if (pStream)
        {
            bitmap.Save(pStream, &jpegClsid, NULL);
            
            STATSTG stats;
            pStream->Stat(&stats, STATFLAG_DEFAULT);
            ULONG size = (ULONG)stats.cbSize.QuadPart;
            
            std::vector<BYTE> jpegData(size);
            LARGE_INTEGER li{};
            pStream->Seek(li, STREAM_SEEK_SET, NULL);
            pStream->Read(jpegData.data(), size, NULL);
            
            {
                std::lock_guard<std::mutex> lock(m_frameMutex);
                m_latestFrame = jpegData;
            }
            
            pStream->Release();
        }

        Sleep(33); // ~30 FPS
    }

    GdiplusShutdown(gdiplusToken);
    std::cout << "[MJPEG] Capture thread stopped" << std::endl;
}

std::vector<BYTE> MJPEGStreamer::CaptureFrame()
{
    std::lock_guard<std::mutex> lock(m_frameMutex);
    return m_latestFrame;
}

