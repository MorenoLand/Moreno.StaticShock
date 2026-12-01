/*
 * gs2vp6.c - VP6 (VP6F as stored in FLV) video decoder.
 *
 * This is a C port of the VP6 decoder from NihAV (nihav-duck vp6.rs, vp56.rs,
 * vpcommon.rs, vp6data.rs plus the helpers it uses from nihav-codec-support
 * and nihav-core), relicensed by its author under the MIT License:
 *
 * Copyright (c) 2021 Kostya Shishkov
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 * Included by the Flash video code; expects FlImg to be defined already.
 * Alpha (VP6A) is not supported.
 */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ------------------------------------------------------------------ tables */

#define VP6_VERSION_VP60 6
#define VP6_VERSION_VP62 8
#define VP6_SIMPLE_PROFILE 0
#define VP6_ADVANCED_PROFILE 3

#define VP6_TOKEN_LARGE 5
#define VP6_TOKEN_EOB 42
#define VP6_INVALID_REF 42

#define VP6_REF_INTER 1
#define VP6_REF_GOLDEN 2

enum {
    VP6_MB_INTRA = 0,
    VP6_MB_INTER_NOMV,
    VP6_MB_INTER_MV,
    VP6_MB_INTER_NEAREST,
    VP6_MB_INTER_NEAR,
    VP6_MB_INTER_FOURMV,
    VP6_MB_GOLDEN_NOMV,
    VP6_MB_GOLDEN_MV,
    VP6_MB_GOLDEN_NEAREST,
    VP6_MB_GOLDEN_NEAR
};

static const int vp6_zigzag_tab[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

static const int16_t vp6_coef_base[6] = { 5, 7, 11, 19, 35, 67 };
static const uint8_t vp6_coef_add_probs[6][12] = {
    { 159, 128,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0 },
    { 165, 145, 128,   0,   0,   0,   0,   0,   0,   0,   0,   0 },
    { 173, 148, 140, 128,   0,   0,   0,   0,   0,   0,   0,   0 },
    { 176, 155, 140, 135, 128,   0,   0,   0,   0,   0,   0,   0 },
    { 180, 157, 141, 134, 130, 128,   0,   0,   0,   0,   0,   0 },
    { 254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 128 },
};

static const int vp6_long_vector_order[7] = { 0, 1, 2, 7, 6, 5, 4 };

static const uint8_t vp6_nz_probs[2] = { 162, 164 };
static const uint8_t vp6_raw_probs[2][8] = {
    { 247, 210, 135, 68, 138, 220, 239, 246 },
    { 244, 184, 201, 44, 173, 221, 239, 253 }
};
static const uint8_t vp6_tree_probs[2][7] = {
    { 225, 146, 172, 147, 214,  39, 156 },
    { 204, 170, 119, 235, 140, 230, 228 }
};
static const uint8_t vp6_zero_run_probs[2][14] = {
    { 198, 197, 196, 146, 198, 204, 169, 142, 130, 136, 149, 149, 191, 249 },
    { 135, 201, 181, 154,  98, 117, 132, 126, 146, 169, 184, 240, 246, 254 }
};

static const uint8_t vp6_has_nz_prob[2] = { 237, 231 };
static const uint8_t vp6_has_sign_prob[2] = { 246, 243 };
static const uint8_t vp6_has_tree_prob[2][7] = {
    { 253, 253, 254, 254, 254, 254, 254 },
    { 245, 253, 254, 254, 254, 254, 254 }
};
static const uint8_t vp6_has_raw_prob[2][8] = {
    { 254, 254, 254, 254, 254, 250, 250, 252 },
    { 254, 254, 254, 254, 254, 251, 251, 254 }
};

static const uint8_t vp6_has_coef_probs[2][11] = {
    { 146, 255, 181, 207, 232, 243, 238, 251, 244, 250, 249 },
    { 179, 255, 214, 240, 250, 255, 244, 255, 255, 255, 255 }
};
static const uint8_t vp6_has_scan_upd_probs[64] = {
      0, 132, 132, 159, 153, 151, 161, 170,
    164, 162, 136, 110, 103, 114, 129, 118,
    124, 125, 132, 136, 114, 110, 142, 135,
    134, 123, 143, 126, 153, 183, 166, 161,
    171, 180, 179, 164, 203, 218, 225, 217,
    215, 206, 203, 217, 229, 241, 248, 243,
    253, 255, 253, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255
};
static const uint8_t vp6_has_zero_run_probs[2][14] = {
    { 219, 246, 238, 249, 232, 239, 249, 255, 248, 253, 239, 244, 241, 248 },
    { 198, 232, 251, 253, 219, 241, 253, 255, 248, 249, 244, 238, 251, 255 }
};

static const uint8_t vp6_ac_probs[3][2][6][11] = {
  {
    {
      { 227, 246, 230, 247, 244, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 209, 231, 231, 249, 249, 253, 255, 255, 255 },
      { 255, 255, 225, 242, 241, 251, 253, 255, 255, 255, 255 },
      { 255, 255, 241, 253, 252, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 248, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }, {
      { 240, 255, 248, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 240, 253, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }
  }, {
    {
      { 206, 203, 227, 239, 247, 255, 253, 255, 255, 255, 255 },
      { 207, 199, 220, 236, 243, 252, 252, 255, 255, 255, 255 },
      { 212, 219, 230, 243, 244, 253, 252, 255, 255, 255, 255 },
      { 236, 237, 247, 252, 253, 255, 255, 255, 255, 255, 255 },
      { 240, 240, 248, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }, {
      { 230, 233, 249, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 238, 238, 250, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 248, 251, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }
  }, {
    {
      { 225, 239, 227, 231, 244, 253, 243, 255, 255, 253, 255 },
      { 232, 234, 224, 228, 242, 249, 242, 252, 251, 251, 255 },
      { 235, 249, 238, 240, 251, 255, 249, 255, 253, 253, 255 },
      { 249, 253, 251, 250, 255, 255, 255, 255, 255, 255, 255 },
      { 251, 250, 249, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }, {
      { 243, 244, 250, 250, 255, 255, 255, 255, 255, 255, 255 },
      { 249, 248, 250, 253, 255, 255, 255, 255, 255, 255, 255 },
      { 253, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 },
      { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255 }
    }
  }
};

static const int16_t vp6_dc_weights[5][3][2] = {
    { { 122, 133 }, { 133,  51 }, { 142, -16 } },
    { {   0,   1 }, {   0,   1 }, {   0,   1 } },
    { {  78, 171 }, { 169,  71 }, { 221, -30 } },
    { { 139, 117 }, { 214,  44 }, { 246,  -3 } },
    { { 168,  79 }, { 210,  38 }, { 203,  17 } }
};

static const int vp6_idx_to_ac_band[64] = {
    0, 0, 1, 1, 1, 2, 2, 2,
    2, 2, 2, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5
};

static const int16_t vp6_bicubic_coeffs[17][8][4] = {
  {
    {   0, 128,   0,   0 }, {  -3, 122,   9,   0 }, {  -4, 109,  24,  -1 }, {  -5,  91,  45,  -3 },
    {  -4,  68,  68,  -4 }, {  -3,  45,  91,  -5 }, {  -1,  24, 109,  -4 }, {   0,   9, 122,  -3 }
  }, {
    {   0, 128,   0,   0 }, {  -4, 124,   9,  -1 }, {  -5, 110,  25,  -2 }, {  -6,  91,  46,  -3 },
    {  -5,  69,  69,  -5 }, {  -3,  46,  91,  -6 }, {  -2,  25, 110,  -5 }, {  -1,   9, 124,  -4 }
  }, {
    {   0, 128,   0,   0 }, {  -4, 123,  10,  -1 }, {  -6, 110,  26,  -2 }, {  -7,  92,  47,  -4 },
    {  -6,  70,  70,  -6 }, {  -4,  47,  92,  -7 }, {  -2,  26, 110,  -6 }, {  -1,  10, 123,  -4 }
  }, {
    {   0, 128,   0,   0 }, {  -5, 124,  10,  -1 }, {  -7, 110,  27,  -2 }, {  -7,  91,  48,  -4 },
    {  -6,  70,  70,  -6 }, {  -4,  48,  92,  -8 }, {  -2,  27, 110,  -7 }, {  -1,  10, 124,  -5 }
  }, {
    {   0, 128,   0,   0 }, {  -6, 124,  11,  -1 }, {  -8, 111,  28,  -3 }, {  -8,  92,  49,  -5 },
    {  -7,  71,  71,  -7 }, {  -5,  49,  92,  -8 }, {  -3,  28, 111,  -8 }, {  -1,  11, 124,  -6 }
  }, {
    {   0, 128,   0,   0 }, {  -6, 123,  12,  -1 }, {  -9, 111,  29,  -3 }, {  -9,  93,  50,  -6 },
    {  -8,  72,  72,  -8 }, {  -6,  50,  93,  -9 }, {  -3,  29, 111,  -9 }, {  -1,  12, 123,  -6 }
  }, {
    {   0, 128,   0,   0 }, {  -7, 124,  12,  -1 }, { -10, 111,  30,  -3 }, { -10,  93,  51,  -6 },
    {  -9,  73,  73,  -9 }, {  -6,  51,  93, -10 }, {  -3,  30, 111, -10 }, {  -1,  12, 124,  -7 }
  }, {
    {   0, 128,   0,   0 }, {  -7, 123,  13,  -1 }, { -11, 112,  31,  -4 }, { -11,  94,  52,  -7 },
    { -10,  74,  74, -10 }, {  -7,  52,  94, -11 }, {  -4,  31, 112, -11 }, {  -1,  13, 123,  -7 }
  }, {
    {   0, 128,   0,   0 }, {  -8, 124,  13,  -1 }, { -12, 112,  32,  -4 }, { -12,  94,  53,  -7 },
    { -10,  74,  74, -10 }, {  -7,  53,  94, -12 }, {  -4,  32, 112, -12 }, {  -1,  13, 124,  -8 }
  }, {
    {   0, 128,   0,   0 }, {  -9, 124,  14,  -1 }, { -13, 112,  33,  -4 }, { -13,  95,  54,  -8 },
    { -11,  75,  75, -11 }, {  -8,  54,  95, -13 }, {  -4,  33, 112, -13 }, {  -1,  14, 124,  -9 }
  }, {
    {   0, 128,   0,   0 }, {  -9, 123,  15,  -1 }, { -14, 113,  34,  -5 }, { -14,  95,  55,  -8 },
    { -12,  76,  76, -12 }, {  -8,  55,  95, -14 }, {  -5,  34, 112, -13 }, {  -1,  15, 123,  -9 }
  }, {
    {   0, 128,   0,   0 }, { -10, 124,  15,  -1 }, { -14, 113,  34,  -5 }, { -15,  96,  56,  -9 },
    { -13,  77,  77, -13 }, {  -9,  56,  96, -15 }, {  -5,  34, 113, -14 }, {  -1,  15, 124, -10 }
  }, {
    {   0, 128,   0,   0 }, { -10, 123,  16,  -1 }, { -15, 113,  35,  -5 }, { -16,  98,  56, -10 },
    { -14,  78,  78, -14 }, { -10,  56,  98, -16 }, {  -5,  35, 113, -15 }, {  -1,  16, 123, -10 }
  }, {
    {   0, 128,   0,   0 }, { -11, 124,  17,  -2 }, { -16, 113,  36,  -5 }, { -17,  98,  57, -10 },
    { -14,  78,  78, -14 }, { -10,  57,  98, -17 }, {  -5,  36, 113, -16 }, {  -2,  17, 124, -11 }
  }, {
    {   0, 128,   0,   0 }, { -12, 125,  17,  -2 }, { -17, 114,  37,  -6 }, { -18,  99,  58, -11 },
    { -15,  79,  79, -15 }, { -11,  58,  99, -18 }, {  -6,  37, 114, -17 }, {  -2,  17, 125, -12 }
  }, {
    {   0, 128,   0,   0 }, { -12, 124,  18,  -2 }, { -18, 114,  38,  -6 }, { -19,  99,  59, -11 },
    { -16,  80,  80, -16 }, { -11,  59,  99, -19 }, {  -6,  38, 114, -18 }, {  -2,  18, 124, -12 }
  }, {
    {   0, 128,   0,   0 }, {  -4, 118,  16,  -2 }, {  -7, 106,  34,  -5 }, {  -8,  90,  53,  -7 },
    {  -8,  72,  72,  -8 }, {  -7,  53,  90,  -8 }, {  -5,  34, 106,  -7 }, {  -2,  16, 118,  -4 }
  }
};

static const int vp6_default_scan_order[64] = {
     0,  0,  1,  1,  1,  2,  2,  2,
     2,  2,  2,  3,  3,  4,  4,  4,
     5,  5,  5,  5,  6,  6,  7,  7,
     7,  7,  7,  8,  8,  9,  9,  9,
     9,  9,  9, 10, 10, 11, 11, 11,
    11, 11, 11, 12, 12, 12, 12, 12,
    12, 13, 13, 13, 13, 13, 14, 14,
    14, 14, 15, 15, 15, 15, 15, 15
};
static const int vp6_interlaced_scan_order[64] = {
     0,  1,  0,  1,  1,  2,  5,  3,
     2,  2,  2,  2,  4,  7,  8, 10,
     9,  7,  5,  4,  2,  3,  5,  6,
     8,  9, 11, 12, 13, 12, 11, 10,
     9,  7,  5,  4,  6,  7,  9, 11,
    12, 12, 13, 13, 14, 12, 11,  9,
     7,  9, 11, 12, 14, 14, 14, 15,
    13, 11, 13, 15, 15, 15, 15, 15
};

static const uint8_t vp6_coef_add_bits[6] = { 1, 2, 3, 4, 5, 11 };

static const int16_t vp6_dc_quants[64] = {
    47, 47, 47, 47, 45, 43, 43, 43,
    43, 43, 42, 41, 41, 40, 40, 40,
    40, 35, 35, 35, 35, 33, 33, 33,
    33, 32, 32, 32, 27, 27, 26, 26,
    25, 25, 24, 24, 23, 23, 19, 19,
    19, 19, 18, 18, 17, 16, 16, 16,
    16, 16, 15, 11, 11, 11, 10, 10,
     9,  8,  7,  5,  3,  3,  2,  2
};
static const int16_t vp6_ac_quants[64] = {
    94, 92, 90, 88, 86, 82, 78, 74,
    70, 66, 62, 58, 54, 53, 52, 51,
    50, 49, 48, 47, 46, 45, 44, 43,
    42, 40, 39, 37, 36, 35, 34, 33,
    32, 31, 30, 29, 28, 27, 26, 25,
    24, 23, 22, 21, 20, 19, 18, 17,
    16, 15, 14, 13, 12, 11, 10,  9,
     8,  7,  6,  5,  4,  3,  2,  1
};
static const uint8_t vp6_filter_limits[64] = {
    14, 14, 13, 13, 12, 12, 10, 10,
    10, 10,  8,  8,  8,  8,  8,  8,
     8,  8,  8,  8,  8,  8,  8,  8,
     8,  8,  8,  8,  8,  8,  8,  8,
     8,  8,  8,  8,  7,  7,  7,  7,
     7,  7,  6,  6,  6,  6,  6,  6,
     5,  5,  5,  5,  4,  4,  4,  4,
     4,  4,  4,  3,  3,  3,  3,  2
};

static const uint8_t vp6_mode_vq[3][16][20] = {
  {
    {   9,  15,  32,  25,   7,  19,   9,  21,   1,  12,  14,  12,   3,  18,  14,  23,   3,  10,   0,   4 },
    {  48,  39,   1,   2,  11,  27,  29,  44,   7,  27,   1,   4,   0,   3,   1,   6,   1,   2,   0,   0 },
    {  21,  32,   1,   2,   4,  10,  32,  43,   6,  23,   2,   3,   1,  19,   1,   6,  12,  21,   0,   7 },
    {  69,  83,   0,   0,   0,   2,  10,  29,   3,  12,   0,   1,   0,   3,   0,   3,   2,   2,   0,   0 },
    {  11,  20,   1,   4,  18,  36,  43,  48,  13,  35,   0,   2,   0,   5,   3,  12,   1,   2,   0,   0 },
    {  70,  44,   0,   1,   2,  10,  37,  46,   8,  26,   0,   2,   0,   2,   0,   2,   0,   1,   0,   0 },
    {   8,  15,   0,   1,   8,  21,  74,  53,  22,  42,   0,   1,   0,   2,   0,   3,   1,   2,   0,   0 },
    { 141,  42,   0,   0,   1,   4,  11,  24,   1,  11,   0,   1,   0,   1,   0,   2,   0,   0,   0,   0 },
    {   8,  19,   4,  10,  24,  45,  21,  37,   9,  29,   0,   3,   1,   7,  11,  25,   0,   2,   0,   1 },
    {  46,  42,   0,   1,   2,  10,  54,  51,  10,  30,   0,   2,   0,   2,   0,   1,   0,   1,   0,   0 },
    {  28,  32,   0,   0,   3,  10,  75,  51,  14,  33,   0,   1,   0,   2,   0,   1,   1,   2,   0,   0 },
    { 100,  46,   0,   1,   3,   9,  21,  37,   5,  20,   0,   1,   0,   2,   1,   2,   0,   1,   0,   0 },
    {  27,  29,   0,   1,   9,  25,  53,  51,  12,  34,   0,   1,   0,   3,   1,   5,   0,   2,   0,   0 },
    {  80,  38,   0,   0,   1,   4,  69,  33,   5,  16,   0,   1,   0,   1,   0,   0,   0,   1,   0,   0 },
    {  16,  20,   0,   0,   2,   8, 104,  49,  15,  33,   0,   1,   0,   1,   0,   1,   1,   1,   0,   0 },
    { 194,  16,   0,   0,   1,   1,   1,   9,   1,   3,   0,   0,   0,   1,   0,   1,   0,   0,   0,   0 },
  }, {
    {  41,  22,   1,   0,   1,  31,   0,   0,   0,   0,   0,   1,   1,   7,   0,   1,  98,  25,   4,  10 },
    { 123,  37,   6,   4,   1,  27,   0,   0,   0,   0,   5,   8,   1,   7,   0,   1,  12,  10,   0,   2 },
    {  26,  14,  14,  12,   0,  24,   0,   0,   0,   0,  55,  17,   1,   9,   0,  36,   5,   7,   1,   3 },
    { 209,   5,   0,   0,   0,  27,   0,   0,   0,   0,   0,   1,   0,   1,   0,   1,   0,   0,   0,   0 },
    {   2,   5,   4,   5,   0, 121,   0,   0,   0,   0,   0,   3,   2,   4,   1,   4,   2,   2,   0,   1 },
    { 175,   5,   0,   1,   0,  48,   0,   0,   0,   0,   0,   2,   0,   1,   0,   2,   0,   1,   0,   0 },
    {  83,   5,   2,   3,   0, 102,   0,   0,   0,   0,   1,   3,   0,   2,   0,   1,   0,   0,   0,   0 },
    { 233,   6,   0,   0,   0,   8,   0,   0,   0,   0,   0,   1,   0,   1,   0,   0,   0,   1,   0,   0 },
    {  34,  16, 112,  21,   1,  28,   0,   0,   0,   0,   6,   8,   1,   7,   0,   3,   2,   5,   0,   2 },
    { 159,  35,   2,   2,   0,  25,   0,   0,   0,   0,   3,   6,   0,   5,   0,   1,   4,   4,   0,   1 },
    {  75,  39,   5,   7,   2,  48,   0,   0,   0,   0,   3,  11,   2,  16,   1,   4,   7,  10,   0,   2 },
    { 212,  21,   0,   1,   0,   9,   0,   0,   0,   0,   1,   2,   0,   2,   0,   0,   2,   2,   0,   0 },
    {   4,   2,   0,   0,   0, 172,   0,   0,   0,   0,   0,   1,   0,   2,   0,   0,   2,   0,   0,   0 },
    { 187,  22,   1,   1,   0,  17,   0,   0,   0,   0,   3,   6,   0,   4,   0,   1,   4,   4,   0,   1 },
    { 133,   6,   1,   2,   1,  70,   0,   0,   0,   0,   0,   2,   0,   4,   0,   3,   1,   1,   0,   0 },
    { 251,   1,   0,   0,   0,   2,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0 },
  }, {
    {   2,   3,   2,   3,   0,   2,   0,   2,   0,   0,  11,   4,   1,   4,   0,   2,   3,   2,   0,   4 },
    {  49,  46,   3,   4,   7,  31,  42,  41,   0,   0,   2,   6,   1,   7,   1,   4,   2,   4,   0,   1 },
    {  26,  25,   1,   1,   2,  10,  67,  39,   0,   0,   1,   1,   0,  14,   0,   2,  31,  26,   1,   6 },
    { 103,  46,   1,   2,   2,  10,  33,  42,   0,   0,   1,   4,   0,   3,   0,   1,   1,   3,   0,   0 },
    {  14,  31,   9,  13,  14,  54,  22,  29,   0,   0,   2,   6,   4,  18,   6,  13,   1,   5,   0,   1 },
    {  85,  39,   0,   0,   1,   9,  69,  40,   0,   0,   0,   1,   0,   3,   0,   1,   2,   3,   0,   0 },
    {  31,  28,   0,   0,   3,  14, 130,  34,   0,   0,   0,   1,   0,   3,   0,   1,   3,   3,   0,   1 },
    { 171,  25,   0,   0,   1,   5,  25,  21,   0,   0,   0,   1,   0,   1,   0,   0,   0,   0,   0,   0 },
    {  17,  21,  68,  29,   6,  15,  13,  22,   0,   0,   6,  12,   3,  14,   4,  10,   1,   7,   0,   3 },
    {  51,  39,   0,   1,   2,  12,  91,  44,   0,   0,   0,   2,   0,   3,   0,   1,   2,   3,   0,   1 },
    {  81,  25,   0,   0,   2,   9, 106,  26,   0,   0,   0,   1,   0,   1,   0,   1,   1,   1,   0,   0 },
    { 140,  37,   0,   1,   1,   8,  24,  33,   0,   0,   1,   2,   0,   2,   0,   1,   1,   2,   0,   0 },
    {  14,  23,   1,   3,  11,  53,  90,  31,   0,   0,   0,   3,   1,   5,   2,   6,   1,   2,   0,   0 },
    { 123,  29,   0,   0,   1,   7,  57,  30,   0,   0,   0,   1,   0,   1,   0,   1,   0,   1,   0,   0 },
    {  13,  14,   0,   0,   4,  20, 175,  20,   0,   0,   0,   1,   0,   1,   0,   1,   1,   1,   0,   0 },
    { 202,  23,   0,   0,   1,   3,   2,   9,   0,   0,   0,   1,   0,   1,   0,   1,   0,   0,   0,   0 },
  }
};

static const uint8_t vp6_default_xmitted_probs[3][20] = {
    { 42,  69, 2, 1, 7, 1, 42, 44, 22, 6, 3, 1, 2, 0, 5, 1, 1, 0, 0, 0 },
    {  8, 229, 1, 1, 8, 0,  0,  0,  0, 0, 2, 1, 1, 0, 0, 0, 1, 1, 0, 0 },
    { 35, 122, 1, 1, 6, 1, 34, 46,  0, 0, 2, 1, 1, 0, 1, 0, 1, 1, 0, 0 }
};

/* ------------------------------------------------------------------ types */

typedef struct Vp6 Vp6;

typedef struct {
    const uint8_t *src;
    size_t   len;
    size_t   pos;
    uint32_t value;
    uint32_t range;
    int      bits;
} Vp6BoolCoder;

typedef struct {
    const uint8_t *src;
    size_t len;
    size_t bitpos;
} Vp6BitReader;

typedef struct {
    int is_intra, is_golden, quant, multistream, use_huffman;
    int version, profile, interlaced, offset;
    int mb_w, mb_h, disp_w, disp_h, scale;
} Vp6Header;

typedef struct {
    uint8_t nz_prob;
    uint8_t sign_prob;
    uint8_t raw_probs[8];
    uint8_t tree_probs[7];
} Vp6MVModel;

typedef struct {
    uint8_t dc_token_probs[3][5];
    uint8_t dc_value_probs[11];
    uint8_t ac_val_probs[3][6][11];
} Vp6CoeffModel;

typedef struct {
    uint16_t codes[12];
    uint8_t  bits[12];
} Vp6Huff;

typedef struct {
    Vp6MVModel    mv_models[2];
    uint8_t       mbtype_probs[3][10][10];
    Vp6CoeffModel coeff_models[2];
    uint8_t       prob_xmitted[3][20];
    int           scan_order[64];
    int           scan[64];
    int           zigzag[64];
    uint8_t       zero_run_probs[2][14];
    Vp6Huff       dc_token_tree[2];
    Vp6Huff       ac_token_tree[2][3][6];
    Vp6Huff       zero_run_tree[2];
} Vp6Models;

typedef struct {
    int     plane;
    uint8_t coeff_cat[4];
    int     last_idx[4];
    uint8_t top_ctx;
    int     ctx_idx;
    int16_t dc_quant;
    int16_t ac_quant;
    int     dc_zero_run[2];
    int     ac_zero_run[2];
    int     mb_x, mb_y;
} Vp6FrameState;

typedef struct {
    int     w[3], h[3];
    uint8_t *pl[3];
} Vp6Frame;

typedef struct {
    int     mb_type;
    int16_t mvx, mvy;
} Vp6MBInfo;

struct Vp6 {
    /* VP6 bitstream parser state (persists between frames) */
    int      vpversion, profile, interlaced, do_pm, loop_mode, autosel_pm;
    uint16_t var_thresh;
    int      mv_thresh, bicubic, filter_alpha;

    int width, height, mb_w, mb_h;
    int disp_w, disp_h;
    Vp6Models models;
    int16_t coeffs[6][64];
    int last_mbt;
    int16_t loop_thr;
    uint8_t ilace_prob;
    int ilace_mb;

    Vp6MBInfo *mb_info;
    Vp6FrameState fs;

    /* DC prediction */
    int16_t *dc_y, *dc_u, *dc_v;
    int16_t ldc_y[2], ldc_u, ldc_v;
    uint8_t *ref_y, *ref_c;
    uint8_t ref_left;
    int y_idx, c_idx;

    int16_t last_dc[3][4];
    uint8_t *top_ctx[4];

    Vp6Frame frames[3];
    Vp6Frame *last, *golden;
    uint8_t mc_buf[16 * 16];
};

/* ------------------------------------------------------------------ bool coder */

static int vp6_bc_init(Vp6BoolCoder *bc, const uint8_t *src, size_t len)
{
    if (len < 3) return -1;
    bc->src = src;
    bc->len = len;
    bc->value = ((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) | ((uint32_t)src[2] << 8) |
                (uint32_t)(len > 3 ? src[3] : 0);
    bc->pos = 4;
    bc->range = 255;
    bc->bits = 8;
    return 0;
}

static int vp6_bc_prob(Vp6BoolCoder *bc, int prob)
{
    uint32_t split;
    int shift = 0;
    while ((bc->range << shift) < 0x80) shift++;
    bc->range <<= shift;
    bc->value <<= shift;
    bc->bits -= shift;
    if (bc->bits <= 0 && bc->pos < bc->len) {
        bc->value |= (uint32_t)bc->src[bc->pos] << (-bc->bits);
        bc->pos++;
        bc->bits += 8;
    }
    split = 1 + (((bc->range - 1) * (uint32_t)prob) >> 8);
    if (bc->value < (split << 24)) {
        bc->range = split;
        return 0;
    }
    bc->range -= split;
    bc->value -= split << 24;
    return 1;
}

static int vp6_bc_bool(Vp6BoolCoder *bc) { return vp6_bc_prob(bc, 128); }

static uint32_t vp6_bc_bits(Vp6BoolCoder *bc, int bits)
{
    uint32_t val = 0;
    int i;
    for (i = 0; i < bits; i++) val = (val << 1) | (uint32_t)vp6_bc_prob(bc, 128);
    return val;
}

static uint8_t vp6_bc_probability(Vp6BoolCoder *bc)
{
    uint32_t val = vp6_bc_bits(bc, 7);
    return val == 0 ? 1 : (uint8_t)(val << 1);
}

static void vp6_bc_skip_bytes(Vp6BoolCoder *bc, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        bc->value <<= 8;
        if (bc->pos < bc->len) bc->value |= bc->src[bc->pos++];
    }
}

static uint8_t vp6_rescale_prob(uint8_t prob, const int16_t *weights, int maxval)
{
    int v = (((int)prob * weights[0] + 128) >> 8) + weights[1];
    if (v > maxval) v = maxval;
    if (v < 1) v = 1;
    return (uint8_t)v;
}

/* ------------------------------------------------------------------ bit reader (MSB first) */

static void vp6_br_init(Vp6BitReader *br, const uint8_t *src, size_t len)
{
    br->src = src;
    br->len = len;
    br->bitpos = 0;
}

static int vp6_br_read(Vp6BitReader *br, int nbits, uint32_t *out)
{
    uint32_t v = 0;
    int i;
    if (nbits == 0) { *out = 0; return 0; }
    if (br->bitpos + (size_t)nbits > br->len * 8) return -1;
    for (i = 0; i < nbits; i++) {
        size_t p = br->bitpos + i;
        v = (v << 1) | ((br->src[p >> 3] >> (7 - (p & 7))) & 1);
    }
    br->bitpos += nbits;
    *out = v;
    return 0;
}

static uint32_t vp6_br_peek16(Vp6BitReader *br)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < 16; i++) {
        size_t p = br->bitpos + i;
        uint32_t b = 0;
        if ((p >> 3) < br->len) b = (br->src[p >> 3] >> (7 - (p & 7))) & 1;
        v = (v << 1) | b;
    }
    return v;
}

static int vp6_br_skip(Vp6BitReader *br, int nbits)
{
    if (br->bitpos + (size_t)nbits > br->len * 8) return -1;
    br->bitpos += nbits;
    return 0;
}

/* ------------------------------------------------------------------ Huffman trees */

typedef struct {
    uint16_t weight;
    int8_t   sym;
    int      ch0, ch1;
} Vp6HuffNode;

static uint8_t vp6_prob2weight(uint8_t a, uint8_t b)
{
    uint8_t w = (uint8_t)(((uint16_t)a * (uint16_t)b) >> 8);
    return w == 0 ? 1 : w;
}

static void vp6_huff_get_codes(Vp6Huff *h, const Vp6HuffNode *nodes, int pos, uint16_t code, uint8_t len)
{
    if (nodes[pos].sym >= 0) {
        h->codes[(int)nodes[pos].sym] = code;
        h->bits[(int)nodes[pos].sym] = len;
    } else {
        vp6_huff_get_codes(h, nodes, nodes[pos].ch0, (uint16_t)(code << 1), (uint8_t)(len + 1));
        vp6_huff_get_codes(h, nodes, nodes[pos].ch1, (uint16_t)((code << 1) | 1), (uint8_t)(len + 1));
    }
}

static void vp6_huff_build(Vp6Huff *h, const uint8_t *weights, int n)
{
    Vp6HuffNode nodes[24];
    int nlen = 0, low = 0, k, i, j, cnt;
    memset(nodes, 0, sizeof(nodes));
    memset(h, 0, sizeof(*h));
    for (k = n - 1; k >= 0; k--) {
        uint16_t weight = weights[k];
        int pos = nlen;
        for (i = 0; i < nlen; i++) {
            if (nodes[i].weight > weight) { pos = i; break; }
        }
        for (j = nlen - 1; j >= pos; j--) nodes[j + 1] = nodes[j];
        nodes[pos].weight = weight;
        nodes[pos].sym = (int8_t)(n - nlen - 1);
        nlen++;
    }
    cnt = nlen - 1;
    for (k = 0; k < cnt; k++) {
        Vp6HuffNode nn;
        int pos;
        nn.weight = (uint16_t)(nodes[low].weight + nodes[low + 1].weight);
        nn.sym = -1;
        nn.ch0 = low;
        nn.ch1 = low + 1;
        low += 2;
        pos = low;
        while (pos < nlen && nodes[pos].weight < nn.weight) pos++;
        for (j = nlen - 1; j >= pos; j--) nodes[j + 1] = nodes[j];
        nodes[pos] = nn;
        nlen++;
    }
    vp6_huff_get_codes(h, nodes, nlen - 1, 0, 0);
    for (i = nlen; i < 12; i++) {
        h->codes[i] = h->codes[0];
        h->bits[i] = h->bits[0];
    }
}

static void vp6_huff_build_codes(Vp6Huff *h, const uint8_t *probs)
{
    uint8_t w[12];
    uint8_t lvroot, tworoot, hlroot, root34, c1root, c34root, c3root, c4root;
#define VP6_NP(x) ((uint8_t)~(x))
    w[11]   = vp6_prob2weight(probs[0], probs[1]);
    w[0]    = vp6_prob2weight(probs[0], VP6_NP(probs[1]));
    w[1]    = vp6_prob2weight(VP6_NP(probs[0]), probs[2]);
    lvroot  = vp6_prob2weight(VP6_NP(probs[0]), VP6_NP(probs[2]));
    tworoot = vp6_prob2weight(lvroot, probs[3]);
    hlroot  = vp6_prob2weight(lvroot, VP6_NP(probs[3]));
    w[2]    = vp6_prob2weight(tworoot, probs[4]);
    root34  = vp6_prob2weight(tworoot, VP6_NP(probs[4]));
    w[3]    = vp6_prob2weight(root34, probs[5]);
    w[4]    = vp6_prob2weight(root34, VP6_NP(probs[5]));
    c1root  = vp6_prob2weight(hlroot, probs[6]);
    c34root = vp6_prob2weight(hlroot, VP6_NP(probs[6]));
    w[5]    = vp6_prob2weight(c1root, probs[7]);
    w[6]    = vp6_prob2weight(c1root, VP6_NP(probs[7]));
    c3root  = vp6_prob2weight(c34root, probs[8]);
    c4root  = vp6_prob2weight(c34root, VP6_NP(probs[8]));
    w[7]    = vp6_prob2weight(c3root, probs[9]);
    w[8]    = vp6_prob2weight(c3root, VP6_NP(probs[9]));
    w[9]    = vp6_prob2weight(c4root, probs[10]);
    w[10]   = vp6_prob2weight(c4root, VP6_NP(probs[10]));
    vp6_huff_build(h, w, 12);
}

static void vp6_huff_build_codes_zero_run(Vp6Huff *h, const uint8_t *probs)
{
    uint8_t w[9];
    uint8_t root, root1, root2;
    root = vp6_prob2weight(probs[0], probs[1]);
    w[0] = vp6_prob2weight(root, probs[2]);
    w[1] = vp6_prob2weight(root, VP6_NP(probs[2]));

    root = vp6_prob2weight(probs[0], VP6_NP(probs[1]));
    w[2] = vp6_prob2weight(root, probs[3]);
    w[3] = vp6_prob2weight(root, VP6_NP(probs[3]));

    root  = vp6_prob2weight(VP6_NP(probs[0]), probs[4]);
    w[8]  = vp6_prob2weight(VP6_NP(probs[0]), VP6_NP(probs[4]));
    root1 = vp6_prob2weight(root, probs[5]);
    root2 = vp6_prob2weight(root, VP6_NP(probs[5]));
    w[4]  = vp6_prob2weight(root1, probs[6]);
    w[5]  = vp6_prob2weight(root1, VP6_NP(probs[6]));
    w[6]  = vp6_prob2weight(root2, probs[7]);
    w[7]  = vp6_prob2weight(root2, VP6_NP(probs[7]));
#undef VP6_NP
    vp6_huff_build(h, w, 9);
}

static int vp6_read_huff(Vp6BitReader *br, const Vp6Huff *h, int *sym)
{
    uint32_t peekval = vp6_br_peek16(br);
    int i;
    for (i = 0; i < 12; i++) {
        int bit = h->bits[i];
        if (bit > 16) continue;
        if ((peekval >> (16 - bit)) == (uint32_t)h->codes[i]) {
            if (vp6_br_skip(br, bit)) return -1;
            *sym = i;
            return 0;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------ frames */

static void vp6_frame_free(Vp6Frame *f)
{
    free(f->pl[0]);
    memset(f, 0, sizeof(*f));
}

static int vp6_frame_alloc(Vp6Frame *f, int w, int h)
{
    size_t ys = (size_t)w * h, cs = (size_t)(w / 2) * (h / 2);
    uint8_t *mem = (uint8_t *)malloc(ys + cs * 2);
    if (!mem) return -1;
    memset(mem, 0, ys + cs * 2);
    f->pl[0] = mem;
    f->pl[1] = mem + ys;
    f->pl[2] = mem + ys + cs;
    f->w[0] = w;      f->h[0] = h;
    f->w[1] = w / 2;  f->h[1] = h / 2;
    f->w[2] = w / 2;  f->h[2] = h / 2;
    return 0;
}

static void vp6_free_state(Vp6 *d)
{
    int i;
    for (i = 0; i < 3; i++) vp6_frame_free(&d->frames[i]);
    free(d->mb_info); d->mb_info = NULL;
    free(d->dc_y); d->dc_y = NULL;
    free(d->dc_u); d->dc_u = NULL;
    free(d->dc_v); d->dc_v = NULL;
    free(d->ref_y); d->ref_y = NULL;
    free(d->ref_c); d->ref_c = NULL;
    for (i = 0; i < 4; i++) { free(d->top_ctx[i]); d->top_ctx[i] = NULL; }
    d->last = d->golden = NULL;
    d->width = d->height = d->mb_w = d->mb_h = 0;
}

static int vp6_set_dimensions(Vp6 *d, int width, int height)
{
    int i, mb_w, mb_h;
    vp6_free_state(d);
    mb_w = (width + 15) >> 4;
    mb_h = (height + 15) >> 4;
    for (i = 0; i < 3; i++)
        if (vp6_frame_alloc(&d->frames[i], mb_w * 16, mb_h * 16)) goto fail;
    d->mb_info = (Vp6MBInfo *)calloc((size_t)mb_w * mb_h, sizeof(Vp6MBInfo));
    d->top_ctx[0] = (uint8_t *)calloc((size_t)mb_w * 2, 1);
    d->top_ctx[1] = (uint8_t *)calloc((size_t)mb_w, 1);
    d->top_ctx[2] = (uint8_t *)calloc((size_t)mb_w, 1);
    d->top_ctx[3] = (uint8_t *)calloc((size_t)mb_w * 2, 1);
    d->dc_y = (int16_t *)calloc((size_t)mb_w * 2 + 2, sizeof(int16_t));
    d->dc_u = (int16_t *)calloc((size_t)mb_w + 2, sizeof(int16_t));
    d->dc_v = (int16_t *)calloc((size_t)mb_w + 2, sizeof(int16_t));
    d->ref_y = (uint8_t *)malloc((size_t)mb_w * 2 + 2);
    d->ref_c = (uint8_t *)malloc((size_t)mb_w + 2);
    if (!d->mb_info || !d->top_ctx[0] || !d->top_ctx[1] || !d->top_ctx[2] || !d->top_ctx[3] ||
        !d->dc_y || !d->dc_u || !d->dc_v || !d->ref_y || !d->ref_c) goto fail;
    memset(d->ref_y, VP6_INVALID_REF, (size_t)mb_w * 2 + 2);
    memset(d->ref_c, VP6_INVALID_REF, (size_t)mb_w + 2);
    d->ref_c[0] = 0;
    d->width = width;
    d->height = height;
    d->mb_w = mb_w;
    d->mb_h = mb_h;
    return 0;
fail:
    vp6_free_state(d);
    return -1;
}

/* ------------------------------------------------------------------ DSP: IDCT and block output */

#define VP6_C1S7 64277
#define VP6_C2S6 60547
#define VP6_C3S5 54491
#define VP6_C4S4 46341
#define VP6_C5S3 36410
#define VP6_C6S2 25080
#define VP6_C7S1 12785

static int32_t vp6_mul16(int32_t a, int32_t b)
{
    return (int32_t)((uint32_t)a * (uint32_t)b) >> 16;
}

/* one 1-D IDCT pass; s04_16 selects the 16-bit wrap of s0+s4 / s0-s4 done on i16 inputs */
static void vp6_idct_step(const int32_t *s, int32_t *d, int32_t bias, int shift, int s04_16)
{
    int32_t t_a, t_b, t_c, t_d, t_a1, t_b1, t_e, t_f, t_g, t_h, t_e1, sp, sm;
    t_a  = vp6_mul16(VP6_C1S7, s[1]) + vp6_mul16(VP6_C7S1, s[7]);
    t_b  = vp6_mul16(VP6_C7S1, s[1]) - vp6_mul16(VP6_C1S7, s[7]);
    t_c  = vp6_mul16(VP6_C3S5, s[3]) + vp6_mul16(VP6_C5S3, s[5]);
    t_d  = vp6_mul16(VP6_C3S5, s[5]) - vp6_mul16(VP6_C5S3, s[3]);
    t_a1 = vp6_mul16(VP6_C4S4, t_a - t_c);
    t_b1 = vp6_mul16(VP6_C4S4, t_b - t_d);
    t_c  = t_a + t_c;
    t_d  = t_b + t_d;
    sp = s[0] + s[4];
    sm = s[0] - s[4];
    if (s04_16) { sp = (int16_t)sp; sm = (int16_t)sm; }
    t_e  = vp6_mul16(VP6_C4S4, sp) + bias;
    t_f  = vp6_mul16(VP6_C4S4, sm) + bias;
    t_g  = vp6_mul16(VP6_C2S6, s[2]) + vp6_mul16(VP6_C6S2, s[6]);
    t_h  = vp6_mul16(VP6_C6S2, s[2]) - vp6_mul16(VP6_C2S6, s[6]);
    t_e1 = t_e  - t_g;
    t_g  = t_e  + t_g;
    t_a  = t_f  + t_a1;
    t_f  = t_f  - t_a1;
    t_b  = t_b1 - t_h;
    t_h  = t_b1 + t_h;
    d[0] = (t_g  + t_c) >> shift;
    d[7] = (t_g  - t_c) >> shift;
    d[1] = (t_a  + t_h) >> shift;
    d[2] = (t_a  - t_h) >> shift;
    d[3] = (t_e1 + t_d) >> shift;
    d[4] = (t_e1 - t_d) >> shift;
    d[5] = (t_f  + t_b) >> shift;
    d[6] = (t_f  - t_b) >> shift;
}

static void vp6_idct(int16_t *coeffs)
{
    int32_t tmp[64], s[8], o[8];
    int i, j;
    for (i = 0; i < 8; i++) {
        for (j = 0; j < 8; j++) s[j] = coeffs[i * 8 + j];
        vp6_idct_step(s, &tmp[i * 8], 0, 0, 1);
    }
    for (i = 0; i < 8; i++) {
        for (j = 0; j < 8; j++) s[j] = tmp[j * 8 + i];
        vp6_idct_step(s, o, 8, 4, 0);
        for (j = 0; j < 8; j++) coeffs[j * 8 + i] = (int16_t)o[j];
    }
}

static void vp6_idct_dc(int16_t *coeffs)
{
    int16_t dc = (int16_t)((vp6_mul16(VP6_C4S4, vp6_mul16(VP6_C4S4, coeffs[0])) + 8) >> 4);
    int i;
    for (i = 0; i < 64; i++) coeffs[i] = dc;
}

static uint8_t vp6_clip8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void vp6_put_block(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], x, y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + by * 8 * stride;
    vp6_idct(coeffs);
    for (y = 0; y < 8; y++, dst += stride)
        for (x = 0; x < 8; x++) dst[x] = vp6_clip8((int16_t)(coeffs[x + y * 8] + 128));
}

static void vp6_put_block_ilace(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], x, y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + ((by & ~1) * 8 + (by & 1)) * stride;
    vp6_idct(coeffs);
    for (y = 0; y < 8; y++, dst += stride * 2)
        for (x = 0; x < 8; x++) dst[x] = vp6_clip8((int16_t)(coeffs[x + y * 8] + 128));
}

static void vp6_put_block_dc(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + by * 8 * stride;
    uint8_t dc;
    vp6_idct_dc(coeffs);
    dc = vp6_clip8((int16_t)(coeffs[0] + 128));
    for (y = 0; y < 8; y++, dst += stride) memset(dst, dc, 8);
}

static void vp6_add_block(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], x, y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + by * 8 * stride;
    vp6_idct(coeffs);
    for (y = 0; y < 8; y++, dst += stride)
        for (x = 0; x < 8; x++) dst[x] = vp6_clip8((int16_t)(coeffs[x + y * 8] + dst[x]));
}

static void vp6_add_block_ilace(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], x, y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + ((by & ~1) * 8 + (by & 1)) * stride;
    vp6_idct(coeffs);
    for (y = 0; y < 8; y++, dst += stride * 2)
        for (x = 0; x < 8; x++) dst[x] = vp6_clip8((int16_t)(coeffs[x + y * 8] + dst[x]));
}

static void vp6_add_block_dc(int16_t *coeffs, int bx, int by, int plane, Vp6Frame *frm)
{
    int stride = frm->w[plane], x, y;
    uint8_t *dst = frm->pl[plane] + bx * 8 + by * 8 * stride;
    int16_t dc;
    vp6_idct_dc(coeffs);
    dc = coeffs[0];
    for (y = 0; y < 8; y++, dst += stride)
        for (x = 0; x < 8; x++) dst[x] = vp6_clip8((int16_t)(dc + dst[x]));
}

static void vp6_loop_filter(uint8_t *data, int off, int step, int stride, int len, int loop_str)
{
    int i;
    for (i = 0; i < len; i++) {
        int a = data[off - step * 2];
        int b = data[off - step];
        int c = data[off];
        int d = data[off + step];
        int diff = ((a - d) + 3 * (c - b) + 4) >> 3;
        int ad = diff < 0 ? -diff : diff;
        if (ad >= 2 * loop_str) {
            diff = 0;
        } else if (ad >= loop_str) {
            if (diff < 0) diff = -diff - 2 * loop_str;
            else          diff = -diff + 2 * loop_str;
        }
        if (diff != 0) {
            data[off - step] = vp6_clip8(b + diff);
            data[off]        = vp6_clip8(c - diff);
        }
        off += stride;
    }
}

/* ------------------------------------------------------------------ motion compensation */

static void vp6_edge_emu(const Vp6Frame *src, int xpos, int ypos, int bw, int bh,
                         uint8_t *dst, int dstride, int comp)
{
    int w = src->w[comp], h = src->h[comp], stride = src->w[comp], x, y;
    const uint8_t *fb = src->pl[comp];
    for (y = 0; y < bh; y++) {
        int srcy = y + ypos;
        if (srcy < 0) srcy = 0;
        else if (srcy >= h) srcy = h - 1;
        for (x = 0; x < bw; x++) {
            int srcx = x + xpos;
            if (srcx < 0) srcx = 0;
            else if (srcx >= w) srcx = w - 1;
            dst[x + y * dstride] = fb[srcx + srcy * stride];
        }
    }
}

static void vp6_get_block(uint8_t *dst, int dstride, const Vp6Frame *src, int comp,
                          int dx, int dy, int mv_x, int mv_y)
{
    int w = src->w[comp], h = src->h[comp];
    int sx = dx + mv_x, sy = dy + mv_y, y;
    if ((sx - 2 < 0) || (sx + 8 + 2 > w) || (sy - 2 < 0) || (sy + 8 + 2 > h)) {
        vp6_edge_emu(src, sx - 2, sy - 2, 12, 12, dst, dstride, comp);
    } else {
        const uint8_t *s = src->pl[comp] + (sx - 2) + (sy - 2) * w;
        for (y = 0; y < 12; y++) memcpy(dst + y * dstride, s + y * w, 12);
    }
}

static uint16_t vp6_calc_variance(const uint8_t *src, int stride)
{
    uint32_t sum = 0, ssum = 0;
    int x, y;
    for (y = 0; y < 4; y++) {
        const uint8_t *line = src + y * stride * 2;
        for (x = 0; x < 8; x += 2) {
            uint32_t pix = line[x];
            sum += pix;
            ssum += pix * pix;
        }
    }
    return (uint16_t)((ssum * 16 - sum * sum) >> 8);
}

#define VP6_BILIN(a, b, c) ((uint8_t)(((unsigned)(a) * (8 - (c)) + (unsigned)(b) * (c) + 4) >> 3))

static uint8_t vp6_bicubic_px(const uint8_t *src, int off, int step, const int16_t *c)
{
    int v = ((int)src[off - step] * c[0] + (int)src[off] * c[1] +
             (int)src[off + step] * c[2] + (int)src[off + step * 2] * c[3] + 64) >> 7;
    return vp6_clip8(v);
}

static void vp6_mc_bilinear(uint8_t *dst, int dstride, const uint8_t *src, int soff, int sstride, int mx, int my)
{
    int i, y;
    if (my == 0) {
        for (y = 0; y < 8; y++, dst += dstride, soff += sstride)
            for (i = 0; i < 8; i++) dst[i] = VP6_BILIN(src[soff + i], src[soff + i + 1], mx);
    } else if (mx == 0) {
        for (y = 0; y < 8; y++, dst += dstride, soff += sstride)
            for (i = 0; i < 8; i++) dst[i] = VP6_BILIN(src[soff + i], src[soff + i + sstride], my);
    } else {
        uint8_t tmp[8];
        for (i = 0; i < 8; i++) tmp[i] = VP6_BILIN(src[soff + i], src[soff + i + 1], mx);
        soff += sstride;
        for (y = 0; y < 8; y++, dst += dstride, soff += sstride) {
            for (i = 0; i < 8; i++) {
                uint8_t cur = VP6_BILIN(src[soff + i], src[soff + i + 1], mx);
                dst[i] = VP6_BILIN(tmp[i], cur, my);
                tmp[i] = cur;
            }
        }
    }
}

static void vp6_mc_bicubic(uint8_t *dst, int dstride, const uint8_t *src, int soff, int sstride,
                           const int16_t *coeffs_w, const int16_t *coeffs_h)
{
    int i, y;
    if (coeffs_h[1] == 128) {
        for (y = 0; y < 8; y++, dst += dstride, soff += sstride)
            for (i = 0; i < 8; i++) dst[i] = vp6_bicubic_px(src, soff + i, 1, coeffs_w);
    } else if (coeffs_w[1] == 128) {
        for (y = 0; y < 8; y++, dst += dstride, soff += sstride)
            for (i = 0; i < 8; i++) dst[i] = vp6_bicubic_px(src, soff + i, sstride, coeffs_h);
    } else {
        uint8_t buf[16 * 11];
        int boff;
        memset(buf, 0, sizeof(buf));
        soff -= sstride;
        for (y = 0; y < 11; y++, soff += sstride)
            for (i = 0; i < 8; i++) buf[y * 16 + i] = vp6_bicubic_px(src, soff + i, 1, coeffs_w);
        boff = 16;
        for (y = 0; y < 8; y++, dst += dstride, boff += 16)
            for (i = 0; i < 8; i++) dst[i] = vp6_bicubic_px(buf, boff + i, 16, coeffs_h);
    }
}

static void vp6_mc_block(Vp6 *d, Vp6Frame *dst, const Vp6Frame *src, int plane, int x, int y,
                         int16_t mvx, int16_t mvy, int loop_str)
{
    int is_luma = (plane != 1) && (plane != 2);
    int sx, sy, mx, my, msx, msy, copy_mode, bicubic, dstride;
    uint8_t *tmp = d->mc_buf, *dbuf;
    if (is_luma) {
        sx = mvx >> 2; sy = mvy >> 2; mx = (mvx & 3) << 1; my = (mvy & 3) << 1; msx = mvx / 4; msy = mvy / 4;
    } else {
        sx = mvx >> 3; sy = mvy >> 3; mx = mvx & 7; my = mvy & 7; msx = mvx / 8; msy = mvy / 8;
    }
    vp6_get_block(tmp, 16, src, plane, x, y, sx, sy);
    if ((msx & 7) != 0) {
        int foff = 8 - (sx & 7);
        vp6_loop_filter(tmp, 2 + foff, 1, 16, 12, loop_str);
    }
    if ((msy & 7) != 0) {
        int foff = 8 - (sy & 7);
        vp6_loop_filter(tmp, (2 + foff) * 16, 16, 1, 12, loop_str);
    }
    copy_mode = (mx == 0) && (my == 0);
    bicubic = !copy_mode && is_luma && d->bicubic;
    if (is_luma && !copy_mode && (d->profile == VP6_ADVANCED_PROFILE)) {
        if (!d->autosel_pm) {
            bicubic = 1;
        } else {
            int mv_limit = 1 << (d->mv_thresh + 1);
            int ax = mvx < 0 ? -mvx : mvx, ay = mvy < 0 ? -mvy : mvy;
            if (ax <= mv_limit && ay <= mv_limit) {
                int var_off = 16 * 2 + 2;
                if (mvx < 0) var_off += 1;
                if (mvy < 0) var_off += 16;
                if (vp6_calc_variance(tmp + var_off, 16) >= d->var_thresh) bicubic = 1;
            }
        }
    }
    dstride = dst->w[plane];
    dbuf = dst->pl[plane] + x + y * dstride;
    if (copy_mode) {
        int r;
        for (r = 0; r < 8; r++) memcpy(dbuf + r * dstride, tmp + (2 + r) * 16 + 2, 8);
    } else if (bicubic) {
        vp6_mc_bicubic(dbuf, dstride, tmp, 16 * 2 + 2, 16,
                       vp6_bicubic_coeffs[d->filter_alpha][mx], vp6_bicubic_coeffs[d->filter_alpha][my]);
    } else {
        vp6_mc_bilinear(dbuf, dstride, tmp, 16 * 2 + 2, 16, mx, my);
    }
}

/* ------------------------------------------------------------------ header and models */

static int vp6_parse_header(Vp6 *d, Vp6BoolCoder *bc, Vp6Header *hdr)
{
    Vp6BitReader br;
    uint32_t v;
    memset(hdr, 0, sizeof(*hdr));
    vp6_br_init(&br, bc->src, bc->len);

#define VP6_RD(n) do { if (vp6_br_read(&br, (n), &v)) return -1; } while (0)
    VP6_RD(1); hdr->is_intra = !v;
    hdr->is_golden = hdr->is_intra;
    VP6_RD(6); hdr->quant = (int)v;
    VP6_RD(1); hdr->multistream = (int)v;
    if (hdr->is_intra) {
        VP6_RD(5); hdr->version = (int)v;
        if (hdr->version < VP6_VERSION_VP60 || hdr->version > VP6_VERSION_VP62) return -1;
        VP6_RD(2); hdr->profile = (int)v;
        if (hdr->profile != VP6_SIMPLE_PROFILE && hdr->profile != VP6_ADVANCED_PROFILE) return -1;
        VP6_RD(1); hdr->interlaced = (int)v;
    } else {
        hdr->version = d->vpversion;
        hdr->profile = d->profile;
        hdr->interlaced = d->interlaced;
    }
    if (hdr->multistream || hdr->profile == VP6_SIMPLE_PROFILE) {
        VP6_RD(16); hdr->offset = (int)v;
        if (!(hdr->offset > (hdr->is_intra ? 6 : 2))) return -1;
        hdr->multistream = 1;
    }
#undef VP6_RD
    vp6_bc_skip_bytes(bc, br.bitpos >> 3);
    d->loop_mode = 0;
    if (hdr->is_intra) {
        hdr->mb_h   = (int)vp6_bc_bits(bc, 8);
        hdr->mb_w   = (int)vp6_bc_bits(bc, 8);
        hdr->disp_h = (int)vp6_bc_bits(bc, 8);
        hdr->disp_w = (int)vp6_bc_bits(bc, 8);
        if (hdr->mb_h == 0 || hdr->mb_w == 0) return -1;
        hdr->scale  = (int)vp6_bc_bits(bc, 2);
    } else {
        hdr->is_golden = vp6_bc_bool(bc);
        if (hdr->profile == VP6_ADVANCED_PROFILE) {
            d->loop_mode = vp6_bc_bool(bc);
            if (d->loop_mode != 0) {
                d->loop_mode += vp6_bc_bool(bc);
                if (d->loop_mode > 1) return -1;
            }
            if (hdr->version == VP6_VERSION_VP62) d->do_pm = vp6_bc_bool(bc);
        }
    }
    if (hdr->profile == VP6_ADVANCED_PROFILE && (hdr->is_intra || d->do_pm)) {
        d->autosel_pm = vp6_bc_bool(bc);
        if (d->autosel_pm) {
            d->var_thresh = (uint16_t)vp6_bc_bits(bc, 5);
            if (hdr->version != VP6_VERSION_VP62) d->var_thresh = (uint16_t)(d->var_thresh << 5);
            d->mv_thresh = (int)vp6_bc_bits(bc, 3);
        } else {
            d->bicubic = vp6_bc_bool(bc);
        }
        if (hdr->version == VP6_VERSION_VP62) d->filter_alpha = (int)vp6_bc_bits(bc, 4);
        else d->filter_alpha = 16;
    }
    hdr->use_huffman = vp6_bc_bool(bc);

    d->vpversion  = hdr->version;
    d->profile    = hdr->profile;
    d->interlaced = hdr->interlaced;
    return 0;
}

static void vp6_reset_scan(Vp6Models *m, int interlaced)
{
    int i;
    memcpy(m->scan_order, interlaced ? vp6_interlaced_scan_order : vp6_default_scan_order, sizeof(m->scan_order));
    for (i = 0; i < 64; i++) m->scan[i] = i;
    memcpy(m->zigzag, vp6_zigzag_tab, sizeof(m->zigzag));
}

static void vp6_update_scan(Vp6Models *m)
{
    int idx = 1, band, i;
    for (band = 0; band < 16; band++)
        for (i = 1; i < 64; i++)
            if (m->scan_order[i] == band) m->scan[idx++] = i;
    for (i = 1; i < 64; i++) m->zigzag[i] = vp6_zigzag_tab[m->scan[i]];
}

static void vp6_reset_models(Vp6 *d)
{
    int i;
    for (i = 0; i < 2; i++) {
        Vp6MVModel *mdl = &d->models.mv_models[i];
        mdl->nz_prob = vp6_nz_probs[i];
        mdl->sign_prob = 128;
        memcpy(mdl->raw_probs, vp6_raw_probs[i], 8);
        memcpy(mdl->tree_probs, vp6_tree_probs[i], 7);
    }
    memcpy(d->models.zero_run_probs, vp6_zero_run_probs, sizeof(vp6_zero_run_probs));
    vp6_reset_scan(&d->models, d->interlaced);
}

static void vp6_decode_mv_models(Vp6BoolCoder *bc, Vp6MVModel *models)
{
    int comp, i;
    for (comp = 0; comp < 2; comp++) {
        if (vp6_bc_prob(bc, vp6_has_nz_prob[comp])) models[comp].nz_prob = vp6_bc_probability(bc);
        if (vp6_bc_prob(bc, vp6_has_sign_prob[comp])) models[comp].sign_prob = vp6_bc_probability(bc);
    }
    for (comp = 0; comp < 2; comp++)
        for (i = 0; i < 7; i++)
            if (vp6_bc_prob(bc, vp6_has_tree_prob[comp][i])) models[comp].tree_probs[i] = vp6_bc_probability(bc);
    for (comp = 0; comp < 2; comp++)
        for (i = 0; i < 8; i++)
            if (vp6_bc_prob(bc, vp6_has_raw_prob[comp][i])) models[comp].raw_probs[i] = vp6_bc_probability(bc);
}

static void vp6_decode_coeff_models(Vp6 *d, Vp6BoolCoder *bc, int is_intra)
{
    Vp6Models *m = &d->models;
    uint8_t def_prob[11];
    int plane, i, k, comp, ctype, group;
    memset(def_prob, 128, sizeof(def_prob));
    for (plane = 0; plane < 2; plane++) {
        for (i = 0; i < 11; i++) {
            if (vp6_bc_prob(bc, vp6_has_coef_probs[plane][i])) {
                def_prob[i] = vp6_bc_probability(bc);
                m->coeff_models[plane].dc_value_probs[i] = def_prob[i];
            } else if (is_intra) {
                m->coeff_models[plane].dc_value_probs[i] = def_prob[i];
            }
        }
    }
    if (vp6_bc_bool(bc)) {
        for (i = 1; i < 64; i++)
            if (vp6_bc_prob(bc, vp6_has_scan_upd_probs[i])) m->scan_order[i] = (int)vp6_bc_bits(bc, 4);
        vp6_update_scan(m);
    } else {
        vp6_reset_scan(m, d->interlaced);
    }
    for (comp = 0; comp < 2; comp++)
        for (i = 0; i < 14; i++)
            if (vp6_bc_prob(bc, vp6_has_zero_run_probs[comp][i])) m->zero_run_probs[comp][i] = vp6_bc_probability(bc);
    for (ctype = 0; ctype < 3; ctype++)
        for (plane = 0; plane < 2; plane++)
            for (group = 0; group < 6; group++)
                for (i = 0; i < 11; i++) {
                    if (vp6_bc_prob(bc, vp6_ac_probs[ctype][plane][group][i])) {
                        def_prob[i] = vp6_bc_probability(bc);
                        m->coeff_models[plane].ac_val_probs[ctype][group][i] = def_prob[i];
                    } else if (is_intra) {
                        m->coeff_models[plane].ac_val_probs[ctype][group][i] = def_prob[i];
                    }
                }
    for (plane = 0; plane < 2; plane++) {
        Vp6CoeffModel *mdl = &m->coeff_models[plane];
        for (i = 0; i < 3; i++)
            for (k = 0; k < 5; k++)
                mdl->dc_token_probs[i][k] = vp6_rescale_prob(mdl->dc_value_probs[k], vp6_dc_weights[k][i], 255);
    }
}

static uint8_t vp6_rescale_mb_mode_prob(uint32_t prob, uint32_t total)
{
    return (uint8_t)(255 * prob / (1 + total));
}

static int vp6_decode_mode_prob_models(Vp6 *d, Vp6BoolCoder *bc)
{
    int ctx, i, set, mode;
    for (ctx = 0; ctx < 3; ctx++) {
        if (vp6_bc_prob(bc, 174)) {
            int idx = (int)vp6_bc_bits(bc, 4);
            for (i = 0; i < 20; i++) d->models.prob_xmitted[ctx][i ^ 1] = vp6_mode_vq[ctx][idx][i];
        }
        if (vp6_bc_prob(bc, 254)) {
            for (set = 0; set < 20; set++) {
                if (vp6_bc_prob(bc, 205)) {
                    int sign = vp6_bc_bool(bc);
                    uint32_t diff;
                    uint8_t *p = &d->models.prob_xmitted[ctx][set ^ 1];
                    if (!vp6_bc_prob(bc, 171)) {
                        diff = !vp6_bc_prob(bc, 83) ? 2 : 1;
                    } else if (!vp6_bc_prob(bc, 199)) {
                        if (!vp6_bc_prob(bc, 140)) {
                            if (!vp6_bc_prob(bc, 125)) diff = !vp6_bc_prob(bc, 104) ? 6 : 5;
                            else diff = 4;
                        } else {
                            diff = 3;
                        }
                    } else {
                        diff = vp6_bc_bits(bc, 7);
                    }
                    diff *= 4;
                    if (diff >= 256) return -1;
                    if (!sign) {
                        if (*p > 255 - diff) return -1;
                        *p = (uint8_t)(*p + diff);
                    } else {
                        if (*p < diff) return -1;
                        *p = (uint8_t)(*p - diff);
                    }
                }
            }
        }
    }
    for (ctx = 0; ctx < 3; ctx++) {
        const uint8_t *px = d->models.prob_xmitted[ctx];
        for (mode = 0; mode < 10; mode++) {
            uint8_t *probs = d->models.mbtype_probs[ctx][mode];
            uint32_t cnt[10], total = 0, sum, inter_mv0, inter_mv1, gold_mv0, gold_mv1, mix;
            memset(cnt, 0, sizeof(cnt));
            for (i = 0; i < 10; i++) {
                if (i == mode) continue;
                cnt[i] = 100 * (uint32_t)px[i * 2];
                total += cnt[i];
            }
            sum = (uint32_t)px[mode * 2] + px[mode * 2 + 1];
            probs[9] = (uint8_t)(255 - vp6_rescale_mb_mode_prob(px[mode * 2 + 1], sum));
            inter_mv0 = cnt[0] + cnt[2];
            inter_mv1 = cnt[3] + cnt[4];
            gold_mv0 = cnt[5] + cnt[6];
            gold_mv1 = cnt[8] + cnt[9];
            mix = cnt[1] + cnt[7];
            probs[0] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(inter_mv0 + inter_mv1, total));
            probs[1] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(inter_mv0, inter_mv0 + inter_mv1));
            probs[2] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(mix, mix + gold_mv0 + gold_mv1));
            probs[3] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(cnt[0], inter_mv0));
            probs[4] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(cnt[3], inter_mv1));
            probs[5] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(cnt[1], mix));
            probs[6] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(gold_mv0, gold_mv0 + gold_mv1));
            probs[7] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(cnt[5], gold_mv0));
            probs[8] = (uint8_t)(1 + vp6_rescale_mb_mode_prob(cnt[8], gold_mv1));
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ coefficient decoding */

static int vp6_decode_token_bc(Vp6BoolCoder *bc, const uint8_t *probs, int prob34, int is_dc, int has_nnz)
{
    if (has_nnz && !vp6_bc_prob(bc, probs[0])) {
        if (is_dc || vp6_bc_prob(bc, probs[1])) return 0;
        return VP6_TOKEN_EOB;
    }
    if (!vp6_bc_prob(bc, probs[2])) return 1;
    if (!vp6_bc_prob(bc, probs[3])) {
        if (!vp6_bc_prob(bc, probs[4])) return 2;
        return !vp6_bc_prob(bc, prob34) ? 3 : 4;
    }
    return VP6_TOKEN_LARGE;
}

static int16_t vp6_expand_token_bc(Vp6BoolCoder *bc, const uint8_t *val_probs, int token)
{
    int sign = 0;
    int16_t level;
    if (token < VP6_TOKEN_LARGE) {
        if (token != 0) sign = vp6_bc_bool(bc);
        level = (int16_t)token;
    } else {
        int cat, i;
        int16_t add = 0;
        if (!vp6_bc_prob(bc, val_probs[6])) {
            cat = !vp6_bc_prob(bc, val_probs[7]) ? 0 : 1;
        } else if (!vp6_bc_prob(bc, val_probs[8])) {
            cat = !vp6_bc_prob(bc, val_probs[9]) ? 2 : 3;
        } else {
            cat = !vp6_bc_prob(bc, val_probs[10]) ? 4 : 5;
        }
        for (i = 0; i < 12; i++) {
            int prob = vp6_coef_add_probs[cat][i];
            if (prob == 128) break;
            add = (int16_t)((add << 1) | vp6_bc_prob(bc, prob));
        }
        sign = vp6_bc_bool(bc);
        level = (int16_t)(vp6_coef_base[cat] + add);
    }
    return sign ? (int16_t)-level : level;
}

static int vp6_decode_zero_run_bc(Vp6BoolCoder *bc, const uint8_t *probs)
{
    int val, nval, i;
    if (!vp6_bc_prob(bc, probs[0])) {
        if (!vp6_bc_prob(bc, probs[1])) val = !vp6_bc_prob(bc, probs[2]) ? 0 : 1;
        else val = !vp6_bc_prob(bc, probs[3]) ? 2 : 3;
    } else if (!vp6_bc_prob(bc, probs[4])) {
        if (!vp6_bc_prob(bc, probs[5])) val = !vp6_bc_prob(bc, probs[6]) ? 4 : 5;
        else val = !vp6_bc_prob(bc, probs[7]) ? 6 : 7;
    } else {
        val = 42;
    }
    if (val != 42) return val;
    nval = 8;
    for (i = 0; i < 6; i++) nval += vp6_bc_prob(bc, probs[i + 8]) << i;
    return nval;
}

static int vp6_decode_block(Vp6 *d, Vp6BoolCoder *bc, int16_t *coeffs, const Vp6CoeffModel *model)
{
    Vp6FrameState *fs = &d->fs;
    int left_ctx = fs->coeff_cat[fs->ctx_idx];
    int top_ctx = fs->top_ctx;
    int dc_mode = top_ctx + left_ctx;
    int token = vp6_decode_token_bc(bc, model->dc_token_probs[dc_mode], model->dc_value_probs[5], 1, 1);
    int16_t val = vp6_expand_token_bc(bc, model->dc_value_probs, token);
    int idx = 1;
    int16_t last_val = val;
    coeffs[0] = val;
    fs->last_idx[fs->ctx_idx] = 0;
    while (idx < 64) {
        int ac_band = vp6_idx_to_ac_band[idx];
        int lv = last_val < 0 ? -last_val : last_val;
        int ac_mode = lv < 2 ? lv : 2;
        int has_nnz = (idx == 1) || (last_val != 0);
        const uint8_t *probs = model->ac_val_probs[ac_mode][ac_band];
        token = vp6_decode_token_bc(bc, probs, probs[5], 0, has_nnz);
        if (token == VP6_TOKEN_EOB) break;
        val = vp6_expand_token_bc(bc, probs, token);
        coeffs[d->models.zigzag[idx]] = (int16_t)((uint16_t)val * (uint16_t)fs->ac_quant);
        idx++;
        last_val = val;
        if (val == 0) {
            idx += vp6_decode_zero_run_bc(bc, d->models.zero_run_probs[idx >= 7 ? 1 : 0]);
            if (idx > 64) return -1;
        }
    }
    fs->coeff_cat[fs->ctx_idx] = coeffs[0] != 0 ? 1 : 0;
    fs->top_ctx = fs->coeff_cat[fs->ctx_idx];
    fs->last_idx[fs->ctx_idx] = idx;
    return 0;
}

static int vp6_decode_token_huff(Vp6BitReader *br, const Vp6Huff *huff, int16_t *val, int *eob)
{
    int tok;
    uint32_t b;
    *eob = 0;
    if (vp6_read_huff(br, huff, &tok)) return -1;
    if (tok == 0) {
        *val = 0;
    } else if (tok <= 4) {
        if (vp6_br_read(br, 1, &b)) return -1;
        *val = (int16_t)(b ? -tok : tok);
    } else if (tok <= 10) {
        int base = tok - 5;
        uint32_t add_bits;
        int16_t v;
        if (vp6_br_read(br, vp6_coef_add_bits[base], &add_bits)) return -1;
        v = (int16_t)(vp6_coef_base[base] + (int16_t)add_bits);
        if (vp6_br_read(br, 1, &b)) return -1;
        *val = b ? (int16_t)-v : v;
    } else {
        *val = 0;
        *eob = 1;
    }
    return 0;
}

static int vp6_decode_eob_run_huff(Vp6BitReader *br, int *run)
{
    uint32_t v, b;
    if (vp6_br_read(br, 2, &v)) return -1;
    switch (v) {
    case 0: *run = 0; return 0;
    case 1: *run = 1; return 0;
    case 2:
        if (vp6_br_read(br, 2, &v)) return -1;
        *run = (int)v + 2;
        return 0;
    default:
        if (vp6_br_read(br, 1, &b)) return -1;
        if (b) {
            if (vp6_br_read(br, 6, &v)) return -1;
            *run = (int)v + 10;
        } else {
            if (vp6_br_read(br, 2, &v)) return -1;
            *run = (int)v + 6;
        }
        return 0;
    }
}

static int vp6_decode_zero_run_huff(Vp6BitReader *br, const Vp6Huff *huff, int *run)
{
    int val;
    uint32_t v;
    if (vp6_read_huff(br, huff, &val)) return -1;
    if (val < 8) { *run = val; return 0; }
    if (vp6_br_read(br, 6, &v)) return -1;
    *run = (int)v + 8;
    return 0;
}

static int vp6_decode_block_huff(Vp6 *d, Vp6BitReader *br, int16_t *coeffs)
{
    Vp6FrameState *fs = &d->fs;
    Vp6Models *m = &d->models;
    int plane = (fs->plane == 0 || fs->plane == 3) ? 0 : 1;
    int16_t last_val, val;
    int eob, idx;

    if (fs->dc_zero_run[plane] == 0) {
        if (vp6_decode_token_huff(br, &m->dc_token_tree[plane], &val, &eob)) return -1;
        if (eob) return 0;
        last_val = val;
        coeffs[0] = val;
        if (val == 0) {
            if (vp6_decode_eob_run_huff(br, &fs->dc_zero_run[plane])) return -1;
        }
    } else {
        last_val = 0;
        fs->dc_zero_run[plane]--;
    }

    if (fs->ac_zero_run[plane] > 0) {
        fs->ac_zero_run[plane]--;
        fs->last_idx[fs->ctx_idx] = 0;
        return 0;
    }

    idx = 1;
    while (idx < 64) {
        int ac_band = vp6_idx_to_ac_band[idx] < 3 ? vp6_idx_to_ac_band[idx] : 3;
        int lv = last_val < 0 ? -last_val : last_val;
        int ac_mode = lv < 2 ? lv : 2;
        if (vp6_decode_token_huff(br, &m->ac_token_tree[plane][ac_mode][ac_band], &val, &eob)) return -1;
        if (eob) {
            if (idx == 1) {
                if (vp6_decode_eob_run_huff(br, &fs->ac_zero_run[plane])) return -1;
            }
            break;
        }
        coeffs[m->zigzag[idx]] = (int16_t)((uint16_t)val * (uint16_t)fs->ac_quant);
        idx++;
        last_val = val;
        if (val == 0) {
            int run;
            if (vp6_decode_zero_run_huff(br, &m->zero_run_tree[idx >= 7 ? 1 : 0], &run)) return -1;
            idx += run;
            if (idx > 64) return -1;
        }
    }
    fs->last_idx[fs->ctx_idx] = idx;
    return 0;
}

/* ------------------------------------------------------------------ macroblocks */

static int vp6_mb_ref_id(int t)
{
    switch (t) {
    case VP6_MB_INTRA: return 0;
    case VP6_MB_INTER_NOMV: case VP6_MB_INTER_MV: case VP6_MB_INTER_NEAREST:
    case VP6_MB_INTER_NEAR: case VP6_MB_INTER_FOURMV: return VP6_REF_INTER;
    default: return VP6_REF_GOLDEN;
    }
}

static int vp6_map_mb_type(int t)
{
    switch (t) {
    case VP6_MB_INTER_NOMV:     return 0;
    case VP6_MB_INTRA:          return 1;
    case VP6_MB_INTER_MV:       return 2;
    case VP6_MB_INTER_NEAREST:  return 3;
    case VP6_MB_INTER_NEAR:     return 4;
    case VP6_MB_GOLDEN_NOMV:    return 5;
    case VP6_MB_GOLDEN_MV:      return 6;
    case VP6_MB_INTER_FOURMV:   return 7;
    case VP6_MB_GOLDEN_NEAREST: return 8;
    default:                    return 9;
    }
}

static int16_t vp6_decode_mv_comp(Vp6BoolCoder *bc, const Vp6MVModel *model)
{
    int16_t val;
    if (!vp6_bc_prob(bc, model->nz_prob)) {
        const uint8_t *t = model->tree_probs;
        if (!vp6_bc_prob(bc, t[0])) {
            if (!vp6_bc_prob(bc, t[1])) val = !vp6_bc_prob(bc, t[2]) ? 0 : 1;
            else val = !vp6_bc_prob(bc, t[3]) ? 2 : 3;
        } else {
            if (!vp6_bc_prob(bc, t[4])) val = !vp6_bc_prob(bc, t[5]) ? 4 : 5;
            else val = !vp6_bc_prob(bc, t[6]) ? 6 : 7;
        }
    } else {
        int raw = 0, i;
        for (i = 0; i < 7; i++) {
            int ord = vp6_long_vector_order[i];
            raw |= vp6_bc_prob(bc, model->raw_probs[ord]) << ord;
        }
        if (raw & 0xF0) raw |= vp6_bc_prob(bc, model->raw_probs[3]) << 3;
        else raw |= 1 << 3;
        val = (int16_t)raw;
    }
    if (val != 0 && vp6_bc_prob(bc, model->sign_prob)) return (int16_t)-val;
    return val;
}

static void vp6_find_mv_pred(Vp6 *d, int ref_id, int *num, int16_t *nearest, int16_t *near_, int16_t *pred)
{
    static const int8_t cand_pos[12][2] = {
        { -1,  0 }, {  0, -1 },
        { -1, -1 }, { -1,  1 },
        { -2,  0 }, {  0, -2 },
        { -1, -2 }, { -2, -1 },
        { -2,  1 }, { -1,  2 },
        { -2, -2 }, { -2,  2 }
    };
    int num_mv = 0, i;
    nearest[0] = nearest[1] = near_[0] = near_[1] = pred[0] = pred[1] = 0;
    for (i = 0; i < 12; i++) {
        int cx = d->fs.mb_x + cand_pos[i][1];
        int cy = d->fs.mb_y + cand_pos[i][0];
        const Vp6MBInfo *mi;
        if (cx < 0 || cy < 0 || cx >= d->mb_w || cy >= d->mb_h) continue;
        mi = &d->mb_info[cx + cy * d->mb_w];
        if (vp6_mb_ref_id(mi->mb_type) != ref_id || (mi->mvx == 0 && mi->mvy == 0)) continue;
        if (num_mv == 0) {
            nearest[0] = mi->mvx; nearest[1] = mi->mvy;
            num_mv++;
            if (i < 2) { pred[0] = mi->mvx; pred[1] = mi->mvy; }
        } else if (mi->mvx != nearest[0] || mi->mvy != nearest[1]) {
            near_[0] = mi->mvx; near_[1] = mi->mvy;
            num_mv++;
            break;
        }
    }
    *num = num_mv;
}

static int vp6_decode_mb_type(Vp6 *d, Vp6BoolCoder *bc, int ctx)
{
    const uint8_t *p = d->models.mbtype_probs[ctx][vp6_map_mb_type(d->last_mbt)];
    if (!vp6_bc_prob(bc, p[9])) {
        int t;
        if (!vp6_bc_prob(bc, p[0])) {
            if (!vp6_bc_prob(bc, p[1]))
                t = !vp6_bc_prob(bc, p[3]) ? VP6_MB_INTER_NOMV : VP6_MB_INTER_MV;
            else
                t = !vp6_bc_prob(bc, p[4]) ? VP6_MB_INTER_NEAREST : VP6_MB_INTER_NEAR;
        } else {
            if (!vp6_bc_prob(bc, p[2])) {
                t = !vp6_bc_prob(bc, p[5]) ? VP6_MB_INTRA : VP6_MB_INTER_FOURMV;
            } else if (!vp6_bc_prob(bc, p[6])) {
                t = !vp6_bc_prob(bc, p[7]) ? VP6_MB_GOLDEN_NOMV : VP6_MB_GOLDEN_MV;
            } else {
                t = !vp6_bc_prob(bc, p[8]) ? VP6_MB_GOLDEN_NEAREST : VP6_MB_GOLDEN_NEAR;
            }
        }
        d->last_mbt = t;
    }
    return d->last_mbt;
}

static void vp6_predict_dc(Vp6 *d, int mb_type, int blk_no)
{
    int is_luma = blk_no < 4;
    int plane, dc_idx, count = 0;
    int16_t *dcs, dc_pred = 0, dc;
    uint8_t *dc_ref;
    int ref_id = vp6_mb_ref_id(mb_type);
    int has_left_blk = is_luma && ((blk_no & 1) == 1);
    int16_t *c = d->coeffs[blk_no];

    if (blk_no == 4)      { plane = 1; dcs = d->dc_u; }
    else if (blk_no == 5) { plane = 2; dcs = d->dc_v; }
    else                  { plane = 0; dcs = d->dc_y; }
    if (is_luma) { dc_ref = d->ref_y; dc_idx = d->y_idx + (blk_no & 1); }
    else         { dc_ref = d->ref_c; dc_idx = d->c_idx; }

    if (has_left_blk || d->ref_left == ref_id) {
        int16_t l;
        switch (blk_no) {
        case 0: case 1: l = d->ldc_y[0]; break;
        case 2: case 3: l = d->ldc_y[1]; break;
        case 4:         l = d->ldc_u; break;
        default:        l = d->ldc_v; break;
        }
        dc_pred = (int16_t)(dc_pred + l);
        count++;
    }
    if (dc_ref[dc_idx] == ref_id) {
        dc_pred = (int16_t)(dc_pred + dcs[dc_idx]);
        count++;
    }
    if (count == 0) dc_pred = d->last_dc[ref_id][plane];
    else if (count == 2) dc_pred = (int16_t)(dc_pred / 2);
    c[0] = (int16_t)(c[0] + dc_pred);

    dc = c[0];
    if (blk_no != 4) dc_ref[dc_idx] = (uint8_t)ref_id; /* top reference updated only for the second chroma component */
    switch (blk_no) {
    case 0: case 1: d->ldc_y[0] = dc; break;
    case 2: case 3: d->ldc_y[1] = dc; break;
    case 4:         d->ldc_u = dc; break;
    default:        d->ldc_v = dc; d->ref_left = (uint8_t)ref_id; break;
    }
    dcs[dc_idx] = dc;
    d->last_dc[ref_id][plane] = dc;
    c[0] = (int16_t)((uint16_t)c[0] * (uint16_t)d->fs.dc_quant);
}

static void vp6_do_mc(Vp6 *d, Vp6Frame *frm, int mb_type, int16_t mvx, int16_t mvy)
{
    int x = d->fs.mb_x * 16, y = d->fs.mb_y * 16;
    const Vp6Frame *src = vp6_mb_ref_id(mb_type) == VP6_REF_INTER ? d->last : d->golden;
    if (!src) src = d->last;
    vp6_mc_block(d, frm, src, 0, x + 0, y + 0, mvx, mvy, d->loop_thr);
    vp6_mc_block(d, frm, src, 0, x + 8, y + 0, mvx, mvy, d->loop_thr);
    vp6_mc_block(d, frm, src, 0, x + 0, y + 8, mvx, mvy, d->loop_thr);
    vp6_mc_block(d, frm, src, 0, x + 8, y + 8, mvx, mvy, d->loop_thr);
    x = d->fs.mb_x * 8;
    y = d->fs.mb_y * 8;
    vp6_mc_block(d, frm, src, 1, x, y, mvx, mvy, d->loop_thr);
    vp6_mc_block(d, frm, src, 2, x, y, mvx, mvy, d->loop_thr);
}

static void vp6_do_fourmv(Vp6 *d, Vp6Frame *frm, int16_t mvs[4][2])
{
    int x = d->fs.mb_x * 16, y = d->fs.mb_y * 16, blk;
    const Vp6Frame *src = d->last;
    int16_t sx, sy;
    for (blk = 0; blk < 4; blk++)
        vp6_mc_block(d, frm, src, 0, x + (blk & 1) * 8, y + (blk & 2) * 4, mvs[blk][0], mvs[blk][1], d->loop_thr);
    x = d->fs.mb_x * 8;
    y = d->fs.mb_y * 8;
    sx = (int16_t)(mvs[0][0] + mvs[1][0] + mvs[2][0] + mvs[3][0]);
    sy = (int16_t)(mvs[0][1] + mvs[1][1] + mvs[2][1] + mvs[3][1]);
    sx = (int16_t)(sx / 4);
    sy = (int16_t)(sy / 4);
    vp6_mc_block(d, frm, src, 1, x, y, sx, sy, d->loop_thr);
    vp6_mc_block(d, frm, src, 2, x, y, sx, sy, d->loop_thr);
}

typedef struct {
    int kind; /* 0 = main bool coder, 1 = separate bool coder, 2 = Huffman */
    Vp6BoolCoder bc;
    Vp6BitReader br;
} Vp6CoeffReader;

static int vp6_read_block(Vp6 *d, Vp6BoolCoder *bc, Vp6CoeffReader *cr, int blk_no, int model)
{
    switch (cr->kind) {
    case 0:  return vp6_decode_block(d, bc, d->coeffs[blk_no], &d->models.coeff_models[model]);
    case 1:  return vp6_decode_block(d, &cr->bc, d->coeffs[blk_no], &d->models.coeff_models[model]);
    default: return vp6_decode_block_huff(d, &cr->br, d->coeffs[blk_no]);
    }
}

static int vp6_decode_mb(Vp6 *d, Vp6Frame *frm, Vp6BoolCoder *bc, Vp6CoeffReader *cr, const Vp6Header *hdr)
{
    static const int fourmv_sub_type[4] = {
        VP6_MB_INTER_NOMV, VP6_MB_INTER_MV, VP6_MB_INTER_NEAREST, VP6_MB_INTER_NEAR
    };
    int mb_x = d->fs.mb_x, mb_y = d->fs.mb_y;
    int mb_pos = mb_x + mb_y * d->mb_w;
    int16_t four_mv[4][2];
    int four_mbt[4];
    int num_mv = 0, mb_type, blk_no, i;
    int16_t nearest[2], near_[2], pred[2];
    Vp6MBInfo *mi = &d->mb_info[mb_pos];

    memset(d->coeffs, 0, sizeof(d->coeffs));
    memset(four_mv, 0, sizeof(four_mv));
    for (i = 0; i < 4; i++) four_mbt[i] = VP6_MB_INTRA;

    if (hdr->interlaced) {
        int iprob = d->ilace_prob, prob;
        if (mb_x == 0) prob = iprob;
        else if (!d->ilace_mb) prob = (uint8_t)(iprob + ((256 - iprob) >> 1));
        else prob = iprob - (iprob >> 1);
        d->ilace_mb = vp6_bc_prob(bc, prob);
    }

    if (hdr->is_intra) {
        nearest[0] = nearest[1] = near_[0] = near_[1] = pred[0] = pred[1] = 0;
        mb_type = VP6_MB_INTRA;
    } else {
        vp6_find_mv_pred(d, VP6_REF_INTER, &num_mv, nearest, near_, pred);
        mb_type = vp6_decode_mb_type(d, bc, (num_mv + 1) % 3);
    }
    mi->mb_type = mb_type;
    if (vp6_mb_ref_id(mb_type) != VP6_REF_GOLDEN) {
        switch (mb_type) {
        case VP6_MB_INTRA:
        case VP6_MB_INTER_NOMV:
            mi->mvx = mi->mvy = 0;
            break;
        case VP6_MB_INTER_MV: {
            int16_t dx = vp6_decode_mv_comp(bc, &d->models.mv_models[0]);
            int16_t dy = vp6_decode_mv_comp(bc, &d->models.mv_models[1]);
            mi->mvx = (int16_t)(pred[0] + dx);
            mi->mvy = (int16_t)(pred[1] + dy);
            break;
        }
        case VP6_MB_INTER_NEAREST:
            mi->mvx = nearest[0]; mi->mvy = nearest[1];
            break;
        case VP6_MB_INTER_NEAR:
            mi->mvx = near_[0]; mi->mvy = near_[1];
            break;
        default: /* InterFourMV */
            for (i = 0; i < 4; i++) four_mbt[i] = fourmv_sub_type[vp6_bc_bits(bc, 2)];
            for (i = 0; i < 4; i++) {
                switch (four_mbt[i]) {
                case VP6_MB_INTER_NOMV: break;
                case VP6_MB_INTER_MV: {
                    int16_t dx = vp6_decode_mv_comp(bc, &d->models.mv_models[0]);
                    int16_t dy = vp6_decode_mv_comp(bc, &d->models.mv_models[1]);
                    four_mv[i][0] = (int16_t)(pred[0] + dx);
                    four_mv[i][1] = (int16_t)(pred[1] + dy);
                    break;
                }
                case VP6_MB_INTER_NEAREST:
                    four_mv[i][0] = nearest[0]; four_mv[i][1] = nearest[1];
                    break;
                default:
                    four_mv[i][0] = near_[0]; four_mv[i][1] = near_[1];
                    break;
                }
            }
            mi->mvx = four_mv[3][0];
            mi->mvy = four_mv[3][1];
            break;
        }
    } else {
        int gnum;
        int16_t gnearest[2], gnear[2], gpred[2];
        vp6_find_mv_pred(d, VP6_REF_GOLDEN, &gnum, gnearest, gnear, gpred);
        switch (mb_type) {
        case VP6_MB_GOLDEN_NOMV:
            mi->mvx = mi->mvy = 0;
            break;
        case VP6_MB_GOLDEN_MV: {
            int16_t dx = vp6_decode_mv_comp(bc, &d->models.mv_models[0]);
            int16_t dy = vp6_decode_mv_comp(bc, &d->models.mv_models[1]);
            mi->mvx = (int16_t)(gpred[0] + dx);
            mi->mvy = (int16_t)(gpred[1] + dy);
            break;
        }
        case VP6_MB_GOLDEN_NEAREST:
            mi->mvx = gnearest[0]; mi->mvy = gnearest[1];
            break;
        default:
            mi->mvx = gnear[0]; mi->mvy = gnear[1];
            break;
        }
    }
    if (mb_type != VP6_MB_INTRA && mb_type != VP6_MB_INTER_FOURMV)
        vp6_do_mc(d, frm, mb_type, mi->mvx, mi->mvy);
    else if (mb_type == VP6_MB_INTER_FOURMV)
        vp6_do_fourmv(d, frm, four_mv);

    for (blk_no = 0; blk_no < 4; blk_no++) {
        int bx, by, has_ac, tpos = mb_x * 2 + (blk_no & 1);
        d->fs.plane = 0;
        d->fs.ctx_idx = blk_no >> 1;
        d->fs.top_ctx = d->top_ctx[0][tpos];
        if (vp6_read_block(d, bc, cr, blk_no, 0)) return -1;
        d->top_ctx[0][tpos] = d->fs.top_ctx;
        vp6_predict_dc(d, mb_type, blk_no);

        bx = mb_x * 2 + (blk_no & 1);
        by = mb_y * 2 + (blk_no >> 1);
        has_ac = d->fs.last_idx[d->fs.ctx_idx] > 0;
        if (mb_type == VP6_MB_INTRA) {
            if (!d->ilace_mb) {
                if (has_ac) vp6_put_block(d->coeffs[blk_no], bx, by, 0, frm);
                else        vp6_put_block_dc(d->coeffs[blk_no], bx, by, 0, frm);
            } else {
                vp6_put_block_ilace(d->coeffs[blk_no], bx, by, 0, frm);
            }
        } else {
            if (!d->ilace_mb) {
                if (has_ac) vp6_add_block(d->coeffs[blk_no], bx, by, 0, frm);
                else        vp6_add_block_dc(d->coeffs[blk_no], bx, by, 0, frm);
            } else {
                vp6_add_block_ilace(d->coeffs[blk_no], bx, by, 0, frm);
            }
        }
    }
    for (blk_no = 4; blk_no < 6; blk_no++) {
        int has_ac;
        d->fs.plane = blk_no - 3;
        d->fs.ctx_idx = blk_no - 2;
        d->fs.top_ctx = d->top_ctx[d->fs.plane][mb_x];
        if (vp6_read_block(d, bc, cr, blk_no, 1)) return -1;
        d->top_ctx[d->fs.plane][mb_x] = d->fs.top_ctx;
        vp6_predict_dc(d, mb_type, blk_no);
        has_ac = d->fs.last_idx[d->fs.ctx_idx] > 0;
        if (mb_type == VP6_MB_INTRA) {
            if (has_ac) vp6_put_block(d->coeffs[blk_no], mb_x, mb_y, d->fs.plane, frm);
            else        vp6_put_block_dc(d->coeffs[blk_no], mb_x, mb_y, d->fs.plane, frm);
        } else {
            if (has_ac) vp6_add_block(d->coeffs[blk_no], mb_x, mb_y, d->fs.plane, frm);
            else        vp6_add_block_dc(d->coeffs[blk_no], mb_x, mb_y, d->fs.plane, frm);
        }
    }
    return 0;
}

static void vp6_dc_pred_update_row(Vp6 *d)
{
    d->y_idx = 1;
    d->c_idx = 1;
    d->ldc_y[0] = d->ldc_y[1] = 0;
    d->ldc_u = 0;
    d->ldc_v = 0;
    d->ref_left = VP6_INVALID_REF;
}

static int vp6_decode_planes(Vp6 *d, Vp6Frame *frm, Vp6BoolCoder *bc, const Vp6Header *hdr,
                             const uint8_t *src, size_t len)
{
    Vp6CoeffReader cr;
    int i, mode, band, mb_x, mb_y;
    memset(&cr, 0, sizeof(cr));
    if (hdr->multistream) {
        size_t off = (size_t)hdr->offset;
        if (!hdr->use_huffman) {
            if (vp6_bc_init(&cr.bc, src + off, len - off)) return -1;
            cr.kind = 1;
        } else {
            vp6_br_init(&cr.br, src + off, len - off);
            cr.kind = 2;
        }
    }

    if (hdr->is_intra) {
        vp6_reset_models(d);
        memcpy(d->models.prob_xmitted, vp6_default_xmitted_probs, sizeof(vp6_default_xmitted_probs));
    } else {
        if (vp6_decode_mode_prob_models(d, bc)) return -1;
        vp6_decode_mv_models(bc, d->models.mv_models);
    }
    vp6_decode_coeff_models(d, bc, hdr->is_intra);
    if (hdr->use_huffman) {
        for (i = 0; i < 2; i++)
            vp6_huff_build_codes(&d->models.dc_token_tree[i], d->models.coeff_models[i].dc_value_probs);
        for (i = 0; i < 2; i++)
            for (mode = 0; mode < 3; mode++)
                for (band = 0; band < 6; band++)
                    vp6_huff_build_codes(&d->models.ac_token_tree[i][mode][band],
                                         d->models.coeff_models[i].ac_val_probs[mode][band]);
        for (i = 0; i < 2; i++)
            vp6_huff_build_codes_zero_run(&d->models.zero_run_tree[i], d->models.zero_run_probs[i]);
    }

    if (hdr->interlaced) d->ilace_prob = (uint8_t)vp6_bc_bits(bc, 8);

    memset(&d->fs, 0, sizeof(d->fs));
    d->fs.dc_quant = (int16_t)(vp6_dc_quants[hdr->quant] * 4);
    d->fs.ac_quant = (int16_t)(vp6_ac_quants[hdr->quant] * 4);
    d->loop_thr = vp6_filter_limits[hdr->quant];

    d->last_mbt = VP6_MB_INTER_NOMV;
    memset(d->top_ctx[0], 0, (size_t)d->mb_w * 2);
    memset(d->top_ctx[1], 0, (size_t)d->mb_w);
    memset(d->top_ctx[2], 0, (size_t)d->mb_w);
    memset(d->top_ctx[3], 0, (size_t)d->mb_w * 2);
    memset(d->last_dc, 0, sizeof(d->last_dc));
    d->last_dc[0][1] = 0x80;
    d->last_dc[0][2] = 0x80;
    vp6_dc_pred_update_row(d);
    memset(d->ref_y + 1, VP6_INVALID_REF, (size_t)d->mb_w * 2 + 1);
    memset(d->ref_c + 1, VP6_INVALID_REF, (size_t)d->mb_w + 1);

    d->ilace_mb = 0;
    for (mb_y = 0; mb_y < d->mb_h; mb_y++) {
        d->fs.mb_y = mb_y;
        memset(d->fs.coeff_cat, 0, sizeof(d->fs.coeff_cat));
        for (i = 0; i < 4; i++) d->fs.last_idx[i] = 24;
        for (mb_x = 0; mb_x < d->mb_w; mb_x++) {
            d->fs.mb_x = mb_x;
            if (vp6_decode_mb(d, frm, bc, &cr, hdr)) return -1;
            d->y_idx += 2;
            d->c_idx += 1;
        }
        vp6_dc_pred_update_row(d);
    }
    return 0;
}

/* ------------------------------------------------------------------ public interface */

static Vp6 *vp6_new(void)
{
    Vp6 *d = (Vp6 *)calloc(1, sizeof(Vp6));
    if (!d) return NULL;
    d->last_mbt = VP6_MB_INTER_NOMV;
    return d;
}

static void vp6_free(Vp6 *d)
{
    if (!d) return;
    vp6_free_state(d);
    free(d);
}

static FlImg *vp6_to_img(const Vp6 *d, const Vp6Frame *f)
{
    int w = d->mb_w * 16, h = d->mb_h * 16, x, y;
    FlImg *img;
    if (d->disp_w > 0 && d->disp_w * 16 <= w) w = d->disp_w * 16;
    if (d->disp_h > 0 && d->disp_h * 16 <= h) h = d->disp_h * 16;
    img = (FlImg *)malloc(sizeof(FlImg));
    if (!img) return NULL;
    img->w = w;
    img->h = h;
    img->px = (unsigned *)malloc((size_t)w * h * sizeof(unsigned));
    if (!img->px) { free(img); return NULL; }
    for (y = 0; y < h; y++) {
        const uint8_t *yl = f->pl[0] + y * f->w[0];
        const uint8_t *ul = f->pl[1] + (y >> 1) * f->w[1];
        const uint8_t *vl = f->pl[2] + (y >> 1) * f->w[2];
        unsigned *out = img->px + (size_t)y * w;
        for (x = 0; x < w; x++) {
            int c = (yl[x] - 16) * 298;
            int du = ul[x >> 1] - 128;
            int dv = vl[x >> 1] - 128;
            int r = (c + 409 * dv + 128) >> 8;
            int g = (c - 100 * du - 208 * dv + 128) >> 8;
            int b = (c + 516 * du + 128) >> 8;
            out[x] = 0xFF000000u | ((unsigned)vp6_clip8(r) << 16) | ((unsigned)vp6_clip8(g) << 8) | vp6_clip8(b);
        }
    }
    return img;
}

static FlImg *vp6_decode(Vp6 *d, const unsigned char *data, size_t len)
{
    Vp6BoolCoder bc;
    Vp6Header hdr;
    Vp6Frame *cur = NULL;
    int i;
    if (!d || !data || len < 4) return NULL;
    if (vp6_bc_init(&bc, data, len)) return NULL;
    if (vp6_parse_header(d, &bc, &hdr)) return NULL;
    if ((size_t)hdr.offset >= len) return NULL;

    if (hdr.mb_w != 0 && (hdr.mb_w != d->mb_w || hdr.mb_h != d->mb_h)) {
        if (vp6_set_dimensions(d, hdr.mb_w * 16, hdr.mb_h * 16)) return NULL;
    }
    if (d->mb_w == 0) return NULL;
    if (hdr.is_intra) {
        d->last = d->golden = NULL;
        d->disp_w = hdr.disp_w;
        d->disp_h = hdr.disp_h;
    } else if (!d->last) {
        return NULL;
    }
    for (i = 0; i < 3; i++) {
        if (&d->frames[i] != d->last && &d->frames[i] != d->golden) { cur = &d->frames[i]; break; }
    }
    if (!cur) return NULL;

    if (vp6_decode_planes(d, cur, &bc, &hdr, data, len)) return NULL;

    if (hdr.is_golden) d->golden = cur;
    d->last = cur;
    return vp6_to_img(d, cur);
}
