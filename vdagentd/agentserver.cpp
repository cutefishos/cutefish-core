// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "agentserver.h"

#include <cerrno>
#include <filesystem>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "base/event_loop.h"

// The largest clipboard payload relayed, and what a slow agent may leave queued.
static constexpr size_t kMaxMessage = 33 * 1024 * 1024;
static constexpr size_t kMaxQueued = 80 * 1024 * 1024;

AgentServer::AgentServer(std::string path, Authorize authorize)
    : m_path(std::move(path))
    , m_authorize(std::move(authorize))
    , m_reader(kMaxMessage)
{
}

AgentServer::~AgentServer()
{
    drop();
    auto *loop = cutefish::base::EventLoop::current();
    if (m_listenWatch)
        loop->unwatch(m_listenWatch);
    if (m_listen >= 0) {
        close(m_listen);
        unlink(m_path.c_str());
    }
}

bool AgentServer::listen()
{
    std::error_code ignored;
    const std::filesystem::path directory = std::filesystem::path(m_path).parent_path();
    std::filesystem::create_directories(directory, ignored);
    unlink(m_path.c_str());

    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (m_path.size() >= sizeof(address.sun_path))
        return false;
    m_path.copy(address.sun_path, sizeof(address.sun_path) - 1);

    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    // Anyone may connect; the peer's session decides.
    const mode_t previous = umask(0);
    const bool bound = bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0
            && ::listen(fd, 1) == 0;
    umask(previous);
    if (!bound) {
        close(fd);
        return false;
    }
    chmod(m_path.c_str(), 0666);
    m_listen = fd;
    m_listenWatch = cutefish::base::EventLoop::current()->watch(fd, EPOLLIN, [this](uint32_t) {
        accept();
    });
    return true;
}

void AgentServer::accept()
{
    const int fd = ::accept4(m_listen, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0)
        return;
    ucred credentials {};
    socklen_t size = sizeof(credentials);
    if (m_client >= 0 || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &size) < 0
        || !m_authorize(credentials.pid, credentials.uid)) {
        close(fd);
        return;
    }
    m_client = fd;
    m_clientPid = credentials.pid;
    m_clientUid = credentials.uid;
    m_output.clear();
    m_reader.reset();
    m_clientWatch = cutefish::base::EventLoop::current()->watch(fd, EPOLLIN, [this](uint32_t events) {
        onClientEvents(events);
    });
    if (onConnected)
        onConnected();
}

void AgentServer::recheck()
{
    if (m_client >= 0 && !m_authorize(m_clientPid, m_clientUid))
        drop();
}

void AgentServer::drop()
{
    if (m_client < 0)
        return;
    if (m_clientWatch)
        cutefish::base::EventLoop::current()->unwatch(m_clientWatch);
    m_clientWatch = 0;
    close(m_client);
    m_client = -1;
    m_output.clear();
    if (onDisconnected)
        onDisconnected();
}

void AgentServer::send(std::string bytes)
{
    if (m_client < 0)
        return;
    if (m_output.size() + bytes.size() > kMaxQueued) {
        drop();
        return;
    }
    m_output += bytes;
    flush();
}

void AgentServer::flush()
{
    auto *loop = cutefish::base::EventLoop::current();
    while (m_client >= 0 && !m_output.empty()) {
        const ssize_t n = ::send(m_client, m_output.data(), m_output.size(), MSG_NOSIGNAL);
        if (n > 0) {
            m_output.erase(0, size_t(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            loop->setWatchEvents(m_clientWatch, EPOLLIN | EPOLLOUT);
            return;
        } else {
            drop();
            return;
        }
    }
    if (m_client >= 0)
        loop->setWatchEvents(m_clientWatch, EPOLLIN);
}

void AgentServer::onClientEvents(uint32_t events)
{
    bool closed = events & (EPOLLHUP | EPOLLERR);
    if (events & EPOLLIN) {
        char buffer[4096];
        for (int i = 0; i < 64 && !closed && m_client >= 0; ++i) {
            const ssize_t n = ::recv(m_client, buffer, sizeof(buffer), 0);
            if (n > 0) {
                std::vector<vdagent::Message> messages;
                if (!m_reader.feed(buffer, size_t(n), messages)) {
                    closed = true;
                    break;
                }
                for (const auto &message : messages) {
                    if (onMessage)
                        onMessage(message);
                    if (m_client < 0)
                        return;
                }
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
        drop();
        return;
    }
    if (events & EPOLLOUT)
        flush();
}
