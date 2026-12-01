#include "cvi_ive_cpu.h"
#include <stdio.h>
#include <stdlib.h>

#define LOBYTE(x)   (*((char *)&(x)))
#define LOWORD(x)   (*((short *)&(x)))
#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

int *CVI_CPU_MatchBgModel(
    CVI_U16 pstFgFlag_u16Stride,
    CVI_U8 *pstCurImg,
    CVI_U8 *pstBgModel,
    int a4,
    CVI_U16 pstBgDiffFg_u16Stride,
    CVI_U8 *pstFgFlag,
    CVI_S16 *pstBgDiffFg,
    CVI_S16 *pstFrmDiffFg,
    CVI_U32 BgModel_u32Stride,
    CVI_U16 u16Width,
    CVI_U16 u16Height,
    CVI_U32 *pstStatData,
    CVI_U32 u32CurFrmNum,
    CVI_U32 u32PreFrmNum,
    CVI_U16 u16TimeThr,
    CVI_U8 u8DiffThrCrlCoef,
    CVI_U8 u8DiffMaxThr,
    CVI_U8 u8DiffMinThr,
    CVI_U8 u8DiffThrInc,
    CVI_U8 u8FastLearnRate,
    CVI_U8 u8DetChgRegion)
{
    int *result;
    int u8q8Diff, u8ChgCond_Candi, new_u8ChgCond_Candi;
    CVI_U16 s32PotenBgLifeTime;
    int BgTimeOut, IsBG;
    int new_u8BgGray_i, new_u5q3DiffThr, u8q8BgGray_n;
    int i, bg_idx;
    CVI_U8 u8PreGray;
    int s32PotenBgLifeTime0;
    CVI_U8 FgFlag_bit6, FgFlag_bit5, FgFlag_bit2, FgFlag, new_FgFlag;
    CVI_U8 f4Flag2_Candi, f4Flag3_Candi;
    CVI_U8Q4F4 u8q4f4Mean, u8q4f4Mean_Candi;
    CVI_U8 f4Flag_Candi;
    CVI_U8 f4Flag310_Candi;
    CVI_U8 f4Flag0_Candi;
    int u8q8Diff1, s8q8Diff, u8q8Mean_Candi;
    CVI_U32 u8q8Mean, u8q8Mean0, new_u8q8Mean;
    CVI_U8 f4Flag;
    CVI_U16 u5q9DiffThr, DynBgDiffThr;
    int FrmDiffFg, s8Diff, u8q8CurGray, u8CurGray;
    int x, y;
    int u32SumLum, u32PixNum;
    short u8q3DiffMaxThr;
    int s32FrmNumDiff;
    IVE_BG_MODEL_PIX_S *pModelPix;

    UNUSED(a4);

    s32FrmNumDiff = u32CurFrmNum - u32PreFrmNum;
    u32PixNum = 0;
    u32SumLum = 0;
    u8q3DiffMaxThr = 8 * u8DiffMaxThr;
    for ( y = 0; y < u16Height; ++y )
    {
        pModelPix = (IVE_BG_MODEL_PIX_S *)pstBgModel;
        for ( x = 0; x < u16Width; ++x )
        {
            s32PotenBgLifeTime0 = 0;
            u8CurGray = *pstCurImg++;
            u8q8CurGray = u8CurGray << 8;
            u5q9DiffThr = pModelPix->stWorkBgPixel.u5q3DiffThr << 6;
            if ( u5q9DiffThr < (short)(u8DiffMinThr << 9) )
                u5q9DiffThr = u8DiffMinThr << 9;
            DynBgDiffThr = u8CurGray * 2 * u8DiffThrCrlCoef + u5q9DiffThr;
            u32SumLum += u8CurGray;
            u8PreGray = pModelPix->stWorkBgPixel.u8PreGray;
            pModelPix->stWorkBgPixel.u8PreGray = u8CurGray;
            FrmDiffFg = (u8CurGray - u8PreGray) << 8 >> 9;
            if ( abs((u8CurGray - u8PreGray) << 8) < DynBgDiffThr )
                FrmDiffFg = 0;
            if ( FrmDiffFg > 127 )
                FrmDiffFg = 127;
            if ( FrmDiffFg < -128 )
                FrmDiffFg = -128;
            *pstFrmDiffFg++ = FrmDiffFg;
            u8q4f4Mean = pModelPix->stWorkBgPixel.u8q4f4Mean;
            f4Flag = u8q4f4Mean & 0xF;
            u8q8Mean0 = u8q4f4Mean & 0xFFFFFFF0;
            u8q8Mean = u8q8Mean0;
            s8q8Diff = u8q8CurGray - u8q8Mean0;
            IsBG = 0;
            if ( (f4Flag & 1) != 0 )
            {
                bg_idx = 0;
                for ( i = 1; i <= 3; ++i )
                {
                    if ( ((CVI_U8)(1 << i) & f4Flag) != 0 )
                    {
                        DynBgDiffThr += u8DiffThrInc << 9;
                        u8q8BgGray_n = pModelPix->stWorkBgPixel.u8BgGray[i - 1] << 8;
                        u8q8Diff = abs(s8q8Diff);
                        if ( u8q8Diff > abs(u8q8CurGray - u8q8BgGray_n) )
                        {
                            bg_idx = i;
                            u8q8Mean0 = u8q8BgGray_n;
                            s8q8Diff = u8q8CurGray - u8q8BgGray_n;
                        }
                    }
                }
                u8q8Diff1 = abs(s8q8Diff);
                IsBG = u8q8Diff1 < DynBgDiffThr;
                if ( u8q8Diff1 < DynBgDiffThr )
                {
                    new_u5q3DiffThr = (((short)(u8q8Diff1 >> 5) - pModelPix->stWorkBgPixel.u5q3DiffThr) >> u8FastLearnRate)
                                      + pModelPix->stWorkBgPixel.u5q3DiffThr;
                    if ( new_u5q3DiffThr > u8q3DiffMaxThr )
                        new_u5q3DiffThr = u8q3DiffMaxThr;
                    if ( new_u5q3DiffThr > 255 )
                        new_u5q3DiffThr = 255;
                    if ( new_u5q3DiffThr < 0 )
                        new_u5q3DiffThr = 0;
                    pModelPix->stWorkBgPixel.u5q3DiffThr = new_u5q3DiffThr;
                    if ( u8q8Diff1 < DynBgDiffThr && bg_idx )
                    {
                        new_u8BgGray_i = (int)(u8q8Mean + 128) >> 8;
                        if ( new_u8BgGray_i > 255 )
                            new_u8BgGray_i = 255;
                        if ( new_u8BgGray_i < 0 )
                            new_u8BgGray_i = 0;
                        pModelPix->stWorkBgPixel.u8BgGray[bg_idx - 1] = new_u8BgGray_i;
                        pModelPix->stWorkBgPixel.u8AccFlag |= (1 << bg_idx) | 1;
                    }
                    new_u8q8Mean = u8q8Mean0 + (s8q8Diff >> u8FastLearnRate);
                    if ( new_u8q8Mean > 0xFFFF )
                        new_u8q8Mean = 0xFFFF;
                    if ( new_u8q8Mean < 0 )
                        new_u8q8Mean = 0;
                    pModelPix->stWorkBgPixel.u8q4f4Mean = (new_u8q8Mean & 0xFFF0) | f4Flag;
                    pModelPix->stWorkBgPixel.u16AccTime += s32FrmNumDiff;
                }
            }
            u8q4f4Mean_Candi = pModelPix->stCandiPixel.u8q4f4Mean;
            f4Flag_Candi = u8q4f4Mean_Candi & 0xF;
            u8q8Mean_Candi = u8q4f4Mean_Candi & 0xFFFFFFF0;
            f4Flag0_Candi = f4Flag_Candi & 1;
            f4Flag2_Candi = f4Flag_Candi & 4;
            f4Flag3_Candi = f4Flag_Candi & 8;
            f4Flag310_Candi = f4Flag_Candi & 0xFB;
            if ( !IsBG )
            {
                BgTimeOut = 0;
                s32PotenBgLifeTime = 0;
                if ( f4Flag0_Candi )
                {
                    if ( abs(u8q8CurGray - u8q8Mean_Candi) >= DynBgDiffThr )
                    {
                        if ( !FrmDiffFg )
                        {
                            s32PotenBgLifeTime0 = s32FrmNumDiff + pModelPix->stCandiPixel.u8PotenBgLife;
                            if ( s32PotenBgLifeTime0 > 255 )
                                s32PotenBgLifeTime0 = 255;
                            BgTimeOut = s32PotenBgLifeTime0 > u16TimeThr + pModelPix->stCandiPixel.u16SumAccessTime;
                            s32PotenBgLifeTime = s32PotenBgLifeTime0;
                        }
                    }
                    else
                    {
                        f4Flag310_Candi |= 6u;
                        u8q8Mean_Candi += (u8q8CurGray - u8q8Mean_Candi) >> u8FastLearnRate;
                        u8q8Mean_Candi = MIN2(0xFFFF, MAX2(0, u8q8Mean_Candi));
                        u8q8Mean_Candi = u8q8Mean_Candi & 0xFFF0;
                        pModelPix->stCandiPixel.u16SumAccessTime += s32FrmNumDiff;
                    }
                }
                if ( !f4Flag0_Candi || BgTimeOut )
                {
                    f4Flag310_Candi = 7;
                    u8q8Mean_Candi  = ((short)(u8CurGray << 8));
                    pModelPix->stCandiPixel.u16StartTime = u32CurFrmNum - s32PotenBgLifeTime;
                    pModelPix->stCandiPixel.u16SumAccessTime = s32PotenBgLifeTime;
                    pModelPix->stCandiPixel.u16ShortKeepTime = s32PotenBgLifeTime;
                    pModelPix->stCandiPixel.u8ChgCond = 0;
                    s32PotenBgLifeTime0 = 0;
                    f4Flag0_Candi = 0;
                }
            }
            pModelPix->stCandiPixel.u8PotenBgLife = s32PotenBgLifeTime0;
            pModelPix->stCandiPixel.u8q4f4Mean = u8q8Mean_Candi | f4Flag310_Candi;
            FgFlag = *pstFgFlag;
            FgFlag_bit2 = *pstFgFlag & 4;
            FgFlag_bit5 = *pstFgFlag & 0x20;
            FgFlag_bit6 = *pstFgFlag & 0x40;
            s8Diff = s8q8Diff >> 9;
            if ( !FgFlag_bit2 || IsBG )
                s8Diff = 0;
            if ( s8Diff )
                ++u32PixNum;
            if ( s8Diff > 127 )
                s8Diff = 127;
            if ( s8Diff < -128 )
                s8Diff = -128;
            *pstBgDiffFg++ = s8Diff;
            new_FgFlag = FgFlag & 0x9C;
            if ( s8Diff )
                new_FgFlag |= 3;
            if ( f4Flag3_Candi && (f4Flag310_Candi & 4) != 0 )
                new_FgFlag &= 0xFEu;
            *pstFgFlag++ = new_FgFlag;
            if ( FgFlag_bit2 && f4Flag0_Candi && f4Flag2_Candi )
            {
                if ( FgFlag_bit5 )
                    pModelPix->stCandiPixel.u16ShortKeepTime += s32FrmNumDiff;
                if ( u8DetChgRegion )
                {
                    u8ChgCond_Candi = pModelPix->stCandiPixel.u8ChgCond;
                    if ( FgFlag_bit6 )
                        new_u8ChgCond_Candi = s32FrmNumDiff + u8ChgCond_Candi;
                    else
                        new_u8ChgCond_Candi = u8ChgCond_Candi - s32FrmNumDiff;
                    if ( new_u8ChgCond_Candi < 0 )
                        new_u8ChgCond_Candi = 0;
                    if ( new_u8ChgCond_Candi > 255 )
                        new_u8ChgCond_Candi = 255;
                    pModelPix->stCandiPixel.u8ChgCond = new_u8ChgCond_Candi;
                }
            }
            pModelPix++;
        }
        pstBgModel = (CVI_U8 *)pstBgModel + BgModel_u32Stride;
        pstCurImg += pstFgFlag_u16Stride - u16Width;
        pstBgDiffFg += pstBgDiffFg_u16Stride - u16Width;
        pstFgFlag += pstFgFlag_u16Stride - u16Width;
        pstFrmDiffFg += pstBgDiffFg_u16Stride - u16Width;
    }
    pstStatData[0] = u32PixNum;
    result = (int *)&pstStatData[0];
    pstStatData[1] = u32SumLum;
    return result;
}
