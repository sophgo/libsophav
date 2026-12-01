#include <stdlib.h>
#include <string.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
int CVI_CPU_Resize_Bilinear(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t xmax, uint16_t *alpha, uint16_t *beta,
    uint16_t *xofs, uint16_t *yofs, int ksize, uint32_t *buffer_data)
{
    int result;
    int k, k0, k1;
    int max_k1_k;
    int min_k0_k;
    uint16_t dy;
    int ksize2;
    int sy;
    int sy0;
    int prev_sy[20];
    uint32_t *rows[16];
    uint8_t  *srows[16];

    UNUSED(Src_u16Width);
    UNUSED(Dst_u16Stride);

    // Line: 2124~2171
    memset(srows, 0, 16 * sizeof(uint8_t *));
    memset(rows, 0, 16 * sizeof(uint32_t *));
    for ( k = 0; k < ksize; ++k )
    {
        prev_sy[k] = -1;
        rows[k] = (uint32_t *) (&buffer_data[k * Dst_u16Width]); // rows[k] = _buffer.data() + Dst_u16Width*k;
    }
    ksize2 = ksize >> 1;
    for ( dy = 0; ; ++dy )
    {
        result = dy;
        if ( dy >= Dst_u16Height )
            break;
        sy0 = yofs[dy];
        k0 = ksize;
        k1 = 0;
        for ( k = 0; k < ksize; ++k )         // k -> k
        {
            sy = sy0 - ksize2 + k + 1;
            sy = (sy > Src_u16Height -1)? (Src_u16Height - 1) : (sy < 0)? 0 : sy;
            max_k1_k = MAX2(k1, k);
            for ( k1 = max_k1_k; k1 < ksize; ++k1 )// Line: 2151
            {
                if ( sy == prev_sy[k1] )
                {
                    if ( k1 > k )
                        memcpy(rows[k], rows[k1], 4 * Dst_u16Width);
                    break;
                }
            }
            if ( k1 == ksize )
            {
                min_k0_k = MIN2(k0, k);
                k0 = min_k0_k;
            }
            srows[k] = (uint8_t *) ( &pstSrc[sy * Src_u16Stride] );
            prev_sy[k] = sy;
        }
        if ( k0 < ksize )
            CVI_CPU_Resize_Bilinear_Hor(
                &srows[k0],
                &rows[k0],
                ksize - k0,
                xofs,
                alpha,
                Src_u16Width,
                Dst_u16Width,
                xmax);
        CVI_CPU_Resize_Bilinear_Ver(rows, &pstDst[dy * Dst_u16Stride], beta, Dst_u16Width);
        beta += ksize;
    }
    return result;
}
