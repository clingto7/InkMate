#include "buildmetadata.h"

#include <sstream>

#ifndef INKMATE_BUILD_VERSION
#define INKMATE_BUILD_VERSION "unknown"
#endif

#ifndef INKMATE_BUILD_COMMIT
#define INKMATE_BUILD_COMMIT "unknown"
#endif

#ifndef INKMATE_BUILD_CHANNEL
#define INKMATE_BUILD_CHANNEL "development"
#endif

std::string BuildMetadata::displayText() const {
    std::ostringstream text;
    text << "InkMate " << version << " | " << channel << " | commit " << commit;
    return text.str();
}

BuildMetadata BuildMetadata::current() {
    return {INKMATE_BUILD_VERSION, INKMATE_BUILD_COMMIT, INKMATE_BUILD_CHANNEL};
}
