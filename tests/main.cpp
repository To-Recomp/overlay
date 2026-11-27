// SPDX-License-Identifier: MIT
// Unit tests of torecomp_overlay_core: the manifest parser, the in-place TOML editor and the Instance. No window, no
// device; files only, in temporary folders.
#include "test_util.h"

int main() {
    tests::run_toml_tests();
    tests::run_manifest_tests();
    tests::run_instance_tests();
    tests::run_shipped_tests();
    if (tests::g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", tests::g_failures);
        return 1;
    }
    std::printf("overlay_core_tests: all passed\n");
    return 0;
}
