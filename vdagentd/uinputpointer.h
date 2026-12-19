// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <vector>

#include "pointer.h"

// An absolute pointer made through /dev/uinput.
class UinputPointer
{
public:
    UinputPointer() = default;
    ~UinputPointer();

    UinputPointer(const UinputPointer &) = delete;
    UinputPointer &operator=(const UinputPointer &) = delete;

    // The device for a display of this size; replaces any earlier one.
    bool create(int width, int height);
    void destroy();
    bool isCreated() const { return m_fd >= 0; }
    void write(const std::vector<InputEvent> &events);

private:
    int m_fd = -1;
};
