#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>
#include <functional>
#include <thread>
#include <atomic>
#include <mutex>

#pragma comment(lib, "ws2_32.lib")

class WebSocketServer
{
public:
    using MessageHandler = std::function<std::string(const std::string&)>;

    WebSocketServer();
    ~WebSocketServer();

    bool Start(int port);
    void Stop();
    void SetMessageHandler(MessageHandler handler) { m_messageHandler = handler; }
    void Broadcast(const std::string& message);

private:
    void AcceptLoop();
    void ClientHandler(SOCKET clientSocket);
    bool PerformHandshake(SOCKET clientSocket);
    std::string ReadWebSocketFrame(SOCKET clientSocket);
    void SendWebSocketFrame(SOCKET clientSocket, const std::string& message);
    std::string Base64Encode(const unsigned char* data, size_t length);
    std::string ComputeWebSocketAcceptKey(const std::string& key);

    SOCKET m_listenSocket;
    std::atomic<bool> m_running;
    std::thread m_acceptThread;
    std::vector<SOCKET> m_clients;
    std::mutex m_clientsMutex;
    MessageHandler m_messageHandler;
};

