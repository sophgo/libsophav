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
#define TIME_COST_US(start,end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    uint8_t u8HorSegSize;
    uint8_t u8ElemSize;
    uint8_t u8VerSegRows;
    uint32_t u64Val_L32b;
    uint32_t u64Val_H32b;
    int enmode;
    const char *src_path;
    const char *dst_path;
} ive_dma_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle =NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static int is_integer_arg(const char *arg)
{
    char *end = NULL;
    if (!arg || *arg == '\0')
        return 0;
    (void)strtol(arg, &end, 10);
    return end && *end == '\0';
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("# old style (interval params first)\n");
    printf("%s thread_num loop_num use_real_img width height u8HorSegSize u8ElemSize u8VerSegRows src_path dst_path [quiet] [dev_id] enmode\n", prog_name);
    printf("# new style (src/dst first)\n");
    printf("%s thread_num loop_num use_real_img width height src_path dst_path u8HorSegSize u8ElemSize u8VerSegRows [quiet] [dev_id] enmode\n", prog_name);
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 10 0 3840 2160 NULL NULL 4 2 4 0 0 1\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/00_352x288_y.yuv out/ive_dma_res.yuv 16 4 16 0 0 1\n", prog_name);
    printf("enmode: 0 - 4\n");
}

static int read_file(const char *path, void *buffer, int width, int height, int stride, int bytes_per_pixel)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        printf("Failed to open file: %s\n", path);
        return -1;
    }
    for (int i =0; i< height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * bytes_per_pixel;
        size_t read_bytes = fread(row, sizeof(uint8_t), expected, fp);
        if (read_bytes != expected) {
            printf("Failed to read file: %s, expected %zu bytes, got %zu bytes\n", path, expected, read_bytes);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_file(const char *path, void *buffer, int width ,int height, int stride, int bytes_per_pixel)
{
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        printf("Failed to open file: %s\n", path);
        return -1;
    }
    for (int i =0; i< height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * bytes_per_pixel;
        size_t written_bytes = fwrite(row, sizeof(uint8_t), expected, fp);
        if (written_bytes != expected) {
            printf("Failed to write file: %s, expected %zu bytes, got %zu bytes\n", path, expected, written_bytes);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void fill_random(void *buffer, int width, int height, int stride, int bytes_per_pixel, unsigned int *seed)
{
    for (int y = 0; y < height; y++) {
        uint8_t *row_base = (uint8_t *)buffer + y * stride;
        switch (bytes_per_pixel) {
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
                row[x] = (int16_t)(rand_r(seed));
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

static int gcd_int(int a, int b)
{
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a < 0 ? -a : a;
}

static int random_side_by_unit(unsigned int *seed, int requested_max, int absolute_max, int unit)
{
    int limit = requested_max;
    if (limit <= 0 || limit > absolute_max)
        limit = absolute_max;
    if (unit <= 0)
        unit = RANDOM_ALIGN;
    limit = (limit / unit) * unit;
    if (limit < unit)
        limit = unit;
    int steps = limit / unit;
    int step = (int)(rand_r(seed) % steps);
    return (step + 1) * unit;
}

static inline void calc_interval_copy_out_shape(int in_w, int in_h, uint8_t hor_seg_size,
    uint8_t elem_size, uint8_t ver_seg_rows, int *out_w, int *out_h)
{
    int seg_cnt = in_w / hor_seg_size; // floor
    *out_w = seg_cnt * elem_size;
    *out_h = in_h / ver_seg_rows; // floor, matches HW interval-copy behavior
}

static int interval_case_is_valid(const ive_dma_thread_arg_t *cfg, int in_w, int in_h,
                                  int *out_w, int *out_h)
{
    if (cfg->u8HorSegSize == 0 || cfg->u8ElemSize == 0 || cfg->u8VerSegRows == 0)
        return 0;
    if (cfg->u8ElemSize >= cfg->u8HorSegSize)
        return 0;
    if ((in_w % cfg->u8HorSegSize) != 0)
        return 0;

    calc_interval_copy_out_shape(in_w, in_h,
                                 cfg->u8HorSegSize, cfg->u8ElemSize, cfg->u8VerSegRows,
                                 out_w, out_h);

    if (*out_w <= 0 || *out_h <= 0)
        return 0;
    if ((*out_w % RANDOM_ALIGN) != 0)
        return 0;
    return 1;
}

static void copy_rows_u8(uint8_t *dst, int dst_stride,
                         const uint8_t *src, int src_stride,
                         int row_bytes, int height)
{
    for (int y = 0; y < height; ++y) {
        memcpy(dst + (size_t)y * (size_t)dst_stride,
               src + (size_t)y * (size_t)src_stride,
               (size_t)row_bytes);
    }
}

static int ive_dma_hw(uint8_t *src,
                    uint8_t *dst,
                    int width,
                    int height,
                    uint8_t u8HorSegSize,
                    uint8_t u8ElemSize,
                    uint8_t u8VerSegRows,
                    uint32_t u64Val_L32b,
                    uint32_t u64Val_H32b,
                    bmcv_ive_dma_mode enmode)
{
    if(g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware dma\n");
        return -1;
    }

    bmcv_ive_interval_dma_attr attr;
    attr.hor_seg_size = (uint8_t)u8HorSegSize;
    attr.elem_size = (uint8_t)u8ElemSize;
    attr.ver_seg_rows = (uint8_t)u8VerSegRows;

    bm_image src_img;
    bm_image dst_img;
    bm_status_t status;
    int ret =0;
    int src_created = 0;
    int dst_created = 0;
    int src_stride[4] = {0};
    int dst_stride[4] = {0};
    uint8_t *src_staged = NULL;
    uint8_t *dst_staged = NULL;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    int dst_w = width, dst_h = height;
    if (enmode == IVE_DMA_INTERVAL_COPY) {
        calc_interval_copy_out_shape(width, height, u8HorSegSize, u8ElemSize, u8VerSegRows, &dst_w, &dst_h);
    }
    status = bm_image_create(g_bm_handle, dst_h, dst_w, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &dst_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dst_created = 1;

    status = bm_image_get_stride(src_img, src_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_get_stride src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    status = bm_image_get_stride(dst_img, dst_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_get_stride dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (src_stride[0] < width || dst_stride[0] < dst_w) {
        printf("invalid stride, src_stride=%d width=%d dst_stride=%d dst_w=%d\n",
               src_stride[0], width, dst_stride[0], dst_w);
        ret = -1;
        goto hw_cleanup;
    }

    if (src_stride[0] != width) {
        size_t staged_size = (size_t)src_stride[0] * (size_t)height;
        src_staged = (uint8_t *)calloc(staged_size, 1);
        if (!src_staged) {
            printf("malloc src staged failed, size=%zu\n", staged_size);
            ret = -1;
            goto hw_cleanup;
        }
        copy_rows_u8(src_staged, src_stride[0], src, width, width, height);
    }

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

    void *src_planes[1] = { src_staged ? src_staged : src };
    status = bm_image_copy_host_to_device(src_img, src_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bmcv_ive_dma(g_bm_handle, src_img, dst_img, enmode, &attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_dma failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (dst_stride[0] != dst_w) {
        size_t staged_size = (size_t)dst_stride[0] * (size_t)dst_h;
        dst_staged = (uint8_t *)calloc(staged_size, 1);
        if (!dst_staged) {
            printf("malloc dst staged failed, size=%zu\n", staged_size);
            ret = -1;
            goto hw_cleanup;
        }
    }

    void *dst_planes[1] = { dst_staged ? dst_staged : dst };
    status = bm_image_copy_device_to_host(dst_img, dst_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    if (dst_staged) {
        copy_rows_u8(dst, dst_w, dst_staged, dst_stride[0], dst_w, dst_h);
    }

hw_cleanup:
    free(dst_staged);
    free(src_staged);
    if (dst_created) {
        bm_image_destroy(&dst_img);
    }
    if (src_created) {
        bm_image_destroy(&src_img);
    }
    return ret;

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

static int ive_dma_cpu(uint8_t *src,
                    uint8_t *dst,
                    int width,
                    int height,
                    uint8_t u8HorSegSize,
                    uint8_t u8ElemSize,
                    uint8_t u8VerSegRows,
                    uint32_t u64Val_L32b,
                    uint32_t u64Val_H32b,
                    IVE_DMA_MODE_E enMode,
                    int dst_width,
                    int dst_height)
{
    IVE_SRC_IMAGE_S stSrc;
    IVE_DST_IMAGE_S stDst;
    setup_image(&stSrc, src, width, height, width, IVE_IMAGE_TYPE_U8C1);
    setup_image(&stDst, dst, dst_width, dst_height, dst_width, IVE_IMAGE_TYPE_U8C1);

    IVE_DMA_MODE_E enmode = ((IVE_DMA_MODE_E)enMode == 0) ? IVE_DMA_MODE_DIRECT_COPY :
                        ((IVE_DMA_MODE_E)enMode == 1) ? IVE_DMA_MODE_INTERVAL_COPY :
                        ((IVE_DMA_MODE_E)enMode == 2) ? IVE_DMA_MODE_SET_3BYTE :
                        ((IVE_DMA_MODE_E)enMode == 3) ? IVE_DMA_MODE_SET_8BYTE : IVE_DMA_MODE_DIRECT_COPY;

    int ret = CVI_CPU_DMA((uint8_t *)stSrc.au64VirAddr[0], (uint16_t)stSrc.au32Stride[0],
                        (uint8_t *)stDst.au64VirAddr[0], (uint16_t)stDst.au32Stride[0],
                        u8HorSegSize, u8ElemSize, u8VerSegRows,
                        u64Val_L32b, u64Val_H32b,
                        (uint16_t)stSrc.u32Width, (uint16_t)stSrc.u32Height, (uint8_t)enmode);

    if (ret >= 0) {
        return 0;
    }
    printf("CVI_CPU_DMA failed, ret = %d\n", ret);
    return ret;
}

static int cmp_file(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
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

static int run_ive_dma_case(const ive_dma_thread_arg_t *cfg,
                            int width,
                            int height,
                            unsigned int *seed)
{
    if (cfg->enmode == IVE_DMA_INTERVAL_COPY) {
        if (cfg->u8HorSegSize == 0 || cfg->u8ElemSize == 0 || cfg->u8VerSegRows == 0 || cfg->u8ElemSize >= cfg->u8HorSegSize) {
            printf("invalid interval params: hor_seg_size=%u elem_size=%u ver_seg_rows=%u (require ver_seg_rows>0 and 0<elem_size<hor_seg_size)\n",
                   cfg->u8HorSegSize, cfg->u8ElemSize, cfg->u8VerSegRows);
            return -1;
        }
        if ((width % cfg->u8HorSegSize) != 0) {
            printf("invalid input width=%d for interval-copy, width must be multiple of hor_seg_size=%u\n",
                   width, cfg->u8HorSegSize);
            return -1;
        }
    }

    int dst_width = width;
    int dst_height = height;
    if (cfg->enmode == IVE_DMA_INTERVAL_COPY) {
        calc_interval_copy_out_shape(width, height, cfg->u8HorSegSize, cfg->u8ElemSize, cfg->u8VerSegRows, &dst_width, &dst_height);
        if ((dst_width % RANDOM_ALIGN) != 0) {
            printf("invalid interval-copy output width=%d, output width must be %d-aligned for hardware\n",
                   dst_width, RANDOM_ALIGN);
            return -1;
        }
    }

    int stride = width;
    size_t src_plane_size = (size_t)stride * height;
    size_t dst_plane_size = (size_t)dst_width * dst_height;
    uint8_t *src = (uint8_t *)malloc(src_plane_size);
    uint8_t *dst_hw = (uint8_t *)malloc(dst_plane_size);
    uint8_t *dst_cpu = (uint8_t *)malloc(dst_plane_size);

    if (!src || !dst_hw || !dst_cpu) {
        printf("malloc failed for size src=%zu dst=%zu\n", src_plane_size, dst_plane_size);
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
    gettimeofday(&t1,NULL);
    int ret = ive_dma_hw(src, dst_hw, width, height, cfg->u8HorSegSize, cfg->u8ElemSize, cfg->u8VerSegRows, cfg->u64Val_L32b, cfg->u64Val_H32b, cfg->enmode);
    gettimeofday(&t2,NULL);
    if (!g_quiet)
        printf("IVE DMA hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    gettimeofday(&t1,NULL);
    ret = ive_dma_cpu(src, dst_cpu, width, height, cfg->u8HorSegSize, cfg->u8ElemSize, cfg->u8VerSegRows,
                      cfg->u64Val_L32b, cfg->u64Val_H32b, cfg->enmode, dst_width, dst_height);
    gettimeofday(&t2,NULL);

    char path_cpu[256], path_hw[256];
    snprintf(path_cpu, sizeof(path_cpu), "%s_cpu", cfg->dst_path);
    snprintf(path_hw, sizeof(path_hw), "%s_hw", cfg->dst_path);

    write_file(path_cpu, dst_cpu, dst_width, dst_height, dst_width, sizeof(uint8_t));
    write_file(path_hw, dst_hw, dst_width, dst_height, dst_width, sizeof(uint8_t));

    if (!g_quiet)
        printf("IVE DMA cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    ret = cmp_file(dst_hw, dst_cpu, dst_width, dst_height, dst_width);

    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, dst_width, dst_height, dst_width, sizeof(uint8_t));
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

static void *ive_dma_thread(void *args)
{
    ive_dma_thread_arg_t *cfg = (ive_dma_thread_arg_t *)args;
    ive_dma_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    if (g_quiet && !local_cfg.use_real_img) {
        int total_cases = 0;
        const int progress_interval = 1000;
        int done_cases = 0;
        int passed_cases = 0;
        struct timeval sweep_start;
        gettimeofday(&sweep_start, NULL);
        printf("hor_seg_size=%u elem_size=%u ver_seg_rows=%u (require ver_seg_rows>0 and 0<elem_size<hor_seg_size)\n",
                   local_cfg.u8HorSegSize, local_cfg.u8ElemSize, local_cfg.u8VerSegRows);
        if (local_cfg.enmode == IVE_DMA_INTERVAL_COPY &&
            (local_cfg.u8HorSegSize == 0 || local_cfg.u8ElemSize == 0 || local_cfg.u8VerSegRows == 0 ||
             local_cfg.u8ElemSize >= local_cfg.u8HorSegSize)) {
            printf("invalid interval params for quiet sweep: hor_seg_size=%u elem_size=%u ver_seg_rows=%u (require ver_seg_rows>0 and 0<elem_size<hor_seg_size)\n",
                   local_cfg.u8HorSegSize, local_cfg.u8ElemSize, local_cfg.u8VerSegRows);
            return (void *)(intptr_t)(-1);
        }

        for (int cur_height = RANDOM_ALIGN; cur_height <= MAX_RANDOM_HEIGHT; cur_height += RANDOM_ALIGN) {
            for (int cur_width = RANDOM_ALIGN; cur_width <= MAX_RANDOM_WIDTH; cur_width += RANDOM_ALIGN) {
                if (local_cfg.enmode == IVE_DMA_INTERVAL_COPY) {
                    int dst_w = 0;
                    int dst_h = 0;
                    if (!interval_case_is_valid(&local_cfg, cur_width, cur_height, &dst_w, &dst_h))
                        continue;
                }
                ++total_cases;
            }
        }

        if (total_cases == 0) {
            printf("quiet sweep has no valid cases under current parameters.\n");
            return (void *)(intptr_t)(-1);
        }

        printf("quiet sweep mode enabled (non-real image).\n");
        printf("test space: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
               RANDOM_ALIGN, RANDOM_ALIGN, MAX_RANDOM_WIDTH, MAX_RANDOM_HEIGHT, total_cases);
        printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");
        if (local_cfg.enmode == IVE_DMA_INTERVAL_COPY) {
            printf("note: interval-copy output size follows hor_seg_size/elem_size/ver_seg_rows; only valid shape cases are tested.\n");
        }
        for (int cur_height = RANDOM_ALIGN; cur_height <= MAX_RANDOM_HEIGHT; cur_height += RANDOM_ALIGN) {
            for (int cur_width = RANDOM_ALIGN; cur_width <= MAX_RANDOM_WIDTH; cur_width += RANDOM_ALIGN) {
                if (local_cfg.enmode == IVE_DMA_INTERVAL_COPY) {
                    int dst_w = 0;
                    int dst_h = 0;
                    if (!interval_case_is_valid(&local_cfg, cur_width, cur_height, &dst_w, &dst_h))
                        continue;
                }
                ++done_cases;
                if (run_ive_dma_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
            if (local_cfg.enmode == IVE_DMA_INTERVAL_COPY) {
                int g = gcd_int((int)local_cfg.u8ElemSize, RANDOM_ALIGN);
                int width_unit = (RANDOM_ALIGN * (int)local_cfg.u8HorSegSize) / g;
                cur_width = random_side_by_unit(&seed, local_cfg.width, MAX_RANDOM_WIDTH, width_unit);
            } else {
                cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            }
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }
        printf("format = U8C1, width: %d , height: %d\n", cur_width, cur_height);
        if (run_ive_dma_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_DMA FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_DMA PASSED!------\n");
    }
    return NULL;
}

int main(int argc, char **argv)
{
    struct timeval tv_seed;
    gettimeofday(&tv_seed, NULL);
    srand((unsigned int)(tv_seed.tv_sec ^ tv_seed.tv_usec));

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
    int u8HorSegSize = 16;
    int u8ElemSize = 4;
    int u8VerSegRows = 16;
    pthread_t *threads = NULL;
    ive_dma_thread_arg_t *thread_args = NULL;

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
    if (argc > 6) {
        int src_first_style = 0;
        if (is_null_arg(argv[6]) || !is_integer_arg(argv[6])) {
            src_first_style = 1;
        }

        if (src_first_style) {
            if (argc > 6 && !is_null_arg(argv[6])) src_path = argv[6];
            if (argc > 7 && !is_null_arg(argv[7])) dst_path = argv[7];
            if (argc > 8) u8HorSegSize = atoi(argv[8]);
            if (argc > 9) u8ElemSize = atoi(argv[9]);
            if (argc > 10) u8VerSegRows = atoi(argv[10]);
            if (argc > 11) quiet = atoi(argv[11]) != 0;
            if (argc > 12) dev_id = atoi(argv[12]);
            if (argc > 13) enmode = atoi(argv[13]);
        } else {
            if (argc > 6) u8HorSegSize = atoi(argv[6]);
            if (argc > 7) u8ElemSize = atoi(argv[7]);
            if (argc > 8) u8VerSegRows = atoi(argv[8]);
            if (argc > 9 && !is_null_arg(argv[9])) src_path = argv[9];
            if (argc > 10 && !is_null_arg(argv[10])) dst_path = argv[10];
            if (argc > 11) quiet = atoi(argv[11]) != 0;
            if (argc > 12) dev_id = atoi(argv[12]);
            if (argc > 13) enmode = atoi(argv[13]);
        }
    }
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
    thread_args = (ive_dma_thread_arg_t *)calloc(thread_num, sizeof(ive_dma_thread_arg_t));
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
        thread_args[i].u8HorSegSize = u8HorSegSize;
        thread_args[i].u8ElemSize = u8ElemSize;
        thread_args[i].u8VerSegRows = u8VerSegRows;
        thread_args[i].enmode = enmode;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_dma_thread, &thread_args[i]) != 0) {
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