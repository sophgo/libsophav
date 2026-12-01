#include "cvi_ive_cpu.h"

uint8_t *CVI_CPU_Sort3ElemAscend(uint8_t *Min, uint8_t *Mid, uint8_t *Max)
{
    uint8_t *result;
    uint8_t  tmp;

    if ( *Min <= *Mid )
    {
        if ( *Min <= *Max )
        {
            result = Max;
            if ( *Mid > *Max )  // swap Mid Max
            {
                result = Max;
                tmp = *Mid;
                *Mid = *Max;
                *Max = tmp;
            }
        }
        else    // Mid>=Min, Min>=Max => max = Mid, mid=Min, min=Max => reorder to Max=Mid, Mid=Min, Min=Max
        {
            tmp = *Min;
            *Min = *Max;
            *Max = *Mid;
            result = Mid;
            *Mid = tmp;
        }
    }
    else if ( *Min <= *Max )    // Min>=Mid, Max>=Min => swap Min Mid
    {
        tmp = *Min;
        *Min = *Mid;
        result = Mid;
        *Mid = tmp;
    }
    else  // Min>=Mid, Min>=Max => check Mid, Max
    {
        tmp = *Min;
        if ( *Mid <= *Max )   // Min>=Mid, Min>=Max, Max>=Mid => reorder to Max=Min, Mid=Max, Min=Mid
        {
            *Min = *Mid;
            *Mid = *Max;
        }
        else   // Min>=Mid, Min>=Max, Mid>=Max => reorder to Max=Min, Mid=Mid, Min=Max
        {
            *Min = *Max;
        }
        result = Max;
        *Max = tmp;
    }
    return result;
}