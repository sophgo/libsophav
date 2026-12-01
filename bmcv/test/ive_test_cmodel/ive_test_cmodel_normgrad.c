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

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int enmode;
    int thrsize;
    const char *src_path;
    const char *dst_path;
} ive_normgrad_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

/* 5x5 mask */
static signed char g_mask_5x5[25] = {
    0, 0, 0, 0, 0,
    0, -1, 0, 1, 0,
    0, -2, 0, 2, 0,
    0, -1, 0, 1, 0,
    0, 0, 0, 0, 0
};

/* 3x3 mask embedded in 5x5 */
static signed char g_mask_3x3[25] = {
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
    printf("%s thread_num loop_num use_real_img width height enmode thrsize src dst [quiet] [dev_id]\n", prog_name);
    printf("enmode: 0=HOR_AND_VER, 1=HOR, 2=VER, 3=COMBINE\n");
    printf("thrsize: 0=3x3, 1=5x5\n");
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 0 0 NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 3 1 ive_data/00_352x288_y.yuv out/ive_normgrad_res.bin 0 0\n", prog_name);
}

static int read_file(const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "rb");
    if (fp == NULL) {
        printf("failed to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_bytes = (int)fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_bytes) {
            printf("failed to read file %s, expected %d bytes, but read %d bytes\n", file_path, expected, row_bytes);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_file(const char *file_path, const void *buffer, size_t size)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("failed to open file %s\n", file_path);
        return -1;
    }
    size_t written = fwrite(buffer, 1, size, fp);
    fclose(fp);
    if (written != size) {
        printf("failed to write file %s, expected %zu bytes, but wrote %zu bytes\n", file_path, size, written);
        return -1;
    }
    return 0;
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

static bmcv_ive_normgrad_outmode to_hw_mode(int enmode)
{
    switch (enmode) {
    case 1:
        return BM_IVE_NORM_GRAD_OUT_HOR;
    case 2:
        return BM_IVE_NORM_GRAD_OUT_VER;
    case 3:
        return BM_IVE_NORM_GRAD_OUT_COMBINE;
    default:
        return BM_IVE_NORM_GRAD_OUT_HOR_AND_VER;
    }
}

static IVE_NORM_GRAD_OUT_CTRL_E to_cpu_mode(int enmode)
{
    switch (enmode) {
    case 1:
        return IVE_NORM_GRAD_OUT_CTRL_HOR;
    case 2:
        return IVE_NORM_GRAD_OUT_CTRL_VER;
    case 3:
        return IVE_NORM_GRAD_OUT_CTRL_COMBINE;
    default:
        return IVE_NORM_GRAD_OUT_CTRL_HOR_AND_VER;
    }
}

static int need_h(int enmode)
{
    return (enmode == 0 || enmode == 1);
}

static int need_v(int enmode)
{
    return (enmode == 0 || enmode == 2);
}

static int need_hv(int enmode)
{
    return (enmode == 3);
}

static int ive_normgrad_hw(uint8_t *src,
                           int8_t *dst_h,
                           int8_t *dst_v,
                           uint16_t *dst_hv,
                           int width,
                           int height,
                           int enmode,
                           int thrsize)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware normgrad.\n");
        return -1;
    }

    bm_image src_img;
    bm_image dst_h_img;
    bm_image dst_v_img;
    bm_image dst_hv_img;
    bm_image *p_dst_h = NULL;
    bm_image *p_dst_v = NULL;
    bm_image *p_dst_hv = NULL;

    bmcv_ive_normgrad_ctrl attr;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int dst_h_created = 0;
    int dst_v_created = 0;
    int dst_hv_created = 0;

    memset(&attr, 0, sizeof(attr));
    attr.u8_norm = 8;
    attr.en_mode = to_hw_mode(enmode);
    memcpy(attr.as8_mask, thrsize ? g_mask_5x5 : g_mask_3x3, sizeof(attr.as8_mask));

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    if (need_h(enmode)) {
        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, &dst_h_img, NULL);
        if (status != BM_SUCCESS) {
            printf("bm_image_create dst_h failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
        dst_h_created = 1;
        p_dst_h = &dst_h_img;
    }

    if (need_v(enmode)) {
        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, &dst_v_img, NULL);
        if (status != BM_SUCCESS) {
            printf("bm_image_create dst_v failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
        dst_v_created = 1;
        p_dst_v = &dst_v_img;
    }

    if (need_hv(enmode)) {
        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, &dst_hv_img, NULL);
        if (status != BM_SUCCESS) {
            printf("bm_image_create dst_hv failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
        dst_hv_created = 1;
        p_dst_hv = &dst_hv_img;
    }

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (dst_h_created) {
        status = bm_image_alloc_dev_mem(dst_h_img, BMCV_HEAP1_ID);
        if (status != BM_SUCCESS) {
            printf("bm_image_alloc_dev_mem dst_h failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (dst_v_created) {
        status = bm_image_alloc_dev_mem(dst_v_img, BMCV_HEAP1_ID);
        if (status != BM_SUCCESS) {
            printf("bm_image_alloc_dev_mem dst_v failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (dst_hv_created) {
        status = bm_image_alloc_dev_mem(dst_hv_img, BMCV_HEAP1_ID);
        if (status != BM_SUCCESS) {
            printf("bm_image_alloc_dev_mem dst_hv failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    {
        void *src_planes[1] = { src };
        status = bm_image_copy_host_to_device(src_img, src_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    status = bmcv_ive_norm_grad(g_bm_handle, &src_img, p_dst_h, p_dst_v, p_dst_hv, attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_norm_grad failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (dst_h_created) {
        void *dst_h_planes[1] = { dst_h };
        status = bm_image_copy_device_to_host(dst_h_img, dst_h_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_h failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (dst_v_created) {
        void *dst_v_planes[1] = { dst_v };
        status = bm_image_copy_device_to_host(dst_v_img, dst_v_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_v failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (dst_hv_created) {
        void *dst_hv_planes[1] = { dst_hv };
        status = bm_image_copy_device_to_host(dst_hv_img, dst_hv_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_hv failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (dst_hv_created)
        bm_image_destroy(&dst_hv_img);
    if (dst_v_created)
        bm_image_destroy(&dst_v_img);
    if (dst_h_created)
        bm_image_destroy(&dst_h_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static int ive_normgrad_cpu(uint8_t *src,
                            int8_t *dst_h,
                            int8_t *dst_v,
                            uint16_t *dst_hv,
                            int width,
                            int height,
                            int enmode,
                            int thrsize)
{
    int ret = CVI_CPU_NormGrad(
        src, (uint16_t)width,
        dst_h, (uint16_t)width,
        dst_v, (uint16_t)width,
        (int8_t *)dst_hv, (uint16_t)width,
        (int8_t *)(thrsize ? g_mask_5x5 : g_mask_3x3),
        (uint16_t)width, (uint16_t)height,
        8, to_cpu_mode(enmode));

    if (ret == CVI_SUCCESS || ret == height)
        return 0;

    printf("CVI_CPU_NormGrad failed, ret = %d\n", ret);
    return ret;
}

static int cmp_file_s8(const int8_t *got, const int8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const int8_t *row_got = got + y * stride;
        const int8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: (y=%d, x=%d) exp=%d got=%d\n", y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }

    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

static int cmp_file_u16(const uint16_t *got, const uint16_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint16_t *row_got = got + y * stride;
        const uint16_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: (y=%d, x=%d) exp=%u got=%u\n", y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }

    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

static int run_ive_normgrad_case(const ive_normgrad_thread_arg_t *cfg,
                                 int width,
                                 int height,
                                 unsigned int *seed)
{
    int src_stride = width;
    int s8_stride = width;
    int u16_stride = width;
    size_t src_size = (size_t)src_stride * (size_t)height;
    size_t s8_size = (size_t)s8_stride * (size_t)height;
    size_t u16_size = (size_t)u16_stride * (size_t)height * sizeof(uint16_t);

    uint8_t *src = (uint8_t *)malloc(src_size);
    int8_t *dst_h_hw = (int8_t *)malloc(s8_size);
    int8_t *dst_v_hw = (int8_t *)malloc(s8_size);
    uint16_t *dst_hv_hw = (uint16_t *)malloc(u16_size);
    int8_t *dst_h_cpu = (int8_t *)malloc(s8_size);
    int8_t *dst_v_cpu = (int8_t *)malloc(s8_size);
    uint16_t *dst_hv_cpu = (uint16_t *)malloc(u16_size);

    if (!src || !dst_h_hw || !dst_v_hw || !dst_hv_hw || !dst_h_cpu || !dst_v_cpu || !dst_hv_cpu) {
        printf("malloc failed\n");
        free(src);
        free(dst_h_hw);
        free(dst_v_hw);
        free(dst_hv_hw);
        free(dst_h_cpu);
        free(dst_v_cpu);
        free(dst_hv_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src);
            free(dst_h_hw);
            free(dst_v_hw);
            free(dst_hv_hw);
            free(dst_h_cpu);
            free(dst_v_cpu);
            free(dst_hv_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src, width, height, src_stride, 1) != 0) {
            free(src);
            free(dst_h_hw);
            free(dst_v_hw);
            free(dst_hv_hw);
            free(dst_h_cpu);
            free(dst_v_cpu);
            free(dst_hv_cpu);
            return -1;
        }
    } else {
        fill_random_u8(src, width, height, src_stride, seed);
    }

    memset(dst_h_hw, 0, s8_size);
    memset(dst_v_hw, 0, s8_size);
    memset(dst_hv_hw, 0, u16_size);
    memset(dst_h_cpu, 0, s8_size);
    memset(dst_v_cpu, 0, s8_size);
    memset(dst_hv_cpu, 0, u16_size);

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_normgrad_hw(src, dst_h_hw, dst_v_hw, dst_hv_hw, width, height, cfg->enmode, cfg->thrsize);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE normgrad hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_h_hw);
        free(dst_v_hw);
        free(dst_hv_hw);
        free(dst_h_cpu);
        free(dst_v_cpu);
        free(dst_hv_cpu);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_normgrad_cpu(src, dst_h_cpu, dst_v_cpu, dst_hv_cpu, width, height, cfg->enmode, cfg->thrsize);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE normgrad cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_h_hw);
        free(dst_v_hw);
        free(dst_hv_hw);
        free(dst_h_cpu);
        free(dst_v_cpu);
        free(dst_hv_cpu);
        return -1;
    }

    int cmp_ret = 0;
    if (need_h(cfg->enmode))
        cmp_ret |= cmp_file_s8(dst_h_hw, dst_h_cpu, width, height, s8_stride);
    if (need_v(cfg->enmode))
        cmp_ret |= cmp_file_s8(dst_v_hw, dst_v_cpu, width, height, s8_stride);
    if (need_hv(cfg->enmode))
        cmp_ret |= cmp_file_u16(dst_hv_hw, dst_hv_cpu, width, height, u16_stride);

    if (cmp_ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            if (need_h(cfg->enmode))
                write_file(cfg->dst_path, dst_h_hw, s8_size);
            else if (need_v(cfg->enmode))
                write_file(cfg->dst_path, dst_v_hw, s8_size);
            else
                write_file(cfg->dst_path, dst_hv_hw, u16_size);
        }
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src);
    free(dst_h_hw);
    free(dst_v_hw);
    free(dst_hv_hw);
    free(dst_h_cpu);
    free(dst_v_cpu);
    free(dst_hv_cpu);
    return (cmp_ret == 0) ? 0 : -1;
}

static void *ive_normgrad_thread(void *args)
{
    ive_normgrad_thread_arg_t *cfg = (ive_normgrad_thread_arg_t *)args;
    ive_normgrad_thread_arg_t local_cfg = *cfg;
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
                ++done_cases;
                if (run_ive_normgrad_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n",
                           cur_width, cur_height, done_cases);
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
                           done_cases, total_cases, progress, cur_width, cur_height, elapsed_s, eta_s);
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

    for (int i = 0; i < local_cfg.loop_num; i++) {
        int cur_width = local_cfg.width;
        int cur_height = local_cfg.height;

        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        printf("format = U8C1, width: %d , height: %d, enmode: %d, thrsize: %d\n",
               cur_width, cur_height, local_cfg.enmode, local_cfg.thrsize);

        if (run_ive_normgrad_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_normgrad FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_normgrad PASSED!------\n");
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
    int enmode = 0;
    int thrsize = 0;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_normgrad_thread_arg_t *thread_args = NULL;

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
    if (argc > 8 && !is_null_arg(argv[8])) thrsize = atoi(argv[8]);
    if (argc > 9) quiet = atoi(argv[9]) != 0;
    if (argc > 10) dev_id = atoi(argv[10]);
    if (argc > 11 && !is_null_arg(argv[11])) enmode = atoi(argv[11]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (enmode < 0 || enmode > 3) {
        printf("enmode must be 0, 1, 2 or 3\n");
        return -1;
    }
    if (thrsize < 0 || thrsize > 1) {
        printf("thrsize must be 0(3x3) or 1(5x5)\n");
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
    thread_args = (ive_normgrad_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_normgrad_thread_arg_t));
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
        thread_args[i].thrsize = thrsize;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_normgrad_thread, &thread_args[i]) != 0) {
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
