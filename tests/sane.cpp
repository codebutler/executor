#include "gtest/gtest.h"
#ifdef EXECUTOR
#include <SANE.h>
#else
#include <MacTypes.h>
#endif
#include "compat.h"

#if defined(EXECUTOR) || TARGET_CPU_68K

#ifdef EXECUTOR

using namespace Executor;

static void Ff2X(GUEST<float>* sp, extended80* dp)
{
    ROMlib_Fx2X(sp, dp, FS_OPERAND);
}
static void FX2f(extended80* sp, GUEST<float>* dp)
{
    ROMlib_FX2x(sp, dp, FS_OPERAND);
}

#else

enum
{
    FX_OPERAND = 0x0000,
    FD_OPERAND = 0x0800,
    FS_OPERAND = 0x1000,
    FC_OPERAND = 0x3000,
    FI_OPERAND = 0x2000,
    FL_OPERAND = 0x2800,
};


pascal void Ff2X(float *sp, extended80 *dp) = { 0x3F3C, 0x100E, 0xA9EB };
pascal void FX2f(extended80 *sp, float *dp) = { 0x3F3C, 0x1010, 0xA9EB };
#endif

TEST(SANE, convFloat)
{
    float a = 42.0f;
    extended80 ext{};
    float b = 23.0f;

    Ff2X(PTR(a), &ext);
    FX2f(&ext, OPTR(b));

    EXPECT_EQ(42.0f, b);
}

#ifdef EXECUTOR
#include <sane/floatconv.h>

TEST(SANE, layoutOfExtended)
{
    const struct
    {
        ieee_t value;
        uint16_t sgn_and_exp;
        uint64_t mantissa;
    } known[] = {
        { 0, 0, 0 },
        { 1, 0x3FFF, 0x8000000000000000 },
        { -42, 0xC004, 0xA800000000000000 },
        { 0.1f, 0x3FFB, 0xCCCCCD0000000000 },
        { 1e300, 0x43E3, 0xBF21E44003ACE000 },
        { 9007199254740991.0, 0x4033, 0xFFFFFFFFFFFFF800 },
        { -std::numeric_limits<ieee_t>::infinity(), 0xFFFF, 0x8000000000000000 },
    };
    for(const auto& k : known)
    {
        x80_t x{};
        ieee_to_x80(k.value, &x);
        EXPECT_EQ(k.sgn_and_exp, (uint16_t)x.sgn_and_exp);
        EXPECT_EQ(k.mantissa, (uint64_t)x.mantissa);
        EXPECT_TRUE(k.value == x80_to_ieee(&x));
    }

    x80_t nan{};
    ieee_to_x80(std::numeric_limits<ieee_t>::quiet_NaN(), &nan);
    EXPECT_TRUE(std::isnan(x80_to_ieee(&nan)));
}

TEST(SANE, keepsItsPrecision)
{
    if(std::numeric_limits<ieee_t>::digits < 64)
        GTEST_SKIP();
    // The largest one, the smallest normal one, and one without its first bit.
    const struct { uint16_t sgn_and_exp; uint64_t mantissa; } numbers[]
        = { { 0x7FFE, ~0ULL }, { 1, 1ULL << 63 }, { 0, 1 }, { 0x3FFF, (1ULL << 63) + 1 } };
    for(const auto& n : numbers)
    {
        x80_t x{}, back{};
        x.sgn_and_exp = n.sgn_and_exp;
        x.mantissa = n.mantissa;
        ieee_to_x80(x80_to_ieee(&x), &back);
        EXPECT_EQ(n.sgn_and_exp, (uint16_t)back.sgn_and_exp);
        EXPECT_EQ(n.mantissa, (uint64_t)back.mantissa);
    }
}
#endif

#endif
