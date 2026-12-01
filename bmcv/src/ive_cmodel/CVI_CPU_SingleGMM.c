#include <stdio.h>
#include <string.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

/*
https://github.com/opencv/opencv/blob/2.4/modules/video/src/bgfg_gaussmix.cpp
*/
int CVI_CPU_SingleGMM(
    uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstModel, uint8_t u8ModelNum,
    uint8_t *pstFg, uint16_t Fg_u16Stride, uint8_t *pstBg, uint16_t Bg_u16Stride,
    uint16_t u0q16LearnRate, uint16_t u0q16BgRatio, uint16_t u8q8VarThr,
    uint32_t u22q10NoiseVar, uint32_t u22q10MaxVar, uint32_t u22q10MinVar, uint16_t u0q16InitWeight,
    uint8_t enDetectShadow, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor)
{
    int result = 0;
    int min_k_Km1;
    uint8_t swapbuf[7];
    uint32_t One_div_wscale, sortKey_k1p1, sortKey_k1;
    int64_t diff;
    int k1, k, kForeground, kHit;
    uint8_t pix;
    uint32_t dw, wsum;
    uint64_t dist2, var;
    uint16_t x, y, w, mu;
    uint8_t *pstBg0;
    uint8_t *mptr;
    uint8_t *pstFg0;
    uint8_t *pstSrc0;

    pstSrc0 = pstSrc;
    pstFg0 = pstFg;
    pstBg0 = pstBg;
    for ( y = 0; y < Src_u16Height ; ++y )
    {
        result = y;
        for ( x = 0; x < Src_u16Width ; ++x )
        {
            kHit = -1;
            kForeground = -1;
            pix = pstSrc0[x];
            wsum = 0;
            mptr = pstModel;
            for ( k = 0; k < u8ModelNum; ++k )
            {
                mptr = &pstModel[7 * k];              // v41 = &mptr[i*7], 7 bytes
                w = mptr[0] + (mptr[1] << 8);
                wsum += w;
                if ( !w )
                    break;  // break condition #1: k will be less than u8ModelNum if break
                mu = mptr[2] + (mptr[3] << 8);
                var = mptr[4] + (mptr[5] << 8) + (mptr[6] << 16);
                diff = (pix << 8) - mu;
                dist2 = (diff * diff + 32) >> 6;
                if ( dist2 < (u8q8VarThr * var + 128) >> 8 )
                {
                    wsum -= w;
                    dw = ((0xFFFF - w) * (uint32_t)u0q16LearnRate + 0x8000) >> 16;
                    w += dw;
                    *(uint16_t *)mptr = w;               // mptr[k].weight = w+dw
                    mu += ((u0q16LearnRate * diff) >> 16);
                    *((uint16_t *)mptr + 1) = mu;        // mptr[k].mean = mu + alpha * diff
                    var = ((var << 16) + (u0q16LearnRate * (dist2 - var))) >> 16;
                    var = MIN2(var, u22q10MaxVar);
                    var = MAX2(var, u22q10MinVar);
                    mptr[4] = (uint8_t)(var & 0xFF);
                    mptr[5] = (uint8_t)((var >> 8) & 0xFF);
                    mptr[6] = (uint8_t)((var >> 16) & 0xFF);
                    for ( k1 = k - 1; k1 >= 0; --k1 )
                    {
                        // if( mptr[k1].sortKey >= mptr[k1+1].sortKey )
                        //     break;
                        // std::swap( mptr[k1], mptr[k1+1] );
                        //
                        sortKey_k1   = pstModel[7 * k1] + (pstModel[7 * k1 + 1] << 8);
                        sortKey_k1p1 = pstModel[7 * k1 + 7] + (pstModel[7 * k1 + 8] << 8);
                        if ( sortKey_k1 > sortKey_k1p1 )
                            break;
                        memcpy(swapbuf, &pstModel[7 * k1], 7);
                        memcpy(&pstModel[7 * k1], &pstModel[7 * k1 + 7], 7);
                        memcpy(&pstModel[7 * k1 + 7], swapbuf, 7);
                    }
                    kHit = k1 + 1;
                    break;
                }
            }
            // k < u8ModelNum: break condition #1
            if ( kHit >= 0 )
            {
                while ( k < u8ModelNum )
                {
                    // wsum += mptr[k].weight;
                    w = pstModel[7 * k] + (pstModel[7 * k + 1] << 8);
                    wsum += w;
                    ++k;
                }
            }
            else
            {
                // kHit = k = std::min(k, K-1);
                // wsum += w0 - mptr[k].weight;
                // mptr[k].weight = w0;
                // mptr[k].mean = pix;
                // mptr[k].var = var0;
                // mptr[k].sortKey = sk0;
                //
                if ( k <= u8ModelNum - 1 )
                    min_k_Km1 = k;
                else
                    min_k_Km1 = u8ModelNum - 1;
                k = min_k_Km1;
                kHit = min_k_Km1;
                w = pstModel[7 * min_k_Km1] + (pstModel[7 * min_k_Km1 + 1] << 8);
                wsum += u0q16InitWeight - w;
                pstModel[7 * k] = u0q16InitWeight;
                pstModel[7 * k + 1] = (u0q16InitWeight >> 8);
                pstModel[7 * k + 3] = pix;
                pstModel[7 * k + 2] = 0;
                var = 4 * u22q10NoiseVar;
                pstModel[7 * k + 6] = (uint8_t)((var >> 16) & 0xFF);
                pstModel[7 * k + 5]  = (uint8_t)((var >> 8) & 0xFF);
                pstModel[7 * k + 4]  = (uint8_t)(var & 0xFF);
            }
            One_div_wscale = wsum;                    // float wscale = 1.f/wsum;
            wsum = 0;
            for ( k = 0; k < u8ModelNum; ++k )
            {
                // wsum += mptr[k].weight *= wscale;
                w = pstModel[7 * k] + (pstModel[7 * k + 1] << 8);
                w = 0xFFFF * (uint32_t)w / One_div_wscale;
                *(uint16_t *)&pstModel[7 * k] = w;         // mptr[k].weight *= wscale;
                wsum += w;
                if ( wsum > u0q16BgRatio && kForeground < 0 )
                    kForeground = k + 1;
            }
            if ( enDetectShadow )
            {
                pstFg0[x] = (kHit < kForeground)? 0 : 0xFF;
                if ( (uint8_t)pstFg0[x] == 0xFF
                        && CVI_CPU_DetectGMMShadow(
                            (uint8_t *)&pstSrc0[x],
                            pstModel,
                            u8ModelNum,
                            0,
                            u0q16BgRatio,
                            u0q8ShadowThr,
                            u8SnsFactor) )
                {
                    pstFg0[x] = 127;
                }
            }
            else
            {
                pstFg0[x] = (kHit >= kForeground)? 0xFF : 0;
            }
            pstBg0[x] = pstModel[3];             // what is it?
            pstModel += 7 * u8ModelNum;
        }
        pstSrc0 += Src_u16Stride;
        pstFg0 += Fg_u16Stride;
        pstBg0 += Bg_u16Stride;
    }
    return result;
}
