#include "cvi_ive_cpu.h"

int CVI_CPU_OrdStatFilter(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_ORD_STAT_FILTER_MODE_E enMode)
{
    int result;

    uint8_t I00, I01, I02;
    uint8_t I10, I11, I12;
    uint8_t I20, I21, I22;
    uint8_t Iout_1, Iout_2;
    uint8_t min_of_max3, max_of_min3;
    int pix22, pix21, pix20;
    int pix12, pix11, pix10;
    int pix02, pix01, pix00;
    int xm1, x0, xp1;
    int ym1, y0, yp1;
    int x, y;

    result = enMode;
    if ( enMode )
    {
        if ( enMode == 1 )                          // IVE_ORD_STAT_FILTER_MODE_MAX
        {
            for ( y = 0; ; ++y )
            {
                result = u16Height;
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width; ++x )
                {
                    xm1 = (x==0)? 0 : -1;
                    x0  = 0;
                    xp1 = (x==u16Width-1)? 0 : 1;

                    ym1 = (y==0)? 0 : -1;
                    y0  = 0;
                    yp1 = (y==u16Height-1)? 0 : 1;

                    pix00 = ( x + xm1 ) + ym1 * Src_u16Stride;
                    pix01 = ( x + x0  ) + ym1 * Src_u16Stride;
                    pix02 = ( x + xp1 ) + ym1 * Src_u16Stride;

                    pix10 = ( x + xm1 ) + y0 * Src_u16Stride;
                    pix11 = ( x + x0  ) + y0 * Src_u16Stride;
                    pix12 = ( x + xp1 ) + y0 * Src_u16Stride;

                    pix20 = ( x + xm1 ) + yp1 * Src_u16Stride;
                    pix21 = ( x + x0  ) + yp1 * Src_u16Stride;
                    pix22 = ( x + xp1 ) + yp1 * Src_u16Stride;

                    I00 = pstSrc[pix00];
                    I01 = pstSrc[pix01];
                    I02 = pstSrc[pix02];
                    I10 = pstSrc[pix10];
                    I11 = pstSrc[pix11];
                    I12 = pstSrc[pix12];
                    I20 = pstSrc[pix20];
                    I21 = pstSrc[pix21];
                    I22 = pstSrc[pix22];

                    CVI_CPU_Sort3ElemAscend(&I00, &I10, &I20);
                    CVI_CPU_Sort3ElemAscend(&I01, &I11, &I21);
                    CVI_CPU_Sort3ElemAscend(&I02, &I12, &I22);

                    if ( I20 <= I21 )
                    {
                        if ( I21 <= I22 )
                            Iout_1 = I22;
                        else
                            Iout_1 = I21;
                    }
                    else
                    {
                        if ( I20 <= I22 )
                            Iout_1 = I22;
                        else
                            Iout_1 = I20;
                    }
                    pstDst[x] = Iout_1;
                }
                pstSrc += Src_u16Stride;
                pstDst += Dst_u16Stride;
            }
        }
        else if ( enMode == 2 )                     // IVE_ORD_STAT_FILTER_MODE_MIN
        {
            for ( y = 0; ; ++y )
            {
                result = u16Height;
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width; ++x )
                {
                    xm1 = (x==0)? 0 : -1;
                    x0  = 0;
                    xp1 = (x==u16Width-1)? 0 : 1;

                    ym1 = (y==0)? 0 : -1;
                    y0  = 0;
                    yp1 = (y==u16Height-1)? 0 : 1;

                    pix00 = ( x + xm1 ) + ym1 * Src_u16Stride;
                    pix01 = ( x + x0  ) + ym1 * Src_u16Stride;
                    pix02 = ( x + xp1 ) + ym1 * Src_u16Stride;

                    pix10 = ( x + xm1 ) + y0 * Src_u16Stride;
                    pix11 = ( x + x0  ) + y0 * Src_u16Stride;
                    pix12 = ( x + xp1 ) + y0 * Src_u16Stride;

                    pix20 = ( x + xm1 ) + yp1 * Src_u16Stride;
                    pix21 = ( x + x0  ) + yp1 * Src_u16Stride;
                    pix22 = ( x + xp1 ) + yp1 * Src_u16Stride;

                    I00 = pstSrc[pix00];
                    I01 = pstSrc[pix01];
                    I02 = pstSrc[pix02];
                    I10 = pstSrc[pix10];
                    I11 = pstSrc[pix11];
                    I12 = pstSrc[pix12];
                    I20 = pstSrc[pix20];
                    I21 = pstSrc[pix21];
                    I22 = pstSrc[pix22];

                    CVI_CPU_Sort3ElemAscend(&I00, &I10, &I20);
                    CVI_CPU_Sort3ElemAscend(&I01, &I11, &I21);
                    CVI_CPU_Sort3ElemAscend(&I02, &I12, &I22);

                    if ( I00 >= I01 )
                    {
                        if ( I01 >= I02 )
                            Iout_2 = I02;
                        else
                            Iout_2 = I01;
                    }
                    else
                    {
                        if ( I00 >= I02 )
                            Iout_2 = I02;
                        else
                            Iout_2 = I00;
                    }
                    pstDst[x] = Iout_2;
                }
                pstSrc += Src_u16Stride;
                pstDst += Dst_u16Stride;
            }
        }
    }
    else                                          // IVE_ORD_STAT_FILTER_MODE_MEDIAN
    {
        for ( y = 0; ; ++y )
        {
            result = u16Height;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x )
            {
                xm1 = (x==0)? 0 : -1;
                x0  = 0;
                xp1 = (x==u16Width-1)? 0 : 1;

                ym1 = (y==0)? 0 : -1;
                y0  = 0;
                yp1 = (y==u16Height-1)? 0 : 1;

                pix00 = ( x + xm1 ) + ym1 * Src_u16Stride;
                pix01 = ( x + x0  ) + ym1 * Src_u16Stride;
                pix02 = ( x + xp1 ) + ym1 * Src_u16Stride;

                pix10 = ( x + xm1 ) + y0 * Src_u16Stride;
                pix11 = ( x + x0  ) + y0 * Src_u16Stride;
                pix12 = ( x + xp1 ) + y0 * Src_u16Stride;

                pix20 = ( x + xm1 ) + yp1 * Src_u16Stride;
                pix21 = ( x + x0  ) + yp1 * Src_u16Stride;
                pix22 = ( x + xp1 ) + yp1 * Src_u16Stride;

                I00 = pstSrc[pix00];
                I01 = pstSrc[pix01];
                I02 = pstSrc[pix02];
                I10 = pstSrc[pix10];
                I11 = pstSrc[pix11];
                I12 = pstSrc[pix12];
                I20 = pstSrc[pix20];
                I21 = pstSrc[pix21];
                I22 = pstSrc[pix22];

                CVI_CPU_Sort3ElemAscend(&I00, &I10, &I20);
                CVI_CPU_Sort3ElemAscend(&I01, &I11, &I21);
                CVI_CPU_Sort3ElemAscend(&I02, &I12, &I22);

                if ( I00 <= I01 )
                {
                    if ( I01 <= I02 )
                        max_of_min3 = I02;
                    else
                        max_of_min3 = I01;
                }
                else
                {
                    if ( I00 <= I02 )
                        max_of_min3 = I02;
                    else
                        max_of_min3 = I00;
                }

                CVI_CPU_Sort3ElemAscend(&I10, &I11, &I12);

                if ( I20 >= I21 )
                {
                    if ( I21 >= I22 )
                        min_of_max3 = I22;
                    else
                        min_of_max3 = I21;
                }
                else
                {
                    if ( I20 >= I22 )
                        min_of_max3 = I22;
                    else
                        min_of_max3 = I20;
                }

                CVI_CPU_Sort3ElemAscend(&max_of_min3, &I11, &min_of_max3);

                pstDst[x] = I11;
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
    }
    return result;
}
