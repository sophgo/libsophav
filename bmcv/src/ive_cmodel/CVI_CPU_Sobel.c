#include <stdio.h>
#include <stdlib.h>
#include "cvi_ive_cpu.h"

#ifdef MEDIA_V3
#define KERNEL_5X5 0
#else
#define KERNEL_5X5 1
#endif

int CVI_CPU_Sobel(uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t *pstDstMag,
                 uint16_t DstMag_u16Stride, uint8_t *pstDstAng,
                 uint16_t DstAng_u16Stride, uint16_t *pstDstH,
                 uint16_t DstH_u16Stride, uint16_t *pstDstV,
                 uint16_t DstV_u16Stride, uint16_t u16Width, uint16_t u16Height,
                 int8_t *as8Mask, uint16_t u16Thr) {
  int result;  // eax
  int pix44, pix43, pix42, pix41, pix40;
  int pix34, pix33, pix32, pix31, pix30;
  int pix24, pix23, pix22, pix21, pix20;
  int pix14, pix13, pix12, pix11, pix10;
  int pix04, pix03, pix02, pix01, pix00;
#if !KERNEL_5X5
  int pix88, pix87, pix86, pix85, pix84, pix83, pix82, pix81, pix80;
  int pix78, pix77, pix76, pix75, pix74, pix73, pix72, pix71, pix70;
  int pix68, pix67, pix66, pix65, pix64, pix63, pix62, pix61, pix60;
  int pix58, pix57, pix56, pix55, pix54, pix53, pix52, pix51, pix50;
  int pix48, pix47, pix46, pix45;
  int pix38, pix37, pix36, pix35;
  int pix28, pix27, pix26, pix25;
  int pix18, pix17, pix16, pix15;
  int pix08, pix07, pix06, pix05;
#endif
  uint16_t x, y;
  int xm2, xm1, x0, xp1, xp2;
  int ym2, ym1, y0, yp1, yp2;
#if !KERNEL_5X5
  int xm4, xm3, xp3, xp4;
  int ym4, ym3, yp3, yp4;
#endif

  long SobelH = 0, SobelV = 0, MagH, MagV, Mag, Ang;

  for (y = 0;; ++y) {
    result = u16Height;
    if (y >= u16Height) break;
    for (x = 0; x < u16Width; ++x) {
#if !KERNEL_5X5
      xm4 = (x == 0) ? 0 : (x == 1) ? -1 : (x == 2) ? -2 : (x == 3) ? -3 : -4;
      xm3 = (x == 0) ? 0 : (x == 1) ? -1 : (x == 2) ? -2 : -3;
#endif
      xm2 = (x == 0) ? 0 : (x == 1) ? -1 : -2;
      xm1 = (x == 0) ? 0 : -1;
      x0 = 0;
      xp1 = (x == u16Width - 1) ? 0 : 1;
      xp2 = (x == u16Width - 1) ? 0 : (x == u16Width - 2) ? 1 : 2;
#if !KERNEL_5X5
      xp3 = (x == u16Width - 1)   ? 0
            : (x == u16Width - 2) ? 1
            : (x == u16Width - 3) ? 2
                                  : 3;
      xp4 = (x == u16Width - 1)   ? 0
            : (x == u16Width - 2) ? 1
            : (x == u16Width - 3) ? 2
            : (x == u16Width - 4) ? 3
                                  : 4;
        #endif

        #if !KERNEL_5X5
      ym4 = (y == 0) ? 0 : (y == 1) ? -1 : (y == 2) ? -2 : (y == 3) ? -3 : -4;
      ym3 = (y == 0) ? 0 : (y == 1) ? -1 : (y == 2) ? -2 : -3;
        #endif
      ym2 = (y == 0) ? 0 : (y == 1) ? -1 : -2;
      ym1 = (y == 0) ? 0 : -1;
      y0 = 0;
      yp1 = (y == u16Height - 1) ? 0 : 1;
      yp2 = (y == u16Height - 1) ? 0 : (y == u16Height - 2) ? 1 : 2;
        #if !KERNEL_5X5
      yp3 = (y == u16Height - 1)   ? 0
            : (y == u16Height - 2) ? 1
            : (y == u16Height - 3) ? 2
                                   : 3;
      yp4 = (y == u16Height - 1)   ? 0
            : (y == u16Height - 2) ? 1
            : (y == u16Height - 3) ? 2
            : (y == u16Height - 4) ? 3
                                   : 4;
#endif

#if KERNEL_5X5
      pix00 = (x + xm2) + ym2 * Src_u16Stride;
      pix01 = (x + xm1) + ym2 * Src_u16Stride;
      pix02 = (x + x0) + ym2 * Src_u16Stride;
      pix03 = (x + xp1) + ym2 * Src_u16Stride;
      pix04 = (x + xp2) + ym2 * Src_u16Stride;

      pix10 = (x + xm2) + ym1 * Src_u16Stride;
      pix11 = (x + xm1) + ym1 * Src_u16Stride;
      pix12 = (x + x0) + ym1 * Src_u16Stride;
      pix13 = (x + xp1) + ym1 * Src_u16Stride;
      pix14 = (x + xp2) + ym1 * Src_u16Stride;

      pix20 = (x + xm2) + y0 * Src_u16Stride;
      pix21 = (x + xm1) + y0 * Src_u16Stride;
      pix22 = (x + x0) + y0 * Src_u16Stride;
      pix23 = (x + xp1) + y0 * Src_u16Stride;
      pix24 = (x + xp2) + y0 * Src_u16Stride;

      pix30 = (x + xm2) + yp1 * Src_u16Stride;
      pix31 = (x + xm1) + yp1 * Src_u16Stride;
      pix32 = (x + x0) + yp1 * Src_u16Stride;
      pix33 = (x + xp1) + yp1 * Src_u16Stride;
      pix34 = (x + xp2) + yp1 * Src_u16Stride;

      pix40 = (x + xm2) + yp2 * Src_u16Stride;
      pix41 = (x + xm1) + yp2 * Src_u16Stride;
      pix42 = (x + x0) + yp2 * Src_u16Stride;
      pix43 = (x + xp1) + yp2 * Src_u16Stride;
      pix44 = (x + xp2) + yp2 * Src_u16Stride;
#else
      pix00 = (x + xm4) + ym4 * Src_u16Stride;
      pix01 = (x + xm3) + ym4 * Src_u16Stride;
      pix02 = (x + xm2) + ym4 * Src_u16Stride;
      pix03 = (x + xm1) + ym4 * Src_u16Stride;
      pix04 = (x + x0) + ym4 * Src_u16Stride;
      pix05 = (x + xp1) + ym4 * Src_u16Stride;
      pix06 = (x + xp2) + ym4 * Src_u16Stride;
      pix07 = (x + xp3) + ym4 * Src_u16Stride;
      pix08 = (x + xp4) + ym4 * Src_u16Stride;

      pix10 = (x + xm4) + ym3 * Src_u16Stride;
      pix11 = (x + xm3) + ym3 * Src_u16Stride;
      pix12 = (x + xm2) + ym3 * Src_u16Stride;
      pix13 = (x + xm1) + ym3 * Src_u16Stride;
      pix14 = (x + x0) + ym3 * Src_u16Stride;
      pix15 = (x + xp1) + ym3 * Src_u16Stride;
      pix16 = (x + xp2) + ym3 * Src_u16Stride;
      pix17 = (x + xp3) + ym3 * Src_u16Stride;
      pix18 = (x + xp4) + ym3 * Src_u16Stride;

      pix20 = (x + xm4) + ym2 * Src_u16Stride;
      pix21 = (x + xm3) + ym2 * Src_u16Stride;
      pix22 = (x + xm2) + ym2 * Src_u16Stride;
      pix23 = (x + xm1) + ym2 * Src_u16Stride;
      pix24 = (x + x0) + ym2 * Src_u16Stride;
      pix25 = (x + xp1) + ym2 * Src_u16Stride;
      pix26 = (x + xp2) + ym2 * Src_u16Stride;
      pix27 = (x + xp3) + ym2 * Src_u16Stride;
      pix28 = (x + xp4) + ym2 * Src_u16Stride;

      pix30 = (x + xm4) + ym1 * Src_u16Stride;
      pix31 = (x + xm3) + ym1 * Src_u16Stride;
      pix32 = (x + xm2) + ym1 * Src_u16Stride;
      pix33 = (x + xm1) + ym1 * Src_u16Stride;
      pix34 = (x + x0) + ym1 * Src_u16Stride;
      pix35 = (x + xp1) + ym1 * Src_u16Stride;
      pix36 = (x + xp2) + ym1 * Src_u16Stride;
      pix37 = (x + xp3) + ym1 * Src_u16Stride;
      pix38 = (x + xp4) + ym1 * Src_u16Stride;

      pix40 = (x + xm4) + y0 * Src_u16Stride;
      pix41 = (x + xm3) + y0 * Src_u16Stride;
      pix42 = (x + xm2) + y0 * Src_u16Stride;
      pix43 = (x + xm1) + y0 * Src_u16Stride;
      pix44 = (x + x0) + y0 * Src_u16Stride;
      pix45 = (x + xp1) + y0 * Src_u16Stride;
      pix46 = (x + xp2) + y0 * Src_u16Stride;
      pix47 = (x + xp3) + y0 * Src_u16Stride;
      pix48 = (x + xp4) + y0 * Src_u16Stride;

      pix50 = (x + xm4) + yp1 * Src_u16Stride;
      pix51 = (x + xm3) + yp1 * Src_u16Stride;
      pix52 = (x + xm2) + yp1 * Src_u16Stride;
      pix53 = (x + xm1) + yp1 * Src_u16Stride;
      pix54 = (x + x0) + yp1 * Src_u16Stride;
      pix55 = (x + xp1) + yp1 * Src_u16Stride;
      pix56 = (x + xp2) + yp1 * Src_u16Stride;
      pix57 = (x + xp3) + yp1 * Src_u16Stride;
      pix58 = (x + xp4) + yp1 * Src_u16Stride;

      pix60 = (x + xm4) + yp2 * Src_u16Stride;
      pix61 = (x + xm3) + yp2 * Src_u16Stride;
      pix62 = (x + xm2) + yp2 * Src_u16Stride;
      pix63 = (x + xm1) + yp2 * Src_u16Stride;
      pix64 = (x + x0) + yp2 * Src_u16Stride;
      pix65 = (x + xp1) + yp2 * Src_u16Stride;
      pix66 = (x + xp2) + yp2 * Src_u16Stride;
      pix67 = (x + xp3) + yp2 * Src_u16Stride;
      pix68 = (x + xp4) + yp2 * Src_u16Stride;

      pix70 = (x + xm4) + yp3 * Src_u16Stride;
      pix71 = (x + xm3) + yp3 * Src_u16Stride;
      pix72 = (x + xm2) + yp3 * Src_u16Stride;
      pix73 = (x + xm1) + yp3 * Src_u16Stride;
      pix74 = (x + x0) + yp3 * Src_u16Stride;
      pix75 = (x + xp1) + yp3 * Src_u16Stride;
      pix76 = (x + xp2) + yp3 * Src_u16Stride;
      pix77 = (x + xp3) + yp3 * Src_u16Stride;
      pix78 = (x + xp4) + yp3 * Src_u16Stride;

      pix80 = (x + xm4) + yp4 * Src_u16Stride;
      pix81 = (x + xm3) + yp4 * Src_u16Stride;
      pix82 = (x + xm2) + yp4 * Src_u16Stride;
      pix83 = (x + xm1) + yp4 * Src_u16Stride;
      pix84 = (x + x0) + yp4 * Src_u16Stride;
      pix85 = (x + xp1) + yp4 * Src_u16Stride;
      pix86 = (x + xp2) + yp4 * Src_u16Stride;
      pix87 = (x + xp3) + yp4 * Src_u16Stride;
      pix88 = (x + xp4) + yp4 * Src_u16Stride;
#endif

      if (pstDstH || pstDstMag) {
#if KERNEL_5X5
        SobelH = pstSrc[pix44] * as8Mask[24] + pstSrc[pix43] * as8Mask[23] +
                 pstSrc[pix42] * as8Mask[22] + pstSrc[pix41] * as8Mask[21] +
                 pstSrc[pix40] * as8Mask[20] + pstSrc[pix34] * as8Mask[19] +
                 pstSrc[pix33] * as8Mask[18] + pstSrc[pix32] * as8Mask[17] +
                 pstSrc[pix31] * as8Mask[16] + pstSrc[pix30] * as8Mask[15] +
                 pstSrc[pix24] * as8Mask[14] + pstSrc[pix23] * as8Mask[13] +
                 pstSrc[pix22] * as8Mask[12] + pstSrc[pix21] * as8Mask[11] +
                 pstSrc[pix20] * as8Mask[10] + pstSrc[pix14] * as8Mask[9] +
                 pstSrc[pix13] * as8Mask[8] + pstSrc[pix12] * as8Mask[7] +
                 pstSrc[pix11] * as8Mask[6] + pstSrc[pix10] * as8Mask[5] +
                 pstSrc[pix04] * as8Mask[4] + pstSrc[pix03] * as8Mask[3] +
                 pstSrc[pix02] * as8Mask[2] + pstSrc[pix01] * as8Mask[1] +
                 pstSrc[pix00] * as8Mask[0];
#else
        SobelH = pstSrc[pix00] * as8Mask[0] + pstSrc[pix01] * as8Mask[1] +
                 pstSrc[pix02] * as8Mask[2] + pstSrc[pix03] * as8Mask[3] +
                 pstSrc[pix04] * as8Mask[4] + pstSrc[pix05] * as8Mask[5] +
                 pstSrc[pix06] * as8Mask[6] + pstSrc[pix07] * as8Mask[7] +
                 pstSrc[pix08] * as8Mask[8] + pstSrc[pix10] * as8Mask[9] +
                 pstSrc[pix11] * as8Mask[10] + pstSrc[pix12] * as8Mask[11] +
                 pstSrc[pix13] * as8Mask[12] + pstSrc[pix14] * as8Mask[13] +
                 pstSrc[pix15] * as8Mask[14] + pstSrc[pix16] * as8Mask[15] +
                 pstSrc[pix17] * as8Mask[16] + pstSrc[pix18] * as8Mask[17] +
                 pstSrc[pix20] * as8Mask[18] + pstSrc[pix21] * as8Mask[19] +
                 pstSrc[pix22] * as8Mask[20] + pstSrc[pix23] * as8Mask[21] +
                 pstSrc[pix24] * as8Mask[22] + pstSrc[pix25] * as8Mask[23] +
                 pstSrc[pix26] * as8Mask[24] + pstSrc[pix27] * as8Mask[25] +
                 pstSrc[pix28] * as8Mask[26] + pstSrc[pix30] * as8Mask[27] +
                 pstSrc[pix31] * as8Mask[28] + pstSrc[pix32] * as8Mask[29] +
                 pstSrc[pix33] * as8Mask[30] + pstSrc[pix34] * as8Mask[31] +
                 pstSrc[pix35] * as8Mask[32] + pstSrc[pix36] * as8Mask[33] +
                 pstSrc[pix37] * as8Mask[34] + pstSrc[pix38] * as8Mask[35] +
                 pstSrc[pix40] * as8Mask[36] + pstSrc[pix41] * as8Mask[37] +
                 pstSrc[pix42] * as8Mask[38] + pstSrc[pix43] * as8Mask[39] +
                 pstSrc[pix44] * as8Mask[40] + pstSrc[pix45] * as8Mask[41] +
                 pstSrc[pix46] * as8Mask[42] + pstSrc[pix47] * as8Mask[43] +
                 pstSrc[pix48] * as8Mask[44] + pstSrc[pix50] * as8Mask[45] +
                 pstSrc[pix51] * as8Mask[46] + pstSrc[pix52] * as8Mask[47] +
                 pstSrc[pix53] * as8Mask[48] + pstSrc[pix54] * as8Mask[49] +
                 pstSrc[pix55] * as8Mask[50] + pstSrc[pix56] * as8Mask[51] +
                 pstSrc[pix57] * as8Mask[52] + pstSrc[pix58] * as8Mask[53] +
                 pstSrc[pix60] * as8Mask[54] + pstSrc[pix61] * as8Mask[55] +
                 pstSrc[pix62] * as8Mask[56] + pstSrc[pix63] * as8Mask[57] +
                 pstSrc[pix64] * as8Mask[58] + pstSrc[pix65] * as8Mask[59] +
                 pstSrc[pix66] * as8Mask[60] + pstSrc[pix67] * as8Mask[61] +
                 pstSrc[pix68] * as8Mask[62] + pstSrc[pix70] * as8Mask[63] +
                 pstSrc[pix71] * as8Mask[64] + pstSrc[pix72] * as8Mask[65] +
                 pstSrc[pix73] * as8Mask[66] + pstSrc[pix74] * as8Mask[67] +
                 pstSrc[pix75] * as8Mask[68] + pstSrc[pix76] * as8Mask[69] +
                 pstSrc[pix77] * as8Mask[70] + pstSrc[pix78] * as8Mask[71] +
                 pstSrc[pix80] * as8Mask[72] + pstSrc[pix81] * as8Mask[73] +
                 pstSrc[pix82] * as8Mask[74] + pstSrc[pix83] * as8Mask[75] +
                 pstSrc[pix84] * as8Mask[76] + pstSrc[pix85] * as8Mask[77] +
                 pstSrc[pix86] * as8Mask[78] + pstSrc[pix87] * as8Mask[79] +
                 pstSrc[pix88] * as8Mask[80];
#endif
        if (pstDstH) {
          SobelH = (SobelH < -32768)  ? -32768
                   : (SobelH > 32767) ? 32767
                                      : SobelH;
          pstDstH[x] = SobelH;
        }
        // printf("SobelH: %ld\n", SobelH);
      }
      if (pstDstV || pstDstMag) {
#if KERNEL_5X5
        SobelV = pstSrc[pix44] * as8Mask[24] + pstSrc[pix43] * as8Mask[19] +
                 pstSrc[pix42] * as8Mask[14] + pstSrc[pix41] * as8Mask[9] +
                 pstSrc[pix40] * as8Mask[4] + pstSrc[pix34] * as8Mask[23] +
                 pstSrc[pix33] * as8Mask[18] + pstSrc[pix32] * as8Mask[13] +
                 pstSrc[pix31] * as8Mask[8] + pstSrc[pix30] * as8Mask[3] +
                 pstSrc[pix24] * as8Mask[22] + pstSrc[pix23] * as8Mask[17] +
                 pstSrc[pix22] * as8Mask[12] + pstSrc[pix21] * as8Mask[7] +
                 pstSrc[pix20] * as8Mask[2] + pstSrc[pix14] * as8Mask[21] +
                 pstSrc[pix13] * as8Mask[16] + pstSrc[pix12] * as8Mask[11] +
                 pstSrc[pix11] * as8Mask[6] + pstSrc[pix10] * as8Mask[1] +
                 pstSrc[pix04] * as8Mask[20] + pstSrc[pix03] * as8Mask[15] +
                 pstSrc[pix02] * as8Mask[10] + pstSrc[pix01] * as8Mask[5] +
                 pstSrc[pix00] * as8Mask[0];
#else
        SobelV = pstSrc[pix00] * as8Mask[0] + pstSrc[pix01] * as8Mask[9] +
                 pstSrc[pix02] * as8Mask[18] + pstSrc[pix03] * as8Mask[27] +
                 pstSrc[pix04] * as8Mask[36] + pstSrc[pix05] * as8Mask[45] +
                 pstSrc[pix06] * as8Mask[54] + pstSrc[pix07] * as8Mask[63] +
                 pstSrc[pix08] * as8Mask[72] + pstSrc[pix10] * as8Mask[1] +
                 pstSrc[pix11] * as8Mask[10] + pstSrc[pix12] * as8Mask[19] +
                 pstSrc[pix13] * as8Mask[28] + pstSrc[pix14] * as8Mask[37] +
                 pstSrc[pix15] * as8Mask[46] + pstSrc[pix16] * as8Mask[55] +
                 pstSrc[pix17] * as8Mask[64] + pstSrc[pix18] * as8Mask[73] +
                 pstSrc[pix20] * as8Mask[2] + pstSrc[pix21] * as8Mask[11] +
                 pstSrc[pix22] * as8Mask[20] + pstSrc[pix23] * as8Mask[29] +
                 pstSrc[pix24] * as8Mask[38] + pstSrc[pix25] * as8Mask[47] +
                 pstSrc[pix26] * as8Mask[56] + pstSrc[pix27] * as8Mask[65] +
                 pstSrc[pix28] * as8Mask[74] + pstSrc[pix30] * as8Mask[3] +
                 pstSrc[pix31] * as8Mask[12] + pstSrc[pix32] * as8Mask[21] +
                 pstSrc[pix33] * as8Mask[30] + pstSrc[pix34] * as8Mask[39] +
                 pstSrc[pix35] * as8Mask[48] + pstSrc[pix36] * as8Mask[57] +
                 pstSrc[pix37] * as8Mask[66] + pstSrc[pix38] * as8Mask[75] +
                 pstSrc[pix40] * as8Mask[4] + pstSrc[pix41] * as8Mask[13] +
                 pstSrc[pix42] * as8Mask[22] + pstSrc[pix43] * as8Mask[31] +
                 pstSrc[pix44] * as8Mask[40] + pstSrc[pix45] * as8Mask[49] +
                 pstSrc[pix46] * as8Mask[58] + pstSrc[pix47] * as8Mask[67] +
                 pstSrc[pix48] * as8Mask[76] + pstSrc[pix50] * as8Mask[5] +
                 pstSrc[pix51] * as8Mask[14] + pstSrc[pix52] * as8Mask[23] +
                 pstSrc[pix53] * as8Mask[32] + pstSrc[pix54] * as8Mask[41] +
                 pstSrc[pix55] * as8Mask[50] + pstSrc[pix56] * as8Mask[59] +
                 pstSrc[pix57] * as8Mask[68] + pstSrc[pix58] * as8Mask[77] +
                 pstSrc[pix60] * as8Mask[6] + pstSrc[pix61] * as8Mask[15] +
                 pstSrc[pix62] * as8Mask[24] + pstSrc[pix63] * as8Mask[33] +
                 pstSrc[pix64] * as8Mask[42] + pstSrc[pix65] * as8Mask[51] +
                 pstSrc[pix66] * as8Mask[60] + pstSrc[pix67] * as8Mask[69] +
                 pstSrc[pix68] * as8Mask[78] + pstSrc[pix70] * as8Mask[7] +
                 pstSrc[pix71] * as8Mask[16] + pstSrc[pix72] * as8Mask[25] +
                 pstSrc[pix73] * as8Mask[34] + pstSrc[pix74] * as8Mask[43] +
                 pstSrc[pix75] * as8Mask[52] + pstSrc[pix76] * as8Mask[61] +
                 pstSrc[pix77] * as8Mask[70] + pstSrc[pix78] * as8Mask[79] +
                 pstSrc[pix80] * as8Mask[8] + pstSrc[pix81] * as8Mask[17] +
                 pstSrc[pix82] * as8Mask[26] + pstSrc[pix83] * as8Mask[35] +
                 pstSrc[pix84] * as8Mask[44] + pstSrc[pix85] * as8Mask[53] +
                 pstSrc[pix86] * as8Mask[62] + pstSrc[pix87] * as8Mask[71] +
                 pstSrc[pix88] * as8Mask[80];
#endif
        if (pstDstV) {
          SobelV = (SobelV < -32768)  ? -32768
                   : (SobelV > 32767) ? 32767
                                      : SobelV;
          pstDstV[x] = SobelV;
        }
      }
      if (pstDstMag) {
        MagH = abs(SobelH);
        MagV = abs(SobelV);
        Mag = MagV + MagH;
        Mag = (Mag < 0) ? 0 : (Mag > 65535) ? 65535 : Mag;
        Mag = (Mag >= u16Thr) ? Mag : 0;
        pstDstMag[x] = Mag;

        if (pstDstAng) {
          MagV = MagV << 15;
          if (MagV || MagH) {
            if (MagV >= 13573 * MagH) {
              if (MagV <= MagH * 79109) {
                Ang = 1;
                if (SobelH <= 0) {
                  Ang = 2 * (SobelV <= 0) + 3;  // 3 or 5
                } else if (SobelV < 0) {
                  Ang = 7;
                }
              } else {
                Ang = 4 * (SobelV <= 0) + 2;  // 2 or 6
              }
            } else {
              Ang = SobelH > 0 ? 0 : 4;
            }
          } else {
            Ang = 0;
          }
          pstDstAng[x] = Ang;
        }
      }
    }
    pstSrc += Src_u16Stride;
    if (pstDstH) pstDstH += DstH_u16Stride;
    if (pstDstV) pstDstV += DstV_u16Stride;
    if (pstDstMag) pstDstMag += DstMag_u16Stride;
    if (pstDstAng) pstDstAng += DstAng_u16Stride;
  }
  return result;
}