// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <optional>
#include <string>
#include <vector>

// Our own source carries this, so the selection it sets is never announced back to the host.
constexpr char kVdAgentMarker[] = "application/x-cutefish-vdagent";
// The clipboard service leaves a selection that offers this alone.
constexpr char kServicesMarker[] = "application/x-cutefish-clipboard";
constexpr char kPasswordHint[] = "x-kde-passwordManagerHint";

// The MIME types to report for a guest selection. Nothing when our own source
// set it; none at all when a password manager did, so a secret never reaches the host.
std::optional<std::vector<std::string>> reportedFormats(const std::vector<std::string> &formats);
