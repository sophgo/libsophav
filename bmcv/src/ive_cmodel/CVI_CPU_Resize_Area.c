#include "cvi_ive_cpu.h"
#include "stdlib.h"
/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
int CVI_CPU_Resize_Area(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t *xtab, unsigned int xtab_size,
    uint16_t *ytab, int ytab_size,
    uint16_t j_start, uint16_t j_end, uint16_t *buf_nouse)
{
    int result;
    uint16_t beta;
    uint16_t dx, dy, sy;
    uint16_t dxn, alpha, sx;
    uint16_t prev_dy;
    uint16_t k, j;
    uint8_t *S;
    uint32_t *sum, sum_dx;

    UNUSED(Src_u16Width);
    UNUSED(Src_u16Height);
    UNUSED(Dst_u16Height);
    UNUSED(ytab_size);
    UNUSED(buf_nouse);

    uint32_t *buf;
    buf = (uint32_t*) malloc (sizeof(uint32_t)*Dst_u16Width*2);


    // Line: 3035~3139
    sum = &buf[Dst_u16Width];
    prev_dy = ytab[3 * j_start + 1];

    for ( dx = 0; dx < Dst_u16Width; ++dx )
        sum[dx] = 0;

    for ( j = j_start; j < j_end; ++j )     // j_start = tabofs[range.start], j_end = tabofs[range.end]
    {
        beta = ytab[3 * j + 2];             // alpha
        dy   = ytab[3 * j + 1];             // di
        sy   = ytab[3 * j];                 // si
        S = &pstSrc[sy * Src_u16Stride];

        for ( dx = 0; dx < Dst_u16Width; ++dx )
            buf[dx] = 0;

        for ( k = 0; k < xtab_size; ++k )
        {
            dxn   = xtab[3 * k + 1];
            alpha = xtab[3 * k + 2];
            sx    = xtab[3 * k];
            buf[dxn] += alpha * S[sx];
        }

        if ( dy == prev_dy )
        {
            for ( dx = 0; dx < Dst_u16Width; ++dx )
                sum[dx] += (buf[dx] * beta) >> 11;
        }
        else
        {
            for ( dx = 0; dx < Dst_u16Width; ++dx )
            {
                // saturate value check
                sum_dx = (sum[dx] + 1024) >> 11;
                sum_dx = (sum_dx > 0xFF)?   0xFF : sum_dx;
                pstDst[prev_dy * Dst_u16Stride + dx] = sum_dx;
                sum[dx] = (buf[dx] * beta) >> 11;
            }
            prev_dy = dy;
        }
    }
    for ( dx = 0; ; ++dx )
    {
        result = dx;
        if ( dx >= Dst_u16Width )
            break;

        // saturate value check
        sum_dx = (sum[dx] + 1024) >> 11;
        sum_dx = (sum_dx > 0xFF)?   0xFF : sum_dx;
        pstDst[prev_dy * Dst_u16Stride + dx] = sum_dx;
    }
    return result;
}
