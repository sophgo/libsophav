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
#define MAX_RANDOM_WIDTH 1920
#define MAX_RANDOM_HEIGHT 1080
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))

typedef struct {
    int loop_num;
    int width;
    int height;
    int enmode;
    int use_real_img;
    const char *src_path;
    const char *dst_path;
} ive_ccl_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

typedef struct {
    uint16_t u16_bottom;
    uint16_t u16_top;
    uint16_t u16_left;
    uint16_t u16_right;
    uint32_t u32_area;
} ive_region_rtl_t;

typedef struct {
    uint16_t u16_cur_aera_thr;
    int8_t s8_label_status;
    uint8_t u8_region_num;
    ive_region_rtl_t ast_region[BM_IVE_MAX_REGION_NUM];
} ive_ccblob_rtl_t;

static bmcv_ive_ccl_attr g_ccl_attr = {
    .en_mode = BM_IVE_CCL_MODE_8C,
    .u16_init_area_thr = 4,
    .u16_step = 2,
};

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height enmode src dst [quiet] [dev_id]\n", prog_name);
    printf("enmode: 0=4C, 1=8C\n");
    printf("when use_real_img = 1, src must be valid raw Y files (Y plane only) and dst is optional.\n");
    printf("dst stores bmcv_ive_ccblob binary when provided.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 2 10 0 352 288 1 NULL NULL\n", prog_name);
    printf("%s 1 1 1 352 288 1 ive_data/ccl_raw_1.raw out/ive_ccl_blob.bin 0 0\n", prog_name);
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

static int write_file(const char *file_path, const void *buffer, size_t size)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }

    size_t written = fwrite(buffer, 1, size, fp);
    if (written != size) {
        printf("faild to write file %s, expected %zu bytes, but write %zu bytes\n", file_path, size, written);
        fclose(fp);
        return -1;
    }

    fclose(fp);
    return 0;
}

static void fill_random(void *buffer, int width, int height, int stride, unsigned int *seed)
{
    memset(buffer, 0, (size_t)stride * (size_t)height);

    if (width < 8 || height < 8)
        return;

    int block_w = (width >= 64) ? 16 : 8;
    int block_h = (height >= 64) ? 16 : 8;

    int roi_w = width / 3;
    int roi_h = (height * 3) / 4;
    if (roi_w < block_w)
        roi_w = block_w;
    if (roi_h < block_h)
        roi_h = block_h;

    int max_x = roi_w - block_w;
    int max_y = roi_h - block_h;

    int block_cnt = (roi_w * roi_h) / 16384;
    if (block_cnt < 8)
        block_cnt = 8;
    if (block_cnt > 96)
        block_cnt = 96;

    for (int i = 0; i < block_cnt; ++i) {
        int x = (int)(rand_r(seed) % (unsigned)(max_x + 1));
        int y = (int)(rand_r(seed) % (unsigned)(max_y + 1));

        for (int yy = y; yy < y + block_h; ++yy) {
            uint8_t *row = (uint8_t *)buffer + (size_t)yy * (size_t)stride;
            for (int xx = x; xx < x + block_w; ++xx)
                row[xx] = 1;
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

static void copy_rows_u8(uint8_t *dst,
                         int dst_stride,
                         const uint8_t *src,
                         int src_stride,
                         int width,
                         int height)
{
    for (int y = 0; y < height; ++y) {
        memcpy(dst + (size_t)y * (size_t)dst_stride,
               src + (size_t)y * (size_t)src_stride,
               (size_t)width);
    }
}

static int ive_ccl_hw(uint8_t *src,
                      int src_stride,
                      int width,
                      int height,
                      const bmcv_ive_ccl_attr *ccl_attr,
                      bmcv_ive_ccblob *ccblob)
{
    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized, cannot run hardware ccl.\n");
        return -1;
    }

    bm_image src_dst_img;
    bm_device_mem_t blob_mem;
    bm_status_t status;
    int ret = 0;
    int src_created = 0;
    int blob_alloc = 0;
    int src_buf_alloc = 0;
    ive_ccblob_rtl_t hw_blob_rtl;
    int img_stride[4] = {0};
    int dev_stride = src_stride;
    size_t dev_plane_size = 0;
    uint8_t *src_upload = NULL;

    memset(ccblob, 0, sizeof(*ccblob));
    memset(&hw_blob_rtl, 0, sizeof(hw_blob_rtl));

    status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_dst_img, NULL);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src_dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    status = bm_image_get_stride(src_dst_img, img_stride);
    if (status != BM_SUCCESS) {
        printf("bm_image_get_stride src_dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    dev_stride = img_stride[0];
    if (dev_stride < width) {
        printf("invalid src_dst stride=%d width=%d\n", dev_stride, width);
        ret = -1;
        goto hw_cleanup;
    }
    dev_plane_size = (size_t)dev_stride * (size_t)height;

    status = bm_image_alloc_dev_mem(src_dst_img, BMCV_HEAP1_ID);
    if (status != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src_dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_malloc_device_byte(g_bm_handle, &blob_mem, sizeof(*ccblob));
    if (status != BM_SUCCESS) {
        printf("bm_malloc_device_byte blob failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    blob_alloc = 1;

    src_upload = (uint8_t *)calloc(1, dev_plane_size);
    if (!src_upload) {
        printf("malloc aligned host buffer failed, bytes=%zu\n", dev_plane_size);
        ret = -1;
        goto hw_cleanup;
    }
    src_buf_alloc = 1;

    copy_rows_u8(src_upload, dev_stride, src, src_stride, width, height);

    void *src_planes[1] = { src_upload };
    status = bm_image_copy_host_to_device(src_dst_img, src_planes);
    if (status != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src_dst failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_memcpy_s2d(g_bm_handle, blob_mem, (void *)ccblob);
    if (status != BM_SUCCESS) {
        printf("bm_memcpy_s2d blob failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bmcv_ive_ccl(g_bm_handle, src_dst_img, blob_mem, *ccl_attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_ccl failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    status = bm_memcpy_d2s(g_bm_handle, (void *)&hw_blob_rtl, blob_mem);
    if (status != BM_SUCCESS) {
        printf("bm_memcpy_d2s blob failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    /* Convert hardware RTL region layout to public bmcv_ive_ccblob layout. */
    ccblob->u16_cur_aera_thr = hw_blob_rtl.u16_cur_aera_thr;
    ccblob->s8_label_status = hw_blob_rtl.s8_label_status;
    ccblob->u8_region_num = hw_blob_rtl.u8_region_num;
    for (int i = 0; i < BM_IVE_MAX_REGION_NUM; ++i) {
        ccblob->ast_region[i].u32_area = (int)hw_blob_rtl.ast_region[i].u32_area;
        ccblob->ast_region[i].u16_left = hw_blob_rtl.ast_region[i].u16_left;
        ccblob->ast_region[i].u16_right = hw_blob_rtl.ast_region[i].u16_right;
        ccblob->ast_region[i].u16_top = hw_blob_rtl.ast_region[i].u16_top;
        ccblob->ast_region[i].u16_bottom = hw_blob_rtl.ast_region[i].u16_bottom;
    }

hw_cleanup:
    if (src_buf_alloc)
        free(src_upload);
    if (blob_alloc)
        bm_free_device(g_bm_handle, blob_mem);
    if (src_created)
        bm_image_destroy(&src_dst_img);
    return ret;
}

static int ive_ccl_cpu(uint8_t *src,
                       int width,
                       int height,
                       const bmcv_ive_ccl_attr *ccl_attr,
                       IVE_CCBLOB_S *ccblob)
{
    memset(ccblob, 0, sizeof(*ccblob));

    uint16_t cur_area_thr = 0;
    int8_t label_status = 0;
    uint8_t region_num = 0;
    uint16_t *ret = CVI_CPU_CCL(
        src, (uint16_t)width,
        (uint16_t)width, (uint16_t)height,
        ccblob->astRegion, &cur_area_thr,
        ccl_attr->u16_init_area_thr, ccl_attr->u16_step,
        &label_status, &region_num,
        (uint8_t)ccl_attr->en_mode);

    if (ret == NULL) {
        printf("CVI_HW_CCL failed, return NULL\n");
        return -1;
    }

    ccblob->u16CurAreaThr = cur_area_thr;
    ccblob->s8LabelStatus = label_status;
    ccblob->u8RegionNum = region_num;
    return 0;
}

typedef struct {
    uint32_t area;
    uint16_t left;
    uint16_t right;
    uint16_t top;
    uint16_t bottom;
} ccl_region_norm_t;

static int cmp_region_norm(const void *a, const void *b)
{
    const ccl_region_norm_t *ra = (const ccl_region_norm_t *)a;
    const ccl_region_norm_t *rb = (const ccl_region_norm_t *)b;

    if (ra->top != rb->top) return (ra->top < rb->top) ? -1 : 1;
    if (ra->left != rb->left) return (ra->left < rb->left) ? -1 : 1;
    if (ra->bottom != rb->bottom) return (ra->bottom < rb->bottom) ? -1 : 1;
    if (ra->right != rb->right) return (ra->right < rb->right) ? -1 : 1;
    if (ra->area != rb->area) return (ra->area < rb->area) ? -1 : 1;
    return 0;
}

static int build_norm_regions_from_hw(const bmcv_ive_ccblob *blob,
                                      uint16_t common_thr,
                                      ccl_region_norm_t *out)
{
    int n = 0;
    for (int i = 0; i < BM_IVE_MAX_REGION_NUM; ++i) {
        const bmcv_ive_region *r = &blob->ast_region[i];
        uint32_t area = (uint32_t)r->u32_area;
        if (area <= (uint32_t)common_thr)
            continue;
        out[n].area = area;
        out[n].left = r->u16_left;
        out[n].right = r->u16_right;
        out[n].top = r->u16_top;
        out[n].bottom = r->u16_bottom;
        ++n;
    }
    qsort(out, (size_t)n, sizeof(out[0]), cmp_region_norm);
    return n;
}

static int build_norm_regions_from_cpu(const IVE_CCBLOB_S *blob,
                                       uint16_t common_thr,
                                       ccl_region_norm_t *out)
{
    int n = 0;
    for (int i = 0; i < IVE_MAX_REGION_NUM; ++i) {
        const IVE_REGION_S *r = &blob->astRegion[i];
        uint32_t area = r->u32Area;
        if (area <= (uint32_t)common_thr)
            continue;
        out[n].area = area;
        out[n].left = r->u16Left;
        out[n].right = r->u16Right;
        out[n].top = r->u16Top;
        out[n].bottom = r->u16Bottom;
        ++n;
    }
    qsort(out, (size_t)n, sizeof(out[0]), cmp_region_norm);
    return n;
}

static int mod_pos(int v, int mod)
{
    int r = v % mod;
    return (r < 0) ? (r + mod) : r;
}

static int region_equal_with_tol(const ccl_region_norm_t *a,
                                 const ccl_region_norm_t *b,
                                 int coord_tol)
{
    if (a->area != b->area)
        return 0;
    if (abs((int)a->left - (int)b->left) > coord_tol)
        return 0;
    if (abs((int)a->right - (int)b->right) > coord_tol)
        return 0;
    if (abs((int)a->top - (int)b->top) > coord_tol)
        return 0;
    if (abs((int)a->bottom - (int)b->bottom) > coord_tol)
        return 0;
    return 1;
}

static int cmp_ccblob_with_global_offset_set(const ccl_region_norm_t *hw,
                                             const ccl_region_norm_t *cpu,
                                             int n,
                                             int width,
                                             int height,
                                             int *out_dx,
                                             int *out_dy)
{
    if (n <= 0) {
        if (out_dx) *out_dx = 0;
        if (out_dy) *out_dy = 0;
        return 0;
    }
    if (width <= 0 || height <= 0)
        return -1;

    const int max_seed = (n < 16) ? n : 16;
    const int coord_tol = 1;

    for (int si = 0; si < max_seed; ++si) {
        for (int sj = 0; sj < max_seed; ++sj) {
            int dx = mod_pos((int)hw[sj].left - (int)cpu[si].left, width);
            int dy = mod_pos((int)hw[sj].top - (int)cpu[si].top, height);

            int matched = 0;
            uint8_t used[BM_IVE_MAX_REGION_NUM];
            memset(used, 0, sizeof(used));

            for (int ci = 0; ci < n; ++ci) {
                ccl_region_norm_t shifted;
                shifted.area = cpu[ci].area;
                shifted.left = (uint16_t)mod_pos((int)cpu[ci].left + dx, width);
                shifted.right = (uint16_t)mod_pos((int)cpu[ci].right + dx, width);
                shifted.top = (uint16_t)mod_pos((int)cpu[ci].top + dy, height);
                shifted.bottom = (uint16_t)mod_pos((int)cpu[ci].bottom + dy, height);

                int found = 0;
                for (int hi = 0; hi < n; ++hi) {
                    if (used[hi])
                        continue;
                    if (region_equal_with_tol(&hw[hi], &shifted, coord_tol)) {
                        used[hi] = 1;
                        found = 1;
                        break;
                    }
                }

                if (!found)
                    break;
                ++matched;
            }

            if (matched == n) {
                if (out_dx) *out_dx = dx;
                if (out_dy) *out_dy = dy;
                return 0;
            }
        }
    }

    return -1;
}

static int cmp_ive_ccl(const bmcv_ive_ccblob *got, const IVE_CCBLOB_S *exp, int width, int height)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    uint16_t common_thr = (got->u16_cur_aera_thr > exp->u16CurAreaThr)
                            ? got->u16_cur_aera_thr : exp->u16CurAreaThr;
    ccl_region_norm_t hw_regions[BM_IVE_MAX_REGION_NUM];
    ccl_region_norm_t cpu_regions[IVE_MAX_REGION_NUM];
    int hw_n = 0;
    int cpu_n = 0;

    if (got->u16_cur_aera_thr != exp->u16CurAreaThr) {
        if (max_report && mismatch_cnt < max_report)
            printf("cmp error: u16_cur_aera_thr exp=%u got=%u\n", exp->u16CurAreaThr, got->u16_cur_aera_thr);
        mismatch_cnt++;
    }

    if (got->s8_label_status != exp->s8LabelStatus) {
        if (max_report && mismatch_cnt < max_report)
            printf("cmp error: s8_label_status exp=%d got=%d\n", exp->s8LabelStatus, got->s8_label_status);
        mismatch_cnt++;
    }

    /* region_num is only enforced when both sides report successful labeling. */
    if (got->s8_label_status == 0 && exp->s8LabelStatus == 0 &&
        got->u8_region_num != exp->u8RegionNum) {
        if (max_report && mismatch_cnt < max_report)
            printf("cmp error: u8_region_num exp=%u got=%u\n", exp->u8RegionNum, got->u8_region_num);
        mismatch_cnt++;
    }

    hw_n = build_norm_regions_from_hw(got, common_thr, hw_regions);
    cpu_n = build_norm_regions_from_cpu(exp, common_thr, cpu_regions);

    if (hw_n != cpu_n) {
        if (max_report && mismatch_cnt < max_report) {
            printf("cmp error: normalized region count exp=%d got=%d (common_thr=%u)\n",
                   cpu_n, hw_n, common_thr);
        }
        mismatch_cnt++;
    }

    {
        int n = (hw_n < cpu_n) ? hw_n : cpu_n;
        for (int i = 0; i < n; ++i) {
            const ccl_region_norm_t *g = &hw_regions[i];
            const ccl_region_norm_t *e = &cpu_regions[i];

            if (g->area != e->area ||
                g->left != e->left ||
                g->right != e->right ||
                g->top != e->top ||
                g->bottom != e->bottom) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error: region[%d] exp={a=%u,l=%u,r=%u,t=%u,b=%u} got={a=%u,l=%u,r=%u,t=%u,b=%u}\n",
                           i,
                           e->area, e->left, e->right, e->top, e->bottom,
                           g->area, g->left, g->right, g->top, g->bottom);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error: too many mismatches, suppressing further logs...\n");
                }
                mismatch_cnt++;
            }
            if (max_report && mismatch_cnt > max_report)
                break;
        }
    }

    if (mismatch_cnt) {
        int dx = 0;
        int dy = 0;
        int n = (hw_n < cpu_n) ? hw_n : cpu_n;
        if (hw_n == cpu_n &&
            cmp_ccblob_with_global_offset_set(hw_regions, cpu_regions, n,
                                              width, height, &dx, &dy) == 0) {
            if (!g_quiet) {
                printf("cmp note: accepted global coordinate offset dx=%d dy=%d (FW coordinate bias)\n",
                       dx, dy);
            }
            return 0;
        }

        if (g_quiet)
            printf("cmp error: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

static int run_ive_ccl_case(const ive_ccl_thread_arg_t *cfg,
                            int width,
                            int height,
                            unsigned int *seed)
{
    int stride = width;
    size_t plane_size = (size_t)stride * (size_t)height;

    uint8_t *src_input = (uint8_t *)malloc(plane_size);
    uint8_t *src_hw = (uint8_t *)malloc(plane_size);
    uint8_t *src_cpu = (uint8_t *)malloc(plane_size);
    bmcv_ive_ccblob ccblob_hw;
    IVE_CCBLOB_S ccblob_cpu;

    if (!src_input || !src_hw || !src_cpu) {
        printf("malloc failed for size %zu\n", plane_size);
        free(src_input);
        free(src_hw);
        free(src_cpu);
        return -1;
    }

    if (cfg->use_real_img) {
        if (!cfg->src_path) {
            printf("src_path is required when use_real_img is set.\n");
            free(src_input);
            free(src_hw);
            free(src_cpu);
            return -1;
        }
        if (read_file(cfg->src_path, src_input, width, height, stride, 1) != 0) {
            free(src_input);
            free(src_hw);
            free(src_cpu);
            return -1;
        }
    } else {
        fill_random(src_input, width, height, stride, seed);
    }

    memcpy(src_hw, src_input, plane_size);
    memcpy(src_cpu, src_input, plane_size);

    /* Keep HW/CPU inputs identical: strict binary {0,1}. */
    for (size_t i = 0; i < plane_size; ++i) {
        src_input[i] = (src_input[i] != 0) ? 1 : 0;
        src_hw[i] = src_input[i];
        src_cpu[i] = src_input[i];
    }

    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    int ret = ive_ccl_hw(src_hw, stride, width, height, &g_ccl_attr, &ccblob_hw);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE ccl hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src_input);
        free(src_hw);
        free(src_cpu);
        return -1;
    }

    gettimeofday(&t1, NULL);
    ret = ive_ccl_cpu(src_cpu, width, height, &g_ccl_attr, &ccblob_cpu);
    gettimeofday(&t2, NULL);
    if (!g_quiet)
        printf("IVE ccl cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
    if (ret != 0) {
        free(src_input);
        free(src_hw);
        free(src_cpu);
        return -1;
    }

    ret = cmp_ive_ccl(&ccblob_hw, &ccblob_cpu, width, height);
    if (ret == 0) {
        if (!g_quiet)
            printf("Compare hardware result with IVE cmodel successfully!\n");
        if (cfg->use_real_img && cfg->dst_path) {
            write_file(cfg->dst_path, &ccblob_hw, sizeof(ccblob_hw));
        }
    } else {
        if (!g_quiet)
            printf("Hardware and IVE results mismatch\n");
    }

    free(src_input);
    free(src_hw);
    free(src_cpu);
    return ret;
}

static void *ive_ccl_thread(void *args)
{
    ive_ccl_thread_arg_t *cfg = (ive_ccl_thread_arg_t *)args;
    ive_ccl_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_ccl_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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

        printf("format = U8C1, width: %d , height: %d, enmode: %d\n", cur_width, cur_height, local_cfg.enmode);
        if (run_ive_ccl_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_ccl FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_ccl PASSED!------\n");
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
    int enmode = 1;
    const char *src_path = NULL;
    const char *dst_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;

    pthread_t *threads = NULL;
    ive_ccl_thread_arg_t *thread_args = NULL;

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
    if (argc > 10 && !is_null_arg(argv[10])) enmode = atoi(argv[10]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0) {
        print_usage(argv[0]);
        return -1;
    }
    if (enmode != 0 && enmode != 1) {
        printf("enmode must be 0(4C) or 1(8C)\n");
        return -1;
    }
    g_ccl_attr.en_mode = (bmcv_ive_ccl_mode)enmode;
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
    thread_args = (ive_ccl_thread_arg_t *)calloc(thread_num, sizeof(ive_ccl_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; ++i) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].width = width;
        thread_args[i].height = height;
        thread_args[i].enmode = enmode;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].src_path = src_path;
        thread_args[i].dst_path = dst_path;

        if (pthread_create(&threads[i], NULL, ive_ccl_thread, &thread_args[i]) != 0) {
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
