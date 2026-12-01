#include "cvi_ive_cpu.h"

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
int CVI_CPU_Resize_AreaFast(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t *ofs, uint16_t *xofs, uint16_t scale_x, uint32_t scale_y, uint16_t area)
{
    int result;
    uint32_t Iout;
    uint16_t scale;
    uint16_t k;
    uint32_t sum;
    uint16_t dx, dy;

    UNUSED(Src_u16Width);
    UNUSED(Src_u16Height);

    scale = (1024 / scale_y * (1024 / scale_x)) >> 10;
    for ( dy = 0; ; ++dy )
    {
        result = dy;
        if ( dy >= Dst_u16Height )
            break;
        for ( dx = 0; dx < Dst_u16Width; ++dx )
        {
            sum = 0;
            for ( k = 0; k < area; ++k )
                sum += pstSrc[(scale_y * dy) * Src_u16Stride// sy0 (Line: 2954)
                              + xofs[dx]     // xofs[dx]
                              + ofs[k] ];   // ofs[k]
            Iout = (sum * scale + 512) >> 10;
            Iout = (Iout > 255)?    255 : Iout;

            pstDst[dy * Dst_u16Stride + dx] = Iout;
        }
    }
    return result;
}
