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
#include "bmcv_a2_ive_ext.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    uint16_t u16_low_thr;
    uint16_t u16_high_thr;
    const char *src_path;
    const char *dst_path;
} ive_canny_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static signed char g_canny_mask[25] = {
    0, 0, 0, 0, 0,
    0, 1, 2, 1, 0,
    0, 2, 4, 2, 0,
    0, 1, 2, 1, 0,
    0, 0, 0, 0, 0
};

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height src dst low_thr high_thr [quiet] [dev_id]\n", prog_name);
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 NULL NULL 50 100\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/00_352x288_y.yuv out/ive_cannyhysedge_res.yuv 50 100 0 0\n", prog_name);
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

static int write_file(const char *file_path, const void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("failed to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        const uint8_t *row = (const uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_bytes = (int)fwrite(row, sizeof(uint8_t), expected, fp);
        if (expected != row_bytes) {
            printf("failed to write file %s, expected %d bytes, but wrote %d bytes\n", file_path, expected, row_bytes);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void fill_random(void *buffer, int width, int height, int stride, int per_pixel_bytes, unsigned int *seed)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        switch (per_pixel_bytes) {
        case 1: {
            uint8_t *row_base = (uint8_t *)row;
            for (int j = 0; j < width; j++) {
                row_base[j] = (uint8_t)(rand_r(seed) % 0xFF);
            }
            break;
        }
        case 2: {
            uint16_t *row_base = (uint16_t *)row;
            for (int j = 0; j < width; j++) {
                row_base[j] = (uint16_t)(rand_r(seed) % 0xFFFF);
            }
            break;
        }
        case 4: {
            uint32_t *row_base = (uint32_t *)row;
            for (int j = 0; j < width; j++) {
                row_base[j] = (uint32_t)(rand_r(seed));
            }
            break;
        }
        default:
            break;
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

static int ive_canny_hw(uint8_t *src,
                        uint8_t *dst,
                        int width,
                        int height,
                        uint16_t low_thr,
                        uint16_t high_thr,
                        signed char canny_mask[25])
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware cannyhysedge.\n");
        return -1;
    }

    bmcv_ive_canny_hys_edge_ctrl attr;
    memset(&attr, 0, sizeof(attr));
    attr.u16_low_thr = low_thr;
    attr.u16_high_thr = high_thr;
    memcpy(attr.as8_mask, canny_mask, sizeof(attr.as8_mask));

    const int stmem_len = width * height * 4 * (int)(sizeof(unsigned short) + sizeof(unsigned char));
    const int stack_len = width * height * (int)sizeof(bm_ive_point_u16) + (int)sizeof(bm_ive_canny_stack_size);

    bm_image src_img;
    bm_image edge_img;
    bm_device_mem_t stack_mem;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int edge_created = 0;
    int stmem_created = 0;
    int stack_created = 0;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &edge_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create edge failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    edge_created = 1;

    status = bm_image_alloc_dev_mem(edge_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem edge failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_malloc_device_byte(g_bm_handle, &attr.st_mem, stmem_len);
    if (status != BM_SUCCESS) {
        printf("bm_malloc_device_byte st_mem failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    stmem_created = 1;

    status = bm_malloc_device_byte(g_bm_handle, &stack_mem, stack_len);
    if (status != BM_SUCCESS) {
        printf("bm_malloc_device_byte stack failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    stack_created = 1;

    {
        void *src_planes[1] = { src };
        status = bm_image_copy_host_to_device(src_img, src_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    status = bm_ive_canny_hsy_edge(g_bm_handle, &src_img, &edge_img, &stack_mem, &attr);
    if (status != BM_SUCCESS) {
        printf("bm_ive_canny_hsy_edge failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *edge_planes[1] = { dst };
        status = bm_image_copy_device_to_host(edge_img, edge_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host edge failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (stack_created)
        bm_free_device(g_bm_handle, stack_mem);
    if (stmem_created)
        bm_free_device(g_bm_handle, attr.st_mem);
    if (edge_created)
        bm_image_destroy(&edge_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static int ive_canny_cpu(uint8_t *src,
                         uint8_t *dst,
                         int width,
                         int height,
                         uint16_t low_thr,
                         uint16_t high_thr,
                         signed char canny_mask[25])
{
    const int stride_u8 = width;
    const int stride_u16 = width;
    const size_t mag_size = (size_t)width * (size_t)height * sizeof(uint16_t);
    const size_t ang_size = (size_t)width * (size_t)height;
    const size_t edge_size = (size_t)width * (size_t)height;
    const size_t stack_size = (size_t)width * (size_t)height * 2U * sizeof(uint16_t);

    uint16_t *mag = (uint16_t *)malloc(mag_size);
    uint8_t *ang = (uint8_t *)malloc(ang_size);
    uint8_t *edge = (uint8_t *)malloc(edge_size);
    uint16_t *stack = (uint16_t *)malloc(stack_size);
    uint32_t stack_cnt = 0;

    if (!mag || !ang || !edge || !stack) {
        printf("malloc failed in ive_canny_cpu\n");
        free(mag);
        free(ang);
        free(edge);
        free(stack);
        return -1;
    }

    memset(mag, 0, mag_size);
    memset(ang, 0, ang_size);
    memset(edge, 0, edge_size);
    memset(stack, 0, stack_size);

#ifdef MEDIA_V3
    /* MEDIA_V3 cmodel CVI_CPU_Sobel runs 9x9 while the canny API/hardware
     * only carry a 5x5 mask. Zero-pad 5x5 into 9x9 centre
     * to avoid OOB reads and match the 5x5 hardware behaviour. */
    int8_t canny_mask_9x9[81];
    memset(canny_mask_9x9, 0, sizeof(canny_mask_9x9));
    for (int ky = 0; ky < 5; ++ky) {
        for (int kx = 0; kx < 5; ++kx) {
            canny_mask_9x9[(ky + 2) * 9 + (kx + 2)] = canny_mask[ky * 5 + kx];
        }
    }
#endif
    int ret = CVI_CPU_MagAndAng_Top(
        src, (uint16_t)stride_u8,
        mag, (uint16_t)stride_u16,
        ang, (uint16_t)stride_u8,
        (uint16_t)width, (uint16_t)height,
#ifdef MEDIA_V3
        (int8_t *)canny_mask_9x9, 0,
#else
        (int8_t *)canny_mask, 0,
#endif
        IVE_MAG_AND_ANG_OUT_CTRL_MAG_AND_ANG);

    if (ret != CVI_SUCCESS && ret != height) {
        printf("CVI_CPU_MagAndAng_Top failed, ret=%d\n", ret);
        free(mag);
        free(ang);
        free(edge);
        free(stack);
        return ret;
    }

    ret = CVI_CPU_CannyHysEdge(
        ang, (uint16_t)stride_u8,
        mag, (uint16_t)stride_u16,
        edge, (uint16_t)stride_u8,
        stack, &stack_cnt,
        low_thr, high_thr,
        (uint16_t)width, (uint16_t)height);

    if (ret != CVI_SUCCESS && ret != height) {
        printf("CVI_CPU_CannyHysEdge failed, ret=%d\n", ret);
        free(mag);
        free(ang);
        free(edge);
        free(stack);
        return ret;
    }

    memcpy(dst, edge, edge_size);

    free(mag);
    free(ang);
    free(edge);
    free(stack);
    return 0;
}

static int cmp_file_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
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

static int run_ive_canny_case(const ive_canny_thread_arg_t *cfg,
                              int width,
                              int height,
                              unsigned int *seed)
{
    int stride = width;
    size_t plane_size = (size_t)stride * (size_t)height;

    uint8_t *src = (uint8_t *)malloc(plane_size);
    uint8_t *dst_hw = (uint8_t *)malloc(plane_size);
    uint8_t *dst_cpu = (uint8_t *)malloc(plane_size);

    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed for size %zu\n", plane_size);
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src, width, height, stride, 1) != 0) {
            free(src);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
    } else {
        fill_random(src, width, height, stride, 1, seed);
    }

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_canny_hw(src, dst_hw, width, height, cfg->u16_low_thr, cfg->u16_high_thr, g_canny_mask);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE cannyhysedge hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_canny_cpu(src, dst_cpu, width, height, cfg->u16_low_thr, cfg->u16_high_thr, g_canny_mask);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE cannyhysedge cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    ret = cmp_file_u8(dst_hw, dst_cpu, width, height, stride);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, width, height, stride, 1);
        }
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src);
    free(dst_hw);
    free(dst_cpu);
    return ret;
}

static void *ive_canny_thread(void *args)
{
    ive_canny_thread_arg_t *cfg = (ive_canny_thread_arg_t *)args;
    ive_canny_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_canny_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n", cur_width, cur_height, done_cases);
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
            printf("quiet sweep finished: passed=%d/%d, total_time=%.2fs\n", passed_cases, total_cases, total_s);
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

        printf("format = U8C1, width: %d , height: %d\n", cur_width, cur_height);
        if (run_ive_canny_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_cannyhysedge FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_cannyhysedge PASSED!------\n");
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
    uint16_t low_thr = 50;
    uint16_t high_thr = 100;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_canny_thread_arg_t *thread_args = NULL;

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
    if (argc > 8 && !is_null_arg(argv[8])) low_thr = (uint16_t)atoi(argv[8]);
    if (argc > 9 && !is_null_arg(argv[9])) high_thr = (uint16_t)atoi(argv[9]);
    if (argc > 10) quiet = atoi(argv[10]) != 0;
    if (argc > 11) dev_id = atoi(argv[11]);

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (high_thr < low_thr) {
        printf("high_thr must be >= low_thr\n");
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
    thread_args = (ive_canny_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_canny_thread_arg_t));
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
        thread_args[i].u16_low_thr = low_thr;
        thread_args[i].u16_high_thr = high_thr;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_canny_thread, &thread_args[i]) != 0) {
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
