#include "cvi_ive_cpu.h"
#include "cvi_comm_ive.h"
#include <stdio.h>
#include <string.h>

#ifndef MIN
#define MIN(x,y)              ( ((x) < (y)) ? (x) : (y) )
#endif

#if 0
int CVI_CPU_AlphaBetaBlending(
    CVI_U8 *pstSrc1, CVI_U8 *pstAlpha, CVI_U16 Src1_u16Stride,
    CVI_U8 *pstSrc2, CVI_U8 *pstBeta, CVI_U16 Src2_u16Stride,
    CVI_U8 *pstDst, CVI_U16 Dst_u16Stride,
    CVI_U16 u16Width, CVI_U16 u16Height)
{
    int result;
    CVI_U16 y;
    CVI_U16 x;
    int reg_x = 8;

    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= u16Height )
            break;
        for ( x = 0; x < u16Width; ++x ){
            //pstDst[x] = (u0q16Y * pstSrc2[x] + u0q16X * pstSrc1[x]) >> 16;
            pstDst[x] = MIN((pstAlpha[x] * pstSrc1[x] + pstBeta[x] * pstSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
            //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);
        }
        pstSrc1 += Src1_u16Stride;
        pstSrc2 += Src2_u16Stride;
        pstDst += Dst_u16Stride;
    }
    return result;
}
#else
// mode 3: use one weight image with three channels
int CVI_CPU_AlphaBetaBlending_v3(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstOut, CVI_U16 *bxl, CVI_U16 *bxr)
{

    CVI_U8 *pSrc1, *pAlpha;
    CVI_U8 *pSrc2, *pBeta;
    CVI_U8 *pDst;
    CVI_U16 Dst_u16Stride, Src1_u16Stride, Src2_u16Stride, u16Width, u16Height;
    CVI_U16 xl, xr;
    CVI_U16 alpha_u16Stride;
    int c, result, sx;
    CVI_U16 y;
    CVI_U16 x;
    int reg_x = 8+8;

    for(c=0; c<3; c++){

        u16Width = (c<1)?(CVI_U16)pstOut->u32Width:(CVI_U16)pstOut->u32Width/2;
        u16Height = (c<1)?(CVI_U16)pstOut->u32Height:(CVI_U16)pstOut->u32Height/2;

        xl = bxl[c];
        xr = bxr[c];
        sx = 0;//bxl[c] - startx[c];

        pSrc1 = (CVI_U8 *)pstSrc1->au64VirAddr[c];
        pAlpha = (CVI_U8 *)pstAlpha->au64VirAddr[c];
        Src1_u16Stride = (CVI_U16)pstSrc1->au32Stride[c];
        pSrc2 = (CVI_U8 *)pstSrc2->au64VirAddr[c];
        pBeta = (CVI_U8 *)pstBeta->au64VirAddr[c];
        Src2_u16Stride = (CVI_U16)pstSrc2->au32Stride[c];
        pDst = (CVI_U8 *)pstOut->au64VirAddr[c];
        Dst_u16Stride = (CVI_U16)pstOut->au32Stride[c];
        alpha_u16Stride = (CVI_U16)pstAlpha->au32Stride[c];
        //printf("Src1_u16Stride, Src2_u16Stride, Dst_u16Stride, alpha_u16Stride\n");
        //printf("%d %d %d %d\n", Src1_u16Stride, Src2_u16Stride, Dst_u16Stride, alpha_u16Stride);
        //printf("%d %d %d\n", sx, xl, xr);

        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y >= u16Height )
                break;
#if 1
            int count=0;
            for ( x = 0; x < xl; ++x ){
                pDst[x] = pSrc1[x];
            }
            // blending area
            for ( x = xl; x < xr; ++x ){
//                pDst[x] = MIN((pAlpha[sx+count] * pSrc1[x] + pBeta[sx+count] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
                uint64_t tmp = pAlpha[sx+count] * (pSrc1[x]<<8) + pBeta[sx+count] * (pSrc2[x]<<8);
                pDst[x] = MIN(tmp >> reg_x, 255); //note: max_value=255*255*2*256=2*2^32

                //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);
                count++;
            }
            for ( x = xr; x < u16Width; ++x ){
                pDst[x] = pSrc2[x];
            }
#else
           for ( x = 0; x < u16Width; ++x ){
                //pstDst[x] = (u0q16Y * pstSrc2[x] + u0q16X * pstSrc1[x]) >> 16;
                pDst[x] = MIN((pAlpha[x] * pSrc1[x] + pBeta[x] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
                //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);
                //sx++;
            }
#endif
            pSrc1 += Src1_u16Stride;
            pSrc2 += Src2_u16Stride;
            pDst += Dst_u16Stride;

            pAlpha += alpha_u16Stride;
            pBeta += alpha_u16Stride;

        }
    }

    return result;
}
int CVI_CPU_AlphaBetaBlending_yuv444p(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstOut, CVI_U16 *bxl, CVI_U16 *bxr)
{

    CVI_U8 *pSrc1, *pAlpha;
    CVI_U8 *pSrc2, *pBeta;
    CVI_U8 *pDst;
    CVI_U16 Dst_u16Stride, Src1_u16Stride, Src2_u16Stride, u16Width, u16Height;
    CVI_U16 xl, xr;
    CVI_U16 alpha_u16Stride;
    int c, result, sx, count;
    CVI_U16 y;
    CVI_U16 x;
    int reg_x = 8; // register value

    c = 0;
    u16Width = (c<1)?(CVI_U16)pstOut->u32Width:(CVI_U16)pstOut->u32Width/2;
    u16Height = (c<1)?(CVI_U16)pstOut->u32Height:(CVI_U16)pstOut->u32Height/2;
    xl = bxl[c];
    xr = bxr[c];
    sx = 0;

    Src1_u16Stride = (CVI_U16)pstSrc1->au32Stride[c];
    Src2_u16Stride = (CVI_U16)pstSrc2->au32Stride[c];
    alpha_u16Stride = (CVI_U16)pstAlpha->au32Stride[c];
    Dst_u16Stride = (CVI_U16)pstOut->au32Stride[c];

    if( (CVI_U32)(xr-xl)>pstAlpha->u32Width || (pstAlpha->u32Width!=pstBeta->u32Width) ){
        return CVI_FAILURE;
    }

    for(c=0; c<3; c++){

        pSrc1 = (CVI_U8 *)pstSrc1->au64VirAddr[c];
        pAlpha = (CVI_U8 *)pstAlpha->au64VirAddr[c];
        pSrc2 = (CVI_U8 *)pstSrc2->au64VirAddr[c];
        pBeta = (CVI_U8 *)pstBeta->au64VirAddr[c];
        pDst = (CVI_U8 *)pstOut->au64VirAddr[c];

        //printf("Src1_u16Stride, Src2_u16Stride, Dst_u16Stride, alpha_u16Stride\n");
        //printf("%d %d %d %d\n", Src1_u16Stride, Src2_u16Stride, Dst_u16Stride, alpha_u16Stride);
        //printf("%d %d %d\n", sx, xl, xr);

        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y >= u16Height )
                break;

            count=0;
            for ( x = 0; x < xl; ++x ){
                pDst[x] = pSrc1[x];
            }
            // blending area
            for ( x = xl; x < xr; ++x ){
                pDst[x] = MIN((pAlpha[sx+count] * pSrc1[x] + pBeta[sx+count] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
//                uint64_t tmp = pAlpha[sx+count] * (pSrc1[x]<<8) + pBeta[sx+count] * (pSrc2[x]<<8);
//                pDst[x] = MIN(tmp >> reg_x, 255); //note: max_value=255*255*2*256=2*2^32

                count++;
            }
            for ( x = xr; x < u16Width; ++x ){
                pDst[x] = pSrc2[x];
            }

            pSrc1 += Src1_u16Stride;
            pSrc2 += Src2_u16Stride;
            pDst += Dst_u16Stride;

            pAlpha += alpha_u16Stride;
            pBeta += alpha_u16Stride;

        }
    }

    return result;
}
int CVI_CPU_AlphaBetaBlending_v2(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstOut)
{

    CVI_U8 *pSrc1, *pAlpha;
    CVI_U8 *pSrc2, *pBeta;
    CVI_U8 *pDst, *ptr;
    CVI_U16 Dst_u16Stride, Src1_u16Stride, Src2_u16Stride, u16Width, u16Height;

    int c, result;
    CVI_U16 y;
    CVI_U16 x;
    int reg_x = 8;

    for(c=0; c<3; c++){

        u16Width = (c<1)?(CVI_U16)pstOut->u32Width:(CVI_U16)pstOut->u32Width/2;
        u16Height = (c<1)?(CVI_U16)pstOut->u32Height:(CVI_U16)pstOut->u32Height/2;

        pSrc1 = (CVI_U8 *)pstSrc1->au64VirAddr[c];
        Src1_u16Stride = (CVI_U16)pstSrc1->au32Stride[c],
        pSrc2 = (CVI_U8 *)pstSrc2->au64VirAddr[c];
        Src2_u16Stride = (CVI_U16)pstSrc2->au32Stride[c],
        pDst = (CVI_U8 *)pstOut->au64VirAddr[c];
        Dst_u16Stride = (CVI_U16)pstOut->au32Stride[c];
        pAlpha = (CVI_U8 *)pstAlpha->au64VirAddr[1];
        pBeta = (CVI_U8 *)pstBeta->au64VirAddr[1];

        if(c==2){
            ptr = (CVI_U8 *)pstAlpha->au64VirAddr[1];
            pAlpha = (CVI_U8 *)pstAlpha->au64VirAddr[2];
            memcpy(pAlpha, ptr, u16Width*u16Height);

            ptr = (CVI_U8 *)pstBeta->au64VirAddr[1];
            pBeta = (CVI_U8 *)pstBeta->au64VirAddr[2];
            memcpy(pBeta, ptr, u16Width*u16Height);
        }

        for ( y = 0; ; ++y )
        {
            result = y;
            if ( y >= u16Height )
                break;
            for ( x = 0; x < u16Width; ++x ){
                //pstDst[x] = (u0q16Y * pstSrc2[x] + u0q16X * pstSrc1[x]) >> 16;
                pDst[x] = MIN((pAlpha[x] * pSrc1[x] + pBeta[x] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
                //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);
            }
            pSrc1 += Src1_u16Stride;
            pSrc2 += Src2_u16Stride;
            pDst += Dst_u16Stride;

        }
    }
    return result;
}
// mode 1: use only y channel weight image
// Important! Inputs only support yuv420 planar image
int CVI_CPU_AlphaBetaBlending(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstOut, CVI_U16 mask_px, CVI_U16 bxl, CVI_U16 bxr)
{
    CVI_U8 *pSrc1, *pAlpha;
    CVI_U8 *pSrc2, *pBeta;
    CVI_U8 *pDst;
    CVI_U16 Dst_u16Stride, Src1_u16Stride, Src2_u16Stride, u16Width, u16Height;
    CVI_U16 xl, xr;
    CVI_U16 alpha_u16Stride;
    int c, result;
    CVI_U16 y;
    CVI_U16 x;
    int reg_x = 8;

    for(c=0; c<3; c++){

        u16Width = (c<1)?(CVI_U16)pstOut->u32Width:(CVI_U16)pstOut->u32Width/2;
        u16Height = (c<1)?(CVI_U16)pstOut->u32Height:(CVI_U16)pstOut->u32Height/2;
        xl = mask_px + bxl;
        xr = mask_px + bxr;
        printf("%d %d\n", xl, xr);
        pSrc1 = (CVI_U8 *)pstSrc1->au64VirAddr[c];
        Src1_u16Stride = (CVI_U16)pstSrc1->au32Stride[c],
        pSrc2 = (CVI_U8 *)pstSrc2->au64VirAddr[c];
        Src2_u16Stride = (CVI_U16)pstSrc2->au32Stride[c],
        pDst = (CVI_U8 *)pstOut->au64VirAddr[c];
        Dst_u16Stride = (CVI_U16)pstOut->au32Stride[c];
        // only use first planar
        pAlpha = (CVI_U8 *)pstAlpha->au64VirAddr[0];
        pBeta = (CVI_U8 *)pstBeta->au64VirAddr[0];
        alpha_u16Stride = (CVI_U16)pstAlpha->au32Stride[0];

        if(c<1){
            for ( y = 0; ; ++y )
            {
                result = y;
                if ( y >= u16Height )
                    break;
                for ( x = 0; x < u16Width; ++x ){
                    //pstDst[x] = (u0q16Y * pstSrc2[x] + u0q16X * pstSrc1[x]) >> 16;
                    pDst[x] = MIN((pAlpha[x] * pSrc1[x] + pBeta[x] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
                    //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);
                }
                pSrc1 += Src1_u16Stride;
                pSrc2 += Src2_u16Stride;
                pDst += Dst_u16Stride;
                pAlpha += alpha_u16Stride;
                pBeta += alpha_u16Stride;
            }
        }else{
           for ( y = 0; ; ++y )
            {
                result = y;
                if ( y >= u16Height )
                    break;

                for ( x = 0; x < u16Width; ++x ){
                    //pstDst[x] = (u0q16Y * pstSrc2[x] + u0q16X * pstSrc1[x]) >> 16;
                    pDst[x] = MIN((pAlpha[2*x] * pSrc1[x] + pBeta[2*x] * pSrc2[x]) >> reg_x, 255); //note: max_value=255*255*2=130,050
                    //printf("(y=%d,x=%d), src1=%x, src2=%x, dst=%x\n",y,x, pstSrc1[x], pstSrc2[x], pstDst[x]);

                }
                pSrc1 += Src1_u16Stride;
                pSrc2 += Src2_u16Stride;
                pDst += Dst_u16Stride;

                pAlpha += alpha_u16Stride*2;
                pBeta += alpha_u16Stride*2;

            }

        }
    }
    return result;
}
#endif