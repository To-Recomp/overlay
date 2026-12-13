// SPDX-License-Identifier: MIT
#include "strings.h"

#include <algorithm>

namespace torecomp::overlay::str {
namespace {

struct Entry {
    const char* en;
    const char* fr;
};

constexpr Entry kEntries[] = {
#define X(name, en, fr) {en, fr},
    TOREC_STRINGS(X)
#undef X
};

static_assert(sizeof(kEntries) / sizeof(kEntries[0]) == static_cast<size_t>(Id::count), "one entry per Id");

std::string g_language = "en";

}  // namespace

const char* tr(Id id) {
    const Entry& e = kEntries[static_cast<size_t>(id)];
    return g_language == "fr" ? e.fr : e.en;
}

void set_language(const std::string& code) {
    const std::vector<std::string>& all = languages();
    g_language = std::find(all.begin(), all.end(), code) != all.end() ? code : "en";
}

const std::string& language() { return g_language; }

const std::vector<std::string>& languages() {
    static const std::vector<std::string> all = {"en", "fr"};
    return all;
}

}  // namespace torecomp::overlay::str
