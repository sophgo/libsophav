#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

int CVI_CPU_NormGrad(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    int8_t *pstDstH, uint16_t DstH_u16Stride,
    int8_t *pstDstV, uint16_t DstV_u16Stride,
    int8_t *pstDstHV, uint16_t DstHV_u16Stride,
    int8_t *as8Mask, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t u8Norm, IVE_NORM_GRAD_OUT_CTRL_E enOutCtrl)
{
    int result;
    int x0, y0;
    uint8_t I00[5][5];
    int Iout;
    int Src_idx;
    uint16_t x, y, xx, yy;
    int8_t *pstDstHV0;
    int8_t *pstDstV0;
    int8_t *pstDstH0;
    uint8_t *pstSrc0;

    pstSrc0 = pstSrc;
    result = enOutCtrl;
    switch ( enOutCtrl )
    {
    case 0: // IVE_NORM_GRAD_OUT_CTRL_HOR_AND_VER
        pstDstH0 = pstDstH;
        pstDstV0 = pstDstV;
        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y > Src_u16Height - 1 )
                break;
            for ( x = 0; x <= Src_u16Width - 1; ++x )
            {
                for ( yy = 0; yy < 5; ++yy )
                {
                    for ( xx = 0; xx < 5; ++xx )
                    {
                        y0 = y + yy - 2;
                        y0 = MAX2(0, MIN2(Src_u16Height - 1, y0));
                        x0 = x + xx - 2;
                        x0 = MAX2(0, MIN2(Src_u16Width - 1, x0));

                        Src_idx = x0 + y0 * Src_u16Stride;
                        I00[yy][xx] = pstSrc0[Src_idx];
                    }
                }
                Iout = 0;
                Iout = as8Mask[3] * I00[0][3] + as8Mask[2] * I00[0][2] + as8Mask[1] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[4] * I00[0][4];
                Iout += as8Mask[8] * I00[1][3] + as8Mask[7] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[5] * I00[1][0] + as8Mask[9] * I00[1][4];
                Iout += as8Mask[13] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[11] * I00[2][1] + as8Mask[10] * I00[2][0] + as8Mask[14] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[17] * I00[3][2] + as8Mask[16] * I00[3][1] + as8Mask[15] * I00[3][0] + as8Mask[19] * I00[3][4];
                Iout += as8Mask[23] * I00[4][3] + as8Mask[22] * I00[4][2] + as8Mask[21] * I00[4][1] + as8Mask[20] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstH0[x] = Iout;

                Iout = 0;
                Iout = as8Mask[15] * I00[0][3] + as8Mask[10] * I00[0][2] + as8Mask[5] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[20] * I00[0][4];
                Iout += as8Mask[16] * I00[1][3] + as8Mask[11] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[1] * I00[1][0] + as8Mask[21] * I00[1][4];
                Iout += as8Mask[17] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[7] * I00[2][1] + as8Mask[2] * I00[2][0] + as8Mask[22] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[13] * I00[3][2] + as8Mask[8] * I00[3][1] + as8Mask[3] * I00[3][0] + as8Mask[23] * I00[3][4];
                Iout += as8Mask[19] * I00[4][3] + as8Mask[14] * I00[4][2] + as8Mask[9] * I00[4][1] + as8Mask[4] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstV0[x] = Iout;
            }
            pstDstH0 += DstH_u16Stride;
            pstDstV0 += DstV_u16Stride;
        }
        break;
    case 1: // IVE_NORM_GRAD_OUT_CTRL_HOR
        pstDstH0 = pstDstH;
        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y > Src_u16Height - 1 )
                break;
            for ( x = 0; x <= Src_u16Width - 1; ++x )
            {
                for ( yy = 0; yy < 5u; ++yy )
                {
                    for ( xx = 0; xx < 5u; ++xx )
                    {
                        y0 = y + yy - 2;
                        y0 = MAX2(0, MIN2(Src_u16Height - 1, y0));
                        x0 = x + xx - 2;
                        x0 = MAX2(0, MIN2(Src_u16Width - 1, x0));

                        Src_idx = x0 + y0 * Src_u16Stride;
                        I00[yy][xx] = pstSrc0[Src_idx];
                    }
                }
                Iout = 0;
                Iout = as8Mask[3] * I00[0][3] + as8Mask[2] * I00[0][2] + as8Mask[1] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[4] * I00[0][4];
                Iout += as8Mask[8] * I00[1][3] + as8Mask[7] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[5] * I00[1][0] + as8Mask[9] * I00[1][4];
                Iout += as8Mask[13] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[11] * I00[2][1] + as8Mask[10] * I00[2][0] + as8Mask[14] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[17] * I00[3][2] + as8Mask[16] * I00[3][1] + as8Mask[15] * I00[3][0] + as8Mask[19] * I00[3][4];
                Iout += as8Mask[23] * I00[4][3] + as8Mask[22] * I00[4][2] + as8Mask[21] * I00[4][1] + as8Mask[20] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstH0[x] = Iout;
            }
            pstDstH0 += DstH_u16Stride;
        }
        break;
    case 2: // IVE_NORM_GRAD_OUT_CTRL_VER
        pstDstV0 = pstDstV;
        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y > Src_u16Height - 1 )
                break;
            for ( x = 0; x <= Src_u16Width - 1; ++x )
            {
                for ( yy = 0; yy < 5; ++yy )
                {
                    for ( xx = 0; xx < 5; ++xx )
                    {
                        y0 = y + yy - 2;
                        y0 = MAX2(0, MIN2(Src_u16Height - 1, y0));
                        x0 = x + xx - 2;
                        x0 = MAX2(0, MIN2(Src_u16Width - 1, x0));

                        Src_idx = x0 + y0 * Src_u16Stride;
                        I00[yy][xx] = pstSrc0[Src_idx];
                    }
                }
                Iout = 0;
                Iout = as8Mask[15] * I00[0][3] + as8Mask[10] * I00[0][2] + as8Mask[5] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[20] * I00[0][4];
                Iout += as8Mask[16] * I00[1][3] + as8Mask[11] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[1] * I00[1][0] + as8Mask[21] * I00[1][4];
                Iout += as8Mask[17] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[7] * I00[2][1] + as8Mask[2] * I00[2][0] + as8Mask[22] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[13] * I00[3][2] + as8Mask[8] * I00[3][1] + as8Mask[3] * I00[3][0] + as8Mask[23] * I00[3][4];
                Iout += as8Mask[19] * I00[4][3] + as8Mask[14] * I00[4][2] + as8Mask[9] * I00[4][1] + as8Mask[4] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstV0[x] = Iout;
            }
            pstDstV0 += DstV_u16Stride;
        }
        break;
    case 3: // IVE_NORM_GRAD_OUT_CTRL_COMBINE
        pstDstHV0 = pstDstHV;
        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y > Src_u16Height - 1 )
                break;
            for ( x = 0; x <= Src_u16Width - 1; ++x )
            {
                for ( yy = 0; yy < 5u; ++yy )
                {
                    for ( xx = 0; xx < 5u; ++xx )
                    {
                        y0 = y + yy - 2;
                        y0 = MAX2(0, MIN2(Src_u16Height - 1, y0));
                        x0 = x + xx - 2;
                        x0 = MAX2(0, MIN2(Src_u16Width - 1, x0));

                        Src_idx = x0 + y0 * Src_u16Stride;
                        I00[yy][xx] = pstSrc0[Src_idx];
                    }
                }
                Iout = 0;
                Iout = as8Mask[3] * I00[0][3] + as8Mask[2] * I00[0][2] + as8Mask[1] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[4] * I00[0][4];
                Iout += as8Mask[8] * I00[1][3] + as8Mask[7] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[5] * I00[1][0] + as8Mask[9] * I00[1][4];
                Iout += as8Mask[13] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[11] * I00[2][1] + as8Mask[10] * I00[2][0] + as8Mask[14] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[17] * I00[3][2] + as8Mask[16] * I00[3][1] + as8Mask[15] * I00[3][0] + as8Mask[19] * I00[3][4];
                Iout += as8Mask[23] * I00[4][3] + as8Mask[22] * I00[4][2] + as8Mask[21] * I00[4][1] + as8Mask[20] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstHV0[2 * x] = Iout;

                Iout = 0;
                Iout = as8Mask[15] * I00[0][3] + as8Mask[10] * I00[0][2] + as8Mask[5] * I00[0][1] + as8Mask[0] * I00[0][0] + as8Mask[20] * I00[0][4];
                Iout += as8Mask[16] * I00[1][3] + as8Mask[11] * I00[1][2] + as8Mask[6] * I00[1][1] + as8Mask[1] * I00[1][0] + as8Mask[21] * I00[1][4];
                Iout += as8Mask[17] * I00[2][3] + as8Mask[12] * I00[2][2] + as8Mask[7] * I00[2][1] + as8Mask[2] * I00[2][0] + as8Mask[22] * I00[2][4];
                Iout += as8Mask[18] * I00[3][3] + as8Mask[13] * I00[3][2] + as8Mask[8] * I00[3][1] + as8Mask[3] * I00[3][0] + as8Mask[23] * I00[3][4];
                Iout += as8Mask[19] * I00[4][3] + as8Mask[14] * I00[4][2] + as8Mask[9] * I00[4][1] + as8Mask[4] * I00[4][0] + as8Mask[24] * I00[4][4];

                Iout = (Iout < 0)?    (((Iout - (1 << (u8Norm - 1))) >> u8Norm) + 1) : ((Iout + (1 << (u8Norm - 1))) >> u8Norm);
                Iout = MAX2( -128, MIN2(127, Iout));

                pstDstHV0[2 * x + 1] = Iout;
            }
            pstDstHV0 += 2 * DstHV_u16Stride;
        }
        break;
    default:
        return result;
    }
    return result;
}