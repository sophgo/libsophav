#include <stdio.h>
#include <stdlib.h>
#include "cvi_ive_cpu.h"

int CVI_CPU_FilterAndCSC(
    uint8_t *pstSrc[], uint16_t Src_u16Stride[],
    uint8_t *pstDst[], uint16_t Dst_u16Stride[],
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint8_t u8Norm,
    uint8_t enSrcType, uint8_t enMode, uint8_t enDstType)

{
    uint8_t *buf0 = NULL, *buf1 = NULL;
    uint16_t w0, h0, stride[3];

    if(enSrcType)   // 1: YUV420SP, 2: YUV422SP
    {
        buf0 = (uint8_t *)malloc(2 * u16Width * u16Height * sizeof(uint8_t));
        buf1 = (uint8_t *)malloc(2 * u16Width * u16Height * sizeof(uint8_t));
        if(buf0 != NULL && buf1 !=NULL)
        {
            CVI_CPU_Filter(pstSrc[0], Src_u16Stride[0], buf0, u16Width, u16Width, u16Height, as8Mask, u8Norm);
            w0 = u16Width >> 1;
            h0 = u16Height >> (2 - enSrcType);
            CVI_CPU_UnpackUV(pstSrc[1], Src_u16Stride[1], buf1, w0, h0);
            CVI_CPU_Filter(&buf1[0], w0, &buf1[u16Width * u16Height], w0, w0, h0, as8Mask, u8Norm);
            CVI_CPU_Filter(&buf1[h0 * w0], w0, &buf1[u16Width * u16Height + h0 * w0], w0, w0, h0, as8Mask, u8Norm);
            CVI_CPU_RepackUV(&buf1[u16Width * u16Height], &buf0[u16Width * u16Height], u16Width, w0, h0);
            stride[0] = stride[1] = stride[2] = u16Width;
            CVI_CPU_CSC(&buf0, stride, pstDst, Dst_u16Stride, u16Width, u16Height, enSrcType, enMode, enDstType);
        }
        else
        {
            return -1;
        }
    }
    if(buf0 != NULL)  free(buf0);
    if(buf1 != NULL)  free(buf1);

    return 0;
}