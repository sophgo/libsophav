#include "cvi_ive_cpu.h"

int CVI_CPU_And(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height)
{
    int result;
    int y;
    int x;

    for ( y = 0; ; ++y )
    {
        result = u16Height;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
            pstDst[x] = pstSrc2[x] & pstSrc1[x];
        pstSrc1 += Src1_u16Stride;
        pstSrc2 += Src2_u16Stride;
        pstDst += Dst_u16Stride;
    }
    return result;
}
