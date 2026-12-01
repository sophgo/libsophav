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

extern int CVI_HW_FilterAndCSC(
    uint8_t *pstSrc[], uint16_t Src_u16Stride[],
    uint8_t *pstDst[], uint16_t Dst_u16Stride[],
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint8_t u8Norm,
    uint8_t enSrcType, uint8_t enMode, uint8_t enDstType);

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int csc_type;
    int thrsize;
    int u8norm;
    int src_fmt;
    int dst_fmt;
    const char *src_path;
    const char *dst_path;
} ive_filterandcsc_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static signed char g_filter_mask_5x5[25] = {
    1, 2, 3, 2, 1,
    2, 5, 6, 5, 2,
    3, 6, 8, 6, 3,
    2, 5, 6, 5, 2,
    1, 2, 3, 2, 1
};

static signed char g_filter_mask_3x3_in_5x5[25] = {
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
    printf("%s thread_num loop_num use_real_img width height src dst src_fmt csc_type dst_fmt thrsize u8norm [quiet] [dev_id]\n", prog_name);
    printf("supported src_fmt in this test: FORMAT_NV61(6)\\FORMAT_NV16(5)\n");
    printf("supported dst_fmt in this test: FORMAT_RGB_PACKED(10)\n");
    printf("supported csc_type in this test: 0/1/3/6\n");
    printf("thrsize: 0=3x3, 1=5x5\n");
    printf("u8norm: [0, 15]\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 NULL NULL 6 0 10 0 4 0 0\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/00_352x288_SP422.yuv out/filterandcsc.rgb 6 0 10 0 4 0 0\n", prog_name);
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

static int write_file(const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("failed to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * per_pixel_bytes;
        int row_bytes = (int)fwrite(row, sizeof(uint8_t), expected, fp);
        if (expected != row_bytes) {
            printf("failed to write file %s, expected %d bytes, but write %d bytes\n", file_path, expected, row_bytes);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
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

static int ive_filterandcsc_hw(const uint8_t *src_y,
                               const uint8_t *src_vu,
                               uint8_t *dst,
                               int width,
                               int height,
                               int src_stride_y,
                               int src_stride_uv,
                               int dst_stride_bytes,
                               int src_fmt,
                               int dst_fmt,
                               int thrsize,
                               int u8norm,
                               int csc_type)
{
    if (width > 480) {
        const int tile_w = 480;
        const int uv_height = height;

        for (int x0 = 0; x0 < width; ) {
            int cur_w = width - x0;
            if (cur_w > tile_w)
                cur_w = tile_w;

            size_t tile_y_size = (size_t)cur_w * (size_t)height;
            size_t tile_uv_size = (size_t)cur_w * (size_t)uv_height;
            uint8_t *src_y_tile = (uint8_t *)malloc(tile_y_size);
            uint8_t *src_vu_tile = (uint8_t *)malloc(tile_uv_size);
            uint8_t *dst_tile = (uint8_t *)malloc((size_t)cur_w * (size_t)height * 3);

            if (!src_y_tile || !src_vu_tile || !dst_tile) {
                printf("malloc tile buffers failed in ive_filterandcsc_hw\n");
                free(src_y_tile);
                free(src_vu_tile);
                free(dst_tile);
                return -1;
            }

            for (int y = 0; y < height; ++y) {
                memcpy(src_y_tile + (size_t)y * (size_t)cur_w,
                       src_y + (size_t)y * (size_t)src_stride_y + (size_t)x0,
                       (size_t)cur_w);
            }
            for (int y = 0; y < uv_height; ++y) {
                memcpy(src_vu_tile + (size_t)y * (size_t)cur_w,
                       src_vu + (size_t)y * (size_t)src_stride_uv + (size_t)x0,
                       (size_t)cur_w);
            }

                 if (ive_filterandcsc_hw(src_y_tile, src_vu_tile,
                             dst_tile,
                                    cur_w, height,
                                    cur_w, cur_w,
                             cur_w * 3,
                                    src_fmt, dst_fmt,
                                    thrsize, u8norm, csc_type) != 0) {
                free(src_y_tile);
                free(src_vu_tile);
                  free(dst_tile);
                return -1;
            }

            for (int y = 0; y < height; ++y) {
                memcpy(dst + (size_t)y * (size_t)dst_stride_bytes + (size_t)x0 * 3,
                      dst_tile + (size_t)y * (size_t)(cur_w * 3),
                      (size_t)(cur_w * 3));
            }

            free(src_y_tile);
            free(src_vu_tile);
                 free(dst_tile);
            x0 += cur_w;
        }
        return 0;
    }

    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware filter_and_csc.\n");
        return -1;
    }

    bm_image src_img;
    bm_image dst_img;
    bm_status_t status;
    int src_created = 0;
    int dst_created = 0;
    int ret = 0;

    int src_stride[4] = { src_stride_y, src_stride_uv, 0, 0 };
    int dst_stride[4] = { dst_stride_bytes, 0, 0, 0 };

    bmcv_ive_filter_ctrl attr;
    memset(&attr, 0, sizeof(attr));
    memcpy(attr.as8_mask, thrsize ? g_filter_mask_5x5 : g_filter_mask_3x3_in_5x5, sizeof(attr.as8_mask));
    attr.u8_norm = (uint8_t)u8norm;

    status = bm_image_create(g_bm_handle, height, width, (bm_image_format_ext)src_fmt, DATA_TYPE_EXT_1N_BYTE, &src_img, src_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, (bm_image_format_ext)dst_fmt, DATA_TYPE_EXT_1N_BYTE, &dst_img, dst_stride);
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

    /* Stage input to aligned stride buffers, similar to ive_csc_hw */
    int src_real_stride[4] = {0};
    status = bm_image_get_stride(src_img, src_real_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_get_stride src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    uint8_t *src_y_stage = (uint8_t *)malloc((size_t)src_real_stride[0] * (size_t)height);
    uint8_t *src_uv_stage = (uint8_t *)malloc((size_t)src_real_stride[1] * (size_t)height);
    if (!src_y_stage || !src_uv_stage) {
        printf("malloc src staging failed\n");
        free(src_y_stage);
        free(src_uv_stage);
        ret = -1;
        goto hw_cleanup;
    }

    for (int y = 0; y < height; ++y) {
        memcpy(src_y_stage + (size_t)y * (size_t)src_real_stride[0],
               src_y + (size_t)y * (size_t)src_stride_y,
               (size_t)width);
        memcpy(src_uv_stage + (size_t)y * (size_t)src_real_stride[1],
               src_vu + (size_t)y * (size_t)src_stride_uv,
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

    status = bmcv_ive_filter_and_csc(g_bm_handle, src_img, dst_img, attr, (csc_type_t)csc_type);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_filter_and_csc failed, status=%d\n", status);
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
            memcpy(dst + (size_t)y * (size_t)dst_stride_bytes,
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

static void build_uv444_from_uvf(const uint8_t *buf_uv,
                                 uint8_t *buf_v_444,
                                 uint8_t *buf_u_444,
                                 int width,
                                 int height,
                                 int src_fmt,
                                 int nv61_as_uv);

static int ive_filterandcsc_cpu(const uint8_t *src_y,
                                const uint8_t *src_vu,
                                uint8_t *dst,
                                int width,
                                int height,
                                int src_stride_y,
                                int src_stride_uv,
                                int dst_stride,
                                int src_fmt,
                                int dst_fmt,
                                int thrsize,
                                int u8norm,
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

    const int8_t *mask = thrsize ? g_filter_mask_5x5 : g_filter_mask_3x3_in_5x5;
    const uint16_t w = (uint16_t)width;
    const uint16_t h = (uint16_t)height;
    const int uv_w = width / 2;
    size_t y_size = (size_t)width * (size_t)height;
    size_t uv_plane_size = (size_t)uv_w * (size_t)height;

    uint8_t *buf_y = (uint8_t *)malloc(y_size);
    uint8_t *buf_uv = (uint8_t *)malloc(y_size);
    uint8_t *buf_u_sep = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_v_sep = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_u_filt = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_v_filt = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_v_444 = (uint8_t *)malloc(y_size);
    uint8_t *buf_u_444 = (uint8_t *)malloc(y_size);
    if (!buf_y || !buf_uv || !buf_u_sep || !buf_v_sep ||
        !buf_u_filt || !buf_v_filt ||
        !buf_v_444 || !buf_u_444) {
        printf("malloc failed in ive_filterandcsc_cpu\n");
        free(buf_y);
        free(buf_uv);
        free(buf_u_sep);
        free(buf_v_sep);
        free(buf_u_filt);
        free(buf_v_filt);
        free(buf_v_444);
        free(buf_u_444);
        return -1;
    }

    for (int y = 0; y < height; ++y) {
        memcpy(buf_y + (size_t)y * (size_t)width,
               src_y + (size_t)y * (size_t)src_stride_y,
               (size_t)width);
        memcpy(buf_uv + (size_t)y * (size_t)width,
               src_vu + (size_t)y * (size_t)src_stride_uv,
               (size_t)width);
    }

    (void)CVI_CPU_Filter(buf_y, w, buf_y, w, w, h, (int8_t *)mask, (uint8_t)u8norm);

    /* Unpack interleaved YUV422 UV into separate U/V planes. */
    for (int y = 0; y < h; ++y) {
        const uint8_t *vu_row = buf_uv + (size_t)y * (size_t)w;
        uint8_t *u_row = buf_u_sep + (size_t)y * (size_t)uv_w;
        uint8_t *v_row = buf_v_sep + (size_t)y * (size_t)uv_w;
        for (int x = 0; x < uv_w; ++x) {
            if (src_fmt == FORMAT_NV61) {
                v_row[x] = vu_row[2 * x];
                u_row[x] = vu_row[2 * x + 1];
            } else {
                u_row[x] = vu_row[2 * x];
                v_row[x] = vu_row[2 * x + 1];
            }
        }
    }

    /* Filter U and V planes independently. */
    (void)CVI_CPU_Filter(buf_u_sep, (uint16_t)uv_w, buf_u_filt, (uint16_t)uv_w, (uint16_t)uv_w, h, (int8_t *)mask, (uint8_t)u8norm);
    (void)CVI_CPU_Filter(buf_v_sep, (uint16_t)uv_w, buf_v_filt, (uint16_t)uv_w, (uint16_t)uv_w, h, (int8_t *)mask, (uint8_t)u8norm);

    /* Repack filtered U/V back to interleaved YUV422. */
    for (int y = 0; y < h; ++y) {
        const uint8_t *u_row = buf_u_filt + (size_t)y * (size_t)uv_w;
        const uint8_t *v_row = buf_v_filt + (size_t)y * (size_t)uv_w;
        uint8_t *vu_row = buf_uv + (size_t)y * (size_t)w;
        for (int x = 0; x < uv_w; ++x) {
            if (src_fmt == FORMAT_NV61) {
                vu_row[2 * x]     = v_row[x];
                vu_row[2 * x + 1] = u_row[x];
            } else {
                vu_row[2 * x]     = u_row[x];
                vu_row[2 * x + 1] = v_row[x];
            }
        }
    }

    /* Build UV444 from repacked interleaved UV.
     * After repacking, UV is in VU order (NV61 native).
     * CSC reads V first (uv_row[uv_x]), U second (uv_row[uv_x+1]).
     * So nv61_as_uv=0 to match CSC's NV61 expectation.
     */
    build_uv444_from_uvf(buf_uv, buf_v_444, buf_u_444, width, height, src_fmt, 0);

    {
        uint8_t *src_planes[3] = { buf_y, buf_v_444, buf_u_444 };
        uint8_t *dst_planes[3] = { dst, NULL, NULL };
        uint16_t src_stride_arr[3] = { w, w, w };
        uint16_t dst_stride_arr[3] = { (uint16_t)(dst_stride / 3), 0, 0 };
        int ret = CVI_CPU_CSC(src_planes,
                              src_stride_arr,
                              dst_planes,
                              dst_stride_arr,
                              w,
                              h,
                              IVE_CSC_SRC_DST_FMT_YUV422SP,
                              (uint8_t)csc_mode,
                              IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE);
        free(buf_y);
        free(buf_uv);
        free(buf_u_sep);
        free(buf_v_sep);
        free(buf_u_filt);
        free(buf_v_filt);
        free(buf_v_444);
        free(buf_u_444);

        if (ret == CVI_SUCCESS || ret == 0 || ret == height)
            return 0;

        printf("CVI_CPU_CSC failed, ret=%d\n", ret);
        return -1;
    }
}

static int cmp_file_u8(const uint8_t *got,
                       const uint8_t *exp,
                       int width,
                       int height,
                       int got_stride,
                       int exp_stride)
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

static int find_first_mismatch(const uint8_t *got,
                               const uint8_t *exp,
                               int width,
                               int height,
                               int got_stride,
                               int exp_stride,
                               int *out_y,
                               int *out_x)
{
    for (int y = 0; y < height; ++y) {
        const uint8_t *row_got = got + y * got_stride;
        const uint8_t *row_exp = exp + y * exp_stride;
        for (int x = 0; x < width; ++x) {
            if (row_got[x] != row_exp[x]) {
                *out_y = y;
                *out_x = x;
                return 1;
            }
        }
    }
    return 0;
}

static void build_uv444_from_uvf(const uint8_t *buf_uv,
                                 uint8_t *buf_v_444,
                                 uint8_t *buf_u_444,
                                 int width,
                                 int height,
                                 int src_fmt,
                                 int nv61_as_uv)
{
    for (int y = 0; y < height; ++y) {
        const uint8_t *uv_row = buf_uv + (size_t)y * (size_t)width;
        uint8_t *v_row = buf_v_444 + (size_t)y * (size_t)width;
        uint8_t *u_row = buf_u_444 + (size_t)y * (size_t)width;
        for (int x = 0; x < width; ++x) {
            int uv_x = x & (~1);
            int uv_x1 = (uv_x + 1 < width) ? (uv_x + 1) : uv_x;
            if (src_fmt == FORMAT_NV61) {
                if (nv61_as_uv) {
                    u_row[x] = uv_row[uv_x + 0];
                    v_row[x] = uv_row[uv_x1];
                } else {
                    v_row[x] = uv_row[uv_x + 0];
                    u_row[x] = uv_row[uv_x1];
                }
            } else {
                u_row[x] = uv_row[uv_x + 0];
                v_row[x] = uv_row[uv_x1];
            }
        }
    }
}

static void debug_dump_filterandcsc_window(const ive_filterandcsc_thread_arg_t *cfg,
                                           const uint8_t *src_y,
                                           const uint8_t *src_vu,
                                           int src_stride_y,
                                           int src_stride_uv,
                                           const uint8_t *dst_hw,
                                           const uint8_t *dst_cpu,
                                           int dst_stride,
                                           int width,
                                           int height)
{
    int mm_y = 0;
    int mm_x = 0;
    if (!find_first_mismatch(dst_hw, dst_cpu, width * 3, height, dst_stride, dst_stride, &mm_y, &mm_x))
        return;

    int mm_pix = mm_x / 3;
    int pix_l = mm_pix - 8;
    int pix_r = mm_pix + 8;
    if (pix_l < 0) pix_l = 0;
    if (pix_r >= width) pix_r = width - 1;

    printf("[filterandcsc][debug] first mismatch: y=%d byte_x=%d pix=%d ch=%d\n", mm_y, mm_x, mm_pix, mm_x % 3);

    const int uv_w = width / 2;
    size_t y_size = (size_t)width * (size_t)height;
    size_t uv_plane_size = (size_t)uv_w * (size_t)height;
    uint8_t *buf_y = (uint8_t *)malloc(y_size);
    uint8_t *buf_uv = (uint8_t *)malloc(y_size);
    uint8_t *buf_u_sep = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_v_sep = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_u_filt = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_v_filt = (uint8_t *)malloc(uv_plane_size);
    uint8_t *buf_u_444 = (uint8_t *)malloc(y_size);
    uint8_t *buf_v_444 = (uint8_t *)malloc(y_size);
    uint8_t *dst_dbg = (uint8_t *)malloc((size_t)dst_stride * (size_t)height);
    uint8_t *dst_dbg_alt = (uint8_t *)malloc((size_t)dst_stride * (size_t)height);
    if (!buf_y || !buf_uv || !buf_u_sep || !buf_v_sep ||
        !buf_u_filt || !buf_v_filt ||
        !buf_u_444 || !buf_v_444 ||
        !dst_dbg || !dst_dbg_alt) {
        free(buf_y);
        free(buf_uv);
        free(buf_u_sep);
        free(buf_v_sep);
        free(buf_u_filt);
        free(buf_v_filt);
        free(buf_u_444);
        free(buf_v_444);
        free(dst_dbg);
        free(dst_dbg_alt);
        return;
    }

    for (int y = 0; y < height; ++y) {
        memcpy(buf_y + (size_t)y * (size_t)width,
               src_y + (size_t)y * (size_t)src_stride_y,
               (size_t)width);
        memcpy(buf_uv + (size_t)y * (size_t)width,
               src_vu + (size_t)y * (size_t)src_stride_uv,
               (size_t)width);
    }

    {
        const int8_t *mask = cfg->thrsize ? g_filter_mask_5x5 : g_filter_mask_3x3_in_5x5;
        (void)CVI_CPU_Filter(buf_y, (uint16_t)width, buf_y, (uint16_t)width,
                             (uint16_t)width, (uint16_t)height, (int8_t *)mask, (uint8_t)cfg->u8norm);

        /* Unpack interleaved YUV422 UV into separate U/V planes. */
        for (int y = 0; y < height; ++y) {
            const uint8_t *vu_row = buf_uv + (size_t)y * (size_t)width;
            uint8_t *u_row = buf_u_sep + (size_t)y * (size_t)uv_w;
            uint8_t *v_row = buf_v_sep + (size_t)y * (size_t)uv_w;
            for (int x = 0; x < uv_w; ++x) {
                if (cfg->src_fmt == FORMAT_NV61) {
                    v_row[x] = vu_row[2 * x];
                    u_row[x] = vu_row[2 * x + 1];
                } else {
                    u_row[x] = vu_row[2 * x];
                    v_row[x] = vu_row[2 * x + 1];
                }
            }
        }

        /* Filter U and V planes independently. */
        (void)CVI_CPU_Filter(buf_u_sep, (uint16_t)uv_w, buf_u_filt, (uint16_t)uv_w,
                             (uint16_t)uv_w, (uint16_t)height, (int8_t *)mask, (uint8_t)cfg->u8norm);
        (void)CVI_CPU_Filter(buf_v_sep, (uint16_t)uv_w, buf_v_filt, (uint16_t)uv_w,
                             (uint16_t)uv_w, (uint16_t)height, (int8_t *)mask, (uint8_t)cfg->u8norm);

        /* Repack filtered U/V back to interleaved YUV422. */
        for (int y = 0; y < height; ++y) {
            const uint8_t *u_row = buf_u_filt + (size_t)y * (size_t)uv_w;
            const uint8_t *v_row = buf_v_filt + (size_t)y * (size_t)uv_w;
            uint8_t *vu_row = buf_uv + (size_t)y * (size_t)width;
            for (int x = 0; x < uv_w; ++x) {
                if (cfg->src_fmt == FORMAT_NV61) {
                    vu_row[2 * x]     = v_row[x];
                    vu_row[2 * x + 1] = u_row[x];
                } else {
                    vu_row[2 * x]     = u_row[x];
                    vu_row[2 * x + 1] = v_row[x];
                }
            }
        }

                /* Build UV444 from repacked interleaved UV.
         * After repacking, UV is in VU order (NV61 native).
         * CSC reads V first (uv_row[uv_x]), U second (uv_row[uv_x+1]).
         * So nv61_as_uv=0 to match CSC's NV61 expectation.
         */
        build_uv444_from_uvf(buf_uv, buf_v_444, buf_u_444,
                             width, height, cfg->src_fmt, 0);

        int csc_mode = map_csc_type_to_mode((csc_type_t)cfg->csc_type);
        uint8_t *src_planes[3] = { buf_y, buf_v_444, buf_u_444 };
        uint8_t *dst_planes[3] = { dst_dbg, NULL, NULL };
        uint16_t src_stride_arr[3] = { (uint16_t)width, (uint16_t)width, (uint16_t)width };
        uint16_t dst_stride_arr[3] = { (uint16_t)(dst_stride / 3), 0, 0 };
        (void)CVI_CPU_CSC(src_planes, src_stride_arr, dst_planes, dst_stride_arr,
                          (uint16_t)width, (uint16_t)height,
                          IVE_CSC_SRC_DST_FMT_YUV422SP,
                          (uint8_t)csc_mode,
                          IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE);

        if (cfg->src_fmt == FORMAT_NV61) {
            build_uv444_from_uvf(buf_uv, buf_v_444, buf_u_444,
                                 width, height, cfg->src_fmt, 0);
            src_planes[0] = buf_y;
            src_planes[1] = buf_v_444;
            src_planes[2] = buf_u_444;
            dst_planes[0] = dst_dbg_alt;
            (void)CVI_CPU_CSC(src_planes, src_stride_arr, dst_planes, dst_stride_arr,
                              (uint16_t)width, (uint16_t)height,
                              IVE_CSC_SRC_DST_FMT_YUV422SP,
                              (uint8_t)csc_mode,
                              IVE_CSC_SRC_DST_FMT_U8C3_PACKAGE);
            build_uv444_from_uvf(buf_uv, buf_v_444, buf_u_444,
                                 width, height, cfg->src_fmt, 1);
        }
    }

    {
        const uint8_t *src_y_row = src_y + (size_t)mm_y * (size_t)src_stride_y;
        const uint8_t *src_uv_row = src_vu + (size_t)mm_y * (size_t)src_stride_uv;
        const uint8_t *y_f_row = buf_y + (size_t)mm_y * (size_t)width;
        const uint8_t *uv_f_row = buf_uv + (size_t)mm_y * (size_t)width;
        const uint8_t *v_row = buf_v_444 + (size_t)mm_y * (size_t)width;
        const uint8_t *u_row = buf_u_444 + (size_t)mm_y * (size_t)width;
        const uint8_t *hw_row = dst_hw + (size_t)mm_y * (size_t)dst_stride;
        const uint8_t *cpu_row = dst_dbg + (size_t)mm_y * (size_t)dst_stride;
        const uint8_t *cpu_alt_row = dst_dbg_alt + (size_t)mm_y * (size_t)dst_stride;

        if (cfg->src_fmt == FORMAT_NV61) {
            long long sad_cur = 0;
            long long sad_alt = 0;
            for (int x = pix_l; x <= pix_r; ++x) {
                int b = 3 * x;
                int g = b + 1;
                int r = b + 2;
                sad_cur += llabs((long long)hw_row[b] - (long long)cpu_row[b]);
                sad_cur += llabs((long long)hw_row[g] - (long long)cpu_row[g]);
                sad_cur += llabs((long long)hw_row[r] - (long long)cpu_row[r]);
                sad_alt += llabs((long long)hw_row[b] - (long long)cpu_alt_row[b]);
                sad_alt += llabs((long long)hw_row[g] - (long long)cpu_alt_row[g]);
                sad_alt += llabs((long long)hw_row[r] - (long long)cpu_alt_row[r]);
            }
            printf("[filterandcsc][debug] NV61 mapping SAD in window: asUV=%lld asVU=%lld\n",
                   sad_cur, sad_alt);
        }

        printf("[filterandcsc][debug] pixel window: [%d, %d]\n", pix_l, pix_r);
        for (int x = pix_l; x <= pix_r; ++x) {
            int b = 3 * x;
            int g = b + 1;
            int r = b + 2;
            printf("[filterandcsc][debug] x=%d srcY=%u srcUV=(%u,%u) yF=%u uvF=(%u,%u) V=%u U=%u hw=(%u,%u,%u) cpuUV=(%u,%u,%u)",
                   x,
                   src_y_row[x],
                   src_uv_row[x & (~1)], src_uv_row[(x & (~1)) + 1 < width ? (x & (~1)) + 1 : (x & (~1))],
                   y_f_row[x],
                   uv_f_row[x & (~1)], uv_f_row[(x & (~1)) + 1 < width ? (x & (~1)) + 1 : (x & (~1))],
                   v_row[x], u_row[x],
                   hw_row[b], hw_row[g], hw_row[r],
                   cpu_row[b], cpu_row[g], cpu_row[r]);
            if (cfg->src_fmt == FORMAT_NV61) {
                printf(" cpuVU=(%u,%u,%u)", cpu_alt_row[b], cpu_alt_row[g], cpu_alt_row[r]);
            }
            printf("\n");
        }
    }

    free(buf_y);
    free(buf_uv);
    free(buf_u_sep);
    free(buf_v_sep);
    free(buf_u_filt);
    free(buf_v_filt);
    free(buf_u_444);
    free(buf_v_444);
    free(dst_dbg);
    free(dst_dbg_alt);
}

static int run_ive_filterandcsc_case(const ive_filterandcsc_thread_arg_t *cfg,
                                     int width,
                                     int height,
                                     unsigned int *seed)
{
    int src_stride[4] = {0};
    int dst_stride[4] = {0};
    bm_ive_image_calc_stride(g_bm_handle, height, width, (bm_image_format_ext)cfg->src_fmt, DATA_TYPE_EXT_1N_BYTE, src_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, (bm_image_format_ext)cfg->dst_fmt, DATA_TYPE_EXT_1N_BYTE, dst_stride);

    const int uv_height = height;
    const size_t src_y_size = (size_t)src_stride[0] * (size_t)height;
    const size_t src_uv_size = (size_t)src_stride[1] * (size_t)uv_height;
    const size_t dst_size = (size_t)dst_stride[0] * (size_t)height;

    uint8_t *src_y = (uint8_t *)malloc(src_y_size);
    uint8_t *src_vu = (uint8_t *)malloc(src_uv_size);
    uint8_t *dst_hw = (uint8_t *)calloc(dst_size, 1);
    uint8_t *dst_cpu = (uint8_t *)calloc(dst_size, 1);

    if (!src_y || !src_vu || !dst_hw || !dst_cpu) {
        printf("malloc failed in run_ive_filterandcsc_case\n");
        free(src_y);
        free(src_vu);
        free(dst_hw);
        free(dst_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src_y);
            free(src_vu);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src_y, width, height, src_stride[0], 1) != 0) {
            free(src_y);
            free(src_vu);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
        FILE *fp = fopen(cfg->src_path, "rb");
        if (!fp) {
            printf("failed to open input file %s\n", cfg->src_path);
            free(src_y);
            free(src_vu);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
        if (fseek(fp, (long)((size_t)width * (size_t)height), SEEK_SET) != 0) {
            fclose(fp);
            printf("failed to seek input file %s\n", cfg->src_path);
            free(src_y);
            free(src_vu);
            free(dst_hw);
            free(dst_cpu);
            return -1;
        }
        for (int y = 0; y < uv_height; ++y) {
            size_t n = fread(src_vu + y * src_stride[1], 1, (size_t)width, fp);
            if (n != (size_t)width) {
                fclose(fp);
                printf("failed to read uv plane from %s\n", cfg->src_path);
                free(src_y);
                free(src_vu);
                free(dst_hw);
                free(dst_cpu);
                return -1;
            }
        }
        fclose(fp);
    } else {
        fill_random(src_y, width, height, src_stride[0], 1, seed);
        fill_random(src_vu, width, uv_height, src_stride[1], 1, seed);
    }

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_filterandcsc_hw(src_y, src_vu,
                                  dst_hw,
                                  width, height,
                                  src_stride[0], src_stride[1],
                                  dst_stride[0],
                                  cfg->src_fmt, cfg->dst_fmt,
                                  cfg->thrsize, cfg->u8norm, cfg->csc_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE filter_and_csc hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0)
        goto cleanup;

    gettimeofday(&t1, NULL);
    ret = ive_filterandcsc_cpu(src_y, src_vu,
                               dst_cpu,
                               width, height,
                               src_stride[0], src_stride[1],
                               dst_stride[0],
                               cfg->src_fmt, cfg->dst_fmt,
                               cfg->thrsize, cfg->u8norm, cfg->csc_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE filter_and_csc cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0)
        goto cleanup;

    ret = cmp_file_u8(dst_hw, dst_cpu, width * 3, height, dst_stride[0], dst_stride[0]);

    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            if (write_file(cfg->dst_path, dst_hw, width, height, dst_stride[0], 3) != 0)
                ret = -1;
        }
    } else {
        if (!g_quiet) {
            printf("Hardware and IVE results mismatch\n");
            debug_dump_filterandcsc_window(cfg,
                                           src_y,
                                           src_vu,
                                           src_stride[0],
                                           src_stride[1],
                                           dst_hw,
                                           dst_cpu,
                                           dst_stride[0],
                                           width,
                                           height);
        }
    }

cleanup:
    free(src_y);
    free(src_vu);
    free(dst_hw);
    free(dst_cpu);
    return ret;
}

static void *ive_filterandcsc_thread(void *args)
{
    ive_filterandcsc_thread_arg_t *cfg = (ive_filterandcsc_thread_arg_t *)args;
    ive_filterandcsc_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_filterandcsc_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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

        if (cur_width < 16)
            cur_width = 16;
        if (cur_height < 16)
            cur_height = 16;

         printf("format src=%d dst=%d, width=%d, height=%d, csc_type=%d, thrsize=%d, u8norm=%d\n",
               local_cfg.src_fmt, local_cfg.dst_fmt,
               cur_width, cur_height,
             local_cfg.csc_type, local_cfg.thrsize, local_cfg.u8norm);

        if (run_ive_filterandcsc_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_filterandcsc FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_filterandcsc PASSED!------\n");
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
    int src_fmt = FORMAT_NV61;
    int csc_type = CSC_YCbCr2RGB_BT601;
    int dst_fmt = FORMAT_RGB_PACKED;
    int thrsize = 0;
    int u8norm = 4;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_filterandcsc_thread_arg_t *thread_args = NULL;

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
    if (argc > 11 && !is_null_arg(argv[11])) thrsize = atoi(argv[11]);
    if (argc > 12 && !is_null_arg(argv[12])) u8norm = atoi(argv[12]);
    if (argc > 13) quiet = atoi(argv[13]);
    if (argc > 14) dev_id = atoi(argv[14]);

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
        printf("csc_type=%d is not supported in this test, use 0/1/3/6\n", csc_type);
        return -1;
    }
    if (thrsize < 0 || thrsize > 1) {
        printf("thrsize must be 0(3x3) or 1(5x5)\n");
        return -1;
    }
    if (u8norm < 0 || u8norm > 15) {
        printf("u8norm must be in [0, 15]\n");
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
    thread_args = (ive_filterandcsc_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_filterandcsc_thread_arg_t));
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
        thread_args[i].csc_type = csc_type;
        thread_args[i].thrsize = thrsize;
        thread_args[i].u8norm = u8norm;
        thread_args[i].src_fmt = src_fmt;
        thread_args[i].dst_fmt = dst_fmt;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_filterandcsc_thread, &thread_args[i]) != 0) {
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
