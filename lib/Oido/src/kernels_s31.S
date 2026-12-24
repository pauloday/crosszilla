// ESP32-S31 versions of the integer kernels in kernels.c, on the 128-bit PIE unit (which only core 1 has).
// s31_gemm_blk16 and the MAC16 / ST_QACC macros are from pie-asr (esp32-pie-asr, src/kernels/pie/tile.S and
// macros.inc), SPDX-FileCopyrightText: 2026 Boumedine Billal, SPDX-License-Identifier: Apache-2.0 (LICENSE-pie-asr).
// Changes: renamed; the other two functions were added.
// PIE address operands: x8..x15 or x24..x31 (s0, s1, a0..a5, t3..t6); esp.movx operands: x8..x15 only.
#ifdef __riscv
#include "sdkconfig.h"
#endif
#if CONFIG_IDF_TARGET_ESP32S31

.macro FUNC name
    .global \name
    .type   \name, @function
    .align  4
\name:
.endm

// QACC (16 x 32-bit lanes) to 64 bytes at \p (post-incremented)
.macro ST_QACC p
    esp.st.qacc.l.l.128.ip  \p, 16
    esp.st.qacc.l.h.128.ip  \p, 16
    esp.st.qacc.h.l.128.ip  \p, 16
    esp.st.qacc.h.h.128.ip  \p, 16
.endm

// 16 int8 MAC steps into QACC: the weight vectors alternate between q0 (even k) and q1 (odd k), each one loaded
// from s0 two instructions before its use; byte k of \x is the input of step k
.macro MAC16 x
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 0
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 1
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 2
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 3
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 4
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 5
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 6
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 7
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 8
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 9
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 10
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 11
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 12
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 13
    esp.vsmulas.s8.qacc.ld.incp q0, s0, q0, \x, 14
    esp.vsmulas.s8.qacc.ld.incp q1, s0, q1, \x, 15
.endm

    .text

// void s31_gemm_blk16(const int8_t *w, const int8_t *x, int xstride, int T, int G, int32_t *acc)
// acc[t*16 + i] = sum_k w[k*16 + i] * x[t*xstride + k]; G a multiple of 16. Reads up to 32 bytes past the end of
// w and 16 past each x row.
FUNC s31_gemm_blk16
    addi    sp, sp, -16
    sw      s0, 0(sp)
    sw      s1, 4(sp)
    srli    a4, a4, 4                   // blocks of 16 k
.Lt_frame:
    mv      s0, a0
    mv      s1, a1
    mv      t2, a4
    esp.zero.qacc
    esp.vld.128.ip  q0, s0, 16
    esp.vld.128.ip  q1, s0, 16
    esp.vld.128.ip  q2, s1, 16
.Lt_block:
    esp.vld.128.ip  q3, s1, 16          // the next 16 inputs
    MAC16 q2
    addi    t2, t2, -1
    beqz    t2, .Lt_done
    esp.vld.128.ip  q2, s1, 16
    MAC16 q3
    addi    t2, t2, -1
    bnez    t2, .Lt_block
.Lt_done:
    ST_QACC a5
    add     a1, a1, a2
    addi    a3, a3, -1
    bnez    a3, .Lt_frame
    lw      s0, 0(sp)
    lw      s1, 4(sp)
    addi    sp, sp, 16
    ret

// void s31_dot_rows(const int8_t *w, const int8_t *x, int xstride, int T, int kp, int32_t *out)
// out[t] = dot(w, x + t*xstride) over kp bytes, kp a multiple of 16. Reads 16 bytes past the end of w and of each row.
FUNC s31_dot_rows
    addi    sp, sp, -16
    sw      s0, 0(sp)
    sw      s1, 4(sp)
    srli    a4, a4, 4
.Ld_row:
    mv      s0, a0
    mv      s1, a1
    mv      t2, a4
    esp.zero.xacc
    esp.vld.128.ip  q0, s0, 16
    esp.vld.128.ip  q1, s1, 16
.Ld_block:
    esp.vld.128.ip  q2, s0, 16
    esp.vmulas.s8.xacc.ld.ip q3, s1, 16, q0, q1     // multiplies q0 and q1 while the next inputs load
    addi    t2, t2, -1
    beqz    t2, .Ld_done
    esp.vld.128.ip  q0, s0, 16
    esp.vmulas.s8.xacc.ld.ip q1, s1, 16, q2, q3
    addi    t2, t2, -1
    bnez    t2, .Ld_block
.Ld_done:
    esp.movx.r.xacc.l s0
    sw      s0, 0(a5)
    addi    a5, a5, 4
    add     a1, a1, a2
    addi    a3, a3, -1
    bnez    a3, .Ld_row
    lw      s0, 0(sp)
    lw      s1, 4(sp)
    addi    sp, sp, 16
    ret

// void s31_unpack_s4(const uint8_t *src, int8_t *dst, int kp)
// 32 weights per 16 bytes: low nibbles, then high nibbles, each minus 8; kp a multiple of 32.
    .section .rodata
    .align  4
s31_unpack_consts:
    .byte   15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15
    .byte   8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8
    .text
FUNC s31_unpack_s4
    la      a3, s31_unpack_consts
    esp.vld.128.ip  q6, a3, 16
    esp.vld.128.ip  q7, a3, 0
    li      a5, 4
    esp.movx.w.sar  a5
    srli    a2, a2, 5
    beqz    a2, .Lu_end
.Lu_loop:
    esp.vld.128.ip  q0, a0, 16
    esp.andq        q1, q0, q6
    esp.vsr.u32     q2, q0
    esp.andq        q2, q2, q6
    esp.vsub.s8     q1, q1, q7
    esp.vsub.s8     q2, q2, q7
    esp.vst.128.ip  q1, a1, 16
    esp.vst.128.ip  q2, a1, 16
    addi    a2, a2, -1
    bnez    a2, .Lu_loop
.Lu_end:
    ret

#endif  // CONFIG_IDF_TARGET_ESP32S31
