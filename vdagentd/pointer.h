// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// One event of an input device, as written to uinput.
struct InputEvent
{
    uint16_t type = 0;
    uint16_t code = 0;
    int32_t value = 0;

    bool operator==(const InputEvent &) const = default;
};

// The agent protocol's VDAgentMouseState.
struct PointerState
{
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t buttons = 0;
    uint8_t display = 0;
};

// Agent protocol button bits; the wheel's two are set for one state only.
constexpr uint32_t kButtonLeft = 1 << 1;
constexpr uint32_t kButtonMiddle = 1 << 2;
constexpr uint32_t kButtonRight = 1 << 3;
constexpr uint32_t kWheelUp = 1 << 4;
constexpr uint32_t kWheelDown = 1 << 5;
constexpr uint32_t kButtonSide = 1 << 6;
constexpr uint32_t kButtonExtra = 1 << 7;

std::optional<PointerState> parseMouseState(std::string_view data);

// Turns the host's pointer states into the events of an absolute pointer
// with the guest display's size.
class PointerTranslator
{
public:
    void setSize(int width, int height);
    int width() const { return m_width; }
    int height() const { return m_height; }

    // Empty for another display or before the size is known. The events end with a SYN_REPORT.
    std::vector<InputEvent> translate(const PointerState &state);

private:
    int m_width = 0;
    int m_height = 0;
    uint32_t m_buttons = 0;
};
