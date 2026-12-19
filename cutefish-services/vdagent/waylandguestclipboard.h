// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>

#include "guestclipboard.h"

// The guest clipboard through ext-data-control, on a Wayland connection of its own.
class WaylandGuestClipboard : public GuestClipboard
{
public:
    WaylandGuestClipboard();
    ~WaylandGuestClipboard() override;

    void read(const std::string &mime, Done done) override;
    void offer(std::vector<std::string> mimes, Fetch fetch) override;
    void withdraw() override;

private:
    class Private;
    std::unique_ptr<Private> d;
};
