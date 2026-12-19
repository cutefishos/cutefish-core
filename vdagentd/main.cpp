// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "base/event_loop.h"

#include "daemon.h"

int main()
{
    cutefish::base::EventLoop loop;
    VdAgentDaemon daemon;
    if (const int status = daemon.start())
        return status;
    return loop.run();
}
