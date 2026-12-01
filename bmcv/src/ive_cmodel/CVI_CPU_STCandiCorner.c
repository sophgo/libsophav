#include "cvi_ive_cpu.h"

int CVI_CPU_STCandiCorner(
    uint8_t *pstPrev, uint16_t Prev_u16Stride,
    uint8_t *pstCurr, uint16_t Curr_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height)
{
    int result;
    unsigned short x, y;

    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= Src_u16Height )
            break;
        for ( x = 0; x < Src_u16Width; ++x )
        {
            if ( (pstPrev[x + Prev_u16Stride * y] != 0) && (pstPrev[x + Prev_u16Stride * y] == pstCurr[x + Curr_u16Stride * y]) )
                pstDst[x + Dst_u16Stride * y] = pstCurr[x + Curr_u16Stride * y];
            else
                pstDst[x + Dst_u16Stride * y] = 0;
        }
    }
    return result;
}