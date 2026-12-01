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

#ifdef __cplusplus
extern "C" {
#endif
extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);
#ifdef __cplusplus
}
#endif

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
    const char *dst_match_info_path;
    const char *dst_model_path;
} ive_gmm2_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height frame_num model_num src fg_dst bg_dst match_info_dst model_dst [quiet] [dev_id]\n", prog_name);
    printf("frame_num: number of sequential frames for one GMM2 run\n");
    printf("model_num: 1~5\n");
    printf("when use_real_img = 1, src must contain frame_num frames of raw Y data.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 704 288 32 3 NULL NULL NULL NULL NULL 0 0\n", prog_name);
    printf("%s 1 1 1 704 288 32 3 ive_data/campus.u8c1.1_100.raw out/gmm2_fg.yuv out/gmm2_bg.yuv out/gmm2_match.yuv out/gmm2_model.bin 0 0\n", prog_name);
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

static int read_file_from_fp(FILE *fp, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_bytes = (int)fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_bytes) {
            return -1;
        }
    }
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

static int write_bin_file(const char *path, const uint8_t *buffer, size_t size)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    size_t n = fwrite(buffer, 1, size, fp);
    fclose(fp);
    return n == size ? 0 : -1;
}

static int cmp_file_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int got_stride, int exp_stride)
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

static int cmp_model_bytes(const uint8_t *got, const uint8_t *exp, size_t size)
{
    if (memcmp(got, exp, size) == 0)
        return 0;

    if (!g_quiet) {
        size_t first = 0;
        while (first < size && got[first] == exp[first])
            ++first;
        if (first < size) {
            printf("model cmp error: idx=%zu exp=%u got=%u\n", first, exp[first], got[first]);
        }
    } else {
        printf("model cmp error (quiet mode)\n");
    }
    return -1;
}

static void init_gmm2_attr(bmcv_ive_gmm2_ctrl *attr, int model_num)
{
    memset(attr, 0, sizeof(*attr));
    attr->en_sns_factor_mode = SNS_FACTOR_MODE_GLB;
    attr->en_life_update_factor_mode = LIFE_UPDATE_FACTOR_MODE_GLB;
    attr->u16_glb_life_update_factor = 4;
    attr->u16_life_thr = 5000;
    attr->u16_freq_init_val = 20000;
    attr->u16_freq_redu_factor = 0xFF00;
    attr->u16_freq_add_factor = 0xEF;
    attr->u16_freq_thr = 12000;
    attr->u16_var_rate = 1;
    attr->u9q7_max_var = (16 * 16) << 7;
    attr->u9q7_min_var = (8 * 8) << 7;
    attr->u8_glb_sns_factor = 8;
    attr->u8_model_num = (unsigned char)model_num;
}

static int ive_gmm2_hw(bm_image *src,
                       bm_image *src_factor,
                       bm_image *dst_fg,
                       bm_image *dst_bg,
                       bm_image *dst_match_info,
                       bm_device_mem_t model_mem,
                       bmcv_ive_gmm2_ctrl *gmm2_attr,
                       uint8_t *src_data,
                       uint8_t *fg_hw,
                       uint8_t *bg_hw,
                       uint8_t *match_hw,
                       uint8_t *model_hw)
{
    bm_status_t bm_ret;

    bm_ret = bm_memcpy_s2d(g_bm_handle, model_mem, model_hw);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_memcpy_s2d model failed, ret=%d\n", bm_ret);
        return -1;
    }

    {
        void *src_planes[1] = { src_data };
        bm_ret = bm_image_copy_host_to_device(*src, src_planes);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, ret=%d\n", bm_ret);
            return -1;
        }
    }

    bm_ret = bmcv_ive_gmm2(g_bm_handle, src, src_factor, dst_fg, dst_bg, dst_match_info, model_mem, *gmm2_attr);
    if (bm_ret != BM_SUCCESS) {
        printf("bmcv_ive_gmm2 failed, ret=%d\n", bm_ret);
        return -1;
    }

    {
        void *fg_planes[1] = { fg_hw };
        bm_ret = bm_image_copy_device_to_host(*dst_fg, fg_planes);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_fg failed, ret=%d\n", bm_ret);
            return -1;
        }
    }
    {
        void *bg_planes[1] = { bg_hw };
        bm_ret = bm_image_copy_device_to_host(*dst_bg, bg_planes);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_bg failed, ret=%d\n", bm_ret);
            return -1;
        }
    }
    {
        void *match_planes[1] = { match_hw };
        bm_ret = bm_image_copy_device_to_host(*dst_match_info, match_planes);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst_match_info failed, ret=%d\n", bm_ret);
            return -1;
        }
    }

    bm_ret = bm_memcpy_d2s(g_bm_handle, model_hw, model_mem);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_memcpy_d2s model failed, ret=%d\n", bm_ret);
        return -1;
    }

    return 0;
}

static int ive_gmm2_cpu(uint8_t *src_data,
                        uint16_t *factor_data,
                        uint8_t *fg_cpu,
                        uint8_t *bg_cpu,
                        uint8_t *match_cpu,
                        uint8_t *model_cpu,
                        bmcv_ive_gmm2_ctrl *gmm2_attr,
                        int width,
                        int height,
                        int src_stride,
                        int factor_stride,
                        int dst_stride)
{
    int cpu_ret = CVI_CPU_GMM2(
        src_data, (uint16_t)src_stride,
        factor_data, (uint16_t)(factor_stride / 2),
        fg_cpu, (uint16_t)dst_stride,
        bg_cpu, (uint16_t)dst_stride,
        match_cpu, (uint16_t)dst_stride,
        model_cpu,
        gmm2_attr->u8_model_num,
        gmm2_attr->u16_life_thr,
        gmm2_attr->u16_freq_init_val,
        gmm2_attr->u16_freq_redu_factor,
        gmm2_attr->u16_freq_add_factor,
        gmm2_attr->u16_freq_thr,
        gmm2_attr->u16_var_rate,
        gmm2_attr->u9q7_max_var,
        gmm2_attr->u9q7_min_var,
        gmm2_attr->u8_glb_sns_factor,
        (uint8_t)gmm2_attr->en_sns_factor_mode,
        gmm2_attr->u16_glb_life_update_factor,
        (uint8_t)gmm2_attr->en_life_update_factor_mode,
        (uint16_t)width,
        (uint16_t)height,
        0);

    if (cpu_ret != CVI_SUCCESS && cpu_ret != height) {
        printf("CVI_CPU_GMM2 failed, ret=%d\n", cpu_ret);
        return -1;
    }

    return 0;
}

static int run_ive_gmm2_case(const ive_gmm2_thread_arg_t *cfg, int width, int height, unsigned int *seed)
{
    int src_stride_arr[4] = {0};
    int factor_stride_arr[4] = {0};
    int dst_stride_arr[4] = {0};

    bm_image src;
    bm_image src_factor;
    bm_image dst_fg;
    bm_image dst_bg;
    bm_image dst_match_info;

    int src_created = 0;
    int factor_created = 0;
    int fg_created = 0;
    int bg_created = 0;
    int match_created = 0;
    int model_alloc = 0;

    bm_device_mem_t model_mem;
    bm_status_t bm_ret;
    int ret = -1;
    FILE *src_fp = NULL;
    bmcv_ive_gmm2_ctrl gmm2_attr;
    struct timeval t1;
    struct timeval t2;
    long hw_time = 0;
    long cpu_time = 0;
    long src_file_offset = 0;

    const int frame_num = cfg->frame_num;
    const int model_num = cfg->model_num;
    const size_t model_size = (size_t)width * (size_t)height * (size_t)model_num * 8U;

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, src_stride_arr);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, factor_stride_arr);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, dst_stride_arr);

    size_t src_bytes = (size_t)height * (size_t)src_stride_arr[0];
    size_t factor_bytes = (size_t)height * (size_t)factor_stride_arr[0];
    size_t dst_bytes = (size_t)height * (size_t)dst_stride_arr[0];

    uint8_t *src_data = (uint8_t *)malloc(src_bytes);
    uint16_t *factor_data = (uint16_t *)calloc(factor_bytes, 1);
    uint8_t *fg_hw = (uint8_t *)malloc(dst_bytes);
    uint8_t *bg_hw = (uint8_t *)malloc(dst_bytes);
    uint8_t *match_hw = (uint8_t *)malloc(dst_bytes);
    uint8_t *fg_cpu = (uint8_t *)malloc(dst_bytes);
    uint8_t *bg_cpu = (uint8_t *)malloc(dst_bytes);
    uint8_t *match_cpu = (uint8_t *)malloc(dst_bytes);
    uint8_t *model_hw = (uint8_t *)calloc(model_size, 1);
    uint8_t *model_cpu = (uint8_t *)calloc(model_size, 1);

    if (!src_data || !factor_data || !fg_hw || !bg_hw || !match_hw || !fg_cpu || !bg_cpu || !match_cpu || !model_hw || !model_cpu) {
        printf("malloc failed in run_ive_gmm2_case\n");
        goto cleanup;
    }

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

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U16, &src_factor, factor_stride_arr);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create src_factor failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    factor_created = 1;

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

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_match_info, dst_stride_arr);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create dst_match_info failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    match_created = 1;

    bm_ret = bm_image_alloc_dev_mem(src, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(src_factor, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src_factor failed, ret=%d\n", bm_ret);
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
    bm_ret = bm_image_alloc_dev_mem(dst_match_info, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_match_info failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }

    bm_ret = bm_malloc_device_byte(g_bm_handle, &model_mem, (unsigned int)model_size);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_malloc_device_byte failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    model_alloc = 1;

    {
        void *factor_planes[1] = { factor_data };
        bm_ret = bm_image_copy_host_to_device(src_factor, factor_planes);
        if (bm_ret != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src_factor failed, ret=%d\n", bm_ret);
            goto cleanup_file;
        }
    }

    init_gmm2_attr(&gmm2_attr, model_num);

    for (int frame_idx = 0; frame_idx < frame_num; ++frame_idx) {
        memset(fg_hw, 0, dst_bytes);
        memset(bg_hw, 0, dst_bytes);
        memset(match_hw, 0, dst_bytes);
        memset(fg_cpu, 0, dst_bytes);
        memset(bg_cpu, 0, dst_bytes);
        memset(match_cpu, 0, dst_bytes);

        if (cfg->use_real_img) {
            src_file_offset = (long)frame_idx * (long)width * (long)height;
            if (fseek(src_fp, src_file_offset, SEEK_SET) != 0) {
                printf("failed to seek input file at frame %d\n", frame_idx);
                goto cleanup_file;
            }
            if (read_file_from_fp(src_fp, src_data, width, height, src_stride_arr[0], 1) != 0) {
                printf("input file is too short for frame %d\n", frame_idx);
                goto cleanup_file;
            }
        } else {
            fill_random(src_data, width, height, src_stride_arr[0], 1, seed);
        }

        {
            unsigned int frm = (unsigned int)(frame_idx + 1);
            if (gmm2_attr.u8_model_num == 1)
                gmm2_attr.u16_freq_redu_factor = (frm >= 500) ? 0xFFA0 : 0xFC00;
            else
                gmm2_attr.u16_glb_life_update_factor = (frm >= 500) ? 4 : (uint16_t)(0xFFFF / frm);
        }

        gettimeofday(&t1, NULL);
        ret = ive_gmm2_hw(&src, &src_factor, &dst_fg, &dst_bg, &dst_match_info,
                          model_mem, &gmm2_attr,
                          src_data, fg_hw, bg_hw, match_hw, model_hw);
        gettimeofday(&t2, NULL);
        hw_time += TIME_COST_US(t1, t2);

        if (ret != 0) {
            goto cleanup_file;
        }

        gettimeofday(&t1, NULL);
        ret = ive_gmm2_cpu(src_data, factor_data,
                           fg_cpu, bg_cpu, match_cpu, model_cpu,
                           &gmm2_attr,
                           width, height,
                           src_stride_arr[0], factor_stride_arr[0], dst_stride_arr[0]);
        gettimeofday(&t2, NULL);
        cpu_time += TIME_COST_US(t1, t2);

        if (ret != 0) {
            goto cleanup_file;
        }

        if (cmp_file_u8(fg_hw, fg_cpu, width, height, dst_stride_arr[0], dst_stride_arr[0]) != 0) {
            printf("GMM2 FG compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }
        if (cmp_file_u8(bg_hw, bg_cpu, width, height, dst_stride_arr[0], dst_stride_arr[0]) != 0) {
            printf("GMM2 BG compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }
        if (cmp_file_u8(match_hw, match_cpu, width, height, dst_stride_arr[0], dst_stride_arr[0]) != 0) {
            printf("GMM2 match_info compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }
        if (cmp_model_bytes(model_hw, model_cpu, model_size) != 0) {
            printf("GMM2 model compare mismatch at frame %d\n", frame_idx);
            goto cleanup_file;
        }
    }

    if (!g_quiet) {
        printf("IVE gmm2 hw avg time = %ld(us), cmodel avg time = %ld(us), frame_num=%d\n",
               hw_time / frame_num, cpu_time / frame_num, frame_num);
        printf("Compare hardware result with IVE cmodel successfully!\n");
    }

    if (cfg->use_real_img && cfg->dst_fg_path)
        write_file(cfg->dst_fg_path, fg_hw, width, height, dst_stride_arr[0], 1);
    if (cfg->use_real_img && cfg->dst_bg_path)
        write_file(cfg->dst_bg_path, bg_hw, width, height, dst_stride_arr[0], 1);
    if (cfg->use_real_img && cfg->dst_match_info_path)
        write_file(cfg->dst_match_info_path, match_hw, width, height, dst_stride_arr[0], 1);
    if (cfg->use_real_img && cfg->dst_model_path)
        write_bin_file(cfg->dst_model_path, model_hw, model_size);

    ret = 0;

cleanup_file:
    if (src_fp)
        fclose(src_fp);
cleanup:
    if (model_alloc)
        bm_free_device(g_bm_handle, model_mem);
    if (match_created)
        bm_image_destroy(&dst_match_info);
    if (bg_created)
        bm_image_destroy(&dst_bg);
    if (fg_created)
        bm_image_destroy(&dst_fg);
    if (factor_created)
        bm_image_destroy(&src_factor);
    if (src_created)
        bm_image_destroy(&src);

    free(src_data);
    free(factor_data);
    free(fg_hw);
    free(bg_hw);
    free(match_hw);
    free(fg_cpu);
    free(bg_cpu);
    free(match_cpu);
    free(model_hw);
    free(model_cpu);

    return ret;
}

static void *ive_gmm2_thread(void *args)
{
    ive_gmm2_thread_arg_t *cfg = (ive_gmm2_thread_arg_t *)args;
    ive_gmm2_thread_arg_t local_cfg = *cfg;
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
                ++done_cases;
                if (run_ive_gmm2_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n", cur_w, cur_h, done_cases);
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
            printf("format = U8C1, width: %d, height: %d, frame_num: %d, model_num: %d\n",
                   cur_w, cur_h, local_cfg.frame_num, local_cfg.model_num);
        }

        if (run_ive_gmm2_case(&local_cfg, cur_w, cur_h, &seed) != 0) {
            printf("------TEST IVE_gmm2 FAILED------\n");
            return (void *)(intptr_t)(-1);
        }

        printf("------TEST IVE_gmm2 PASSED!------\n");
    }

    return NULL;
}

int main(int argc, char **argv)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    srand((unsigned int)tv.tv_usec);

    if (argc == 2 && atoi(argv[1]) == -1) {
        print_usage(argv[0]);
        return 0;
    }

    int thread_num = 1;
    int loop_num = 1;
    int use_real_img = 0;
    int width = 1920;
    int height = 1080;
    int frame_num = 32;
    int model_num = 3;

    const char *src_path = NULL;
    const char *dst_fg_path = NULL;
    const char *dst_bg_path = NULL;
    const char *dst_match_info_path = NULL;
    const char *dst_model_path = NULL;

    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;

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
    if (argc > 6) frame_num = atoi(argv[6]);
    if (argc > 7) model_num = atoi(argv[7]);
    if (argc > 8 && !is_null_arg(argv[8])) src_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) dst_fg_path = argv[9];
    if (argc > 10 && !is_null_arg(argv[10])) dst_bg_path = argv[10];
    if (argc > 11 && !is_null_arg(argv[11])) dst_match_info_path = argv[11];
    if (argc > 12 && !is_null_arg(argv[12])) dst_model_path = argv[12];
    if (argc > 13) quiet = atoi(argv[13]);
    if (argc > 14) dev_id = atoi(argv[14]);

    g_quiet = quiet;

    if (thread_num <= 0 || thread_num > 20 || loop_num <= 0 || loop_num > 15000) {
        print_usage(argv[0]);
        return -1;
    }
    if (frame_num <= 0 || frame_num > 2000) {
        printf("frame_num should be in [1, 2000]\n");
        return -1;
    }
    if (model_num < 1 || model_num > 5) {
        printf("model_num should be in [1, 5]\n");
        return -1;
    }
    if ((width_given && width < RANDOM_ALIGN) || (height_given && height < RANDOM_ALIGN)) {
        printf("width and height should be >= %d\n", RANDOM_ALIGN);
        return -1;
    }
    if (use_real_img && !src_path) {
        printf("src path is required when use_real_img = 1\n");
        return -1;
    }
    if (!use_real_img && !(width_given && height_given)) {
        width = 0;
        height = 0;
    }

    bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_dev_request failed, ret=%d\n", bm_ret);
        return -1;
    }

    pthread_t *pid = (pthread_t *)calloc((size_t)thread_num, sizeof(*pid));
    ive_gmm2_thread_arg_t *ctx = (ive_gmm2_thread_arg_t *)calloc((size_t)thread_num, sizeof(*ctx));
    if (!pid || !ctx) {
        printf("malloc thread context failed\n");
        free(pid);
        free(ctx);
        bm_dev_free(g_bm_handle);
        return -1;
    }

    int err = 0;
    for (int i = 0; i < thread_num; ++i) {
        ctx[i].loop_num = loop_num;
        ctx[i].width = width;
        ctx[i].height = height;
        ctx[i].frame_num = frame_num;
        ctx[i].model_num = model_num;
        ctx[i].use_real_img = use_real_img;
        ctx[i].src_path = src_path;
        ctx[i].dst_fg_path = dst_fg_path;
        ctx[i].dst_bg_path = dst_bg_path;
        ctx[i].dst_match_info_path = dst_match_info_path;
        ctx[i].dst_model_path = dst_model_path;

        if (pthread_create(&pid[i], NULL, ive_gmm2_thread, &ctx[i]) != 0) {
            printf("pthread_create failed at i=%d\n", i);
            err = -1;
            thread_num = i;
            break;
        }
    }

    for (int i = 0; i < thread_num; ++i) {
        void *thread_ret = NULL;
        pthread_join(pid[i], &thread_ret);
        if (thread_ret != NULL)
            err = -1;
    }

    free(pid);
    free(ctx);
    bm_dev_free(g_bm_handle);

    if (err == 0)
        printf("ive_test_cmodel_gmm2 success\n");
    return err;
}
