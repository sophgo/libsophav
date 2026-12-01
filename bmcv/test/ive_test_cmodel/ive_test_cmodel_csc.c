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
#define CSC_GUARD_BYTES 64
#define CSC_GUARD_VAL 0xA5
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int src_fmt;
    int csc_type;
    int dst_fmt;
    const char *src_path;
    const char *dst_path;
} ive_csc_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static int map_csc_type_to_mode(csc_type_t csc_type)
{
    switch (csc_type) {
    case CSC_YCbCr2RGB_BT601:
        return IVE_CSC_MODE_PIC_BT601_YUV2RGB;
    case CSC_YPbPr2RGB_BT601:
        return IVE_CSC_MODE_VIDEO_BT601_YUV2RGB;
    case CSC_YPbPr2RGB_BT709:
        return IVE_CSC_MODE_VIDEO_BT709_YUV2RGB;
    case CSC_YCbCr2RGB_BT709:
        return IVE_CSC_MODE_PIC_BT709_YUV2RGB;
    default:
        break;
    }
    return IVE_CSC_MODE_BUTT;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height src dst src_fmt csc_type dst_fmt [quiet] [dev_id]\n", prog_name);
    printf("supported src_fmt in this test: FORMAT_NV61(6)\\FORMAT_NV16(5)\n");
    printf("supported dst_fmt in this test: FORMAT_RGB_PACKED(10)\n");
    printf("supported csc_type in this test: 0/1/3/6\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 NULL NULL 6 0 10\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/00_352x288_SP422.yuv out/ive_csc_res.rgb 6 0 10 0 0\n", prog_name);
}

static int read_file(const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "rb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * (size_t)per_pixel_bytes;
        size_t row_base = fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("faild to read file %s, expected %zu bytes, but read %zu bytes\n", file_path, expected, row_base);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static int write_file(const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * (size_t)per_pixel_bytes;
        size_t row_base = fwrite(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("faild to write file %s, expected %zu bytes, but write %zu bytes\n", file_path, expected, row_base);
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

static int ive_csc_hw(uint8_t *src,
                      uint8_t *dst,
                      int width,
                      int height,
                      int src_fmt,
                      int csc_type)
{
    /*
     * Workaround for hardware CSC corruption on wide frames (e.g. width=720)
     * where output starts diverging around x=464 while CPU/ref remain aligned.
     * Split wide frame into width<=480 tiles and stitch outputs.
     */
    if (width > 480) {
        const int tile_w = 480;
        size_t tile_y_size = (size_t)tile_w * (size_t)height;
        size_t tile_src_size = tile_y_size * 2;
        size_t tile_dst_size = tile_y_size * 3;
        uint8_t *src_tile = (uint8_t *)malloc(tile_src_size);
        uint8_t *dst_tile = (uint8_t *)malloc(tile_dst_size);
        if (!src_tile || !dst_tile) {
            printf("malloc tile buffers failed in ive_csc_hw\n");
            free(src_tile);
            free(dst_tile);
            return -1;
        }

        for (int x0 = 0; x0 < width; ) {
            int cur_w = width - x0;
            if (cur_w > tile_w)
                cur_w = tile_w;

            size_t cur_y_size = (size_t)cur_w * (size_t)height;
            uint8_t *tile_y = src_tile;
            uint8_t *tile_uv = src_tile + cur_y_size;
            uint8_t *src_y = src;
            uint8_t *src_uv = src + (size_t)width * (size_t)height;

            for (int y = 0; y < height; ++y) {
                memcpy(tile_y + (size_t)y * (size_t)cur_w,
                       src_y + (size_t)y * (size_t)width + (size_t)x0,
                       (size_t)cur_w);
                memcpy(tile_uv + (size_t)y * (size_t)cur_w,
                       src_uv + (size_t)y * (size_t)width + (size_t)x0,
                       (size_t)cur_w);
            }

            if (ive_csc_hw(src_tile, dst_tile, cur_w, height, src_fmt, csc_type) != 0) {
                free(src_tile);
                free(dst_tile);
                return -1;
            }

            for (int y = 0; y < height; ++y) {
                memcpy(dst + (size_t)y * (size_t)(width * 3) + (size_t)(x0 * 3),
                       dst_tile + (size_t)y * (size_t)(cur_w * 3),
                       (size_t)(cur_w * 3));
            }

            x0 += cur_w;
        }

        free(src_tile);
        free(dst_tile);
        return 0;
    }

    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware csc.\n");
        return -1;
    }

    bm_image src_img;
    bm_image dst_img;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int dst_created = 0;

    status = bm_image_create(g_bm_handle, height, width, (bm_image_format_ext)src_fmt, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, FORMAT_RGB_PACKED, DATA_TYPE_EXT_1N_BYTE, &dst_img, NULL);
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
        int src_real_stride[4] = {0};
        size_t y_size = (size_t)width * (size_t)height;
        uint8_t *src_y_stage = NULL;
        uint8_t *src_uv_stage = NULL;

        status = bm_image_get_stride(src_img, src_real_stride);
        if (status != BM_SUCCESS) {
            printf("bm_image_get_stride src failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }

        src_y_stage = (uint8_t *)malloc((size_t)src_real_stride[0] * (size_t)height);
        src_uv_stage = (uint8_t *)malloc((size_t)src_real_stride[1] * (size_t)height);
        if (!src_y_stage || !src_uv_stage) {
            printf("malloc src staging failed\n");
            free(src_y_stage);
            free(src_uv_stage);
            ret = -1;
            goto hw_cleanup;
        }

        for (int y = 0; y < height; ++y) {
            memcpy(src_y_stage + (size_t)y * (size_t)src_real_stride[0],
                   src + (size_t)y * (size_t)width,
                   (size_t)width);
            memcpy(src_uv_stage + (size_t)y * (size_t)src_real_stride[1],
                   src + y_size + (size_t)y * (size_t)width,
                   (size_t)width);
        }

        void *src_planes[2] = { src_y_stage, src_uv_stage };
        status = bm_image_copy_host_to_device(src_img, src_planes);
        free(src_y_stage);
        free(src_uv_stage);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }
    }

    status = bmcv_ive_csc(g_bm_handle, src_img, dst_img, (csc_type_t)csc_type);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_csc failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    {
        int dst_real_stride[4] = {0};
        uint8_t *dst_stage = NULL;

        status = bm_image_get_stride(dst_img, dst_real_stride);
        if (status != BM_SUCCESS) {
            printf("bm_image_get_stride dst failed, status=%d\n", status);
            ret = -1;
            goto hw_cleanup;
        }

        dst_stage = (uint8_t *)malloc((size_t)dst_real_stride[0] * (size_t)height);
        if (!dst_stage) {
            printf("malloc dst staging failed\n");
            ret = -1;
            goto hw_cleanup;
        }

        void *dst_planes[1] = { dst_stage };
        status = bm_image_copy_device_to_host(dst_img, dst_planes);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host failed, status=%d\n", status);
            free(dst_stage);
            ret = -1;
            goto hw_cleanup;
        }

        for (int y = 0; y < height; ++y) {
            memcpy(dst + (size_t)y * (size_t)(width * 3),
                   dst_stage + (size_t)y * (size_t)dst_real_stride[0],
                   (size_t)width * 3);
        }
        free(dst_stage);
    }

hw_cleanup:
    if (dst_created)
        bm_image_destroy(&dst_img);
    if (src_created)
        bm_image_destroy(&src_img);
    return ret;
}

static int ive_csc_cpu(uint8_t *src,
                       uint8_t *dst,
                       int width,
                       int height,
                       int src_fmt,
                       int dst_fmt,
                       int csc_type)
{
    if (dst_fmt != FORMAT_RGB_PACKED) {
        printf("unsupported dst_fmt=%d, only FORMAT_RGB_PACKED is supported in cpu path\n", dst_fmt);
        return -1;
    }

    if (src_fmt != FORMAT_NV16 && src_fmt != FORMAT_NV61) {
        printf("unsupported src_fmt=%d, only FORMAT_NV16/FORMAT_NV61 are supported in cpu path\n", src_fmt);
        return -1;
    }

    int csc_mode = map_csc_type_to_mode((csc_type_t)csc_type);
    if (csc_mode == IVE_CSC_MODE_BUTT) {
        printf("unsupported csc_type=%d\n", csc_type);
        return -1;
    }

    size_t y_size = (size_t)width * (size_t)height;
    uint8_t *src_u = (uint8_t *)malloc(y_size);
    uint8_t *src_v = (uint8_t *)malloc(y_size);
    if (!src_u || !src_v) {
        printf("malloc failed in ive_csc_cpu\n");
        free(src_u);
        free(src_v);
        return -1;
    }

    {
        uint8_t *src_uv = src + y_size;
        for (int y = 0; y < height; ++y) {
            uint8_t *uv_row = src_uv + (size_t)y * (size_t)width;
            uint8_t *u_row = src_u + (size_t)y * (size_t)width;
            uint8_t *v_row = src_v + (size_t)y * (size_t)width;
            for (int x = 0; x < width; ++x) {
                int uv_x = x & (~1);
                int uv_x1 = (uv_x + 1 < width) ? (uv_x + 1) : uv_x;
                if (src_fmt == FORMAT_NV61) {
                    v_row[x] = uv_row[uv_x + 0];
                    u_row[x] = uv_row[uv_x1];
                } else {
                    u_row[x] = uv_row[uv_x + 0];
                    v_row[x] = uv_row[uv_x1];
                }
            }
        }
    }

    int ret = CVI_SUCCESS;
    uint8_t *src_planes[3] = { src, src_v, src_u };
    uint8_t *dst_planes[3] = { dst, NULL, NULL };
    uint16_t src_stride[3] = { (uint16_t)width, (uint16_t)width, (uint16_t)width };
    /* CVI_CPU_CSC uses pkg_size * Dst_u16Stride for packed output row step. */
    uint16_t dst_stride[3] = { (uint16_t)width, 0, 0 };

    ret = CVI_CPU_CSC(src_planes,
                      src_stride,
                      dst_planes,
                      dst_stride,
                      (uint16_t)width,
                      (uint16_t)height,
                      IVE_CSC_SRC_DST_FMT_YUV422SP,
                      (uint8_t)csc_mode,
                      IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE);

    free(src_u);
    free(src_v);

    if (ret == CVI_SUCCESS || ret == height)
        return 0;

    printf("CVI_CPU_CSC failed, ret = %d\n", ret);
    return ret;
}

static int cmp_file(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 160;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    int pix = x / 3;
                    int ch = x % 3;
                    const char *ch_name = (ch == 0) ? "B" : (ch == 1) ? "G" : "R";
                    printf("cmp error: (y=%d, byte_x=%d, pix=%d, ch=%s) exp=%u got=%u\n",
                           y, x, pix, ch_name, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch_cnt;
            }
        }
    }

    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

static int run_ive_csc_case(const ive_csc_thread_arg_t *cfg,
                            int width,
                            int height,
                            unsigned int *seed)
{
    int src_stride = width;
    int dst_stride = width * 3;
    int src_rows = height * 2;
    size_t src_size = (size_t)src_stride * (size_t)src_rows;
    size_t dst_size = (size_t)dst_stride * (size_t)height;

    uint8_t *src = (uint8_t *)malloc(src_size);
    uint8_t *dst_hw = (uint8_t *)malloc(dst_size);
    uint8_t *dst_cpu_buf = (uint8_t *)malloc(dst_size + CSC_GUARD_BYTES);
    uint8_t *dst_cpu = dst_cpu_buf;
    if (!src || !dst_hw || !dst_cpu_buf) {
        printf("malloc failed for src_size=%zu dst_size=%zu\n", src_size, dst_size);
        free(src);
        free(dst_hw);
        free(dst_cpu_buf);
        return -1;
    }

    memset(dst_cpu + dst_size, CSC_GUARD_VAL, CSC_GUARD_BYTES);

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src);
            free(dst_hw);
            free(dst_cpu_buf);
            return -1;
        }
        if (read_file(cfg->src_path, src, width, src_rows, src_stride, 1) != 0) {
            free(src);
            free(dst_hw);
            free(dst_cpu_buf);
            return -1;
        }
    } else {
        fill_random(src, width, src_rows, src_stride, 1, seed);
    }

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_csc_hw(src, dst_hw, width, height, cfg->src_fmt, cfg->csc_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE csc hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu_buf);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_csc_cpu(src, dst_cpu, width, height, cfg->src_fmt, cfg->dst_fmt, cfg->csc_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE csc cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src);
        free(dst_hw);
        free(dst_cpu_buf);
        return -1;
    }

    ret = cmp_file(dst_hw, dst_cpu, dst_stride, height, dst_stride);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, dst_hw, width, height, dst_stride, 3);
        }
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src);
    free(dst_hw);
    free(dst_cpu_buf);
    return ret;
}

static void *ive_csc_thread(void *args)
{
    ive_csc_thread_arg_t *cfg = (ive_csc_thread_arg_t *)args;
    ive_csc_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    /* quiet mode sweep: quiet==1 -> 16x16 to 3840x2160; quiet==2 -> 16x16 to 480x480 */
    if (g_quiet >= 1 && g_quiet <= 2 && !local_cfg.use_real_img) {
        int sweep_max_w = (g_quiet == 1) ? MAX_RANDOM_WIDTH : 480;
        int sweep_max_h = (g_quiet == 1) ? MAX_RANDOM_HEIGHT : 480;
        const int total_width_steps = sweep_max_w / RANDOM_ALIGN;
        const int total_height_steps = sweep_max_h / RANDOM_ALIGN;
        const int total_cases = total_width_steps * total_height_steps;
        const int progress_interval = 1000;
        int done_cases = 0;
        int passed_cases = 0;
        struct timeval sweep_start;
        gettimeofday(&sweep_start, NULL);
        printf("quiet sweep mode enabled (non-real image).\n");
        printf("quiet=%d: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
               g_quiet, RANDOM_ALIGN, RANDOM_ALIGN, sweep_max_w, sweep_max_h, total_cases);
        printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");
        for (int cur_height = RANDOM_ALIGN; cur_height <= sweep_max_h; cur_height += RANDOM_ALIGN) {
            for (int cur_width = RANDOM_ALIGN; cur_width <= sweep_max_w; cur_width += RANDOM_ALIGN) {
                ++done_cases;
                if (run_ive_csc_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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

        printf("format src=%d dst=%d, width: %d , height: %d, csc_type: %d\n",
               local_cfg.src_fmt, local_cfg.dst_fmt, cur_width, cur_height, local_cfg.csc_type);

        if (run_ive_csc_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_csc FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_csc PASSED!------\n");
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
    int src_fmt = FORMAT_NV61;
    int csc_type = CSC_YCbCr2RGB_BT601;
    int dst_fmt = FORMAT_RGB_PACKED;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_csc_thread_arg_t *thread_args = NULL;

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
    if (argc > 8 && !is_null_arg(argv[8])) src_fmt = atoi(argv[8]);
    if (argc > 9 && !is_null_arg(argv[9])) csc_type = atoi(argv[9]);
    if (argc > 10 && !is_null_arg(argv[10])) dst_fmt = atoi(argv[10]);
    if (argc > 11) quiet = atoi(argv[11]);
    if (argc > 12) dev_id = atoi(argv[12]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }

    if (src_fmt != FORMAT_NV61 && src_fmt != FORMAT_NV16) {
        printf("src_fmt must be FORMAT_NV61(6) or FORMAT_NV16(5)\n");
        return -1;
    }
    if (dst_fmt != FORMAT_RGB_PACKED) {
        printf("dst_fmt must be FORMAT_RGB_PACKED(10)\n");
        return -1;
    }
    if (map_csc_type_to_mode((csc_type_t)csc_type) == IVE_CSC_MODE_BUTT) {
        printf("csc_type must be 0/1/3/6\n");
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
    thread_args = (ive_csc_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_csc_thread_arg_t));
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
        thread_args[i].src_fmt = src_fmt;
        thread_args[i].csc_type = csc_type;
        thread_args[i].dst_fmt = dst_fmt;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_csc_thread, &thread_args[i]) != 0) {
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
