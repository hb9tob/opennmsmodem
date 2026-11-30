/**
 * @file opennmsmodem_cmplx.h
 * @brief Fallback CMPLX and CMPLXF macros (C11 <complex.h>), for compilers whose C library does not define them.
 *
 * glibc defines CMPLX and CMPLXF only for GCC; clang provides the same builtin. Every header that exposes complex
 * types, or whose sources build complex values, includes this one.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 *
 * @par Origin
 * Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
 * credited here out of respect for the original author.
 */

#ifndef LIBMODEMCOMMON_OPENNMSMODEM_CMPLX_H
#define LIBMODEMCOMMON_OPENNMSMODEM_CMPLX_H

#include <complex.h>

#ifndef CMPLX
/**
 * @brief Builds a double complex value from its real and imaginary parts without the NaN and infinity pitfalls of x + I * y.
 * @param x Real part, converted to double.
 * @param y Imaginary part, converted to double.
 */
#define CMPLX(x, y) __builtin_complex((double) (x), (double) (y))
#endif
#ifndef CMPLXF
/**
 * @brief Builds a float complex value from its real and imaginary parts without the NaN and infinity pitfalls of x + I * y.
 * @param x Real part, converted to float.
 * @param y Imaginary part, converted to float.
 */
#define CMPLXF(x, y) __builtin_complex((float) (x), (float) (y))
#endif

#endif // LIBMODEMCOMMON_OPENNMSMODEM_CMPLX_H
