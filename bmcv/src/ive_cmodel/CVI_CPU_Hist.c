#include "cvi_ive_cpu.h"
#include <string.h>

int CVI_CPU_Hist(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint32_t *pstDst, uint16_t u16Width, uint16_t u16Height)
{
    int result;
    int x, y;

    memset((char *)pstDst, 0, 256 * sizeof(uint32_t));
    for ( y = 0; ; ++y )
    {
        result = u16Height;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
            ++pstDst[pstSrc[x]];
        pstSrc += Src_u16Stride;
    }
    return result;
}