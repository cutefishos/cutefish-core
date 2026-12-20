// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "clipboard/waylandclipboard.h"
#include "vdagent/waylandguestclipboard.h"

#include "base/event_loop.h"
#include "base/file.h"
#include "ext-data-control-v1-server-protocol.h"

#include <gtest/gtest.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <thread>
#include <utility>
#include <unistd.h>
#include <wayland-client-core.h>
#include <wayland-server.h>

using namespace std::chrono_literals;

static int clientFd = -1;

extern "C" wl_display *__wrap_wl_display_connect(const char *)
{
    return wl_display_connect_to_fd(std::exchange(clientFd, -1));
}

namespace {

class ClipboardTest : public testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_NE(server, nullptr);
        int sockets[2];
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets), 0);
        ASSERT_NE(wl_client_create(server, sockets[0]), nullptr);
        clientFd = sockets[1];
        wl_global_create(server, &wl_seat_interface, 1, nullptr,
                         [](wl_client *client, void *, uint32_t, uint32_t id) {
                             wl_resource_create(client, &wl_seat_interface, 1, id);
                         });
        wl_global_create(server, &ext_data_control_manager_v1_interface, 1, this,
                         [](wl_client *client, void *data, uint32_t, uint32_t id) {
                             static const struct ext_data_control_manager_v1_interface manager = {
                                     nullptr, getDevice, nullptr};
                             auto *resource = wl_resource_create(client, &ext_data_control_manager_v1_interface, 1, id);
                             wl_resource_set_implementation(resource, &manager, data, nullptr);
                         });

        auto *events = wl_display_get_event_loop(server);
        watch = loop.watch(wl_event_loop_get_fd(events), EPOLLIN, [this, events](uint32_t) {
            wl_event_loop_dispatch(events, 0);
            wl_display_flush_clients(server);
        });
        loop.startTimer(3s, false, [this] { loop.quit(1); });
    }

    void TearDown() override
    {
        if (clientFd >= 0)
            close(std::exchange(clientFd, -1));
        if (watch)
            loop.unwatch(watch);
        if (server) {
            wl_display_destroy_clients(server);
            wl_display_destroy(server);
        }
    }

    static void getDevice(wl_client *client, wl_resource *manager, uint32_t id, wl_resource *)
    {
        static const struct ext_data_control_offer_v1_interface implementation = {receive, nullptr};
        auto *device = wl_resource_create(client, &ext_data_control_device_v1_interface, 1, id);
        auto *offer = wl_resource_create(client, &ext_data_control_offer_v1_interface, 1, 0);
        wl_resource_set_implementation(offer, &implementation, wl_resource_get_user_data(manager), nullptr);
        ext_data_control_device_v1_send_data_offer(device, offer);
        ext_data_control_offer_v1_send_offer(offer, "text/plain");
        ext_data_control_device_v1_send_selection(device, offer);
    }

    static void receive(wl_client *, wl_resource *offer, const char *, int fd)
    {
        auto *test = static_cast<ClipboardTest *>(wl_resource_get_user_data(offer));
        EXPECT_EQ(fcntl(fd, F_GETFL) & O_NONBLOCK, 0);
        test->writer = std::jthread([test, fd] {
            const auto &text = test->text;
            const ssize_t written = cutefish::base::file::writeWithoutSigpipe(fd, text.data(), text.size());
            EXPECT_EQ(written, ssize_t(text.size()));
            close(fd);
        });
    }

    cutefish::base::EventLoop loop;
    wl_display *server = wl_display_create();
    int watch = 0;
    const std::string text = std::string(2 * 1024 * 1024, 'a') + "end";
    std::jthread writer;
};

TEST_F(ClipboardTest, KeepsTextLargerThanThePipe)
{
    WaylandClipboard clipboard;
    auto changed = clipboard.dataChanged.connect([&] { loop.quit(); });
    ASSERT_EQ(loop.run(), 0);
    ASSERT_NE(clipboard.data(), nullptr);
    ASSERT_EQ(clipboard.data()->size(), 1u);
    EXPECT_TRUE(clipboard.data()->front().second == text);
}

TEST_F(ClipboardTest, GuestReadsTextLargerThanThePipe)
{
    WaylandGuestClipboard clipboard;
    auto changed = clipboard.selectionChanged.connect([&](const auto &) {
        clipboard.read("text/plain", [&](bool ok, std::string data) {
            EXPECT_TRUE(ok);
            EXPECT_TRUE(data == text);
            loop.quit();
        });
    });
    EXPECT_EQ(loop.run(), 0);
}

} // namespace
