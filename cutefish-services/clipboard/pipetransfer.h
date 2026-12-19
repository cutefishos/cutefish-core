// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>

#include "base/timer.h"

// Reads a pipe to its end, or writes bytes into one, without blocking. It
// takes ownership of the descriptor and calls the completion once.
class PipeTransfer
{
public:
    using Completion = std::function<void(bool, std::string)>;

    PipeTransfer(int fd, bool writing, std::string bytes, size_t limit, Completion completion,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds(5000));
    ~PipeTransfer();

    PipeTransfer(const PipeTransfer &) = delete;
    PipeTransfer &operator=(const PipeTransfer &) = delete;

    bool isFinished() const { return m_fd < 0; }

private:
    void pump();
    void finish(bool success);

    cutefish::base::EventLoop &m_loop;
    int m_fd;
    int m_watch = 0;
    bool m_writing;
    bool m_valid = false;
    std::string m_bytes;
    size_t m_limit;
    size_t m_offset = 0;
    Completion m_completion;
    cutefish::base::Timer m_timeout;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};
