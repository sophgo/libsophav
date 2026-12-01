#include <stdio.h>
#include <string.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

int CVI_CCL_4C(
    uint8_t *pstSrcDst, uint16_t Src_u16Stride, IVE_REGION_S *pstRegion,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *next_range_start,
    uint8_t *idx);

int CVI_CCL_8C(uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride, IVE_REGION_S *pstRegion,
    uint16_t Src_u16Width, uint16_t SrcDst_u16Height,
    IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *new_range_start,
    uint8_t *idx);

int CVI_CCL_SecSca(uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride, IVE_REGION_S *pstRegion,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *new_range_start,
    uint8_t *idx, uint16_t *u16AreaThr, uint16_t u16Step, int not_labeled);

// https://github.com/opencv/opencv/blob/master/modules/imgproc/src/connectedcomponents.cpp
uint16_t *CVI_CPU_CCL(
    uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride,
    uint16_t SrcDst_u16Width, uint16_t SrcDst_u16Height,
    IVE_REGION_S *pstRegion, uint16_t *u16CurAreaThr,
    uint16_t u16InitAreaThr, uint16_t u16Step,
    int8_t *s8LabelStatus, uint8_t *u8RegionNum, uint8_t enMode)
{
    uint16_t *result;
    uint8_t idx[255];
    uint8_t u8RegionNum0;
    int i;
    uint16_t u16AreaThr;
    IVE_POINT_U16_S next_range_start;
    IVE_POINT_U16_S range_start;
    int not_labeled;

    range_start.u16X = 0;
    range_start.u16Y = 0;
    next_range_start.u16X = 0;
    next_range_start.u16Y = 0;
    u16AreaThr = u16InitAreaThr;
    memset(pstRegion, 0, 3048);                  // 254 * 3 int * 4 byte/int = 3048
    *s8LabelStatus = 0;
    do
    {
        for ( i = 0; i < 255; ++i )
            idx[i] = i;
        if ( enMode == 1 )
            not_labeled = CVI_CCL_8C(
                              pstSrcDst,
                              SrcDst_u16Stride,
                              pstRegion,
                              SrcDst_u16Width,
                              SrcDst_u16Height,
                              &range_start,
                              &next_range_start,
                              idx);
        else
            not_labeled = CVI_CCL_4C(
                              pstSrcDst,
                              SrcDst_u16Stride,
                              pstRegion,
                              SrcDst_u16Width,
                              SrcDst_u16Height,
                              &range_start,
                              &next_range_start,
                              idx);
        CVI_CCL_SecSca(
            pstSrcDst,
            SrcDst_u16Stride,
            pstRegion,
            SrcDst_u16Width,
            SrcDst_u16Height,
            &range_start,
            &next_range_start,
            idx,
            &u16AreaThr,
            u16Step,
            not_labeled);
        range_start = next_range_start;
        if ( !not_labeled && !*s8LabelStatus )
            *s8LabelStatus = -1;
    }
    while ( !not_labeled );
    u8RegionNum0 = 0;
    for ( i = 0; i < 254; ++i )
    {
        if ( pstRegion[i].u32Area > u16AreaThr )
            ++u8RegionNum0;
        else
            memset(&pstRegion[i], 0, sizeof(IVE_REGION_S));
    }
    *u8RegionNum = u8RegionNum0;
    result = u16CurAreaThr;
    *u16CurAreaThr = u16AreaThr;
    return result;
}

char CVI_CCL_GetFreeLabel(IVE_REGION_S *pstRegion)
{
    int i;

    for ( i = 0; i < 254; ++i )
    {
        if ( !pstRegion[i].u32Area )
            return i + 1;
    }
    return 0;
}

int CVI_CCL_4C(uint8_t *pstSrcDst, uint16_t Src_u16Stride, IVE_REGION_S *pstRegion, uint16_t Src_u16Width, uint16_t Src_u16Height, IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *next_range_start, uint8_t *idx)
{
    uint8_t Src1_0, Src3_0;
    uint8_t next_Src1, next_Src3;
    uint8_t FreeLabel;
    uint8_t Src13, Src1, Src3;
    uint8_t *pstSrcDst0;
    int x = 0, y;
    int region_full;
    int not_labeled;

    region_full = 0;
    not_labeled = 0;
    pstSrcDst0 = &pstSrcDst[range_start->u16Y * Src_u16Stride];
    for ( y = range_start->u16Y; y < Src_u16Height; ++y )
    {
        for ( x = 0; x < Src_u16Width; ++x )
        {
            if ( (y != range_start->u16Y || x >= range_start->u16X) && pstSrcDst0[x] )
            {
                if ( y )
                {
                    if ( x )
                    {
                        if ( pstSrcDst0[x - Src_u16Stride] + pstSrcDst0[x - 1] )
                        {
                            if ( pstSrcDst0[x - 1] )
                            {
                                Src13 = pstSrcDst0[x - 1];
                                pstSrcDst0[x] = Src13;
                                ++pstRegion[Src13 - 1].u32Area;
                                if ( pstRegion[Src13 - 1].u16Right < x )
                                    pstRegion[Src13 - 1].u16Right = x;
                            }
                            else
                            {
                                Src13 = pstSrcDst0[x - Src_u16Stride];
                                pstSrcDst0[x] = Src13;
                                ++pstRegion[Src13 - 1].u32Area;
                                pstRegion[Src13 - 1].u16Bottom = y;
                            }
                            if ( pstSrcDst0[x - 1] && pstSrcDst0[x - Src_u16Stride] )
                            {
                                while ( idx[Src13] < Src13 )
                                    Src13 = idx[Src13];
                                Src3_0 = Src13;
                                for ( Src1_0 = pstSrcDst0[x - Src_u16Stride];
                                        idx[Src1_0] < Src1_0;
                                        Src1_0 = idx[Src1_0] )
                                {
                                    ;
                                }
                                if ( Src3_0 > Src1_0 )
                                    Src3_0 = Src1_0;
                                for ( Src3 = pstSrcDst0[x - 1]; Src3 > Src3_0; Src3 = next_Src3 )
                                {
                                    next_Src3 = idx[Src3];
                                    idx[Src3] = Src3_0;
                                }
                                for ( Src1 = pstSrcDst0[x - Src_u16Stride]; Src1 > Src3_0; Src1 = next_Src1 )
                                {
                                    next_Src1 = idx[Src1];
                                    idx[Src1] = Src3_0;
                                }
                            }
                        }
                        else
                        {
                            FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                            if ( !FreeLabel )
                            {
                                region_full = 1;
                                break;
                            }
                            idx[FreeLabel] = FreeLabel;
                            pstSrcDst0[x] = FreeLabel;
                            ++pstRegion[FreeLabel - 1].u32Area;
                            pstRegion[FreeLabel - 1].u16Left = x;
                            pstRegion[FreeLabel - 1].u16Right = x;
                            pstRegion[FreeLabel - 1].u16Top = y;
                            pstRegion[FreeLabel - 1].u16Bottom = y;
                        }
                    }
                    else if ( pstSrcDst0[-Src_u16Stride] )
                    {
                        FreeLabel = pstSrcDst0[-Src_u16Stride];
                        pstSrcDst0[0] = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Bottom = y;
                    }
                    else
                    {
                        FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                        if ( !FreeLabel )
                        {
                            region_full = 1;
                            break;
                        }
                        idx[FreeLabel] = FreeLabel;
                        pstSrcDst0[0] = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Left = 0;
                        pstRegion[FreeLabel - 1].u16Right = 0;
                        pstRegion[FreeLabel - 1].u16Top = y;
                        pstRegion[FreeLabel - 1].u16Bottom = y;
                    }
                }
                else if ( x )
                {
                    if ( pstSrcDst0[x - 1] )
                    {
                        FreeLabel = pstSrcDst0[x - 1];
                        pstSrcDst0[x] = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Right = x;
                    }
                    else
                    {
                        FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                        if ( !FreeLabel )
                        {
                            region_full = 1;
                            break;
                        }
                        idx[FreeLabel] = FreeLabel;
                        pstSrcDst0[x] = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Left = x;
                        pstRegion[FreeLabel - 1].u16Right = x;
                        pstRegion[FreeLabel - 1].u16Top = 0;
                        pstRegion[FreeLabel - 1].u16Bottom = 0;
                    }
                }
                else
                {
                    FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                    if ( !FreeLabel )
                    {
                        region_full = 1;
                        break;
                    }
                    idx[FreeLabel] = FreeLabel;
                    pstSrcDst0[0] = FreeLabel;
                    ++pstRegion[FreeLabel - 1].u32Area;
                    pstRegion[FreeLabel - 1].u16Left = 0;
                    pstRegion[FreeLabel - 1].u16Right = 0;
                    pstRegion[FreeLabel - 1].u16Top = 0;
                    pstRegion[FreeLabel - 1].u16Bottom = 0;
                }
            }
        }
        if ( region_full == 1 )
            break;
        pstSrcDst0 += Src_u16Stride;
    }
    next_range_start->u16X = x;
    next_range_start->u16Y = y;
    if ( next_range_start->u16X == Src_u16Width && next_range_start->u16Y == Src_u16Height )
        not_labeled = 1;
    return not_labeled;
}

int CVI_CCL_8C(uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride, IVE_REGION_S *pstRegion, uint16_t Src_u16Width, uint16_t SrcDst_u16Height, IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *new_range_start, uint8_t *idx)
{
    uint8_t Src0123;
    uint8_t next_Src0, next_Src1, next_Src2, next_Src3;
    uint8_t FreeLabel;
    uint8_t Src0, Src1, Src2, Src3;
    uint8_t *pstSrcDst0;
    int x = 0, y;
    int region_full;
    int not_labeled;

    region_full = 0;
    not_labeled = 0;
    pstSrcDst0 = &pstSrcDst[range_start->u16Y * SrcDst_u16Stride];
    y = range_start->u16Y;

    for ( y = range_start->u16Y; y < SrcDst_u16Height; ++y )
    {
        for ( x = 0; x < Src_u16Width; ++x )
        {
            if ( ((y != range_start->u16Y) || (x >= range_start->u16X)) && pstSrcDst0[x] )
            {
                if ( y )
                {
                    if ( x )
                    {
                        if ( Src_u16Width - 1 == x )
                        {
                            if ( pstSrcDst0[x - 1] )
                            {
                                Src3 = pstSrcDst0[x - 1];
                                pstSrcDst0[x] = Src3;
                                ++pstRegion[Src3 - 1].u32Area;
                                pstRegion[Src3 - 1].u16Right = x;
                                continue;
                            }
                            if ( pstSrcDst0[x - SrcDst_u16Stride - 1] )
                            {
                                Src0 = pstSrcDst0[x - SrcDst_u16Stride - 1];
                                pstSrcDst0[x] = Src0;
                                ++pstRegion[Src0 - 1].u32Area;
                                pstRegion[Src0 - 1].u16Right = x;
                                pstRegion[Src0 - 1].u16Bottom = y;
                                continue;
                            }
                            if ( pstSrcDst0[x - SrcDst_u16Stride] )
                            {
                                Src1 = pstSrcDst0[x - SrcDst_u16Stride];
                                pstSrcDst0[x] = Src1;
                                ++pstRegion[Src1 - 1].u32Area;
                                pstRegion[Src1 - 1].u16Bottom = y;
                                continue;
                            }
                            FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                            if ( !FreeLabel )
                            {
                                region_full = 1;
                                break;
                            }
                            idx[FreeLabel] = FreeLabel;
                            pstSrcDst0[x] = FreeLabel;
                            ++pstRegion[FreeLabel - 1].u32Area;
                            pstRegion[FreeLabel - 1].u16Left = x;
                            pstRegion[FreeLabel - 1].u16Right = x;
                            pstRegion[FreeLabel - 1].u16Top = y;
                            pstRegion[FreeLabel - 1].u16Bottom = y;
                            continue;
                        }
                        if ( !(pstSrcDst0[x - SrcDst_u16Stride + 1]// pix0, pix1, pix2, pix3
                                + pstSrcDst0[x - SrcDst_u16Stride]
                                + pstSrcDst0[x - SrcDst_u16Stride - 1]
                                + pstSrcDst0[x - 1]) )
                        {
                            FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                            if ( !FreeLabel )
                            {
                                region_full = 1;
                                break;
                            }
                            idx[FreeLabel] = FreeLabel;
                            pstSrcDst0[x] = FreeLabel;
                            ++pstRegion[FreeLabel - 1].u32Area;
                            pstRegion[FreeLabel - 1].u16Left = x;
                            pstRegion[FreeLabel - 1].u16Right = x;
                            pstRegion[FreeLabel - 1].u16Top = y;
                            pstRegion[FreeLabel - 1].u16Bottom = y;
                            continue;
                        }
                        if ( pstSrcDst0[x - 1] )
                        {
                            Src0123 = pstSrcDst0[x - 1];
                            pstSrcDst0[x] = Src0123;
                            ++pstRegion[Src0123 - 1].u32Area;
                            if ( pstRegion[Src0123 - 1].u16Right < (int)x )
                                pstRegion[Src0123 - 1].u16Right = x;
                        }
                        else if ( pstSrcDst0[x - SrcDst_u16Stride - 1] )
                        {
                            Src0123 = pstSrcDst0[x - SrcDst_u16Stride - 1];
                            pstSrcDst0[x] = Src0123;
                            ++pstRegion[Src0123 - 1].u32Area;
                            if ( pstRegion[Src0123 - 1].u16Right < (int)x )
                                pstRegion[Src0123 - 1].u16Right = x;
                            pstRegion[Src0123 - 1].u16Bottom = y;
                        }
                        else if ( pstSrcDst0[x - SrcDst_u16Stride] )
                        {
                            Src0123 = pstSrcDst0[x - SrcDst_u16Stride];
                            pstSrcDst0[x] = Src0123;
                            ++pstRegion[Src0123 - 1].u32Area;
                            pstRegion[Src0123 - 1].u16Bottom = y;
                        }
                        else
                        {
                            Src0123 = pstSrcDst0[x - SrcDst_u16Stride + 1];
                            pstSrcDst0[x] = Src0123;
                            ++pstRegion[Src0123 - 1].u32Area;
                            if ( pstRegion[Src0123 - 1].u16Left > x )
                                pstRegion[Src0123 - 1].u16Left = x;
                            pstRegion[Src0123 - 1].u16Bottom = y;
                        }
                        while ( idx[Src0123] < Src0123 )
                            Src0123 = idx[Src0123];
                        if ( pstSrcDst0[x - SrcDst_u16Stride - 1] )
                        {
                            for ( Src0 = pstSrcDst0[x - SrcDst_u16Stride - 1];
                                    idx[Src0] < Src0;
                                    Src0 = idx[Src0] )
                            {
                                ;
                            }
                            if ( Src0123 > Src0 )
                                Src0123 = Src0;
                        }
                        if ( pstSrcDst0[x - SrcDst_u16Stride] )
                        {
                            for ( Src1 = pstSrcDst0[x - SrcDst_u16Stride];
                                    idx[Src1] < Src1;
                                    Src1 = idx[Src1] )
                            {
                                ;
                            }
                            if ( Src0123 > Src1 )
                                Src0123 = Src1;
                        }
                        if ( pstSrcDst0[x - SrcDst_u16Stride + 1] )
                        {
                            for ( Src2 = pstSrcDst0[x - SrcDst_u16Stride + 1];
                                    idx[Src2] < Src2;
                                    Src2 = idx[Src2] )
                            {
                                ;
                            }
                            if ( Src0123 > Src2 )
                                Src0123 = Src2;
                        }
                        if ( pstSrcDst0[x - 1] )
                        {
                            for ( Src3 = pstSrcDst0[x - 1]; Src3 > Src0123; Src3 = next_Src3 )
                            {
                                next_Src3 = idx[Src3];
                                idx[Src3] = Src0123;
                            }
                        }
                        if ( pstSrcDst0[x - SrcDst_u16Stride - 1] )
                        {
                            for ( Src0 = pstSrcDst0[x - SrcDst_u16Stride - 1]; Src0 > Src0123; Src0 = next_Src0 )
                            {
                                next_Src0 = idx[Src0];
                                idx[Src0] = Src0123;
                            }
                        }
                        if ( pstSrcDst0[x - SrcDst_u16Stride] )
                        {
                            for ( Src1 = pstSrcDst0[x - SrcDst_u16Stride]; Src1 > Src0123; Src1 = next_Src1 )
                            {
                                next_Src1 = idx[Src1];
                                idx[Src1] = Src0123;
                            }
                        }
                        if ( pstSrcDst0[x - SrcDst_u16Stride + 1] )
                        {
                            for ( Src2 = pstSrcDst0[x - SrcDst_u16Stride + 1]; Src2 > Src0123; Src2 = next_Src2 )
                            {
                                next_Src2 = idx[Src2];
                                idx[Src2] = Src0123;
                            }
                        }
                    }
                    else if ( pstSrcDst0[-SrcDst_u16Stride] )// x==0, y=-1
                    {
                        Src1 = pstSrcDst0[-SrcDst_u16Stride];
                        *pstSrcDst0 = Src1;
                        ++pstRegion[Src1 - 1].u32Area;
                        pstRegion[Src1 - 1].u16Bottom = y;
                    }
                    else if ( pstSrcDst0[-SrcDst_u16Stride + 1] )// x==1, y=-1
                    {
                        Src2 = pstSrcDst0[-SrcDst_u16Stride + 1];
                        *pstSrcDst0 = Src2;
                        ++pstRegion[Src2 - 1].u32Area;
                        pstRegion[Src2 - 1].u16Left = 0;
                        pstRegion[Src2 - 1].u16Bottom = y;
                    }
                    else
                    {
                        FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                        if ( !FreeLabel )
                        {
                            region_full = 1;
                            break;
                        }
                        idx[FreeLabel] = FreeLabel;
                        *pstSrcDst0 = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Left = 0;
                        pstRegion[FreeLabel - 1].u16Right = 0;
                        pstRegion[FreeLabel - 1].u16Top = y;
                        pstRegion[FreeLabel - 1].u16Bottom = y;
                    }
                }
                else if ( x )
                {
                    if ( pstSrcDst0[x - 1] )
                    {
                        Src3 = pstSrcDst0[x - 1];
                        pstSrcDst0[x] = Src3;
                        ++pstRegion[Src3 - 1].u32Area;
                        pstRegion[Src3 - 1].u16Right = x;
                    }
                    else
                    {
                        FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                        if ( !FreeLabel )
                        {
                            region_full = 1;
                            break;
                        }
                        idx[FreeLabel] = FreeLabel;
                        pstSrcDst0[x] = FreeLabel;
                        ++pstRegion[FreeLabel - 1].u32Area;
                        pstRegion[FreeLabel - 1].u16Left = x;
                        pstRegion[FreeLabel - 1].u16Right = x;
                        pstRegion[FreeLabel - 1].u16Top = 0;
                        pstRegion[FreeLabel - 1].u16Bottom = 0;
                    }
                }
                else
                {
                    FreeLabel = CVI_CCL_GetFreeLabel(pstRegion);
                    if ( !FreeLabel )
                    {
                        region_full = 1;
                        break;
                    }
                    idx[FreeLabel] = FreeLabel;
                    *pstSrcDst0 = FreeLabel;
                    ++pstRegion[FreeLabel - 1].u32Area;
                    pstRegion[FreeLabel - 1].u16Left = 0;
                    pstRegion[FreeLabel - 1].u16Right = 0;
                    pstRegion[FreeLabel - 1].u16Top = 0;
                    pstRegion[FreeLabel - 1].u16Bottom = 0;
                }
            }
        }
        if ( region_full == 1 )
            break;
        pstSrcDst0 += SrcDst_u16Stride;
    }
    new_range_start->u16X = x;
    new_range_start->u16Y = y;
    if ( new_range_start->u16X == Src_u16Width && new_range_start->u16Y == SrcDst_u16Height )
        not_labeled = 1;
    return not_labeled;
}

uint16_t *CVI_CCL_RmSmallBlob(IVE_REGION_S *pstRegion, uint16_t range_start_u16Y, uint16_t *u16AreaThr, uint16_t u16Step, int not_labeled)
{
    uint16_t *result;
    uint16_t u16AreaThr0;
    int RM_Done;
    uint8_t OutOfRange;
    uint8_t i;

    u16AreaThr0 = *u16AreaThr;
    RM_Done = 0;
    while ( !RM_Done )
    {
        OutOfRange = 0;
        for ( i = 0; i <= 253; ++i )
        {
            if ( pstRegion[i].u16Bottom >= range_start_u16Y - 1 )
            {
                ++OutOfRange;
            }
            else if ( pstRegion[i].u32Area <= u16AreaThr0 )
            {
                if ( pstRegion[i].u32Area )
                    memset(&pstRegion[i], 0, sizeof(IVE_REGION_S));
                RM_Done = 1;
            }
        }
        if ( OutOfRange == 254 )
        {
            for ( i = 0; i <= 253u; ++i )
            {
                if ( pstRegion[i].u32Area <= u16AreaThr0 )
                {
                    if ( pstRegion[i].u32Area )
                        memset(&pstRegion[i], 0, sizeof(IVE_REGION_S));
                    RM_Done = 1;
                }
            }
        }
        if ( !RM_Done )
        {
            if ( not_labeled )
                RM_Done = 1;
            else
                u16AreaThr0 += u16Step;
        }
    }
    result = u16AreaThr;
    *u16AreaThr = u16AreaThr0;
    return result;
}

int CVI_CCL_SecSca(uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride, IVE_REGION_S *pstRegion, uint16_t Src_u16Width, uint16_t Src_u16Height, IVE_POINT_U16_S *range_start, IVE_POINT_U16_S *new_range_start, uint8_t *idx, uint16_t *u16AreaThr, uint16_t u16Step, int not_labeled)
{
    int result;
    int i, x, y;
    uint16_t v20, range_start_u16Y, range_end_u16Y;
    int v14;
    uint8_t *pstSrcDst0;

    for ( i = 1; i <= 254; ++i )
        idx[i] = idx[idx[i]];
    for ( i = 1; i <= 254; ++i )
    {
        if ( i != idx[i] )
        {
            pstRegion[idx[i] - 1].u32Area += pstRegion[i - 1].u32Area;
            if ( pstRegion[idx[i] - 1].u16Top > pstRegion[i - 1].u16Top )
                pstRegion[idx[i] - 1].u16Top = pstRegion[i - 1].u16Top;
            if ( pstRegion[idx[i] - 1].u16Bottom < pstRegion[i - 1].u16Bottom )
                pstRegion[idx[i] - 1].u16Bottom = pstRegion[i - 1].u16Bottom;
            if ( pstRegion[idx[i] - 1].u16Left > pstRegion[i - 1].u16Left )
                pstRegion[idx[i] - 1].u16Left = pstRegion[i - 1].u16Left;
            if ( pstRegion[idx[i] - 1].u16Right < pstRegion[i - 1].u16Right )
                pstRegion[idx[i] - 1].u16Right = pstRegion[i - 1].u16Right;
            memset(&pstRegion[i - 1], 0, sizeof(IVE_REGION_S));
        }
    }
    CVI_CCL_RmSmallBlob(pstRegion, new_range_start->u16Y, u16AreaThr, u16Step, not_labeled);
    for ( i = 1; i <= 254; ++i )
    {
        if ( pstRegion[idx[i] - 1].u32Area == 0)
            idx[i] = 0;
    }
    range_end_u16Y = MIN2(Src_u16Height - 1, new_range_start->u16Y);
    v20 = MIN2(Src_u16Width - 1, new_range_start->u16X);
    v14 = MAX2(range_end_u16Y - 1, 0);

    if ( range_start->u16X + SrcDst_u16Stride * range_start->u16Y >= v20 + v14 * SrcDst_u16Stride )
    {
        if ( range_end_u16Y - 1 < 0 )
            range_start_u16Y = 0;
        else
            range_start_u16Y = range_end_u16Y - 1;
    }
    else
    {
        range_start_u16Y = range_start->u16Y;
    }
    pstSrcDst0 = &pstSrcDst[range_start_u16Y * SrcDst_u16Stride];
    for ( y = range_start_u16Y; ; ++y )
    {
        result = y;
        if ( y > range_end_u16Y )
            break;
        for ( x = 0; x < Src_u16Width && ((y != range_end_u16Y) || (x < new_range_start->u16X)); ++x )
        {
            if ( pstSrcDst0[x] )
                pstSrcDst0[x] = idx[pstSrcDst0[x]];
        }
        pstSrcDst0 += SrcDst_u16Stride;
    }
    return result;
}
