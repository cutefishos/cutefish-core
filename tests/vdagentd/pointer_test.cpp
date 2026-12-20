// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include <algorithm>
#include <cstring>
#include <gtest/gtest.h>
#include <linux/input-event-codes.h>

#include "pointer.h"

static std::string packed(uint32_t x, uint32_t y, uint32_t buttons, uint8_t display)
{
    std::string data(13, '\0');
    std::memcpy(data.data(), &x, 4);
    std::memcpy(data.data() + 4, &y, 4);
    std::memcpy(data.data() + 8, &buttons, 4);
    data[12] = char(display);
    return data;
}

TEST(Pointer, ParsesTheWireState)
{
    const auto state = parseMouseState(packed(10, 20, kButtonLeft, 0));
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state->x, 10u);
    EXPECT_EQ(state->y, 20u);
    EXPECT_EQ(state->buttons, kButtonLeft);
    EXPECT_FALSE(parseMouseState(std::string(12, '\0')).has_value());
}

TEST(Pointer, MovesAreAbsoluteAndEndWithASyncReport)
{
    PointerTranslator pointer;
    pointer.setSize(1280, 800);
    const auto events = pointer.translate({100, 200, 0, 0});
    const std::vector<InputEvent> expected = {{EV_ABS, ABS_X, 100}, {EV_ABS, ABS_Y, 200}, {EV_SYN, SYN_REPORT, 0}};
    EXPECT_EQ(events, expected);
}

TEST(Pointer, CoordinatesAreClampedToTheDisplay)
{
    PointerTranslator pointer;
    pointer.setSize(1280, 800);
    const auto events = pointer.translate({5000, 4000000000u, 0, 0});
    ASSERT_GE(events.size(), 2u);
    EXPECT_EQ(events[0].value, 1279);
    EXPECT_EQ(events[1].value, 799);
}

TEST(Pointer, ButtonsReportTransitionsOnly)
{
    PointerTranslator pointer;
    pointer.setSize(100, 100);
    auto events = pointer.translate({1, 1, kButtonLeft, 0});
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_LEFT, 1}), events.end());

    events = pointer.translate({2, 2, kButtonLeft | kButtonRight, 0});
    EXPECT_EQ(std::count_if(events.begin(), events.end(), [](const InputEvent &e) { return e.type == EV_KEY; }), 1);
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_RIGHT, 1}), events.end());

    events = pointer.translate({2, 2, kButtonMiddle | kButtonSide | kButtonExtra, 0});
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_LEFT, 0}), events.end());
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_RIGHT, 0}), events.end());
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_MIDDLE, 1}), events.end());
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_SIDE, 1}), events.end());
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_EXTRA, 1}), events.end());
}

TEST(Pointer, AReplacementDeviceReceivesHeldButtonsWithoutRepeatingAWheelPulse)
{
    PointerTranslator pointer;
    pointer.setSize(1280, 800);
    pointer.translate({10, 20, kButtonLeft | kWheelUp, 0});
    pointer.setSize(3000, 1920);
    const auto events = pointer.translate({1400, 900, kButtonLeft | kWheelUp, 0});
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_KEY, BTN_LEFT, 1}), events.end());
    EXPECT_TRUE(std::none_of(events.begin(), events.end(), [](const InputEvent &e) { return e.type == EV_REL; }));
}

TEST(Pointer, WheelFiresOncePerPulse)
{
    PointerTranslator pointer;
    pointer.setSize(100, 100);
    auto events = pointer.translate({1, 1, kWheelUp, 0});
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_REL, REL_WHEEL, 1}), events.end());
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_REL, REL_WHEEL_HI_RES, 120}), events.end());

    events = pointer.translate({1, 1, 0, 0});
    EXPECT_TRUE(std::none_of(events.begin(), events.end(), [](const InputEvent &e) { return e.type == EV_REL; }));

    events = pointer.translate({1, 1, kWheelDown, 0});
    EXPECT_NE(std::find(events.begin(), events.end(), InputEvent {EV_REL, REL_WHEEL, -1}), events.end());
    // The wheel pulses are not buttons.
    EXPECT_TRUE(std::none_of(events.begin(), events.end(), [](const InputEvent &e) { return e.type == EV_KEY; }));
}

TEST(Pointer, OtherDisplaysAndUnknownSizesAreIgnored)
{
    PointerTranslator pointer;
    EXPECT_TRUE(pointer.translate({1, 1, 0, 0}).empty());
    pointer.setSize(100, 100);
    EXPECT_TRUE(pointer.translate({1, 1, 0, 1}).empty());
}
