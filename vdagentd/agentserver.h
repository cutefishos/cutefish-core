// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <functional>
#include <string>
#include <sys/types.h>

#include "vdagentprotocol.h"

// The socket a session agent connects to. One agent at a time, and only a
// process the authorize function accepts; messages are the agent protocol's,
// carried as its chunk stream.
class AgentServer
{
public:
    using Authorize = std::function<bool(pid_t, uid_t)>;

    AgentServer(std::string path, Authorize authorize);
    ~AgentServer();

    AgentServer(const AgentServer &) = delete;
    AgentServer &operator=(const AgentServer &) = delete;

    bool listen();
    bool hasAgent() const { return m_client >= 0; }
    void send(std::string bytes);
    // Drops the agent when it is no longer accepted.
    void recheck();

    std::function<void()> onConnected;
    std::function<void()> onDisconnected;
    std::function<void(const vdagent::Message &)> onMessage;

private:
    void accept();
    void onClientEvents(uint32_t events);
    void flush();
    void drop();

    std::string m_path;
    Authorize m_authorize;
    int m_listen = -1;
    int m_listenWatch = 0;
    int m_client = -1;
    int m_clientWatch = 0;
    pid_t m_clientPid = 0;
    uid_t m_clientUid = 0;
    std::string m_output;
    vdagent::ChunkReader m_reader;
};
