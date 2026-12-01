#include "cvi_ive_cpu.h"
#include <stdlib.h>

//#define abs(a)    (((a)<0)? (-(a)):(a))

// pstBgDiffFg: S8C1
// pstCurGrad:  S8C2    (gx, gy)
// pstBgGrad:   S8C2    (gx, gy)
// pstGradFg:   U8C1
int CVI_CPU_GradFg(
    int8_t *pstBgDiffFg, uint16_t BgDiffFg_u16Stride,
    int8_t *pstCurGrad, uint16_t CurGrad_u16Stride,
    int8_t *pstBgGrad, uint16_t BgGrad_u16Stride,
    uint8_t *pstGradFg, uint16_t GradFg_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_GRAD_FG_MODE_E enMode, uint16_t u16EdwFactor,
    uint8_t u8CrlCoefThr, uint8_t u8MagCrlThr,
    uint8_t u8MinMagDiff, uint8_t u8NoiseVal, uint8_t u8EdwDark)
{
    int result;
    int Diff2Left;
    int Diff2Right;
    int Diff2Up;
    int Diff2Down;
    short down_CurGrad_y;
    int SmallGrad_0;
    int Max_abs_Grad;
    int level_00;
    int level_64;
    int CurGrad2BgGrad_Diff_pow2;
    int Adjusted_Max_abs_Grad_pow2;
    int Curr_Has_Bigger_Edge;
    int AboveMinMagDiff_0;
    short center_abs_BgDiffFg;
    short down_abs_CurGrad;
    short up_abs_CurGrad;
    short right_abs_CurGrad;
    short left_abs_CurGrad;
    short LR_MaxGrad;
    short down_CurGrad_absum;
    short down_CurGrad_x;
    short up_CurGrad_absum;
    short up_CurGrad_y;
    short up_CurGrad_x;
    short right_CurGrad_absum;
    short right_CurGrad_y;
    short right_CurGrad_x;
    short left_CurGrad_absum;
    short left_CurGrad_y;
    short left_CurGrad_x;
    short BgDiffFg_x0;
    int SmallDetail;
    char Grad_Level_1;
    char Grad_Level_0;
    int corr_cur_bg_0;
    int center_BgGrad_absum;
    int corr_bg_bg_0;
    int BgGrad_y0;
    int BgGrad_x0;
    int center_CurGrad_absum;
    int corr_cur_cur_0;
    int CurGrad_y0;
    int CurGrad_x0;
    unsigned short x_x2;
    unsigned short y;
    unsigned short x;
    int NoiseVal_pow2;
    int MagCrlThr_pow2;
    unsigned short CurGrad_Stride_0;
    unsigned short BgGrad_Stride_0;
    int8_t left_BgDiffFg, right_BgDiffFg, up_BgDiffFg, down_BgDiffFg;

    int xm1, xp1;
    int ym1, yp1;

    MagCrlThr_pow2 = u8MagCrlThr * u8MagCrlThr;
    NoiseVal_pow2 = u8NoiseVal * u8NoiseVal;
    CurGrad_Stride_0 = 2 * CurGrad_u16Stride;
    BgGrad_Stride_0 = 2 * BgGrad_u16Stride;
    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= (int)u16Height )
            break;
        for ( x = 0; x < (int)u16Width; ++x )
        {
            Grad_Level_1 = 0;
            SmallDetail = 0;
            BgDiffFg_x0 = pstBgDiffFg[x];
            x_x2 = 2 * x;
            BgGrad_x0 = pstBgGrad[(2 * x)];
            BgGrad_y0 = pstBgGrad[(2 * x) + 1];
            CurGrad_x0 = pstCurGrad[(2 * x)];
            CurGrad_y0 = pstCurGrad[(2 * x) + 1];
            if ( enMode )                             // or u8EdwDark?
            {
                xm1 = (x==0)? 0 : -2;
                xp1 = (x==u16Width-1)? 0 : 2;

                ym1 = (y==0)? 0 : -1;
                yp1 = (y==u16Height-1)? 0 : 1;

                left_CurGrad_x = pstCurGrad[x_x2 + xm1];
                left_CurGrad_y = pstCurGrad[x_x2 + xm1 +1];
                right_CurGrad_x = pstCurGrad[x_x2 + xp1];
                right_CurGrad_y = pstCurGrad[x_x2 + xp1 +1];
                up_CurGrad_x = pstCurGrad[x_x2 + ym1 * CurGrad_Stride_0];
                up_CurGrad_y = pstCurGrad[x_x2 + ym1 * CurGrad_Stride_0 + 1];
                down_CurGrad_x = pstCurGrad[x_x2 + yp1 * CurGrad_Stride_0];
                down_CurGrad_y = pstCurGrad[x_x2 + yp1 * CurGrad_Stride_0 + 1];

                center_CurGrad_absum = abs(CurGrad_y0) + abs(CurGrad_x0);
                center_BgGrad_absum = abs(BgGrad_y0) + abs(BgGrad_x0);
                left_CurGrad_absum = abs(left_CurGrad_y) + abs(left_CurGrad_x);
                right_CurGrad_absum = abs(right_CurGrad_y) + abs(right_CurGrad_x);
                up_CurGrad_absum = abs(up_CurGrad_y) + abs(up_CurGrad_x);
                down_CurGrad_absum = abs(down_CurGrad_y) + abs(down_CurGrad_x);
                Diff2Left = abs(center_BgGrad_absum - left_CurGrad_absum);
                if ( Diff2Left < abs(center_BgGrad_absum - center_CurGrad_absum) )
                {
                    center_CurGrad_absum = left_CurGrad_absum;
                    CurGrad_x0 = left_CurGrad_x;
                    CurGrad_y0 = left_CurGrad_y;
                }
                Diff2Right = abs(center_BgGrad_absum - right_CurGrad_absum);
                if ( Diff2Right < abs(center_BgGrad_absum - center_CurGrad_absum) )
                {
                    center_CurGrad_absum = right_CurGrad_absum;
                    CurGrad_x0 = right_CurGrad_x;
                    CurGrad_y0 = right_CurGrad_y;
                }
                Diff2Up = abs(center_BgGrad_absum - up_CurGrad_absum);
                if ( Diff2Up < abs(center_BgGrad_absum - center_CurGrad_absum) )
                {
                    center_CurGrad_absum = up_CurGrad_absum;
                    CurGrad_x0 = up_CurGrad_x;
                    CurGrad_y0 = up_CurGrad_y;
                }
                Diff2Down = abs(center_BgGrad_absum - down_CurGrad_absum);
                if ( Diff2Down < abs(center_BgGrad_absum - center_CurGrad_absum) )
                {
                    CurGrad_x0 = down_CurGrad_x;
                    CurGrad_y0 = down_CurGrad_y;
                }
            }
            corr_cur_bg_0 = BgGrad_y0 * CurGrad_y0 + BgGrad_x0 * CurGrad_x0;
            corr_cur_cur_0 = CurGrad_y0 * CurGrad_y0 + CurGrad_x0 * CurGrad_x0;
            corr_bg_bg_0 = BgGrad_y0 * BgGrad_y0 + BgGrad_x0 * BgGrad_x0;
            if ( corr_cur_cur_0 >= MagCrlThr_pow2 || BgGrad_y0 * BgGrad_y0 + BgGrad_x0 * BgGrad_x0 >= MagCrlThr_pow2 )
            {
                xm1 = (x==0)? 0 : -1;
                xp1 = (x==u16Width-1)? 0 : 1;

                ym1 = (y==0)? 0 : -1;
                yp1 = (y==u16Height-1)? 0 : 1;

                left_BgDiffFg  = pstBgDiffFg[x + xm1];
                right_BgDiffFg = pstBgDiffFg[x + xp1];
                up_BgDiffFg    = pstBgDiffFg[x + ym1 * BgDiffFg_u16Stride];
                down_BgDiffFg  = pstBgDiffFg[x + yp1 * BgDiffFg_u16Stride];

                CurGrad2BgGrad_Diff_pow2 =   (CurGrad_y0 - BgGrad_y0) * (CurGrad_y0 - BgGrad_y0)
                                           + (CurGrad_x0 - BgGrad_x0) * (CurGrad_x0 - BgGrad_x0);
                SmallGrad_0 = corr_cur_bg_0 * corr_cur_bg_0 <= ((((10486 * u8CrlCoefThr) >> 10)
                              * (((BgGrad_y0 * BgGrad_y0
                                   + BgGrad_x0 * BgGrad_x0)
                                  * (CurGrad_y0 * CurGrad_y0
                                     + CurGrad_x0 * CurGrad_x0)) & 0x3FF)) >> 10)
                              + ((10486 * u8CrlCoefThr) >> 10)
                              * (((BgGrad_y0 * BgGrad_y0 + BgGrad_x0 * BgGrad_x0)
                                  * (CurGrad_y0 * CurGrad_y0 + CurGrad_x0 * CurGrad_x0)) >> 10)
                              || corr_cur_bg_0 <= 0
                              || corr_cur_cur_0 <= NoiseVal_pow2
                              || corr_bg_bg_0 <= NoiseVal_pow2;

                AboveMinMagDiff_0 = abs(abs(CurGrad_y0) + abs(CurGrad_x0) - (abs(BgGrad_y0) + abs(BgGrad_x0))) >= u8MinMagDiff;
                SmallDetail = SmallGrad_0 && AboveMinMagDiff_0; // int

                left_abs_CurGrad    = abs(left_BgDiffFg);
                right_abs_CurGrad   = abs(right_BgDiffFg);
                up_abs_CurGrad      = abs(up_BgDiffFg);
                down_abs_CurGrad    = abs(down_BgDiffFg);
                center_abs_BgDiffFg = abs(BgDiffFg_x0);

                if ( left_abs_CurGrad <= right_abs_CurGrad )
                    LR_MaxGrad = right_abs_CurGrad;
                else
                    LR_MaxGrad = left_abs_CurGrad;

                if ( up_abs_CurGrad <= down_abs_CurGrad )
                    Max_abs_Grad = down_abs_CurGrad;
                else
                    Max_abs_Grad = up_abs_CurGrad;

                if ( LR_MaxGrad <= Max_abs_Grad )
                    Max_abs_Grad = Max_abs_Grad;
                else
                    Max_abs_Grad = LR_MaxGrad;

                if ( Max_abs_Grad <= center_abs_BgDiffFg )
                    Max_abs_Grad = center_abs_BgDiffFg;

                Adjusted_Max_abs_Grad_pow2 = (u16EdwFactor * Max_abs_Grad * Max_abs_Grad) >> 10;
                Curr_Has_Bigger_Edge = BgDiffFg_x0 < 0 && corr_cur_cur_0 > corr_bg_bg_0 && u8EdwDark;
                level_00 = Adjusted_Max_abs_Grad_pow2 <= CurGrad2BgGrad_Diff_pow2 && !Curr_Has_Bigger_Edge;
                Grad_Level_1 = (Adjusted_Max_abs_Grad_pow2 <= 16 * CurGrad2BgGrad_Diff_pow2)// level_16
                      + (Adjusted_Max_abs_Grad_pow2 <= 4 * CurGrad2BgGrad_Diff_pow2)// level_04
                      + level_00;
                level_64 = Adjusted_Max_abs_Grad_pow2 <= CurGrad2BgGrad_Diff_pow2 << 6 && Curr_Has_Bigger_Edge;
                Grad_Level_1 = level_64 + Grad_Level_1;
            }
            Grad_Level_0 = 0;
            if ( CurGrad_y0 * CurGrad_y0 + CurGrad_x0 * CurGrad_x0 >= MagCrlThr_pow2 )
                Grad_Level_0 = 16;
            if ( BgGrad_y0 * BgGrad_y0 + BgGrad_x0 * BgGrad_x0 >= MagCrlThr_pow2 )
                Grad_Level_0 |= 32;
            if ( corr_cur_cur_0 > corr_bg_bg_0 )
                Grad_Level_0 |= 8;
            if ( BgDiffFg_x0 )
                Grad_Level_0 |= 4;
            if ( SmallDetail )
                Grad_Level_0 |= 1;
            pstGradFg[x] = (Grad_Level_1 << 6) | Grad_Level_0;
        }
        pstBgDiffFg += BgDiffFg_u16Stride;
        pstCurGrad += CurGrad_Stride_0;
        pstBgGrad += BgGrad_Stride_0;
        pstGradFg += GradFg_u16Stride;
    }
    return result;
}