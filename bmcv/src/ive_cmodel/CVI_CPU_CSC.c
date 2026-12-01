#include "cvi_ive_cpu.h"
#include "stdio.h"

#define MAX2(a, b) (((a) > (b)) ? (a) : (b))
#define MAX3(a, b, c) MAX2(MAX2(a, b), c)

#define MIN2(a, b) (((a) > (b)) ? (b) : (a))
#define MIN3(a, b, c) MIN2(MIN2(a, b), c)

int CVI_CPU_CSC(CVI_U8 **pstSrc, CVI_U16 *Src_u16Stride, CVI_U8 **pstDst,
               CVI_U16 *Dst_u16Stride, CVI_U16 u16Width, CVI_U16 u16Height,
               CVI_U8 enSrcType, CVI_U8 enMode, CVI_U8 enDstType) {
  int result;
  CVI_U8 *pstSrcY, *pstSrcV, *pstSrcU;
  CVI_U16 SrcY_u16Stride, SrcV_u16Stride, SrcU_u16Stride;
  int pkg_size = 0;
  CVI_U8 *pstDstBHL = NULL, *pstDstGSA = NULL, *pstDstRVB = NULL;
  CVI_U16 DstBHL_u16Stride = 0, DstGSA_u16Stride = 0, DstRVB_u16Stride = 0;

  int coef_BT601_to_GBR_16_235[12] = {1024, 0,    1404, 179188,
                                      1024, 344,  715,  136040,
                                      1024, 1774, 0,    226505};  // 0
  int coef_BT709_to_GBR_16_235[12] = {1024, 0,    1577, 201339,
                                      1024, 187,  470,  84660,
                                      1024, 1860, 0,    237515};  // 1
  int coef_BT601_to_GBR_0_255[12] = {1192, 0,    1634, 227750,
                                     1192, 400,  833,  139252,
                                     1192, 2066, 0,    283062};  // 2
  int coef_BT709_to_GBR_0_255[12] = {1192,  0,    1836, 253571, 1192,  218, 547,
                                     79352, 1192, 2166, 0,      295776};  // 3
  int *coef_YUV2RGB;
  short *GammaTab = NULL, *XYZ2LAB_Tab = NULL;
  int *InverseV_Tab = NULL, *HueTab = NULL;

  CVI_U8 *pstSrcR = NULL, *pstSrcG = NULL, *pstSrcB = NULL;
  CVI_U16 SrcR_u16Stride = 0, SrcG_u16Stride = 0, SrcB_u16Stride = 0;
  CVI_U8 *pstDstY, *pstDstV, *pstDstU;
  CVI_U16 DstY_u16Stride = 0, DstV_u16Stride = 0, DstU_u16Stride = 0;
  int enMode1;

  int coef_RGB_to_BT601_0_255[12] = {306, 601,    117, 512, 176, 347,
                                     523, 131584, 523, 438, 85,  131584};  // 8
  int coef_RGB_to_BT709_0_255[12] = {218, 732,    74,  512, 120, 403,
                                     523, 131584, 523, 475, 48,  131584};  // 9
  int coef_RGB_to_BT601_16_235[12] = {263,    516, 100, 16896, 152,   298, 450,
                                      131584, 450, 377, 73,    131584};  // 10
  int coef_RGB_to_BT709_16_235[12] = {187,    629, 63,  16896, 103,   346, 450,
                                      131584, 450, 409, 41,    131584};  // 11
  int *coef_RGB2YUV;
  int MaxGYVL, MinCYVL, MaxUV = 0;
  int RGB_G, RGB_B, RGB_R;
  unsigned short RGB_Gp, RGB_Bp, RGB_Rp;
  unsigned short XYZ_X, XYZ_Y, XYZ_Z;
  int HSV_H_0, HSV_H, HSV_S, HSV_V, MaxRGB, MinRGB, MaxMinDiff;
  int CMaxIsR, CMaxIsG;
  int LAB_L, LAB_A, LAB_B;
  int YUV_Y, YUV_U, YUV_V;
  int x, y;

  // enSrcType
  // 0:
  // 1: YUV420SP
  // 2: YUV422SP
  // 3: U8C3_PACKAGE
  // 4: U8C3_PLANAR
  //
  // enDstType
  // 0: YUV420SP
  // 1: YUV422SP
  // 2: U8C3_PACKAGE
  // 3: U8C3_PLANAR
  if (enSrcType == IVE_CSC_SRC_DST_FMT_YUV420SP ||
      enSrcType == IVE_CSC_SRC_DST_FMT_YUV422SP)  // Source is YUV420 or YUV422
  {
    pstSrcY = pstSrc[0];
    pstSrcV = pstSrc[1];  // V, U are packaged
    // pstSrcU = pstSrcV + 1;
    pstSrcU = pstSrc[2];  // use 444 for ive implementation
    SrcY_u16Stride = Src_u16Stride[0];
    SrcV_u16Stride = Src_u16Stride[1];
    SrcU_u16Stride = Src_u16Stride[2];

    if (enDstType == IVE_CSC_SRC_DST_FMT_U8C3_PLANAR)  // Dst is U8C3_PLANAR
    {
      pkg_size = 1;
      pstDstBHL = pstDst[0];
      pstDstGSA = pstDst[1];
      pstDstRVB = pstDst[2];
      DstBHL_u16Stride = Dst_u16Stride[0];
      DstGSA_u16Stride = Dst_u16Stride[1];
      DstRVB_u16Stride = Dst_u16Stride[2];
    } else if (enDstType ==
               IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE)  // Dst is U8C3_PACKAGE
    {
      pkg_size = 3;
      pstDstBHL = pstDst[0];
      pstDstGSA = pstDstBHL + 1;
      pstDstRVB = pstDstBHL + 2;
      DstBHL_u16Stride = Dst_u16Stride[0];
      DstGSA_u16Stride = Dst_u16Stride[0];
      DstRVB_u16Stride = Dst_u16Stride[0];
    }
    CVI_ASSERT(pstDstBHL);
    CVI_ASSERT(pstDstGSA);
    CVI_ASSERT(pstDstRVB);
    CVI_ASSERT(pkg_size);
    CVI_ASSERT(DstBHL_u16Stride);
    CVI_ASSERT(DstGSA_u16Stride);
    CVI_ASSERT(DstRVB_u16Stride);

    if (enMode == IVE_CSC_MODE_PIC_BT601_YUV2HSV ||
        enMode == IVE_CSC_MODE_PIC_BT709_YUV2HSV)  // YUV2HSV
    {
      // InverseV_Tab and HueTab is stored in pstSrc[2] with
      // InverseV_Tab = int[256];
      // HueTab = int[256]
      InverseV_Tab = (int *)pstSrc[2];
      HueTab = (int *)(pstSrc[2] + 1024);
    }

    else if (enMode == IVE_CSC_MODE_PIC_BT601_YUV2LAB ||
             enMode == IVE_CSC_MODE_PIC_BT709_YUV2LAB)  // YUV2LAB
    {
      // XYZ2LAB_Tab and GammaTab is stored in pstSrc[2] with
      // XYZ2LAB_Tab = short[256] offset byte_0;
      // GammaTab = short[256] offset byte_6144
      XYZ2LAB_Tab = (short *)pstSrc[2];
      GammaTab = (short *)(pstSrc[2] + 6144);
    }

    if (enMode && enMode != IVE_CSC_MODE_VIDEO_BT709_YUV2RGB) {
      MaxGYVL = 255;
      MinCYVL = 0;
    } else {
      MaxGYVL = 235;
      MinCYVL = 16;
    }

    switch (enMode) {
      case IVE_CSC_MODE_VIDEO_BT601_YUV2RGB:
        coef_YUV2RGB = coef_BT601_to_GBR_16_235;
        break;
      case IVE_CSC_MODE_VIDEO_BT709_YUV2RGB:
        coef_YUV2RGB = coef_BT709_to_GBR_16_235;
        break;
      case IVE_CSC_MODE_PIC_BT601_YUV2RGB:
        coef_YUV2RGB = coef_BT601_to_GBR_0_255;
        break;
      case IVE_CSC_MODE_PIC_BT709_YUV2RGB:
        coef_YUV2RGB = coef_BT709_to_GBR_0_255;
        break;
      case IVE_CSC_MODE_PIC_BT601_YUV2HSV:
        coef_YUV2RGB = coef_BT601_to_GBR_0_255;
        break;
      case IVE_CSC_MODE_PIC_BT709_YUV2HSV:
        coef_YUV2RGB = coef_BT709_to_GBR_0_255;
        break;
      case IVE_CSC_MODE_PIC_BT601_YUV2LAB:
        coef_YUV2RGB = coef_BT601_to_GBR_0_255;
        break;
      case IVE_CSC_MODE_PIC_BT709_YUV2LAB:
        coef_YUV2RGB = coef_BT709_to_GBR_0_255;
        break;
      default:
        coef_YUV2RGB = coef_BT601_to_GBR_16_235;
        break;
    }
    for (y = 0;; ++y) {
      result = u16Height;
      if (y >= u16Height) break;
      for (x = 0; x < u16Width; ++x) {
        // YUV2RGB, use 444 for ive implementation
        RGB_R =
            (coef_YUV2RGB[0] * pstSrcY[x] +
             coef_YUV2RGB[1] * pstSrcU[x /* & 0xFFFE */] +
             coef_YUV2RGB[2] * pstSrcV[x /* & 0xFFFE */] - coef_YUV2RGB[3]) >>
            10;
        RGB_G =
            (coef_YUV2RGB[4] * pstSrcY[x] -
             coef_YUV2RGB[5] * pstSrcU[x /* & 0xFFFE */] -
             coef_YUV2RGB[6] * pstSrcV[x /* & 0xFFFE */] + coef_YUV2RGB[7]) >>
            10;
        RGB_B =
            (coef_YUV2RGB[8] * pstSrcY[x] +
             coef_YUV2RGB[9] * pstSrcU[x /*& 0xFFFE*/] +
             coef_YUV2RGB[10] * pstSrcV[x /* & 0xFFFE*/] - coef_YUV2RGB[11]) >>
            10;
        RGB_R =
            (RGB_R > MaxGYVL) ? MaxGYVL : ((RGB_R < MinCYVL) ? MinCYVL : RGB_R);
        RGB_G =
            (RGB_G > MaxGYVL) ? MaxGYVL : ((RGB_G < MinCYVL) ? MinCYVL : RGB_G);
        RGB_B =
            (RGB_B > MaxGYVL) ? MaxGYVL : ((RGB_B < MinCYVL) ? MinCYVL : RGB_B);

        if (enMode == IVE_CSC_MODE_VIDEO_BT601_YUV2RGB ||
            enMode == IVE_CSC_MODE_VIDEO_BT709_YUV2RGB ||
            enMode == IVE_CSC_MODE_PIC_BT601_YUV2RGB ||
            enMode == IVE_CSC_MODE_PIC_BT709_YUV2RGB)  // to RGB
        {
          pstDstBHL[pkg_size * x] = RGB_B;
          pstDstGSA[pkg_size * x] = RGB_G;
          pstDstRVB[pkg_size * x] = RGB_R;
        } else if (enMode == IVE_CSC_MODE_PIC_BT601_YUV2HSV ||
                   enMode == IVE_CSC_MODE_PIC_BT709_YUV2HSV)  // RGB to HSV
        {
          MaxRGB = MAX3(RGB_G, RGB_B, RGB_R);
          MinRGB = MIN3(RGB_G, RGB_B, RGB_R);

          HSV_V = MaxRGB;

          MaxMinDiff = MaxRGB - MinRGB;
          HSV_S = (InverseV_Tab[HSV_V] * MaxMinDiff + 2048) >> 12;

          CMaxIsR = (RGB_R == HSV_V) ? 1 : 0;  // v90
          CMaxIsG = (RGB_G == HSV_V) ? 1 : 0;  // v89
          HSV_H_0 = (MaxMinDiff == 0) ? 0
                    : (CMaxIsR)       ? (RGB_G - RGB_B)
                    : (CMaxIsG)       ? (RGB_B - RGB_R + 2 * MaxMinDiff)
                                      : (RGB_R - RGB_G + 4 * MaxMinDiff);

          HSV_H = (HueTab[MaxMinDiff] * HSV_H_0 + 2048) >> 12;
          HSV_H += (HSV_H >= 0) ? 0 : 256;
          HSV_H = (HSV_H > MaxGYVL)   ? MaxGYVL
                  : (HSV_H < MinCYVL) ? MinCYVL
                                      : HSV_H;
          pstDstBHL[pkg_size * x] = HSV_H;
          pstDstGSA[pkg_size * x] = HSV_S;
          pstDstRVB[pkg_size * x] = HSV_V;
        } else if (enMode == IVE_CSC_MODE_PIC_BT601_YUV2LAB ||
                   enMode == IVE_CSC_MODE_PIC_BT709_YUV2LAB)  // RGB to LAB
        {
          // Ref: https://blog.csdn.net/lz0499/article/details/77345166
          /*
              float gamma(float x)
              {
                  return x>0.04045?powf((x+0.055f)/1.055f,2.4f):(x/12.92);
              };

                float RR = gamma(R/255.0);
              float GG = gamma(G/255.0);
              float BB = gamma(B/255.0);
          */
          RGB_Rp = GammaTab[RGB_R];  // v45
          RGB_Gp = GammaTab[RGB_G];  // v44
          RGB_Bp = GammaTab[RGB_B];  // v43
          /*
              const float param_13 = 1.0f / 3.0f;
              const float param_16116 = 16.0f / 116.0f;
              const float Xn = 0.950456f;
              const float Yn = 1.0f;
              const float Zn = 1.088754f;
              *X = (0.4124564f * RR + 0.3575761f * GG + 0.1804375f * BB) / Xn;
              *Y = (0.2126729f * RR + 0.7151522f * GG + 0.0721750f * BB) / Yn;
              *Z = (0.0193339f * RR + 0.1191920f * GG + 0.9503041f * BB) / Zn;
              to have full scale of X, Y, Z before looking up the XYZ2LAB_Tab:
              coeff scaling of X = /Xn * 4096
              coeff scaling of Y = /Yn * 4096
              coeff scaling of Z = /Zn * 4096

              // X, Y, Z do the same fY function
              if (Y > 0.008856f)
                  fY = pow(Y, 1.0/3.0);
              else
                  fY = 7.787f * Y + 16.0/116.0;

              *L = 116.0 * fY - 16.0;
              *L = *L > 0.0f ? *L : 0.0f;
              *a = 500.0f * (fX - fY);
              *b = 200.0f * (fY - fZ);

              L's range is [0, 100] => scale 255/100 to have full scale
              so, coeff *= (255/100)*4096
          */
          XYZ_X = ((1541 * RGB_Gp + 1777 * RGB_Rp + 778 * RGB_Bp + 2048) >> 12);
          XYZ_Y = ((2929 * RGB_Gp + 871 * RGB_Rp + 296 * RGB_Bp + 2048) >> 12);
          XYZ_Z = ((448 * RGB_Gp + 73 * RGB_Rp + 3575 * RGB_Bp + 2048) >> 12);

          LAB_L = (296 * XYZ2LAB_Tab[XYZ_Y] - 1336934 + 0x4000) >> 15;
          LAB_A = (500 * (XYZ2LAB_Tab[XYZ_X] - XYZ2LAB_Tab[XYZ_Y]) + 0x400000 +
                   0x4000) >>
                  15;
          LAB_B = (200 * (XYZ2LAB_Tab[XYZ_Y] - XYZ2LAB_Tab[XYZ_Z]) + 0x400000 +
                   0x4000) >>
                  15;

          LAB_L = (LAB_L > MaxGYVL)   ? MaxGYVL
                  : (LAB_L < MinCYVL) ? MinCYVL
                                      : LAB_L;
          LAB_A = (LAB_A > MaxGYVL)   ? MaxGYVL
                  : (LAB_A < MinCYVL) ? MinCYVL
                                      : LAB_A;
          LAB_B = (LAB_B > MaxGYVL)   ? MaxGYVL
                  : (LAB_B < MinCYVL) ? MinCYVL
                                      : LAB_B;

          pstDstBHL[pkg_size * x] = LAB_L;
          pstDstGSA[pkg_size * x] = LAB_A;
          pstDstRVB[pkg_size * x] = LAB_B;
        }
      }
      pstDstBHL += pkg_size * DstBHL_u16Stride;
      pstDstGSA += pkg_size * DstGSA_u16Stride;
      pstDstRVB += pkg_size * DstRVB_u16Stride;
      pstSrcY += SrcY_u16Stride;
      if (((y + 1) & 0x1) == 0 ||
          enSrcType == IVE_CSC_SRC_DST_FMT_YUV422SP)  //
                                                      // enSrcType = 2: YUV422
                                                      // enSrcType = 1: YUV420
      {
        pstSrcU += SrcU_u16Stride;
        pstSrcV += SrcV_u16Stride;
      }
    }
  } else  // Source is U8C3_PACKAGE or U8C3_PLANAR
  {
    pstDstY = (CVI_U8 *)pstDst[0];
    pstDstV = (CVI_U8 *)pstDst[1];
    // pstDstU = (CVI_U8 *)(pstDstV + 1);
    pstDstU = (CVI_U8 *)pstDst[2];  // use 444 instead, for ive
    // implementation
    DstY_u16Stride = Dst_u16Stride[0];
    DstV_u16Stride = Dst_u16Stride[1];
    DstU_u16Stride = Dst_u16Stride[2];
    if (enSrcType == IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE)  // U8C3_PACKAGE
    {
      pkg_size = 3;                       // 3 elements in 1 pixel
      pstSrcB = (CVI_U8 *)(pstSrc[0]);    // 1st element is B
      pstSrcG = (CVI_U8 *)(pstSrcB + 1);  // 2nd element is G
      pstSrcR = (CVI_U8 *)(pstSrcB + 2);  // 3rd element is R
      SrcB_u16Stride = Src_u16Stride[0];
      SrcG_u16Stride = Src_u16Stride[0];
      SrcR_u16Stride = Src_u16Stride[0];
    } else if (enSrcType == IVE_CSC_SRC_DST_FMT_U8C3_PLANAR)  // U8C3_PLANAR
    {
      pkg_size = 1;  // 1 element in 1 pixel
      pstSrcB = pstSrc[0];
      pstSrcG = pstSrc[1];
      pstSrcR = pstSrc[2];
      SrcB_u16Stride = Src_u16Stride[0];
      SrcG_u16Stride = Src_u16Stride[1];
      SrcR_u16Stride = Src_u16Stride[2];
    }
    CVI_ASSERT(pstSrcB);
    CVI_ASSERT(pstSrcG);
    CVI_ASSERT(pstSrcR);
    CVI_ASSERT(pkg_size);
    CVI_ASSERT(SrcB_u16Stride);
    CVI_ASSERT(SrcG_u16Stride);
    CVI_ASSERT(SrcR_u16Stride);

    if (enMode == IVE_CSC_MODE_VIDEO_BT601_RGB2YUV ||
        enMode == IVE_CSC_MODE_VIDEO_BT709_RGB2YUV)
    // IVE_CSC_MODE_VIDEO_BT709_RGB2YUV
    {
      MaxGYVL = 255;
      MinCYVL = 0;
      MaxUV = 255;
    } else  // IVE_CSC_MODE_PIC_BT601_RGB2YUV || IVE_CSC_MODE_PIC_BT709_RGB2YUV
    {
      MaxGYVL = 235;
      MinCYVL = 16;
      MaxUV = 240;
    }
    enMode1 = enMode - 8;

    switch (enMode1) {
      case 0:
        coef_RGB2YUV = coef_RGB_to_BT601_0_255;
        break;
      case 1:
        coef_RGB2YUV = coef_RGB_to_BT709_0_255;
        break;
      case 2:
        coef_RGB2YUV = coef_RGB_to_BT601_16_235;
        break;
      case 3:
        coef_RGB2YUV = coef_RGB_to_BT709_16_235;
        break;
      default:
        coef_RGB2YUV = coef_RGB_to_BT601_0_255;
        break;
    }

    for (y = 0;; ++y) {
      result = u16Height;
      if (y >= u16Height) break;
      for (x = 0; x < u16Width; ++x) {
        YUV_Y = (coef_RGB2YUV[3] + coef_RGB2YUV[2] * pstSrcB[pkg_size * x] +
                 coef_RGB2YUV[1] * pstSrcG[pkg_size * x] +
                 coef_RGB2YUV[0] * pstSrcR[pkg_size * x]) >>
                10;
        YUV_Y = (YUV_Y > MaxGYVL)   ? MaxGYVL
                : (YUV_Y < MinCYVL) ? MinCYVL
                                    : YUV_Y;
        pstDstY[x] = YUV_Y;

        //                if ( ((y & 0x1) == 0 || enDstType) && ((x + 1) & 0x1)
        //                != 0 )// enDstType=0 => YUV420, enDstType=1=> YUV422
        if (((y & 0x1) == 0 ||
             enDstType >=
                 IVE_CSC_SRC_DST_FMT_YUV422SP))  // enDstType=1 -> 422 change to
                                                 // 444 for ive implemenation
        {
          YUV_U = (coef_RGB2YUV[7] + coef_RGB2YUV[6] * pstSrcB[pkg_size * x] -
                   coef_RGB2YUV[5] * pstSrcG[pkg_size * x] -
                   coef_RGB2YUV[4] * pstSrcR[pkg_size * x]) >>
                  10;

          YUV_V = (coef_RGB2YUV[11] - coef_RGB2YUV[10] * pstSrcB[pkg_size * x] -
                   coef_RGB2YUV[9] * pstSrcG[pkg_size * x] +
                   coef_RGB2YUV[8] * pstSrcR[pkg_size * x]) >>
                  10;
          CVI_ASSERT(MaxUV);
          YUV_U = (YUV_U > MaxUV) ? MaxUV : (YUV_U < MinCYVL) ? MinCYVL : YUV_U;
          YUV_V = (YUV_V > MaxUV) ? MaxUV : (YUV_V < MinCYVL) ? MinCYVL : YUV_V;

          pstDstU[x] = YUV_U;
          pstDstV[x] = YUV_V;
        }
      }
      pstSrcB += pkg_size * SrcB_u16Stride;
      pstSrcG += pkg_size * SrcG_u16Stride;
      pstSrcR += pkg_size * SrcR_u16Stride;
      pstDstY += DstY_u16Stride;
      if ((y & 0x1) == 0 || enDstType >= IVE_CSC_SRC_DST_FMT_YUV422SP) {
        pstDstU += DstU_u16Stride;
        pstDstV += DstV_u16Stride;
      }
    }
  }

  // // Debug
  // printf("pstDstY: ");
  // for (int i = 0; i < 32; i++) {
  //   printf("%d ", pstDstY[i]);
  // }
  // printf("\n");
  // printf("pstDstU: ");
  // for (int i = 0; i < 32; i++) {
  //   printf("%d ", pstDstU[i]);
  // }
  // printf("\n");
  // printf("pstDstV: ");
  // for (int i = 0; i < 32; i++) {
  //   printf("%d ", pstDstV[i]);
  // }
  // printf("\n");

  return result;
}
