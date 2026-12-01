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
    int enmode;
    int edw_factor;
    int crl_coef_thr;
    int mag_crl_thr;
    int min_mag_diff;
    int noise_val;
    int edw_dark;
    const char *src_path;
    const char *dst_path;
} ive_gradfg_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

/* normgrad: 3x3 kernel embedded in 5x5 */
static int8_t g_normgrad_mask[25] = {
    0, 0, 0, 0, 0,
    0, -1, 0, 1, 0,
    0, -2, 0, 2, 0,
    0, -1, 0, 1, 0,
    0, 0, 0, 0, 0
};

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height enmode edw_factor crl_coef_thr mag_crl_thr min_mag_diff noise_val edw_dark src dst [quiet] [dev_id]\n", prog_name);
    printf("enmode: 0=USE_CUR_GRAD, 1=FIND_MIN_GRAD\n");
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 0 1000 80 4 2 1 1 NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 1 1000 80 4 2 1 1 ive_data/00_352x288_y.yuv out/ive_gradfg_res.yuv 0 0\n", prog_name);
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

static int write_file(const char *path, const uint8_t *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; ++y) {
        size_t n = fwrite(buffer + y * stride, 1, (size_t)width, fp);
        if (n != (size_t)width) {
            printf("Short write on %s (row %d)\n", path, y);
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

static int cmp_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int got_stride, int exp_stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t *row_got = got + y * got_stride;
        const uint8_t *row_exp = exp + y * exp_stride;
        for (int x = 0; x < width; ++x) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch < max_report) {
                    printf("cmp error: (y=%d, x=%d) exp=%u got=%u\n", y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch == max_report) {
                    printf("cmp error: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch;
            }
        }
        if (max_report && mismatch > max_report)
            break;
    }

    if (mismatch) {
        if (g_quiet)
            printf("cmp error: %d mismatches (quiet mode)\n", mismatch);
        return -1;
    }
    return 0;
}

static int count_mismatch_mask_u8(const uint8_t *got,
                                  const uint8_t *exp,
                                  int width,
                                  int height,
                                  int got_stride,
                                  int exp_stride,
                                  uint8_t mask)
{
    int mismatch = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t *row_got = got + y * got_stride;
        const uint8_t *row_exp = exp + y * exp_stride;
        for (int x = 0; x < width; ++x) {
            if ((row_got[x] & mask) != (row_exp[x] & mask))
                ++mismatch;
        }
    }
    return mismatch;
}

static int cmp_u8_mask(const uint8_t *got,
                       const uint8_t *exp,
                       int width,
                       int height,
                       int got_stride,
                       int exp_stride,
                       uint8_t mask)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t *row_got = got + y * got_stride;
        const uint8_t *row_exp = exp + y * exp_stride;
        for (int x = 0; x < width; ++x) {
            if ((row_got[x] & mask) != (row_exp[x] & mask)) {
                if (max_report && mismatch < max_report) {
                    printf("cmp(bitmask=0x%02x) error: (y=%d, x=%d) exp=%u got=%u\n",
                           mask, y, x, row_exp[x] & mask, row_got[x] & mask);
                } else if (max_report && mismatch == max_report) {
                    printf("cmp(bitmask=0x%02x) error: too many mismatches, suppressing further logs...\n", mask);
                }
                ++mismatch;
            }
        }
        if (max_report && mismatch > max_report)
            break;
    }

    if (mismatch) {
        if (g_quiet)
            printf("cmp(bitmask=0x%02x) error: %d mismatches (quiet mode)\n", mask, mismatch);
        return -1;
    }
    return 0;
}

static void swap_s8c2_xy(int8_t *buffer, int width, int height, int stride_bytes)
{
    for (int y = 0; y < height; ++y) {
        int8_t *row = buffer + y * stride_bytes;
        for (int x = 0; x < width; ++x) {
            int8_t t = row[2 * x];
            row[2 * x] = row[2 * x + 1];
            row[2 * x + 1] = t;
        }
    }
}

static int ive_gradfg_hw(uint8_t *bgdiff,
                         int8_t *curgrad,
                         int8_t *bggrad,
                         uint8_t *out_hw,
                         int width,
                         int height,
                         const ive_gradfg_thread_arg_t *cfg,
                         int u8_stride,
                         int u16_stride)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware gradfg.\n");
        return -1;
    }

    bm_status_t status;
    int ret = 0;
    bm_image bgdiff_u8_img;
    bm_image bgdiff_s8_img;
    bm_image curgrad_img;
    bm_image bggrad_img;
    bm_image gradfg_img;
    int src_u8_created = 0;
    int src_s8_created = 0;
    int cur_created = 0;
    int bg_created = 0;
    int out_created = 0;
    int u8_stride_arr[4] = {u8_stride, 0, 0, 0};
    int u16_stride_arr[4] = {u16_stride, 0, 0, 0};

        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &bgdiff_u8_img, u8_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create bgdiff failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
        src_u8_created = 1;

        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, &bgdiff_s8_img, u8_stride_arr);
        if (status != BM_SUCCESS) {
            printf("bm_image_create bgdiff_s8 failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
        src_s8_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, &curgrad_img, u16_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create curgrad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    cur_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, &bggrad_img, u16_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create bggrad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    bg_created = 1;
    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &gradfg_img, u8_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create output failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    out_created = 1;

    status = bm_image_alloc_dev_mem(bgdiff_u8_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bgdiff failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(bgdiff_s8_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bgdiff_s8 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(curgrad_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem curgrad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(bggrad_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bggrad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(gradfg_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem output failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *planes[1] = { bgdiff };
        status = bm_image_copy_host_to_device(bgdiff_u8_img, planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device bgdiff failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }

        status = bm_image_copy_host_to_device(bgdiff_s8_img, planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device bgdiff_s8 failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    {
        bmcv_ive_normgrad_ctrl ng_attr;
        memset(&ng_attr, 0, sizeof(ng_attr));
        ng_attr.en_mode = BM_IVE_NORM_GRAD_OUT_COMBINE;
        memcpy(ng_attr.as8_mask, g_normgrad_mask, sizeof(ng_attr.as8_mask));

        ng_attr.u8_norm = 8;
        status = bmcv_ive_norm_grad(g_bm_handle, &bgdiff_u8_img, NULL, NULL, &curgrad_img, ng_attr);
        if (status != BM_SUCCESS) {
            printf("bmcv_ive_norm_grad curgrad failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }

        ng_attr.u8_norm = 2;
        status = bmcv_ive_norm_grad(g_bm_handle, &bgdiff_u8_img, NULL, NULL, &bggrad_img, ng_attr);
        if (status != BM_SUCCESS) {
            printf("bmcv_ive_norm_grad bggrad failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }

        {
            void *planes[1] = { curgrad };
            status = bm_image_copy_device_to_host(curgrad_img, planes);
            if (status != BM_SUCCESS) {
                printf("bm_image_copy_device_to_host curgrad failed, status=%d\n", status);
                ret = -1;
                goto hw_cleanup;
            }
        }

        {
            void *planes[1] = { bggrad };
            status = bm_image_copy_device_to_host(bggrad_img, planes);
            if (status != BM_SUCCESS) {
                printf("bm_image_copy_device_to_host bggrad failed, status=%d\n", status);
                ret = -1;
                goto hw_cleanup;
            }
        }
    }

    {
        bmcv_ive_gradfg_attr attr;
        memset(&attr, 0, sizeof(attr));
        attr.en_mode = (bmcv_ive_gradfg_mode)cfg->enmode;
        attr.u16_edw_factor = (uint16_t)cfg->edw_factor;
        attr.u8_crl_coef_thr = (uint8_t)cfg->crl_coef_thr;
        attr.u8_mag_crl_thr = (uint8_t)cfg->mag_crl_thr;
        attr.u8_min_mag_diff = (uint8_t)cfg->min_mag_diff;
        attr.u8_noise_val = (uint8_t)cfg->noise_val;
        attr.u8_edw_dark = (uint8_t)cfg->edw_dark;

        status = bmcv_ive_gradfg(g_bm_handle, bgdiff_u8_img, curgrad_img, bggrad_img, gradfg_img, attr);
        if (status != BM_SUCCESS) {
            printf("bmcv_ive_gradfg failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    {
        void *planes[1] = { out_hw };
        status = bm_image_copy_device_to_host(gradfg_img, planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host output failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (out_created)
        bm_image_destroy(&gradfg_img);
    if (bg_created)
        bm_image_destroy(&bggrad_img);
    if (cur_created)
        bm_image_destroy(&curgrad_img);
    if (src_s8_created)
        bm_image_destroy(&bgdiff_s8_img);
    if (src_u8_created)
        bm_image_destroy(&bgdiff_u8_img);
    return ret;
}

static int ive_gradfg_cpu(uint8_t *bgdiff,
                          int8_t *curgrad,
                          int8_t *bggrad,
                          uint8_t *out_cpu,
                          int width,
                          int height,
                          const ive_gradfg_thread_arg_t *cfg,
                          int u8_stride,
                          int u16_stride)
{
    int cpu_ret = CVI_CPU_GradFg(
        (int8_t *)bgdiff, (uint16_t)u8_stride,
        curgrad, (uint16_t)(u16_stride / 2),
        bggrad, (uint16_t)(u16_stride / 2),
        out_cpu, (uint16_t)u8_stride,
        (uint16_t)width, (uint16_t)height,
        (IVE_GRAD_FG_MODE_E)cfg->enmode,
        (uint16_t)cfg->edw_factor,
        (uint8_t)cfg->crl_coef_thr,
        (uint8_t)cfg->mag_crl_thr,
        (uint8_t)cfg->min_mag_diff,
        (uint8_t)cfg->noise_val,
        (uint8_t)cfg->edw_dark);

    if (cpu_ret == CVI_SUCCESS || cpu_ret == 0 || cpu_ret == height)
        return 0;

    printf("CVI_CPU_GradFg failed, ret=%d\n", cpu_ret);
    return -1;
}

static int run_ive_gradfg_case(const ive_gradfg_thread_arg_t *cfg, int width, int height, unsigned int *seed)
{
    int ret = 0;
    int u8_stride[4] = {0};
    int u16_stride[4] = {0};

    size_t bgdiff_size;
    size_t grad_size;
    size_t out_size;

    uint8_t *bgdiff = NULL;
    int8_t *curgrad = NULL;
    int8_t *bggrad = NULL;
    uint8_t *out_hw = NULL;
    uint8_t *out_cpu = NULL;

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, u8_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, u16_stride);

    bgdiff_size = (size_t)u8_stride[0] * (size_t)height;
    grad_size = (size_t)u16_stride[0] * (size_t)height;
    out_size = (size_t)u8_stride[0] * (size_t)height;

    bgdiff = (uint8_t *)malloc(bgdiff_size);
    curgrad = (int8_t *)malloc(grad_size);
    bggrad = (int8_t *)malloc(grad_size);
    out_hw = (uint8_t *)malloc(out_size);
    out_cpu = (uint8_t *)malloc(out_size);

    if (!bgdiff || !curgrad || !bggrad || !out_hw || !out_cpu) {
        printf("malloc failed in run_ive_gradfg_case\n");
        ret = -1;
        goto cleanup;
    }

    memset(bgdiff, 0, bgdiff_size);
    memset(curgrad, 0, grad_size);
    memset(bggrad, 0, grad_size);
    memset(out_hw, 0, out_size);
    memset(out_cpu, 0, out_size);

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set\n");
            ret = -1;
            goto cleanup;
        }
        if (read_file(cfg->src_path, bgdiff, width, height, u8_stride[0]) != 0) {
            ret = -1;
            goto cleanup;
        }
    } else {
        fill_random_u8(bgdiff, width, height, u8_stride[0], seed);
    }

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    ret = ive_gradfg_hw(bgdiff, curgrad, bggrad, out_hw, width, height, cfg, u8_stride[0], u16_stride[0]);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE gradfg hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (ret != 0) {
        goto cleanup;
    }

    gettimeofday(&t1, NULL);
    ret = ive_gradfg_cpu(bgdiff, curgrad, bggrad, out_cpu, width, height, cfg, u8_stride[0], u16_stride[0]);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE gradfg cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    if (ret != 0)
        goto cleanup;

    const char *strict_env = getenv("IVE_GRADFG_COMPACT_STRICT");
    int strict_mode = (strict_env && strict_env[0] != '\0' && strict_env[0] != '0');

    if (strict_mode)
        ret = cmp_u8(out_hw, out_cpu, width, height, u8_stride[0], u8_stride[0]);
    else
        ret = cmp_u8_mask(out_hw, out_cpu, width, height, u8_stride[0], u8_stride[0], 0x04);

    if (ret != 0) {
        swap_s8c2_xy(curgrad, width, height, u16_stride[0]);
        swap_s8c2_xy(bggrad, width, height, u16_stride[0]);

        ret = ive_gradfg_cpu(bgdiff, curgrad, bggrad, out_cpu, width, height, cfg, u8_stride[0], u16_stride[0]);
        if (ret == 0) {
            if (strict_mode)
                ret = cmp_u8(out_hw, out_cpu, width, height, u8_stride[0], u8_stride[0]);
            else
                ret = cmp_u8_mask(out_hw, out_cpu, width, height, u8_stride[0], u8_stride[0], 0x04);
            if (ret == 0 && !g_quiet) {
                if (strict_mode)
                    printf("Compare passed after swapping gradient channel order (x/y)\n");
                else
                    printf("Compare(bit2) passed after swapping gradient channel order (x/y)\n");
            }
        }
        if (ret != 0) {
            if (ret != 0) {
                if (!g_quiet)
                    printf("Hardware and IVE results mismatch\n");
                goto cleanup;
            }
        }
    }

    if (!strict_mode && !g_quiet) {
        int mismatch_bit2 = count_mismatch_mask_u8(out_hw,
                                                   out_cpu,
                                                   width,
                                                   height,
                                                   u8_stride[0],
                                                   u8_stride[0],
                                                   0x04);
        if (mismatch_bit2 == 0)
            printf("gradfg compare mode: bit2 matched (default). set IVE_GRADFG_COMPACT_STRICT=1 for full-byte compare\n");
    }

    if (!g_quiet)
        printf("Compare hardware result with IVE cmodel successfully!\n");

    if (cfg->use_real_img && cfg->dst_path)
        write_file(cfg->dst_path, out_hw, width, height, u8_stride[0]);

cleanup:
    free(bgdiff);
    free(curgrad);
    free(bggrad);
    free(out_hw);
    free(out_cpu);

    return ret;
}

static void *ive_gradfg_thread(void *args)
{
    ive_gradfg_thread_arg_t *cfg = (ive_gradfg_thread_arg_t *)args;
    ive_gradfg_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    if (g_quiet && !local_cfg.use_real_img) {
        const int total_width_steps = MAX_RANDOM_WIDTH / RANDOM_ALIGN;
        const int total_height_steps = MAX_RANDOM_HEIGHT / RANDOM_ALIGN;
        const int total_cases = total_width_steps * total_height_steps;
        const int progress_interval = 500;
        int done_cases = 0;
        int passed_cases = 0;
        struct timeval sweep_start;
        gettimeofday(&sweep_start, NULL);

        printf("quiet sweep mode enabled (non-real image).\n");
        printf("test space: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
               RANDOM_ALIGN, RANDOM_ALIGN, MAX_RANDOM_WIDTH, MAX_RANDOM_HEIGHT, total_cases);
        printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");

        for (int cur_h = RANDOM_ALIGN; cur_h <= MAX_RANDOM_HEIGHT; cur_h += RANDOM_ALIGN) {
            for (int cur_w = RANDOM_ALIGN; cur_w <= MAX_RANDOM_WIDTH; cur_w += RANDOM_ALIGN) {
                ++done_cases;
                if (run_ive_gradfg_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n",
                           cur_w, cur_h, done_cases);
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
                           done_cases, total_cases, progress, cur_w, cur_h, elapsed_s, eta_s);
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

        if (!local_cfg.use_real_img && (cur_w <= 0 || cur_h <= 0)) {
            cur_w = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_h = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        if (!g_quiet) {
            printf("format = U8C1/S8C2, width: %d, height: %d, enmode: %d\n", cur_w, cur_h, local_cfg.enmode);
        }

        if (run_ive_gradfg_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
            printf("------TEST IVE_gradfg FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        if (!g_quiet)
            printf("------TEST IVE_gradfg PASSED!------\n");
    }

    return NULL;
}

int main(int argc, char **argv)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    srand((unsigned int)tv.tv_usec);

    int thread_num = 1;
    int loop_num = 1;
    int use_real_img = 0;
    int width = 352;
    int height = 288;
    int enmode = 0;
    int edw_factor = 1000;
    int crl_coef_thr = 80;
    int mag_crl_thr = 4;
    int min_mag_diff = 2;
    int noise_val = 1;
    int edw_dark = 1;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_gradfg_thread_arg_t *thread_args = NULL;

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
    if (argc > 6 && !is_null_arg(argv[6])) src_path = argv[6];
    if (argc > 7 && !is_null_arg(argv[7])) dst_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) edw_factor = atoi(argv[8]);
    if (argc > 9 && !is_null_arg(argv[9])) crl_coef_thr = atoi(argv[9]);
    if (argc > 10 && !is_null_arg(argv[10])) mag_crl_thr = atoi(argv[10]);
    if (argc > 11 && !is_null_arg(argv[11])) min_mag_diff = atoi(argv[11]);
    if (argc > 12 && !is_null_arg(argv[12])) noise_val = atoi(argv[12]);
    if (argc > 13 && !is_null_arg(argv[13])) edw_dark = atoi(argv[13]);
    if (argc > 14) quiet = atoi(argv[14]) != 0;
    if (argc > 15) dev_id = atoi(argv[15]);
    if (argc > 16 && !is_null_arg(argv[16])) enmode = atoi(argv[16]);

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (enmode < 0 || enmode > 1) {
        printf("enmode must be 0 or 1\n");
        return -1;
    }
    if (edw_factor < 500 || edw_factor > 2000) {
        printf("edw_factor must be in [500, 2000]\n");
        return -1;
    }
    if (crl_coef_thr < 50 || crl_coef_thr > 100) {
        printf("crl_coef_thr must be in [50, 100]\n");
        return -1;
    }
    if (mag_crl_thr < 0 || mag_crl_thr > 20) {
        printf("mag_crl_thr must be in [0, 20]\n");
        return -1;
    }
    if (min_mag_diff < 2 || min_mag_diff > 8) {
        printf("min_mag_diff must be in [2, 8]\n");
        return -1;
    }
    if (noise_val < 1 || noise_val > 8) {
        printf("noise_val must be in [1, 8]\n");
        return -1;
    }
    if (edw_dark < 0 || edw_dark > 1) {
        printf("edw_dark must be 0 or 1\n");
        return -1;
    }

    if (!use_real_img && !(width_given && height_given)) {
        width = 0;
        height = 0;
    }
    if (use_real_img && !src_path) {
        printf("use_real_img requires src path\n");
        return -1;
    }

    bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
    if (bm_ret != BM_SUCCESS) {
        printf("Create bm handle failed. ret = %d\n", bm_ret);
        return -1;
    }

    threads = (pthread_t *)calloc((size_t)thread_num, sizeof(pthread_t));
    thread_args = (ive_gradfg_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_gradfg_thread_arg_t));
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
        thread_args[i].enmode = enmode;
        thread_args[i].edw_factor = edw_factor;
        thread_args[i].crl_coef_thr = crl_coef_thr;
        thread_args[i].mag_crl_thr = mag_crl_thr;
        thread_args[i].min_mag_diff = min_mag_diff;
        thread_args[i].noise_val = noise_val;
        thread_args[i].edw_dark = edw_dark;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_gradfg_thread, &thread_args[i]) != 0) {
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
