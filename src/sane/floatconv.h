#if !defined(_floatconv_h_)
#define _floatconv_h_

/* This file contains inline routines to convert between ieee_t's and
 * SANE representations for various numbers.  The exact type of conversion
 * should be obvious from the function name.
 *
 * This file contains:
 *
 *     x80_to_ieee           ieee_to_x80          
 *     comp_to_ieee          ieee_to_comp
 *
 * These routines will only work on machines that support IEEE floating point.
 * 
 * An ieee_t is whatever a long double is: 80 bits on x86, 128 on 64-bit ARM
 * Linux and WebAssembly, 64 on macOS and with MSVC. Only the first has the
 * layout of an x80_t; for the others the value is taken apart. One of 64 bits
 * loses precision, and range.
 */

#include <string.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <sane/float.h>

namespace Executor
{
constexpr bool ieee_t_is_x80 = std::numeric_limits<ieee_t>::digits == 64;

inline ieee_t x80_to_ieee(const x80_t *x)
{
    uint64_t mant = x->mantissa;
    uint16_t exp = x->sgn_and_exp;

    /* If it's an Inf or NaN, be sure to set the "normalized" bit.
     * 80387 requires this bit to be set (else Inf's become NaN's)
     * but SANE doesn't care about it either way.
     */
    if((exp & 0x7FFF) == 0x7FFF)
        mant |= 1LL<<63;

    if constexpr(ieee_t_is_x80)
    {
        ieee_t retval = 0;
        memcpy(&retval, &mant, 8);
        memcpy((char *)&retval + 8, &exp, 2);
        return retval;
    }
    else
    {
        ieee_t magnitude;
        if((exp & 0x7FFF) != 0x7FFF)
            /* Without an exponent it is as small as with the smallest one. */
            magnitude = std::ldexp((ieee_t)mant, std::max(exp & 0x7FFF, 1) - 16383 - 63);
        else if(mant << 1)
            magnitude = std::numeric_limits<ieee_t>::quiet_NaN();
        else
            magnitude = std::numeric_limits<ieee_t>::infinity();
        return exp & 0x8000 ? -magnitude : magnitude;
    }
}

inline void ieee_to_x80(ieee_t n, x80_t *x)
{
    uint64_t mant;
    uint16_t exp;

    if constexpr(ieee_t_is_x80)
    {
        memcpy(&mant, &n, 8);
        memcpy(&exp, (char *)&n + 8, 2);
    }
    else
    {
        if(std::isnan(n))
            mant = 3ULL << 62, exp = 0x7FFF;
        else if(std::isinf(n))
            mant = 1ULL << 63, exp = 0x7FFF;
        else if(n == 0)
            mant = 0, exp = 0;
        else
        {
            int e;
            ieee_t fraction = std::frexp(std::fabs(n), &e); /* 0.5 up to 1 */
            /* What is too small for the first bit to be set has fewer. */
            const int bits = std::min(64, 64 + e - 1 + 16383 - 1);
            fraction = std::rint(std::ldexp(fraction, bits));
            if(fraction >= std::ldexp((ieee_t)1, 64))
                mant = 1ULL << 63, e++;
            else
                mant = (uint64_t)fraction;
            exp = mant >> 63 ? std::max(e - 1 + 16383, 1) : 0;
        }
        if(std::signbit(n))
            exp |= 0x8000;
    }

    x->mantissa = mant;
    x->sgn_and_exp = exp;
}

inline ieee_t comp_to_ieee(const comp_t *cp)
{
    int64_t val = cp->val;
    if(val == (int64_t)0x8000000000000000ULL)
    {
        /* Magical value for SANE NaN derived from comp NaN. */
        static const unsigned char f64_nan_comp[] __attribute__((aligned(2)))
        = { 0x7F, 0xFF, 0x40, 0x00, 0x00, 0x00, 0x00, 0x14 };
        return *(const GUEST<double> *)&f64_nan_comp;
    }
    else
        return val;
}

inline void ieee_to_comp(ieee_t val, comp_t *dest)
{
    /* FIXME - does not handle range errors! */

    /* Check to see if val is NaN. */
    if(val != val)
        dest->val = (int64_t)0x8000000000000000ULL;
    else /* Not NaN */
        dest->val = val;
}
}
#endif
