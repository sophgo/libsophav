#include<stdio.h>
#include<stdlib.h>
#include<stdint.h>
#include<string.h>
#include<pthread.h>
#include<sys/time.h>
#include<time.h>

#include"cvi_ive.h"
#include"cvi_ive_cpu.h"
#include"bmcv_api_ext_c.h"
#include "bmlib_runtime.h"

#define ALIGN_RANDOM 16
#define MAX_RANDOM_WIDTH 1920
#define MAX_RANDOM_HEIGHT 1080
#define TIME_COST_US(start,end) (((end).tv_sec - (start).tv_sec) * 1000000 + (end).tv_usec - (start).tv_usec)

typedef struct {
    int loop_num;
    int use_real_img;
    int width;
    int height;
    const char *src_path;
    const char *dst_path;
    int enmode;
} ive_integ_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("Usage: %s [options]\n", prog_name);
    printf("Options:\n");
    printf("  -h, --help            Show this help message and exit\n");
    printf("  -l, --loop NUM        Number of iterations to run (default: 1)\n");
    printf("  -r, --real-img        Use real image data instead of random data\n");
    printf("  -w, --width WIDTH     Width of the input image (default: 640)\n");
    printf("  -t, --height HEIGHT   Height of the input image (default: 480)\n");
    printf("  -s, --src PATH        Path to the source image file (required if using real image)\n");
    printf("  -d, --dst PATH        Path to save the output image file (required if using real image)\n");
    printf("  -m, --mode MODE       Integration mode (0: combine, 1: sum, 2: sqsum, default: 0)\n");
}

static int read_file(const char *path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        printf("faild to open file %s\n", path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * (size_t)per_pixel_bytes;
        size_t row_base = fread(row, sizeof(uint8_t), expected, fp);
        if (row_base != expected) {
            printf("Error reading file: %s, expected %zu bytes, got %zu bytes\n", path, expected, row_base);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_file(const char *path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * (size_t)per_pixel_bytes;
        size_t row_base = fwrite(row, sizeof(uint8_t), expected, fp);
        if (row_base != expected) {
            printf("Error writing file: %s, expected %zu bytes, got %zu bytes\n", path, expected, row_base);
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
        switch(per_pixel_bytes) {
            case 1: {
                uint8_t *row_base = (uint8_t *)row;
                for (int j = 0; j < width; j++) {
                    row_base[j] = (uint8_t)rand_r(seed) % 0XFF;
                }
                break;
            }
            case 2: {
                uint16_t *row_base = (uint16_t *)row;
                for (int j = 0; j < width; j++) {
                    row_base[j] = (uint16_t)rand_r(seed) % 0XFFFF;
                }
                break;
            }
            case 4: {
                uint32_t *row_base = (uint32_t *)row;
                for (int j = 0; j < width; j++) {
                    row_base[j] = rand_r(seed) % 0XFFFFFFFF;
                }
                break;
            }
            default:
                return;
        }
    }
}

static int clamp_random_limit(int requested, int absolute_max)
{
    int limit = requested;
    if (limit <= 0 || limit > absolute_max) {
        limit = absolute_max;
    }
    limit = limit/ALIGN_RANDOM * ALIGN_RANDOM;
    if (limit < ALIGN_RANDOM) {
        limit = ALIGN_RANDOM;
    }
    return limit;
}

static int random_aligned_side(int requested, int absolute_max, unsigned int *seed)
{
    int limit = clamp_random_limit(requested, absolute_max);
    int step = limit / ALIGN_RANDOM;
    int steps =(int)(rand_r(seed) % step);
    return (steps + 1) * ALIGN_RANDOM;
}

static int ive_integ_hw(uint8_t *src,
                        uint32_t *dst,
                        int width,
                        int height,
                        ive_integ_out_ctrl_e enmode)
{
    if(g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware erode.\n");
        return -1;
    }

    bmcv_ive_integ_ctrl_s attr;
    attr.en_out_ctrl = enmode;
    bm_image src_img;
    bm_device_mem_t dst_img;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int dst_mem_alloc = 0;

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

    status = bm_malloc_device_byte(g_bm_handle, &dst_img, 256 * sizeof(uint32_t));
    if (status != BM_SUCCESS) {
        printf("bm_malloc_device for dst failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_mem_alloc = 1;

    void *src_planes[1] = { src };
    status = bm_image_copy_host_to_device(src_img, src_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bmcv_ive_integ(g_bm_handle, src_img, dst_img, attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_integ failed, ret = %d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_memcpy_d2s_partial(g_bm_handle, dst, dst_img, 256 * sizeof(uint32_t));
    if (status != BM_SUCCESS) {
        printf("bm_memcpy_d2s_partial failed, ret = %d\n", status);
        ret = -1;
    }

hw_cleanup:
    if (dst_mem_alloc)
        bm_free_device(g_bm_handle, dst_img);
    if (src_created)
        bm_image_destroy(&src_img);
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

static int ive_integ_cpu(uint8_t *src,
                         uint32_t *dst,
                         int width,
                         int height,
                         IVE_INTEG_OUT_CTRL_E enmode)
{
    IVE_SRC_IMAGE_S stSrc;
    IVE_SRC_IMAGE_S stDst;
    setup_image(&stSrc, src, width, height, width);
    setup_image(&stDst, (uint8_t *)dst, 256 * sizeof(uint32_t), 1, 256 * sizeof(uint32_t));

    int32_t ret = CVI_CPU_Integ(
        (uint8_t *)stSrc.au64VirAddr[0], stSrc.au32Stride[0],
        dst, (uint16_t)width,
                         stSrc.u32Width, stSrc.u32Height, enmode);

    if (ret == CVI_SUCCESS || ret == (int32_t)stSrc.u32Height) {
        return 0;
    }
    printf("CVI_CPU_Integ failed, ret = %d\n", ret);
    return ret;
}

static int cmp_file(const uint32_t *got, const uint32_t *exp, int width, int height, int stride)
{
    int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; ++y) {
        const uint32_t *row_got = got + y * stride;
        const uint32_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; ++x) {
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

static int run_ive_integ_case(const ive_integ_thread_arg_t *cfg,
                        int width,
                        int height,
                        unsigned int *seed)
{
    int stride = width;
    size_t plane_size = (size_t)stride * height;
    size_t cpu_elem_size = (cfg->enmode == IVE_INTEG_MODE_SUM) ? sizeof(uint32_t) : sizeof(uint64_t);
    size_t cpu_dst_size = (size_t)width * (size_t)height * cpu_elem_size;
    uint8_t *src = (uint8_t *)malloc(plane_size);
    uint32_t *dst_hw = (uint32_t *)malloc(256 * sizeof(uint32_t));
    uint32_t *dst_cpu = (uint32_t *)malloc(cpu_dst_size);
    int enmode = cfg->enmode;
    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed for size %zu\n", plane_size);
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("Real image mode requires src path\n");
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
    int ret = ive_integ_hw(src, dst_hw, width, height, enmode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE Integ hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    gettimeofday(&t1, NULL);
    ret = ive_integ_cpu(src, dst_cpu, width, height, enmode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE Integ cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    ret = cmp_file(dst_hw, dst_cpu, 256, 1, 256);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, 256, 1, 256, sizeof(uint32_t));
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

static void *ive_integ_thread(void *args)
{
    ive_integ_thread_arg_t *cfg = (ive_integ_thread_arg_t *)args;
    ive_integ_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    if (g_quiet && !local_cfg.use_real_img) {
        const int total_width_steps = MAX_RANDOM_WIDTH / ALIGN_RANDOM;
        const int total_height_steps = MAX_RANDOM_HEIGHT / ALIGN_RANDOM;
        const int total_cases = total_width_steps * total_height_steps;
        const int progress_interval = 1000;
        int done_cases = 0;
        int passed_cases = 0;
        struct timeval sweep_start;
        gettimeofday(&sweep_start, NULL);
        printf("quiet sweep mode enabled (non-real image).\n");
        printf("test space: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
               ALIGN_RANDOM, ALIGN_RANDOM, MAX_RANDOM_WIDTH, MAX_RANDOM_HEIGHT, total_cases);
        printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");
        for (int cur_height = ALIGN_RANDOM; cur_height <= MAX_RANDOM_HEIGHT; cur_height += ALIGN_RANDOM) {
            for (int cur_width = ALIGN_RANDOM; cur_width <= MAX_RANDOM_WIDTH; cur_width += ALIGN_RANDOM) {
                ++done_cases;
                if (run_ive_integ_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
            cur_width = random_aligned_side(local_cfg.width, MAX_RANDOM_WIDTH, &seed);
            cur_height = random_aligned_side(local_cfg.height, MAX_RANDOM_HEIGHT, &seed);
        }
        printf("format = U8C1, width: %d , height: %d\n", cur_width, cur_height);
        if (run_ive_integ_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_INTEG FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_INTEG PASSED!------\n");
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
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;
    int enmode = 0;
    pthread_t *threads = NULL;
    ive_integ_thread_arg_t *thread_args = NULL;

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
    if (argc > 8) quiet = atoi(argv[8]) != 0;
    if (argc > 9) dev_id = atoi(argv[9]);
    if (argc > 10) enmode = atoi(argv[10]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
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

    threads = (pthread_t *)calloc(thread_num, sizeof(pthread_t));
    thread_args = (ive_integ_thread_arg_t *)calloc(thread_num, sizeof(ive_integ_thread_arg_t));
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
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;
        thread_args[i].enmode = enmode;
        if (pthread_create(&threads[i], NULL, ive_integ_thread, &thread_args[i]) != 0) {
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