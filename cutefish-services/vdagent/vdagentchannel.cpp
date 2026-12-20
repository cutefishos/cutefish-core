// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "vdagentchannel.h"

#include <cerrno>
#include <chrono>
#include <sys/epoll.h>
#include <unistd.h>

#include "base/event_loop.h"
#include "base/file.h"

using namespace std::chrono_literals;

// Whatever the host does not read is dropped past this.
static constexpr size_t kMaxQueued = 64 * 1024 * 1024;

VdAgentChannel::VdAgentChannel(Opener opener)
    : m_loop(*cutefish::base::EventLoop::current())
    , m_opener(std::move(opener))
{
    m_retry.setSingleShot(true);
    m_retry.onTimeout = [this] {
        if (open() == OpenResult::Opened) {
            if (onReopened)
                onReopened();
        } else {
            m_retry.start(2s);
        }
    };
}

VdAgentChannel::~VdAgentChannel()
{
    close();
}

VdAgentChannel::OpenResult VdAgentChannel::open()
{
    const int fd = m_opener();
    if (fd < 0)
        return errno == EACCES ? OpenResult::Denied : OpenResult::Unavailable;
    m_fd = fd;
    m_watch = m_loop.watch(fd, EPOLLIN, [this](uint32_t events) {
        onEvents(events);
    });
    if (!m_watch) {
        close();
        return OpenResult::Unavailable;
    }
    return OpenResult::Opened;
}

void VdAgentChannel::close()
{
    if (m_watch)
        m_loop.unwatch(m_watch);
    m_watch = 0;
    if (m_fd >= 0)
        ::close(m_fd);
    m_fd = -1;
    m_output.clear();
}

void VdAgentChannel::retryLater()
{
    m_retry.start(2s);
}

void VdAgentChannel::write(std::string bytes)
{
    if (m_fd < 0 || m_output.size() + bytes.size() > kMaxQueued)
        return;
    m_output += bytes;
    flush();
}

void VdAgentChannel::flush()
{
    while (m_fd >= 0 && !m_output.empty()) {
        const ssize_t n = cutefish::base::file::writeWithoutSigpipe(m_fd, m_output.data(), m_output.size());
        if (n > 0) {
            m_output.erase(0, size_t(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            m_loop.setWatchEvents(m_watch, EPOLLIN | EPOLLOUT);
            return;
        } else {
            onEvents(EPOLLHUP);
            return;
        }
    }
    if (m_fd >= 0)
        m_loop.setWatchEvents(m_watch, EPOLLIN);
}

void VdAgentChannel::onEvents(uint32_t events)
{
    bool closed = events & (EPOLLHUP | EPOLLERR);
    if (events & EPOLLIN) {
        char buffer[4096];
        for (int i = 0; i < 16 && !closed; ++i) {
            const ssize_t n = ::read(m_fd, buffer, sizeof(buffer));
            if (n > 0) {
                if (onData)
                    onData(buffer, size_t(n));
                if (m_fd < 0)
                    return;
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else if (n < 0 && errno == EAGAIN) {
                break;
            } else {
                closed = true;
            }
        }
    }
    if (closed) {
        close();
        if (onClosed)
            onClosed();
        m_retry.start(2s);
        return;
    }
    if (events & EPOLLOUT)
        flush();
}
