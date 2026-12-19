// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "base/timer.h"

namespace cutefish::base {
class EventLoop;
}

// A non-blocking byte channel to the agent peer: the virtio serial port or
// the daemon's socket, opened again by itself after the other end closes it.
class VdAgentChannel
{
public:
    // Returns a non-blocking descriptor, or -1 with errno set.
    using Opener = std::function<int()>;

    explicit VdAgentChannel(Opener opener);
    ~VdAgentChannel();

    VdAgentChannel(const VdAgentChannel &) = delete;
    VdAgentChannel &operator=(const VdAgentChannel &) = delete;

    enum class OpenResult {
        Opened,
        // Not there, or someone else holds it.
        Unavailable,
        Denied,
    };

    OpenResult open();
    bool isOpen() const { return m_fd >= 0; }
    void write(std::string bytes);
    // Tries to open again in a moment, until it does.
    void retryLater();

    std::function<void(const char *, size_t)> onData;
    // The other end closed; the channel is closed and retried by itself.
    std::function<void()> onClosed;
    std::function<void()> onReopened;

private:
    void onEvents(uint32_t events);
    void flush();
    void close();

    cutefish::base::EventLoop &m_loop;
    Opener m_opener;
    int m_fd = -1;
    int m_watch = 0;
    std::string m_output;
    cutefish::base::Timer m_retry;
};
