// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "relay.h"

using namespace vdagent;

VdAgentRelay::VdAgentRelay(Output output)
    : m_output(std::move(output))
{
}

Capabilities VdAgentRelay::capabilities() const
{
    Capabilities capabilities = m_agent ? clipboardCapabilities() : Capabilities();
    capabilities.set(CapMouseState);
    return capabilities;
}

void VdAgentRelay::announce(bool request)
{
    m_output.toHost(announceCapabilities(request, capabilities()));
}

bool VdAgentRelay::hostHasSelection() const
{
    return m_hostCapabilities.has(CapClipboardSelection);
}

void VdAgentRelay::start()
{
    announce(true);
}

void VdAgentRelay::refreshDisplay(std::optional<DisplaySize> preferred)
{
    if (preferred)
        m_preferredSize = *preferred;
    const DisplaySize size = m_sessionSize.value_or(m_preferredSize);
    if (size.width == m_pointer.width() && size.height == m_pointer.height())
        return;
    if (m_output.createPointer(size.width, size.height))
        m_pointer.setSize(size.width, size.height);
}

void VdAgentRelay::hostReset()
{
    m_hostAnnounced = false;
    m_hostCapabilities = Capabilities();
    m_guestGrabbed = false;
    if (m_agent)
        m_output.toAgent(encodeMessage(ClientDisconnected, std::string()));
}

void VdAgentRelay::hostMessage(const Message &message)
{
    switch (message.type) {
    case vdagent::MouseState: {
        const auto state = parseMouseState(message.data);
        if (!state)
            return;
        const auto events = m_pointer.translate(*state);
        if (!events.empty())
            m_output.input(events);
        return;
    }
    case AnnounceCapabilities: {
        const auto announcement = parseAnnouncement(message.data);
        if (!announcement)
            return;
        m_hostAnnounced = true;
        m_hostCapabilities = announcement->capabilities;
        if (announcement->request)
            announce(false);
        if (m_agent)
            m_output.toAgent(announceCapabilities(false, m_hostCapabilities));
        return;
    }
    case ClientDisconnected:
        hostReset();
        return;
    case ClipboardGrab:
        m_guestGrabbed = false;
        [[fallthrough]];
    case ClipboardRequest:
    case ClipboardRelease:
    case Clipboard:
        if (m_agent)
            m_output.toAgent(encodeMessage(message.type, message.data));
        return;
    default:
        return;
    }
}

void VdAgentRelay::agentMessage(const Message &message)
{
    if (!m_agent)
        return;
    switch (message.type) {
    case kSessionDisplaySize: {
        const auto size = parseSessionDisplaySize(message.data);
        if (size && size != m_sessionSize) {
            m_sessionSize = size;
            m_output.displayChanged();
        }
        return;
    }
    case ClipboardGrab:
        m_guestGrabbed = true;
        break;
    case ClipboardRelease:
        m_guestGrabbed = false;
        break;
    case ClipboardRequest:
    case Clipboard:
        break;
    default:
        return;
    }
    m_output.toHost(encodeMessage(message.type, message.data));
}

void VdAgentRelay::agentConnected()
{
    m_agent = true;
    announce(false);
    if (m_hostAnnounced)
        m_output.toAgent(announceCapabilities(false, m_hostCapabilities));
}

void VdAgentRelay::agentDisconnected()
{
    if (!m_agent)
        return;
    m_agent = false;
    if (m_sessionSize) {
        m_sessionSize.reset();
        m_output.displayChanged();
    }
    if (m_guestGrabbed) {
        m_guestGrabbed = false;
        m_output.toHost(clipboardRelease(hostHasSelection()));
    }
    announce(false);
}
