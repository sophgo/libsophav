#include "cvi_ive_cpu.h"
#include <stdio.h>
//#include "ive_top_reg.h"
#include <string.h>

int CVI_CPU_EqualizeHist(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t u16Width, uint16_t u16Height,
    uint32_t *u64stMemVirAddr)
{
    int result;
    int x, y;

    memset((char *)u64stMemVirAddr, 0, 256 * sizeof(uint32_t));
    uint8_t *_pstSrc = pstSrc;
    for ( y = 0; ; ++y )
    {
        result = u16Height;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x )
            ++u64stMemVirAddr[pstSrc[x]];
        pstSrc += Src_u16Stride;
    }

    pstSrc = _pstSrc;

    {
        int i = 0;
        while (!u64stMemVirAddr[i]) ++i;

        uint32_t total = u16Width * u16Height;
        if (u64stMemVirAddr[i] == total)
        {
            // set all of value to i
            // FIXME: verify it
            for ( y = 0; ; ++y )
            {
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width ; x++ ) {
                    pstDst[x] = i;
                }
                pstDst += Src_u16Stride;
            }
            return result;
        }

        float scale = (256 - 1.f)/(total - u64stMemVirAddr[i]);
        int sum = 0;

        uint32_t* lut = u64stMemVirAddr;
        for (lut[i++] = 0; i < 256; ++i)
        {
            // reuse u64stMemVirAddr
            sum += u64stMemVirAddr[i];
            lut[i] = (uint8_t)((sum * scale + 0.5));
        }

        for ( y = 0; ; ++y )
        {
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width - 4; x+=4 ) {
                int v0 = pstSrc[x];
                int v1 = pstSrc[x+1];
                int x0 = lut[v0];
                int x1 = lut[v1];
                if (x == 0 && y == 0) {
                    printf("[yx=%d,%d]v0/v1, x0/x1 is %d,%d,%d,%d\n",
                            y, x, v0, v1, x0, x1);
                }
                pstDst[x] = (uint8_t)x0;
                pstDst[x+1] = (uint8_t)x1;

                v0 = pstSrc[x+2];
                v1 = pstSrc[x+3];
                x0 = lut[v0];
                x1 = lut[v1];
                pstDst[x+2] = (uint8_t)x0;
                pstDst[x+3] = (uint8_t)x1;
            }
            // corner
            for (; x < u16Width; ++x)
                pstDst[x] = (uint8_t)lut[pstSrc[x]];

            pstSrc += Src_u16Stride;
            pstDst += Src_u16Stride;
        }
    }
    return result;
}
