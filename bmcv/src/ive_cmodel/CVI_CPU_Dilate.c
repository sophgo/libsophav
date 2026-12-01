#include <stdlib.h>
#include "cvi_ive_cpu.h"

#ifdef MEDIA_V3
#define KERNEL_5X5 0
#else
#define KERNEL_5X5 1
#endif

void CVI_CPU_Dilate(uint8_t *pstSrc, uint16_t Src_u16Stride, uint8_t *pstDst,
                    uint16_t Dst_u16Stride, uint16_t u16Width, uint16_t u16Height,
                  uint8_t *au8Mask) {
#if KERNEL_5X5
  int pix00, pix01, pix02, pix03, pix04;
  int pix10, pix11, pix12, pix13, pix14;
  int pix20, pix21, pix22, pix23, pix24;
  int pix30, pix31, pix32, pix33, pix34;
  int pix40, pix41, pix42, pix43, pix44;

  int8_t coef00, coef01, coef02, coef03, coef04;
  int8_t coef10, coef11, coef12, coef13, coef14;
  int8_t coef20, coef21, coef22, coef23, coef24;
  int8_t coef30, coef31, coef32, coef33, coef34;
  int8_t coef40, coef41, coef42, coef43, coef44;
#else
  int pix00, pix01, pix02, pix03, pix04, pix05, pix06, pix07, pix08;
  int pix10, pix11, pix12, pix13, pix14, pix15, pix16, pix17, pix18;
  int pix20, pix21, pix22, pix23, pix24, pix25, pix26, pix27, pix28;
  int pix30, pix31, pix32, pix33, pix34, pix35, pix36, pix37, pix38;
  int pix40, pix41, pix42, pix43, pix44, pix45, pix46, pix47, pix48;
  int pix50, pix51, pix52, pix53, pix54, pix55, pix56, pix57, pix58;
  int pix60, pix61, pix62, pix63, pix64, pix65, pix66, pix67, pix68;
  int pix70, pix71, pix72, pix73, pix74, pix75, pix76, pix77, pix78;
  int pix80, pix81, pix82, pix83, pix84, pix85, pix86, pix87, pix88;

  int8_t coef00, coef01, coef02, coef03, coef04, coef05, coef06, coef07, coef08;
  int8_t coef10, coef11, coef12, coef13, coef14, coef15, coef16, coef17, coef18;
  int8_t coef20, coef21, coef22, coef23, coef24, coef25, coef26, coef27, coef28;
  int8_t coef30, coef31, coef32, coef33, coef34, coef35, coef36, coef37, coef38;
  int8_t coef40, coef41, coef42, coef43, coef44, coef45, coef46, coef47, coef48;
  int8_t coef50, coef51, coef52, coef53, coef54, coef55, coef56, coef57, coef58;
  int8_t coef60, coef61, coef62, coef63, coef64, coef65, coef66, coef67, coef68;
  int8_t coef70, coef71, coef72, coef73, coef74, coef75, coef76, coef77, coef78;
  int8_t coef80, coef81, coef82, coef83, coef84, coef85, coef86, coef87, coef88;
#endif

  uint16_t x, y;
#if KERNEL_5X5
  int xm2, xm1, x0, xp1, xp2;
  int ym2, ym1, y0, yp1, yp2;
#else
  int xm4, xm3, xm2, xm1, x0, xp1, xp2, xp3, xp4;
  int ym4, ym3, ym2, ym1, y0, yp1, yp2, yp3, yp4;
#endif

#if KERNEL_5X5
  coef00 = au8Mask[0];
  coef01 = au8Mask[1];
  coef02 = au8Mask[2];
  coef03 = au8Mask[3];
  coef04 = au8Mask[4];
  coef10 = au8Mask[5];
  coef11 = au8Mask[6];
  coef12 = au8Mask[7];
  coef13 = au8Mask[8];
  coef14 = au8Mask[9];
  coef20 = au8Mask[10];
  coef21 = au8Mask[11];
  coef22 = au8Mask[12];
  coef23 = au8Mask[13];
  coef24 = au8Mask[14];
  coef30 = au8Mask[15];
  coef31 = au8Mask[16];
  coef32 = au8Mask[17];
  coef33 = au8Mask[18];
  coef34 = au8Mask[19];
  coef40 = au8Mask[20];
  coef41 = au8Mask[21];
  coef42 = au8Mask[22];
  coef43 = au8Mask[23];
  coef44 = au8Mask[24];
#else
  coef00 = au8Mask[0];
  coef01 = au8Mask[1];
  coef02 = au8Mask[2];
  coef03 = au8Mask[3];
  coef04 = au8Mask[4];
  coef05 = au8Mask[5];
  coef06 = au8Mask[6];
  coef07 = au8Mask[7];
  coef08 = au8Mask[8];
  coef10 = au8Mask[9];
  coef11 = au8Mask[10];
  coef12 = au8Mask[11];
  coef13 = au8Mask[12];
  coef14 = au8Mask[13];
  coef15 = au8Mask[14];
  coef16 = au8Mask[15];
  coef17 = au8Mask[16];
  coef18 = au8Mask[17];
  coef20 = au8Mask[18];
  coef21 = au8Mask[19];
  coef22 = au8Mask[20];
  coef23 = au8Mask[21];
  coef24 = au8Mask[22];
  coef25 = au8Mask[23];
  coef26 = au8Mask[24];
  coef27 = au8Mask[25];
  coef28 = au8Mask[26];
  coef30 = au8Mask[27];
  coef31 = au8Mask[28];
  coef32 = au8Mask[29];
  coef33 = au8Mask[30];
  coef34 = au8Mask[31];
  coef35 = au8Mask[32];
  coef36 = au8Mask[33];
  coef37 = au8Mask[34];
  coef38 = au8Mask[35];
  coef40 = au8Mask[36];
  coef41 = au8Mask[37];
  coef42 = au8Mask[38];
  coef43 = au8Mask[39];
  coef44 = au8Mask[40];
  coef45 = au8Mask[41];
  coef46 = au8Mask[42];
  coef47 = au8Mask[43];
  coef48 = au8Mask[44];
  coef50 = au8Mask[45];
  coef51 = au8Mask[46];
  coef52 = au8Mask[47];
  coef53 = au8Mask[48];
  coef54 = au8Mask[49];
  coef55 = au8Mask[50];
  coef56 = au8Mask[51];
  coef57 = au8Mask[52];
  coef58 = au8Mask[53];
  coef60 = au8Mask[54];
  coef61 = au8Mask[55];
  coef62 = au8Mask[56];
  coef63 = au8Mask[57];
  coef64 = au8Mask[58];
  coef65 = au8Mask[59];
  coef66 = au8Mask[60];
  coef67 = au8Mask[61];
  coef68 = au8Mask[62];
  coef70 = au8Mask[63];
  coef71 = au8Mask[64];
  coef72 = au8Mask[65];
  coef73 = au8Mask[66];
  coef74 = au8Mask[67];
  coef75 = au8Mask[68];
  coef76 = au8Mask[69];
  coef77 = au8Mask[70];
  coef78 = au8Mask[71];
  coef80 = au8Mask[72];
  coef81 = au8Mask[73];
  coef82 = au8Mask[74];
  coef83 = au8Mask[75];
  coef84 = au8Mask[76];
  coef85 = au8Mask[77];
  coef86 = au8Mask[78];
  coef87 = au8Mask[79];
  coef88 = au8Mask[80];
#endif

  for (y = 0;; ++y) {
    if (y >= u16Height) break;
    for (x = 0; x < u16Width; ++x) {
#if KERNEL_5X5
      xm2 = (x == 0) ? 0 : (x == 1) ? -1 : -2;
      xm1 = (x == 0) ? 0 : -1;
      x0 = 0;
      xp1 = (x == u16Width - 1) ? 0 : 1;
      xp2 = (x == u16Width - 1) ? 0 : (x == u16Width - 2) ? 1 : 2;

      ym2 = (y == 0) ? 0 : (y == 1) ? -1 : -2;
      ym1 = (y == 0) ? 0 : -1;
      y0 = 0;
      yp1 = (y == u16Height - 1) ? 0 : 1;
      yp2 = (y == u16Height - 1) ? 0 : (y == u16Height - 2) ? 1 : 2;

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

      pstDst[x] = (coef44 & pstSrc[pix44]) | (coef43 & pstSrc[pix43]) |
                  (coef42 & pstSrc[pix42]) | (coef41 & pstSrc[pix41]) |
                  (coef40 & pstSrc[pix40]) | (coef34 & pstSrc[pix34]) |
                  (coef33 & pstSrc[pix33]) | (coef32 & pstSrc[pix32]) |
                  (coef31 & pstSrc[pix31]) | (coef30 & pstSrc[pix30]) |
                  (coef24 & pstSrc[pix24]) | (coef23 & pstSrc[pix23]) |
                  (coef22 & pstSrc[pix22]) | (coef21 & pstSrc[pix21]) |
                  (coef20 & pstSrc[pix20]) | (coef14 & pstSrc[pix14]) |
                  (coef13 & pstSrc[pix13]) | (coef12 & pstSrc[pix12]) |
                  (coef11 & pstSrc[pix11]) | (coef10 & pstSrc[pix10]) |
                  (coef04 & pstSrc[pix04]) | (coef03 & pstSrc[pix03]) |
                  (coef02 & pstSrc[pix02]) | (coef01 & pstSrc[pix01]) |
                  (coef00 & pstSrc[pix00]);
#else
      xm4 = (x == 0) ? 0 : (x == 1) ? -1 : (x == 2) ? -2 : (x == 3) ? -3 : -4;
      xm3 = (x == 0) ? 0 : (x == 1) ? -1 : (x == 2) ? -2 : -3;
      xm2 = (x == 0) ? 0 : (x == 1) ? -1 : -2;
      xm1 = (x == 0) ? 0 : -1;
      x0 = 0;
      xp1 = (x == u16Width - 1) ? 0 : 1;
      xp2 = (x == u16Width - 1) ? 0 : (x == u16Width - 2) ? 1 : 2;
      xp3 = (x == u16Width - 1)   ? 0
            : (x == u16Width - 2) ? 1
            : (x == u16Width - 3) ? 2
                                  : 3;
      xp4 = (x == u16Width - 1)   ? 0
            : (x == u16Width - 2) ? 1
            : (x == u16Width - 3) ? 2
            : (x == u16Width - 4) ? 3
                                  : 4;
      ym4 = (y == 0) ? 0 : (y == 1) ? -1 : (y == 2) ? -2 : (y == 3) ? -3 : -4;
      ym3 = (y == 0) ? 0 : (y == 1) ? -1 : (y == 2) ? -2 : -3;
      ym2 = (y == 0) ? 0 : (y == 1) ? -1 : -2;
      ym1 = (y == 0) ? 0 : -1;
      y0 = 0;
      yp1 = (y == u16Height - 1) ? 0 : 1;
      yp2 = (y == u16Height - 1) ? 0 : (y == u16Height - 2) ? 1 : 2;
      yp3 = (y == u16Height - 1)   ? 0
            : (y == u16Height - 2) ? 1
            : (y == u16Height - 3) ? 2
                                   : 3;
      yp4 = (y == u16Height - 1)   ? 0
            : (y == u16Height - 2) ? 1
            : (y == u16Height - 3) ? 2
            : (y == u16Height - 4) ? 3
                                   : 4;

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

      pstDst[x] = (coef00 & pstSrc[pix00]) | (coef01 & pstSrc[pix01]) |
                  (coef02 & pstSrc[pix02]) | (coef03 & pstSrc[pix03]) |
                  (coef04 & pstSrc[pix04]) | (coef05 & pstSrc[pix05]) |
                  (coef06 & pstSrc[pix06]) | (coef07 & pstSrc[pix07]) |
                  (coef08 & pstSrc[pix08]) | (coef10 & pstSrc[pix10]) |
                  (coef11 & pstSrc[pix11]) | (coef12 & pstSrc[pix12]) |
                  (coef13 & pstSrc[pix13]) | (coef14 & pstSrc[pix14]) |
                  (coef15 & pstSrc[pix15]) | (coef16 & pstSrc[pix16]) |
                  (coef17 & pstSrc[pix17]) | (coef18 & pstSrc[pix18]) |
                  (coef20 & pstSrc[pix20]) | (coef21 & pstSrc[pix21]) |
                  (coef22 & pstSrc[pix22]) | (coef23 & pstSrc[pix23]) |
                  (coef24 & pstSrc[pix24]) | (coef25 & pstSrc[pix25]) |
                  (coef26 & pstSrc[pix26]) | (coef27 & pstSrc[pix27]) |
                  (coef28 & pstSrc[pix28]) | (coef30 & pstSrc[pix30]) |
                  (coef31 & pstSrc[pix31]) | (coef32 & pstSrc[pix32]) |
                  (coef33 & pstSrc[pix33]) | (coef34 & pstSrc[pix34]) |
                  (coef35 & pstSrc[pix35]) | (coef36 & pstSrc[pix36]) |
                  (coef37 & pstSrc[pix37]) | (coef38 & pstSrc[pix38]) |
                  (coef40 & pstSrc[pix40]) | (coef41 & pstSrc[pix41]) |
                  (coef42 & pstSrc[pix42]) | (coef43 & pstSrc[pix43]) |
                  (coef44 & pstSrc[pix44]) | (coef45 & pstSrc[pix45]) |
                  (coef46 & pstSrc[pix46]) | (coef47 & pstSrc[pix47]) |
                  (coef48 & pstSrc[pix48]) | (coef50 & pstSrc[pix50]) |
                  (coef51 & pstSrc[pix51]) | (coef52 & pstSrc[pix52]) |
                  (coef53 & pstSrc[pix53]) | (coef54 & pstSrc[pix54]) |
                  (coef55 & pstSrc[pix55]) | (coef56 & pstSrc[pix56]) |
                  (coef57 & pstSrc[pix57]) | (coef58 & pstSrc[pix58]) |
                  (coef60 & pstSrc[pix60]) | (coef61 & pstSrc[pix61]) |
                  (coef62 & pstSrc[pix62]) | (coef63 & pstSrc[pix63]) |
                  (coef64 & pstSrc[pix64]) | (coef65 & pstSrc[pix65]) |
                  (coef66 & pstSrc[pix66]) | (coef67 & pstSrc[pix67]) |
                  (coef68 & pstSrc[pix68]) | (coef70 & pstSrc[pix70]) |
                  (coef71 & pstSrc[pix71]) | (coef72 & pstSrc[pix72]) |
                  (coef73 & pstSrc[pix73]) | (coef74 & pstSrc[pix74]) |
                  (coef75 & pstSrc[pix75]) | (coef76 & pstSrc[pix76]) |
                  (coef77 & pstSrc[pix77]) | (coef78 & pstSrc[pix78]) |
                  (coef80 & pstSrc[pix80]) | (coef81 & pstSrc[pix81]) |
                  (coef82 & pstSrc[pix82]) | (coef83 & pstSrc[pix83]) |
                  (coef84 & pstSrc[pix84]) | (coef85 & pstSrc[pix85]) |
                  (coef86 & pstSrc[pix86]) | (coef87 & pstSrc[pix87]) |
                  (coef88 & pstSrc[pix88]);
#endif
    }
    pstSrc += Src_u16Stride;
    pstDst += Dst_u16Stride;
  }
}