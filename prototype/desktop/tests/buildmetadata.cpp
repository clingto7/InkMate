#include "buildmetadata.h"

#include <iostream>

int main() {
    const BuildMetadata metadata{"0.1.0-dev", "0123456789ab", "development"};
    const std::string expected = "InkMate 0.1.0-dev | development | commit 0123456789ab";
    if (metadata.displayText() != expected) {
        std::cerr << "Expected: " << expected << "\nActual:   " << metadata.displayText() << '\n';
        return 1;
    }

    const BuildMetadata current = BuildMetadata::current();
    if (current.version.empty() || current.commit.empty() || current.channel.empty()) {
        std::cerr << "Configured build metadata must not be empty\n";
        return 1;
    }
    if (current.displayText().find("commit " + current.commit) == std::string::npos) {
        std::cerr << "Configured commit must be visible in the build metadata\n";
        return 1;
    }
    return 0;
}
