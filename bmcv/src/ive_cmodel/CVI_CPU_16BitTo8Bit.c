#include "cvi_ive_cpu.h"
#include <stdlib.h>
#include <stdio.h>

int CVI_CPU_16BitTo8Bit(
    uint16_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t enMode, uint16_t u8Num_div_u16Den, int8_t u8Numerator, int8_t s8Bias)
{
    int result = 0;
    unsigned int x;
    unsigned int y;
    int8_t  *pstDst_0;
    int16_t *pstSrc_0;
    uint8_t  *pstDst_1;
    int16_t *pstSrc_1;
    uint8_t  *pstDst_2;
    int16_t *pstSrc_2;
    uint8_t  *pstDst_3;
    uint16_t *pstSrc_3;
    long Iout_0; // scaled intermediate
    long Iout_1;
    long Iout_2;
    uint8_t  Iout_3;
    int8_t  Iout_4;
    IVE_8BIT_U Iout;

    switch ( enMode )
    {
    case 0: // IVE_16BIT_TO_8BIT_MODE_S16_TO_S8
        pstSrc_0 = (int16_t *) pstSrc;
        pstDst_0 = (int8_t *)  pstDst;
        for ( y = 0; ; ++y )
        {
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                Iout_0 = (long)pstSrc_0[x] * u8Numerator;
                if (Iout_0 >= 0)
                    Iout_1 = (Iout_0 + (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                else
                    Iout_1 = (Iout_0 - (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                if ( Iout_1 <= 127 )
                {
                    if ( Iout_1 >= -128 )
                        Iout_4 = Iout_1;
                    else
                        Iout_4 = -128;
                    Iout.s8Val = Iout_4;
                }
                else
                {
                    Iout.s8Val = 127;
                }
                pstDst_0[x] = Iout.s8Val;
            }
            pstSrc_0 += Src_u16Stride;
            pstDst_0 += Dst_u16Stride;
        }
        break;
    case 1: // IVE_16BIT_TO_8BIT_MODE_S16_TO_U8_ABS
        pstSrc_1 = (int16_t *) pstSrc;
        pstDst_1 = (uint8_t *)  pstDst;
        for ( y = 0; ; ++y )
        {
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                // abs(round(a/b * input)) saturated to uint8
                Iout_0 = (long)pstSrc_1[x] * u8Numerator;
                if (Iout_0 >= 0)
                    Iout_1 = (Iout_0 + (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                else
                    Iout_1 = (Iout_0 - (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                if ( abs(Iout_1) <= 255 )
                {
                    if ( abs(Iout_1) >= 0 )
                        Iout_3 = abs(Iout_1);
                    else
                        Iout_3 = 0;
                    Iout.u8Val = Iout_3;
                }
                else
                {
                    Iout.u8Val = 255;
                }
                pstDst_1[x] = Iout.u8Val;
            }
            pstSrc_1 += Src_u16Stride;
            pstDst_1 += Dst_u16Stride;
        }
        break;
    case 2: // IVE_16BIT_TO_8BIT_MODE_S16_TO_U8_BIAS
        pstSrc_2 = (int16_t *) pstSrc;
        pstDst_2 = (uint8_t *)  pstDst;
        for ( y = 0; ; ++y )
        {
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                // round(a/b * input) + bias, saturated to uint8
                Iout_0 = (long)pstSrc_2[x] * u8Numerator;
                if (Iout_0 >= 0)
                    Iout_1 = (Iout_0 + (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                else
                    Iout_1 = (Iout_0 - (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den;
                Iout_2 = Iout_1 + s8Bias;
                if ( Iout_2 <= 255 )
                {
                    if ( Iout_2 >= 0 )
                        Iout_3 = Iout_1 + s8Bias;
                    else
                        Iout_3 = 0;
                    Iout.u8Val = Iout_3;
                }
                else
                {
                    Iout.u8Val = 255;
                }
                pstDst_2[x] = Iout.u8Val;
            }
            pstSrc_2 += Src_u16Stride;
            pstDst_2 += Dst_u16Stride;
        }
        break;
    case 3: // IVE_16BIT_TO_8BIT_MODE_U16_TO_U8
        pstSrc_3 = (uint16_t *) pstSrc;
        pstDst_3 = (uint8_t *)  pstDst;
        for ( y = 0; ; ++y )
        {
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                // round(a/b * input) saturated to uint8
                Iout_0 = (long)pstSrc_3[x] * u8Numerator;
                Iout_1 = (Iout_0 + (u8Num_div_u16Den >> 1)) / u8Num_div_u16Den; // input is unsigned, so non-negative
                if ( Iout_1 >= 255 )
                    Iout_3 = 255;
                else
                    Iout_3 = (uint8_t)Iout_1;
                pstDst_3[x] = Iout_3;
            }
            pstSrc_3 += Src_u16Stride;
            pstDst_3 += Dst_u16Stride;
        }
        break;
    default:
        printf(" not support input mode\n");
        return -1;
    }
    return result;
}
