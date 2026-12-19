// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <chrono>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "base/event_loop.h"
#include "base/file.h"
#include "base/timer.h"

#include "agentserver.h"

using namespace vdagent;
using namespace std::chrono_literals;

namespace {

class ServerTest : public testing::Test
{
protected:
    ServerTest()
        : directory("/tmp", "vdagent-test")
        , path(directory.path() + "/agent.socket")
    {
    }

    int connectClient()
    {
        const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un address {};
        address.sun_family = AF_UNIX;
        path.copy(address.sun_path, sizeof(address.sun_path) - 1);
        EXPECT_EQ(connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)), 0);
        return fd;
    }

    void runFor(std::chrono::milliseconds duration)
    {
        cutefish::base::Timer quit;
        quit.setSingleShot(true);
        quit.onTimeout = [this] { loop.quit(); };
        quit.start(duration);
        loop.run();
    }

    cutefish::base::EventLoop loop;
    cutefish::base::file::TemporaryDirectory directory;
    std::string path;
};

} // namespace

TEST_F(ServerTest, UnauthorizedPeersAreRefused)
{
    AgentServer server(path, [](pid_t, uid_t) { return false; });
    ASSERT_TRUE(server.listen());
    int connected = 0;
    server.onConnected = [&] { ++connected; };
    const int client = connectClient();
    runFor(100ms);
    EXPECT_EQ(connected, 0);
    EXPECT_FALSE(server.hasAgent());
    char byte;
    EXPECT_EQ(recv(client, &byte, 1, 0), 0);
    close(client);
}

TEST_F(ServerTest, AuthorizationReceivesThePeersCredentials)
{
    pid_t seenPid = 0;
    uid_t seenUid = 0;
    AgentServer server(path, [&](pid_t pid, uid_t uid) {
        seenPid = pid;
        seenUid = uid;
        return true;
    });
    ASSERT_TRUE(server.listen());
    const int client = connectClient();
    runFor(100ms);
    EXPECT_EQ(seenPid, getpid());
    EXPECT_EQ(seenUid, getuid());
    EXPECT_TRUE(server.hasAgent());
    close(client);
}

TEST_F(ServerTest, OnlyOneAgentAtATime)
{
    AgentServer server(path, [](pid_t, uid_t) { return true; });
    ASSERT_TRUE(server.listen());
    int connected = 0;
    server.onConnected = [&] { ++connected; };
    const int first = connectClient();
    runFor(50ms);
    const int second = connectClient();
    runFor(50ms);
    EXPECT_EQ(connected, 1);
    char byte;
    EXPECT_EQ(recv(second, &byte, 1, 0), 0);
    close(first);
    close(second);
}

TEST_F(ServerTest, MessagesArriveWholeAndGoOutAgain)
{
    AgentServer server(path, [](pid_t, uid_t) { return true; });
    ASSERT_TRUE(server.listen());
    std::vector<Message> received;
    server.onMessage = [&](const Message &message) { received.push_back(message); };
    const int client = connectClient();
    runFor(50ms);

    const std::string big(100000, 'z');
    const std::string bytes = encodeMessage(Clipboard, big) + encodeMessage(ClipboardRelease, std::string());
    ASSERT_EQ(write(client, bytes.data(), bytes.size()), ssize_t(bytes.size()));
    runFor(150ms);
    ASSERT_EQ(received.size(), 2u);
    EXPECT_EQ(received[0].data, big);
    EXPECT_EQ(received[1].type, uint32_t(ClipboardRelease));

    server.send(encodeMessage(ClipboardRequest, std::string("abcd")));
    runFor(50ms);
    char buffer[64];
    const ssize_t n = recv(client, buffer, sizeof(buffer), MSG_DONTWAIT);
    EXPECT_EQ(n, ssize_t(8 + 20 + 4));
    close(client);
}

TEST_F(ServerTest, AMessageOverTheLimitIsDroppedAndABrokenStreamClosesTheAgent)
{
    AgentServer server(path, [](pid_t, uid_t) { return true; });
    ASSERT_TRUE(server.listen());
    int received = 0;
    int disconnected = 0;
    server.onMessage = [&](const Message &) { ++received; };
    server.onDisconnected = [&] { ++disconnected; };
    const int client = connectClient();
    runFor(50ms);

    // Larger than any clipboard payload: read and discarded.
    const std::string huge = encodeMessage(Clipboard, std::string(34 * 1024 * 1024, 'h'));
    size_t offset = 0;
    while (offset < huge.size()) {
        const ssize_t n = send(client, huge.data() + offset, std::min<size_t>(1 << 20, huge.size() - offset),
                               MSG_DONTWAIT);
        if (n > 0)
            offset += size_t(n);
        runFor(2ms);
    }
    runFor(100ms);
    EXPECT_EQ(received, 0);
    EXPECT_EQ(disconnected, 0);

    std::string garbage = encodeMessage(ClipboardRelease, std::string());
    garbage[8] = 9;
    ASSERT_EQ(write(client, garbage.data(), garbage.size()), ssize_t(garbage.size()));
    runFor(100ms);
    EXPECT_EQ(disconnected, 1);
    EXPECT_FALSE(server.hasAgent());
    close(client);
}

TEST_F(ServerTest, RecheckDropsAnAgentThatIsNoLongerAccepted)
{
    bool allowed = true;
    AgentServer server(path, [&](pid_t, uid_t) { return allowed; });
    ASSERT_TRUE(server.listen());
    int disconnected = 0;
    server.onDisconnected = [&] { ++disconnected; };
    const int client = connectClient();
    runFor(50ms);
    server.recheck();
    EXPECT_TRUE(server.hasAgent());
    allowed = false;
    server.recheck();
    EXPECT_FALSE(server.hasAgent());
    EXPECT_EQ(disconnected, 1);
    char byte;
    EXPECT_EQ(recv(client, &byte, 1, 0), 0);
    close(client);
}
