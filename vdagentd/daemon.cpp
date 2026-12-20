// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "daemon.h"

#include <chrono>
#include <fcntl.h>
#include <libudev.h>
#include <sys/epoll.h>
#include <unistd.h>

#include "base/event_loop.h"
#include "base/logging.h"
#include "displaysize.h"


static constexpr char kAgentPort[] = "/dev/virtio-ports/com.redhat.spice.0";
static constexpr char kSocketPath[] = "/run/cutefish/vdagent.socket";
// The largest clipboard payload relayed.
static constexpr size_t kMaxMessage = 33 * 1024 * 1024;

static const cutefish::base::LogCategory &log()
{
    static const cutefish::base::LogCategory category("cutefish.vdagentd");
    return category;
}

VdAgentDaemon::VdAgentDaemon()
    : m_reader(kMaxMessage)
{
}

VdAgentDaemon::~VdAgentDaemon()
{
    if (m_server)
        m_server->onDisconnected = nullptr;
    if (m_drmWatch)
        cutefish::base::EventLoop::current()->unwatch(m_drmWatch);
    if (m_drmMonitor)
        udev_monitor_unref(m_drmMonitor);
    if (m_udev)
        udev_unref(m_udev);
}

int VdAgentDaemon::start()
{
    m_port = std::make_unique<VdAgentChannel>([] {
        return open(kAgentPort, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    });
    if (m_port->open() != VdAgentChannel::OpenResult::Opened) {
        CF_WARNING(log()) << "Cannot open the SPICE agent port";
        return 1;
    }

    m_server = std::make_unique<AgentServer>(kSocketPath, belongsToActiveSession);
    if (!m_server->listen()) {
        CF_WARNING(log()) << "Cannot listen on" << kSocketPath;
        return 1;
    }

    VdAgentRelay::Output output;
    output.toHost = [this](std::string bytes) {
        m_port->write(std::move(bytes));
    };
    output.toAgent = [this](std::string bytes) {
        m_server->send(std::move(bytes));
    };
    output.input = [this](const std::vector<InputEvent> &events) {
        m_pointer.write(events);
    };
    m_displayTimer.setSingleShot(true);
    m_displayTimer.onTimeout = [this] {
        m_relay->refreshDisplay(readDisplaySize());
    };
    output.displayChanged = [this] {
        // Bound device recreation even if a session floods the socket with mode changes.
        if (!m_displayTimer.isActive())
            m_displayTimer.start(std::chrono::milliseconds(100));
    };
    output.createPointer = [this](int width, int height) {
        if (!m_pointer.create(width, height)) {
            // Holding the port without a pointer would leave the host's pointer dead.
            CF_WARNING(log()) << "Cannot create the uinput pointer; giving the port up";
            cutefish::base::EventLoop::current()->quit(kPointerFailure);
            return false;
        }
        CF_INFO(log()) << "Display size" << width << "x" << height;
        return true;
    };
    m_relay = std::make_unique<VdAgentRelay>(std::move(output));

    m_server->onMessage = [this](const vdagent::Message &message) {
        m_relay->agentMessage(message);
    };
    m_server->onConnected = [this] {
        CF_INFO(log()) << "Session agent connected";
        m_relay->agentConnected();
    };
    m_server->onDisconnected = [this] {
        CF_INFO(log()) << "Session agent disconnected";
        m_relay->agentDisconnected();
    };
    m_sessions.changed = [this] {
        m_server->recheck();
    };

    m_port->onData = [this](const char *bytes, size_t size) {
        receiveFromHost(bytes, size);
    };
    m_port->onClosed = [this] {
        m_reader.reset();
        m_relay->hostReset();
    };
    m_port->onReopened = [this] {
        m_relay->start();
    };

    m_udev = udev_new();
    if (m_udev) {
        m_drmMonitor = udev_monitor_new_from_netlink(m_udev, "udev");
        if (m_drmMonitor) {
            udev_monitor_filter_add_match_subsystem_devtype(m_drmMonitor, "drm", nullptr);
            udev_monitor_enable_receiving(m_drmMonitor);
            m_drmWatch = cutefish::base::EventLoop::current()->watch(
                    udev_monitor_get_fd(m_drmMonitor), EPOLLIN, [this](uint32_t) {
                        while (udev_device *device = udev_monitor_receive_device(m_drmMonitor))
                            udev_device_unref(device);
                        m_relay->refreshDisplay(readDisplaySize());
                    });
        }
    }
    m_relay->refreshDisplay(readDisplaySize());
    if (!m_pointer.isCreated()) {
        CF_WARNING(log()) << "No pointer device; giving the port up";
        return kPointerFailure;
    }
    m_relay->start();
    return 0;
}

void VdAgentDaemon::receiveFromHost(const char *bytes, size_t size)
{
    std::vector<vdagent::Message> messages;
    const bool ok = m_reader.feed(bytes, size, messages);
    for (const auto &message : messages)
        m_relay->hostMessage(message);
    if (!ok) {
        m_reader.reset();
        m_relay->hostReset();
        m_relay->start();
    }
}
