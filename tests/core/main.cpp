// Runs all tests of the core logic, or only those named on the command line.
#include <algorithm>

#include "check.hpp"

int main(int argc, char **argv)
{
    std::vector<Test> &tests = Test::all();
    std::sort(tests.begin(), tests.end(), [](const Test &a, const Test &b) { return strcmp(a.name, b.name) < 0; });
    for (int i = 1; i < argc; i++) {
        if (std::any_of(tests.begin(), tests.end(), [&](const Test &t) { return strcmp(t.name, argv[i]) == 0; })) continue;
        std::fprintf(stderr, "unknown test: %s\n", argv[i]);
        return 2;
    }
    for (const Test &t : tests) {
        if (argc == 1 || std::any_of(argv + 1, argv + argc, [&](const char *n) { return strcmp(t.name, n) == 0; })) t.run();
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
