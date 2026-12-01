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

extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 1920
#define MAX_RANDOM_HEIGHT 1080
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int sad_mode;
    int sad_outctrl;
    int datatype;
    int sad_thr;
    int sad_min_val;
    int sad_max_val;
    const char *src1_path;
    const char *src2_path;
    const char *dst_sad_path;
    const char *dst_thr_path;
} ive_sad_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

extern int CVI_CPU_SAD(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint16_t *pstSad, uint16_t Sad_u16Stride,
    uint8_t *pstThr, uint16_t Thr_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint16_t u16Thr, uint8_t u8MinVal, uint8_t u8MaxVal,
    IVE_SAD_OUT_CTRL_E enOutCtrl, IVE_SAD_MODE_E enMode);

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height sad_mode sad_outctrl datatype sad_thr sad_min sad_max src1 src2 sad_dst thr_dst [quiet] [dev_id]\n", prog_name);
    printf("sad_mode: 0=4x4, 1=8x8, 2=16x16\n");
    printf("sad_outctrl: 0=BOTH, 1=SAD, 2=THRESH\n");
    printf("datatype: 0=U16 SAD, 1=U8 SAD\n");
    printf("when use_real_img = 1, src1/src2 must be valid raw Y files and output paths are optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 1 0 0 2048 2 30 NULL NULL NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 1 0 0 2048 2 30 ive_data/00_352x288_y.yuv ive_data/bin_352x288_y.yuv out/sad.bin out/sad_thr.bin 0 0\n", prog_name);
}

static int read_file(const char *path, uint8_t *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        printf("Unable to open input file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; ++y) {
        size_t n = fread(buffer + y * stride, 1, (size_t)width, fp);
        if (n != (size_t)width) {
            printf("Short read on %s (row %d)\n", path, y);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_u8_map(const char *path, const uint8_t *buf, int out_w, int out_h, int stride)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int y = 0; y < out_h; ++y) {
        const uint8_t *row = buf + y * stride;
        size_t n = fwrite(row, 1, (size_t)out_w, fp);
        if (n != (size_t)out_w) {
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_u16_map(const char *path, const uint16_t *buf, int out_w, int out_h, int stride_elem)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int y = 0; y < out_h; ++y) {
        const uint16_t *row = buf + y * stride_elem;
        size_t n = fwrite(row, sizeof(uint16_t), (size_t)out_w, fp);
        if (n != (size_t)out_w) {
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void fill_random_u8(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int y = 0; y < height; ++y) {
        uint8_t *row = buffer + y * stride;
        for (int x = 0; x < width; ++x)
            row[x] = (uint8_t)(rand_r(seed) & 0xFF);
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

static int sad_blk_size(int sad_mode)
{
    return 4 << sad_mode;
}

static int to_cpu_outctrl(int sad_outctrl, int datatype)
{
    if (sad_outctrl == 0)
        return datatype ? 1 : 0;
    if (sad_outctrl == 1)
        return datatype ? 3 : 2;
    return 4;
}

static int cmp_u8_map(const uint8_t *got, const uint8_t *exp, int out_w, int out_h, int got_stride, int exp_stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch = 0;
    for (int y = 0; y < out_h; ++y) {
        const uint8_t *row_g = got + y * got_stride;
        const uint8_t *row_e = exp + y * exp_stride;
        for (int x = 0; x < out_w; ++x) {
            if (row_g[x] != row_e[x]) {
                if (max_report && mismatch < max_report)
                    printf("cmp error U8 block: (by=%d,bx=%d) exp=%u got=%u\n", y, x, row_e[x], row_g[x]);
                ++mismatch;
            }
        }
        if (max_report && mismatch > max_report)
            break;
    }
    return mismatch ? -1 : 0;
}

static int cmp_u16_map(const uint16_t *got, const uint16_t *exp, int out_w, int out_h, int got_stride_elem, int exp_stride_elem)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch = 0;
    for (int y = 0; y < out_h; ++y) {
        const uint16_t *row_g = got + y * got_stride_elem;
        const uint16_t *row_e = exp + y * exp_stride_elem;
        for (int x = 0; x < out_w; ++x) {
            if (row_g[x] != row_e[x]) {
                if (max_report && mismatch < max_report)
                    printf("cmp error U16 block: (by=%d,bx=%d) exp=%u got=%u\n", y, x, row_e[x], row_g[x]);
                ++mismatch;
            }
        }
        if (max_report && mismatch > max_report)
            break;
    }
    return mismatch ? -1 : 0;
}

static int ive_sad_hw(const ive_sad_thread_arg_t *cfg,
                      uint8_t *src1,
                      uint8_t *src2,
                      void *sad_hw,
                      uint8_t *thr_hw,
                      int width,
                      int height,
                      int src_stride,
                      int sad_stride,
                      int thr_stride)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware sad.\n");
        return -1;
    }

    bm_status_t status;
    int ret = 0;
    bm_image src_img[2];
    bm_image dst_sad_img;
    bm_image dst_thr_img;
    int src_created0 = 0;
    int src_created1 = 0;
    int sad_created = 0;
    int thr_created = 0;

    bm_image *p_sad = &dst_sad_img;
    bm_image *p_thr = &dst_thr_img;

    bmcv_ive_sad_attr sad_attr;
    bmcv_ive_sad_thresh_attr sad_thr_attr;
    bm_image_data_format_ext sad_dtype = cfg->datatype ? DATA_TYPE_EXT_1N_BYTE : DATA_TYPE_EXT_U16;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img[0], &src_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src0 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created0 = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img[1], &src_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src1 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created1 = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, sad_dtype, &dst_sad_img, &sad_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create sad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    sad_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_thr_img, &thr_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create thr failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    thr_created = 1;

    status = bm_image_alloc_dev_mem(src_img[0], BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src0 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(src_img[1], BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src1 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_sad_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem sad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_thr_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem thr failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *p[1] = { src1 };
        status = bm_image_copy_host_to_device(src_img[0], p);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src0 failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    {
        void *p[1] = { src2 };
        status = bm_image_copy_host_to_device(src_img[1], p);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src1 failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    sad_attr.en_mode = (bmcv_ive_sad_mode)cfg->sad_mode;
    sad_attr.en_out_ctrl = (bmcv_ive_sad_out_ctrl)cfg->sad_outctrl;
    sad_thr_attr.u16_thr = (uint16_t)cfg->sad_thr;
    sad_thr_attr.u8_min_val = (uint8_t)cfg->sad_min_val;
    sad_thr_attr.u8_max_val = (uint8_t)cfg->sad_max_val;

    struct timeval t1;
    struct timeval t2;
    gettimeofday(&t1, NULL);
    status = bmcv_ive_sad(g_bm_handle, src_img, p_sad, p_thr, &sad_attr, &sad_thr_attr);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE sad hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (status != BM_SUCCESS) {
        printf("bmcv_ive_sad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 1) {
        void *p[1] = { sad_hw };
        status = bm_image_copy_device_to_host(dst_sad_img, p);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host sad failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 2) {
        void *p[1] = { thr_hw };
        status = bm_image_copy_device_to_host(dst_thr_img, p);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host thr failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (thr_created)
        bm_image_destroy(&dst_thr_img);
    if (sad_created)
        bm_image_destroy(&dst_sad_img);
    if (src_created1)
        bm_image_destroy(&src_img[1]);
    if (src_created0)
        bm_image_destroy(&src_img[0]);

    return ret;
}

static int ive_sad_cpu(const ive_sad_thread_arg_t *cfg,
                       uint8_t *src1,
                       uint8_t *src2,
                       uint8_t *sad_cpu_u8,
                       uint16_t *sad_cpu_u16,
                       uint8_t *thr_cpu,
                       int width,
                       int height,
                       int src_stride,
                       int sad_stride_u8,
                       int sad_stride_u16,
                       int thr_stride)
{
    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int cpu_ret = 0;
    if (cfg->datatype) {
        IVE_SAD_OUT_CTRL_E outctrl16 = IVE_SAD_OUT_CTRL_THRESH;
        if (cfg->sad_outctrl == 0)
            outctrl16 = IVE_SAD_OUT_CTRL_16BIT_BOTH;
        else if (cfg->sad_outctrl == 1)
            outctrl16 = IVE_SAD_OUT_CTRL_16BIT_SAD;

        cpu_ret = CVI_CPU_SAD(
            src1, (uint16_t)src_stride,
            src2, (uint16_t)src_stride,
            sad_cpu_u16,
            (uint16_t)(sad_stride_u16 / 2),
            thr_cpu, (uint16_t)thr_stride,
            (uint16_t)width, (uint16_t)height,
            (uint16_t)cfg->sad_thr, (uint8_t)cfg->sad_min_val, (uint8_t)cfg->sad_max_val,
            outctrl16,
            (IVE_SAD_MODE_E)cfg->sad_mode);

        if (cpu_ret == CVI_SUCCESS || cpu_ret == 0 || cpu_ret == height) {
            int blk = sad_blk_size(cfg->sad_mode);
            int out_w = width / blk;
            int out_h = height / blk;
            int sad_stride_elem = sad_stride_u16 / 2;
            for (int y = 0; y < out_h; ++y) {
                uint8_t *sad_u8_row = sad_cpu_u8 + y * sad_stride_u8;
                uint8_t *thr_row = thr_cpu + y * thr_stride;
                uint16_t *src_row = sad_cpu_u16 + y * sad_stride_elem;
                for (int x = 0; x < out_w; ++x) {
                    uint8_t sad_u8 = (uint8_t)((src_row[x] & 0xFF00) >> 8);
                    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 1)
                        sad_u8_row[x] = sad_u8;
                    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 2)
                        thr_row[x] = ((int)sad_u8 > cfg->sad_thr) ? (uint8_t)cfg->sad_max_val : (uint8_t)cfg->sad_min_val;
                }
            }
        }
    } else {
        cpu_ret = CVI_CPU_SAD(
            src1, (uint16_t)src_stride,
            src2, (uint16_t)src_stride,
            sad_cpu_u16,
            (uint16_t)(sad_stride_u16 / 2),
            thr_cpu, (uint16_t)thr_stride,
            (uint16_t)width, (uint16_t)height,
            (uint16_t)cfg->sad_thr, (uint8_t)cfg->sad_min_val, (uint8_t)cfg->sad_max_val,
            (IVE_SAD_OUT_CTRL_E)to_cpu_outctrl(cfg->sad_outctrl, cfg->datatype),
            (IVE_SAD_MODE_E)cfg->sad_mode);
    }
    gettimeofday(&t2, NULL);

    if (!g_quiet)
        printf("IVE sad cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (cpu_ret != CVI_SUCCESS && cpu_ret != 0 && cpu_ret != height) {
        printf("CVI_CPU_SAD failed, ret=%d\n", cpu_ret);
        return -1;
    }
    return 0;
}

static int run_ive_sad_case(const ive_sad_thread_arg_t *cfg, int width, int height, unsigned int *seed)
{
    int ret = 0;
    int blk = sad_blk_size(cfg->sad_mode);
    // SAD/THR output is one value per blk x blk block, not one value per input pixel.
    int out_w = width / blk;
    int out_h = height / blk;

    int src_stride[4] = {0};
    int sad_stride[4] = {0};
    int sad_stride_u16[4] = {0};
    int thr_stride[4] = {0};
    bm_image_data_format_ext sad_dtype = cfg->datatype ? DATA_TYPE_EXT_1N_BYTE : DATA_TYPE_EXT_U16;

    uint8_t *src1 = NULL;
    uint8_t *src2 = NULL;
    uint8_t *sad_hw_u8 = NULL;
    uint16_t *sad_hw_u16 = NULL;
    uint8_t *thr_hw = NULL;
    uint8_t *sad_cpu_u8 = NULL;
    uint16_t *sad_cpu_u16 = NULL;
    uint8_t *thr_cpu = NULL;

    size_t src_size;
    size_t sad_size_bytes;
    size_t sad_size_u16_bytes;
    size_t thr_size_bytes;

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, src_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, sad_dtype, sad_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, sad_stride_u16);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, thr_stride);

    int sad_u8_stride = cfg->datatype ? (sad_stride[0] / 2) : sad_stride[0];

    src_size = (size_t)src_stride[0] * (size_t)height;
    sad_size_bytes = (size_t)sad_stride[0] * (size_t)height;
    sad_size_u16_bytes = (size_t)sad_stride_u16[0] * (size_t)height;
    thr_size_bytes = (size_t)thr_stride[0] * (size_t)height;

    src1 = (uint8_t *)malloc(src_size);
    src2 = (uint8_t *)malloc(src_size);
    thr_hw = (uint8_t *)malloc(thr_size_bytes);
    sad_cpu_u8 = (uint8_t *)malloc(sad_size_bytes);
    sad_cpu_u16 = (uint16_t *)malloc(sad_size_u16_bytes);
    thr_cpu = (uint8_t *)malloc(thr_size_bytes);
    if (cfg->datatype)
        sad_hw_u8 = (uint8_t *)malloc(sad_size_bytes);
    else
        sad_hw_u16 = (uint16_t *)malloc(sad_size_u16_bytes);

    if (!src1 || !src2 || !thr_hw || !sad_cpu_u8 || !sad_cpu_u16 || !thr_cpu ||
        (cfg->datatype && !sad_hw_u8) || (!cfg->datatype && !sad_hw_u16)) {
        printf("malloc failed in run_ive_sad_case\n");
        ret = -1;
        goto cleanup;
    }

    memset(src1, 0, src_size);
    memset(src2, 0, src_size);
    memset(thr_hw, 0, thr_size_bytes);
    memset(sad_cpu_u8, 0, sad_size_bytes);
    memset(sad_cpu_u16, 0, sad_size_u16_bytes);
    memset(thr_cpu, 0, thr_size_bytes);
    if (cfg->datatype)
        memset(sad_hw_u8, 0, sad_size_bytes);
    else
        memset(sad_hw_u16, 0, sad_size_u16_bytes);

    if (cfg->use_real_img) {
        if (!cfg->src1_path || !cfg->src2_path) {
            printf("use_real_img requires src1/src2 paths\n");
            ret = -1;
            goto cleanup;
        }
        if (read_file(cfg->src1_path, src1, width, height, src_stride[0]) != 0 ||
            read_file(cfg->src2_path, src2, width, height, src_stride[0]) != 0) {
            ret = -1;
            goto cleanup;
        }
    } else {
        fill_random_u8(src1, width, height, src_stride[0], seed);
        fill_random_u8(src2, width, height, src_stride[0], seed);
    }

    if (ive_sad_hw(cfg, src1, src2,
                   cfg->datatype ? (void *)sad_hw_u8 : (void *)sad_hw_u16,
                   thr_hw,
                   width, height,
                   src_stride[0], sad_stride[0], thr_stride[0]) != 0) {
        ret = -1;
        goto cleanup;
    }

    if (ive_sad_cpu(cfg, src1, src2,
                    sad_cpu_u8,
                    sad_cpu_u16,
                    thr_cpu,
                    width, height,
                    src_stride[0], sad_u8_stride, sad_stride_u16[0], thr_stride[0]) != 0) {
        ret = -1;
        goto cleanup;
    }

    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 1) {
        if (cfg->datatype) {
            if (cmp_u8_map(sad_hw_u8, sad_cpu_u8, out_w, out_h, sad_u8_stride, sad_u8_stride) != 0) {
                printf("SAD U8 mismatch\n");
                ret = -1;
                goto cleanup;
            }
        } else {
            if (cmp_u16_map(sad_hw_u16, sad_cpu_u16, out_w, out_h, sad_stride_u16[0] / 2, sad_stride_u16[0] / 2) != 0) {
                printf("SAD U16 mismatch\n");
                ret = -1;
                goto cleanup;
            }
        }
    }

    if (cfg->sad_outctrl == 0 || cfg->sad_outctrl == 2) {
        if (cmp_u8_map(thr_hw, thr_cpu, out_w, out_h, thr_stride[0], thr_stride[0]) != 0) {
            printf("SAD THR mismatch\n");
            ret = -1;
            goto cleanup;
        }
    }

    if (!g_quiet)
        printf("Compare hardware result with IVE cmodel successfully!\n");

    if (cfg->use_real_img) {
        if ((cfg->sad_outctrl == 0 || cfg->sad_outctrl == 1) && cfg->dst_sad_path) {
            if (cfg->datatype)
                write_u8_map(cfg->dst_sad_path, sad_hw_u8, out_w, out_h, sad_u8_stride);
            else
                write_u16_map(cfg->dst_sad_path, sad_hw_u16, out_w, out_h, sad_stride_u16[0] / 2);
        }
        if ((cfg->sad_outctrl == 0 || cfg->sad_outctrl == 2) && cfg->dst_thr_path)
            write_u8_map(cfg->dst_thr_path, thr_hw, out_w, out_h, thr_stride[0]);
    }

cleanup:
    free(src1);
    free(src2);
    free(sad_hw_u8);
    free(sad_hw_u16);
    free(thr_hw);
    free(sad_cpu_u8);
    free(sad_cpu_u16);
    free(thr_cpu);

    return ret;
}

static void *ive_sad_thread(void *args)
{
    ive_sad_thread_arg_t *cfg = (ive_sad_thread_arg_t *)args;
    ive_sad_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    if (g_quiet && !local_cfg.use_real_img) {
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
        printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");

        for (int cur_height = RANDOM_ALIGN; cur_height <= MAX_RANDOM_HEIGHT; cur_height += RANDOM_ALIGN) {
            for (int cur_width = RANDOM_ALIGN; cur_width <= MAX_RANDOM_WIDTH; cur_width += RANDOM_ALIGN) {
                int blk = sad_blk_size(local_cfg.sad_mode);
                int run_w = (cur_width / blk) * blk;
                int run_h = (cur_height / blk) * blk;
                if (run_w < blk)
                    run_w = blk;
                if (run_h < blk)
                    run_h = blk;

                ++done_cases;
                if (run_ive_sad_case(&local_cfg, run_w, run_h, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n",
                           run_w, run_h, done_cases);
                    return (void *)(intptr_t)(-1);
                }
                ++passed_cases;

                if ((done_cases % progress_interval) == 0 || done_cases == total_cases) {
                    struct timeval now;
                    gettimeofday(&now, NULL);
                    long elapsed_us = TIME_COST_US(sweep_start, now);
                    double elapsed_s = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0.0;
                    double progress = (double)done_cases * 100.0 / (double)total_cases;
                    double avg_per_case_s = done_cases > 0 ? elapsed_s / (double)done_cases : 0.0;
                    double eta_s = avg_per_case_s * (double)(total_cases - done_cases);
                    printf("quiet sweep progress: %d/%d (%.2f%%), current=%dx%d, elapsed=%.1fs, eta=%.1fs\n",
                           done_cases, total_cases, progress, run_w, run_h, elapsed_s, eta_s);
                }
            }
        }

        {
            struct timeval sweep_end;
            gettimeofday(&sweep_end, NULL);
            double total_s = (double)TIME_COST_US(sweep_start, sweep_end) / 1000000.0;
            printf("quiet sweep finished: passed=%d/%d, total_time=%.2fs\n",
                   passed_cases, total_cases, total_s);
        }
        return NULL;
    }

    for (int i = 0; i < local_cfg.loop_num; ++i) {
        int cur_w = local_cfg.width;
        int cur_h = local_cfg.height;
        int blk = sad_blk_size(local_cfg.sad_mode);

        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_w = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_h = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        if (cur_w < blk)
            cur_w = blk;
        if (cur_h < blk)
            cur_h = blk;
        cur_w = (cur_w / blk) * blk;
        cur_h = (cur_h / blk) * blk;

        printf("format = U8C1, width: %d, height: %d, sad_mode: %d, outctrl: %d, datatype: %d\n",
               cur_w, cur_h, local_cfg.sad_mode, local_cfg.sad_outctrl, local_cfg.datatype);

        if (run_ive_sad_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
            printf("------TEST IVE_sad FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_sad PASSED!------\n");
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
    int width = 352;
    int height = 288;
    int sad_mode = 1;
    int sad_outctrl = 0;
    int datatype = 0;
    int sad_thr = 2048;
    int sad_min_val = 2;
    int sad_max_val = 30;
    const char *src1_path = NULL;
    const char *src2_path = NULL;
    const char *dst_sad_path = NULL;
    const char *dst_thr_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_sad_thread_arg_t *thread_args = NULL;

    if (argc == 2 && atoi(argv[1]) == -1) {
        print_usage(argv[0]);
        return 0;
    }

    if (argc > 1) thread_num = atoi(argv[1]);
    if (argc > 2) loop_num = atoi(argv[2]);
    if (argc > 3) use_real_img = atoi(argv[3]);
    if (argc > 4 && !is_null_arg(argv[4])) {
        width = atoi(argv[4]);
        width_given = 1;
    }
    if (argc > 5 && !is_null_arg(argv[5])) {
        height = atoi(argv[5]);
        height_given = 1;
    }

    if (argc > 6 && !is_null_arg(argv[6])) src1_path = argv[6];
    if (argc > 7 && !is_null_arg(argv[7])) src2_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) dst_sad_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) dst_thr_path = argv[9];
    if (argc > 10 && !is_null_arg(argv[10])) sad_outctrl = atoi(argv[10]);
    if (argc > 11 && !is_null_arg(argv[11])) datatype = atoi(argv[11]);
    if (argc > 12 && !is_null_arg(argv[12])) sad_thr = atoi(argv[12]);
    if (argc > 13 && !is_null_arg(argv[13])) sad_min_val = atoi(argv[13]);
    if (argc > 14 && !is_null_arg(argv[14])) sad_max_val = atoi(argv[14]);
    if (argc > 15) quiet = atoi(argv[15]) != 0;
    if (argc > 16) dev_id = atoi(argv[16]);
    if (argc > 17 && !is_null_arg(argv[17])) sad_mode = atoi(argv[17]);

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (sad_mode < 0 || sad_mode > 2) {
        printf("sad_mode must be in [0,2]\n");
        return -1;
    }
    if (sad_outctrl < 0 || sad_outctrl > 2) {
        printf("sad_outctrl must be in [0,2]\n");
        return -1;
    }
    if (datatype < 0 || datatype > 1) {
        printf("datatype must be 0(U16) or 1(U8)\n");
        return -1;
    }
    if (sad_min_val < 0 || sad_min_val > 255 || sad_max_val < 0 || sad_max_val > 255) {
        printf("sad_min/sad_max must be in [0,255]\n");
        return -1;
    }

    if (!use_real_img && !(width_given && height_given)) {
        width = 0;
        height = 0;
    }
    if (use_real_img && (!src1_path || !src2_path)) {
        printf("use_real_img requires src1/src2 paths\n");
        return -1;
    }

    {
        int blk = sad_blk_size(sad_mode);
        if (width_given && width % blk != 0) {
            printf("width must be multiple of block size %d for sad_mode=%d\n", blk, sad_mode);
            return -1;
        }
        if (height_given && height % blk != 0) {
            printf("height must be multiple of block size %d for sad_mode=%d\n", blk, sad_mode);
            return -1;
        }
    }

    bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
    if (bm_ret != BM_SUCCESS) {
        printf("Create bm handle failed. ret = %d\n", bm_ret);
        return -1;
    }

    threads = (pthread_t *)calloc((size_t)thread_num, sizeof(pthread_t));
    thread_args = (ive_sad_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_sad_thread_arg_t));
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
        thread_args[i].sad_mode = sad_mode;
        thread_args[i].sad_outctrl = sad_outctrl;
        thread_args[i].datatype = datatype;
        thread_args[i].sad_thr = sad_thr;
        thread_args[i].sad_min_val = sad_min_val;
        thread_args[i].sad_max_val = sad_max_val;
        thread_args[i].src1_path = src1_path;
        thread_args[i].src2_path = src2_path;
        thread_args[i].dst_sad_path = dst_sad_path;
        thread_args[i].dst_thr_path = dst_thr_path;

        if (pthread_create(&threads[i], NULL, ive_sad_thread, &thread_args[i]) != 0) {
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
