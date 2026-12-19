// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "pipetransfer.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/stat.h>
#include <unistd.h>

#include "base/event_loop.h"
#include "base/file.h"

using namespace cutefish::base;

PipeTransfer::PipeTransfer(int fd, bool writing, std::string bytes, size_t limit, Completion completion,
                           std::chrono::milliseconds timeout)
    : m_loop(*EventLoop::current())
    , m_fd(fd)
    , m_writing(writing)
    , m_bytes(std::move(bytes))
    , m_limit(limit)
    , m_completion(std::move(completion))
{
    const int flags = fcntl(fd, F_GETFL);
    struct stat status {};
    m_valid = flags >= 0 && fstat(fd, &status) == 0
            && (S_ISFIFO(status.st_mode) || S_ISSOCK(status.st_mode))
            && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
    if (m_valid)
        m_watch = m_loop.watch(fd, writing ? EPOLLOUT : EPOLLIN, [this](uint32_t) {
            pump();
        });
    m_timeout.setSingleShot(true);
    m_timeout.onTimeout = [this] {
        finish(false);
    };
    m_timeout.start(timeout);
    m_loop.post([this, alive = std::weak_ptr<bool>(m_alive)] {
        if (alive.lock())
            pump();
    });
}

PipeTransfer::~PipeTransfer()
{
    if (m_watch)
        m_loop.unwatch(m_watch);
    if (m_fd >= 0)
        close(m_fd);
}

void PipeTransfer::pump()
{
    if (m_fd < 0)
        return;
    if (!m_valid) {
        finish(false);
        return;
    }
    for (int i = 0; i < 16; ++i) {
        char buffer[4096];
        if (m_writing && m_offset == m_bytes.size()) {
            finish(true);
            return;
        }
        const ssize_t n = m_writing
                ? file::writeWithoutSigpipe(m_fd, m_bytes.data() + m_offset,
                                            std::min<size_t>(4096, m_bytes.size() - m_offset))
                : read(m_fd, buffer, sizeof(buffer));
        if (n > 0) {
            if (m_writing) {
                m_offset += size_t(n);
            } else {
                if (size_t(n) > m_limit - m_bytes.size()) {
                    finish(false);
                    return;
                }
                m_bytes.append(buffer, size_t(n));
            }
        } else if (!m_writing && n == 0) {
            finish(true);
            return;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            finish(false);
            return;
        }
    }
}

void PipeTransfer::finish(bool success)
{
    if (m_fd < 0)
        return;
    m_timeout.stop();
    if (m_watch)
        m_loop.unwatch(m_watch);
    m_watch = 0;
    close(m_fd);
    m_fd = -1;
    auto completion = std::move(m_completion);
    auto bytes = std::move(m_bytes);
    if (completion)
        completion(success, std::move(bytes));
}
