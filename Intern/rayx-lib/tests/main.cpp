#include <gtest/gtest.h>

#include <cstring>

#include "rayx/detail/Io/Logging.h"

// --rayx-verbose turns on rayx's verbose log, everything else goes to googletest
int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--rayx-verbose") == 0) rayx::setLogVerboseEnabled(true);
    return RUN_ALL_TESTS();
}
