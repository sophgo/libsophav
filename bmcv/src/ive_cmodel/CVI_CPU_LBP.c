#include "cvi_ive_cpu.h"
#include "stdlib.h"

int CVI_CPU_LBP(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_8BIT_U un8BitThr, uint8_t enMode)
{
    int result;
    int x, y;
    int xm1, x0, xp1;
    int ym1, y0, yp1;
    uint8_t I00, I01, I02;
    uint8_t I10, I11, I12;
    uint8_t I20, I21, I22;
    int pix22, pix21, pix20;
    int pix12, pix11, pix10;
    int pix02, pix01, pix00;
    uint8_t u8BitThr = un8BitThr.u8Val;
    int8_t s8BitThr = un8BitThr.s8Val;

    if ( enMode )
    {
        result = enMode;
        if ( enMode == 1 )                          // IVE_LBP_CMP_MODE_ABS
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

                    pstDst[x] = ((abs(I00 - I11) >= u8BitThr) << 7) +
                                ((abs(I01 - I11) >= u8BitThr) << 6) +
                                ((abs(I02 - I11) >= u8BitThr) << 5) +
                                ((abs(I12 - I11) >= u8BitThr) << 4) +
                                ((abs(I22 - I11) >= u8BitThr) << 3) +
                                ((abs(I21 - I11) >= u8BitThr) << 2) +
                                ((abs(I20 - I11) >= u8BitThr) << 1) +
                                ((abs(I10 - I11) >= u8BitThr) << 0);
                }
                pstSrc += Src_u16Stride;
                pstDst += Dst_u16Stride;
            }
        }
    }
    else                                          // IVE_LBP_CMP_MODE_NORMAL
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

                pstDst[x] = (((I00 - I11) >= s8BitThr) << 7) +
                            (((I01 - I11) >= s8BitThr) << 6) +
                            (((I02 - I11) >= s8BitThr) << 5) +
                            (((I12 - I11) >= s8BitThr) << 4) +
                            (((I22 - I11) >= s8BitThr) << 3) +
                            (((I21 - I11) >= s8BitThr) << 2) +
                            (((I20 - I11) >= s8BitThr) << 1) +
                            (((I10 - I11) >= s8BitThr) << 0);
            }
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
    }
    return result;
}