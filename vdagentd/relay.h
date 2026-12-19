// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "pointer.h"
#include "vdagentprotocol.h"

// What the daemon does with the messages of the host and of the session
// agent, with no I/O: the pointer is driven here, the clipboard is relayed
// and only offered to the host while a session agent is connected.
class VdAgentRelay
{
public:
    struct Output
    {
        // Encoded chunks for the agent port.
        std::function<void(std::string)> toHost;
        // Encoded chunks for the session agent's socket.
        std::function<void(std::string)> toAgent;
        std::function<void(const std::vector<InputEvent> &)> input;
    };

    explicit VdAgentRelay(Output output);

    // Asks the host for its capabilities.
    void start();
    void setDisplaySize(int width, int height);
    // After the host closed and reopened the channel.
    void hostReset();

    void hostMessage(const vdagent::Message &message);
    void agentMessage(const vdagent::Message &message);
    void agentConnected();
    void agentDisconnected();

    bool hasAgent() const { return m_agent; }

private:
    vdagent::Capabilities capabilities() const;
    void announce(bool request);
    bool hostHasSelection() const;

    Output m_output;
    PointerTranslator m_pointer;
    bool m_agent = false;
    bool m_hostAnnounced = false;
    vdagent::Capabilities m_hostCapabilities;
    // The host was told the guest owns the clipboard.
    bool m_guestGrabbed = false;
};
