// SPDX-FileCopyrightText: 2026 Jordi Gomez <gnugomez@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <regex>
#include <string>

#include "base/file.h"
#include "gtkwindowcontrols.h"

namespace fs = std::filesystem;

class GtkWindowControlsTest : public testing::Test
{
protected:
    void SetUp() override
    {
        char directory[] = "/tmp/gtk-window-controls-test-XXXXXX";
        ASSERT_TRUE(mkdtemp(directory));
        m_directory = directory;
    }

    void TearDown() override
    {
        fs::remove_all(m_directory);
    }

    std::string m_directory;
};

TEST_F(GtkWindowControlsTest, EveryImageTheStylesheetNamesIsWritten)
{
    ASSERT_TRUE(writeGtkWindowControls(m_directory, false, false));

    for (const int gtk : {3, 4}) {
        const auto css = cutefish::base::file::read(m_directory + "/" + gtkWindowControlsCssName(gtk));
        ASSERT_TRUE(css) << gtk;
        const std::regex url(R"re(url\("([^"]+)"\))re");
        int images = 0;
        for (auto it = std::sregex_iterator(css->begin(), css->end(), url); it != std::sregex_iterator(); ++it) {
            EXPECT_TRUE(fs::exists(m_directory + "/" + (*it)[1].str())) << (*it)[1].str();
            ++images;
        }
        // Four artworks in six states, each at two scales.
        EXPECT_EQ(48, images) << gtk;
    }
}

TEST_F(GtkWindowControlsTest, UnchangedFilesAreNotRewritten)
{
    ASSERT_TRUE(writeGtkWindowControls(m_directory, false, false));
    const std::string image = m_directory + "/close-normal.png";
    const std::string css = m_directory + "/gtk-3.0.css";
    const auto imageTime = fs::last_write_time(image) - std::chrono::hours(1);
    const auto cssTime = fs::last_write_time(css) - std::chrono::hours(1);
    fs::last_write_time(image, imageTime);
    fs::last_write_time(css, cssTime);

    ASSERT_TRUE(writeGtkWindowControls(m_directory, false, false));
    EXPECT_EQ(imageTime, fs::last_write_time(image));
    EXPECT_EQ(cssTime, fs::last_write_time(css));

    ASSERT_TRUE(writeGtkWindowControls(m_directory, true, false));
    EXPECT_NE(imageTime, fs::last_write_time(image));
    EXPECT_EQ(cssTime, fs::last_write_time(css));
}

TEST_F(GtkWindowControlsTest, ColoredControlsLightUpWithTheRow)
{
    EXPECT_EQ(std::string::npos, gtkWindowControlsCss(4, false).find("windowcontrols:hover"));
    EXPECT_NE(std::string::npos, gtkWindowControlsCss(4, true).find("windowcontrols:hover > button.close"));
    EXPECT_EQ(std::string::npos, gtkWindowControlsCss(3, true).find("windowcontrols"));
}
