// PTZControlWS - WebSocket-based PTZ Camera Controller
// Headless version with WebSocket control interface

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <mutex>
#include <csignal>
#include <algorithm>

#include "CameraController.h"
#include "WebSocketServer.h"
#include "MJPEGStreamer.h"
#include "json.hpp"

// Global state
static WebSocketServer g_server;
static std::vector<CameraController> g_cameras;
static int g_currentCamera = 0;
static std::mutex g_cameraMutex;
static volatile bool g_running = true;
static MJPEGStreamer g_streamer;

// Supported camera name patterns
static const wchar_t* g_supportedCameras[] = {
    L"PTZ Pro",
    L"Logi Rally",
    L"ConferenceCam",
    L"Logi Group Camera"
};

void PrintBanner()
{
    std::cout << R"(
  ____  _____ ____   ____            _             _ __        ______  
 |  _ \|_   _|__  / / ___|___  _ __ | |_ _ __ ___ | |\ \      / / ___|
 | |_) | | |   / / | |   / _ \| '_ \| __| '__/ _ \| | \ \ /\ / /\___ \
 |  __/  | |  / /_ | |__| (_) | | | | |_| | | (_) | |  \ V  V /  ___) |
 |_|     |_| /____| \____\___/|_| |_|\__|_|  \___/|_|   \_/\_/  |____/
                                                                      
)" << std::endl;
    std::cout << "  WebSocket PTZ Camera Controller" << std::endl;
    std::cout << "  ================================" << std::endl << std::endl;
}

JSON CreateResponse(bool success, const std::string& message = "", const JSON& data = JSON())
{
    JSON response = json_object();
    response["success"] = success;
    if (!message.empty())
        response["message"] = message;
    if (data.type != JSON::Null)
        response["data"] = data;
    return response;
}

JSON HandleListCameras()
{
    auto devices = CameraController::ListDevices();
    
    JSON cameraList = json_object();
    cameraList.type = JSON::Array;
    
    for (const auto& dev : devices)
    {
        JSON cam = json_object();
        // Convert wide string to narrow string properly
        std::string name, path;
        name.reserve(dev.name.size());
        path.reserve(dev.devicePath.size());
        for (wchar_t c : dev.name) name += (char)c;
        for (wchar_t c : dev.devicePath) path += (char)c;
        cam["name"] = name;
        cam["path"] = path;
        cameraList.arrayValue.push_back(cam);
    }
    
    JSON data = json_object();
    data["cameras"] = cameraList;
    data["connected"] = (int)g_cameras.size();
    data["current"] = g_currentCamera;
    
    return CreateResponse(true, "", data);
}

JSON HandleConnect(const JSON& params)
{
    std::lock_guard<std::mutex> lock(g_cameraMutex);
    
    auto devices = CameraController::ListDevices();
    std::vector<std::wstring> toConnect;
    
    // If specific camera index provided
    if (params.contains("index"))
    {
        int idx = params.get_int("index");
        if (idx >= 0 && idx < (int)devices.size())
            toConnect.push_back(devices[idx].devicePath);
    }
    // If specific name filter provided
    else if (params.contains("name"))
    {
        std::string nameFilter = params.get_string("name");
        std::wstring wFilter(nameFilter.begin(), nameFilter.end());
        
        for (const auto& dev : devices)
        {
            if (dev.name.find(wFilter) != std::wstring::npos)
                toConnect.push_back(dev.devicePath);
        }
    }
    // Auto-detect supported cameras
    else
    {
        for (const auto& dev : devices)
        {
            for (const auto* pattern : g_supportedCameras)
            {
                if (dev.name.find(pattern) != std::wstring::npos)
                {
                    toConnect.push_back(dev.devicePath);
                    break;
                }
            }
        }
    }
    
    // Connect to cameras
    int connected = 0;
    for (const auto& path : toConnect)
    {
        if (g_cameras.size() >= 3) break; // Max 3 cameras
        
        CameraController cam;
        if (SUCCEEDED(cam.OpenDevice(path)))
        {
            g_cameras.push_back(std::move(cam));
            connected++;
        }
    }
    
    if (connected > 0)
    {
        JSON data = json_object();
        data["connected"] = connected;
        data["total"] = (int)g_cameras.size();
        return CreateResponse(true, "Connected to " + std::to_string(connected) + " camera(s)", data);
    }
    
    return CreateResponse(false, "No cameras found or connected");
}

JSON HandleDisconnect()
{
    std::lock_guard<std::mutex> lock(g_cameraMutex);
    
    int count = (int)g_cameras.size();
    for (auto& cam : g_cameras)
        cam.CloseDevice();
    g_cameras.clear();
    g_currentCamera = 0;
    
    return CreateResponse(true, "Disconnected " + std::to_string(count) + " camera(s)");
}

JSON HandleSelectCamera(const JSON& params)
{
    std::lock_guard<std::mutex> lock(g_cameraMutex);
    
    int idx = params.get_int("index", 0);
    if (idx < 0 || idx >= (int)g_cameras.size())
        return CreateResponse(false, "Invalid camera index");
    
    g_currentCamera = idx;
    
    JSON data = json_object();
    data["current"] = g_currentCamera;
    return CreateResponse(true, "Selected camera " + std::to_string(idx), data);
}

JSON HandlePTZ(const std::string& command, const JSON& params)
{
    std::lock_guard<std::mutex> lock(g_cameraMutex);
    
    if (g_cameras.empty())
        return CreateResponse(false, "No cameras connected");
    
    if (g_currentCamera < 0 || g_currentCamera >= (int)g_cameras.size())
        return CreateResponse(false, "Invalid current camera");
    
    CameraController& cam = g_cameras[g_currentCamera];
    
    if (command == "pan")
    {
        int direction = params.get_int("direction", 0);
        bool continuous = params.get_bool("continuous", false);
        if (continuous)
            cam.Pan(direction);
        else
            cam.MovePan(direction);
        return CreateResponse(true, "Pan " + std::to_string(direction));
    }
    else if (command == "tilt")
    {
        int direction = params.get_int("direction", 0);
        bool continuous = params.get_bool("continuous", false);
        if (continuous)
            cam.Tilt(direction);
        else
            cam.MoveTilt(direction);
        return CreateResponse(true, "Tilt " + std::to_string(direction));
    }
    else if (command == "zoom")
    {
        int direction = params.get_int("direction", 0);
        int newZoom = cam.Zoom(direction);
        JSON data = json_object();
        data["zoom"] = newZoom;
        return CreateResponse(true, "Zoom", data);
    }
    else if (command == "home")
    {
        cam.GotoHome();
        return CreateResponse(true, "Moving to home position");
    }
    else if (command == "preset")
    {
        int num = params.get_int("number", 0);
        bool save = params.get_bool("save", false);
        
        if (num < 0 || num >= CameraController::NUM_PRESETS)
            return CreateResponse(false, "Invalid preset number (0-7)");
        
        if (save)
        {
            cam.SavePreset(num);
            return CreateResponse(true, "Saved preset " + std::to_string(num));
        }
        else
        {
            cam.GotoPreset(num);
            return CreateResponse(true, "Recalled preset " + std::to_string(num));
        }
    }
    else if (command == "stop")
    {
        cam.Pan(0);
        cam.Tilt(0);
        return CreateResponse(true, "Stopped movement");
    }
    else if (command == "zoom_level")
    {
        int zoom = cam.GetCurrentZoom();
        JSON data = json_object();
        data["zoom"] = zoom;
        return CreateResponse(true, "", data);
    }
    
    return CreateResponse(false, "Unknown PTZ command: " + command);
}

JSON HandleSettings(const JSON& params)
{
    std::lock_guard<std::mutex> lock(g_cameraMutex);
    
    if (g_cameras.empty())
        return CreateResponse(false, "No cameras connected");
    
    CameraController& cam = g_cameras[g_currentCamera];
    
    if (params.contains("logitech_motion"))
        cam.UseLogitechMotionControl(params.get_bool("logitech_motion"));
    
    if (params.contains("motor_interval"))
        cam.SetMotorIntervalTimer(params.get_int("motor_interval"));
    
    JSON data = json_object();
    data["logitech_motion"] = cam.UseLogitechMotionControl();
    data["motor_interval"] = cam.GetMotorIntervalTimer();
    
    return CreateResponse(true, "Settings updated", data);
}

JSON HandleStreaming(const std::string& command, const JSON& params)
{
    if (command == "stream_start")
    {
        if (g_streamer.IsStreaming())
        {
            JSON data = json_object();
            data["streaming"] = true;
            data["url"] = g_streamer.GetStreamUrl();
            return CreateResponse(true, "Stream already running", data);
        }

        int port = params.get_int("port", 8080);
        int cameraIndex = g_currentCamera;
        
        if (g_streamer.Start(cameraIndex, port))
        {
            JSON data = json_object();
            data["streaming"] = true;
            data["url"] = g_streamer.GetStreamUrl();
            return CreateResponse(true, "Streaming started", data);
        }
        
        return CreateResponse(false, "Failed to start streaming");
    }
    else if (command == "stream_stop")
    {
        g_streamer.Stop();
        
        JSON data = json_object();
        data["streaming"] = false;
        data["url"] = "";
        return CreateResponse(true, "Streaming stopped", data);
    }
    else if (command == "stream_status")
    {
        JSON data = json_object();
        data["streaming"] = g_streamer.IsStreaming();
        data["url"] = g_streamer.IsStreaming() ? g_streamer.GetStreamUrl() : "";
        return CreateResponse(true, "", data);
    }
    
    return CreateResponse(false, "Unknown streaming command");
}

std::string HandleMessage(const std::string& message)
{
    try
    {
        JSON request = JSON::parse(message);
        std::string command = request.get_string("command");
        JSON params = request["params"];
        
        JSON response;
        
        if (command == "list")
            response = HandleListCameras();
        else if (command == "connect")
            response = HandleConnect(params);
        else if (command == "disconnect")
            response = HandleDisconnect();
        else if (command == "select")
            response = HandleSelectCamera(params);
        else if (command == "pan" || command == "tilt" || command == "zoom" ||
                 command == "home" || command == "preset" || command == "stop" ||
                 command == "zoom_level")
            response = HandlePTZ(command, params);
        else if (command == "settings")
            response = HandleSettings(params);
        else if (command == "stream_start" || command == "stream_stop" || command == "stream_status")
            response = HandleStreaming(command, params);
        else if (command == "status")
        {
            JSON data = json_object();
            data["cameras"] = (int)g_cameras.size();
            data["current"] = g_currentCamera;
            response = CreateResponse(true, "", data);
        }
        else
            response = CreateResponse(false, "Unknown command: " + command);
        
        return response.dump();
    }
    catch (const std::exception& e)
    {
        return CreateResponse(false, std::string("Error: ") + e.what()).dump();
    }
}

void SignalHandler(int signal)
{
    std::cout << "\n[Server] Shutting down..." << std::endl;
    g_running = false;
}

int main(int argc, char* argv[])
{
    int port = 8765;
    bool autoConnect = true;
    
    // Parse command line arguments
    for (int i = 1; i < argc; i++)
    {
        std::string arg = argv[i];
        if (arg == "-p" || arg == "--port")
        {
            if (i + 1 < argc)
                port = std::atoi(argv[++i]);
        }
        else if (arg == "-n" || arg == "--no-auto-connect")
        {
            autoConnect = false;
        }
        else if (arg == "-h" || arg == "--help")
        {
            std::cout << "PTZControlWS - WebSocket PTZ Camera Controller\n\n";
            std::cout << "Usage: PTZControlWS [options]\n\n";
            std::cout << "Options:\n";
            std::cout << "  -p, --port <port>     WebSocket port (default: 8765)\n";
            std::cout << "  -n, --no-auto-connect Don't auto-connect to cameras\n";
            std::cout << "  -h, --help            Show this help\n";
            return 0;
        }
    }
    
    PrintBanner();
    
    // Initialize COM
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    
    // Set up signal handler
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);
    
    // Auto-connect to cameras
    if (autoConnect)
    {
        std::cout << "[Camera] Scanning for cameras..." << std::endl;
        auto devices = CameraController::ListDevices();
        
        std::cout << "[Camera] Found " << devices.size() << " video device(s):" << std::endl;
        for (const auto& dev : devices)
        {
            std::wcout << L"  - " << dev.name << std::endl;
        }
        
        // Connect to supported cameras
        for (const auto& dev : devices)
        {
            if (g_cameras.size() >= 3) break;
            
            bool supported = false;
            for (const auto* pattern : g_supportedCameras)
            {
                if (dev.name.find(pattern) != std::wstring::npos)
                {
                    supported = true;
                    break;
                }
            }
            
            if (supported)
            {
                CameraController cam;
                if (SUCCEEDED(cam.OpenDevice(dev.devicePath)))
                {
                    std::wcout << L"[Camera] Connected to: " << dev.name << std::endl;
                    g_cameras.push_back(std::move(cam));
                }
            }
        }
        
        if (g_cameras.empty())
            std::cout << "[Camera] No supported PTZ cameras found (will accept WebSocket commands)" << std::endl;
        else
            std::cout << "[Camera] Connected to " << g_cameras.size() << " camera(s)" << std::endl;
    }
    
    // Set up WebSocket message handler
    g_server.SetMessageHandler(HandleMessage);
    
    // Start WebSocket server
    if (!g_server.Start(port))
    {
        std::cerr << "[Server] Failed to start WebSocket server on port " << port << std::endl;
        CoUninitialize();
        return 1;
    }
    
    std::cout << "\n[Server] WebSocket server running on ws://localhost:" << port << std::endl;
    std::cout << "[Server] Press Ctrl+C to stop\n" << std::endl;
    
    // Print command reference
    std::cout << "WebSocket Command Reference:" << std::endl;
    std::cout << "  {\"command\": \"list\"}                          - List available cameras" << std::endl;
    std::cout << "  {\"command\": \"connect\"}                       - Auto-connect to PTZ cameras" << std::endl;
    std::cout << "  {\"command\": \"connect\", \"params\": {\"index\": 0}} - Connect to specific camera" << std::endl;
    std::cout << "  {\"command\": \"select\", \"params\": {\"index\": 0}}  - Select active camera" << std::endl;
    std::cout << "  {\"command\": \"pan\", \"params\": {\"direction\": 1}}  - Pan right (1) or left (-1)" << std::endl;
    std::cout << "  {\"command\": \"tilt\", \"params\": {\"direction\": 1}} - Tilt up (1) or down (-1)" << std::endl;
    std::cout << "  {\"command\": \"zoom\", \"params\": {\"direction\": 1}} - Zoom in (1) or out (-1)" << std::endl;
    std::cout << "  {\"command\": \"home\"}                          - Go to home position" << std::endl;
    std::cout << "  {\"command\": \"preset\", \"params\": {\"number\": 0}} - Recall preset 0-7" << std::endl;
    std::cout << "  {\"command\": \"preset\", \"params\": {\"number\": 0, \"save\": true}} - Save preset" << std::endl;
    std::cout << "  {\"command\": \"stop\"}                          - Stop pan/tilt movement" << std::endl;
    std::cout << "  {\"command\": \"status\"}                        - Get current status" << std::endl;
    std::cout << "  {\"command\": \"stream_start\"}                  - Start MJPEG stream (port 8080)" << std::endl;
    std::cout << "  {\"command\": \"stream_start\", \"params\": {\"port\": 8081}} - Start on custom port" << std::endl;
    std::cout << "  {\"command\": \"stream_stop\"}                   - Stop MJPEG stream" << std::endl;
    std::cout << "  {\"command\": \"stream_status\"}                 - Get streaming status" << std::endl;
    std::cout << std::endl;
    
    // Main loop
    while (g_running)
    {
        Sleep(100);
    }
    
    // Cleanup
    g_server.Stop();
    g_streamer.Stop();
    
    {
        std::lock_guard<std::mutex> lock(g_cameraMutex);
        for (auto& cam : g_cameras)
            cam.CloseDevice();
        g_cameras.clear();
    }
    
    CoUninitialize();
    
    std::cout << "[Server] Shutdown complete" << std::endl;
    return 0;
}

