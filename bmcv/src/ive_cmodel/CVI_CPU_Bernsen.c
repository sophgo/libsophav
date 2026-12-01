#include "cvi_ive_cpu.h"
#include <stdlib.h>
#include <stdio.h>

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

int CVI_CPU_Bernsen(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t u8WinSize, uint8_t u8Thr, uint8_t u8ContrastThreshold,
    IVE_BERNSEN_MODE_E enMode)
{
    int result;
    int xm2, xm1, x0, xp1, xp2;
    int ym2, ym1, y0, yp1, yp2;
    uint8_t pix44, pix43, pix42, pix41, pix40;
    uint8_t pix34, pix33, pix32, pix31, pix30;
    uint8_t pix24, pix23, pix22, pix21, pix20;
    uint8_t pix14, pix13, pix12, pix11, pix10;
    uint8_t pix04, pix03, pix02, pix01, pix00;
    uint8_t Max0, Max1, Max2, Max3, Max4;
    uint8_t Min0, Min1, Min2, Min3, Min4;
    int x, y, Thr;
    uint8_t Max, Min, Thr0, Thr1;

    if((enMode != IVE_BERNSEN_MODE_NORMAL) &&  (enMode != IVE_BERNSEN_MODE_THRESH) && (enMode != IVE_BERNSEN_MODE_PAPER))
        return -1;

    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
        {
            xm2 = (x==0)? 0 : (x==1)? -1 : -2;
            xm1 = (x==0)? 0 : -1;
            x0  = 0;
            xp1 = (x==u16Width-1)? 0 : 1;
            xp2 = (x==u16Width-1)? 0 : (x==u16Width-2)? 1 : 2;

            ym2 = (y==0)? 0 : (y==1)? -1 : -2;
            ym1 = (y==0)? 0 : -1;
            y0  = 0;
            yp1 = (y==u16Height-1)? 0 : 1;
            yp2 = (y==u16Height-1)? 0 : (y==u16Height-2)? 1 : 2;

            if(u8WinSize == 3)  {
                xm2 = xp2 = x0;
                ym2 = yp2 = y0;
            }

            pix00 = pstSrc[( x + xm2 ) + ym2 * Src_u16Stride];
            pix01 = pstSrc[( x + xm1 ) + ym2 * Src_u16Stride];
            pix02 = pstSrc[( x + x0  ) + ym2 * Src_u16Stride];
            pix03 = pstSrc[( x + xp1 ) + ym2 * Src_u16Stride];
            pix04 = pstSrc[( x + xp2 ) + ym2 * Src_u16Stride];

            pix10 = pstSrc[( x + xm2 ) + ym1 * Src_u16Stride];
            pix11 = pstSrc[( x + xm1 ) + ym1 * Src_u16Stride];
            pix12 = pstSrc[( x + x0  ) + ym1 * Src_u16Stride];
            pix13 = pstSrc[( x + xp1 ) + ym1 * Src_u16Stride];
            pix14 = pstSrc[( x + xp2 ) + ym1 * Src_u16Stride];

            pix20 = pstSrc[( x + xm2 ) + y0  * Src_u16Stride];
            pix21 = pstSrc[( x + xm1 ) + y0  * Src_u16Stride];
            pix22 = pstSrc[( x + x0  ) + y0  * Src_u16Stride];
            pix23 = pstSrc[( x + xp1 ) + y0  * Src_u16Stride];
            pix24 = pstSrc[( x + xp2 ) + y0  * Src_u16Stride];

            pix30 = pstSrc[( x + xm2 ) + yp1 * Src_u16Stride];
            pix31 = pstSrc[( x + xm1 ) + yp1 * Src_u16Stride];
            pix32 = pstSrc[( x + x0  ) + yp1 * Src_u16Stride];
            pix33 = pstSrc[( x + xp1 ) + yp1 * Src_u16Stride];
            pix34 = pstSrc[( x + xp2 ) + yp1 * Src_u16Stride];

            pix40 = pstSrc[( x + xm2 ) + yp2 * Src_u16Stride];
            pix41 = pstSrc[( x + xm1 ) + yp2 * Src_u16Stride];
            pix42 = pstSrc[( x + x0  ) + yp2 * Src_u16Stride];
            pix43 = pstSrc[( x + xp1 ) + yp2 * Src_u16Stride];
            pix44 = pstSrc[( x + xp2 ) + yp2 * Src_u16Stride];

            Max0 = MAX2(MAX2(MAX2(pix00, pix01), MAX2(pix02, pix03)), pix04);
            Max1 = MAX2(MAX2(MAX2(pix10, pix11), MAX2(pix12, pix13)), pix14);
            Max2 = MAX2(MAX2(MAX2(pix20, pix21), MAX2(pix22, pix23)), pix24);
            Max3 = MAX2(MAX2(MAX2(pix30, pix31), MAX2(pix32, pix33)), pix34);
            Max4 = MAX2(MAX2(MAX2(pix40, pix41), MAX2(pix42, pix43)), pix44);
            Max  = MAX2(MAX2(MAX2(Max0, Max1), MAX2(Max2, Max3)), Max4);

            Min0 = MIN2(MIN2(MIN2(pix00, pix01), MIN2(pix02, pix03)), pix04);
            Min1 = MIN2(MIN2(MIN2(pix10, pix11), MIN2(pix12, pix13)), pix14);
            Min2 = MIN2(MIN2(MIN2(pix20, pix21), MIN2(pix22, pix23)), pix24);
            Min3 = MIN2(MIN2(MIN2(pix30, pix31), MIN2(pix32, pix33)), pix34);
            Min4 = MIN2(MIN2(MIN2(pix40, pix41), MIN2(pix42, pix43)), pix44);
            Min  = MIN2(MIN2(MIN2(Min0, Min1), MIN2(Min2, Min3)), Min4);

            Thr = (Max + Min + 1) >> 1;
            Thr = MAX2(0, MIN2(255, Thr));
            Thr0 = (uint8_t) Thr;

            Thr = (Thr + u8Thr + 1)>>1;
            Thr = MAX2(0, MIN2(255, Thr));
            Thr1 = (uint8_t) Thr;

            if(enMode == IVE_BERNSEN_MODE_NORMAL)
                pstDst[x] = (pix22 < Thr0)? 0 : 255;
            else if(enMode == IVE_BERNSEN_MODE_THRESH){
                pstDst[x] = (pix22 < Thr1)? 0 : 255;
            }else if(enMode == IVE_BERNSEN_MODE_PAPER){
                int localContrast = Max - Min;
                if (localContrast < u8ContrastThreshold) {
                    pstDst[x] = Thr0 >= u8Thr ? 255 : 0;
                }
                else {
                    pstDst[x] = pix22 >= Thr0 ? 255 : 0;
                }
            }
        }
        pstSrc += Src_u16Stride;
        pstDst += Dst_u16Stride;
    }
    result = 0;
    return result;
}
