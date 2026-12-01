#include "cvi_ive_cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

#define LOBYTE(x)   (*((char *)&(x)))
#define LOWORD(x)   (*((short *)&(x)))
#define HIBYTE(x)   (*((char *)&(x)+1))
#define BYTEn(x, n) (*((char *)&(x)+(n)))
#define BYTE1(x)    BYTEn(x, 1)
#define SET_LOWORD_U32(x, v) ((x) = (((x) & 0xFFFF0000u) | ((uint32_t)((uint16_t)(v)))))
#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )
//#define abs(a)        (( (a) < 0 )?    (-(a)) : (a))

int *CVI_CPU_UpdateBgModel(
    uint8_t *pstBgModel,
    uint32_t BgModel_u16Stride,
    uint8_t *pstFgFlag,
    uint8_t *pstBgImg,
    uint8_t *pstChgStaImg,
    int8_t *pstChgStaFg,
    uint32_t FgFlag_u16Stride,
    uint32_t BgImg_u16Stride,
    uint16_t *pstChgStaLife,
    uint32_t ChgStaLife_u16Stride,
    uint16_t u16Width,
    uint16_t u16Height,
    uint32_t *pstStatData,
    uint32_t u32CurFrmNum,
    uint32_t u32PreChkTime,
    uint32_t u32FrmChkPeriod,
    uint32_t u32InitMinTime,
    uint32_t u32StyBgMinBlendTime,
    uint32_t u32StyBgMaxBlendTime,
    uint32_t u32DynBgMinBlendTime,
    uint16_t u16FgMaxFadeTime,
    uint16_t u16BgMaxFadeTime,
    uint32_t u32StaticDetMinTime,
    uint8_t u8StyBgAccTimeRateThr,
    uint8_t u8ChgBgAccTimeRateThr,
    uint8_t u8DynBgAccTimeThr,
    uint8_t u8DynBgDepth,
    uint8_t u8BgEffStaRateThr,
    uint8_t u8AcceBgLearn,
    uint8_t u8DetChgRegion)
{
    if (!pstBgModel || !pstFgFlag || !pstBgImg || !pstStatData) {
        return NULL;
    }
    if (u8DetChgRegion && (!pstChgStaImg || !pstChgStaFg || !pstChgStaLife)) {
        return NULL;
    }

    /* stBgLife.u8WorkBgLife has 3 entries, keep loop bounds safe. */
    if (u8DynBgDepth == 0)
        u8DynBgDepth = 1;
    if (u8DynBgDepth > 3)
        u8DynBgDepth = 3;

    int *result;
    bool v31, v32, v33, v34, v35, v36, v37, v38, v39, v40, v48, v49, v50, v51, v52; // bool
    int v44, v57;
    uint16_t v66;

    uint16_t new_ChgStaLife;
    int new_ChgStaImg, new_ChgStaFg, u8BgGray_i;
    signed int u32DynBgMinBlendTime0, u32StyBgMinBlendTime0;
    int u16StartTime_Candi, u16SumAccessTime_Candi;
    int i, Min_i;
    uint8_t u8AccFlag;
    int32_t Min_new_WorkBgLife, new_WorkBgLife_i;
    uint16_t u16AccTime;
    uint8_t new_BgImg;
    int    new_u8CandiBgLife;
    uint8_t FgFlag_bit2, new_FgFlag, f4Flag_Candi, f4Flag_Candi_bit0, f4Flag_bit0, f4Flag;
    CVI_U8Q4F4 u8q4f4Mean_Candi, new_u8q4f4Mean_Candi, u8q4f4Mean, new_u8q4f4Mean;
    uint32_t u8q8Mean_Candi, u8q8Mean;
    int x, y;
    int new_u32SumLum, new_u32PixNum;
    IVE_BG_MODEL_PIX_S *pModelPix;

    new_u32PixNum = 0;
    new_u32SumLum = 0;
    for ( y = 0; y < (int)u16Height; ++y )
    {
        pModelPix = (IVE_BG_MODEL_PIX_S *)pstBgModel;
        for ( x = 0; x < (int)u16Width; ++x )
        {
            u8q4f4Mean = pModelPix->stWorkBgPixel.u8q4f4Mean;
            u8q4f4Mean_Candi = pModelPix->stCandiPixel.u8q4f4Mean;
            f4Flag = u8q4f4Mean & 0xF;
            u8q8Mean = u8q4f4Mean & 0xFFFFFFF0;
            f4Flag_Candi = u8q4f4Mean_Candi & 0xF;
            u8q8Mean_Candi = u8q4f4Mean_Candi & 0xFFFFFFF0;
            f4Flag_bit0 = f4Flag & 1;
            f4Flag_Candi_bit0 = f4Flag_Candi & 1;
            FgFlag_bit2 = *pstFgFlag & 4;
            new_FgFlag = *pstFgFlag & 0xE7;
            new_u8CandiBgLife = 0;
            if ( (f4Flag_Candi & 1) != 0 )
            {
                if ( (f4Flag_Candi & 2) != 0 )
                {
                    f4Flag_Candi &= 0xFDu;
                    new_u8CandiBgLife = u16FgMaxFadeTime;
                }
                else
                {
                    new_u8CandiBgLife = pModelPix->stBgLife.u8CandiBgLife - 1; /*Candidate background vitality */
                    if ( new_u8CandiBgLife < 0 )
                        new_u8CandiBgLife = 0;
                }
            }
            pModelPix->stBgLife.u8CandiBgLife = new_u8CandiBgLife;

            u16AccTime = pModelPix->stWorkBgPixel.u16AccTime;
            u8AccFlag = pModelPix->stWorkBgPixel.u8AccFlag; /*Background access flag */
            Min_i = 0;
            Min_new_WorkBgLife = 10000000;
            for ( i = 1; i <= (int)u8DynBgDepth; ++i )
            {
                new_WorkBgLife_i = 0;
                if ( ((uint8_t)(1 << i) & f4Flag) != 0 )
                {
                    if ( ((uint8_t)(1 << i) & u8AccFlag) != 0 )
                    {
                        new_WorkBgLife_i = u16BgMaxFadeTime;
                    }
                    else
                    {
                        new_WorkBgLife_i = pModelPix->stBgLife.u8WorkBgLife[i-1] - 1;  /*1# ~ 3# background vitality */
                        if ( new_WorkBgLife_i <= 0 )
                        {
                            new_WorkBgLife_i = 0;
                            f4Flag &= ~(uint8_t)(1 << i);
                        }
                    }
                }
                if ( Min_new_WorkBgLife > new_WorkBgLife_i )
                {
                    Min_new_WorkBgLife = new_WorkBgLife_i;
                    Min_i = i;
                }
                pModelPix->stBgLife.u8WorkBgLife[i-1] = new_WorkBgLife_i; /*1# ~ 3# background vitality */
            }
            pModelPix->stWorkBgPixel.u8AccFlag = u8AccFlag & 0xF0; /*Background access flag */
            v66 = 0;
            if ( f4Flag_Candi_bit0 )
            {
                u32StyBgMinBlendTime0 = u32StyBgMinBlendTime;
                if ( !FgFlag_bit2 )
                    u32StyBgMinBlendTime0 = u32InitMinTime;
                u32DynBgMinBlendTime0 = u32DynBgMinBlendTime;
                if ( !FgFlag_bit2 && u8AcceBgLearn )
                    u32DynBgMinBlendTime0 = u32InitMinTime;
                u16StartTime_Candi = pModelPix->stCandiPixel.u16StartTime;
                u16SumAccessTime_Candi = pModelPix->stCandiPixel.u16SumAccessTime;
                v66 = u32CurFrmNum - u16StartTime_Candi;
                v57 = u16StartTime_Candi + ((u32CurFrmNum - u16StartTime_Candi) & 0xFFFF0000);
                if ( pModelPix->stCandiPixel.u8ChgCond >= u32StaticDetMinTime && FgFlag_bit2 )
                    f4Flag_Candi |= 8u;
                v31 = (v66 >= (int)u32StyBgMaxBlendTime)
                       || ((100 * pModelPix->stCandiPixel.u16ShortKeepTime) < (u16SumAccessTime_Candi * u8ChgBgAccTimeRateThr));
                v32 = v31 && (v66 >= u32StyBgMinBlendTime0);
                v33 = (new_u8CandiBgLife != 0) && (100 * u16SumAccessTime_Candi >= v66 * u8StyBgAccTimeRateThr);
                v52 = !v33;
                v34 = v32 && v33;
                v51 = v34;
                if ( u32DynBgMinBlendTime0 )
                {
                    v35 = v31 && (v66 >= u32DynBgMinBlendTime0);
                    v48 = v35;
                    v36 = (new_u8CandiBgLife != 0) && (100 * u16SumAccessTime_Candi >= v66 * u8DynBgAccTimeThr);
                    v49 = v36;
                    v37 = (!v33) && (!v36);
                    v52 = v37;
                    v38 = (v32 && v33) || (v48 && v49);
                    v51 = v38;
                }
                v39 = v51 || v52;
                v50 = v39;
                v40 = v51 && f4Flag_bit0 && u16BgMaxFadeTime;
                if ( v40 && Min_i )
                {
                    u8BgGray_i = (int)(u8q8Mean + 128) >> 8;
                    if ( u8BgGray_i > 255 )
                        u8BgGray_i = 255;
                    if ( u8BgGray_i < 0 )
                        LOBYTE(u8BgGray_i) = 0;
                    f4Flag |= 1 << Min_i;
                    pModelPix->stBgLife.u8WorkBgLife[Min_i-1] = u16BgMaxFadeTime;
                    pModelPix->stWorkBgPixel.u8BgGray[Min_i-1] = u8BgGray_i;
                }
                if ( v51 )
                {
                    v44 = u16SumAccessTime_Candi - (u32PreChkTime - v57) * ((int)(u32PreChkTime - v57) > 0);
                    if ( v44 > 0 )
                        u16AccTime += v44;
                    f4Flag |= 1u;
                    SET_LOWORD_U32(u8q8Mean, u8q8Mean_Candi);
                }
                if ( v50 )
                {
                    f4Flag_Candi = 0;
                    u8q8Mean_Candi = 0;
                    pModelPix->stBgLife.u8CandiBgLife = 0;
                }
                f4Flag_bit0 = f4Flag & 1;
            }
            if ( f4Flag_bit0 )
            {
                if ( u32FrmChkPeriod )
                {
                    if ( 100 * u16AccTime >= (int)(u32FrmChkPeriod * u8BgEffStaRateThr) )
                        new_FgFlag |= 4u;
                    u16AccTime = 0;
                }
                pModelPix->stWorkBgPixel.u16AccTime = u16AccTime;
                FgFlag_bit2 = new_FgFlag & 4;
            }
            new_u8q4f4Mean = u8q8Mean | f4Flag;
            new_u8q4f4Mean_Candi = u8q8Mean_Candi | f4Flag_Candi;
            pModelPix->stWorkBgPixel.u8q4f4Mean = new_u8q4f4Mean;
            pModelPix->stCandiPixel.u8q4f4Mean = new_u8q4f4Mean_Candi;
            *pstFgFlag++ = new_FgFlag;
            if ( FgFlag_bit2 )
                ++new_u32PixNum;
            if ( f4Flag_bit0 )
                new_BgImg = HIBYTE(new_u8q4f4Mean);
            else
                new_BgImg = BYTE1(new_u8q4f4Mean_Candi);
            new_u32SumLum += new_BgImg;
            *pstBgImg++ = new_BgImg;
            if ( u8DetChgRegion )
            {
                if ( (new_u8q4f4Mean_Candi & 8) != 0 )
                {
                    new_ChgStaImg = new_u8q4f4Mean_Candi >> 8;
                    new_ChgStaFg = ((new_u8q4f4Mean_Candi >> 8) - new_BgImg) >> 1;
                    new_ChgStaLife = v66;
                }
                else
                {
                    LOBYTE(new_ChgStaImg) = new_BgImg;
                    LOBYTE(new_ChgStaFg) = 0;
                    new_ChgStaLife = 0;
                }
                *pstChgStaImg++ = new_ChgStaImg;
                *pstChgStaFg++ = new_ChgStaFg;
                *pstChgStaLife++ = new_ChgStaLife;
            }
            pModelPix++;
        }
        pstBgModel += BgModel_u16Stride;
        pstFgFlag += FgFlag_u16Stride - u16Width;
        pstBgImg += BgImg_u16Stride - u16Width;
        if ( u8DetChgRegion )
        {
            pstChgStaImg += BgImg_u16Stride - u16Width;
            pstChgStaFg += BgImg_u16Stride - u16Width;
            pstChgStaLife += ChgStaLife_u16Stride - u16Width;
        }
    }
    pstStatData[0] = new_u32PixNum;
    result = (int *)&pstStatData[0];
    pstStatData[1] = new_u32SumLum;
    return result;
}
