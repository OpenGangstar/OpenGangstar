#pragma once

// OG-364: the libgcc soft-float float -> integer conversions the original libsanangeles.so calls, as one model.
//
// __aeabi_f2iz (float -> int32): every original call goes through the PLT import __aeabi_f2iz@plt 0x1c44cc
// (R_ARM_JUMP_SLOT 0x4b0214, dynsym size 0x5c, NEEDED libc.so). Its body is libgcc ieee754-sf.S
// __fixsfsi (NDK 1.6 r1 arm-eabi-4.2.1 android/libgcc.a(_fixsfsi.o), 0x5c bytes): truncation toward zero;
// exponent below 127 (|v| < 1, zeros and denormals included) gives 0; |v| >= 2^31 (infinities included)
// saturates to 0x7fffffff / 0x80000000 by sign; NaN (exponent 255, nonzero mantissa) gives 0.
//
// __aeabi_f2uiz (float -> uint32): __fixunssfsi 0x401034 (0x54 bytes), linked into libsanangeles.so and
// identical word for word to libgcc.a(_fixunssfsi.o): any set sign bit (negatives, -0, -inf, negative NaNs)
// and |v| < 1 give 0; v >= 2^32 and +inf saturate to 0xffffffff; NaN gives 0.
//
// Both are checked against the original bodies run under unicorn (tests/retail_libgcc.cpp,
// tests/retail_libgcc_original.inc, port/build/reviews/OG-364/og364_oracle.py). They are constexpr so the test's
// static_asserts reject any edit that reaches the native (undefined) conversion for NaN or out-of-range values:
// x64 cvttss2si returns 0x80000000 there, which a runtime row cannot always tell from the original's answer.

#include <cstdint>

constexpr std::int32_t retailF2iz(float value) noexcept
{
    if (value != value)
        return 0;
    if (value >= 2147483648.0f)
        return INT32_MAX;
    if (value <= -2147483648.0f)
        return INT32_MIN;
    return static_cast<std::int32_t>(value);
}

// OG-371: __aeabi_d2iz (double -> int32): every original call goes through the PLT import __aeabi_d2iz@plt 0x1c4844
// (dynsym UND, size 0x5c; 117 call sites). Its body is libgcc ieee754-df.S __fixdfsi (the same NDK 1.6 r1
// android/libgcc.a(_fixdfsi.o), 0x5c bytes): exponent 0x7ff with a nonzero mantissa (NaN) gives 0, without one
// (infinities) saturates by sign; exponent below 0x3ff (|v| < 1) gives 0; exponent 0x41e and up (|v| >= 2^31)
// saturates to 0x7fffffff / 0x80000000 by sign (mvneq / ands at +0x48); otherwise the mantissa shifted right,
// negated for a set sign bit: truncation toward zero.
constexpr std::int32_t retailD2iz(double value) noexcept
{
    if (value != value)
        return 0;
    if (value >= 2147483648.0)
        return INT32_MAX;
    if (value <= -2147483648.0)
        return INT32_MIN;
    return static_cast<std::int32_t>(value);
}

constexpr std::uint32_t retailF2uiz(float value) noexcept
{
    if (!(value >= 1.0f)) // NaN, negative, zero and below one
        return 0;
    if (value >= 4294967296.0f)
        return UINT32_MAX;
    return static_cast<std::uint32_t>(value);
}
