#include "cvi_ive_cpu.h"

int CVI_CPU_GMM(
    uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstModel, uint8_t u8ModelNum,
    uint8_t *pstFg, uint16_t Fg_u16Stride, uint8_t *pstBg, uint16_t Bg_u16Stride,
    uint16_t u0q16LearnRate, uint16_t u0q16BgRatio, uint16_t u8q8VarThr,
    uint32_t u22q10NoiseVar, uint32_t u22q10MaxVar, uint32_t u22q10MinVar, uint16_t u0q16InitWeight,
    uint8_t enDetectShadow, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor, uint8_t IsU8C3)
{
    int result;

    if ( IsU8C3 )
        result = CVI_CPU_RGBGMM(
                     pstSrc,
                     Src_u16Stride,
                     Src_u16Width,
                     Src_u16Height,
                     pstModel,
                     u8ModelNum,
                     pstFg,
                     Fg_u16Stride,
                     pstBg,
                     Bg_u16Stride,
                     u0q16LearnRate,
                     u0q16BgRatio,
                     u8q8VarThr,
                     u22q10NoiseVar,
                     u22q10MaxVar,
                     u22q10MinVar,
                     u0q16InitWeight,
                     enDetectShadow,
                     u0q8ShadowThr,
                     u8SnsFactor);
    else
        result = CVI_CPU_SingleGMM(
                     pstSrc,
                     Src_u16Stride,
                     Src_u16Width,
                     Src_u16Height,
                     pstModel,
                     u8ModelNum,
                     pstFg,
                     Fg_u16Stride,
                     pstBg,
                     Bg_u16Stride,
                     u0q16LearnRate,
                     u0q16BgRatio,
                     u8q8VarThr,
                     u22q10NoiseVar,
                     u22q10MaxVar,
                     u22q10MinVar,
                     u0q16InitWeight,
                     enDetectShadow,
                     u0q8ShadowThr,
                     u8SnsFactor);
    return result;
}