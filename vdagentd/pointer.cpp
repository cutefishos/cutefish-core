// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "pointer.h"

#include <algorithm>
#include <cstring>
#include <linux/input-event-codes.h>

// x, y, buttons, display
static constexpr size_t kMouseStateSize = 13;
// One wheel notch in the units of high-resolution wheels.
static constexpr int32_t kWheelNotch = 120;

std::optional<PointerState> parseMouseState(std::string_view data)
{
    if (data.size() < kMouseStateSize)
        return std::nullopt;
    PointerState state;
    std::memcpy(&state.x, data.data(), 4);
    std::memcpy(&state.y, data.data() + 4, 4);
    std::memcpy(&state.buttons, data.data() + 8, 4);
    state.display = uint8_t(data[12]);
    return state;
}

void PointerTranslator::setSize(int width, int height)
{
    m_width = width;
    m_height = height;
    // A replacement device has no pressed buttons. Wheel pulses still belong to the host.
    m_buttons &= kWheelUp | kWheelDown;
}

std::vector<InputEvent> PointerTranslator::translate(const PointerState &state)
{
    std::vector<InputEvent> events;
    if (state.display != 0 || m_width <= 0 || m_height <= 0)
        return events;

    const int32_t x = int32_t(std::min<uint32_t>(state.x, uint32_t(m_width - 1)));
    const int32_t y = int32_t(std::min<uint32_t>(state.y, uint32_t(m_height - 1)));
    events.push_back({EV_ABS, ABS_X, x});
    events.push_back({EV_ABS, ABS_Y, y});

    static constexpr struct {
        uint32_t mask;
        uint16_t code;
    } kButtons[] = {
        {kButtonLeft, BTN_LEFT},
        {kButtonMiddle, BTN_MIDDLE},
        {kButtonRight, BTN_RIGHT},
        {kButtonSide, BTN_SIDE},
        {kButtonExtra, BTN_EXTRA},
    };
    for (const auto &button : kButtons) {
        const bool was = m_buttons & button.mask;
        const bool now = state.buttons & button.mask;
        if (was != now)
            events.push_back({EV_KEY, button.code, now ? 1 : 0});
    }

    const auto rising = [&](uint32_t mask) {
        return (state.buttons & mask) && !(m_buttons & mask);
    };
    if (rising(kWheelUp)) {
        events.push_back({EV_REL, REL_WHEEL, 1});
        events.push_back({EV_REL, REL_WHEEL_HI_RES, kWheelNotch});
    }
    if (rising(kWheelDown)) {
        events.push_back({EV_REL, REL_WHEEL, -1});
        events.push_back({EV_REL, REL_WHEEL_HI_RES, -kWheelNotch});
    }
    events.push_back({EV_SYN, SYN_REPORT, 0});

    m_buttons = state.buttons;
    return events;
}
