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
    int thrvalue;
    const char *src_path;
    const char *dst_path;
} ive_magandang_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

/* 5x5 */
static signed char g_mask_5x5[25] = {
    -1, -2, 0, 2, 1,
    -4, -8, 0, 8, 4,
    -6, -12, 0, 12, 6,
    -4, -8, 0, 8, 4,
    -1, -2, 0, 2, 1
};

/* 3x3 in 5x5 */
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
    printf("%s thread_num loop_num use_real_img width height enmode thrsize thrvalue src dst [quiet] [dev_id]\n", prog_name);
    printf("enmode: 0=MAG, 1=MAG_AND_ANG\n");
    printf("thrsize: 0=3x3, 1=5x5\n");
    printf("thrvalue: uint16 threshold for magnitude\n");
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 1 0 0 NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 1 1 0 ive_data/00_352x288_y.yuv out/ive_magandang_res.bin 0 0\n", prog_name);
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

static bmcv_ive_mag_and_ang_outctrl to_hw_mode(int enmode)
{
    return enmode ? BM_IVE_MAG_AND_ANG_OUT_ALL : BM_IVE_MAG_AND_ANG_OUT_MAG;
}

static IVE_MAG_AND_ANG_OUT_CTRL_E to_cpu_mode(int enmode)
{
    return enmode ? IVE_MAG_AND_ANG_OUT_CTRL_MAG_AND_ANG : IVE_MAG_AND_ANG_OUT_CTRL_MAG;
}

static int need_ang(int enmode)
{
    return enmode == 1;
}

static int ive_magandang_hw(uint8_t *src,
                            uint16_t *dst_mag,
                            uint8_t *dst_ang,
                            int width,
                            int height,
                            int enmode,
                            int thrsize,
                            int thrvalue)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware magandang.\n");
        return -1;
    }

    bm_image src_img;
    bm_image dst_mag_img;
    bm_image dst_ang_img;
    bm_image *p_dst_ang = NULL;

    bmcv_ive_mag_and_ang_ctrl attr;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int mag_created = 0;
    int ang_created = 0;

    memset(&attr, 0, sizeof(attr));
    attr.en_out_ctrl = to_hw_mode(enmode);
    attr.u16_thr = (uint16_t)thrvalue;
    memcpy(attr.as8_mask, thrsize ? g_mask_5x5 : g_mask_3x3, sizeof(attr.as8_mask));

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, &dst_mag_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst_mag failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    mag_created = 1;

    if (need_ang(enmode)) {
        status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_ang_img, NULL);
        if (status != BM_SUCCESS) {
            printf("bm_image_create dst_ang failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
        ang_created = 1;
        p_dst_ang = &dst_ang_img;
    }

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_mag_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_mag failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (ang_created) {
        status = bm_image_alloc_dev_mem(dst_ang_img, BMCV_HEAP1_ID);
        if (status != BM_SUCCESS) {
            printf("bm_image_alloc_dev_mem dst_ang failed, status=%d\n", status);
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

    status = bmcv_ive_mag_and_ang(g_bm_handle, &src_img, &dst_mag_img, p_dst_ang, attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_mag_and_ang failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *mag_planes[1] = { dst_mag };
        status = bm_image_copy_device_to_host(dst_mag_img, mag_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_mag failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    if (ang_created) {
        void *ang_planes[1] = { dst_ang };
        status = bm_image_copy_device_to_host(dst_ang_img, ang_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_ang failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (ang_created)
        bm_image_destroy(&dst_ang_img);
    if (mag_created)
        bm_image_destroy(&dst_mag_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static int ive_magandang_cpu(uint8_t *src,
                             uint16_t *dst_mag,
                             uint8_t *dst_ang,
                             int width,
                             int height,
                             int enmode,
                             int thrsize,
                             int thrvalue)
{
#ifdef MEDIA_V3
    /* MEDIA_V3: expand 5x5 mask to 9x9 (centered) for cmodel's 9x9 window.
     * static to avoid use-after-scope. */
    static signed char mask_9x9[81];
    const signed char *src_mask = thrsize ? g_mask_5x5 : g_mask_3x3;
    memset(mask_9x9, 0, sizeof(mask_9x9));
    for (int ky = 0; ky < 5; ++ky)
        for (int kx = 0; kx < 5; ++kx)
            mask_9x9[(ky + 2) * 9 + (kx + 2)] = src_mask[ky * 5 + kx];
    int8_t *mask = mask_9x9;
#else
    int8_t *mask = (int8_t *)(thrsize ? g_mask_5x5 : g_mask_3x3);
#endif

    int ret = CVI_CPU_MagAndAng_Top(
        src, (uint16_t)width,
        dst_mag, (uint16_t)width,
        dst_ang, (uint16_t)width,
        (uint16_t)width, (uint16_t)height,
        mask,
        (uint16_t)thrvalue,
        to_cpu_mode(enmode));

    if (ret == CVI_SUCCESS || ret == 0)
        return 0;

    printf("CVI_CPU_MagAndAng_Top failed, ret = %d\n", ret);
    return ret;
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

static int cmp_ang_u8_equivalent(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            uint8_t g = (uint8_t)(row_got[x] & 0x7);
            uint8_t e = (uint8_t)(row_exp[x] & 0x7);
            uint8_t e_rev = (uint8_t)((8 - e) & 0x7);
            if (g != e && g != e_rev) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: (y=%d, x=%d) exp=%u got=%u (exp_rev=%u)\n", y, x, row_exp[x], row_got[x], e_rev);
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

static int run_ive_magandang_case(const ive_magandang_thread_arg_t *cfg,
                                  int width,
                                  int height,
                                  unsigned int *seed)
{
    int src_stride = width;
    int mag_stride = width;
    int ang_stride = width;

    size_t src_size = (size_t)src_stride * (size_t)height;
    size_t mag_size = (size_t)mag_stride * (size_t)height * sizeof(uint16_t);
    size_t ang_size = (size_t)ang_stride * (size_t)height;

    uint8_t *src = (uint8_t *)malloc(src_size);
    uint16_t *dst_mag_hw = (uint16_t *)malloc(mag_size);
    uint8_t *dst_ang_hw = (uint8_t *)malloc(ang_size);
    uint16_t *dst_mag_cpu = (uint16_t *)malloc(mag_size);
    uint8_t *dst_ang_cpu = (uint8_t *)malloc(ang_size);

    if (!src || !dst_mag_hw || !dst_ang_hw || !dst_mag_cpu || !dst_ang_cpu) {
        printf("malloc failed\n");
        free(src);
        free(dst_mag_hw);
        free(dst_ang_hw);
        free(dst_mag_cpu);
        free(dst_ang_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src);
            free(dst_mag_hw);
            free(dst_ang_hw);
            free(dst_mag_cpu);
            free(dst_ang_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src, width, height, src_stride, 1) != 0) {
            free(src);
            free(dst_mag_hw);
            free(dst_ang_hw);
            free(dst_mag_cpu);
            free(dst_ang_cpu);
            return -1;
        }
    } else {
        fill_random_u8(src, width, height, src_stride, seed);
    }

    memset(dst_mag_hw, 0, mag_size);
    memset(dst_ang_hw, 0, ang_size);
    memset(dst_mag_cpu, 0, mag_size);
    memset(dst_ang_cpu, 0, ang_size);

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_magandang_hw(src, dst_mag_hw, dst_ang_hw, width, height, cfg->enmode, cfg->thrsize, cfg->thrvalue);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE magandang hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_mag_hw);
        free(dst_ang_hw);
        free(dst_mag_cpu);
        free(dst_ang_cpu);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_magandang_cpu(src, dst_mag_cpu, cfg->enmode ? dst_ang_cpu : NULL,
                            width, height, cfg->enmode, cfg->thrsize, cfg->thrvalue);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE magandang cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_mag_hw);
        free(dst_ang_hw);
        free(dst_mag_cpu);
        free(dst_ang_cpu);
        return -1;
    }

    int cmp_ret = 0;
    cmp_ret |= cmp_file_u16(dst_mag_hw, dst_mag_cpu, width, height, mag_stride);
    if (need_ang(cfg->enmode))
        cmp_ret |= cmp_ang_u8_equivalent(dst_ang_hw, dst_ang_cpu, width, height, ang_stride);

    if (cmp_ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            if (need_ang(cfg->enmode)) {
                write_file(cfg->dst_path, dst_mag_hw, mag_size);
            } else {
                write_file(cfg->dst_path, dst_mag_hw, mag_size);
            }
        }
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src);
    free(dst_mag_hw);
    free(dst_ang_hw);
    free(dst_mag_cpu);
    free(dst_ang_cpu);
    return (cmp_ret == 0) ? 0 : -1;
}

static void *ive_magandang_thread(void *args)
{
    ive_magandang_thread_arg_t *cfg = (ive_magandang_thread_arg_t *)args;
    ive_magandang_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    for (int i = 0; i < local_cfg.loop_num; i++) {
        int cur_width = local_cfg.width;
        int cur_height = local_cfg.height;

        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        printf("format = U8C1, width: %d , height: %d, enmode: %d, thrsize: %d, thrvalue: %d\n",
               cur_width, cur_height, local_cfg.enmode, local_cfg.thrsize, local_cfg.thrvalue);

        if (run_ive_magandang_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_magandang FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_magandang PASSED!------\n");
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
    int width = 3840;
    int height = 2160;
    int enmode = 1;
    int thrsize = 0;
    int thrvalue = 0;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_magandang_thread_arg_t *thread_args = NULL;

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
    if (argc > 9 && !is_null_arg(argv[9])) thrvalue = atoi(argv[9]);
    if (argc > 10) quiet = atoi(argv[10]) != 0;
    if (argc > 11) dev_id = atoi(argv[11]);
    if (argc > 12 && !is_null_arg(argv[12])) enmode = atoi(argv[12]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (enmode < 0 || enmode > 1) {
        printf("enmode must be 0(MAG) or 1(MAG_AND_ANG)\n");
        return -1;
    }
    if (thrsize < 0 || thrsize > 1) {
        printf("thrsize must be 0(3x3) or 1(5x5)\n");
        return -1;
    }
    if (thrvalue < 0 || thrvalue > 65535) {
        printf("thrvalue must be 0~65535\n");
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
    thread_args = (ive_magandang_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_magandang_thread_arg_t));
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
        thread_args[i].thrvalue = thrvalue;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_magandang_thread, &thread_args[i]) != 0) {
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
