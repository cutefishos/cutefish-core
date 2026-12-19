// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <optional>
#include <string>
#include <string_view>

struct DisplaySize
{
    int width = 0;
    int height = 0;

    bool operator==(const DisplaySize &) const = default;
};

// "1280x800", or "1280x800i" and the like; nothing for anything else.
std::optional<DisplaySize> parseMode(std::string_view line);

// The preferred mode, the first listed, of the first connected output, read
// from sysfs. The DRM devices are never opened: opening one with no master
// makes the opener the master.
std::optional<DisplaySize> readDisplaySize(const std::string &root = "/sys/class/drm");
