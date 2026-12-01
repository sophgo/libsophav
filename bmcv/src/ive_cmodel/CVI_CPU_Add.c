#include "cvi_ive_cpu.h"
#include <stdint.h>

int CVI_CPU_Add(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    CVI_U0Q16 u0q16X, CVI_U0Q16 u0q16Y,
    uint8_t round_mode)
{
    uint16_t y;
    uint16_t x;
    int result = 0 ;
    const uint32_t round_offset = (round_mode == 1) ? 32768 : 0;
    for (y = 0; y < u16Height; ++y)
    {
        result = u16Height;
        for (x = 0; x < u16Width; ++x) {
            uint32_t temp = (uint32_t)u0q16Y * pstSrc2[x] + (uint32_t)u0q16X * pstSrc1[x];
            temp += round_offset;
            pstDst[x] = (uint8_t)(temp >> 16);
        }
        pstSrc1 += Src1_u16Stride;
        pstSrc2 += Src2_u16Stride;
        pstDst += Dst_u16Stride;
    }
    return result;
}
