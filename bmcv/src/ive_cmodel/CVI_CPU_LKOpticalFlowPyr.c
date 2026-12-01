#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )
#define abs(a)      (( (a) < 0 ) ? (-(a)) : (a))

/*
https://github.com/opencv/opencv/blob/master/modules/video/src/lkpyramid.cpp
*/
int CVI_CPU_LKOpticalFlowPyr(
    uint8_t **astSrcPrevPyr, uint16_t *SrcPrevPyr_u16Stride,
    uint8_t **astSrcNextPyr, uint16_t *SrcNextPyr_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height, uint8_t u8MaxLevel,
    IVE_POINT_S25Q7_S *pstPrevPts, IVE_POINT_S25Q7_S *pstNextPts,
    uint8_t *pstStatus, uint16_t *pstErr,
    uint16_t u16PtsNum, uint8_t u8IterCnt, uint8_t u0q8Eps, uint8_t u0q8MinEigThr,
    uint8_t bUseInitFlow, uint8_t enOutMode)
{
    int result;
    int rounding_factor;
    int px0, py0, px1, py1;
    int xmin, ymin, xmax, ymax;
    int OutOfRange;
    int errval;
    int X, Y;
    int prevDelta_x, prevDelta_y;
    int delta_x, delta_y;
    int64_t norm_factor0;
    int64_t delta_x0, delta_y0;
    int64_t delta_x1, delta_y1;
    int64_t qb0, qb1, D;
    int64_t A11, A12, A22;
    int diff;
    int i, k, l, x, y, level;
    int win_top, win_left;
    int inextPt_x0, inextPt_y0, iprevPt_x0, iprevPt_y0;
    int nextPt_x0, nextPt_y0, prevPt_x0, prevPt_y0;
    int iw00, iw01, iw10, iw11;
    int SrcWidth[8], SrcHeight[8];
    int Iptr[7][7], Jptr[7][7];
    int dIptr_H[7][7], dIptr_V[7][7];
    int DerivI_H_9x9[9][9], DerivI_V_9x9[9][9];
    uint8_t SrcCurBuf_11x11[11][11];
    uint8_t *pstSrcPrev, *pstSrcNext;

    pstSrcPrev = 0;
    pstSrcNext = 0;
    for ( i = 0; i <= (int)u8MaxLevel; ++i )
    {
        SrcWidth[i] = (int)(Src_u16Width >> i);
        SrcHeight[i] = (int)(Src_u16Height >> i);
    }
    for ( i = 0; i < (int)u16PtsNum; ++i )
    {
        // (x,y) in format s25q7 => <<10 >> 10 to have s15q7
        pstPrevPts[i].s25q7X = ((pstPrevPts[i].s25q7X << 10) >> 10);
        pstPrevPts[i].s25q7Y = ((pstPrevPts[i].s25q7Y << 10) >> 10);
        pstNextPts[i].s25q7X = ((pstNextPts[i].s25q7X << 10) >> 10);
        pstNextPts[i].s25q7Y = ((pstNextPts[i].s25q7Y << 10) >> 10);
    }
    if ( enOutMode == 2 )
        memset(pstErr, 0, 2 * u16PtsNum);
    if ( enOutMode )
        memset(pstStatus, 1, u16PtsNum);
    for ( level = (int)u8MaxLevel; level >= 0; --level )
    {
        pstSrcPrev = astSrcPrevPyr[level];
        pstSrcNext = astSrcNextPyr[level];
        for ( i = 0; i < (int)u16PtsNum; ++i )
        {
            X = 0;
            Y = 0;
            if ( level - 1 < 0 )
                rounding_factor = 0;
            else
                rounding_factor = 1 << (level - 1);
            prevPt_x0 = (rounding_factor + (int)pstPrevPts[i].s25q7X) >> level;
            prevPt_y0 = (rounding_factor + (int)pstPrevPts[i].s25q7Y) >> level;
            if ( level == (int)u8MaxLevel )
            {
                if ( bUseInitFlow )
                {
                    nextPt_x0 = (rounding_factor + (int)pstNextPts[i].s25q7X) >> level;
                    nextPt_y0 = (rounding_factor + (int)pstNextPts[i].s25q7Y) >> level;
                }
                else
                {
                    nextPt_x0 = (rounding_factor + (int)pstPrevPts[i].s25q7X) >> level;
                    nextPt_y0 = (rounding_factor + (int)pstPrevPts[i].s25q7Y) >> level;
                }
            }
            else
            {
                nextPt_x0 = 2 * (int)pstNextPts[i].s25q7X;
                nextPt_y0 = 2 * (int)pstNextPts[i].s25q7Y;
            }
            inextPt_x0 = nextPt_x0 >> 7;
            inextPt_y0 = nextPt_y0 >> 7;

            pstNextPts[i].s25q7X = (CVI_S25Q7)nextPt_x0;
            pstNextPts[i].s25q7Y = (CVI_S25Q7)nextPt_y0;
            iprevPt_x0 = prevPt_x0 >> 7;
            iprevPt_y0 = prevPt_y0 >> 7;
            if ( iprevPt_x0 <= (SrcWidth[level] - 1) && iprevPt_y0 <= (SrcHeight[level] - 1) )
            {
                iw00 = (((128 - (prevPt_y0 & 0x7F)) * (128 - (prevPt_x0 & 0x7F)) + 64) >> 7);
                iw01 = (((128 - (prevPt_y0 & 0x7F)) * (prevPt_x0 & 0x7F)) + 64) >> 7;
                iw10 = (((prevPt_y0 & 0x7F) * (128 - (prevPt_x0 & 0x7F))) + 64) >> 7;
                if ( iw10 + iw01 + iw00 <= 128 )
                {
                    iw11 = 128 - iw00 - iw01 - iw10;
                }
                else
                {
                    iw10 = 128 - iw00 - iw01;
                    iw11 = 0;
                }
                win_left = iprevPt_x0 - 5;
                win_top  = iprevPt_y0 - 5;
                for ( y = 0; y < 11; ++y )
                {
                    for ( x = 0; x < 11; ++x )
                    {
                        py0 = MIN2( (SrcHeight[level] - 1), MAX2(0, y + win_top));
                        px0 = MIN2( (SrcWidth[level] - 1), MAX2(0, x + win_left));
                        SrcCurBuf_11x11[y][x] = pstSrcPrev[px0 + (int)SrcPrevPyr_u16Stride[level] * py0];
                    }
                }
                for ( y = 0; y < 9; ++y )
                {
                    for ( x = 0; x < 9; ++x )
                    {
                        DerivI_H_9x9[y][x] = 3 * (int)SrcCurBuf_11x11[y + 2][x + 2]
                                          + 10 * (int)SrcCurBuf_11x11[y + 1][x + 2]
                                          +  3 * (int)SrcCurBuf_11x11[y][x + 2]
                                          -  3 * (int)SrcCurBuf_11x11[y][x]
                                          - 10 * (int)SrcCurBuf_11x11[y + 1][x]
                                          -  3 * (int)SrcCurBuf_11x11[y + 2][x];
                        DerivI_V_9x9[y][x] = 3 * (int)SrcCurBuf_11x11[y + 2][x + 2]
                                          + 10 * (int)SrcCurBuf_11x11[y + 2][x + 1]
                                          +  3 * (int)SrcCurBuf_11x11[y + 2][x]
                                          -  3 * (int)SrcCurBuf_11x11[y][x]
                                          - 10 * (int)SrcCurBuf_11x11[y][x + 1]
                                          -  3 * (int)SrcCurBuf_11x11[y][x + 2];
                    }
                }
                A22 = A12 = A11 = 0;
                win_left = iprevPt_x0 - 3;
                win_top  = iprevPt_y0 - 3;
                for ( y = 0; y < 7; ++y )
                {
                    for ( x = 0; x < 7; ++x )
                    {
                        py0 = MIN2( (SrcHeight[level] - 1), MAX2(0, y + win_top));
                        px0 = MIN2( (SrcWidth[level] - 1),  MAX2(0, x + win_left));
                        py1 = MIN2( (SrcHeight[level] - 1), MAX2(0, y + win_top + 1));
                        px1 = MIN2( (SrcWidth[level] - 1),  MAX2(0, x + win_left + 1));
                        Iptr[y][x] = (((int)pstSrcPrev[px1 + (int)SrcPrevPyr_u16Stride[level] * py1] * iw11
                                     + (int)pstSrcPrev[px0 + (int)SrcPrevPyr_u16Stride[level] * py1] * iw10
                                     + (int)pstSrcPrev[px1 + (int)SrcPrevPyr_u16Stride[level] * py0] * iw01
                                     + (int)pstSrcPrev[px0 + (int)SrcPrevPyr_u16Stride[level] * py0] * iw00)
                                     + 2) >> 2;
                        dIptr_H[y][x] = DerivI_H_9x9[y + 2][x + 2] * iw11
                                      + DerivI_H_9x9[y + 2][x + 1] * iw10
                                      + DerivI_H_9x9[y + 1][x + 2] * iw01
                                      + DerivI_H_9x9[y + 1][x + 1] * iw00;
                        if ( dIptr_H[y][x] < 0 )
                            dIptr_H[y][x] = ((dIptr_H[y][x] - 64) >> 7) + 1;
                        else
                            dIptr_H[y][x] = (dIptr_H[y][x] + 64) >> 7;

                        dIptr_V[y][x] = DerivI_V_9x9[y + 2][x + 2] * iw11
                                      + DerivI_V_9x9[y + 2][x + 1] * iw10
                                      + DerivI_V_9x9[y + 1][x + 2] * iw01
                                      + DerivI_V_9x9[y + 1][x + 1] * iw00;
                        if ( dIptr_V[y][x] < 0 )
                            dIptr_V[y][x] = ((dIptr_V[y][x] - 64) >> 7) + 1;
                        else
                            dIptr_V[y][x] = (dIptr_V[y][x] + 64) >> 7;

                        A22 = A22 + (int64_t)dIptr_H[y][x] * (int64_t)dIptr_H[y][x];
                        A12 = A12 + (int64_t)dIptr_V[y][x] * (int64_t)dIptr_H[y][x];
                        A11 = A11 + (int64_t)dIptr_V[y][x] * (int64_t)dIptr_V[y][x];
                    }
                }
                D = A22 * A11 - A12 * A12;
                if (   (A22 + A11 - ((98 * (int64_t)u0q8MinEigThr) >> 8)) >= 0
                    && (A11 * A22 - ((49 * (int64_t)u0q8MinEigThr * (A22 + A11)) >> 8)) >=
                       (A12 * A12 - (((int64_t)u0q8MinEigThr * 2401 * (int64_t)u0q8MinEigThr) >> 16))
                    && D > 0 )
                {
                    for ( k = 0; D >> k; ++k ) {}    // find k until D >> k == 0
                    prevDelta_x = 0;
                    prevDelta_y = 0;
                    OutOfRange = 0;
                    for ( l = 0; l < (int)u8IterCnt; ++l )
                    {
                        inextPt_x0 = nextPt_x0 >> 7;
                        inextPt_y0 = nextPt_y0 >> 7;
                        if ( inextPt_x0 > SrcWidth[level] - 1 || inextPt_y0 > SrcHeight[level] - 1 )
                        {
                            if ( !level && enOutMode )
                                pstStatus[i] = 0;
                            break;
                        }
                        iw00 = ((128 - (nextPt_y0 & 0x7F)) * (128 - (nextPt_x0 & 0x7F)) + 64) >> 7;// Line: 507
                        iw01 = ((128 - (nextPt_y0 & 0x7F)) * (nextPt_x0 & 0x7F) + 64) >> 7;
                        iw10 = ((nextPt_y0 & 0x7F) * (128 - (nextPt_x0 & 0x7F)) + 64) >> 7;
                        if ( iw10 + iw01 + iw00 <= 128 )
                        {
                            iw11 = 128 - iw00 - iw01 - iw10;
                        }
                        else
                        {
                            iw10 = 128 - iw00 - iw01;
                            iw11 = 0;
                        }
                        qb0 = 0;                         // Line: 512
                        qb1 = 0;
                        win_left = inextPt_x0 - 3;
                        win_top = inextPt_y0 - 3;
                        for ( y = 0; y < 7; ++y )
                        {
                            for ( x = 0; x < 7; ++x )
                            {
                                py0 = MIN2( (SrcHeight[level] - 1), MAX2(0, y + win_top));
                                px0 = MIN2( (SrcWidth[level] - 1),  MAX2(0, x + win_left));
                                py1 = MIN2( (SrcHeight[level] - 1), MAX2(0, y + win_top + 1));
                                px1 = MIN2( (SrcWidth[level] - 1),  MAX2(0, x + win_left + 1));

                                Jptr[y][x] = (((int)pstSrcNext[px1 + ((int)SrcNextPyr_u16Stride[level]) * py1] * iw11
                                             + (int)pstSrcNext[px0 + ((int)SrcNextPyr_u16Stride[level]) * py1] * iw10
                                             + (int)pstSrcNext[px1 + ((int)SrcNextPyr_u16Stride[level]) * py0] * iw01
                                             + (int)pstSrcNext[px0 + ((int)SrcNextPyr_u16Stride[level]) * py0] * iw00)
                                             + 2) >> 2;
                                diff = Jptr[y][x] - Iptr[y][x];
                                qb0 = qb0 + (int64_t)diff * (int64_t)dIptr_H[y][x];
                                qb1 = qb1 + (int64_t)diff * (int64_t)dIptr_V[y][x];
                            }
                        }
                        delta_x0 = A12 * qb1 - A11 * qb0;
                        delta_y0 = A12 * qb0 - A22 * qb1;
                        if ( k <= 31 )
                        {
                            if ( k <= 24 )
                            {
                                norm_factor0 = A22 * A11 - A12 * A12;
                                delta_x1 = delta_x0 << 7;
                                delta_y1 = delta_y0 << 7;
                            }
                            else
                            {
                                norm_factor0 = D >> (k - 24);
                                delta_x1 = delta_x0 << (31 - k);
                                delta_y1 = delta_y0 << (31 - k);
                            }
                        }
                        else
                        {
                            norm_factor0 = D >> (k - 24);
                            delta_x1 = delta_x0 >> (k - 31);
                            delta_y1 = delta_y0 >> (k - 31);
                        }
                        if ( abs(delta_x1) >> 36 || abs(delta_y1) >> 36 )
                        {
                            if ( !level && enOutMode )
                                pstStatus[i] = 0;
                            break;
                        }
                        delta_x = (int)(delta_x1 / norm_factor0);
                        delta_y = (int)(delta_y1 / norm_factor0);
                        nextPt_x0 = nextPt_x0 + delta_x;
                        nextPt_y0 = nextPt_y0 + delta_y;
                        X = X + delta_x;
                        Y = Y+ delta_y;
                        pstNextPts[i].s25q7X = nextPt_x0;
                        pstNextPts[i].s25q7Y = nextPt_y0;
                        if ( (((int64_t)delta_y * (int64_t)delta_y + (int64_t)delta_x * (int64_t)delta_x + 32) >> 6) <= (int64_t)u0q8Eps )
                            break;
                        if ( l > 0 && abs(prevDelta_x + delta_x) < 4 && abs(prevDelta_y + delta_y) < 4 )
                        {
                            pstNextPts[i].s25q7X -= (CVI_S25Q7)(delta_x >> 1);
                            pstNextPts[i].s25q7Y -= (CVI_S25Q7)(delta_y >> 1);
                            break;
                        }
                        prevDelta_x = (int)(delta_x1 / norm_factor0);
                        prevDelta_y = (int)(delta_y1 / norm_factor0);
                        if ( (abs(X) >> 7) >= 21 || (abs(Y) >> 7) >= 21 )
                        {
                            OutOfRange = 1;
                            break;
                        }
                    }
                    inextPt_x0 = (int)pstNextPts[i].s25q7X >> 7;// Line: 689
                    inextPt_y0 = (int)pstNextPts[i].s25q7Y >> 7;
                    if ( inextPt_x0 > (SrcWidth[level] - 1) || inextPt_y0 > (SrcHeight[level] - 1) || OutOfRange )
                    {
                        if ( OutOfRange )
                        {
                            pstNextPts[i].s25q7X = (CVI_S25Q7)prevPt_x0;
                            pstNextPts[i].s25q7Y = (CVI_S25Q7)prevPt_y0;
                        }
                        if ( !level && enOutMode )
                            pstStatus[i] = 0;
                    }
                    else if ( enOutMode == 2 && !level && pstStatus[i] )
                    {
                        iw00 = ((128 - (pstNextPts[i].s25q7Y & 0x7F)) * (128 - (pstNextPts[i].s25q7X & 0x7F)) + 64) >> 7;
                        iw01 = ((128 - (pstNextPts[i].s25q7Y & 0x7F)) * (pstNextPts[i].s25q7X & 0x7F) + 64) >> 7;
                        iw10 = ((pstNextPts[i].s25q7Y & 0x7F) * (128 - (pstNextPts[i].s25q7X & 0x7F)) + 64) >> 7;
                        if ( iw10 + iw01 + iw00 <= 128 )
                        {
                            iw11 = 128 - iw00 - iw01 - iw10;
                        }
                        else
                        {
                            iw10 = 128 - iw00 - iw01;
                            iw11 = 0;
                        }
                        errval = 0;
                        win_left = inextPt_x0 - 3;
                        win_top = inextPt_y0 - 3;
                        for ( y = 0; y < 7; ++y )
                        {
                            for ( x = 0; x < 7; ++x )
                            {
                                xmin = MAX2(0, inextPt_x0 - 25);
                                ymin = MAX2(0, inextPt_y0 - 25);
                                xmax = MIN2( (SrcWidth[level] - 1),  inextPt_x0 + 25);
                                ymax = MIN2( (SrcHeight[level] - 1), inextPt_y0 + 25);

                                py0 = MIN2( ymax, MAX2(ymin, y + win_top));
                                px0 = MIN2( xmax, MAX2(xmin, x + win_left));
                                py1 = MIN2( ymax, MAX2(ymin, y + win_top + 1));
                                px1 = MIN2( xmax, MAX2(xmin, x + win_left + 1));

                                errval = errval + (int) abs(((( (int)pstSrcNext[px1 + ((int)SrcNextPyr_u16Stride[0]) * py1] * iw11
                                                + (int)pstSrcNext[px0 + ((int)SrcNextPyr_u16Stride[0]) * py1] * iw10
                                                + (int)pstSrcNext[px1 + ((int)SrcNextPyr_u16Stride[0]) * py0] * iw01
                                                + (int)pstSrcNext[px0 + ((int)SrcNextPyr_u16Stride[0]) * py0] * iw00 )
                                                + 2) >> 2)
                                                - Iptr[y][x]);
                            }
                        }
                        pstErr[i] = (uint16_t)((4 * errval) / 49);
                    }
                }
                else if ( !level && enOutMode )
                {
                    pstStatus[i] = 0;
                }
            }
            else if ( !level )
            {
                if ( enOutMode )
                    pstStatus[i] = 0;
                if ( enOutMode == 2 )
                    pstErr[i] = (uint16_t)0;
            }
        }
    }
    for ( i = 0; ; ++i )
    {
        result = i;
        if ( i >= (int)u16PtsNum )
            break;
        pstPrevPts[i].s25q7X = (((pstPrevPts[i].s25q7X) << 10) >> 10);
        pstPrevPts[i].s25q7Y = (((pstPrevPts[i].s25q7Y) << 10) >> 10);
        pstNextPts[i].s25q7X = (((pstNextPts[i].s25q7X) << 10) >> 10);
        pstNextPts[i].s25q7Y = (((pstNextPts[i].s25q7Y) << 10) >> 10);
    }
    return result;
}
