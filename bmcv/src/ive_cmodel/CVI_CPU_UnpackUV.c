#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_UnpackUV(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst,
    uint16_t u16Width, uint16_t u16Height)
{
    int result;
    uint8_t *pstDstU, *pstDstV;
    uint16_t y;
    uint16_t x;

    pstDstU = (uint8_t *) &pstDst[0];
    pstDstV = (uint8_t *) &pstDst[u16Height * u16Width];
    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
        {
            pstDstV[x] = pstSrc[2 * x];
            pstDstU[x] = pstSrc[2 * x + 1];
        }
        pstSrc += Src_u16Stride;
        pstDstU += u16Width;
        pstDstV += u16Width;
    }
    return result;
}