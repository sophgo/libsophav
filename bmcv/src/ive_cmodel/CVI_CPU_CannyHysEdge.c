#include <stdio.h>
#include <string.h>
#include "cvi_ive_cpu.h"

unsigned int *CVI_CPU_CannyStackPush(unsigned short **pstStack, unsigned int *u32StackSize, unsigned short x, unsigned short y)
{
    unsigned int *result;

    *(*pstStack)++ = x;
    *(*pstStack)++ = y;
    result = u32StackSize;
    ++*u32StackSize;
    return result;
}

int CVI_CPU_CannyHysEdge(
    uint8_t *pstSrcAng, uint16_t SrcAng_u16Stride,
    uint16_t *pstSrcMag, uint16_t SrcMag_u16Stride,
    uint8_t *pstEdge, uint16_t EdgeStride,
    uint16_t *pstStack, uint32_t *u32StackSize,
    uint16_t u16LowThr, uint16_t u16HighThr,
    uint16_t Src_u16Width, uint16_t Src_u16Height)
{
    int result;
    //unsigned char Up_Edge_Value;
    unsigned char Find_Edge;
    unsigned short Neighbor[8];
    unsigned short CenterMag;
    //unsigned char Left_Is_Strong_Edge;
    unsigned short x, y;
        //unsigned short  debugger ;
    memset(Neighbor, 0, sizeof(Neighbor));
    *u32StackSize = 0;

    for ( y = 0; ; ++y )
    {
        result = y;
        if ( y >= Src_u16Height )
            break;

        //Left_Is_Strong_Edge = 0;
        for ( x = 0; x < Src_u16Width; ++x )
        {
            CenterMag = pstSrcMag[x];    // center pixel (cp)
                        //debugger = pstSrcAng[x];
            // neighbor:
            // [0][1][2]
            // [3][cp][4]
            // [5][6][7]
            if ( CenterMag <= u16LowThr )    // non-edge point
            {
                pstEdge[x] = 1;
                //Left_Is_Strong_Edge = 0;
            }
            else
            {
                Neighbor[0] = ((x == 0)                 || (y == 0)              )?    0: pstSrcMag[x - SrcAng_u16Stride - 1];
                Neighbor[1] = (                            (y == 0)              )?    0: pstSrcMag[x - SrcAng_u16Stride];
                Neighbor[2] = ((x == Src_u16Width-1) || (y == 0)              )?    0: pstSrcMag[x - SrcAng_u16Stride + 1];
                Neighbor[3] = ((x == 0)                                           )?    0: pstSrcMag[x - 1];
                Neighbor[4] = ((x == Src_u16Width-1)                           )?    0: pstSrcMag[x + 1];
                Neighbor[5] = ((x == 0)                 || (y == Src_u16Height-1))?    0: pstSrcMag[x + SrcAng_u16Stride - 1];
                Neighbor[6] = (                            (y == Src_u16Height-1))?    0: pstSrcMag[x + SrcAng_u16Stride];
                Neighbor[7] = ((x == Src_u16Width-1) || (y == Src_u16Height-1))?     0: pstSrcMag[x + SrcAng_u16Stride + 1];

                Find_Edge = 0;
                if ( pstSrcAng[x] && pstSrcAng[x] != 4 )  // Angle definition can be referenced from IVE_MagAndAng
                {
                    if ( pstSrcAng[x] == 2 || pstSrcAng[x] == 6 )// vertical
                    {
                        if ( CenterMag > Neighbor[1] && CenterMag >= Neighbor[6] )
                            Find_Edge = 1;
                    }
                    else if ( pstSrcAng[x] == 1 || pstSrcAng[x] == 5 )// degree135
                    {
                        if ( CenterMag > Neighbor[0] && CenterMag > Neighbor[7] )
                            Find_Edge = 1;
                    }
                    else if ( CenterMag > Neighbor[5] && CenterMag > Neighbor[2] )// degree45
                    {
                        Find_Edge = 1;
                    }
                }
                else if ( CenterMag > Neighbor[3] && CenterMag >= Neighbor[4] )// horizontal
                {
                    Find_Edge = 1;
                }

                if ( Find_Edge == 1 )
                {
                                     //2021/06/29 modified by chiata.huang
                                     //updated to newer OpenCV version
                     /*    Up_Edge_Value = (y == 0)?    0 : pstEdge[x - EdgeStride];
                    if ( Left_Is_Strong_Edge || CenterMag <= u16HighThr || Up_Edge_Value == 2 )
                    {
                        pstEdge[x] = 0;                       // weak edge point
                    }
                    else
                    {
                        CVI_CPU_CannyStackPush(&pstStack, u32StackSize, x, y);
                        Left_Is_Strong_Edge = 1;
                        pstEdge[x] = 2;                       // strong edge point
                    }
                                      */
                                        if (CenterMag > u16HighThr )
                    {
                        CVI_CPU_CannyStackPush(&pstStack, u32StackSize, x, y);
                        pstEdge[x] = 2;                       // strong edge point
                    }
                    else
                    {
                        pstEdge[x] = 0;                       // weak edge point
                    }

                }
                else
                {
                    pstEdge[x] = 1;                         // none-edge point
                    //Left_Is_Strong_Edge = 0;
                }
            }
        }
        pstSrcAng += SrcAng_u16Stride;
        pstSrcMag += SrcMag_u16Stride;
        pstEdge += EdgeStride;
    }
    return result;
}
