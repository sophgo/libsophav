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
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int use_real_img;
    int u8norm;
    int fmt_id; /* 1..6 selector; format below is the derived bm enum */
    bm_image_format_ext format;
    const char *src_path;
    const char *dst_path;
} ive_filter_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static signed char g_filter_mask[25] = {
        0, 0, 0, 0, 0,
        0, 1, 2, 1, 0,
        0, 2, 4, 2, 0,
        0, 1, 2, 1, 0,
        0, 0, 0, 0, 0,
};

static signed char g_filter_9x9_mask[81] = {
    0, 0, 1, 2, 2, 2, 1, 0, 0,
    0, 2, 7, 13, 10, 13, 7, 2, 0,
    1, 7, 27, 54, 36, 54, 27, 7, 1,
    2, 13, 54, 110, 71, 110, 54, 13, 2,
    2, 10, 36, 71, 46, 71, 36, 10, 2,
    2, 13, 54, 110, 71, 110, 54, 13, 2,
    1, 7, 27, 54, 36, 54, 27, 7, 1,
    0, 2, 7, 13, 10, 13, 7, 2, 0,
    0, 0, 1, 2, 2, 2, 1, 0, 0
};

typedef enum {
    FILTER_API_LEGACY = 0,
    FILTER_API_EXT = 1,
} filter_api_type_t;

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height fmt_id src dst u8norm [quiet] [dev_id]\n", prog_name);
    printf("fmt_id: 1=GRAY, 2=YUV444P, 3=NV12, 4=NV21, 5=NV16, 6=NV61\n");
    printf("u8norm: right shift normalization parameter [0, 15]\n");
    printf("when use_real_img = 1, src is a packed planar/semi-planar file and dst is optional.\n");
    printf("quiet=1 enables the 16-aligned size sweep (16..3840 x 16..2160, 32400 cases).\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 1 NULL NULL 4           # GRAY\n", prog_name);
    printf("%s 1 1 0 0 0 3 NULL NULL 4 1 0            # NV12 full-size sweep\n", prog_name);
    printf("%s 1 1 0 960 1440 5 NULL NULL 4          # NV16 multi-tile\n", prog_name);
    printf("%s 1 1 1 352 288 1 ive_data/gray.yuv out/res.yuv 7 0 0\n", prog_name);
}

#ifdef MEDIA_V3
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
#endif

static void fill_random_u8(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = buffer + i * stride;
        for (int j = 0; j < width; j++) {
            row[j] = (uint8_t)(rand_r(seed) & 0xFF);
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

static int cmp_file_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int stride, const char *prefix)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;

    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: %s(y=%d, x=%d) exp=%u got=%u\n", prefix, y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: %stoo many mismatches, suppressing further logs...\n", prefix);
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }

    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error: %s%d mismatches (quiet mode)\n", prefix, mismatch_cnt);
        return -1;
    }
    return 0;
}

/* ---------- One-shot diagnostic: split mismatches border vs interior ----------
   For a ksize=9 (radius=4) kernel, a pixel has a fully in-bounds neighborhood iff
   it is >= radius from every edge. If only border pixels mismatch while the
   interior is clean, the HW differs from the CPU reference only in border
   handling (CPU replicate-pads; suspect HW zero-pads). If interior pixels also
   mismatch, the core convolution / mask layout differs (ksize-9 path issue). */
static void diag_compare(const uint8_t *got, const uint8_t *exp, const uint8_t *src,
                         int width, int height, int stride, int radius)
{
    int border_mm = 0, interior_mm = 0, interior_total = 0;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            int interior = (x >= radius) && (x < width - radius) &&
                           (y >= radius) && (y < height - radius);
            if (interior) {
                interior_total++;
                interior_mm += (got[y * stride + x] != exp[y * stride + x]);
            } else {
                border_mm += (got[y * stride + x] != exp[y * stride + x]);
            }
        }
    }
    printf("[DIAG] radius=%d  border-band mismatches=%d | interior(%d px) mismatches=%d\n",
           radius, border_mm, interior_total, interior_mm);
    if (interior_mm == 0 && border_mm > 0)
        printf("[DIAG] VERDICT: BORDER-ONLY -> HW border policy differs from CPU replicate-padding\n");
    else if (interior_mm > 0)
        printf("[DIAG] VERDICT: GLOBAL -> core convolution/mask-layout differs (ksize-9 path), not just borders\n");
    else
        printf("[DIAG] VERDICT: CLEAN (no mismatch)\n");

    /* dump one fully-interior pixel's ksize x ksize window so the value can be
       verified by hand: an in-bounds window => CPU and HW must agree here */
    if (width > 2 * radius && height > 2 * radius) {
        int cx = width / 2, cy = height / 2;
        printf("[DIAG] center(%d,%d) hw=%u cpu=%u  (full in-bounds %dx%d window):\n",
               cx, cy, got[cy * stride + cx], exp[cy * stride + cx],
               2 * radius + 1, 2 * radius + 1);
        for (int dy = -radius; dy <= radius; dy++) {
            printf("[DIAG]   ");
            for (int dx = -radius; dx <= radius; dx++)
                printf("%3u ", src[(cy + dy) * stride + (cx + dx)]);
            printf("\n");
        }
    }
    printf("[DIAG] done\n");
}

static int num_planes_for_format(bm_image_format_ext fmt)
{
    if (fmt == FORMAT_GRAY) return 1;
    if (fmt == FORMAT_YUV444P || fmt == FORMAT_RGBP_SEPARATE || fmt == FORMAT_BGRP_SEPARATE) return 3;
    return 2; /* NV12, NV21, NV16, NV61 */
}

static int uv_height_for_format(bm_image_format_ext fmt, int height)
{
    if (fmt == FORMAT_NV12 || fmt == FORMAT_NV21)
        return height / 2;
    if (fmt == FORMAT_NV16 || fmt == FORMAT_NV61)
        return height;
    return 0;
}

/* ---------- format-id selector (the argv[6] code) ----------
 * 1=GRAY, 2=YUV444, 3=NV12, 4=NV21, 5=NV16, 6=NV61.
 * Maps the clean 1..6 code to the bm_image_format_ext enum bm_image_create wants. */
static bm_image_format_ext fmt_id_to_bm(int id)
{
    switch (id) {
        case 1: return FORMAT_GRAY;
        case 2: return FORMAT_YUV444P;
        case 3: return FORMAT_NV12;
        case 4: return FORMAT_NV21;
        case 5: return FORMAT_NV16;
        case 6: return FORMAT_NV61;
        default: return (bm_image_format_ext)0;
    }
}

static const char *fmt_id_name(int id)
{
    static const char *names[] = {"?", "GRAY", "YUV444P", "NV12", "NV21", "NV16", "NV61"};
    return (id >= 1 && id <= 6) ? names[id] : "?";
}

/* ---------- measured fixed chroma kernels (HW does NOT use the configured 5x5
 * mask for semi-planar chroma; these are hardwired in the HW chroma path and were
 * measured via diag=3 impulse response on the verified nv12/nv16 cmodels) ---------- */

/* 4:2:0 chroma (NV12/NV21): fixed 2x2 [[9,3],[3,1]]/16, anchored up-left, reads
 * r,r+1 / c,c+1; bottom/right replicate. Applied per U/V at W/2 x H/2. */
static inline unsigned chroma_2x2(const uint8_t *p, int r, int c, int h, int w, int stride)
{
    int r0 = r, r1 = (r + 1 < h) ? r + 1 : h - 1;
    int c0 = c, c1 = (c + 1 < w) ? c + 1 : w - 1;
    unsigned v = 9u * p[r0 * stride + c0]
               + 3u * p[r0 * stride + c1]
               + 3u * p[r1 * stride + c0]
               + 1u * p[r1 * stride + c1];
    return v >> 4;
}

/* 4:2:2 chroma (NV16/NV61): fixed 3x2 [[3,1],[6,2],[3,1]]/16 = [1,2,1]⊗[3,1],
 * reads r-1,r,r+1 / c,c+1; top/bottom/right replicate. Applied per U/V at W/2 x H.
 * The 3-tap vertical reflects 4:2:2 having NO vertical subsample (vs 4:2:0's 2-tap). */
static inline unsigned chroma_3x2(const uint8_t *p, int r, int c, int h, int w, int stride)
{
    int r0 = (r - 1 >= 0) ? r - 1 : 0;
    int r1 = r;
    int r2 = (r + 1 < h) ? r + 1 : h - 1;
    int c0 = c, c1 = (c + 1 < w) ? c + 1 : w - 1;
    unsigned v = 3u * p[r0 * stride + c0]
               + 1u * p[r0 * stride + c1]
               + 6u * p[r1 * stride + c0]
               + 2u * p[r1 * stride + c1]
               + 3u * p[r2 * stride + c0]
               + 1u * p[r2 * stride + c1];
    return v >> 4;
}

/* ---------- Unified hardware filter: handles GRAY / semi-planar / 3-plane ---------- */
static int ive_filter_hw(uint8_t *src_planes[], uint8_t *dst_planes[],
                          int width, int height, int u8norm,
                          bm_image_format_ext fmt, filter_api_type_t api_type)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware filter.\n");
        return -1;
    }

    bm_image src_img, dst_img;
    bmcv_ive_filter_ctrl attr;
    bmcv_ive_filter_ext_ctrl attr_ext;
    bm_status_t status;
    int ret = 0;
    int src_created = 0, dst_created = 0;
    int nplanes = num_planes_for_format(fmt);
    char fmt_str[32];

    memset(&attr, 0, sizeof(attr));
    memset(&attr_ext, 0, sizeof(attr_ext));
    memcpy(attr.as8_mask, g_filter_mask, sizeof(attr.as8_mask));
    memcpy(attr_ext.mask, g_filter_9x9_mask, sizeof(g_filter_9x9_mask));
    attr.u8_norm = (uint8_t)u8norm;
    attr_ext.norm = (uint8_t)u8norm;
    attr_ext.ksize = 9;

    status = bm_image_create(g_bm_handle, height, width, fmt, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        return -1;
    }
    src_created = 1;

    status = bm_image_create(g_bm_handle, height, width, fmt, DATA_TYPE_EXT_1N_BYTE, &dst_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create dst failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }
    dst_created = 1;

    status = bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }

    status = bm_image_alloc_dev_mem(dst_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem dst failed, status=%d\n", status);
        ret = -1;
        goto cleanup;
    }

    {
        void *sp[3] = { src_planes[0], nplanes > 1 ? src_planes[1] : NULL, nplanes > 2 ? src_planes[2] : NULL };
        status = bm_image_copy_host_to_device(src_img, sp);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
            ret = -1;
            goto cleanup;
        }
    }

    if (api_type == FILTER_API_LEGACY) {
        status = bmcv_ive_filter(g_bm_handle, src_img, dst_img, attr);
    } else {
        status = bmcv_ive_filter_ext(g_bm_handle, src_img, dst_img, attr_ext);
    }
    if (status != BM_SUCCESS) {
        format_to_str(fmt, fmt_str);
        printf("filter hw failed for format=%s, status=%d\n", fmt_str, status);
        ret = -1;
        goto cleanup;
    }

    {
        void *dp[3] = { dst_planes[0], nplanes > 1 ? dst_planes[1] : NULL, nplanes > 2 ? dst_planes[2] : NULL };
        status = bm_image_copy_device_to_host(dst_img, dp);
        if (status != BM_SUCCESS) {
            printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
            ret = -1;
            goto cleanup;
        }
    }

cleanup:
    if (dst_created) bm_image_destroy(&dst_img);
    if (src_created) bm_image_destroy(&src_img);
    return ret;
}

/* Select mask based on API type: legacy uses 5×5 (padded to 9×9 on MEDIA_V3), ext uses 9×9 */
static int8_t *select_mask(filter_api_type_t api_type)
{
    if (api_type == FILTER_API_LEGACY) {
#ifdef MEDIA_V3
        static __thread signed char legacy_mask_9x9[81];
        static __thread int inited = 0;
        if (!inited) {
            for (int ky = 0; ky < 5; ++ky)
                for (int kx = 0; kx < 5; ++kx)
                    legacy_mask_9x9[(ky + 2) * 9 + (kx + 2)] = g_filter_mask[ky * 5 + kx];
            inited = 1;
        }
        return (int8_t *)legacy_mask_9x9;
#else
        return (int8_t *)g_filter_mask;
#endif
    }
    return (int8_t *)g_filter_9x9_mask;
}

/* ---------- Unified CPU filter: handles GRAY / semi-planar / 3-plane ---------- */
static void ive_filter_cpu(uint8_t *src_planes[], uint8_t *dst_planes[],
                            int width, int height, int stride,
                            int u8norm, bm_image_format_ext fmt,
                            filter_api_type_t api_type)
{
    int nplanes = num_planes_for_format(fmt);
    int8_t *mask = select_mask(api_type);

    if (nplanes == 1) {
        /* GRAY: single plane */
        CVI_CPU_Filter(src_planes[0], (uint16_t)stride, dst_planes[0], (uint16_t)stride,
                       (uint16_t)width, (uint16_t)height, mask, (uint8_t)u8norm);
        return;
    }

    if (nplanes == 3) {
        /* 3-plane (YUV444P, RGBP_SEPARATE, BGRP_SEPARATE): each plane independently */
        for (int p = 0; p < 3; p++) {
            CVI_CPU_Filter(src_planes[p], (uint16_t)stride, dst_planes[p], (uint16_t)stride,
                           (uint16_t)width, (uint16_t)height, mask, (uint8_t)u8norm);
        }
        return;
    }

    /* Semi-planar (NV12/NV21/NV16/NV61).
     * HW chroma path uses a FIXED measured kernel (NOT the configured 5x5 mask):
     *   4:2:0 (NV12/NV21): 2x2 [[9,3],[3,1]]/16 at W/2 x H/2, reads r,r+1 / c,c+1.
     *   4:2:2 (NV16/NV61): 3x2 [[3,1],[6,2],[3,1]]/16 at W/2 x H, reads r-1,r,r+1 / c,c+1.
     * U and V use the same kernel -> VU vs UV byte order is transparent (the driver
     * maps NV12/NV21->YUV420SP and NV16/NV61->YUV422SP, never sets reg_img_in_uv_swap).
     * Byte order: NV12/NV16 = UV (byte 2j=U, 2j+1=V); NV21/NV61 = VU (byte 2j=V, 2j+1=U). */
    int uv_h = uv_height_for_format(fmt, height);
    int w2 = width / 2;
    int v_first = (fmt == FORMAT_NV21 || fmt == FORMAT_NV61);
    int u_ofs = v_first ? 1 : 0;   /* byte offset of U within each UV pair */
    int v_ofs = v_first ? 0 : 1;
    int is_422 = (fmt == FORMAT_NV16 || fmt == FORMAT_NV61);

    /* Y plane: configured mask (same as the gray path) */
    CVI_CPU_Filter(src_planes[0], (uint16_t)stride, dst_planes[0], (uint16_t)stride,
                   (uint16_t)width, (uint16_t)height, mask, (uint8_t)u8norm);

    /* deinterleave UV into U, V (each W/2 x uv_h, compact stride = w2) */
    uint8_t *U = (uint8_t *)malloc((size_t)w2 * uv_h);
    uint8_t *V = (uint8_t *)malloc((size_t)w2 * uv_h);
    if (!U || !V) { free(U); free(V); return; }
    for (int i = 0; i < uv_h; i++) {
        const uint8_t *uvrow = src_planes[1] + i * stride;
        uint8_t *urow = U + i * w2, *vrow = V + i * w2;
        for (int j = 0; j < w2; j++) {
            urow[j] = uvrow[2 * j + u_ofs];
            vrow[j] = uvrow[2 * j + v_ofs];
        }
    }

    /* apply the measured fixed chroma kernel per component, reinterleave into dst UV */
    for (int i = 0; i < uv_h; i++) {
        uint8_t *uvrow = dst_planes[1] + i * stride;
        for (int j = 0; j < w2; j++) {
            unsigned uo = is_422 ? chroma_3x2(U, i, j, uv_h, w2, w2)
                                 : chroma_2x2(U, i, j, uv_h, w2, w2);
            unsigned vo = is_422 ? chroma_3x2(V, i, j, uv_h, w2, w2)
                                 : chroma_2x2(V, i, j, uv_h, w2, w2);
            uvrow[2 * j + u_ofs] = (uint8_t)uo;
            uvrow[2 * j + v_ofs] = (uint8_t)vo;
        }
    }
    free(U); free(V);
}

/* ---------- Test one API variant (legacy or ext): hw + cpu + compare ---------- */
static int run_api_test(const char *api_desc, uint8_t *src_p[], uint8_t *dst_hw_p[],
                         uint8_t *dst_cpu_p[], int width, int height, int stride,
                         int plane_h[], int nplanes, int u8norm,
                         bm_image_format_ext fmt, filter_api_type_t api_type,
                         const char *fmt_str)
{
    struct timeval t1, t2;

    gettimeofday(&t1, NULL);
    int hw_ret = ive_filter_hw(src_p, dst_hw_p, width, height, u8norm, fmt, api_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("%s (%s) hardware using time = %ld(us)\n", api_desc, fmt_str, TIME_COST_US(t1, t2));

    if (hw_ret != 0) {
        printf("%s (%s) hw execution failed\n", api_desc, fmt_str);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ive_filter_cpu(src_p, dst_cpu_p, width, height, stride, u8norm, fmt, api_type);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("%s (%s) cmodel using time = %ld(us)\n", api_desc, fmt_str, TIME_COST_US(t1, t2));

    int cmp_fail = 0;
    for (int p = 0; p < nplanes; p++) {
        char prefix[32];
        snprintf(prefix, sizeof(prefix), "plane[%d] ", p);
        if (cmp_file_u8(dst_hw_p[p], dst_cpu_p[p], width, plane_h[p], stride, prefix) != 0)
            cmp_fail = 1;
    }
    /* one-shot region diagnostic: only the ext (ksize=9) path is in question */
    if (api_type == FILTER_API_EXT)
        diag_compare(dst_hw_p[0], dst_cpu_p[0], src_p[0], width, plane_h[0], stride, 4);
    if (!g_quiet) {
        if (!cmp_fail)
            printf("%s (%s) compare with CPU succeeded\n", api_desc, fmt_str);
        else
            printf("%s (%s) compare with CPU failed\n", api_desc, fmt_str);
    }
    return cmp_fail ? -1 : 0;
}

static int run_ive_filter_case(const ive_filter_thread_arg_t *cfg, int width, int height, unsigned int *seed)
{
    bm_image_format_ext fmt = cfg->format;
    int stride = width;
    int nplanes = num_planes_for_format(fmt);
    int uv_h = uv_height_for_format(fmt, height);

    /* Plane heights: plane 0 = height, plane 1 = uv_h (semi-planar) or height (3-plane), plane 2 = height */
    int plane_h[3] = { height, 0, 0 };
    if (nplanes == 2)
        plane_h[1] = uv_h;
    else if (nplanes == 3)
        plane_h[1] = plane_h[2] = height;

    /* Allocate src / dst_hw / dst_cpu for each plane */
    uint8_t *src_p[3] = { NULL, NULL, NULL };
    uint8_t *dst_hw_p[3] = { NULL, NULL, NULL };
    uint8_t *dst_cpu_p[3] = { NULL, NULL, NULL };
    int ret = 0;

    for (int p = 0; p < nplanes; p++) {
        size_t sz = (size_t)stride * plane_h[p];
        src_p[p] = (uint8_t *)malloc(sz);
        dst_hw_p[p] = (uint8_t *)malloc(sz);
        dst_cpu_p[p] = (uint8_t *)malloc(sz);
        if (!src_p[p] || !dst_hw_p[p] || !dst_cpu_p[p]) {
            printf("malloc failed\n");
            ret = -1;
            goto cleanup;
        }
    }

    /* Fill or read data */
    if (cfg->use_real_img) {
        FILE *fp;
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            ret = -1;
            goto cleanup;
        }
        fp = fopen(cfg->src_path, "rb");
        if (fp == NULL) {
            printf("failed to open file %s\n", cfg->src_path);
            ret = -1;
            goto cleanup;
        }
        for (int p = 0; p < nplanes; p++) {
            for (int i = 0; i < plane_h[p]; i++) {
                if ((int)fread(src_p[p] + i * stride, 1, width, fp) != width) {
                    printf("failed to read plane %d from %s\n", p, cfg->src_path);
                    fclose(fp);
                    ret = -1;
                    goto cleanup;
                }
            }
        }
        fclose(fp);
    } else {
        for (int p = 0; p < nplanes; p++)
            fill_random_u8(src_p[p], width, plane_h[p], stride, seed);
    }

    char fmt_str[32];
    format_to_str(fmt, fmt_str);

    /* Test legacy API */
    ret = run_api_test("legacy", src_p, dst_hw_p, dst_cpu_p,
                        width, height, stride, plane_h, nplanes,
                        cfg->u8norm, fmt, FILTER_API_LEGACY, fmt_str);

#ifdef MEDIA_V3
    /* Test ext API */
    if (ret == 0) {
        int k9_u8norm = cfg->u8norm + 7;
        ret = run_api_test("ext", src_p, dst_hw_p, dst_cpu_p,
                            width, height, stride, plane_h, nplanes,
                            k9_u8norm, fmt, FILTER_API_EXT, fmt_str);
        if (cfg->use_real_img && cfg->dst_path && ret == 0) {
            write_file(cfg->dst_path, dst_hw_p[0], width, height, stride, 1);
        }
    }
#endif

cleanup:
    for (int j = 0; j < 3; j++) { free(src_p[j]); free(dst_hw_p[j]); free(dst_cpu_p[j]); }
    return ret;
}

static void *ive_filter_thread(void *args)
{
    ive_filter_thread_arg_t *cfg = (ive_filter_thread_arg_t *)args;
    ive_filter_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_filter_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
                    printf("quiet sweep failed at width=%d height=%d after %d cases\n",
                           cur_width, cur_height, done_cases);
                    return (void *)(intptr_t)(-1);
                }
                ++passed_cases;

                if ((done_cases % progress_interval) == 0 || done_cases == total_cases) {
                    struct timeval now;
                    long elapsed_us;
                    double elapsed_s;
                    double progress;
                    double avg_per_case_s;
                    double eta_s;

                    gettimeofday(&now, NULL);
                    elapsed_us = TIME_COST_US(sweep_start, now);
                    elapsed_s = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0.0;
                    progress = (double)done_cases * 100.0 / (double)total_cases;
                    avg_per_case_s = done_cases > 0 ? elapsed_s / (double)done_cases : 0.0;
                    eta_s = avg_per_case_s * (double)(total_cases - done_cases);

                    printf("quiet sweep progress: %d/%d (%.2f%%), current=%dx%d, elapsed=%.1fs, eta=%.1fs\n",
                           done_cases, total_cases, progress, cur_width, cur_height, elapsed_s, eta_s);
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

    for (int i = 0; i < local_cfg.loop_num; i++) {
        int cur_width = local_cfg.width;
        int cur_height = local_cfg.height;

        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }

        printf("format = %d (%s), width: %d , height: %d\n",
               local_cfg.fmt_id, fmt_id_name(local_cfg.fmt_id), cur_width, cur_height);

        if (run_ive_filter_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_filter FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_filter PASSED!------\n");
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
    int fmt_id = 1; /* default GRAY; argv[6] takes 1..6 (see fmt_id_to_bm) */
    bm_image_format_ext format = FORMAT_GRAY;
    int u8norm = 4;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_filter_thread_arg_t *thread_args = NULL;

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
    if (argc > 6 && !is_null_arg(argv[6])) {
        fmt_id = atoi(argv[6]);
        if (fmt_id < 1 || fmt_id > 6) {
            printf("format_id must be 1..6 (1=GRAY,2=YUV444,3=NV12,4=NV21,5=NV16,6=NV61)\n");
            return -1;
        }
        format = fmt_id_to_bm(fmt_id);
    }
    if (argc > 7 && !is_null_arg(argv[7])) src_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) dst_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) u8norm = atoi(argv[9]);
    if (argc > 10) quiet = atoi(argv[10]) != 0;
    if (argc > 11) dev_id = atoi(argv[11]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    /* fmt_id already validated 1..6 above; format = fmt_id_to_bm(fmt_id). */
    if (u8norm < 0 || u8norm > 15) {
        printf("u8norm must be in [0, 15]\n");
        return -1;
    }

    /* semi-planar / 3-plane formats need even width (2x horizontal chroma subsample);
     * 4:2:0 (NV12/NV21) additionally needs even height. 16-aligned sweep sizes satisfy
     * both. Enforce only for explicit (non-sweep) sizes to catch user mistakes early. */
    if (width_given && (width % 2) && fmt_id != 1) {
        printf("width must be even for format %s, got %d\n", fmt_id_name(fmt_id), width);
        return -1;
    }
    if (height_given && (height % 2) && (fmt_id == 3 || fmt_id == 4)) {
        printf("height must be even for 4:2:0 format %s, got %d\n", fmt_id_name(fmt_id), height);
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
    thread_args = (ive_filter_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_filter_thread_arg_t));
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
        thread_args[i].u8norm = u8norm;
        thread_args[i].fmt_id = fmt_id;
        thread_args[i].format = format;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_filter_thread, &thread_args[i]) != 0) {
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
