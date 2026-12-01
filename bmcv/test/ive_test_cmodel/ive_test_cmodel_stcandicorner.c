#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>
#include <pthread.h>

#include "cvi_ive.h"
#include "cvi_ive_cpu.h"
#include "bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))

/* ---------- Sobel 5x5 mask for NormGrad ---------- */
static int8_t g_sobel_mask[25] = {
    0,  0, 0, 0, 0,
    0, -1, 0, 1, 0,
    0, -2, 0, 2, 0,
    0, -1, 0, 1, 0,
    0,  0, 0, 0, 0,
};

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int quality_level; /* u0q8 quality level, [1, 255] */
    unsigned int seed; /* 0 = use time(NULL), non-zero = fixed seed for reproducibility */
    const char *src_path;
    const char *dst_path;
} ive_stcandicorner_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

/* Provided by libbmcv — compute HW-aligned stride for IVE images */
extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);

/* ---------- utility helpers ---------- */

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height quality_level src dst [quiet] [dev_id] [seed]\n", prog_name);
    printf("  quality_level: u0q8 corner quality threshold [1, 255]\n");
    printf("  when use_real_img = 1, src is a packed GRAY file and dst is optional.\n");
    printf("  quiet=1 enables the 16-aligned size sweep (16..3840 x 16..2160, 32400 cases).\n");
    printf("  seed=0 (default): use time(NULL) for random data; non-zero: fixed seed for reproducibility.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 25 NULL NULL\n", prog_name);
    printf("%s 1 1 0 0 0 25 NULL NULL 1   # full-size sweep\n", prog_name);
    printf("%s 1 1 0 32 32 25 NULL NULL 0 0 12345  # fixed seed 12345\n", prog_name);
    printf("%s 1 1 1 352 288 25 ive_data/gray.yuv out/res.yuv 0 0\n", prog_name);
}

static void fill_random_u8(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = buffer + i * stride;
        for (int j = 0; j < width; j++) {
            row[j] = (uint8_t)(rand_r(seed) & 0xFF);
        }
    }
}

static int clamp_random_limit(int requested, int absolute_max)
{
    int limit = requested;
    if (limit <= 0 || limit > absolute_max)
        limit = absolute_max;
    limit = (limit / RANDOM_ALIGN) * RANDOM_ALIGN;
    if (limit < RANDOM_ALIGN)
        limit = RANDOM_ALIGN;
    return limit;
}

static int random_aligned_side(unsigned int *seed, int requested_max, int absolute_max)
{
    int limit = clamp_random_limit(requested_max, absolute_max);
    int steps = limit / RANDOM_ALIGN;
    int step = (int)(rand_r(seed) % steps);
    return (step + 1) * RANDOM_ALIGN;
}

static int cmp_file_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int stride, const char *prefix)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: %s(y=%d, x=%d) exp=%u got=%u\n", prefix, y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: %stoo many mismatches, suppressing further logs...\n", prefix);
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }

    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error: %s%d mismatches (quiet mode)\n", prefix, mismatch_cnt);
        return -1;
    }
    return 0;
}

/* ========== Inlined helpers (instead of linking against libbmcv's new symbols) ========== */

/*
 * 16BitTo8Bit U16_TO_U8: match HW exactly using Q16 fixed-point arithmetic.
 *   HW pre-computes: q16 = (uint16_t)(((uint32_t)255 << 16 + den/2) / den)
 *   HW formula:      result = clamp((input * q16 + 0x8000) >> 16, 0, 255)
 */
static void _local_16BitTo8Bit_U16ToU8(
    uint16_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint16_t u16Denominator)
{
    uint16_t x, y;
    /* Standard Q16 formula: q16 = (255 << 16 + den/2) / den
       result = (input * q16 + 0x8000) >> 16
       This matches the HW reg_h138-based formula with u8Numerator=255.
       Verified against HW output: eig=403 -> 103, eig=571 -> 145, eig=443 -> 113 */
    uint32_t q32 = ((uint32_t)255 << 16) + ((uint32_t)u16Denominator >> 1);
    uint16_t q16 = (uint16_t)(q32 / (uint32_t)u16Denominator);

    for (y = 0; y < u16Height; y++) {
        for (x = 0; x < u16Width; x++) {
            uint32_t prod = (uint32_t)pstSrc[x] * q16;
            uint32_t res = (prod + 0x8000) >> 16;
            pstDst[x] = (uint8_t)(res >= 255 ? 255 : res);
        }
        pstSrc += Src_u16Stride;
        pstDst += Dst_u16Stride;
    }
}

/* Local implementation of STBoxFltAndEigCalc (matches HW Taylor approximation)
 *
 * Reference: https://github.com/opencv/opencv/blob/master/modules/imgproc/src/corner.cpp
 * cornerEigenValsVecs()
 *
 * Computes the 3x3 box-filtered structure tensor eigenvalues from the
 * packed S8C2 gradient image produced by NormGrad (COMBINE mode).
 * Eigenvalue formula: Taylor approximation det/trace + det²/trace³
 */
#define _LOCAL_MAX2(a, b)  (( (a) > (b) )? (a) : (b) )
#define _LOCAL_MIN2(a, b)  (( (a) < (b) )? (a) : (b) )
#define _LOCAL_LOBYTE(x) (*((int8_t *)&(x)))
#define _LOCAL_HIBYTE(x) (*((int8_t *)&(x) + 1))

static int _local_STBoxFltAndEigCalc(
    int16_t *pstGrad_S8C2, uint16_t Grad_u16Stride,
    uint16_t *pstEigen, uint16_t Eigen_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t *u16MaxEig)
{
    int result = 0;
    int x1, y1;
    int corr_h1, corr_v1, cross_corr_hv1;
    int corr_h, corr_v, cross_corr_hv;
    int8_t GradH_Table[10];
    int8_t GradV_Table[10];
    int16_t GradVH_Table[10];
    int Loc0;
    int Eigen0;
    uint16_t x, y, xx, yy;
    uint16_t *pstEigen0;
    int16_t *pstGrad_S8C2_0;

    pstGrad_S8C2_0 = pstGrad_S8C2;
    pstEigen0 = pstEigen;
    *u16MaxEig = 0;
    for (y = 0; y <= Src_u16Height - 1; ++y)
    {
        result = y;
        for (x = 0; x <= Src_u16Width - 1; ++x)
        {
            corr_h = 0;
            cross_corr_hv = 0;
            corr_v = 0;
            for (yy = 0; yy < 3; ++yy)
            {
                for (xx = 0; xx < 3; ++xx)
                {
                    y1 = _LOCAL_MIN2((Src_u16Height - 1), _LOCAL_MAX2(0, y + yy - 1));
                    x1 = _LOCAL_MIN2((Src_u16Width - 1), _LOCAL_MAX2(0, x + xx - 1));
                    Loc0 = x1 + y1 * Grad_u16Stride;
                    GradVH_Table[3 * yy + xx] = pstGrad_S8C2_0[Loc0];
                    GradV_Table[3 * yy + xx] = _LOCAL_HIBYTE(GradVH_Table[3 * yy + xx]);
                    GradH_Table[3 * yy + xx] = _LOCAL_LOBYTE(GradVH_Table[3 * yy + xx]);
                    corr_h += (int)GradV_Table[3 * yy + xx] * (int)GradV_Table[3 * yy + xx];
                    cross_corr_hv += (int)GradH_Table[3 * yy + xx] * (int)GradV_Table[3 * yy + xx];
                    corr_v += (int)GradH_Table[3 * yy + xx] * (int)GradH_Table[3 * yy + xx];
                }
            }
            corr_h1 = (corr_h + 8) >> 4;
            if (cross_corr_hv < 0)
                cross_corr_hv1 = ((cross_corr_hv - 8) >> 4) + 1;
            else
                cross_corr_hv1 = (cross_corr_hv + 8) >> 4;
            corr_v1 = (corr_v + 8) >> 4;

            if (corr_v1 + corr_h1)
            {
                if (corr_v1 * corr_h1 - cross_corr_hv1 * cross_corr_hv1 >= 0)
                {
                    Eigen0 = (corr_v1 * corr_h1 - cross_corr_hv1 * cross_corr_hv1) / (corr_v1 + corr_h1);
                    Eigen0 += Eigen0 * Eigen0 / (corr_v1 + corr_h1);
                }
                else
                {
                    Eigen0 = 0;
                }
            }
            else
            {
                Eigen0 = 0;
            }
            Eigen0 = _LOCAL_MIN2(65535, _LOCAL_MAX2(0, Eigen0));

            pstEigen0[x + Eigen_u16Stride * y] = (uint16_t)Eigen0;
            if ((uint16_t)Eigen0 > *u16MaxEig)
                *u16MaxEig = (uint16_t)Eigen0;
        }
    }
    return result;
}

/* STCandiCorner: where pstPrev != 0 AND pstPrev == pstCurr,
 * output pstCurr; otherwise output 0. */
static int _local_STCandiCorner(
    uint8_t *pstPrev, uint16_t Prev_u16Stride,
    uint8_t *pstCurr, uint16_t Curr_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height)
{
    int result;
    uint16_t x, y;
    for (y = 0; ; ++y) {
        result = y;
        if (y >= Src_u16Height)
            break;
        for (x = 0; x < Src_u16Width; ++x) {
            if ((pstPrev[x + Prev_u16Stride * y] != 0) &&
                (pstPrev[x + Prev_u16Stride * y] == pstCurr[x + Curr_u16Stride * y]))
                pstDst[x + Dst_u16Stride * y] = pstCurr[x + Curr_u16Stride * y];
            else
                pstDst[x + Dst_u16Stride * y] = 0;
        }
    }
    return result;
}

/* ---------- CPU reference: full STCandiCorner pipeline ----------
 * Uses the actual max eigenvalue (u16MaxEig) as the denominator for
 * 16BitTo8Bit, matching the HW's reg_h138 read-only maxeigval field.
 */
static int ive_stcandicorner_cpu(uint8_t *src, uint8_t *dst,
                                  int width, int height, int quality_level,
                                  int stride)
{
    if (stride <= 0) stride = width;  /* fallback: use width as compact stride */
    int u32SizeS8C2 = height * stride * 2; /* S8C2 packed gradient: 2 bytes/pixel */
    int u32SizeU8C1 = height * stride;      /* U8 image: 1 byte/pixel */
    int scratch_size = 4 * height * stride + 16; /* + sizeof(bmcv_ive_st_max_eig) */
    /* NOTE: 16BitTo8Bit 使用 stride=2×width 读取 eig_out，需要更大的缓冲区。
       实际需要：gradient(2*h*s) + eig_out(2 * 2*h*s for RDMA stride) + 16 = 6*h*s + 16
       但我们先按 4*h*s+16 分配，然后手动扩大 eig_out 区域。 */
    int eig_padded_size = 2 * height * stride * 2; /* U16 with RDMA stride: 2× height × 2 bytes */
    int total_size = u32SizeS8C2 + eig_padded_size + 16;
    if (total_size > scratch_size)
        scratch_size = total_size;
    uint8_t *scratch = (uint8_t *)malloc(scratch_size);
    int ret = 0;

    if (!scratch) {
        printf("scratch malloc failed\n");
        return -1;
    }
    memset(scratch, 0, scratch_size);

    /* Step 1: NormGrad (COMBINE mode) -> S8C2 packed gradient */
    CVI_CPU_NormGrad(
        src,                     (uint16_t)stride,   /* pstSrc */
        NULL, 0,                                      /* pstDstH (unused) */
        NULL, 0,                                      /* pstDstV (unused) */
        (int8_t *)scratch,       (uint16_t)stride,    /* pstDstHV (combined output) */
        g_sobel_mask,            (uint16_t)width, (uint16_t)height,
        3,                                            /* u8Norm = 3 (matches HW) */
        IVE_NORM_GRAD_OUT_CTRL_COMBINE);

    /* Step 2: STBoxFltAndEigCalc -> U16 eigenvalue + u16MaxEig */
    uint16_t *eig_out = (uint16_t *)(scratch + u32SizeS8C2);
    uint16_t *u16MaxEig = (uint16_t *)(scratch + u32SizeS8C2 + eig_padded_size);
    _local_STBoxFltAndEigCalc(
        (int16_t *)scratch,      (uint16_t)stride,    /* packed gradient input */
        eig_out,                 (uint16_t)stride,    /* eigenvalue output */
        (uint16_t)width,         (uint16_t)height,
        u16MaxEig);

    /* Step 3: 16BitTo8Bit (U16_TO_U8)
       HW RDMA stride = pstSrc->stride[0] * 2 (源图像是 U8，特征值是 U16，每行字节数差 2 倍)
       特征值每行 stride 个 U16 元素 = stride * 2 字节 = RDMA stride，无需跳行。
       CPU 直接用 stride 作为 U16 输入 stride 即可匹配 HW。 */
    uint16_t u16Denominator = *u16MaxEig;
    if (u16Denominator == 0) {
        /* All eigenvalues are zero -> output is all zeros, skip remaining steps */
        memset(dst, 0, (size_t)width * height);
        free(scratch);
        return 0;
    }
    _local_16BitTo8Bit_U16ToU8(
        eig_out,                 (uint16_t)stride,       /* U16 stride = stride, 逐行读取 (匹配修复后的HW) */
        (uint8_t *)scratch,      (uint16_t)stride,       /* U8 output stride (normal) */
        (uint16_t)width,         (uint16_t)height,
        u16Denominator);          /* denominator = max eigenvalue */

    /* Step 4: Thresh (TO_MINVAL mode)
       input: U8 at scratch[0]
       output: U8 at scratch+u32SizeU8C1 */
    CVI_CPU_Thresh(
        (uint8_t *)scratch,      (uint16_t)stride,    /* input */
        (uint8_t *)(scratch + u32SizeU8C1), (uint16_t)stride, /* output */
        (uint16_t)width,         (uint16_t)height,
        (uint8_t)quality_level,  /* lowThr */
        0, 0, 0, 0,              /* highThr, minVal, midVal, maxVal */
        IVE_THRESH_MODE_TO_MINVAL);

    /* Step 5: OrdStatFilter (MAX mode) — Non-maximum suppression
       HW 配置：filterop_mode=10, reg_ord_stat_mode=0x1 (MAX)
       input: U8 at scratch+u32SizeU8C1 (thresholded, from step 4)
       output: U8 at scratch[0] (reuse after16bit space) */
    CVI_CPU_OrdStatFilter(
        (uint8_t *)(scratch + u32SizeU8C1), (uint16_t)stride, /* input */
        (uint8_t *)scratch,      (uint16_t)stride,    /* output */
        (uint16_t)width,         (uint16_t)height,
        IVE_ORD_STAT_FILTER_MODE_MAX);

    /* Step 6: STCandiCorner
       pstPrev = scratch+u32SizeU8C1 (thresholded, from step 4)
       pstCurr = scratch[0]       (max-filtered, from step 5)
       output  = dst */
    _local_STCandiCorner(
        (uint8_t *)(scratch + u32SizeU8C1), (uint16_t)stride, /* pstPrev */
        (uint8_t *)scratch,      (uint16_t)stride,    /* pstCurr */
        dst,                     (uint16_t)width,     /* output */
        (uint16_t)width,         (uint16_t)height);

    free(scratch);
    return ret;
}

/* ---------- Hardware wrapper ---------- */
static int ive_stcandicorner_hw(uint8_t *src_host, uint8_t *dst_host,
                                 int width, int height, int quality_level)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware.\n");
        return -1;
    }

    bm_status_t status;
    bm_image src_img, dst_img;
    int stride[4] = {0};
    int src_created = 0, dst_created = 0;
    int ret = 0;

    /* Calculate HW-aligned stride */
    status = bm_ive_image_calc_stride(g_bm_handle, height, width,
                                       FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, stride);
    if (status != BM_SUCCESS) {
        printf("bm_ive_image_calc_stride failed, status=%d\n", status);
        return -1;
    }

    /* Create GRAY bm_images with correct HW stride */
    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY,
                             DATA_TYPE_EXT_1N_BYTE, &src_img, stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        return -1;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY,
                             DATA_TYPE_EXT_1N_BYTE, &dst_img, stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }
    dst_created = 1;

    /* Allocate device memory for image planes */
    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }

    /* Copy source data to device */
    {
        void *sp[1] = { src_host };
        status = bm_image_copy_host_to_device(src_img, sp);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto cleanup;
        }
    }

    /* Allocate scratch buffer (device memory) for st_mem — use HW stride */
    unsigned int scratch_size = (unsigned int)(4 * height * stride[0] + sizeof(bmcv_ive_st_max_eig));
    bm_device_mem_t scratch_mem;
    status = bm_malloc_device_byte(g_bm_handle, &scratch_mem, scratch_size);
    if (status != BM_SUCCESS) {
        printf("bm_malloc_device_byte scratch failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }

    /* Prepare attr */
    bmcv_ive_stcandicorner_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.st_mem = scratch_mem;
    attr.u0q8_quality_level = (unsigned char)quality_level;

    /* Call HW */
    status = bmcv_ive_stcandicorner(g_bm_handle, src_img, dst_img, attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_stcandicorner hw failed, status=%d\n", status);
        bm_free_device(g_bm_handle, scratch_mem);
        ret = -1;
        goto cleanup;
    }

    bm_free_device(g_bm_handle, scratch_mem);

    /* Copy result back to host */
    {
        void *dp[1] = { dst_host };
        status = bm_image_copy_device_to_host(dst_img, dp);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
            ret = -1;
            goto cleanup;
        }
    }

cleanup:
    if (dst_created) bm_image_destroy(&dst_img);
    if (src_created) bm_image_destroy(&src_img);
    return ret;
}

/* ---------- Test one case ---------- */
static int run_ive_stcandicorner_case(const ive_stcandicorner_thread_arg_t *cfg,
                                       int width, int height, unsigned int *seed)
{
    /* Compute HW stride — use the same stride for both HW and CPU paths */
    int hw_stride[4] = {0};
    bm_status_t bm_ret = bm_ive_image_calc_stride(g_bm_handle, height, width,
                                                   FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, hw_stride);
    int stride = (bm_ret == BM_SUCCESS && hw_stride[0] > 0) ? hw_stride[0] : width;

    /* Allocate host buffers */
    uint8_t *src   = (uint8_t *)malloc((size_t)stride * height);
    uint8_t *dst_hw = (uint8_t *)malloc((size_t)stride * height);
    uint8_t *dst_cpu = (uint8_t *)malloc((size_t)stride * height);
    int ret = 0;

    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed\n");
        ret = -1;
        goto cleanup;
    }

    /* Fill or read data */
    if (cfg->use_real_img) {
        FILE *fp;
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            ret = -1;
            goto cleanup;
        }
        fp = fopen(cfg->src_path, "rb");
        if (fp == NULL) {
            printf("failed to open file %s\n", cfg->src_path);
            ret = -1;
            goto cleanup;
        }
        for (int i = 0; i < height; i++) {
            if ((int)fread(src + i * stride, 1, width, fp) != width) {
                printf("failed to read row %d from %s\n", i, cfg->src_path);
                fclose(fp);
                ret = -1;
                goto cleanup;
            }
        }
        fclose(fp);
    } else {
        fill_random_u8(src, width, height, stride, seed);
    }

    /* Run CPU reference first — so eigenvalues are saved for HW denominator estimation */
    struct timeval t1, t2;
    gettimeofday(&t1, NULL);
    int cpu_ret = ive_stcandicorner_cpu(src, dst_cpu, width, height, cfg->quality_level,
                                         stride);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (cpu_ret != 0) {
        printf("cpu execution failed\n");
        ret = -1;
        goto cleanup;
    }

    /* Run HW */
    gettimeofday(&t1, NULL);
    int hw_ret = ive_stcandicorner_hw(src, dst_hw, width, height, cfg->quality_level);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (hw_ret != 0) {
        printf("hw execution failed\n");
        ret = -1;
        goto cleanup;
    }

    /* Compare HW vs CPU */
    int cmp_fail = cmp_file_u8(dst_hw, dst_cpu, width, height, stride, "stcandicorner");
    if (!g_quiet) {
        if (!cmp_fail)
            printf("compare with CPU succeeded\n");
        else
            printf("compare with CPU failed\n");
    }
    if (cmp_fail)
        ret = -1;

    /* Optionally write output */
    if (cfg->use_real_img && cfg->dst_path && ret == 0) {
        FILE *fp = fopen(cfg->dst_path, "wb");
        if (fp) {
            for (int i = 0; i < height; i++)
                fwrite(dst_cpu + i * stride, 1, width, fp);
            fclose(fp);
        }
    }

cleanup:
    free(src);
    free(dst_hw);
    free(dst_cpu);
    return ret;
}

/* ---------- Thread function ---------- */
static void *ive_stcandicorner_thread(void *args)
{
    ive_stcandicorner_thread_arg_t *cfg = (ive_stcandicorner_thread_arg_t *)args;
    unsigned int seed = cfg->seed != 0 ? cfg->seed
                     : ((unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self());

    if (g_quiet && !cfg->use_real_img) {
        /* Quiet sweep mode: test all 16-aligned sizes */
        const int total_width_steps = MAX_RANDOM_WIDTH / RANDOM_ALIGN;
        const int total_height_steps = MAX_RANDOM_HEIGHT / RANDOM_ALIGN;
        const int total_cases = total_width_steps * total_height_steps;
        const int progress_interval = 1000;
        int done_cases = 0;
        int passed_cases = 0;
        struct timeval sweep_start;

        gettimeofday(&sweep_start, NULL);
        printf("quiet sweep mode enabled (non-real image).\n");
        printf("test space: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
               RANDOM_ALIGN, RANDOM_ALIGN, MAX_RANDOM_WIDTH, MAX_RANDOM_HEIGHT, total_cases);

        for (int cur_height = RANDOM_ALIGN; cur_height <= MAX_RANDOM_HEIGHT; cur_height += RANDOM_ALIGN) {
            for (int cur_width = RANDOM_ALIGN; cur_width <= MAX_RANDOM_WIDTH; cur_width += RANDOM_ALIGN) {
                ++done_cases;
                if (run_ive_stcandicorner_case(cfg, cur_width, cur_height, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n",
                           cur_width, cur_height, done_cases);
                    return (void *)(intptr_t)(-1);
                }
                ++passed_cases;

                if ((done_cases % progress_interval) == 0 || done_cases == total_cases) {
                    struct timeval now;
                    long elapsed_us;
                    double elapsed_s, progress, avg_per_case_s, eta_s;

                    gettimeofday(&now, NULL);
                    elapsed_us = TIME_COST_US(sweep_start, now);
                    elapsed_s = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0.0;
                    progress = (double)done_cases * 100.0 / (double)total_cases;
                    avg_per_case_s = done_cases > 0 ? elapsed_s / (double)done_cases : 0.0;
                    eta_s = avg_per_case_s * (double)(total_cases - done_cases);

                    printf("quiet sweep progress: %d/%d (%.2f%%), current=%dx%d, elapsed=%.1fs, eta=%.1fs\n",
                           done_cases, total_cases, progress, cur_width, cur_height, elapsed_s, eta_s);
                }
            }
        }

        {
            struct timeval sweep_end;
            double total_s;
            gettimeofday(&sweep_end, NULL);
            total_s = (double)TIME_COST_US(sweep_start, sweep_end) / 1000000.0;
            printf("quiet sweep finished: passed=%d/%d, total_time=%.2fs\n",
                   passed_cases, total_cases, total_s);
        }
        return NULL;
    }

    for (int i = 0; i < cfg->loop_num; i++) {
        int cur_width = cfg->width;
        int cur_height = cfg->height;

        if (!cfg->use_real_img && (cfg->width <= 0 || cfg->height <= 0)) {
            cur_width = random_aligned_side(&seed, cfg->width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, cfg->height, MAX_RANDOM_HEIGHT);
        }

        printf("width: %d, height: %d, quality_level: %d, seed: %u\n",
               cur_width, cur_height, cfg->quality_level, seed);

        if (run_ive_stcandicorner_case(cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_STCandiCorner FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_STCandiCorner PASSED!------\n");
    }

    return NULL;
}

int main(int argc, char **argv)
{
    struct timespec tp;
    clock_gettime(CLOCK_MONOTONIC, &tp);
    srand((unsigned int)tp.tv_nsec);

    int thread_num = 1;
    int loop_num = 1;
    int use_real_img = 0;
    int width = 3840;
    int height = 2160;
    int quality_level = 25;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    unsigned int fixed_seed = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_stcandicorner_thread_arg_t *thread_args = NULL;

    if (argc == 2 && atoi(argv[1]) == -1) {
        print_usage(argv[0]);
        return 0;
    }

    if (argc > 1) thread_num = atoi(argv[1]);
    if (argc > 2) loop_num = atoi(argv[2]);
    if (argc > 3) use_real_img = atoi(argv[3]);
    if (argc > 4) {
        width = atoi(argv[4]);
        if (width > 0) width_given = 1;
    }
    if (argc > 5) {
        height = atoi(argv[5]);
        if (height > 0) height_given = 1;
    }
    if (argc > 6) quality_level = atoi(argv[6]);
    if (argc > 7) src_path = argv[7];
    if (argc > 8) dst_path = argv[8];
    if (argc > 9) quiet = atoi(argv[9]) != 0;
    if (argc > 10) dev_id = atoi(argv[10]);
    if (argc > 11) fixed_seed = (unsigned int)atol(argv[11]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (quality_level < 1 || quality_level > 255) {
        printf("quality_level must be in [1, 255]\n");
        return -1;
    }
    if (use_real_img && !src_path) {
        printf("use_real_img requires src path\n");
        return -1;
    }

    /* If no explicit size given and not using real image, enable random sweep */
    if (!use_real_img && !(width_given && height_given)) {
        width = 0;
        height = 0;
    }

    bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
    if (bm_ret != BM_SUCCESS) {
        printf("Create bm handle failed. ret = %d\n", bm_ret);
        return -1;
    }

    threads = (pthread_t *)calloc((size_t)thread_num, sizeof(pthread_t));
    thread_args = (ive_stcandicorner_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_stcandicorner_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; ++i) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].width = width;
        thread_args[i].height = height;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].quality_level = quality_level;
        thread_args[i].seed = fixed_seed;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_stcandicorner_thread, &thread_args[i]) != 0) {
            printf("Failed to create thread %d\n", i);
            ret = -1;
            goto exit;
        }
    }

    for (int i = 0; i < thread_num; ++i) {
        void *thread_ret = NULL;
        if (pthread_join(threads[i], &thread_ret) != 0) {
            printf("Thread join failed\n");
            ret = -1;
        } else if ((intptr_t)thread_ret != 0) {
            ret = -1;
        }
    }

exit:
    free(threads);
    free(thread_args);
    if (g_bm_handle) {
        bm_dev_free(g_bm_handle);
        g_bm_handle = NULL;
    }
    return ret;
}
