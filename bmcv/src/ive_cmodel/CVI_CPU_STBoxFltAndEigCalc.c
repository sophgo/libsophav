#include <stdio.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )
#define HIBYTE(x)   (*((char *)&(x)+1))
#define LOBYTE(x)   (*((char *)&(x)))

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/corner.cpp
cornerEigenValsVecs()
*/
int CVI_CPU_STBoxFltAndEigCalc(
    int16_t *pstGrad_S8C2, uint16_t Grad_u16Stride,
    uint16_t *pstEigen, uint16_t Eigen_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t *u16MaxEig)
{
    int result = 0;
    int x1, y1;
    int corr_h1, corr_v1, cross_corr_hv1;
    int corr_h, corr_v, cross_corr_hv;
    char GradH_Table[10];
    char GradV_Table[10];
    short GradVH_Table[10];
    int Loc0;
    int Eigen0;
    unsigned short x, y, xx, yy;
    unsigned short *pstEigen0;
    short *pstGrad_S8C2_0;

    pstGrad_S8C2_0 = pstGrad_S8C2;
    pstEigen0 = pstEigen;
    *u16MaxEig = 0;
    for ( y = 0; y <= Src_u16Height - 1 ; ++y )
    {
        result = y;
        for ( x = 0; x <= Src_u16Width - 1; ++x )
        {
            corr_h = 0;
            cross_corr_hv = 0;
            corr_v = 0;
            for ( yy = 0; yy < 3; ++yy )
            {
                for ( xx = 0; xx < 3; ++xx )
                {
                    y1 = MIN2((Src_u16Height - 1), MAX2(0, y + yy - 1));
                    x1 = MIN2((Src_u16Width - 1), MAX2(0, x + xx - 1));
                    Loc0 = x1 + y1 * Grad_u16Stride;
                    GradVH_Table[3 * yy + xx] = pstGrad_S8C2_0[Loc0];
                    GradV_Table[3 * yy + xx] = HIBYTE(GradVH_Table[3 * yy + xx]);
                    GradH_Table[3 * yy + xx] = LOBYTE(GradVH_Table[3 * yy + xx]);
                    corr_h += (int)GradV_Table[3 * yy + xx] * (int)GradV_Table[3 * yy + xx];
                    cross_corr_hv += (int)GradH_Table[3 * yy + xx] * (int)GradV_Table[3 * yy + xx];
                    corr_v += (int)GradH_Table[3 * yy + xx] * (int)GradH_Table[3 * yy + xx];
                }
            }
            corr_h1 = (corr_h + 8) >> 4;
            if ( cross_corr_hv < 0 )
                cross_corr_hv1 = ((cross_corr_hv - 8) >> 4) + 1;
            else
                cross_corr_hv1 = (cross_corr_hv + 8) >> 4;
            corr_v1 = (corr_v + 8) >> 4;

            // if ( corr_v1 + corr_h1 )
            // {
            //     if ( corr_v1 * corr_h1 - cross_corr_hv1 * cross_corr_hv1 >= 0 )
            //     {
            //         Eigen0 = (corr_v1 * corr_h1 - cross_corr_hv1 * cross_corr_hv1) / (corr_v1 + corr_h1);
            //         Eigen0 += Eigen0 * Eigen0 / (corr_v1 + corr_h1);
            //     }
            //     else
            //     {
            //         Eigen0 = 0;
            //     }
            // }
            // else
            // {
            //     Eigen0 = 0;
            // }
            long long val_v = corr_v1;
            long long val_h = corr_h1;
            long long val_c = cross_corr_hv1;
             long long denominator = val_v + val_h;
            if ( denominator > 0 )
            {
                long long numerator = val_v * val_h - val_c * val_c;

                if ( numerator >= 0 )
                {
                    long long eig_ll = numerator / denominator;
                    eig_ll += (eig_ll * eig_ll) / denominator;

                    Eigen0 = (int)eig_ll;
                }
                else
                {
                    Eigen0 = 0;
                }
            }
            else
            {
                Eigen0 = 0;
            }



            Eigen0 = MIN2(65535, MAX2(0, Eigen0));

            pstEigen0[x + Eigen_u16Stride * y] = (unsigned short)Eigen0;
            *u16MaxEig = MAX2(*u16MaxEig, (unsigned short)Eigen0);
        }
    }
    return result;
}