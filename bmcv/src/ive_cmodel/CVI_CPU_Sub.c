#include "cvi_ive_cpu.h"
#include <stdlib.h>

int CVI_CPU_Sub(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t enMode)
{
    int result;
    uint16_t y;
    uint16_t x;

    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
        {
            if ( enMode )
                pstDst[x] = (pstSrc1[x] - pstSrc2[x]) >> 1;
            else
                pstDst[x] = abs(pstSrc1[x] - pstSrc2[x]);
        }
        pstSrc1 += Src1_u16Stride;
        pstSrc2 += Src2_u16Stride;
        pstDst += Dst_u16Stride;
    }
    return result;
}
