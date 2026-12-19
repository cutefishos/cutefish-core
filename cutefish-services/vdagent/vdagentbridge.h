// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/signal.h"
#include "base/timer.h"

#include "guestclipboard.h"
#include "vdagentprotocol.h"

// Shares the guest's clipboard with the host through the SPICE agent protocol:
// on demand, text and PNG images, the clipboard selection only.
class VdAgentBridge
{
public:
    // Writes bytes to the daemon, which relays them to the host.
    using Send = std::function<void(std::string)>;

    VdAgentBridge(GuestClipboard &clipboard, Send send,
                  std::chrono::milliseconds fetchTimeout = std::chrono::seconds(10));
    ~VdAgentBridge();

    VdAgentBridge(const VdAgentBridge &) = delete;
    VdAgentBridge &operator=(const VdAgentBridge &) = delete;

    // Takes the clipboard capabilities; the daemon announces them to the host
    // and passes the host's capabilities on. Also after the connection is made again.
    void start();
    // The host is gone: forget what it announced and what it owns.
    void reset();
    // Bytes read from the daemon. False when the stream is broken.
    bool receive(const char *bytes, size_t size);

private:
    struct Pending
    {
        std::vector<GuestClipboard::Done> waiting;
        std::unique_ptr<cutefish::base::Timer> timeout;
    };

    bool ready() const;
    bool withSelection() const;
    void handle(const vdagent::Message &message);
    void announce(const std::string &data);
    void handleGrab(const vdagent::ClipboardMessage &message);
    void handleRequest(const vdagent::ClipboardMessage &message);
    void handleData(const vdagent::ClipboardMessage &message);
    void releaseHost();
    void guestSelectionChanged(const std::vector<std::string> &mimes);
    void grabForHost();
    void fetchFromHost(uint32_t type, GuestClipboard::Done done);
    void finishPending(uint32_t type, bool ok, const std::string &data);
    void failAllPending();

    GuestClipboard &m_clipboard;
    Send m_send;
    std::chrono::milliseconds m_fetchTimeout;
    vdagent::ChunkReader m_reader;
    vdagent::Capabilities m_capabilities;
    bool m_hostAnnounced = false;
    bool m_hostByDemand = false;
    bool m_hostSelection = false;
    std::vector<std::string> m_guestMimes;
    // The host was told the guest owns the clipboard.
    bool m_guestGrabbed = false;
    // A source of the host's clipboard is the guest's selection.
    bool m_hostOwns = false;
    std::map<uint32_t, Pending> m_pending;
    std::vector<cutefish::base::Subscription> m_subscriptions;
};
