#include "cvi_ive_cpu.h"
#include <stdlib.h>

//#define abs(a)    (((a)<0)? (-(a)):(a))

int CVI_CPU_SAD(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint16_t *pstSad, uint16_t Sad_u16Stride,
    uint8_t *pstThr, uint16_t Thr_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint16_t u16Thr, uint8_t u8MinVal, uint8_t u8MaxVal,
    IVE_SAD_OUT_CTRL_E enOutCtrl, IVE_SAD_MODE_E enMode)
{
  int result;
  uint16_t line_bcnt;
  uint8_t thr;
  uint16_t sad;
  uint16_t *pstSad0;
  uint8_t *pstThr0;
  uint8_t *pstSad1;
  uint8_t *pstThr1;
  uint16_t *pstSad2;
  uint8_t *pstSad3;
  uint8_t *pstThr4;
  uint16_t x, y, xx, yy;
  uint16_t blk_w;

  blk_w = 4 * (1 << enMode);                    // 0: IVE_SAD_MODE_MB_4X4
                                                // 1: IVE_SAD_MODE_MB_8X8
                                                // 2: IVE_SAD_MODE_MB_16X16
  line_bcnt = u16Width / blk_w;
  result = enOutCtrl;
  switch ( enOutCtrl )
  {
    case 0: // IVE_SAD_OUT_CTRL_16BIT_BOTH
      pstSad0 = (uint16_t *) pstSad;
      pstThr0 = (uint8_t *) pstThr;
      for ( y = 0; ; y += blk_w )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; x += blk_w )
        {
          sad = 0;
          for ( yy = 0; yy < blk_w; ++yy )
          {
            for ( xx = 0; xx < blk_w; ++xx )
              sad += abs(pstSrc1[xx + Src1_u16Stride * yy] - pstSrc2[xx + Src2_u16Stride * yy]);
          }
          *pstSad0++ = sad;
          if ( sad > u16Thr )
            thr = u8MaxVal;
          else
            thr = u8MinVal;
          *pstThr0++ = thr;
          pstSrc1 += blk_w;
          pstSrc2 += blk_w;
        }
        pstSad0 += Sad_u16Stride - line_bcnt;
        pstThr0 += Thr_u16Stride - line_bcnt;
        pstSrc1 += Src1_u16Stride - u16Width + Src1_u16Stride * (blk_w - 1);
        pstSrc2 += Src2_u16Stride - u16Width + Src2_u16Stride * (blk_w - 1);
      }
      break;
    case 1: // IVE_SAD_OUT_CTRL_8BIT_BOTH
      pstSad1 = (uint8_t *) pstSad;
      pstThr1 = (uint8_t *) pstThr;
      for ( y = 0; ; y += blk_w )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; x += blk_w )
        {
          sad = 0;
          for ( yy = 0; yy < blk_w; ++yy )
          {
            for ( xx = 0; xx < blk_w; ++xx )
              sad += abs(pstSrc1[xx + Src1_u16Stride * yy] - pstSrc2[xx + Src2_u16Stride * yy]);
          }
          *pstSad1 = (sad & 0xFF00) >> 8;
          if ( *pstSad1 > u16Thr )
            thr = u8MaxVal;
          else
            thr = u8MinVal;
          *pstThr1++ = thr;
          ++pstSad1;
          pstSrc1 += blk_w;
          pstSrc2 += blk_w;
        }
        pstSad1 += Sad_u16Stride - line_bcnt;
        pstThr1 += Thr_u16Stride - line_bcnt;
        pstSrc1 += Src1_u16Stride - u16Width + Src1_u16Stride * (blk_w - 1);
        pstSrc2 += Src2_u16Stride - u16Width + Src2_u16Stride * (blk_w - 1);
      }
      break;
    case 2: // IVE_SAD_OUT_CTRL_16BIT_SAD
      pstSad2 = (uint16_t *) pstSad;
      for ( y = 0; ; y += blk_w )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; x += blk_w )
        {
          sad = 0;
          for ( yy = 0; yy < blk_w; ++yy )
          {
            for ( xx = 0; xx < blk_w; ++xx )
              sad += abs(pstSrc1[xx + Src1_u16Stride * yy] - pstSrc2[xx + Src2_u16Stride * yy]);
          }
          *pstSad2++ = sad;
          pstSrc1 += blk_w;
          pstSrc2 += blk_w;
        }
        pstSad2 += Sad_u16Stride - line_bcnt;
        pstSrc1 += Src1_u16Stride - u16Width + Src1_u16Stride * (blk_w - 1);
        pstSrc2 += Src2_u16Stride - u16Width + Src2_u16Stride * (blk_w - 1);
      }
      break;
    case 3: // IVE_SAD_OUT_CTRL_8BIT_SAD
      pstSad3 = (uint8_t *) pstSad;
      for ( y = 0; ; y += blk_w )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; x += blk_w )
        {
          sad = 0;
          for ( yy = 0; yy < blk_w; ++yy )
          {
            for ( xx = 0; xx < blk_w; ++xx )
              sad += abs(pstSrc1[xx + Src1_u16Stride * yy] - pstSrc2[xx + Src2_u16Stride * yy]);
          }
          *pstSad3++ = (sad & 0xFF00) >> 8;
          pstSrc1 += blk_w;
          pstSrc2 += blk_w;
        }
        pstSad3 += Sad_u16Stride - line_bcnt;
        pstSrc1 += Src1_u16Stride - u16Width + Src1_u16Stride * (blk_w - 1);
        pstSrc2 += Src2_u16Stride - u16Width + Src2_u16Stride * (blk_w - 1);
      }
      break;
    case 4: // IVE_SAD_OUT_CTRL_THRESH
      pstThr4 = (uint8_t *) pstThr;
      for ( y = 0; ; y += blk_w )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; x += blk_w )
        {
          sad = 0;
          for ( yy = 0; yy < blk_w; ++yy )
          {
            for ( xx = 0; xx < blk_w; ++xx )
              sad += abs(pstSrc1[xx + Src1_u16Stride * yy] - pstSrc2[xx + Src2_u16Stride * yy]);
          }
          if ( sad > u16Thr )
            thr = u8MaxVal;
          else
            thr = u8MinVal;
          *pstThr4++ = thr;
          pstSrc1 += blk_w;
          pstSrc2 += blk_w;
        }
        pstThr4 += Thr_u16Stride - line_bcnt;
        pstSrc1 += Src1_u16Stride - u16Width + Src1_u16Stride * (blk_w - 1);
        pstSrc2 += Src2_u16Stride - u16Width + Src2_u16Stride * (blk_w - 1);
      }
      break;
    default:
      return result;
  }
  return result;
}