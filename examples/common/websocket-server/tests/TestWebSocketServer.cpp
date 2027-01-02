/*
 *
 *    Copyright (c) 2026 Project CHIP Authors
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#include "../WebSocketServer.h"

#include <pw_unit_test/framework.h>

#include <lib/core/StringBuilderAdapters.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/tests/ExtraPwTestMacros.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

namespace {

constexpr char kStopMessage[] = "stop";
constexpr char kWebOrigin[]   = "http://example.com";

sockaddr_in LoopbackAddress(uint16_t port)
{
    sockaddr_in address     = {};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port        = htons(port);
    return address;
}

uint16_t FindFreePort()
{
    int fd              = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address = LoopbackAddress(0);
    socklen_t length    = sizeof(address);
    bool found          = bind(fd, reinterpret_cast<sockaddr *>(&address), length) == 0 &&
        getsockname(fd, reinterpret_cast<sockaddr *>(&address), &length) == 0;
    close(fd);
    return found ? ntohs(address.sin_port) : 0;
}

class TestClient
{
public:
    ~TestClient() { Disconnect(); }

    bool ConnectSocket(uint16_t port)
    {
        mSocket             = socket(AF_INET, SOCK_STREAM, 0);
        timeval timeout     = { .tv_sec = 5, .tv_usec = 0 };
        sockaddr_in address = LoopbackAddress(port);
        if (setsockopt(mSocket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
            connect(mSocket, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0)
        {
            return true;
        }
        Disconnect();
        return false;
    }

    // Returns true if the server accepts the WebSocket handshake.
    bool Connect(uint16_t port, const char * origin = nullptr)
    {
        if (!ConnectSocket(port))
        {
            return false;
        }

        std::string request = "GET / HTTP/1.1\r\n"
                              "Host: localhost\r\n"
                              "Upgrade: websocket\r\n"
                              "Connection: Upgrade\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                              "Sec-WebSocket-Version: 13\r\n";
        if (origin != nullptr)
        {
            request += std::string("Origin: ") + origin + "\r\n";
        }
        request += "\r\n";
        if (!Write(request))
        {
            return false;
        }

        std::string response;
        while (response.find("\r\n\r\n") == std::string::npos)
        {
            char c;
            if (read(mSocket, &c, 1) != 1)
            {
                return false;
            }
            response += c;
        }
        return response.rfind("HTTP/1.1 101", 0) == 0;
    }

    void Disconnect()
    {
        if (mSocket >= 0)
        {
            close(mSocket);
            mSocket = -1;
        }
    }

    // Only supports payloads whose length fits in the 7-bit length field.
    bool Send(const std::string & message)
    {
        constexpr char kFinalTextFrame = static_cast<char>(0x81);
        constexpr uint8_t kMasked      = 0x80;

        std::string frame;
        frame += kFinalTextFrame;
        frame += static_cast<char>(kMasked | message.size());
        frame += std::string(4, '\0'); // An all-zero mask leaves the payload unchanged.
        frame += message;
        return Write(frame);
    }

    // Returns an empty string on timeout or disconnection.
    std::string Receive()
    {
        uint8_t header[2];
        if (!Read(header, sizeof(header)))
        {
            return "";
        }
        std::string payload(header[1], '\0');
        return Read(payload.data(), payload.size()) ? payload : "";
    }

private:
    bool Write(const std::string & data) { return write(mSocket, data.data(), data.size()) == static_cast<ssize_t>(data.size()); }

    bool Read(void * buffer, size_t size) { return recv(mSocket, buffer, size, MSG_WAITALL) == static_cast<ssize_t>(size); }

    int mSocket = -1;
};

// Replies to every message with "re:<message>".
class EchoDelegate : public WebSocketServerDelegate
{
public:
    EchoDelegate(WebSocketServer & server) : mServer(server) {}

    bool OnWebSocketMessageReceived(char * msg) override
    {
        if (strcmp(msg, kStopMessage) == 0)
        {
            return false;
        }
        mServer.Send((std::string("re:") + msg).c_str());
        return true;
    }

private:
    WebSocketServer & mServer;
};

class TestWebSocketServer : public ::testing::Test
{
public:
    static void SetUpTestSuite() { ASSERT_SUCCESS(chip::Platform::MemoryInit()); }
    static void TearDownTestSuite() { chip::Platform::MemoryShutdown(); }

    void SetUp() override
    {
        mPort = FindFreePort();
        ASSERT_NE(mPort, 0);
        mThread = std::thread([this] { mRunResult = mServer.Run(chip::MakeOptional(mPort), &mDelegate); });

        bool listening = false;
        for (int attempt = 0; attempt < 100 && !listening; attempt++)
        {
            listening = TestClient().ConnectSocket(mPort);
            if (!listening)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
        ASSERT_TRUE(listening);
    }

    void TearDown() override
    {
        if (!mThread.joinable())
        {
            return;
        }

        // The delegate makes Run() return when it receives this message.
        TestClient client;
        bool stopped = client.Connect(mPort) && client.Send(kStopMessage);
        EXPECT_TRUE(stopped);
        if (!stopped)
        {
            mServer.Stop();
        }
        mThread.join();
        EXPECT_SUCCESS(mRunResult);
    }

protected:
    uint16_t mPort = 0;

private:
    WebSocketServer mServer;
    EchoDelegate mDelegate{ mServer };
    std::thread mThread;
    CHIP_ERROR mRunResult = CHIP_NO_ERROR;
};

TEST_F(TestWebSocketServer, RepliesToClientWithoutOrigin)
{
    TestClient client;
    ASSERT_TRUE(client.Connect(mPort));
    ASSERT_TRUE(client.Send("a"));
    EXPECT_EQ(client.Receive(), "re:a");
}

TEST_F(TestWebSocketServer, RefusesConnectionWithOrigin)
{
    EXPECT_FALSE(TestClient().Connect(mPort, kWebOrigin));
    EXPECT_FALSE(TestClient().Connect(mPort, "null"));
}

TEST_F(TestWebSocketServer, RefusedConnectionDoesNotAffectConnectedClient)
{
    TestClient client;
    ASSERT_TRUE(client.Connect(mPort));

    EXPECT_FALSE(TestClient().Connect(mPort, kWebOrigin));

    ASSERT_TRUE(client.Send("a"));
    EXPECT_EQ(client.Receive(), "re:a");
}

TEST_F(TestWebSocketServer, KeepsServingAfterSecondClientDisconnects)
{
    TestClient first;
    ASSERT_TRUE(first.Connect(mPort));

    {
        TestClient second;
        ASSERT_TRUE(second.Connect(mPort));
    }
    // The server handles this handshake after it has handled the disconnection above.
    EXPECT_FALSE(TestClient().Connect(mPort, kWebOrigin));

    // Replies only go to the most recent client, which is gone, so this reply is dropped.
    ASSERT_TRUE(first.Send("a"));

    TestClient third;
    ASSERT_TRUE(third.Connect(mPort));
    ASSERT_TRUE(third.Send("b"));
    EXPECT_EQ(third.Receive(), "re:b");
}

} // namespace
