#pragma once

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <dshow.h>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "strmiids.lib")

// Forward declare
struct ISampleGrabber;
struct ISampleGrabberCB;

// Sample Grabber GUIDs (defined in strmiids.lib)
EXTERN_C const CLSID CLSID_SampleGrabber;
EXTERN_C const IID IID_ISampleGrabber;
EXTERN_C const IID IID_ISampleGrabberCB;
EXTERN_C const CLSID CLSID_NullRenderer;

// ISampleGrabberCB interface
MIDL_INTERFACE("0579154A-2B53-4994-B0D0-E773148EFF85")
ISampleGrabberCB : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SampleCB(double SampleTime, IMediaSample *pSample) = 0;
    virtual HRESULT STDMETHODCALLTYPE BufferCB(double SampleTime, BYTE *pBuffer, long BufferLen) = 0;
};

// ISampleGrabber interface
MIDL_INTERFACE("6B652FFF-11FE-4fce-92AD-0266B5D7C78F")
ISampleGrabber : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetOneShot(BOOL OneShot) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetMediaType(const AM_MEDIA_TYPE *pType) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetConnectedMediaType(AM_MEDIA_TYPE *pType) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBufferSamples(BOOL BufferThem) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentBuffer(long *pBufferSize, long *pBuffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSample(IMediaSample **ppSample) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCallback(ISampleGrabberCB *pCallback, long WhichMethodToCallback) = 0;
};

class MJPEGStreamer : public ISampleGrabberCB
{
public:
    MJPEGStreamer();
    ~MJPEGStreamer();

    bool Start(int cameraIndex, int port = 8080);
    void Stop();
    bool IsStreaming() const { return m_streaming; }
    std::string GetStreamUrl() const;

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv);
    STDMETHODIMP_(ULONG) AddRef();
    STDMETHODIMP_(ULONG) Release();

    // ISampleGrabberCB
    STDMETHODIMP SampleCB(double SampleTime, IMediaSample *pSample);
    STDMETHODIMP BufferCB(double SampleTime, BYTE *pBuffer, long BufferLen);

private:
    bool InitializeCapture(int cameraIndex);
    void ReleaseCapture();
    void HttpServerThread();
    void HandleClient(SOCKET clientSocket);
    std::vector<BYTE> EncodeFrameToJPEG(BYTE* pBuffer, long width, long height);

    std::atomic<bool> m_streaming;
    std::atomic<bool> m_running;
    int m_port;
    int m_cameraIndex;
    SOCKET m_serverSocket;
    std::thread m_serverThread;

    // DirectShow
    IGraphBuilder* m_pGraph;
    ICaptureGraphBuilder2* m_pCapture;
    IMediaControl* m_pControl;
    IBaseFilter* m_pSourceFilter;
    IBaseFilter* m_pGrabberFilter;
    IBaseFilter* m_pNullRenderer;
    ISampleGrabber* m_pGrabber;

    // Frame data
    std::mutex m_frameMutex;
    std::vector<BYTE> m_latestFrame;
    long m_frameWidth;
    long m_frameHeight;
    
    // GDI+ token
    ULONG_PTR m_gdiplusToken;
};

