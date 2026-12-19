// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>
#include <vector>

#include "agentserver.h"
#include "displaysize.h"
#include "relay.h"
#include "sessionaccess.h"
#include "uinputpointer.h"
#include "vdagentchannel.h"

struct udev;
struct udev_monitor;

// Owns the SPICE agent channel of a virtual machine: drives the pointer
// from the host's states and relays the clipboard for the active session.
// The exit status of a daemon that cannot drive the pointer; systemd does not restart it.
constexpr int kPointerFailure = 78;

class VdAgentDaemon
{
public:
    VdAgentDaemon();
    ~VdAgentDaemon();

    VdAgentDaemon(const VdAgentDaemon &) = delete;
    VdAgentDaemon &operator=(const VdAgentDaemon &) = delete;

    // 0 once running; otherwise the exit status to give.
    int start();

private:
    void refreshDisplay();
    void receiveFromHost(const char *bytes, size_t size);

    std::unique_ptr<VdAgentChannel> m_port;
    std::unique_ptr<AgentServer> m_server;
    std::unique_ptr<VdAgentRelay> m_relay;
    SessionMonitor m_sessions;
    UinputPointer m_pointer;
    vdagent::ChunkReader m_reader;
    DisplaySize m_size;
    udev *m_udev = nullptr;
    udev_monitor *m_drmMonitor = nullptr;
    int m_drmWatch = 0;
};
