// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "displaysize.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

std::optional<DisplaySize> parseMode(std::string_view line)
{
    const std::string text(line);
    int width = 0;
    int height = 0;
    if (std::sscanf(text.c_str(), "%dx%d", &width, &height) != 2 || width <= 0 || height <= 0)
        return std::nullopt;
    return DisplaySize {width, height};
}

static std::string firstLine(const std::filesystem::path &path)
{
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    return line;
}

std::optional<DisplaySize> readDisplaySize(const std::string &root)
{
    std::error_code error;
    std::vector<std::filesystem::path> connectors;
    for (const auto &entry : std::filesystem::directory_iterator(root, error)) {
        const std::string name = entry.path().filename().string();
        // card0-Virtual-1, not card0 or renderD128.
        if (name.rfind("card", 0) == 0 && name.find('-') != std::string::npos)
            connectors.push_back(entry.path());
    }
    std::sort(connectors.begin(), connectors.end());

    for (const auto &connector : connectors) {
        if (firstLine(connector / "status") != "connected")
            continue;
        if (const auto size = parseMode(firstLine(connector / "modes")))
            return size;
    }
    return std::nullopt;
}
