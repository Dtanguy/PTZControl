#include "WebSocketServer.h"
#include <sstream>
#include <iostream>
#include <algorithm>

// Simple SHA-1 implementation for WebSocket handshake
class SHA1
{
public:
    SHA1() { Reset(); }

    void Update(const unsigned char* data, size_t len)
    {
        while (len--)
        {
            m_buffer[m_bufferSize++] = *data++;
            m_totalBits += 8;
            if (m_bufferSize == 64)
                ProcessBlock();
        }
    }

    void Final(unsigned char digest[20])
    {
        m_buffer[m_bufferSize++] = 0x80;
        if (m_bufferSize > 56)
        {
            while (m_bufferSize < 64)
                m_buffer[m_bufferSize++] = 0;
            ProcessBlock();
        }
        while (m_bufferSize < 56)
            m_buffer[m_bufferSize++] = 0;

        for (int i = 7; i >= 0; i--)
            m_buffer[m_bufferSize++] = (unsigned char)(m_totalBits >> (i * 8));
        ProcessBlock();

        for (int i = 0; i < 5; i++)
        {
            digest[i * 4 + 0] = (unsigned char)(m_h[i] >> 24);
            digest[i * 4 + 1] = (unsigned char)(m_h[i] >> 16);
            digest[i * 4 + 2] = (unsigned char)(m_h[i] >> 8);
            digest[i * 4 + 3] = (unsigned char)(m_h[i]);
        }
    }

private:
    void Reset()
    {
        m_h[0] = 0x67452301;
        m_h[1] = 0xEFCDAB89;
        m_h[2] = 0x98BADCFE;
        m_h[3] = 0x10325476;
        m_h[4] = 0xC3D2E1F0;
        m_bufferSize = 0;
        m_totalBits = 0;
    }

    void ProcessBlock()
    {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = (m_buffer[i * 4] << 24) | (m_buffer[i * 4 + 1] << 16) |
                   (m_buffer[i * 4 + 2] << 8) | m_buffer[i * 4 + 3];

        for (int i = 16; i < 80; i++)
        {
            uint32_t val = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
            w[i] = (val << 1) | (val >> 31);
        }

        uint32_t a = m_h[0], b = m_h[1], c = m_h[2], d = m_h[3], e = m_h[4];

        for (int i = 0; i < 80; i++)
        {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }

            uint32_t temp = ((a << 5) | (a >> 27)) + f + e + k + w[i];
            e = d; d = c; c = (b << 30) | (b >> 2); b = a; a = temp;
        }

        m_h[0] += a; m_h[1] += b; m_h[2] += c; m_h[3] += d; m_h[4] += e;
        m_bufferSize = 0;
    }

    uint32_t m_h[5];
    unsigned char m_buffer[64];
    size_t m_bufferSize;
    uint64_t m_totalBits;
};

WebSocketServer::WebSocketServer()
    : m_listenSocket(INVALID_SOCKET)
    , m_running(false)
{
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);
}

WebSocketServer::~WebSocketServer()
{
    Stop();
    WSACleanup();
}

bool WebSocketServer::Start(int port)
{
    m_listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_listenSocket == INVALID_SOCKET)
        return false;

    // Allow reuse of address
    int opt = 1;
    setsockopt(m_listenSocket, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(m_listenSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR)
    {
        closesocket(m_listenSocket);
        return false;
    }

    if (listen(m_listenSocket, SOMAXCONN) == SOCKET_ERROR)
    {
        closesocket(m_listenSocket);
        return false;
    }

    m_running = true;
    m_acceptThread = std::thread(&WebSocketServer::AcceptLoop, this);
    return true;
}

void WebSocketServer::Stop()
{
    m_running = false;

    if (m_listenSocket != INVALID_SOCKET)
    {
        closesocket(m_listenSocket);
        m_listenSocket = INVALID_SOCKET;
    }

    if (m_acceptThread.joinable())
        m_acceptThread.join();

    std::lock_guard<std::mutex> lock(m_clientsMutex);
    for (SOCKET client : m_clients)
        closesocket(client);
    m_clients.clear();
}

void WebSocketServer::AcceptLoop()
{
    while (m_running)
    {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(m_listenSocket, &readSet);

        timeval timeout{};
        timeout.tv_sec = 1;

        int result = select(0, &readSet, nullptr, nullptr, &timeout);
        if (result > 0 && FD_ISSET(m_listenSocket, &readSet))
        {
            SOCKET clientSocket = accept(m_listenSocket, nullptr, nullptr);
            if (clientSocket != INVALID_SOCKET)
            {
                std::thread([this, clientSocket]() {
                    ClientHandler(clientSocket);
                }).detach();
            }
        }
    }
}

void WebSocketServer::ClientHandler(SOCKET clientSocket)
{
    if (!PerformHandshake(clientSocket))
    {
        closesocket(clientSocket);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_clientsMutex);
        m_clients.push_back(clientSocket);
    }

    std::cout << "[WebSocket] Client connected" << std::endl;

    while (m_running)
    {
        std::string message = ReadWebSocketFrame(clientSocket);
        if (message.empty())
            break;

        std::cout << "[WebSocket] Received: " << message << std::endl;

        if (m_messageHandler)
        {
            std::string response = m_messageHandler(message);
            if (!response.empty())
            {
                SendWebSocketFrame(clientSocket, response);
                std::cout << "[WebSocket] Sent: " << response << std::endl;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_clientsMutex);
        m_clients.erase(std::remove(m_clients.begin(), m_clients.end(), clientSocket), m_clients.end());
    }

    closesocket(clientSocket);
    std::cout << "[WebSocket] Client disconnected" << std::endl;
}

bool WebSocketServer::PerformHandshake(SOCKET clientSocket)
{
    char buffer[4096];
    int received = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
    if (received <= 0)
        return false;

    buffer[received] = '\0';
    std::string request(buffer);

    // Find Sec-WebSocket-Key
    std::string keyHeader = "Sec-WebSocket-Key: ";
    size_t keyPos = request.find(keyHeader);
    if (keyPos == std::string::npos)
        return false;

    size_t keyStart = keyPos + keyHeader.length();
    size_t keyEnd = request.find("\r\n", keyStart);
    std::string key = request.substr(keyStart, keyEnd - keyStart);

    std::string acceptKey = ComputeWebSocketAcceptKey(key);

    std::ostringstream response;
    response << "HTTP/1.1 101 Switching Protocols\r\n"
             << "Upgrade: websocket\r\n"
             << "Connection: Upgrade\r\n"
             << "Sec-WebSocket-Accept: " << acceptKey << "\r\n"
             << "\r\n";

    std::string responseStr = response.str();
    return send(clientSocket, responseStr.c_str(), (int)responseStr.length(), 0) != SOCKET_ERROR;
}

std::string WebSocketServer::ReadWebSocketFrame(SOCKET clientSocket)
{
    unsigned char header[2];
    if (recv(clientSocket, (char*)header, 2, 0) != 2)
        return "";

    bool fin = (header[0] & 0x80) != 0;
    int opcode = header[0] & 0x0F;
    bool masked = (header[1] & 0x80) != 0;
    uint64_t payloadLen = header[1] & 0x7F;

    // Close frame
    if (opcode == 8)
        return "";

    // Ping frame - respond with pong
    if (opcode == 9)
    {
        unsigned char pong[2] = { 0x8A, 0x00 };
        send(clientSocket, (char*)pong, 2, 0);
        return ReadWebSocketFrame(clientSocket);
    }

    if (payloadLen == 126)
    {
        unsigned char extLen[2];
        if (recv(clientSocket, (char*)extLen, 2, 0) != 2)
            return "";
        payloadLen = (extLen[0] << 8) | extLen[1];
    }
    else if (payloadLen == 127)
    {
        unsigned char extLen[8];
        if (recv(clientSocket, (char*)extLen, 8, 0) != 8)
            return "";
        payloadLen = 0;
        for (int i = 0; i < 8; i++)
            payloadLen = (payloadLen << 8) | extLen[i];
    }

    unsigned char mask[4] = { 0 };
    if (masked)
    {
        if (recv(clientSocket, (char*)mask, 4, 0) != 4)
            return "";
    }

    std::string payload(payloadLen, '\0');
    size_t received = 0;
    while (received < payloadLen)
    {
        int r = recv(clientSocket, &payload[received], (int)(payloadLen - received), 0);
        if (r <= 0)
            return "";
        received += r;
    }

    if (masked)
    {
        for (size_t i = 0; i < payloadLen; i++)
            payload[i] ^= mask[i % 4];
    }

    return payload;
}

void WebSocketServer::SendWebSocketFrame(SOCKET clientSocket, const std::string& message)
{
    std::vector<unsigned char> frame;
    frame.push_back(0x81); // FIN + text frame

    if (message.length() < 126)
    {
        frame.push_back((unsigned char)message.length());
    }
    else if (message.length() < 65536)
    {
        frame.push_back(126);
        frame.push_back((unsigned char)(message.length() >> 8));
        frame.push_back((unsigned char)(message.length() & 0xFF));
    }
    else
    {
        frame.push_back(127);
        for (int i = 7; i >= 0; i--)
            frame.push_back((unsigned char)(message.length() >> (i * 8)));
    }

    frame.insert(frame.end(), message.begin(), message.end());
    send(clientSocket, (const char*)frame.data(), (int)frame.size(), 0);
}

void WebSocketServer::Broadcast(const std::string& message)
{
    std::lock_guard<std::mutex> lock(m_clientsMutex);
    for (SOCKET client : m_clients)
        SendWebSocketFrame(client, message);
}

std::string WebSocketServer::Base64Encode(const unsigned char* data, size_t length)
{
    static const char* chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((length + 2) / 3 * 4);

    for (size_t i = 0; i < length; i += 3)
    {
        unsigned int n = data[i] << 16;
        if (i + 1 < length) n |= data[i + 1] << 8;
        if (i + 2 < length) n |= data[i + 2];

        result.push_back(chars[(n >> 18) & 63]);
        result.push_back(chars[(n >> 12) & 63]);
        result.push_back(i + 1 < length ? chars[(n >> 6) & 63] : '=');
        result.push_back(i + 2 < length ? chars[n & 63] : '=');
    }

    return result;
}

std::string WebSocketServer::ComputeWebSocketAcceptKey(const std::string& key)
{
    std::string concat = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

    SHA1 sha1;
    sha1.Update((const unsigned char*)concat.c_str(), concat.length());

    unsigned char digest[20];
    sha1.Final(digest);

    return Base64Encode(digest, 20);
}

