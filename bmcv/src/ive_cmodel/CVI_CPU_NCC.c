#include "cvi_ive_cpu.h"

int CVI_CPU_NCC(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint64_t *u64Numerator, uint64_t *u64QuadSum1, uint64_t *u64QuadSum2,
    uint16_t SrcWidth, uint16_t SrcHeight)
{
    int result;
    uint16_t x;
    uint16_t y;
    uint8_t Isrc2;
    uint8_t Isrc1;

    *u64Numerator = 0;
    *u64QuadSum1 = 0;
    *u64QuadSum2 = 0;
    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= SrcHeight )
            break;
        for ( x = 0; x < SrcWidth; ++x )
        {
            Isrc1 = pstSrc1[x];
            Isrc2 = pstSrc2[x];
            *u64Numerator += Isrc2 * Isrc1;
            *u64QuadSum1 += Isrc1 * Isrc1;
            *u64QuadSum2 += Isrc2 * Isrc2;
        }
        pstSrc1 += Src1_u16Stride;
        pstSrc2 += Src2_u16Stride;
    }
    return result;
}