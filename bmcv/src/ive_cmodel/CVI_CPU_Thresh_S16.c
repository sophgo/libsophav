#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_Thresh_S16(
    int16_t *pstSrc, uint16_t Src_u16Stride,
    int16_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int lowThr, int highThr,
    int minVal, int midVal, int  maxVal,
    IVE_THRESH_S16_MODE_E enMode)
{
    int result = -1; // eax
    uint8_t *pstDst_0;
    int8_t *pstDst_1;
    IVE_8BIT_U Iout;
    uint16_t x, y;

    result = enMode;
    switch ( enMode )
    {
    case 8: // IVE_THRESH_S16_MODE_S16_TO_S8_MIN_MID_MAX
        pstDst_1 = (int8_t *) pstDst;
        for ( y = 0; ; ++y )
        {
            result = (int)y;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] <= highThr )
                        Iout.s8Val = (int8_t) midVal;
                    else
                        Iout.s8Val = (int8_t) maxVal;
                }
                else
                {
                    Iout.s8Val = (int8_t) minVal;
                }
                pstDst_1[x] = Iout.s8Val;
            }
            pstSrc += Src_u16Stride;
            pstDst_1 += Dst_u16Stride;
        }
        break;
    case 9: // IVE_THRESH_S16_MODE_S16_TO_S8_MIN_ORI_MAX
        pstDst_1 = (int8_t *) pstDst;
        for ( y = 0; ; ++y )
        {
            result = (int)y;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] <= highThr )
                        Iout.s8Val = (int8_t) pstSrc[x];
                    else
                        Iout.s8Val = (int8_t) maxVal;
                }
                else
                {
                    Iout.s8Val = (int8_t) minVal;
                }
                pstDst_1[x] = Iout.s8Val;
            }
            pstSrc += Src_u16Stride;
            pstDst_1 += Dst_u16Stride;
        }
        break;
    case 10: // IVE_THRESH_S16_MODE_S16_TO_U8_MIN_MID_MAX
        pstDst_0 = (uint8_t *) pstDst;
        for ( y = 0; ; ++y )
        {
            result = (int)y;
            if ( y >= (int)u16Height )
                break;
            for ( x = 0; x < (int)u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] <= highThr )
                        Iout.u8Val = (uint8_t) midVal;
                    else
                        Iout.u8Val = (uint8_t) maxVal;
                }
                else
                {
                    Iout.u8Val = (uint8_t) minVal;
                }
                pstDst_0[x] = Iout.u8Val;
            }
            pstSrc += Src_u16Stride;
            pstDst_0 += Dst_u16Stride;
        }
        break;
    case 11: // IVE_THRESH_S16_MODE_S16_TO_U8_MIN_ORI_MAX
        pstDst_0 = (uint8_t *) pstDst;
        for ( y = 0; ; ++y )
        {
            result = (int)y;
            if ( y >= (int)u16Height )
                break;
            for ( x = 0; x < (int)u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] <= highThr )
                        Iout.u8Val = (uint8_t) pstSrc[x];
                    else
                        Iout.u8Val = (uint8_t) maxVal;
                }
                else
                {
                    Iout.u8Val = (uint8_t) minVal;
                }
                pstDst_0[x] = Iout.u8Val;
            }
            pstSrc += Src_u16Stride;
            pstDst_0 += Dst_u16Stride;
        }
        break;
    default:
        return result;
    }
    return result;
}