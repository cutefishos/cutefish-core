// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "vdagent.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "base/logging.h"
#include "cutefish/display/display_client.h"

#include "log.h"
#include "vdagentbridge.h"
#include "vdagentchannel.h"
#include "waylandguestclipboard.h"

static constexpr char kDaemonSocket[] = "/run/cutefish/vdagent.socket";
// Present in a virtual machine with a SPICE agent channel.
static constexpr char kAgentPort[] = "/dev/virtio-ports/com.redhat.spice.0";

static int connectToDaemon()
{
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, kDaemonSocket, sizeof(address.sun_path) - 1);
    if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) < 0) {
        const int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

VdAgent::VdAgent()
{
    if (!std::filesystem::exists(kAgentPort))
        return;

    m_clipboard = std::make_unique<WaylandGuestClipboard>();
    m_channel = std::make_unique<VdAgentChannel>(connectToDaemon);
    m_bridge = std::make_unique<VdAgentBridge>(*m_clipboard, [this](std::string bytes) {
        m_channel->write(std::move(bytes));
    });
    m_channel->onData = [this](const char *bytes, size_t size) {
        if (!m_bridge->receive(bytes, size)) {
            CF_WARNING(services::log()) << "The SPICE agent stream is broken; starting over";
            m_bridge->reset();
            m_bridge->start();
        }
    };
    m_channel->onClosed = [this] {
        m_bridge->reset();
    };
    m_channel->onReopened = [this] {
        m_bridge->start();
        sendDisplaySize();
    };
    m_display = std::make_unique<cutefish::display::DisplayClient>();
    m_displayChanged = m_display->stateChanged.connect([this] { sendDisplaySize(); });
    m_bridge->start();
    // The daemon may start later, or restart; connecting is quiet until it answers.
    if (m_channel->open() == VdAgentChannel::OpenResult::Opened)
        sendDisplaySize();
    else
        m_channel->retryLater();
}

VdAgent::~VdAgent() = default;

void VdAgent::sendDisplaySize()
{
    if (!m_channel->isOpen())
        return;
    for (const auto &display : m_display->state().physical) {
        for (const auto &mode : display.modes) {
            if (mode.current) {
                m_channel->write(vdagent::sessionDisplaySize(mode.width, mode.height));
                return;
            }
        }
    }
}
