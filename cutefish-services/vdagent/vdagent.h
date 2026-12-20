// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>

#include "base/signal.h"

namespace cutefish::display {
class DisplayClient;
}

class VdAgentBridge;
class VdAgentChannel;
class WaylandGuestClipboard;

// Reports the scanout size and shares the clipboard through cutefish-vdagentd.
class VdAgent
{
public:
    VdAgent();
    ~VdAgent();

    VdAgent(const VdAgent &) = delete;
    VdAgent &operator=(const VdAgent &) = delete;

private:
    void sendDisplaySize();

    std::unique_ptr<WaylandGuestClipboard> m_clipboard;
    std::unique_ptr<VdAgentChannel> m_channel;
    std::unique_ptr<VdAgentBridge> m_bridge;
    std::unique_ptr<cutefish::display::DisplayClient> m_display;
    cutefish::base::Subscription m_displayChanged;
};
