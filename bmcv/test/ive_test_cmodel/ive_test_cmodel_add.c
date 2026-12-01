#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/time.h>
#include <time.h>

#include "cvi_ive.h"
#include "cvi_ive_cpu.h"
#include "bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    uint16_t param_x;
    uint16_t param_y;
    int use_real_img;
    int round_mode;
    const char *src1_path;
    const char *src2_path;
    const char *dst_path;
} ive_add_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height param_x param_y src1 src2 dst [quiet] [dev_id] [round_mode]\n", prog_name);
    printf("when use_real_img = 1, src1/src2 must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("when use_real_img = 0 and width/height are NULL or omitted, random aligned size is generated each loop.\n");
    printf("when use_real_img = 0 and width/height are provided, random input data uses fixed provided size.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 19584 45952 NULL NULL NULL\n", prog_name);
    printf("%s 1 3 0 NULL NULL 19584 45952 NULL NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 19584 45952 ive_data/00_352x288_y.yuv ive_data/01_352x288_y.yuv out/ive_add_res.yuv 0 0 0\n", prog_name);
    printf("quiet: 0 keeps normal mode; 1 enables exhaustive aligned size sweep (16..3840 x 16..2160) in random-image mode.\n");
    printf("round_mode: 0 (default) truncates, 1 enables round-to-nearest before shifting.\n");
}

static int read_file(const char *path, uint8_t *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        printf("Unable to open input file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; ++y) {
        size_t read = fread(buffer + y * stride, 1, width, fp);
        if (read != (size_t)width) {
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
        size_t written = fwrite(buffer + y * stride, 1, width, fp);
        if (written != (size_t)width) {
            printf("Short write on %s (row %d)\n", path, y);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void fill_random(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int y = 0; y < height; ++y) {
        uint8_t *row = buffer + y * stride;
        for (int x = 0; x < width; ++x) {
            row[x] = (uint8_t)(rand_r(seed) & 0xFF);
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

static int ive_add_hw(uint8_t *src1,
                      uint8_t *src2,
                      uint8_t *dst,
                      int width,
                      int height,
                      uint16_t param_x,
                      uint16_t param_y)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware add.\n");
        return -1;
    }

    bmcv_ive_add_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.param_x = param_x;
    attr.param_y = param_y;

    bm_image src_img1;
    bm_image src_img2;
    bm_image dst_img;
    bm_status_t status;
    int ret = 0;
    int src1_created = 0;
    int src2_created = 0;
    int dst_created = 0;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img1, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src1 failed, ret = %d\n", status);
        return -1;
    }
    src1_created = 1;
    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img2, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src2 failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src2_created = 1;
    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_created = 1;

    status = bm_image_alloc_dev_mem(src_img1, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src1 failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    status = bm_image_alloc_dev_mem(src_img2, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src2 failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    status = bm_image_alloc_dev_mem(dst_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *src1_planes[1] = { src1 };
    void *src2_planes[1] = { src2 };
    status = bm_image_copy_host_to_device(src_img1, src1_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src1 failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    status = bm_image_copy_host_to_device(src_img2, src2_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src2 failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bmcv_ive_add(g_bm_handle, src_img1, src_img2, dst_img, attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_add failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *dst_planes[1] = { dst };
    status = bm_image_copy_device_to_host(dst_img, dst_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

hw_cleanup:
    if (dst_created)
        bm_image_destroy(&dst_img);
    if (src2_created)
        bm_image_destroy(&src_img2);
    if (src1_created)
        bm_image_destroy(&src_img1);
    return ret;
}

static void setup_image(IVE_IMAGE_S *image, uint8_t *buffer, int width, int height, int stride)
{
    memset(image, 0, sizeof(*image));
    image->enType = IVE_IMAGE_TYPE_U8C1;
    image->u32Width = (uint32_t)width;
    image->u32Height = (uint32_t)height;
    image->au32Stride[0] = (uint32_t)stride;
    image->au64VirAddr[0] = (uint64_t)(uintptr_t)buffer;
}

static int ive_add_cpu(uint8_t *src1,
                          uint8_t *src2,
                          uint8_t *dst,
                          int width,
                          int height,
                          int stride,
                          uint16_t param_x,
                          uint16_t param_y,
                          int round_mode)
{
    IVE_SRC_IMAGE_S stSrc1;
    IVE_SRC_IMAGE_S stSrc2;
    IVE_DST_IMAGE_S stDst;
    IVE_ADD_CTRL_S stCtrl;
    setup_image(&stSrc1, src1, width, height, stride);
    setup_image(&stSrc2, src2, width, height, stride);
    setup_image(&stDst, dst, width, height, stride);
    stCtrl.u0q16X = param_x;
    stCtrl.u0q16Y = param_y;
    int32_t ret = CVI_CPU_Add(
            (CVI_U8 *)stSrc1.au64VirAddr[0], (CVI_U16)stSrc1.au32Stride[0],
            (CVI_U8 *)stSrc2.au64VirAddr[0], (CVI_U16)stSrc2.au32Stride[0],
            (CVI_U8 *)stDst.au64VirAddr[0],  (CVI_U16)stDst.au32Stride[0],
            (CVI_U16)stDst.u32Width,  (CVI_U16)stDst.u32Height,
        (CVI_U0Q16)stCtrl.u0q16X,  (CVI_U0Q16)stCtrl.u0q16Y,
        round_mode);
    if (ret < 0) {
        printf("CVI_CPU_Add failed, ret = %d\n", ret);
        return ret;
    }
    return 0;
}

static int cmp_file(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; ++y) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; ++x) {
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

static int run_ive_add_case(const ive_add_thread_arg_t *cfg,
                            int width,
                            int height,
                            unsigned int *seed)
{
    int stride = width;
    size_t plane_size = (size_t)stride * height;
    uint8_t *src1 = (uint8_t *)malloc(plane_size);
    uint8_t *src2 = (uint8_t *)malloc(plane_size);
    uint8_t *dst_hw = (uint8_t *)malloc(plane_size);
    uint8_t *dst_ive = (uint8_t *)malloc(plane_size);
    if (!src1 || !src2 || !dst_hw || !dst_ive) {
        printf("malloc failed for size %zu\n", plane_size);
        free(src1);
        free(src2);
        free(dst_hw);
        free(dst_ive);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src1_path || !cfg->src2_path) {
            printf("Real image mode requires src1 and src2 paths\n");
            free(src1);
            free(src2);
            free(dst_hw);
            free(dst_ive);
            return -1;
        }
        if (read_file(cfg->src1_path, src1, width, height, stride) != 0 ||
            read_file(cfg->src2_path, src2, width, height, stride) != 0) {
            free(src1);
            free(src2);
            free(dst_hw);
            free(dst_ive);
            return -1;
        }
    } else {
        fill_random(src1, width, height, stride, seed);
        fill_random(src2, width, height, stride, seed);
    }

    struct timeval t1;
    struct timeval t2;
    gettimeofday(&t1, NULL);
    int ret = ive_add_hw(src1, src2, dst_hw, width, height, cfg->param_x, cfg->param_y);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src1);
        free(src2);
        free(dst_hw);
        free(dst_ive);
        return ret;
    }
    if (!g_quiet)
        printf("IVE ADD hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    gettimeofday(&t1, NULL);
    ret = ive_add_cpu(src1, src2, dst_ive, width, height, stride, cfg->param_x, cfg->param_y, cfg->round_mode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src1);
        free(src2);
        free(dst_hw);
        free(dst_ive);
        return ret;
    }
    if (!g_quiet)
        printf("IVE ADD cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    ret = cmp_file(dst_hw, dst_ive, width, height, stride);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, width, height, stride);
        }
    } else {
        printf("Hardware and IVE results mismatch\n");
    }

    free(src1);
    free(src2);
    free(dst_hw);
    free(dst_ive);
    return ret;
}

static void *ive_add_thread(void *args)
{
    ive_add_thread_arg_t *cfg = (ive_add_thread_arg_t *)args;
    ive_add_thread_arg_t local_cfg = *cfg;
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
                uint32_t w0 = 1U + (uint32_t)(rand_r(&seed) % 65535U);
                uint32_t w1 = 65536U - w0;
                local_cfg.param_x = (uint16_t)w0;
                local_cfg.param_y = (uint16_t)w1;
                ++done_cases;
                if (run_ive_add_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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

    for (int i = 0; i < local_cfg.loop_num; ++i) {
        int cur_width = local_cfg.width;
        int cur_height = local_cfg.height;
        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }
        uint32_t w0 = 1U + (uint32_t)(rand_r(&seed) % 65535U);
        uint32_t w1 = 65536U - w0;
        local_cfg.param_x = (uint16_t)w0;
        local_cfg.param_y = (uint16_t)w1;
        printf("format = U8C1, width: %d , height: %d, w0=%u, w1=%u (sum=%u)\n",
               cur_width, cur_height, w0, w1, w0 + w1);
        if (run_ive_add_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_ADD FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        if (!g_quiet)
            printf("------TEST IVE_ADD PASSED!------\n");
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
    uint16_t param_x = 19584;
    uint16_t param_y = 45952;
    const char *src1_path = NULL;
    const char *src2_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int round_mode = 1; //1-round mode 0-towards zero mode
    int width_given = 0;
    int height_given = 0;
    int ret = 0;
    pthread_t *threads = NULL;
    ive_add_thread_arg_t *thread_args = NULL;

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
    if (argc > 6) param_x = (uint16_t)atoi(argv[6]);
    if (argc > 7) param_y = (uint16_t)atoi(argv[7]);
    if (argc > 8 && !is_null_arg(argv[8])) src1_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) src2_path = argv[9];
    if (argc > 10 && !is_null_arg(argv[10])) dst_path = argv[10];
    if (argc > 11) quiet = atoi(argv[11]) != 0;
    if (argc > 12) dev_id = atoi(argv[12]);
    if (argc > 13) round_mode = atoi(argv[13]) != 0;

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (!use_real_img && !(width_given && height_given)) {
        width = 0;
        height = 0;
    }
    if (use_real_img && (!src1_path || !src2_path)) {
        printf("use_real_img requires both src1 and src2 paths\n");
        return -1;
    }

    bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
    if (bm_ret != BM_SUCCESS) {
        printf("Create bm handle failed. ret = %d\n", bm_ret);
        return -1;
    }

    threads = (pthread_t *)calloc(thread_num, sizeof(pthread_t));
    thread_args = (ive_add_thread_arg_t *)calloc(thread_num, sizeof(ive_add_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; ++i) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].width = width;
        thread_args[i].height = height;
        thread_args[i].param_x = param_x;
        thread_args[i].param_y = param_y;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].round_mode = round_mode;
        thread_args[i].src1_path = src1_path;
        thread_args[i].src2_path = src2_path;
        thread_args[i].dst_path = dst_path;
        if (pthread_create(&threads[i], NULL, ive_add_thread, &thread_args[i]) != 0) {
            printf("create thread failed\n");
            ret = -1;
            thread_num = i;
            break;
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