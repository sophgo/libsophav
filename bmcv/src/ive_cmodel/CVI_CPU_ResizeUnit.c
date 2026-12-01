#include <stdlib.h>
#include <string.h>
#include "cvi_ive_cpu.h"

#define MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define MIN2(a, b)  (( (a) < (b) )? (a) : (b) )

/*
https://github.com/opencv/opencv/blob/master/modules/imgproc/src/resize.cpp
*/
void CVI_CPU_ResizeUnit(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t scale_x, uint16_t scale_y, uint8_t enMode)
{
    uint16_t j_end;
    char *membuf;
    uint16_t *xtab, *ytab;
    uint32_t *buffer_data;
    uint16_t *alpha, *beta;
    uint16_t *ofs, *xofs, *yofs;
    uint16_t cbuf[2];
    uint16_t dx, dy;
    uint16_t xmax;
    uint16_t area;
    uint16_t scale_x_int, scale_y_int;
    uint32_t xtab_size, ytab_size;
    uint64_t inv_scale_x = 0, inv_scale_y = 0;
    uint32_t tab_buffer_size;
    uint64_t fx, fy;
    int sx, sx0, sy, sy0;
    int k, ksize = 0, ksize2;

    if ( Src_u16Width == Dst_u16Width && Src_u16Height == Dst_u16Height )
    {
        for ( dy = 0; dy < (int)Src_u16Height; ++dy )
        {
            memcpy(pstDst, pstSrc, Dst_u16Width);
            pstSrc += Src_u16Stride;
            pstDst += Dst_u16Stride;
        }
    }
    else
    {
        scale_x_int = scale_x >> 11;
        scale_y_int = scale_y >> 11;
        if ( enMode == 1 && scale_x_int && scale_y_int )    // IVE_RESIZE_MODE_AREA
        {
            if ( ((scale_x_int << 11) == scale_x) && ((scale_y_int << 11) == scale_y) )
            {
                area = scale_y_int * scale_x_int;
                tab_buffer_size = sizeof(uint16_t) * (Dst_u16Width + (scale_y_int * scale_x_int));
                // Table sections:
                // 1st section: short[scale_y_int * scale_x_int]
                // 2nd section: short[Dst_u16Width]
                membuf = (char *) malloc(tab_buffer_size);
                ofs = (uint16_t *) &membuf[0];
                if ( ofs )
                {
                    xofs = &ofs[area];                        // Line: 3867
                    sy = 0;
                    k = 0;
                    while ( sy < scale_y_int )
                    {
                        for ( sx = 0; sx < scale_x_int; ++sx )
                            ofs[k++] = sx + Src_u16Stride * sy;
                        ++sy;
                    }
                    for ( dx = 0; dx < Dst_u16Width; ++dx )   // Line: 3875
                    {
                        sx = dx * scale_x_int;
                        xofs[dx] = dx * scale_x_int;
                    }
                    CVI_CPU_Resize_AreaFast(
                        pstSrc,
                        Src_u16Stride,
                        Src_u16Width,
                        Src_u16Height,
                        pstDst,
                        Dst_u16Stride,
                        Dst_u16Width,
                        Dst_u16Height,
                        ofs,
                        xofs,
                        scale_x_int,
                        scale_y_int,
                        area);
                    free(membuf);
                }
            }
            else
            {
                tab_buffer_size = sizeof(uint16_t) * (6 * (Src_u16Height + Src_u16Width) + 4 * Dst_u16Width);
                // Table sections:
                // 1st section: short[SrcWidth * 6]     => xtab
                // 2nd section: short[SrcHeight * 6]    => ytab
                // 3rd section: short[DstWidth * 4]     => buffer_data
                membuf = (char *) malloc(tab_buffer_size);
                xtab = (uint16_t *) &membuf[0];
                if ( xtab )
                {
                    ytab = (uint16_t *) &xtab[6 * Src_u16Width];
                    xtab_size = CVI_CPU_Resize_ComputeResizeAreaTab(Src_u16Width, Dst_u16Width, scale_x, xtab);
                    ytab_size = CVI_CPU_Resize_ComputeResizeAreaTab(Src_u16Height, Dst_u16Height, scale_y, ytab);
                    j_end = ytab_size;
                    CVI_CPU_Resize_Area(
                        pstSrc,
                        Src_u16Stride,
                        Src_u16Width,
                        Src_u16Height,
                        pstDst,
                        Dst_u16Stride,
                        Dst_u16Width,
                        Dst_u16Height,
                        xtab,
                        xtab_size,
                        ytab,
                        ytab_size,
                        0,  // j_start
                        j_end,
                        (uint16_t *) &ytab[6 * Src_u16Height]);  // buffer_data
                    // offset 6*Src_u16Height from ytab
                    free(membuf);
                }
            }
        }
        else
        {
            if ( enMode )
            {
                if ( enMode == 1 )  // IVE_RESIZE_MODE_AREA
                {
                    ksize = 2;
                }
            }
            else                    // IVE_RESIZE_MODE_LINEAR
            {
                ksize = 2;
            }
            CVI_ASSERT(ksize);
            ksize2 = ksize >> 1;                      // Line: 3927
            //tab_buffer_size = (2 * ksize + 2) * (Dst_u16Height + Dst_u16Width) + 4 * ksize * Dst_u16Width;
            tab_buffer_size = sizeof(uint16_t) * ((ksize + 1) * (Dst_u16Height + Dst_u16Width) + 2 * ksize * Dst_u16Width);
            // Table sections:
            // 1st section: short[ksize * Dst_u16Width]   => buffer_data
            // 2nd section: short[Dst_u16Width]           => xofs[]
            // 3rd section: short[Dst_u16Height]          => yofs[]
            // 4th section: short[ksize * Dst_u16Width]   => alpha[]
            // 5th section: short[ksize * Dst_u16Height]  => beta[]
            membuf = (char *) malloc(tab_buffer_size);
            buffer_data = (uint32_t *) &membuf[0];
            if ( buffer_data )
            {
                xofs  = (uint16_t *) &buffer_data[ksize * Dst_u16Width];
                yofs  = (uint16_t *) &xofs[Dst_u16Width];           // Line: 3933
                alpha = (uint16_t *) &yofs[Dst_u16Height];           // Line: 3934
                beta  = (uint16_t *) &alpha[ksize * Dst_u16Width];    // Line: 3936
                xmax  = Dst_u16Width;
                if ( enMode == 1 )    // IVE_RESIZE_MODE_AREA
                {
                    inv_scale_x = 0x200000000 / scale_x;  // 2^33 / 5q11  => q22
                    inv_scale_y = 0x200000000 / scale_y;  // 2^33 / 5q11  => q22
                }

                for ( dx = 0; dx < Dst_u16Width; ++dx )
                {
                    if ( enMode == 1 )    // IVE_RESIZE_MODE_AREA
                    {
                        sx = (scale_x * dx) >> 11;  // source x0
                        fx = ((dx + 1) << 11) - (((sx + 1) * inv_scale_x) >> 11);   // (dx+1) - (sx+1)/scale_x
                        fx = (fx > 0)?  (fx & 0x7FF) : 0;
                    }
                    else                // IVE_RESIZE_MODE_LINEAR
                    {
                        // Line: 3944 ~ 3946
                        sx0 = (scale_x * (2 * dx + 1) - 2048) >> 1;  // scale_x * (dx + 0.5) - 0.5
                        sx  = sx0 >> 11;
                        fx  = sx0 & 0x7FF;
                    }
                    if ( sx < ksize2 - 1 && sx < 0 )
                    {
                        // Line: 3959
                        fx = 0;
                        sx = 0;
                    }
                    if ( ksize2 + sx >= Src_u16Width )
                    {
                        xmax = MIN2(xmax, dx);
                        if ( sx >= Src_u16Width - 1 )
                        {
                            fx = 0;
                            sx = Src_u16Width - 1;          // Line: 3966
                        }
                    }
                    xofs[dx] = sx;
                    cbuf[0] = 2048 - fx;
                    cbuf[1] = fx;
                    for ( k = 0; k < ksize; ++k )
                        alpha[k + ksize * dx] = cbuf[k];
                }
                for ( dy = 0; dy < Dst_u16Height; ++dy )
                {
                    if ( enMode == 1 )    // IVE_RESIZE_MODE_AREA
                    {
                        sy = (scale_y * dy) >> 11;
                        fy = ((dy + 1) << 11) - (((sy + 1) * inv_scale_y) >> 11);
                        fy = (fy > 0)?  (fy & 0x7FF) : 0;
                    }
                    else
                    {
                        sy0 = (scale_y * (2 * dy + 1) - 2048) >> 1;
                        sy  = sy0 >> 11;
                        fy  = sy0 & 0x7FF;
                    }

                   //add by cloud 2021/6/18
                   if(sy < ksize2 -1 && sy <0)
                   {
                        fy = 0;
                        sy = 0;
                   }
                   if (ksize2 + sy >= Src_u16Height )
                   {
                       if (sy >= Src_u16Height -1)
                       {
                           fy = 0;
                           sy =Src_u16Height -1;
                       }
                   }
                   //end add by cloud
                    yofs[dy] = sy;
                    cbuf[0] = 2048 - fy;
                    cbuf[1] = fy;
                    for ( k = 0; k < ksize; ++k )
                        beta[k + ksize * dy] = cbuf[k];
                }
                CVI_CPU_Resize_Bilinear(
                    pstSrc,
                    Src_u16Stride,
                    Src_u16Width,
                    Src_u16Height,
                    pstDst,
                    Dst_u16Stride,
                    Dst_u16Width,
                    Dst_u16Height,
                    xmax,
                    alpha,
                    beta,
                    xofs,
                    yofs,
                    ksize,
                    buffer_data);
                free(membuf);
            }
        }
    }
}
