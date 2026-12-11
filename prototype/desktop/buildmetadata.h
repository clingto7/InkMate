#pragma once

#include <string>

struct BuildMetadata {
    std::string version;
    std::string commit;
    std::string channel;

    std::string displayText() const;
    static BuildMetadata current();
};
