#include "cvi_ive_cpu.h"

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
int CVI_CPU_Resize_Bilinear_Ver(
    uint32_t *pstSrc[], uint8_t *pstDst, uint16_t *beta, uint16_t u16Width)
{
    int result;
    uint16_t b1;
    uint16_t b0;
    uint32_t *S1;
    uint32_t *S0;
    uint16_t x;

    // Line: 1877~1900
    S0 = pstSrc[0];
    S1 = pstSrc[1];
    b0 = beta[0];
    b1 = beta[1];
    for ( x = 0; ; ++x )
    {
        result = x;
        if ( x >= u16Width )
            break;
        pstDst[x] = ((((S0[x] >> 4) * (uint32_t)b0) >> 16) + (((S1[x] >> 4) * (uint32_t)b1) >> 16) + 2) >> 2;
    }
    return result;
}