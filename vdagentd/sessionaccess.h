// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <functional>
#include <sys/types.h>

struct sd_login_monitor;

// True when the process belongs to the active session of seat0 and that
// session is owned by `uid`, the user the process runs as.
bool belongsToActiveSession(pid_t pid, uid_t uid);

// Calls changed() whenever logind's sessions or seats change.
class SessionMonitor
{
public:
    SessionMonitor();
    ~SessionMonitor();

    SessionMonitor(const SessionMonitor &) = delete;
    SessionMonitor &operator=(const SessionMonitor &) = delete;

    std::function<void()> changed;

private:
    sd_login_monitor *m_monitor = nullptr;
    int m_watch = 0;
};
