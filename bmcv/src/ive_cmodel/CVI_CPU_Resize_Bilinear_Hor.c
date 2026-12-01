#include "cvi_ive_cpu.h"

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
int CVI_CPU_Resize_Bilinear_Hor(
    uint8_t *pstSrc[], uint32_t *pstDst[],
    int count, uint16_t *xofs, uint16_t *alpha, int Src_u16Width, uint16_t Dst_u16Width, uint16_t xmax)
{
    int result;
    uint8_t *Src;
    uint32_t *Dst;
    uint16_t dx;
    int k;

    UNUSED(Src_u16Width);

    // Line: 1830~1850
    for ( k = 0; ; ++k )
    {
        result = k;
        if ( k >= count )
            break;
        Src = (uint8_t *) pstSrc[k];
        Dst = (uint32_t *) pstDst[k];
        for ( dx = 0; dx < xmax; ++dx )
        {
            Dst[dx] = alpha[2 * dx + 1] * Src[xofs[dx] + 1] + alpha[2 * dx] * Src[xofs[dx]];
        }
        while ( dx < Dst_u16Width )
        {
            Dst[dx] = Src[xofs[dx]] << 11;
            ++dx;
        }
    }
    return result;
}
