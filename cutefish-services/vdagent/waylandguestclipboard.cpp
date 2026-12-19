// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "waylandguestclipboard.h"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <sys/epoll.h>
#include <unistd.h>
#include <wayland-client.h>

#include "base/event_loop.h"

#include "../clipboard/pipetransfer.h"
#include "selectionfilter.h"

#include "ext-data-control-v1-client-protocol.h"

using namespace cutefish::base;

static constexpr size_t kMaxPayload = 32 * 1024 * 1024;
static constexpr size_t kMaxFormats = 128;
static constexpr auto kTransferTimeout = std::chrono::seconds(15);

class WaylandGuestClipboard::Private
{
public:
    explicit Private(WaylandGuestClipboard *owner)
        : q(owner)
        , loop(*EventLoop::current())
    {
        loop.post([this, alive = std::weak_ptr<bool>(alive)] {
            if (alive.lock())
                start();
        });
    }

    ~Private()
    {
        *alive = false;
        reset();
    }

    struct Offer
    {
        ext_data_control_offer_v1 *proxy = nullptr;
        std::vector<std::string> formats;
        bool tooMany = false;

        ~Offer()
        {
            if (proxy)
                ext_data_control_offer_v1_destroy(proxy);
        }
    };

    struct Source
    {
        ext_data_control_source_v1 *proxy = nullptr;
        Private *owner = nullptr;
        Fetch fetch;
        std::vector<std::unique_ptr<PipeTransfer>> writes;
        std::shared_ptr<bool> alive = std::make_shared<bool>(true);

        ~Source()
        {
            *alive = false;
            if (proxy)
                ext_data_control_source_v1_destroy(proxy);
        }
    };

    struct Read
    {
        std::unique_ptr<PipeTransfer> transfer;
        Done done;
    };

    // Every dropped read still answers, so the host gets a reply for each request.
    void cancelReads()
    {
        auto cancelled = std::move(reads);
        reads.clear();
        for (auto &[id, read] : cancelled)
            read.done(false, std::string());
    }

    void reset()
    {
        cancelReads();
        selection.reset();
        pending.clear();
        source.reset();
        if (device) {
            ext_data_control_device_v1_destroy(device);
            device = nullptr;
        }
        if (manager) {
            ext_data_control_manager_v1_destroy(manager);
            manager = nullptr;
        }
        if (seat) {
            wl_seat_destroy(seat);
            seat = nullptr;
        }
        if (sync) {
            wl_callback_destroy(sync);
            sync = nullptr;
        }
        if (registry) {
            wl_registry_destroy(registry);
            registry = nullptr;
        }
        if (watch)
            loop.unwatch(watch);
        watch = 0;
        if (display) {
            wl_display_flush(display);
            wl_display_disconnect(display);
            display = nullptr;
        }
    }

    // Protocol callbacks must finish before their listener data is freed.
    void failLater()
    {
        loop.post([this, alive = std::weak_ptr<bool>(alive)] {
            if (alive.lock())
                reset();
        });
    }

    void flush()
    {
        if (!display)
            return;
        if (wl_display_flush(display) < 0) {
            if (errno == EAGAIN)
                loop.setWatchEvents(watch, EPOLLIN | EPOLLOUT);
            else
                failLater();
        } else {
            loop.setWatchEvents(watch, EPOLLIN);
        }
    }

    void start()
    {
        display = wl_display_connect(nullptr);
        if (!display)
            return;
        watch = loop.watch(wl_display_get_fd(display), EPOLLIN, [this](uint32_t events) {
            if (events & EPOLLOUT) {
                flush();
                if (!(events & (EPOLLIN | EPOLLHUP | EPOLLERR)))
                    return;
            }
            if (wl_display_dispatch(display) < 0)
                reset();
            else
                flush();
        });
        registry = wl_display_get_registry(display);
        static const wl_registry_listener registryListener = {
                [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
                    auto *self = static_cast<Private *>(data);
                    if (std::strcmp(interface, "wl_seat") == 0 && !self->seat) {
                        self->seat = static_cast<wl_seat *>(
                                wl_registry_bind(registry, name, &wl_seat_interface, 1));
                    }
                    if (std::strcmp(interface, ext_data_control_manager_v1_interface.name) == 0) {
                        self->managerName = name;
                        self->managerVersion = std::min(version, 1u);
                    }
                },
                [](void *data, wl_registry *, uint32_t name) {
                    auto *self = static_cast<Private *>(data);
                    if (name == self->managerName && self->manager)
                        self->failLater();
                }};
        wl_registry_add_listener(registry, &registryListener, this);
        sync = wl_display_sync(display);
        static const wl_callback_listener ready = {[](void *data, wl_callback *callback, uint32_t) {
            auto *self = static_cast<Private *>(data);
            wl_callback_destroy(callback);
            self->sync = nullptr;
            self->bind();
        }};
        wl_callback_add_listener(sync, &ready, this);
        flush();
    }

    void bind()
    {
        if (!seat || !managerName)
            return;
        manager = static_cast<ext_data_control_manager_v1 *>(wl_registry_bind(
                registry, managerName, &ext_data_control_manager_v1_interface, managerVersion));
        device = ext_data_control_manager_v1_get_data_device(manager, seat);
        static const ext_data_control_device_v1_listener listener = {
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *proxy) {
                    static_cast<Private *>(data)->addOffer(proxy);
                },
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *proxy) {
                    static_cast<Private *>(data)->select(proxy);
                },
                [](void *data, ext_data_control_device_v1 *) {
                    static_cast<Private *>(data)->failLater();
                },
                [](void *data, ext_data_control_device_v1 *, ext_data_control_offer_v1 *proxy) {
                    static_cast<Private *>(data)->pending.erase(proxy);
                }};
        ext_data_control_device_v1_add_listener(device, &listener, this);
        flush();
    }

    void addOffer(ext_data_control_offer_v1 *proxy)
    {
        auto offer = std::make_shared<Offer>();
        offer->proxy = proxy;
        static const ext_data_control_offer_v1_listener offerListener = {
                [](void *data, ext_data_control_offer_v1 *, const char *mime) {
                    auto *offer = static_cast<Offer *>(data);
                    const std::string format = mime;
                    if (std::find(offer->formats.begin(), offer->formats.end(), format) != offer->formats.end())
                        return;
                    if (offer->formats.size() >= kMaxFormats || format.size() > 1024) {
                        offer->tooMany = true;
                        return;
                    }
                    offer->formats.push_back(format);
                }};
        ext_data_control_offer_v1_add_listener(proxy, &offerListener, offer.get());
        pending[proxy] = std::move(offer);
    }

    void select(ext_data_control_offer_v1 *proxy)
    {
        cancelReads();
        selection.reset();
        if (const auto it = pending.find(proxy); it != pending.end()) {
            selection = std::move(it->second);
            pending.erase(it);
        }
        std::vector<std::string> formats;
        if (selection && !selection->tooMany)
            formats = selection->formats;
        const auto reported = reportedFormats(formats);
        if (!reported)
            return;
        q->selectionChanged.emit(*reported);
    }

    void read(const std::string &mime, Done done)
    {
        if (!selection || std::find(selection->formats.begin(), selection->formats.end(), mime)
                    == selection->formats.end()) {
            done(false, std::string());
            return;
        }
        int fds[2];
        if (pipe2(fds, O_CLOEXEC | O_NONBLOCK) < 0) {
            done(false, std::string());
            return;
        }
        ext_data_control_offer_v1_receive(selection->proxy, mime.c_str(), fds[1]);
        close(fds[1]);
        const uint64_t id = ++nextRead;
        Read &read = reads[id];
        read.done = std::move(done);
        read.transfer = std::make_unique<PipeTransfer>(
                fds[0], false, std::string(), kMaxPayload,
                [this, id](bool complete, std::string bytes) {
                    const auto it = reads.find(id);
                    if (it == reads.end())
                        return;
                    auto finished = std::move(it->second);
                    reads.erase(it);
                    // The transfer is still running its own callback; it goes on the next turn.
                    loop.post([transfer = std::shared_ptr<PipeTransfer>(std::move(finished.transfer))] {});
                    finished.done(complete, std::move(bytes));
                },
                kTransferTimeout);
        flush();
    }

    void offer(std::vector<std::string> mimes, Fetch fetch)
    {
        if (!device)
            return;
        auto next = std::make_unique<Source>();
        next->fetch = std::move(fetch);
        next->proxy = ext_data_control_manager_v1_create_data_source(manager);
        static const ext_data_control_source_v1_listener sourceListener = {
                [](void *data, ext_data_control_source_v1 *, const char *mime, int fd) {
                    static_cast<Source *>(data)->owner->send(static_cast<Source *>(data), mime, fd);
                },
                [](void *data, ext_data_control_source_v1 *) {
                    auto *source = static_cast<Source *>(data);
                    source->owner->cancelled(source);
                }};
        next->owner = this;
        ext_data_control_source_v1_add_listener(next->proxy, &sourceListener, next.get());
        for (const auto &mime : mimes)
            ext_data_control_source_v1_offer(next->proxy, mime.c_str());
        ext_data_control_source_v1_offer(next->proxy, kVdAgentMarker);
        ext_data_control_source_v1_offer(next->proxy, kServicesMarker);
        ext_data_control_device_v1_set_selection(device, next->proxy);
        source = std::move(next);
        flush();
    }

    void send(Source *from, const char *mime, int fd)
    {
        if (from != source.get()) {
            close(fd);
            return;
        }
        std::erase_if(from->writes, [](const auto &write) { return write->isFinished(); });
        if (std::strcmp(mime, kServicesMarker) == 0) {
            from->writes.push_back(std::make_unique<PipeTransfer>(fd, true, "1", kMaxPayload, nullptr));
            return;
        }
        if (from->writes.size() >= 16) {
            close(fd);
            return;
        }
        from->fetch(mime, [this, fd, alive = std::weak_ptr<bool>(from->alive), from](bool ok, std::string data) {
            if (!ok || !alive.lock() || from != source.get()) {
                close(fd);
                return;
            }
            from->writes.push_back(std::make_unique<PipeTransfer>(fd, true, std::move(data), kMaxPayload,
                                                                  nullptr, kTransferTimeout));
        });
    }

    void cancelled(Source *from)
    {
        if (from != source.get())
            return;
        loop.post([this, from, alive = std::weak_ptr<bool>(alive)] {
            if (alive.lock() && from == source.get())
                source.reset();
        });
    }

    void withdraw()
    {
        if (!source || !device)
            return;
        ext_data_control_device_v1_set_selection(device, nullptr);
        source.reset();
        flush();
    }

    WaylandGuestClipboard *q;
    EventLoop &loop;
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_callback *sync = nullptr;
    wl_seat *seat = nullptr;
    ext_data_control_manager_v1 *manager = nullptr;
    ext_data_control_device_v1 *device = nullptr;
    uint32_t managerName = 0;
    uint32_t managerVersion = 0;
    int watch = 0;
    std::map<ext_data_control_offer_v1 *, std::shared_ptr<Offer>> pending;
    std::shared_ptr<Offer> selection;
    std::unique_ptr<Source> source;
    std::map<uint64_t, Read> reads;
    uint64_t nextRead = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};

WaylandGuestClipboard::WaylandGuestClipboard()
    : d(std::make_unique<Private>(this))
{
}

WaylandGuestClipboard::~WaylandGuestClipboard() = default;

void WaylandGuestClipboard::read(const std::string &mime, Done done)
{
    d->read(mime, std::move(done));
}

void WaylandGuestClipboard::offer(std::vector<std::string> mimes, Fetch fetch)
{
    d->offer(std::move(mimes), std::move(fetch));
}

void WaylandGuestClipboard::withdraw()
{
    d->withdraw();
}
