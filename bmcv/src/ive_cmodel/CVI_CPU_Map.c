#include "cvi_ive_cpu.h"

int CVI_CPU_Map(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint8_t *pstMap, IVE_MAP_MODE_E enMode,
    uint16_t u16Width, uint16_t u16Height)
{
    int result;
    uint8_t  *pstDst_0;
    int16_t *pstDst_1;
    uint16_t *pstDst_2;
    uint8_t  *pstMap_0;
    int16_t *pstMap_1;
    uint16_t *pstMap_2;
    int x, y;

    result = enMode;
    if ( enMode )
    {
        if ( enMode == 1 )                          // IVE_MAP_MODE_S16
        {
            pstDst_1 = (int16_t *) pstDst;
            pstMap_1 = (int16_t *) pstMap;
            for ( y = 0; ; ++y )
            {
                result = y;
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width; ++x )
                    pstDst_1[x] = pstMap_1[pstSrc[x]];
                pstSrc += Src_u16Stride;
                pstDst_1 += Dst_u16Stride;
            }
        }
        else if ( enMode == 2 )                     // IVE_MAP_MODE_U16
        {
            pstDst_2 = (uint16_t *) pstDst;
            pstMap_2 = (uint16_t *) pstMap;
            for ( y = 0; ; ++y )
            {
                result = y;
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width; ++x )
                    pstDst_2[x] = pstMap_2[pstSrc[x]];
                pstSrc += Src_u16Stride;
                pstDst_2 += Dst_u16Stride;
            }
        }
    }
    else                                          // IVE_MAP_MODE_U8
    {
        pstDst_0 = (uint8_t *) pstDst;
        pstMap_0 = (uint8_t *) pstMap;
        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y >= (int)u16Height )
                break;
            for ( x = 0; x < (int)u16Width; ++x )
                pstDst_0[x] = pstMap_0[pstSrc[x]];
            pstSrc += Src_u16Stride;
            pstDst_0 += Dst_u16Stride;
        }
    }
    return result;
}