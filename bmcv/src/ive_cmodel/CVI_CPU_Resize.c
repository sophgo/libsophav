#include "cvi_ive_cpu.h"

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
void CVI_CPU_Resize(
    uint8_t **pstSrc, uint16_t *Src_u16Stride,
    uint8_t **pstDst, uint16_t *Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t scale_x, uint16_t scale_y,
    uint8_t nChannels, IVE_RESIZE_MODE_E enMode)
{
    int c;

    // U8C1         : nChannels = 1
    // U8C3_PLANAR  : nChannels = 3
    for ( c = 0; c < nChannels; ++c )
    {
        CVI_CPU_ResizeUnit(
            (uint8_t *)pstSrc[c],
            Src_u16Stride[c],
            (uint8_t *)pstDst[c],
            Dst_u16Stride[c],
            Src_u16Width,
            Src_u16Height,
            Dst_u16Width,
            Dst_u16Height,
            scale_x,
            scale_y,
            enMode);
    }
}