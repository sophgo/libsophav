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

extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 480
#define MAX_RANDOM_HEIGHT 480
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int src_w;
    int src_h;
    int dst_w;
    int dst_h;
    int use_real_img;
    int mode; /* 0: linear, 1: area */
    const char *src_path;
    const char *dst_path;
} ive_resize_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img src_w src_h dst_w dst_h src dst [quiet] [dev_id] [mode]\n", prog_name);
    printf("mode: 0=linear(default), 1=area\n");
    printf("when use_real_img = 1, src must be valid raw Y file (Y plane only), dst is optional.\n");
    printf("example:\n");
    printf("%s 1 10 0 3840 2160 1920 1080 NULL NULL 0 0 0\n", prog_name);
}

static int read_file(const char *path, uint8_t *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        printf("Unable to open input file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; ++y) {
        size_t n = fread(buffer + y * stride, 1, width, fp);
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
        size_t n = fwrite(buffer + y * stride, 1, width, fp);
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
        for (int x = 0; x < width; ++x) {
            row[x] = (uint8_t)(rand_r(seed) & 0xFF);
        }
    }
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

static int mode_to_hw(int mode, bmcv_resize_algorithm *algo)
{
    if (mode == 0) {
        *algo = BMCV_INTER_LINEAR;
        return 0;
    }
    if (mode == 1) {
        *algo = BMCV_INTER_AREA;
        return 0;
    }
    return -1;
}

static int mode_to_cpu(int mode, IVE_RESIZE_MODE_E *cpu_mode)
{
    if (mode == 0) {
        *cpu_mode = IVE_RESIZE_MODE_LINEAR;
        return 0;
    }
    if (mode == 1) {
        *cpu_mode = IVE_RESIZE_MODE_AREA;
        return 0;
    }
    return -1;
}

static int ive_resize_hw(const uint8_t *src,
                         uint8_t *dst,
                         int src_w,
                         int src_h,
                         int dst_w,
                         int dst_h,
                         int src_stride,
                         int dst_stride,
                         int mode)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware resize.\n");
        return -1;
    }

    bmcv_resize_algorithm algo;
    if (mode_to_hw(mode, &algo) != 0) {
        printf("invalid resize mode=%d (0:linear,1:area)\n", mode);
        return -1;
    }

    bm_image src_img;
    bm_image dst_img;
    int src_stride_arr[4] = { src_stride, 0, 0, 0 };
    int dst_stride_arr[4] = { dst_stride, 0, 0, 0 };
    int src_created = 0;
    int dst_created = 0;
    int ret = 0;
    bm_status_t status;

    status = bm_image_create(g_bm_handle, src_h, src_w, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, src_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        return -1;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, dst_h, dst_w, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_img, dst_stride_arr);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_created = 1;

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    status = bm_image_alloc_dev_mem(dst_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *src_planes[1] = { (void *)src };
        status = bm_image_copy_host_to_device(src_img, src_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    status = bmcv_ive_resize(g_bm_handle, src_img, dst_img, algo);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_resize failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        void *dst_planes[1] = { dst };
        status = bm_image_copy_device_to_host(dst_img, dst_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

hw_cleanup:
    if (dst_created)
        bm_image_destroy(&dst_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static int ive_resize_cpu(const uint8_t *src,
                          uint8_t *dst,
                          int src_w,
                          int src_h,
                          int dst_w,
                          int dst_h,
                          int src_stride,
                          int dst_stride,
                          int mode)
{
    IVE_RESIZE_MODE_E cpu_mode;
    if (mode_to_cpu(mode, &cpu_mode) != 0) {
        printf("invalid resize mode=%d (0:linear,1:area)\n", mode);
        return -1;
    }

    uint8_t *src_planes[3] = {(uint8_t *)src, NULL, NULL};
    uint8_t *dst_planes[3] = {dst, NULL, NULL};
    uint16_t src_stride_arr[3] = {(uint16_t)src_stride, 0, 0};
    uint16_t dst_stride_arr[3] = {(uint16_t)dst_stride, 0, 0};
    uint16_t scale_x = (uint16_t)(((uint32_t)src_w << 11) / (uint32_t)dst_w);
    uint16_t scale_y = (uint16_t)(((uint32_t)src_h << 11) / (uint32_t)dst_h);

    CVI_CPU_Resize(src_planes, src_stride_arr,
                   dst_planes, dst_stride_arr,
                   (uint16_t)src_w, (uint16_t)src_h,
                   (uint16_t)dst_w, (uint16_t)dst_h,
                   scale_x, scale_y,
                   1, cpu_mode);
    return 0;
}

static int run_ive_resize_case(const ive_resize_thread_arg_t *cfg,
                               int src_w,
                               int src_h,
                               int dst_w,
                               int dst_h,
                               unsigned int *seed)
{
    int src_stride_arr[4] = {0};
    int dst_stride_arr[4] = {0};
    int src_stride;
    int dst_stride;
    size_t src_size;
    size_t dst_size;
    uint8_t *src = NULL;
    uint8_t *dst_hw = NULL;
    uint8_t *dst_cpu = NULL;
    int ret;
    struct timeval t1;
    struct timeval t2;

    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run resize case.\n");
        return -1;
    }

    bm_ive_image_calc_stride(g_bm_handle, src_h, src_w, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, src_stride_arr);
    bm_ive_image_calc_stride(g_bm_handle, dst_h, dst_w, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, dst_stride_arr);
    src_stride = src_stride_arr[0];
    dst_stride = dst_stride_arr[0];
    src_size = (size_t)src_stride * (size_t)src_h;
    dst_size = (size_t)dst_stride * (size_t)dst_h;

    src = (uint8_t *)malloc(src_size);
    dst_hw = (uint8_t *)malloc(dst_size);
    dst_cpu = (uint8_t *)malloc(dst_size);
    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed, src_size=%zu dst_size=%zu\n", src_size, dst_size);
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
        if (read_file(cfg->src_path, src, src_w, src_h, src_stride) != 0) {
            free(src);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
    } else {
        fill_random_u8(src, src_w, src_h, src_stride, seed);
    }

    gettimeofday(&t1, NULL);
    ret = ive_resize_hw(src, dst_hw, src_w, src_h, dst_w, dst_h, src_stride, dst_stride, cfg->mode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE RESIZE hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    gettimeofday(&t1, NULL);
    ret = ive_resize_cpu(src, dst_cpu, src_w, src_h, dst_w, dst_h, src_stride, dst_stride, cfg->mode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE RESIZE cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    ret = cmp_u8(dst_hw, dst_cpu, dst_w, dst_h, dst_stride, dst_stride);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path)
            write_file(cfg->dst_path, dst_hw, dst_w, dst_h, dst_stride);
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src);
    free(dst_hw);
    free(dst_cpu);
    return ret;
}

static void *ive_resize_thread(void *args)
{
    ive_resize_thread_arg_t *cfg = (ive_resize_thread_arg_t *)args;
    ive_resize_thread_arg_t local_cfg = *cfg;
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

        for (int cur_h = RANDOM_ALIGN; cur_h <= MAX_RANDOM_HEIGHT; cur_h += RANDOM_ALIGN) {
            for (int cur_w = RANDOM_ALIGN; cur_w <= MAX_RANDOM_WIDTH; cur_w += RANDOM_ALIGN) {
                int cur_dst_w = cur_w / 2;
                int cur_dst_h = cur_h / 2;
                if (cur_dst_w < RANDOM_ALIGN) cur_dst_w = RANDOM_ALIGN;
                if (cur_dst_h < RANDOM_ALIGN) cur_dst_h = RANDOM_ALIGN;

                ++done_cases;
                if (run_ive_resize_case(&local_cfg, cur_w, cur_h, cur_dst_w, cur_dst_h, &seed) != 0) {
                    printf("quiet sweep failed at src=%dx%d dst=%dx%d after %d cases\n",
                           cur_w, cur_h, cur_dst_w, cur_dst_h, done_cases);
                    return (void *)(intptr_t)(-1);
                }
                ++passed_cases;

                if ((done_cases % progress_interval) == 0 || done_cases == total_cases) {
                    struct timeval now;
                    long elapsed_us;
                    double elapsed_s;
                    double progress;
                    double avg_case_s;
                    double eta_s;
                    gettimeofday(&now, NULL);
                    elapsed_us = TIME_COST_US(sweep_start, now);
                    elapsed_s = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0.0;
                    progress = (double)done_cases * 100.0 / (double)total_cases;
                    avg_case_s = done_cases > 0 ? elapsed_s / (double)done_cases : 0.0;
                    eta_s = avg_case_s * (double)(total_cases - done_cases);
                    printf("quiet sweep progress: %d/%d (%.2f%%), src=%dx%d dst=%dx%d, elapsed=%.1fs, eta=%.1fs\n",
                           done_cases, total_cases, progress,
                           cur_w, cur_h, cur_dst_w, cur_dst_h,
                           elapsed_s, eta_s);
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

    for (int i = 0; i < local_cfg.loop_num; ++i) {
        int cur_src_w = local_cfg.src_w;
        int cur_src_h = local_cfg.src_h;
        int cur_dst_w = local_cfg.dst_w;
        int cur_dst_h = local_cfg.dst_h;

        if (!local_cfg.use_real_img && (cur_src_w <= 0 || cur_src_h <= 0)) {
            cur_src_w = random_aligned_side(&seed, local_cfg.src_w, MAX_RANDOM_WIDTH);
            cur_src_h = random_aligned_side(&seed, local_cfg.src_h, MAX_RANDOM_HEIGHT);
        }
        if (!local_cfg.use_real_img && (cur_dst_w <= 0 || cur_dst_h <= 0)) {
            cur_dst_w = cur_src_w / 2;
            cur_dst_h = cur_src_h / 2;
            if (cur_dst_w < RANDOM_ALIGN) cur_dst_w = RANDOM_ALIGN;
            if (cur_dst_h < RANDOM_ALIGN) cur_dst_h = RANDOM_ALIGN;
        }

        printf("format = U8C1, src: %dx%d, dst: %dx%d, mode=%d\n",
               cur_src_w, cur_src_h, cur_dst_w, cur_dst_h, local_cfg.mode);
        if (run_ive_resize_case(&local_cfg, cur_src_w, cur_src_h, cur_dst_w, cur_dst_h, &seed) != 0) {
            printf("------TEST IVE_RESIZE FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_RESIZE PASSED!------\n");
    }
    return NULL;
}

int main(int argc, char **argv)
{
    srand((unsigned int)time(NULL));

    int thread_num = 1;
    int loop_num = 1;
    int use_real_img = 0;
    int src_w = 3840;
    int src_h = 2160;
    int dst_w = 1920;
    int dst_h = 1080;
    int mode = 0;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int src_w_given = 0;
    int src_h_given = 0;
    int dst_w_given = 0;
    int dst_h_given = 0;
    int ret = 0;
    pthread_t *threads = NULL;
    ive_resize_thread_arg_t *thread_args = NULL;

    if (argc == 2 && atoi(argv[1]) == -1) {
        print_usage(argv[0]);
        return 0;
    }

    if (argc > 1) thread_num = atoi(argv[1]);
    if (argc > 2) loop_num = atoi(argv[2]);
    if (argc > 3) use_real_img = atoi(argv[3]);
    if (argc > 4 && !is_null_arg(argv[4])) { src_w = atoi(argv[4]); src_w_given = 1; }
    if (argc > 5 && !is_null_arg(argv[5])) { src_h = atoi(argv[5]); src_h_given = 1; }
    if (argc > 6 && !is_null_arg(argv[6])) { dst_w = atoi(argv[6]); dst_w_given = 1; }
    if (argc > 7 && !is_null_arg(argv[7])) { dst_h = atoi(argv[7]); dst_h_given = 1; }
    if (argc > 8 && !is_null_arg(argv[8])) src_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) dst_path = argv[9];
    if (argc > 10) quiet = atoi(argv[10]) != 0;
    if (argc > 11) dev_id = atoi(argv[11]);
    if (argc > 12) mode = atoi(argv[12]);

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (mode < 0 || mode > 1) {
        printf("mode must be 0(linear) or 1(area)\n");
        return -1;
    }
    if (!use_real_img && !(src_w_given && src_h_given)) {
        src_w = 0;
        src_h = 0;
    }
    if (!use_real_img && !(dst_w_given && dst_h_given)) {
        dst_w = 0;
        dst_h = 0;
    }
    if (use_real_img && !src_path) {
        printf("use_real_img requires src path\n");
        return -1;
    }
    if (src_w_given && src_h_given && dst_w_given && dst_h_given) {
        if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
            printf("src/dst size must be positive\n");
            return -1;
        }
    }

    {
        bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
        if (bm_ret != BM_SUCCESS) {
            printf("Create bm handle failed. ret = %d\n", bm_ret);
            return -1;
        }
    }

    threads = (pthread_t *)calloc(thread_num, sizeof(pthread_t));
    thread_args = (ive_resize_thread_arg_t *)calloc(thread_num, sizeof(ive_resize_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; ++i) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].src_w = src_w;
        thread_args[i].src_h = src_h;
        thread_args[i].dst_w = dst_w;
        thread_args[i].dst_h = dst_h;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].mode = mode;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_resize_thread, &thread_args[i]) != 0) {
            printf("Create thread %d failed\n", i);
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