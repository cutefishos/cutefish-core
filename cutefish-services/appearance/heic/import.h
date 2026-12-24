// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <filesystem>
namespace cutefish::heic {
// Input and data directory must be absolute. Does not open any network connection.
// Throws std::exception on invalid input or I/O errors. Publish only a finished bundle.
std::filesystem::path importFile(const std::filesystem::path &input,
                                 const std::filesystem::path &dataHome);
}
