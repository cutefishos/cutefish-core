// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

#include "base/file.h"

#include "displaysize.h"

static void connector(const std::filesystem::path &root, const std::string &name, const std::string &status,
                      const std::string &modes)
{
    std::filesystem::create_directories(root / name);
    std::ofstream(root / name / "status") << status << "\n";
    std::ofstream(root / name / "modes") << modes;
}

TEST(DisplaySize, ParsesModes)
{
    EXPECT_EQ(parseMode("1280x800"), (DisplaySize {1280, 800}));
    EXPECT_EQ(parseMode("1920x1080i"), (DisplaySize {1920, 1080}));
    EXPECT_FALSE(parseMode("").has_value());
    EXPECT_FALSE(parseMode("0x0").has_value());
    EXPECT_FALSE(parseMode("wide").has_value());
}

TEST(DisplaySize, TakesThePreferredModeOfTheFirstConnectedOutput)
{
    cutefish::base::file::TemporaryDirectory directory("/tmp", "drm-test");
    const std::filesystem::path root = directory.path();
    std::filesystem::create_directories(root / "card0");
    std::filesystem::create_directories(root / "renderD128");
    connector(root, "card0-HDMI-A-1", "disconnected", "");
    connector(root, "card0-Virtual-1", "connected", "1280x800\n1024x768\n");
    connector(root, "card0-Virtual-2", "connected", "640x480\n");
    EXPECT_EQ(readDisplaySize(root.string()), (DisplaySize {1280, 800}));
}

TEST(DisplaySize, NothingWithoutAConnectedOutputOrDirectory)
{
    cutefish::base::file::TemporaryDirectory directory("/tmp", "drm-test");
    const std::filesystem::path root = directory.path();
    connector(root, "card0-Virtual-1", "disconnected", "1280x800\n");
    EXPECT_FALSE(readDisplaySize(root.string()).has_value());
    EXPECT_FALSE(readDisplaySize((root / "missing").string()).has_value());
}
