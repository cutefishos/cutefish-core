// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "base/signal.h"

// The guest's clipboard as the SPICE bridge sees it.
class GuestClipboard
{
public:
    using Done = std::function<void(bool ok, std::string data)>;
    // Produces the bytes of one MIME type for a paste, when the host has them.
    using Fetch = std::function<void(const std::string &mime, Done done)>;

    virtual ~GuestClipboard() = default;

    // Reads the guest's current selection in one MIME type. Reads may overlap;
    // done is called exactly once, with false when the read is dropped or the
    // selection changes before it ends.
    virtual void read(const std::string &mime, Done done) = 0;
    // Takes the selection with a source offering these MIME types; every paste calls fetch.
    virtual void offer(std::vector<std::string> mimes, Fetch fetch) = 0;
    // Drops the selection set by offer(), unless another client has taken it since.
    virtual void withdraw() = 0;

    // The offered MIME types of a selection some guest client set, empty when
    // cleared. Selections set through offer() are never reported.
    cutefish::base::Signal<std::vector<std::string>> selectionChanged;
};
