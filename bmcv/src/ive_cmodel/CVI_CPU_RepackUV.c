#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_RepackUV(
    uint8_t *pstSrc,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height)
{
    int result;
    uint8_t *pstSrcU;
    uint8_t *pstSrcV;
    uint16_t y;
    uint16_t x;

    pstSrcU = &pstSrc[0];
    pstSrcV = &pstSrc[u16Height * u16Width];
    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
        {
            pstDst[2 * x] = pstSrcV[x];
            pstDst[2 * x + 1] = pstSrcU[x];
        }
        pstSrcU += u16Width;
        pstSrcV += u16Width;
        pstDst += Dst_u16Stride;
    }
    return result;
}