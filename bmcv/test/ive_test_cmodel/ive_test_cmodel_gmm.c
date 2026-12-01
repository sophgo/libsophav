#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <sys/time.h>
#include <time.h>

#include "cvi_ive.h"
#include "cvi_ive_cpu.h"
#include "bmcv_api_ext_c.h"

extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2048
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int frame_num;
    int model_num;
    int use_real_img;
    const char *src_path;
    const char *dst_fg_path;
    const char *dst_bg_path;
} ive_gmm_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height frame_num model_num src fg_dst bg_dst [quiet] [dev_id]\n", prog_name);
    printf("frame_num: number of sequential frames for one GMM run\n");
    printf("model_num: 3 or 5\n");
    printf("when use_real_img = 1, src must contain frame_num frames of raw Y data.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 704 288 32 3 NULL NULL NULL 0 0\n", prog_name);
    printf("%s 1 1 1 704 288 32 3 ive_data/campus.u8c1.1_100.raw out/gmm_fg.yuv out/gmm_bg.yuv 0 0\n", prog_name);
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

static void fill_random_u8(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int y = 0; y < height; ++y) {
        uint8_t *row = buffer + y * stride;
        for (int x = 0; x < width; ++x)
            row[x] = (uint8_t)(rand_r(seed) & 0xFF);
    }
}

static int read_frame_y(FILE *fp, uint8_t *buffer, int width, int height, int stride)
{
    for (int y = 0; y < height; ++y) {
        size_t n = fread(buffer + y * stride, 1, (size_t)width, fp);
        if (n != (size_t)width)
            return -1;
    }
    return 0;
}

static int write_y_file(const char *path, const uint8_t *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int y = 0; y < height; ++y) {
        size_t n = fwrite(buffer + y * stride, 1, (size_t)width, fp);
        if (n != (size_t)width) {
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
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

static int init_gmm_attr(bmcv_ive_gmm_ctrl *attr, int model_num)
{
    memset(attr, 0, sizeof(*attr));
    attr->u0q16_bg_ratio = 45875;
    attr->u0q16_init_weight = 3277;
    attr->u22q10_noise_var = 225 * 1024;
    attr->u22q10_max_var = 2000 * 1024;
    attr->u22q10_min_var = 200 * 1024;
    attr->u8q8_var_thr = (unsigned short)(256 * 6.25);
    attr->u8_model_num = (unsigned char)model_num;
    return 0;
}

static int run_ive_gmm_case(const ive_gmm_thread_arg_t *cfg, int width, int height, unsigned int *seed)
{
    int src_stride_arr[4] = {0};
    int dst_stride_arr[4] = {0};
    bm_image src;
    bm_image dst_fg;
    bm_image dst_bg;
    int src_created = 0;
    int fg_created = 0;
    int bg_created = 0;
    bm_device_mem_t model_mem;
    int model_alloc = 0;

    bm_status_t bm_ret;
    int ret = -1;

    const int frame_num = cfg->frame_num;
    const int model_num = cfg->model_num;
    const size_t model_size = (size_t)width * (size_t)height * (size_t)model_num * 8U;

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, src_stride_arr);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, dst_stride_arr);

    size_t src_bytes = (size_t)height * (size_t)src_stride_arr[0];
    size_t dst_bytes = (size_t)height * (size_t)dst_stride_arr[0];

    uint8_t *src_data = (uint8_t *)malloc(src_bytes);
    uint8_t *fg_hw = (uint8_t *)malloc(dst_bytes);
    uint8_t *bg_hw = (uint8_t *)malloc(dst_bytes);
    uint8_t *fg_cpu = (uint8_t *)malloc(dst_bytes);
    uint8_t *bg_cpu = (uint8_t *)malloc(dst_bytes);
    uint8_t *model_hw = (uint8_t *)calloc(model_size, 1);
    uint8_t *model_cpu = (uint8_t *)calloc(model_size, 1);

    if (!src_data || !fg_hw || !bg_hw || !fg_cpu || !bg_cpu || !model_hw || !model_cpu) {
        printf("malloc failed in run_ive_gmm_case\n");
        goto cleanup;
    }

    FILE *src_fp = NULL;
    if (cfg->use_real_img) {
        src_fp = fopen(cfg->src_path, "rb");
        if (!src_fp) {
            printf("Unable to open input file %s\n", cfg->src_path);
            goto cleanup;
        }
    }

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src, src_stride_arr);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create src failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    src_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_fg, dst_stride_arr);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create dst_fg failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    fg_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_bg, dst_stride_arr);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create dst_bg failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bg_created = 1;

    bm_ret = bm_image_alloc_dev_mem(src, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }

    bm_ret = bm_image_alloc_dev_mem(dst_fg, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_fg failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }

    bm_ret = bm_image_alloc_dev_mem(dst_bg, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_bg failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }

    bm_ret = bm_malloc_device_byte(g_bm_handle, &model_mem, (unsigned int)model_size);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_malloc_device_byte failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    model_alloc = 1;

    bmcv_ive_gmm_ctrl gmm_attr;
    init_gmm_attr(&gmm_attr, model_num);

    struct timeval t1;
    struct timeval t2;
    long hw_time = 0;
    long cpu_time = 0;

    for (int frame_idx = 0; frame_idx < frame_num; ++frame_idx) {
        memset(fg_hw, 0, dst_bytes);
        memset(bg_hw, 0, dst_bytes);
        memset(fg_cpu, 0, dst_bytes);
        memset(bg_cpu, 0, dst_bytes);

        if (cfg->use_real_img) {
            if (read_frame_y(src_fp, src_data, width, height, src_stride_arr[0]) != 0) {
                printf("input file is too short for frame %d\n", frame_idx);
                goto cleanup_file;
            }
        } else {
            fill_random_u8(src_data, width, height, src_stride_arr[0], seed);
        }

        gmm_attr.u0q16_learn_rate = (frame_idx >= 500) ? 131 : (uint16_t)(65535 / (frame_idx + 1));

        bm_ret = bm_memcpy_s2d(g_bm_handle, model_mem, model_hw);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_memcpy_s2d model failed, ret=%d\n", bm_ret);
            goto cleanup_file;
        }

        {
            void *src_planes[1] = { src_data };
            bm_ret = bm_image_copy_host_to_device(src, src_planes);
            if (bm_ret != BM_SUCCESS) {
                printf("bm_image_copy_host_to_device src failed, ret=%d\n", bm_ret);
                goto cleanup_file;
            }
        }

        gettimeofday(&t1, NULL);
        bm_ret = bmcv_ive_gmm(g_bm_handle, src, dst_fg, dst_bg, model_mem, gmm_attr);
        gettimeofday(&t2, NULL);
        hw_time += TIME_COST_US(t1, t2);

        if (bm_ret != BM_SUCCESS) {
            printf("bmcv_ive_gmm failed, ret=%d\n", bm_ret);
            goto cleanup_file;
        }

        {
            void *fg_planes[1] = { fg_hw };
            bm_ret = bm_image_copy_device_to_host(dst_fg, fg_planes);
            if (bm_ret != BM_SUCCESS) {
                printf("bm_image_copy_device_to_host dst_fg failed, ret=%d\n", bm_ret);
                goto cleanup_file;
            }
        }

        {
            void *bg_planes[1] = { bg_hw };
            bm_ret = bm_image_copy_device_to_host(dst_bg, bg_planes);
            if (bm_ret != BM_SUCCESS) {
                printf("bm_image_copy_device_to_host dst_bg failed, ret=%d\n", bm_ret);
                goto cleanup_file;
            }
        }

        bm_ret = bm_memcpy_d2s(g_bm_handle, model_hw, model_mem);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_memcpy_d2s model failed, ret=%d\n", bm_ret);
            goto cleanup_file;
        }

        gettimeofday(&t1, NULL);
        int cpu_ret = CVI_CPU_GMM(
            src_data, (uint16_t)src_stride_arr[0], (uint16_t)width, (uint16_t)height,
            model_cpu, (uint8_t)model_num,
            fg_cpu, (uint16_t)dst_stride_arr[0],
            bg_cpu, (uint16_t)dst_stride_arr[0],
            gmm_attr.u0q16_learn_rate,
            gmm_attr.u0q16_bg_ratio,
            gmm_attr.u8q8_var_thr,
            gmm_attr.u22q10_noise_var,
            gmm_attr.u22q10_max_var,
            gmm_attr.u22q10_min_var,
            gmm_attr.u0q16_init_weight,
            0,
            0,
            8,
            0);
        gettimeofday(&t2, NULL);
        cpu_time += TIME_COST_US(t1, t2);

        if (cpu_ret != CVI_SUCCESS && cpu_ret != 0) {
            printf("CVI_CPU_GMM failed, ret=%d\n", cpu_ret);
            goto cleanup_file;
        }

        if (cmp_u8(fg_hw, fg_cpu, width, height, dst_stride_arr[0], dst_stride_arr[0]) != 0) {
            printf("GMM FG compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }

        if (cmp_u8(bg_hw, bg_cpu, width, height, dst_stride_arr[0], dst_stride_arr[0]) != 0) {
            printf("GMM BG compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }
    }

    if (!g_quiet) {
        printf("IVE gmm hw avg time = %ld(us), cmodel avg time = %ld(us), frame_num=%d\n",
               hw_time / frame_num, cpu_time / frame_num, frame_num);
        printf("Compare hardware result with IVE cmodel successfully!\n");
    }

    if (cfg->use_real_img && cfg->dst_fg_path)
        write_y_file(cfg->dst_fg_path, fg_hw, width, height, dst_stride_arr[0]);
    if (cfg->use_real_img && cfg->dst_bg_path)
        write_y_file(cfg->dst_bg_path, bg_hw, width, height, dst_stride_arr[0]);

    ret = 0;

cleanup_file:
    if (src_fp)
        fclose(src_fp);
cleanup:
    if (model_alloc)
        bm_free_device(g_bm_handle, model_mem);
    if (bg_created)
        bm_image_destroy(&dst_bg);
    if (fg_created)
        bm_image_destroy(&dst_fg);
    if (src_created)
        bm_image_destroy(&src);

    free(src_data);
    free(fg_hw);
    free(bg_hw);
    free(fg_cpu);
    free(bg_cpu);
    free(model_hw);
    free(model_cpu);

    return ret;
}

static void *ive_gmm_thread(void *args)
{
    ive_gmm_thread_arg_t *cfg = (ive_gmm_thread_arg_t *)args;
    ive_gmm_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    for (int i = 0; i < local_cfg.loop_num; ++i) {
        int cur_w = local_cfg.width;
        int cur_h = local_cfg.height;

        if (!local_cfg.use_real_img && (cur_w <= 0 || cur_h <= 0)) {
            cur_w = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_h = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        if (!g_quiet) {
            printf("format = U8C1, width: %d, height: %d, frame_num: %d, model_num: %d\n",
                   cur_w, cur_h, local_cfg.frame_num, local_cfg.model_num);
        }

        if (run_ive_gmm_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
            printf("------TEST IVE_gmm FAILED------\n");
            return (void *)(intptr_t)(-1);
        }

        if (!g_quiet)
            printf("------TEST IVE_gmm PASSED!------\n");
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
    int width = 704;
    int height = 288;
    int frame_num = 32;
    int model_num = 3;
    const char *src_path = NULL;
    const char *dst_fg_path = NULL;
    const char *dst_bg_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_gmm_thread_arg_t *thread_args = NULL;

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
    if (argc > 7 && !is_null_arg(argv[7])) dst_fg_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) dst_bg_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) frame_num = atoi(argv[9]);
    if (argc > 10 && !is_null_arg(argv[10])) model_num = atoi(argv[10]);
    if (argc > 11) quiet = atoi(argv[11]) != 0;
    if (argc > 12) dev_id = atoi(argv[12]);

    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (frame_num <= 0) {
        printf("frame_num must be > 0\n");
        return -1;
    }
    if (!(model_num == 3 || model_num == 5)) {
        printf("model_num must be 3 or 5\n");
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
    thread_args = (ive_gmm_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_gmm_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; ++i) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].width = width;
        thread_args[i].height = height;
        thread_args[i].frame_num = frame_num;
        thread_args[i].model_num = model_num;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_fg_path = dst_fg_path;
        thread_args[i].dst_bg_path = dst_bg_path;

        if (pthread_create(&threads[i], NULL, ive_gmm_thread, &thread_args[i]) != 0) {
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
