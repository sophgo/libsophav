#include<stdio.h>
#include<stdlib.h>
#include<stdint.h>
#include<string.h>
#include<strings.h>
#include<sys/time.h>
#include<time.h>
#include<pthread.h>

#include"cvi_ive.h"
#include"cvi_ive_cpu.h"
#include"bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start,end) (((end).tv_sec -(start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))

typedef struct{
    int loop_num;
    int width;
    int height;
    int use_real_img;
    const char *src_path;
    const char *dst_path;
} ive_sobel_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

typedef enum {
    SOBEL_API_LEGACY = 0,
    SOBEL_API_EXT = 1,
} sobel_api_type_t;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static signed char g_sobel_mask[25] = {
    0,  0, 0, 0, 0,
    0, -1, 0, 1, 0,
    0, -2, 0, 2, 0,
    0, -1, 0, 1, 0,
    0,  0, 0, 0, 0
};

static signed char g_sobel_9x9_mask[81] = {
    -1,-2,-3,-4,0,4,3,2,1,
    -2,-4,-6,-8,0,8,6,4,2,
    -3,-6,-9,-12,0,12,9,6,3,
    -4,-8,-12,-16,0,16,12,8,4,
    -5,-10,-15,-20,0,20,15,10,5,
    -4,-8,-12,-16,0,16,12,8,4,
    -3,-6,-9,-12,0,12,9,6,3,
    -2,-4,-6,-8,0,8,6,4,2,
    -1,-2,-3,-4,0,4,3,2,1 };

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height src dst [quiet] [dev_id]\n", prog_name);
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/00_352x288_y.yuv out/ive_sobel_res.yuv 0 0\n", prog_name);
}

static int read_file(const char *file_path, void *buffer, int width, int height ,int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "rb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_base = (int)fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("faild to read file %s, expected %d bytes, but read %d bytes\n", file_path, expected, row_base);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

#ifdef MEDIA_V3
static int write_file(const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_base = (int)fwrite(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("faild to write file %s, expected %d bytes, but write %d bytes\n", file_path, expected, row_base);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}
#endif

static void fill_random(void *buffer, int width, int height, int stride, int per_pixel_bytes, unsigned int *seed)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        switch(per_pixel_bytes)
        {
            case 1: {
                uint8_t *row_base = (uint8_t *)row;
                for(int j = 0; j < width; j++) {
                    row_base[j] = (uint8_t)(rand_r(seed) % 0xFF);
                }
                break;
            }
            case 2 :{
                uint16_t *row_base = (uint16_t *)row;
                for(int j = 0; j < width; j++) {
                    row_base[j] = (uint16_t)(rand_r(seed) % 0xFFFF);
                }
                break;
            }
            case 4 :{
                uint32_t *row_base = (uint32_t *)row;
                for(int j = 0; j < width; j++) {
                    row_base[j] = (uint32_t)(rand_r(seed));
                }
                break;
            }
        }
    }
}

static int clamp_random_limit(int requested, int absolute_max)
{
    int limit = requested;
    if (limit <= 0 || limit > absolute_max)
        limit = absolute_max;
    limit = (limit / RANDOM_ALIGN) *RANDOM_ALIGN;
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

static const char *get_sobel_api_desc(sobel_api_type_t api_type)
{
    return (api_type == SOBEL_API_LEGACY) ? "legacy interface (bmcv_ive_sobel)" : "new interface (bmcv_ive_sobel_ext)";
}

static int ive_sobel_hw(uint8_t *src,
                         int16_t *dst_h,
                         int16_t *dst_v,
                         int width,
                         int height,
                         signed char sobel_mask[25],
                         sobel_api_type_t api_type)
{
    if(g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware sobel.\n");
        return -1;
    }

    bm_image src_img;
    bm_image dst_h_img;
    bm_image dst_v_img;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int dst_h_created = 0;
    int dst_v_created = 0;
    bmcv_ive_sobel_ctrl sobel_attr;
    bmcv_ive_sobel_ext_ctrl sobel_attr_ext;

    memset(&sobel_attr, 0, sizeof(sobel_attr));
    memset(&sobel_attr_ext, 0, sizeof(sobel_attr_ext));
    sobel_attr.sobel_mode = BM_IVE_SOBEL_OUT_MODE_BOTH;
    sobel_attr_ext.sobel_mode = BM_IVE_SOBEL_OUT_MODE_BOTH;
    sobel_attr_ext.ksize = 9;
    memcpy(sobel_attr.as8_mask, sobel_mask, sizeof(sobel_attr.as8_mask));
    memcpy(sobel_attr_ext.as8_mask, g_sobel_9x9_mask, sizeof(g_sobel_9x9_mask));

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_S16, &dst_h_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst_h failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_h_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_S16, &dst_v_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst_v failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_v_created = 1;

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_h_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_h failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_v_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst_v failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *src_planes[1] = { src };
    status = bm_image_copy_host_to_device(src_img, src_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (api_type == SOBEL_API_LEGACY) {
        status = bmcv_ive_sobel(g_bm_handle, &src_img, &dst_h_img, &dst_v_img, sobel_attr);
        if (status != BM_SUCCESS) {
            printf("bmcv_ive_sobel failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    } else {
        status = bmcv_ive_sobel_ext(g_bm_handle, &src_img, &dst_h_img, &dst_v_img, sobel_attr_ext);
        if (status != BM_SUCCESS) {
            printf("bmcv_ive_sobel_ext failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    void *dst_h_planes[1] = { dst_h };
    status = bm_image_copy_device_to_host(dst_h_img, dst_h_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host dst_h failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *dst_v_planes[1] = { dst_v };
    status = bm_image_copy_device_to_host(dst_v_img, dst_v_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host dst_v failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

hw_cleanup:
    if (dst_v_created) {
        bm_image_destroy(&dst_v_img);
    }
    if (dst_h_created) {
        bm_image_destroy(&dst_h_img);
    }
    if (src_created) {
        bm_image_destroy(&src_img);
    }
    return ret;
}

static int ive_sobel_cpu(uint8_t *src,
                          int16_t *dst_h,
                          int16_t *dst_v,
                          int width,
                          int height,
                          sobel_api_type_t api_type)
{
    int8_t *mask = (int8_t *)g_sobel_9x9_mask;

    if (api_type == SOBEL_API_LEGACY) {
#ifdef MEDIA_V3
        /* MEDIA_V3: expand 5x5 mask to 9x9 (centered) for cmodel's 9x9 window.
         * static to avoid use-after-scope. Mirrors hw coef22..coef66 mapping. */
        static signed char legacy_mask_9x9[81];
        memset(legacy_mask_9x9, 0, sizeof(legacy_mask_9x9));
        for (int ky = 0; ky < 5; ++ky) {
            for (int kx = 0; kx < 5; ++kx) {
                legacy_mask_9x9[(ky + 2) * 9 + (kx + 2)] = g_sobel_mask[ky * 5 + kx];
            }
        }
        mask = (int8_t *)legacy_mask_9x9;
#else
        /* Old hardware: cmodel processes 5x5 natively */
        mask = (int8_t *)g_sobel_mask;
#endif
    }

    int ret = CVI_CPU_Sobel(
        src, (uint16_t)width,
        NULL, 0,
        NULL, 0,
        (uint16_t *)dst_h, (uint16_t)width,
        (uint16_t *)dst_v, (uint16_t)width,
        (uint16_t)width, (uint16_t)height,
        mask, 0);

    if (ret == CVI_SUCCESS || ret == height) {
        return 0;
    }
    printf("CVI_CPU_Sobel failed, ret = %d\n", ret);
    return ret;
}

static int cmp_file_s16(const int16_t *got, const int16_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; y++) {
        const int16_t *row_got = got + y * stride;
        const int16_t *row_exp = exp + y * stride;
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

static int run_single_sobel_compare(const uint8_t *src, int width, int height, int stride,
                                    sobel_api_type_t api_type, int16_t *dst_h_hw, int16_t *dst_v_hw,
                                    int16_t *dst_h_cpu, int16_t *dst_v_cpu)
{
    const char *api_desc = get_sobel_api_desc(api_type);
    struct timeval t1;
    struct timeval t2;
    int ret;

    gettimeofday(&t1, NULL);
    ret = ive_sobel_hw((uint8_t *)src, dst_h_hw, dst_v_hw, width, height, g_sobel_mask, api_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("%s hardware using time = %ld(us)\n", api_desc, TIME_COST_US(t1, t2));
    if (ret != 0) {
        printf("%s execution failed\n", api_desc);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_sobel_cpu((uint8_t *)src, dst_h_cpu, dst_v_cpu, width, height, api_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("%s cmodel using time = %ld(us)\n", api_desc, TIME_COST_US(t1, t2));
    if (ret != 0) {
        printf("%s cmodel execution failed\n", api_desc);
        return -1;
    }

    ret = cmp_file_s16(dst_h_hw, dst_h_cpu, width, height, stride);
    if (ret != 0) {
        if (!g_quiet)
            printf("%s horizontal output compare failed\n", api_desc);
        return -1;
    }

    ret = cmp_file_s16(dst_v_hw, dst_v_cpu, width, height, stride);
    if (ret != 0) {
        if (!g_quiet)
            printf("%s vertical output compare failed\n", api_desc);
        return -1;
    }

    if (!g_quiet)
        printf("%s compare with CPU succeeded\n", api_desc);
    return 0;
}

static int run_ive_sobel_case(const ive_sobel_thread_arg_t *cfg,
                                int width,
                                int height,
                                unsigned int *seed)
{
    int src_stride = width;
    int dst_stride = width;
    size_t src_plane_size = (size_t)src_stride * height;
    size_t dst_plane_size = (size_t)dst_stride * height * sizeof(int16_t);
    uint8_t *src = (uint8_t *)malloc(src_plane_size);
    int16_t *dst_h_hw = (int16_t *)malloc(dst_plane_size);
    int16_t *dst_v_hw = (int16_t *)malloc(dst_plane_size);
    int16_t *dst_h_cpu = (int16_t *)malloc(dst_plane_size);
    int16_t *dst_v_cpu = (int16_t *)malloc(dst_plane_size);
    if (!src || !dst_h_hw || !dst_v_hw || !dst_h_cpu || !dst_v_cpu) {
        printf("malloc failed for src=%zu, dst=%zu\n", src_plane_size, dst_plane_size);
        free(src);
        free(dst_h_hw);
        free(dst_v_hw);
        free(dst_h_cpu);
        free(dst_v_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src);
            free(dst_h_hw);
            free(dst_v_hw);
            free(dst_h_cpu);
            free(dst_v_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src, width, height, src_stride, 1) != 0) {
            free(src);
            free(dst_h_hw);
            free(dst_v_hw);
            free(dst_h_cpu);
            free(dst_v_cpu);
            return -1;
        }
    } else {
        fill_random(src, width, height, src_stride, 1, seed);
    }

    int legacy_ret = run_single_sobel_compare(src, width, height, dst_stride, SOBEL_API_LEGACY,
                                              dst_h_hw, dst_v_hw, dst_h_cpu, dst_v_cpu);
    int ret = 0;
#ifdef MEDIA_V3
    /* New hardware: also test bmcv_ive_sobel_ext (9x9 native) */
    int ext_ret = run_single_sobel_compare(src, width, height, dst_stride, SOBEL_API_EXT,
                                           dst_h_hw, dst_v_hw, dst_h_cpu, dst_v_cpu);

    if (cfg->use_real_img && cfg->dst_path && ext_ret == 0) {
        write_file(cfg->dst_path, dst_h_hw, width, height, dst_stride * (int)sizeof(int16_t), sizeof(int16_t));
    }

    if (ext_ret != 0)
        ret = -1;
#endif
    if (legacy_ret != 0)
        ret = -1;

    free(src);
    free(dst_h_hw);
    free(dst_v_hw);
    free(dst_h_cpu);
    free(dst_v_cpu);
    return ret;
}

static void *ive_sobel_thread(void *args)
{
    ive_sobel_thread_arg_t *cfg = (ive_sobel_thread_arg_t *)args;
    ive_sobel_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_sobel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
        printf("format = U8C1, width: %d , height: %d\n", cur_width, cur_height);
        if (run_ive_sobel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_sobel FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_sobel PASSED!------\n");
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
    pthread_t *threads = NULL;
    ive_sobel_thread_arg_t *thread_args = NULL;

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
    thread_args = (ive_sobel_thread_arg_t *)calloc(thread_num, sizeof(ive_sobel_thread_arg_t));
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

        if (pthread_create(&threads[i], NULL, ive_sobel_thread, &thread_args[i]) != 0) {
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
