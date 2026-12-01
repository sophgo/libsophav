#include <stdio.h>
#include <string.h>

#include "cvi_ive_cpu.h"
#include <stdint.h>

#define __PAIR64__(high, low) (((uint64_t)(high)<<32) | low)

int CVI_CPU_DMA(
    CVI_U8 *pstSrc, CVI_U16 Src_u16Stride,
    CVI_U8 *pstDst, CVI_U16 Dst_u16Stride,
    CVI_U8 u8HorSegSize, CVI_U8 u8ElemSize, CVI_U8 u8VerSegRows,
    CVI_U32 u64Val_L32b, CVI_U32 u64Val_H32b,
    CVI_U16 u16Width, CVI_U16 u16Height, CVI_U8 enMode)
{
  int result;
  CVI_U16 dst_x, x, y;

  result = (CVI_U8)enMode;
  switch ( enMode )
  {
    case 0:                                     // IVE_DMA_MODE_DIRECT_COPY
      for ( y = 0; ; ++y )
      {
        result = y;
        if ( y >= u16Height )
          break;
        memcpy(pstDst, pstSrc, u16Width);
        pstSrc += Src_u16Stride;
        pstDst += Dst_u16Stride;
      }
      break;
    case 1:                                     // IVE_DMA_MODE_INTERVAL_COPY
      for ( y = 0; ; y+=u8VerSegRows )
      {
        result = y;
        if ( y >= u16Height )
          break;
        x = u8HorSegSize;
        dst_x = 0;
        while ( x <= u16Width )
        {
          memcpy(&pstDst[dst_x], &pstSrc[x - u8HorSegSize], u8ElemSize);
          x += u8HorSegSize;
          dst_x += u8ElemSize;
        }
        pstSrc += Src_u16Stride * u8VerSegRows; // u8VerSegRows not in HI_HW_DMA function
        pstDst += Dst_u16Stride;
      }
      break;
    case 2:                                     // IVE_DMA_MODE_SET_3BYTE
      for ( y = 0; ; ++y )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; ++x )
          pstDst[x] = __PAIR64__(u64Val_H32b, u64Val_L32b) >> (8 * (CVI_U8)(x % 3));
        pstDst += Dst_u16Stride;
      }
      break;
    case 3:                                     // IVE_DMA_MODE_SET_8BYTE
      for ( y = 0; ; ++y )
      {
        result = y;
        if ( y >= u16Height )
          break;
        for ( x = 0; x < u16Width; ++x )
          pstDst[x] = __PAIR64__(u64Val_H32b, u64Val_L32b) >> (8 * (x & 7u));
        pstDst += Dst_u16Stride;
      }
      break;
    default:
      return result;
  }
  return result;
}