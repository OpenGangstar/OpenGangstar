// OG-684: linked into every test program (the end of CMakeLists.txt), so that no failing check opens a dialog.
#include "../quiet_crt.h"

namespace {
[[maybe_unused]] const bool quiet = [] {
    quietCrt();
    quietWindowsErrors();
    return true;
}();
} // namespace
