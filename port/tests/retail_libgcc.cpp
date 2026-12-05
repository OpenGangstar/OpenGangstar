// OG-364: retail_libgcc.h retailF2iz (__aeabi_f2iz, PLT import 0x1c44cc -> libgcc __fixsfsi) and retailF2uiz
// (__aeabi_f2uiz / __fixunssfsi 0x401034) against the original bodies executed under unicorn by
// port/build/reviews/OG-364/og364_oracle.py (tests/retail_libgcc_original.inc): NaNs of both signs, +-inf,
// +-2^31, 2^32, +-FLT_MAX, +-0.0, denormals, +-0.99, +-1, +-1.5, +-2.5 and in-range values.
#include "retail_libgcc.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace {
struct Row {
    std::uint32_t bits;
    std::uint32_t f2iz;
    std::uint32_t f2uiz;
};
const Row rows[] = {
#include "retail_libgcc_original.inc"
};

// Constant evaluation rejects the native out-of-range conversion (undefined behaviour), so these hold only while
// every NaN / saturating input stays on the helpers' explicit branches.
constexpr float nan = std::numeric_limits<float>::quiet_NaN();
constexpr float inf = std::numeric_limits<float>::infinity();
static_assert(retailF2iz(nan) == 0 && retailF2iz(-nan) == 0);
static_assert(retailF2iz(inf) == INT32_MAX && retailF2iz(-inf) == INT32_MIN);
static_assert(retailF2iz(2147483648.0f) == INT32_MAX && retailF2iz(-2147483648.0f) == INT32_MIN);
static_assert(retailF2iz(-2147483904.0f) == INT32_MIN && retailF2iz(-3.0e38f) == INT32_MIN);
static_assert(retailF2iz(-2.5f) == -2 && retailF2iz(2147483520.0f) == 2147483520);
static_assert(retailF2uiz(nan) == 0 && retailF2uiz(-nan) == 0 && retailF2uiz(-inf) == 0);
static_assert(retailF2uiz(inf) == UINT32_MAX && retailF2uiz(4294967296.0f) == UINT32_MAX);
static_assert(retailF2uiz(-1.0f) == 0 && retailF2uiz(-0.0f) == 0 && retailF2uiz(4294967040.0f) == 4294967040u);
// OG-371: retailD2iz (__aeabi_d2iz PLT 0x1c4844 -> libgcc __fixdfsi): the same branches of the NDK 1.6 r1 body.
constexpr double dnan = std::numeric_limits<double>::quiet_NaN();
constexpr double dinf = std::numeric_limits<double>::infinity();
static_assert(retailD2iz(dnan) == 0 && retailD2iz(-dnan) == 0);
static_assert(retailD2iz(dinf) == INT32_MAX && retailD2iz(-dinf) == INT32_MIN);
static_assert(retailD2iz(2147483648.0) == INT32_MAX && retailD2iz(2147483647.9) == INT32_MAX);
static_assert(retailD2iz(-2147483648.0) == INT32_MIN && retailD2iz(-2147483648.9) == INT32_MIN);
static_assert(retailD2iz(-1.0e300) == INT32_MIN && retailD2iz(1.0e300) == INT32_MAX);
static_assert(retailD2iz(-3.5) == -3 && retailD2iz(33.9) == 33 && retailD2iz(-0.0) == 0 && retailD2iz(0.999) == 0);
static_assert(retailD2iz(-2147483647.5) == -2147483647);

float fromBits(std::uint32_t bits)
{
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
} // namespace

int main()
{
    int failures = 0;
    for (const Row& row : rows) {
        const float value = fromBits(row.bits);
        const std::uint32_t s = static_cast<std::uint32_t>(retailF2iz(value));
        const std::uint32_t u = retailF2uiz(value);
        if (s != row.f2iz) {
            std::printf("retailF2iz(0x%08x) = 0x%08x, original 0x%08x\n", row.bits, s, row.f2iz);
            ++failures;
        }
        if (u != row.f2uiz) {
            std::printf("retailF2uiz(0x%08x) = 0x%08x, original 0x%08x\n", row.bits, u, row.f2uiz);
            ++failures;
        }
    }
    if (sizeof rows / sizeof rows[0] < 30) {
        std::printf("retail_libgcc_original.inc lost rows\n");
        ++failures;
    }
    if (failures)
        return 1;
    std::printf("retail_libgcc: %u rows\n", static_cast<unsigned>(sizeof rows / sizeof rows[0]));
    return 0;
}
