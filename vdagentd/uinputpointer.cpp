// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "uinputpointer.h"

#include <cstring>
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

static bool setBit(int fd, unsigned long request, int bit)
{
    return ioctl(fd, request, bit) >= 0;
}

static bool setAxis(int fd, int axis, int maximum)
{
    uinput_abs_setup setup {};
    setup.code = uint16_t(axis);
    setup.absinfo.minimum = 0;
    setup.absinfo.maximum = maximum;
    return ioctl(fd, UI_ABS_SETUP, &setup) >= 0;
}

UinputPointer::~UinputPointer()
{
    destroy();
}

bool UinputPointer::create(int width, int height)
{
    destroy();
    if (width <= 0 || height <= 0)
        return false;
    const int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;

    // A pointer needs BTN_MIDDLE with the other buttons to be classified as one.
    bool ok = setBit(fd, UI_SET_EVBIT, EV_KEY) && setBit(fd, UI_SET_EVBIT, EV_ABS)
            && setBit(fd, UI_SET_EVBIT, EV_REL) && setBit(fd, UI_SET_EVBIT, EV_SYN)
            && setBit(fd, UI_SET_KEYBIT, BTN_LEFT) && setBit(fd, UI_SET_KEYBIT, BTN_MIDDLE)
            && setBit(fd, UI_SET_KEYBIT, BTN_RIGHT) && setBit(fd, UI_SET_KEYBIT, BTN_SIDE)
            && setBit(fd, UI_SET_KEYBIT, BTN_EXTRA) && setBit(fd, UI_SET_RELBIT, REL_WHEEL)
            && setBit(fd, UI_SET_RELBIT, REL_WHEEL_HI_RES) && setBit(fd, UI_SET_ABSBIT, ABS_X)
            && setBit(fd, UI_SET_ABSBIT, ABS_Y) && setAxis(fd, ABS_X, width - 1)
            && setAxis(fd, ABS_Y, height - 1);
    if (ok) {
        uinput_setup setup {};
        setup.id.bustype = BUS_VIRTUAL;
        setup.id.vendor = 0x1d6b;
        setup.id.product = 0x0001;
        std::strncpy(setup.name, "Cutefish SPICE pointer", UINPUT_MAX_NAME_SIZE - 1);
        ok = ioctl(fd, UI_DEV_SETUP, &setup) >= 0 && ioctl(fd, UI_DEV_CREATE) >= 0;
    }
    if (!ok) {
        ::close(fd);
        return false;
    }
    m_fd = fd;
    return true;
}

void UinputPointer::destroy()
{
    if (m_fd < 0)
        return;
    ioctl(m_fd, UI_DEV_DESTROY);
    ::close(m_fd);
    m_fd = -1;
}

void UinputPointer::write(const std::vector<InputEvent> &events)
{
    if (m_fd < 0 || events.empty())
        return;
    std::vector<input_event> raw(events.size());
    for (size_t i = 0; i < events.size(); ++i) {
        raw[i] = {};
        raw[i].type = events[i].type;
        raw[i].code = events[i].code;
        raw[i].value = events[i].value;
    }
    // A full queue drops the state; the next one carries the position again.
    const ssize_t ignored = ::write(m_fd, raw.data(), raw.size() * sizeof(input_event));
    (void)ignored;
}
