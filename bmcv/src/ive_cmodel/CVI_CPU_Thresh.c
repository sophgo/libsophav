#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_Thresh(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t lowThr, uint8_t highThr,
    uint8_t minVal, uint8_t midVal, uint8_t maxVal,
    IVE_THRESH_MODE_E enMode)
{
    int result = -1;
    int x, y;
    uint8_t Iout;

    result = enMode;
    switch ( enMode )
    {
    case 0:  // IVE_THRESH_MODE_BINARY = 0x0,
        /*srcVal <= lowThr, dstVal = minVal; srcVal > lowThr, dstVal = maxVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                    Iout = maxVal;
                else
                    Iout = minVal;
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 1:  // IVE_THRESH_MODE_TRUNC = 0x1,
        /*srcVal <= lowThr, dstVal = srcVal; srcVal > lowThr, dstVal = maxVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                    Iout = maxVal;
                else
                    Iout = pstSrc[x];
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 2:  // IVE_THRESH_MODE_TO_MINVAL = 0x2,
        /*srcVal <= lowThr, dstVal = minVal; srcVal > lowThr, dstVal = srcVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                    Iout = pstSrc[x];
                else
                    Iout = minVal;
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 3:  // IVE_THRESH_MODE_MIN_MID_MAX = 0x3,
        /*srcVal <= lowThr, dstVal = minVal; lowThr < srcVal <= highThr, dstVal = midVal; srcVal > highThr, dstVal = maxVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] > highThr )
                        Iout = maxVal;
                    else
                        Iout = midVal;
                }
                else
                {
                    Iout = minVal;
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 4:  // IVE_THRESH_MODE_ORI_MID_MAX = 0x4,
        /*srcVal <= lowThr, dstVal = srcVal; lowThr < srcVal <= highThr, dstVal = midVal; srcVal > highThr, dstVal = maxVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] > highThr )
                        Iout = maxVal;
                    else
                        Iout = midVal;
                }
                else
                {
                    Iout = pstSrc[x];
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 5:  // IVE_THRESH_MODE_MIN_MID_ORI = 0x5,
        /*srcVal <= lowThr, dstVal = minVal; lowThr < srcVal <= highThr, dstVal = midVal; srcVal > highThr, dstVal = srcVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] > highThr )
                        Iout = pstSrc[x];
                    else
                        Iout = midVal;
                }
                else
                {
                    Iout = minVal;
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 6:  // IVE_THRESH_MODE_MIN_ORI_MAX = 0x6,
        /*srcVal <= lowThr, dstVal = minVal; lowThr < srcVal <= highThr, dstVal = srcVal; srcVal > highThr, dstVal = maxVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] > highThr )
                        Iout = maxVal;
                    else
                        Iout = pstSrc[x];
                }
                else
                {
                    Iout = minVal;
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    case 7:  // IVE_THRESH_MODE_ORI_MID_ORI = 0x7,
        /*srcVal <= lowThr, dstVal = srcVal; lowThr < srcVal <= highThr, dstVal = midVal; srcVal > highThr, dstVal = srcVal.*/
        for ( y = 0; ; ++y )
        {
            result = (int)u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                if ( pstSrc[x] > lowThr )
                {
                    if ( pstSrc[x] > highThr )
                        Iout = pstSrc[x];
                    else
                        Iout = midVal;
                }
                else
                {
                    Iout = pstSrc[x];
                }
                pstDst[x] = Iout;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
        break;
    default:
        return result;
    }
    return result;
}