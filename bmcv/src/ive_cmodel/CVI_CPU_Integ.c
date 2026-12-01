#include "cvi_ive_cpu.h"

int CVI_CPU_Integ(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint32_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height, IVE_INTEG_OUT_CTRL_E enOutCtrl)
{
    int result;

    uint64_t UpValue0;
    uint64_t Intg_x20;
    uint32_t Intg_x0;
    uint32_t src0;

    uint64_t *pstDst_U64;
    uint32_t Intg_x1;
    uint32_t UpValue1;

    uint64_t *pstDst_Comb;
    uint64_t Intg_x2;
    uint64_t UpValue2;
    uint64_t Intg_xy0, Intg_xy20;

    int x, y;

    result = enOutCtrl;
    if ( enOutCtrl )
    {
        if ( enOutCtrl == 1 )                       // IVE_INTEG_OUT_CTRL_SUM
        {
            for ( y = 0; ; ++y )
            {
                result = u16Height;
                if ( y >= u16Height )
                    break;
                x = 0;
                Intg_x1 = 0;
                while ( x < u16Width )
                {
                    Intg_x1 += pstSrc[x];
                    if ( y <= 0 )
                        UpValue1 = 0;
                    else
                        UpValue1 = pstDst[x - Dst_u16Stride];
                    pstDst[x++] = UpValue1 + Intg_x1;
                }
                pstSrc += Src_u16Stride;
                pstDst += Dst_u16Stride;
            }
        }
        else if ( enOutCtrl == 2 )                  // IVE_INTEG_OUT_CTRL_SQSUM
        {
            pstDst_U64 = (uint64_t *) pstDst;
            for ( y = 0; ; ++y )
            {
                result = u16Height;
                if ( y >= u16Height )
                    break;
                x = 0;
                Intg_x2 = 0;
                while ( x < u16Width )
                {
                    Intg_x2 = Intg_x2 + pstSrc[x] * (unsigned int)pstSrc[x];
                    if ( y <= 0 )
                        UpValue2 = 0;
                    else
                        UpValue2 = pstDst_U64[x - Dst_u16Stride];
                    pstDst_U64[x++] = UpValue2 + Intg_x2;
                }
                pstSrc += Src_u16Stride;
                pstDst_U64 += Dst_u16Stride;
            }
        }
    }
    else                                          // IVE_INTEG_OUT_CTRL_COMBINE
    {
        pstDst_Comb = (uint64_t *)pstDst;
        for ( y = 0; ; ++y )
        {
            result = u16Height;
            if ( y >= u16Height )
                break;
            x = 0;
            Intg_x0 = 0;
            Intg_x20 = 0;
            while ( x < u16Width )
            {
                src0 = pstSrc[x];
                Intg_x0 += src0;
                Intg_x20 += (unsigned int)(src0 * src0);

                if ( y <= 0 )
                    UpValue0 = 0;
                else
                    UpValue0 = pstDst_Comb[x - Dst_u16Stride];
                Intg_xy0 = (UpValue0 & 0xFFFFFFF) + Intg_x0;
                Intg_xy0 = (Intg_xy0 > 0xFFFFFFF)?  0xFFFFFFF : (Intg_xy0);

                Intg_xy20 = (UpValue0 >> 28) + Intg_x20;
                Intg_xy20 = (Intg_xy0 > 0xFFFFFFFFF)?  0xFFFFFFFFF : (Intg_xy20);

                pstDst_Comb[x++] = (Intg_xy20 << 28) + Intg_xy0;
            }
            pstSrc += Src_u16Stride;
            pstDst_Comb += Dst_u16Stride;
        }
    }
    return result;
}
