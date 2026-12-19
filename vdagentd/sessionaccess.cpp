// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "sessionaccess.h"

#include <cstdlib>
#include <string>
#include <sys/epoll.h>
#include <systemd/sd-login.h>

#include "base/event_loop.h"

bool belongsToActiveSession(pid_t pid, uid_t uid)
{
    char *session = nullptr;
    if (sd_pid_get_session(pid, &session) < 0)
        return false;
    const std::string peerSession = session;
    std::free(session);

    char *active = nullptr;
    uid_t activeUid = 0;
    if (sd_seat_get_active("seat0", &active, &activeUid) < 0 || !active)
        return false;
    const std::string activeSession = active;
    std::free(active);

    uid_t sessionUid = 0;
    if (sd_session_get_uid(peerSession.c_str(), &sessionUid) < 0)
        return false;
    return peerSession == activeSession && activeUid == uid && sessionUid == uid;
}

SessionMonitor::SessionMonitor()
{
    if (sd_login_monitor_new(nullptr, &m_monitor) < 0) {
        m_monitor = nullptr;
        return;
    }
    auto *loop = cutefish::base::EventLoop::current();
    m_watch = loop->watch(sd_login_monitor_get_fd(m_monitor), EPOLLIN, [this](uint32_t) {
        sd_login_monitor_flush(m_monitor);
        if (changed)
            changed();
    });
}

SessionMonitor::~SessionMonitor()
{
    if (m_watch)
        cutefish::base::EventLoop::current()->unwatch(m_watch);
    if (m_monitor)
        sd_login_monitor_unref(m_monitor);
}
