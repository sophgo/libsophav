#include <stdio.h>
#include <stdlib.h>
#include "cvi_ive_cpu.h"

int CVI_CPU_MagAndAng_Top(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t *pstDstMag, uint16_t DstMag_u16Stride,
    uint8_t *pstDstAng, uint16_t DstAng_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint16_t u16Thr, IVE_MAG_AND_ANG_OUT_CTRL_E enOutCtrl)
{

    if ( enOutCtrl < 2 )
    {
        if ( enOutCtrl == IVE_MAG_AND_ANG_OUT_CTRL_MAG_AND_ANG )
        {
            CVI_CPU_Sobel(
                pstSrc,
                Src_u16Stride,
                pstDstMag,
                DstMag_u16Stride,
                pstDstAng,
                DstAng_u16Stride,
                0,
                0,
                0,
                0,
                u16Width,
                u16Height,
                as8Mask,
                u16Thr);
        }
        else    // IVE_MAG_AND_ANG_OUT_CTRL_MAG
        {
            CVI_CPU_Sobel(
                pstSrc,
                Src_u16Stride,
                pstDstMag,
                DstMag_u16Stride,
                0,
                0,
                0,
                0,
                0,
                0,
                u16Width,
                u16Height,
                as8Mask,
                u16Thr);
        }
        return 0;
    }
    return -1;
}