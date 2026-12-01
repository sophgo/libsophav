#include<stdio.h>
#include<stdlib.h>
#include<string.h>
#include<stdint.h>
#include<pthread.h>
#include<sys/time.h>
#include<time.h>

#include"cvi_ive.h"
#include"cvi_ive_cpu.h"
#include"bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))


typedef struct {
    int loop_num;
    int width;
    int height;
    int lowThr;
    int highThr;
    int minVal;
    int midVal;
    int maxVal;
    int use_real_img;
    int enmode;
    const char *src_path;
    const char *dst_path;
} ive_thresh_s16_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height lowThr highThr minVal midVal maxVal src_path dst_path [quiet] [dev_id] enmode\n", prog_name);
    printf("when use_real_img = 1, src1/src2 must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 10 20 30 40 50 NULL NULL NULL 0 0 0\n", prog_name);
    printf("%s 1 1 1 352 288 10 20 30 40 50 0 ive_data/00_352x288_y.yuv ive_data/01_352x288_y.yuv out/ive_add_res.yuv 0 0 0\n", prog_name);
    printf("enmode: 8 - 11 .\n");
}

static int read_file(const char *path, void *buffer, int width, int height, int stride, int bytes_per_pixel)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        printf("Error: cannot open file %s for reading.\n", path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * bytes_per_pixel;
        size_t read_bytes = fread(row, sizeof(uint8_t), expected, fp);
        if (read_bytes != expected) {
            printf("Error: read %zu bytes, expected %zu bytes from file %s.\n", read_bytes, expected, path);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_file(const char *path, void *buffer, int width, int height, int stride, int bytes_per_pixel)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; y++) {
        uint8_t *row = (uint8_t *)buffer + y * stride;
        size_t expected = (size_t)width * bytes_per_pixel;
        size_t written = fwrite(row, sizeof(uint8_t), expected, fp);
        if (written != expected) {
            printf("Error writing file %s.\n", path);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void fill_random(void *buffer, int width, int height, int stride, int elem_size, unsigned int *seed)
{
    for (int y = 0; y < height; y++) {
        uint8_t *row_base = (uint8_t *)buffer + y * stride;

        switch (elem_size) {
        case 1: {
            uint8_t *row = (uint8_t *)row_base;
            for (int x = 0; x < width; x++) {
                row[x] = (uint8_t)(rand_r(seed) % 0xFF);
            }
            break;
        }
        case 2: {
            int16_t *row = (int16_t *)row_base;
            for (int x = 0; x < width; x++) {
                row[x] = (int16_t)rand_r(seed);
            }
            break;
        }
        case 4: {
            uint32_t *row = (uint32_t *)row_base;
            for (int x = 0; x < width; x++) {
                row[x] = (uint32_t)(rand_r(seed));
            }
            break;
        }
        }
    }
}

static int clamp_random_limit(int requested, int absolute_max)
{
    int limit = requested;
    if (limit <= 0 || limit > absolute_max) {
        limit = absolute_max;
    }
    limit = (limit / RANDOM_ALIGN) * RANDOM_ALIGN;
    if (limit <= RANDOM_ALIGN)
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

static int ive_thresh_s16_hw(int16_t *src,
                            uint8_t *dst,
                            int width,
                            int height,
                            int lowThr,
                            int highThr,
                            int minVal,
                            int midVal,
                            int maxVal,
                            bmcv_ive_thresh_mode enmode)
{
    if(g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware thresh_s16\n");
        return -1;
    }
    bmcv_ive_thresh_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.low_thr = lowThr;
    attr.high_thr = highThr;
    attr.min_val = (int)minVal;
    attr.mid_val = (int)midVal;
    attr.max_val = (int)maxVal;

    bm_image src_img;
    bm_image dst_img;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int dst_created = 0;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_S16, &src_img, NULL);
    if(status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_img, NULL);
    if(status != BM_SUCCESS) {
        printf("bm_image_create dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_created = 1;

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if(status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_img, BMCV_HEAP1_ID);
    if(status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *src_planes[1] = { src };
    status = bm_image_copy_host_to_device(src_img, src_planes);
    if(status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bmcv_ive_thresh(g_bm_handle, src_img, dst_img, enmode, attr);
    if(status != BM_SUCCESS) {
        printf("bmcv_ive_thresh_s16 failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *dst_planes[1] = { dst };
    status = bm_image_copy_device_to_host(dst_img, dst_planes);
    if(status != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

hw_cleanup:
    if (dst_created)
        bm_image_destroy(&dst_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static IVE_THRESH_S16_MODE_E map_cpu_thresh_mode(bmcv_ive_thresh_mode enmode)
{
    switch (enmode) {
    case IVE_THRESH_S16_TO_S8_MIN_MID_MAX:
        return IVE_THRESH_S16_MODE_S16_TO_S8_MIN_MID_MAX;
    case IVE_THRESH_S16_TO_S8_MIN_ORI_MAX:
        return IVE_THRESH_S16_MODE_S16_TO_S8_MIN_ORI_MAX;
    case IVE_THRESH_S16_TO_U8_MIN_MID_MAX:
        return IVE_THRESH_S16_MODE_S16_TO_U8_MIN_MID_MAX;
    case IVE_THRESH_S16_TO_U8_MIN_ORI_MAX:
        return IVE_THRESH_S16_MODE_S16_TO_U8_MIN_ORI_MAX;
    default:
        printf("Unsupported thresh mode %d for CPU reference\n", enmode);
        return IVE_THRESH_S16_MODE_BUTT;
    }
}

static void setup_image(IVE_IMAGE_S *image, void *buffer, int width, int height, int stride, IVE_IMAGE_TYPE_E type)
{
    memset(image, 0, sizeof(*image));
    image->enType = type;
    image->u32Width = (uint32_t)width;
    image->u32Height = (uint32_t)height;
    image->au32Stride[0] = (uint32_t)stride;
    image->au64VirAddr[0] = (uint64_t)(uintptr_t)buffer;
}

static int ive_thresh_s16_cpu(int16_t *src,
                        uint8_t *dst,
                        int width,
                        int height,
                        int16_t lowThr, int16_t highThr,
                        int minVal, int midVal, int maxVal,
                        bmcv_ive_thresh_mode enmode)
{
    IVE_SRC_IMAGE_S stSrc;
    IVE_DST_IMAGE_S stDst;

    IVE_THRESH_S16_MODE_E cpu_mode = map_cpu_thresh_mode(enmode);
    if (cpu_mode == IVE_THRESH_S16_MODE_BUTT) {
        return -1;
    }
    int src_stride_bytes = width * (int)sizeof(int16_t);
    int dst_stride_bytes = width;
    setup_image(&stSrc, src, width, height, src_stride_bytes, IVE_IMAGE_TYPE_S16C1);
    IVE_IMAGE_TYPE_E dst_type = (cpu_mode == IVE_THRESH_S16_MODE_S16_TO_S8_MIN_MID_MAX ||
        cpu_mode == IVE_THRESH_S16_MODE_S16_TO_S8_MIN_ORI_MAX) ? IVE_IMAGE_TYPE_S8C1 : IVE_IMAGE_TYPE_U8C1;
    setup_image(&stDst, dst, width, height, dst_stride_bytes, dst_type);
    uint16_t src_stride_elems = (uint16_t)(stSrc.au32Stride[0] / sizeof(int16_t));
    uint16_t dst_stride_elems = (uint16_t)stDst.au32Stride[0];
    int ret = CVI_CPU_Thresh_S16(
        (int16_t *)(uintptr_t)stSrc.au64VirAddr[0], src_stride_elems,
        (int16_t *)(uintptr_t)stDst.au64VirAddr[0], dst_stride_elems,
        (uint16_t)width, (uint16_t)height,
        (int)lowThr, (int)highThr,
        (int)minVal, (int)midVal, (int)maxVal,
        cpu_mode);

    if (ret == CVI_SUCCESS || ret == (int32_t)stDst.u32Height) {
        return 0;
    }
    printf("CVI_MPI_IVE_Thresh_S16 failed, ret = %d\n", ret);
    return ret;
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

static int run_ive_thresh_s16_case(const ive_thresh_s16_thread_arg_t *cfg,
                           int width,
                           int height,
                           unsigned int *seed)
{
    int src_stride = width * (int)sizeof(int16_t);
    int dst_stride = width;
    size_t src_plane_size = (size_t)src_stride * height;
    size_t dst_plane_size = (size_t)dst_stride * height;
    int16_t *src = (int16_t *)malloc(src_plane_size);
    uint8_t *dst_hw = (uint8_t *)malloc(dst_plane_size);
    uint8_t *dst_cpu = (uint8_t *)malloc(dst_plane_size);
    int enmode = cfg->enmode;
    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed for size src=%zu dst=%zu\n", src_plane_size, dst_plane_size);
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
        if (read_file(cfg->src_path, src, width, height, src_stride, sizeof(int16_t)) != 0) {
            free(src);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
    } else {
        fill_random(src, width, height, src_stride, sizeof(int16_t), seed);
    }

    struct timeval t1;
    struct timeval t2;
    gettimeofday(&t1, NULL);
    int ret = ive_thresh_s16_hw(src, dst_hw, width, height,
        cfg->lowThr, cfg->highThr, cfg->minVal, cfg->midVal, cfg->maxVal, enmode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE THRESH_S16 hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));

    gettimeofday(&t1, NULL);
    ret = ive_thresh_s16_cpu(src, dst_cpu, width, height, cfg->lowThr, cfg->highThr, cfg->minVal, cfg->midVal, cfg->maxVal, enmode);
    gettimeofday(&t2, NULL);
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return ret;
    }
    if (!g_quiet)
        printf("IVE THRESH_S16 cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));

    ret = cmp_file(dst_hw, dst_cpu, width, height, dst_stride);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, width, height, dst_stride, sizeof(uint8_t));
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

static void *ive_thresh_s16_thread(void *args)
{
    ive_thresh_s16_thread_arg_t *cfg = (ive_thresh_s16_thread_arg_t *)args;
    ive_thresh_s16_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_thresh_s16_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
        printf("format = S16C1, width: %d , height: %d\n", cur_width, cur_height);
        if (run_ive_thresh_s16_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_THRESH_S16 FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_THRESH_S16 PASSED!------\n");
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
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int enmode = 0;
    int ret = 0;
    int lowThr = 0;
    int highThr = 0;
    int minVal = 0;
    int midVal = 0;
    int maxVal = 0;
    pthread_t *threads = NULL;
    ive_thresh_s16_thread_arg_t *thread_args = NULL;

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
    if (argc > 6) lowThr = (int)atoi(argv[6]);
    if (argc > 7) highThr = (int)atoi(argv[7]);
    if (argc > 8) minVal = (int)atoi(argv[8]);
    if (argc > 9) midVal = (int)atoi(argv[9]);
    if (argc > 10) maxVal = (int)atoi(argv[10]);
    if (argc > 11 && !is_null_arg(argv[11])) src_path = argv[11];
    if (argc > 12 && !is_null_arg(argv[12])) dst_path = argv[12];
    if (argc > 13) quiet = atoi(argv[13]) != 0;
    if (argc > 14) dev_id = atoi(argv[14]);
    if (argc > 15) enmode = atoi(argv[15]);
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
    thread_args = (ive_thresh_s16_thread_arg_t *)calloc(thread_num, sizeof(ive_thresh_s16_thread_arg_t));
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
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;
        thread_args[i].lowThr = (int)lowThr;
        thread_args[i].highThr = (int)highThr;
        thread_args[i].minVal = (int)minVal;
        thread_args[i].midVal = (int)midVal;
        thread_args[i].maxVal = (int)maxVal;
        if (pthread_create(&threads[i], NULL, ive_thresh_s16_thread, &thread_args[i]) != 0) {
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