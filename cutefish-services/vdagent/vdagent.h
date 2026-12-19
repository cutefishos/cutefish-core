// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>

class VdAgentBridge;
class VdAgentChannel;
class WaylandGuestClipboard;

// Shares the clipboard with the host of a virtual machine through cutefish-vdagentd,
// which owns the SPICE agent channel. Does nothing where the channel is absent.
class VdAgent
{
public:
    VdAgent();
    ~VdAgent();

    VdAgent(const VdAgent &) = delete;
    VdAgent &operator=(const VdAgent &) = delete;

private:
    std::unique_ptr<WaylandGuestClipboard> m_clipboard;
    std::unique_ptr<VdAgentChannel> m_channel;
    std::unique_ptr<VdAgentBridge> m_bridge;
};
