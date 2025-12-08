#pragma once

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <dshow.h>

#pragma comment(lib, "ws2_32.lib")
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>
#include <queue>

#pragma comment(lib, "strmiids.lib")

class MJPEGStreamer
{
public:
    MJPEGStreamer();
    ~MJPEGStreamer();

    bool Start(int cameraIndex, int port = 8080);
    void Stop();
    bool IsStreaming() const { return m_streaming; }
    std::string GetStreamUrl() const;

private:
    void HttpServerThread();
    void CaptureThread();
    void HandleClient(SOCKET clientSocket);
    std::vector<BYTE> CaptureFrame();
    
    std::atomic<bool> m_streaming;
    std::atomic<bool> m_running;
    int m_port;
    int m_cameraIndex;
    SOCKET m_serverSocket;
    std::thread m_serverThread;
    std::thread m_captureThread;
    
    std::mutex m_frameMutex;
    std::vector<BYTE> m_latestFrame;
    
    IGraphBuilder* m_pGraph;
    ICaptureGraphBuilder2* m_pCapture;
    IMediaControl* m_pControl;
    IBaseFilter* m_pSourceFilter;
};

