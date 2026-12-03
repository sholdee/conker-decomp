/* cvt.c: ecvt() and fcvt() for a recompiled IDO 5.3 uopt (ido-static-recomp).
 * Usage: build-uopt.sh compiles this file and links it in place of the two stubs of libc_impl.c.
 *
 * The recompiled programs call the C library of IRIX through libc_impl.c, which stops (assert) in its
 * wrapper_ecvt and wrapper_fcvt. uopt calls them only to print floating-point numbers in its listing
 * (for example each live range's priority under -zdbug:5), so the release build never needs them.
 *
 * As in the C library, the string that a call returns stays valid until the next call of the same
 * function: each function keeps one buffer in the program's (guest) memory. glibc's ecvt_r and fcvt_r do
 * the conversion into a host buffer.
 */
#define _DEFAULT_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "helpers.h"
#include "libc_impl.h"

/* Room for the longest fcvt string of a double (about 310 digits before the point) and the digits after it */
#define CVT_SIZE 512

typedef int (*host_conversion)(double, int, int *, int *, char *, size_t);

static uint32_t convert_into_guest(uint8_t *mem, uint32_t *guest_buf, host_conversion convert, double value,
                                   int ndigits, uint32_t decpt_addr, uint32_t sign_addr) {
    char text[CVT_SIZE];
    int point = 0;
    int negative = 0;
    uint32_t i = 0;

    if (convert(value, ndigits, &point, &negative, text, sizeof(text)) != 0) {
        text[0] = '\0';
    }
    if (*guest_buf == 0) {
        *guest_buf = wrapper_malloc(mem, CVT_SIZE);
    }
    /* Guest bytes go through MEM_S8: the guest memory is stored as host-order words */
    do {
        MEM_S8(*guest_buf + i) = text[i];
    } while (text[i++] != '\0');
    MEM_S32(decpt_addr) = point;
    MEM_S32(sign_addr) = negative;
    return *guest_buf;
}

uint32_t wrapper_ecvt(uint8_t *mem, double number, int ndigits, uint32_t decpt_addr, uint32_t sign_addr) {
    static uint32_t ecvt_buf;

    return convert_into_guest(mem, &ecvt_buf, ecvt_r, number, ndigits, decpt_addr, sign_addr);
}

uint32_t wrapper_fcvt(uint8_t *mem, double number, int ndigits, uint32_t decpt_addr, uint32_t sign_addr) {
    static uint32_t fcvt_buf;

    return convert_into_guest(mem, &fcvt_buf, fcvt_r, number, ndigits, decpt_addr, sign_addr);
}
