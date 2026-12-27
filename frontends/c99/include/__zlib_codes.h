#ifndef ZIRAN_C_ZLIB_CODES_H
#define ZIRAN_C_ZLIB_CODES_H

/* Android libz exposes the DEFLATE encoder tables. Each run has one
 * entry per possible extra-bit value for its RFC 1951 code. */
#define __C_Z_RUN2(x) x, x
#define __C_Z_RUN4(x) __C_Z_RUN2(x), __C_Z_RUN2(x)
#define __C_Z_RUN8(x) __C_Z_RUN4(x), __C_Z_RUN4(x)
#define __C_Z_RUN16(x) __C_Z_RUN8(x), __C_Z_RUN8(x)
#define __C_Z_RUN32(x) __C_Z_RUN16(x), __C_Z_RUN16(x)
#define __C_Z_RUN64(x) __C_Z_RUN32(x), __C_Z_RUN32(x)

/* Length minus 3 maps to the literal/length symbol minus 257. The last
 * length, 258, has its own symbol instead of using five extra bits. */
static const unsigned char _length_code[256] = {0,
                                                1,
                                                2,
                                                3,
                                                4,
                                                5,
                                                6,
                                                7,
                                                __C_Z_RUN2(8),
                                                __C_Z_RUN2(9),
                                                __C_Z_RUN2(10),
                                                __C_Z_RUN2(11),
                                                __C_Z_RUN4(12),
                                                __C_Z_RUN4(13),
                                                __C_Z_RUN4(14),
                                                __C_Z_RUN4(15),
                                                __C_Z_RUN8(16),
                                                __C_Z_RUN8(17),
                                                __C_Z_RUN8(18),
                                                __C_Z_RUN8(19),
                                                __C_Z_RUN16(20),
                                                __C_Z_RUN16(21),
                                                __C_Z_RUN16(22),
                                                __C_Z_RUN16(23),
                                                __C_Z_RUN32(24),
                                                __C_Z_RUN32(25),
                                                __C_Z_RUN32(26),
                                                __C_Z_RUN16(27),
                                                __C_Z_RUN8(27),
                                                __C_Z_RUN4(27),
                                                __C_Z_RUN2(27),
                                                27,
                                                28};

/* Index by d = distance minus one for d < 256. Larger distances use
 * 256 + (d >> 7), so positions 256 and 257 are unused. */
static const unsigned char _dist_code[512] = {0,
                                              1,
                                              2,
                                              3,
                                              __C_Z_RUN2(4),
                                              __C_Z_RUN2(5),
                                              __C_Z_RUN4(6),
                                              __C_Z_RUN4(7),
                                              __C_Z_RUN8(8),
                                              __C_Z_RUN8(9),
                                              __C_Z_RUN16(10),
                                              __C_Z_RUN16(11),
                                              __C_Z_RUN32(12),
                                              __C_Z_RUN32(13),
                                              __C_Z_RUN64(14),
                                              __C_Z_RUN64(15),
                                              0,
                                              0,
                                              16,
                                              17,
                                              __C_Z_RUN2(18),
                                              __C_Z_RUN2(19),
                                              __C_Z_RUN4(20),
                                              __C_Z_RUN4(21),
                                              __C_Z_RUN8(22),
                                              __C_Z_RUN8(23),
                                              __C_Z_RUN16(24),
                                              __C_Z_RUN16(25),
                                              __C_Z_RUN32(26),
                                              __C_Z_RUN32(27),
                                              __C_Z_RUN64(28),
                                              __C_Z_RUN64(29)};
#undef __C_Z_RUN2
#undef __C_Z_RUN4
#undef __C_Z_RUN8
#undef __C_Z_RUN16
#undef __C_Z_RUN32
#undef __C_Z_RUN64
#endif
