// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <map>
#include <string>
#include <vector>
namespace cutefish::heic {
class Metadata {
public:
    void addXmp(const std::string &packet);
    std::vector<std::string> records(int images) const;
private:
    std::map<std::string,std::string> payloads;
};
}
