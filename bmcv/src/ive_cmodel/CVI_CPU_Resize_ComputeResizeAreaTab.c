#include "cvi_ive_cpu.h"

#define MIN2(a,b)   (( (a) < (b) )? (a) : (b) )

// resize.cpp
// Line: 3178
// static int computeResizeAreaTab
uint16_t CVI_CPU_Resize_ComputeResizeAreaTab(
    uint16_t ssize, uint16_t dsize, uint16_t scale, uint16_t *tab)
{
    uint16_t si;
    uint32_t cellWidth;
    uint32_t sx1_sub_fsx1;
    uint32_t fsx2_sub_sx2;
    uint32_t fsx2;
    uint32_t fsx1;
    uint16_t sx2;
    uint16_t sx1;
    uint16_t sx;
    uint16_t dx;
    uint16_t k;

    // Original code:
    // scale is double type. this code is 5q11
    k = 0;
    for ( dx = 0; dx < (int)dsize; ++dx )
    {
        fsx1 = scale * dx;
        fsx2 = fsx1 + scale;
        cellWidth = (ssize << 11) - fsx1;   // cellWidth is 5q11
        cellWidth = MIN2(cellWidth, scale);

        sx2 = MIN2((int)(fsx2 >> 11), ssize - 1);
        sx1 = MIN2( sx2, ((fsx1 & 0x7FF) != 0) + (fsx1 >> 11) );   // min(sx2, ceil(fsx1))

        sx1_sub_fsx1 = (sx1 << 11) - fsx1;
        if ( sx1_sub_fsx1 > 2 )
    {
        tab[3 * k + 1] = dx;        // tab[k].di
            if ( sx1 <= 1 )
                si = 0;
            else
                si = sx1 - 1;
            tab[3 * k] = si;        // tab[k].si
            tab[3 * k++ + 2] = (sx1_sub_fsx1 << 11) / cellWidth;    // tab[k].alpha
        }
        for ( sx = sx1; sx < sx2; ++sx )
    {
        tab[3 * k + 1] = dx;        // tab[k].di
            tab[3 * k] = sx;        // tab[k].si
            tab[3 * k++ + 2] = 0x400000 / cellWidth;                  // tab[k].alpha
        }
        fsx2_sub_sx2 = fsx2 - (sx2 << 11);
        if ( fsx2_sub_sx2 > 2 )
    {
        tab[3 * k + 1] = dx;        // tab[k].di
            tab[3 * k] = sx2;       // tab[k].si = sx2
            // // code is sx because previous operation result that sx will be sx2
            fsx2_sub_sx2 = MIN2(cellWidth, fsx2_sub_sx2);
            tab[3 * k++ + 2] = (fsx2_sub_sx2 << 11) / cellWidth;
        }
    }
    return k;
}
