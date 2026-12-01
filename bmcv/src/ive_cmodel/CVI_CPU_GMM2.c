#include "cvi_ive_cpu.h"

/*
https://github.com/opencv/opencv/blob/master/modules/video/src/bgfg_gaussmix2.cpp
MOG2Invoker -> operator()
*/
int CVI_CPU_GMM2(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t *pstFactor, uint16_t Factor_u16Stride,
    uint8_t *pstFg, uint16_t Fg_u16Stride,
    uint8_t *pstBg, uint16_t FgBg_u16Stride,
    uint8_t *pstMatchModelInfo, uint16_t MatchModelInfo_u16Stride, uint8_t *pstModel,
    uint8_t u8ModelNum, uint16_t u16LifeThr,
    uint16_t u16FreqInitVal, uint16_t u16FreqReduFactor, uint16_t u16FreqAddFactor, uint16_t u16FreqThr,
    uint16_t u16VarRate, uint16_t u9q7MaxVar, uint16_t u9q7MinVar,
    uint8_t u8GlbSnsFactor, uint8_t enSnsFactorMode, uint16_t u16GlbLifeUpdateFactor, uint8_t enLifeUpdateFactorMode,
    uint16_t ncols, uint16_t nrows, uint8_t IsU8C3)
{
    int result;
    uint16_t *pstFactor0;
    uint8_t *pstMatchModelInfo0;
    uint8_t *pstFg0;
    uint16_t u16LifeUpdateFactor;
    uint8_t u8SnsFactor;
    unsigned int y;
    unsigned int x;

    for ( y = 0; ; ++y )
    {
        result = nrows;
        if ( y >= nrows )
            break;
        for ( x = 0; x < ncols; ++x )
        {
            pstFg0 = &pstFg[y * Fg_u16Stride + x];
            pstMatchModelInfo0 = &pstMatchModelInfo[y * MatchModelInfo_u16Stride + x];
            pstFactor0 = &pstFactor[y * Factor_u16Stride + x];
            if ( enSnsFactorMode )
                u8SnsFactor = *pstFactor0;
            else
                u8SnsFactor = u8GlbSnsFactor;
            if ( enLifeUpdateFactorMode )
                u16LifeUpdateFactor = (*pstFactor0 & 0xFF00) >> 8;
            else
                u16LifeUpdateFactor = u16GlbLifeUpdateFactor;
            if ( IsU8C3 )
                CVI_CPU_Gmm2_Pixel_Mog(
                    &pstSrc[3 * x + 3 * y * Src_u16Stride],
                    &pstSrc[3 * x + 1 + 3 * y * Src_u16Stride],
                    &pstSrc[3 * x + 2 + 3 * y * Src_u16Stride],
                    pstFg0,
                    &pstBg[3 * x + 3 * y * FgBg_u16Stride],
                    &pstBg[3 * x + 1 + 3 * y * FgBg_u16Stride],
                    &pstBg[3 * x + 2 + 3 * y * FgBg_u16Stride],
                    pstMatchModelInfo0,
                    u16LifeUpdateFactor,
                    u8SnsFactor,
                    &pstModel[12 * u8ModelNum * (x + y * ncols)],
                    u8ModelNum,
                    u16VarRate,
                    u9q7MaxVar,
                    u9q7MinVar,
                    u16FreqReduFactor,
                    u16FreqThr,
                    u16FreqAddFactor,
                    u16FreqInitVal,
                    u16LifeThr,
                    12u,
                    IsU8C3);
            else
                CVI_CPU_Gmm2_Pixel_Mog(
                    &pstSrc[y * Src_u16Stride + x],
                    0,
                    0,
                    pstFg0,
                    &pstBg[y * FgBg_u16Stride + x],
                    0,
                    0,
                    pstMatchModelInfo0,
                    u16LifeUpdateFactor,
                    u8SnsFactor,
                    &pstModel[8 * u8ModelNum * (x + y * ncols)],
                    u8ModelNum,
                    u16VarRate,
                    u9q7MaxVar,
                    u9q7MinVar,
                    u16FreqReduFactor,
                    u16FreqThr,
                    u16FreqAddFactor,
                    u16FreqInitVal,
                    u16LifeThr,
                    8u,
                    0);
        }
    }
    return result;
}