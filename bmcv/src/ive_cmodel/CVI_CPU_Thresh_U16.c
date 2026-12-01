#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_Thresh_U16(
    uint16_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int lowThr, int highThr,
    int minVal, int midVal, int maxVal,
    IVE_THRESH_U16_MODE_E enMode)
{
    int result = -1;
    uint16_t x, y;
    uint8_t  Iout;

    result = enMode;
    switch ( enMode )
    {
    case 13:  // IVE_THRESH_U16_MODE_U16_TO_U8_MIN_ORI_MAX
        {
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
                            Iout = (uint8_t) pstSrc[x];
                        else
                            Iout = (uint8_t) maxVal;
                    }
                    else
                    {
                        Iout = (uint8_t) minVal;
                    }
                    pstDst[x] = Iout;
                }
                pstSrc += Src_u16Stride;
                pstDst += Dst_u16Stride;
            }
        }
        break;
    case 12:  // IVE_THRESH_U16_MODE_U16_TO_U8_MIN_MID_MAX
    {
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
                        Iout = (uint8_t) midVal;
                    else
                        Iout = (uint8_t) maxVal;
                }
                else
                {
                    Iout = (uint8_t) minVal;
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
    }
        break;
    default:
        result = -1;
    }
    return result;
}