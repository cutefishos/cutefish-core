// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "selectionfilter.h"

#include <algorithm>

static bool offers(const std::vector<std::string> &formats, const char *format)
{
    return std::find(formats.begin(), formats.end(), format) != formats.end();
}

std::optional<std::vector<std::string>> reportedFormats(const std::vector<std::string> &formats)
{
    if (offers(formats, kVdAgentMarker))
        return std::nullopt;
    if (offers(formats, kPasswordHint))
        return std::vector<std::string> {};
    return formats;
}
