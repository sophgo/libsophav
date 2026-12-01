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

extern bm_status_t bm_ive_image_calc_stride(
    bm_handle_t handle,
    int img_h,
    int img_w,
    bm_image_format_ext image_format,
    bm_image_data_format_ext data_type,
    int *stride);

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start,end) (((end).tv_sec -(start).tv_sec) * 1000000 + ((end).tv_usec) - (start.tv_usec))
#define align_up(num, align) (((num) + ((align) - 1)) & ~((align) - 1))

typedef struct{
    int loop_num;
    int width;
    int height;
    int frame_num;
    int use_real_img;
    const char *src_path;
    const char *bg_path;
    const char *chgsta_path;
    const char *bgmodel_path;
} ive_updatebgmodel_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

/* Weak import: run CPU comparison only when symbol exists in linked libs. */
extern int *CVI_CPU_UpdateBgModel(
    uint8_t *pstBgModel,
    uint32_t BgModel_u16Stride,
    uint8_t *pstFgFlag,
    uint8_t *pstBgImg,
    uint8_t *pstChgStaImg,
    int8_t *pstChgStaFg,
    uint32_t FgFlag_u16Stride,
    uint32_t BgImg_u16Stride,
    uint16_t *pstChgStaLife,
    uint32_t ChgStaLife_u16Stride,
    uint16_t u16Width,
    uint16_t u16Height,
    uint32_t *pstStatData,
    uint32_t u32CurFrmNum,
    uint32_t u32PreChkTime,
    uint32_t u32FrmChkPeriod,
    uint32_t u32InitMinTime,
    uint32_t u32StyBgMinBlendTime,
    uint32_t u32StyBgMaxBlendTime,
    uint32_t u32DynBgMinBlendTime,
    uint16_t u16FgMaxFadeTime,
    uint16_t u16BgMaxFadeTime,
    uint32_t u32StaticDetMinTime,
    uint8_t u8StyBgAccTimeRateThr,
    uint8_t u8ChgBgAccTimeRateThr,
    uint8_t u8DynBgAccTimeThr,
    uint8_t u8DynBgDepth,
    uint8_t u8BgEffStaRateThr,
    uint8_t u8AcceBgLearn,
    uint8_t u8DetChgRegion) __attribute__((weak));

static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height src bg_dst chgsta_dst bgmodel_dst frame_num [quiet] [dev_id]\n", prog_name);
    printf("frame_num: number of sequential frames for one run.\n");
    printf("when use_real_img = 1, src must contain frame_num raw Y frames.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 NULL NULL NULL NULL 2 0 0\n", prog_name);
    printf("%s 1 1 1 3840 2160 test_2160p_2frames.bin out/bg.y out/chgsta.u32 out/bgmodel.bin 2 0 0\n", prog_name);
    printf("Note: frame_num should be >= 2 for real-image updatebgmodel testing.\n");
    printf("First frame initializes bgmodel, subsequent frames update bgmodel.\n");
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

static int write_file_u8(const char *file_path, void *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width;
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

static int write_file_u32(const char *file_path, void *buffer, int width, int height, int stride)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = width * (int)sizeof(uint32_t);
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

static int write_bgmodel(const char *file_path, void *buffer, int row_bytes, int height, int stride)
{
    FILE *fp = fopen(file_path, "wb");
    if (fp == NULL) {
        printf("faild to open file %s\n", file_path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        int expected = row_bytes;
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

static void fill_random_u8(void *buffer, int width, int height, int stride, unsigned int *seed)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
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

static void init_update_attr(bmcv_ive_update_bgmodel_attr *attr)
{
    memset(attr, 0, sizeof(*attr));
    attr->u32_cur_frm_num = 0;
    attr->u32_pre_chk_time = 0;
    attr->u32_frm_chk_period = 30;
    attr->u32_init_min_time = 25;
    attr->u32_sty_bg_min_blend_time = 100;
    attr->u32_sty_bg_max_blend_time = 1500;
    attr->u32_dyn_bg_min_blend_time = 0;
    attr->u32_static_det_min_time = 80;
    attr->u16_fg_max_fade_time = 15;
    attr->u16_bg_max_fade_time = 60;
    attr->u8_sty_bg_acc_time_rate_thr = 80;
    attr->u8_chg_bg_acc_time_rate_thr = 60;
    attr->u8_dyn_bg_acc_time_thr = 0;
    attr->u8_dyn_bg_depth = 3;
    attr->u8_bg_eff_sta_rate_thr = 90;
    attr->u8_acce_bg_learn = 0;
    attr->u8_det_chg_region = 1;
}

static void dump_bgmodel_bytes(const char *label, const uint8_t *bgmodel, int width, int height, int stride)
{
    if (g_quiet)
        return;

    int total = stride * height;
    int dump_len = total < 32 ? total : 32;
    printf("%s: width=%d height=%d stride=%d first_%d_bytes=", label, width, height, stride, dump_len);
    for (int i = 0; i < dump_len; i++)
        printf("%02x%s", bgmodel[i], i + 1 == dump_len ? "" : " ");
    printf("\n");
}

static void dump_u8_bytes(const char *label, const uint8_t *buffer, int width, int height, int stride)
{
    if (g_quiet)
        return;

    int total = stride * height;
    int dump_len = total < 32 ? total : 32;
    printf("%s: width=%d height=%d stride=%d first_%d_bytes=", label, width, height, stride, dump_len);
    for (int i = 0; i < dump_len; i++)
        printf("%02x%s", buffer[i], i + 1 == dump_len ? "" : " ");
    printf("\n");
}

static void dump_update_attr(const char *label, const bmcv_ive_update_bgmodel_attr *attr)
{
    if (g_quiet)
        return;

    printf("%s: cur_frm=%u pre_chk=%u chk_period=%u init_min=%u sty_min=%u sty_max=%u dyn_min=%u static_det_min=%u fg_fade=%u bg_fade=%u sty_rate=%u chg_rate=%u dyn_thr=%u dyn_depth=%u bg_eff=%u acce=%u det_chg=%u\n",
           label,
           attr->u32_cur_frm_num, attr->u32_pre_chk_time, attr->u32_frm_chk_period,
           attr->u32_init_min_time, attr->u32_sty_bg_min_blend_time,
           attr->u32_sty_bg_max_blend_time, attr->u32_dyn_bg_min_blend_time,
           attr->u32_static_det_min_time, attr->u16_fg_max_fade_time,
           attr->u16_bg_max_fade_time, attr->u8_sty_bg_acc_time_rate_thr,
           attr->u8_chg_bg_acc_time_rate_thr, attr->u8_dyn_bg_acc_time_thr,
           attr->u8_dyn_bg_depth, attr->u8_bg_eff_sta_rate_thr,
           attr->u8_acce_bg_learn, attr->u8_det_chg_region);
}

static int count_frame_diff(const uint8_t *cur, const uint8_t *prev, int width, int height, int stride)
{
    int diff_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row_cur = cur + y * stride;
        const uint8_t *row_prev = prev + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_cur[x] != row_prev[x])
                ++diff_cnt;
        }
    }
    return diff_cnt;
}

static int count_frame_absdiff_ge(const uint8_t *cur, const uint8_t *prev, int width, int height, int stride, int threshold)
{
    int diff_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row_cur = cur + y * stride;
        const uint8_t *row_prev = prev + y * stride;
        for (int x = 0; x < width; x++) {
            int diff = (int)row_cur[x] - (int)row_prev[x];
            if (diff < 0)
                diff = -diff;
            if (diff >= threshold)
                ++diff_cnt;
        }
    }
    return diff_cnt;
}

static int count_nonzero_u8(const uint8_t *buffer, int width, int height, int stride)
{
    int nonzero_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row = buffer + y * stride;
        for (int x = 0; x < width; x++) {
            if (row[x] != 0)
                ++nonzero_cnt;
        }
    }
    return nonzero_cnt;
}

static void init_bgmodel_hw_from_frame(bmcv_ive_bg_model_pix *bg,
                                       int width,
                                       int height,
                                       int stride_bytes,
                                       const uint8_t *src,
                                       int src_stride,
                                       uint8_t diff_min_thr)
{
    int bg_stride = stride_bytes / (int)sizeof(bmcv_ive_bg_model_pix);
    for (int y = 0; y < height; y++) {
        const uint8_t *row_src = src + y * src_stride;
        bmcv_ive_bg_model_pix *row_bg = bg + y * bg_stride;
        for (int x = 0; x < width; x++) {
            uint8_t gray = row_src[x];
            bmcv_ive_bg_model_pix *p = &row_bg[x];
            p->st_work_bg_pixel.u8q4f4_mean = ((uint16_t)gray << 8) | 0x1;
            p->st_work_bg_pixel.u16_acc_time = 0;
            p->st_work_bg_pixel.u8_pre_gray = gray;
            p->st_work_bg_pixel.u5q3_diff_thr = diff_min_thr;
            p->st_work_bg_pixel.u8_acc_flag = 1;
            p->st_work_bg_pixel.u8_bg_gray[0] = 0;
            p->st_work_bg_pixel.u8_bg_gray[1] = 0;
            p->st_work_bg_pixel.u8_bg_gray[2] = 0;

            p->st_candi_pixel.u8q4f4_mean = ((uint16_t)gray << 8) | 0x1;
            p->st_candi_pixel.u16_start_time = 0;
            p->st_candi_pixel.u16_sum_access_time = 0;
            p->st_candi_pixel.u16_short_keep_time = 0;
            p->st_candi_pixel.u8_chg_cond = 0;
            p->st_candi_pixel.u8_poten_bg_life = 0;

            p->st_bg_life.u8_work_bg_life[0] = 0;
            p->st_bg_life.u8_work_bg_life[1] = 0;
            p->st_bg_life.u8_work_bg_life[2] = 0;
            p->st_bg_life.u8_candi_bg_life = 0;
        }
    }
}

static void init_bgmodel_cpu_from_frame(IVE_BG_MODEL_PIX_S *bg,
                                        int width,
                                        int height,
                                        int stride_bytes,
                                        const uint8_t *src,
                                        int src_stride,
                                        uint8_t diff_min_thr)
{
    int bg_stride = stride_bytes / (int)sizeof(IVE_BG_MODEL_PIX_S);
    for (int y = 0; y < height; y++) {
        const uint8_t *row_src = src + y * src_stride;
        IVE_BG_MODEL_PIX_S *row_bg = bg + y * bg_stride;
        for (int x = 0; x < width; x++) {
            uint8_t gray = row_src[x];
            IVE_BG_MODEL_PIX_S *p = &row_bg[x];
            p->stWorkBgPixel.u8q4f4Mean = ((uint16_t)gray << 8) | 0x1;
            p->stWorkBgPixel.u16AccTime = 0;
            p->stWorkBgPixel.u8PreGray = gray;
            p->stWorkBgPixel.u5q3DiffThr = diff_min_thr;
            p->stWorkBgPixel.u8AccFlag = 1;
            p->stWorkBgPixel.u8BgGray[0] = 0;
            p->stWorkBgPixel.u8BgGray[1] = 0;
            p->stWorkBgPixel.u8BgGray[2] = 0;

            p->stCandiPixel.u8q4f4Mean = ((uint16_t)gray << 8) | 0x1;
            p->stCandiPixel.u16StartTime = 0;
            p->stCandiPixel.u16SumAccessTime = 0;
            p->stCandiPixel.u16ShortKeepTime = 0;
            p->stCandiPixel.u8ChgCond = 0;
            p->stCandiPixel.u8PotenBgLife = 0;

            p->stBgLife.u8WorkBgLife[0] = 0;
            p->stBgLife.u8WorkBgLife[1] = 0;
            p->stBgLife.u8WorkBgLife[2] = 0;
            p->stBgLife.u8CandiBgLife = 0;
        }
    }
}

static void pack_chgsta_u32(uint32_t *dst_u32, int dst_stride_u32,
                            const uint8_t *chgsta_img, int chgsta_stride,
                            const int8_t *chgsta_fg, int chgsta_fg_stride,
                            const uint16_t *chgsta_life, int chgsta_life_stride,
                            int width, int height)
{
    for (int y = 0; y < height; ++y) {
        uint32_t *row_dst = dst_u32 + y * dst_stride_u32;
        const uint8_t *row_img = chgsta_img + y * chgsta_stride;
        const int8_t *row_fg = chgsta_fg + y * chgsta_fg_stride;
        const uint16_t *row_life = chgsta_life + y * chgsta_life_stride;
        for (int x = 0; x < width; ++x) {
            uint32_t v = 0;
            v |= (uint32_t)row_img[x];
            v |= ((uint32_t)(uint8_t)row_fg[x]) << 8;
            v |= ((uint32_t)row_life[x]) << 16;
            row_dst[x] = v;
        }
    }
}

static int cmp_u8(const uint8_t *got, const uint8_t *exp, int width, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < width; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error u8: (y=%d, x=%d) exp=%u got=%u\n", y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error u8: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }
    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error u8: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

static int cmp_bytes(const uint8_t *got, const uint8_t *exp, int row_bytes, int height, int stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * stride;
        const uint8_t *row_exp = exp + y * stride;
        for (int x = 0; x < row_bytes; x++) {
            if (row_got[x] != row_exp[x]) {
                if (max_report && mismatch_cnt < max_report) {
                    printf("cmp error bytes: (y=%d, x=%d) exp=%u got=%u\n", y, x, row_exp[x], row_got[x]);
                } else if (max_report && mismatch_cnt == max_report) {
                    printf("cmp error bytes: too many mismatches, suppressing further logs...\n");
                }
                ++mismatch_cnt;
            }
        }
        if (max_report && mismatch_cnt > max_report)
            break;
    }
    if (mismatch_cnt) {
        if (g_quiet)
            printf("cmp error bytes: %d mismatches (quiet mode)\n", mismatch_cnt);
        return -1;
    }
    return 0;
}

typedef struct {
    bm_image *cur_img;
    bm_image *fgflag_img;
    bm_image *bg_img;
    bm_image *chgsta_img;
    bm_image *bgmodel_img;
    bm_device_mem_t stat_mem;
    int width;
    int height;
    int cur_stride;
    int fg_stride;
    int bg_stride;
    int chgsta_stride;
    int bgmodel_stride;
    int bgmodel_row_bytes;
    bmcv_ive_update_bgmodel_attr *attr;
    uint8_t *fg_hw;
    uint8_t *bg_hw;
    uint8_t *bgmodel_hw;
    uint32_t *chgsta_hw;
    bmcv_ive_bg_stat_data *stat_hw;
    uint8_t *fg_cpu;
    uint8_t *bg_cpu;
    uint8_t *bgmodel_cpu;
    uint32_t *chgsta_cpu_u32;
    uint8_t *chgsta_img_cpu;
    int8_t *chgsta_fg_cpu;
    uint16_t *chgsta_life_cpu;
    uint32_t *stat_cpu;
} ive_updatebgmodel_case_ctx_t;

static int ive_updatebgmodel_hw(ive_updatebgmodel_case_ctx_t *ctx, uint8_t *cur, long *hw_cost_us)
{
    struct timeval t1;
    struct timeval t2;
    bm_status_t bm_ret;

    void *cur_plane[1] = { cur };
    void *fg_plane[1] = { ctx->fg_hw };
    void *bg_plane[1] = { ctx->bg_hw };
    void *chg_plane[1] = { ctx->chgsta_hw };
    void *bgmodel_plane[1] = { ctx->bgmodel_hw };

    bm_ret = bm_image_copy_host_to_device(*ctx->cur_img, cur_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device cur failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->fgflag_img, fg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device fg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->bg_img, bg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device bg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->chgsta_img, chg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device chgsta failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->bgmodel_img, bgmodel_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device bgmodel failed, ret=%d\n", bm_ret);
        return -1;
    }

    gettimeofday(&t1, NULL);
    if (!g_quiet) {
        printf("[HW] Calling bmcv_ive_update_bgmodel: w=%d h=%d cur_stride=%d fg_stride=%d bg_stride=%d chgsta_stride=%d bgmodel_row_bytes=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->cur_stride, ctx->fg_stride, ctx->bg_stride,
               ctx->chgsta_stride, ctx->bgmodel_row_bytes, ctx->bgmodel_stride);
        dump_update_attr("[HW] update attr", ctx->attr);
        dump_bgmodel_bytes("[HW] bgmodel before update", ctx->bgmodel_hw,
                           ctx->width, ctx->height, ctx->bgmodel_stride);
    }
    bm_ret = bmcv_ive_update_bgmodel(g_bm_handle, ctx->cur_img, ctx->bgmodel_img, ctx->fgflag_img,
                                     ctx->bg_img, ctx->chgsta_img, ctx->stat_mem, *ctx->attr);
    gettimeofday(&t2, NULL);
    *hw_cost_us += TIME_COST_US(t1, t2);
    if (bm_ret != BM_SUCCESS) {
        printf("bmcv_ive_update_bgmodel failed, ret=%d\n", bm_ret);
        return -1;
    }

    bm_ret = bm_image_copy_device_to_host(*ctx->fgflag_img, fg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host fg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_device_to_host(*ctx->bg_img, bg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host bg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_device_to_host(*ctx->chgsta_img, chg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host chgsta failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_device_to_host(*ctx->bgmodel_img, bgmodel_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host bgmodel failed, ret=%d\n", bm_ret);
        return -1;
    }
    dump_bgmodel_bytes("[HW] bgmodel after update", ctx->bgmodel_hw,
                       ctx->width, ctx->height, ctx->bgmodel_stride);
    dump_u8_bytes("[HW] bg after update", ctx->bg_hw,
                  ctx->width, ctx->height, ctx->bg_stride);

    bm_ret = bm_memcpy_d2s(g_bm_handle, ctx->stat_hw, ctx->stat_mem);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_memcpy_d2s stat failed, ret=%d\n", bm_ret);
        return -1;
    }

    return 0;
}

static int ive_updatebgmodel_cpu(ive_updatebgmodel_case_ctx_t *ctx, long *cpu_cost_us)
{
    struct timeval t1;
    struct timeval t2;

    gettimeofday(&t1, NULL);
    if (!g_quiet) {
        printf("[CPU] Calling CVI_CPU_UpdateBgModel: w=%d h=%d fg_stride=%d bg_stride=%d chgsta_life_stride=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->fg_stride, ctx->bg_stride,
               ctx->chgsta_stride / 2, ctx->bgmodel_stride);
        dump_update_attr("[CPU] update attr", ctx->attr);
        dump_bgmodel_bytes("[CPU] bgmodel before update", ctx->bgmodel_cpu,
                           ctx->width, ctx->height, ctx->bgmodel_stride);
    }
    CVI_CPU_UpdateBgModel(
        ctx->bgmodel_cpu,
        (uint32_t)ctx->bgmodel_stride,
        ctx->fg_cpu,
        ctx->bg_cpu,
        ctx->chgsta_img_cpu,
        ctx->chgsta_fg_cpu,
        (uint32_t)ctx->fg_stride,
        (uint32_t)ctx->bg_stride,
        ctx->chgsta_life_cpu,
        (uint32_t)(ctx->chgsta_stride / 2),
        (uint16_t)ctx->width,
        (uint16_t)ctx->height,
        ctx->stat_cpu,
        ctx->attr->u32_cur_frm_num,
        ctx->attr->u32_pre_chk_time,
        ctx->attr->u32_frm_chk_period,
        ctx->attr->u32_init_min_time,
        ctx->attr->u32_sty_bg_min_blend_time,
        ctx->attr->u32_sty_bg_max_blend_time,
        ctx->attr->u32_dyn_bg_min_blend_time,
        ctx->attr->u16_fg_max_fade_time,
        ctx->attr->u16_bg_max_fade_time,
        ctx->attr->u32_static_det_min_time,
        ctx->attr->u8_sty_bg_acc_time_rate_thr,
        ctx->attr->u8_chg_bg_acc_time_rate_thr,
        ctx->attr->u8_dyn_bg_acc_time_thr,
        ctx->attr->u8_dyn_bg_depth,
        ctx->attr->u8_bg_eff_sta_rate_thr,
        ctx->attr->u8_acce_bg_learn,
        ctx->attr->u8_det_chg_region);
    gettimeofday(&t2, NULL);
    *cpu_cost_us += TIME_COST_US(t1, t2);
    dump_bgmodel_bytes("[CPU] bgmodel after update", ctx->bgmodel_cpu,
                       ctx->width, ctx->height, ctx->bgmodel_stride);
    dump_u8_bytes("[CPU] bg after update", ctx->bg_cpu,
                  ctx->width, ctx->height, ctx->bg_stride);

    pack_chgsta_u32(ctx->chgsta_cpu_u32, ctx->chgsta_stride / (int)sizeof(uint32_t),
                    ctx->chgsta_img_cpu, ctx->fg_stride,
                    ctx->chgsta_fg_cpu, ctx->fg_stride,
                    ctx->chgsta_life_cpu, ctx->chgsta_stride / 2,
                    ctx->width, ctx->height);

    return 0;
}

static int cmp_ive_updatebgmodel(const ive_updatebgmodel_case_ctx_t *ctx,
                                 int frame_idx)
{
    if (cmp_u8(ctx->bg_hw, ctx->bg_cpu, ctx->width, ctx->height, ctx->bg_stride) != 0) {
        printf("bg mismatch at frame %d\n", frame_idx);
        return -1;
    }

    if (cmp_bytes((const uint8_t *)ctx->chgsta_hw, (const uint8_t *)ctx->chgsta_cpu_u32,
                  ctx->width * (int)sizeof(uint32_t), ctx->height, ctx->chgsta_stride) != 0) {
        printf("chgsta mismatch at frame %d\n", frame_idx);
        return -1;
    }

    if (cmp_bytes(ctx->bgmodel_hw, ctx->bgmodel_cpu,
                  ctx->bgmodel_row_bytes, ctx->height, ctx->bgmodel_stride) != 0) {
        printf("bgmodel mismatch at frame %d\n", frame_idx);
        return -1;
    }

    if ((uint32_t)ctx->stat_hw->u32_pix_num != ctx->stat_cpu[0] ||
        (uint32_t)ctx->stat_hw->u32_sum_lum != ctx->stat_cpu[1]) {
        printf("stat mismatch at frame %d: hw(pix=%u,sum=%u) cpu(pix=%u,sum=%u)\n",
            frame_idx,
            ctx->stat_hw->u32_pix_num,
            ctx->stat_hw->u32_sum_lum,
            ctx->stat_cpu[0],
            ctx->stat_cpu[1]);
        return -1;
    }

    return 0;
}

static int run_ive_updatebgmodel_case(const ive_updatebgmodel_thread_arg_t *cfg,
                                      int width,
                                      int height,
                                      unsigned int *seed)
{
    int cur_stride[4] = {0};
    int fg_stride[4] = {0};
    int bg_stride[4] = {0};
    int chgsta_stride[4] = {0};
    int bgmodel_stride[4] = {0};

    bm_image cur_img;
    bm_image fgflag_img;
    bm_image bg_img;
    bm_image chgsta_img;
    bm_image bgmodel_img;

    int cur_created = 0;
    int fg_created = 0;
    int bg_created = 0;
    int chg_created = 0;
    int model_created = 0;

    bm_device_mem_t stat_mem;
    int stat_alloc = 0;

    const int frame_num = cfg->frame_num;
    const int bgmodel_row_bytes = width * (int)sizeof(bmcv_ive_bg_model_pix);

    size_t cur_bytes;
    size_t fg_bytes;
    size_t bg_bytes;
    size_t chgsta_bytes;
    size_t bgmodel_bytes;

    uint8_t *cur = NULL;
    uint8_t *prev_cur = NULL;
    uint8_t *fg_hw = NULL;
    uint8_t *fg_cpu = NULL;
    uint8_t *bg_hw = NULL;
    uint8_t *bg_cpu = NULL;
    uint8_t *bgmodel_hw = NULL;
    uint8_t *bgmodel_cpu = NULL;
    uint32_t *chgsta_hw = NULL;
    uint32_t *chgsta_cpu_u32 = NULL;
    uint8_t *chgsta_img_cpu = NULL;
    int8_t *chgsta_fg_cpu = NULL;
    uint16_t *chgsta_life_cpu = NULL;
    bmcv_ive_bg_stat_data stat_hw;
    uint32_t stat_cpu[4] = {0};

    FILE *src_fp = NULL;

    bm_status_t bm_ret;
    int ret = -1;
    int has_cpu_update = (CVI_CPU_UpdateBgModel != NULL);

    bmcv_ive_update_bgmodel_attr attr;
    init_update_attr(&attr);

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, cur_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, fg_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, bg_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U32, chgsta_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, bgmodel_row_bytes, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, bgmodel_stride);

    cur_bytes = (size_t)cur_stride[0] * (size_t)height;
    fg_bytes = (size_t)fg_stride[0] * (size_t)height;
    bg_bytes = (size_t)bg_stride[0] * (size_t)height;
    chgsta_bytes = (size_t)chgsta_stride[0] * (size_t)height;
    bgmodel_bytes = (size_t)bgmodel_stride[0] * (size_t)height;

    cur = (uint8_t *)malloc(cur_bytes);
    prev_cur = (uint8_t *)malloc(cur_bytes);
    fg_hw = (uint8_t *)malloc(fg_bytes);
    fg_cpu = (uint8_t *)malloc(fg_bytes);
    bg_hw = (uint8_t *)malloc(bg_bytes);
    bg_cpu = (uint8_t *)malloc(bg_bytes);
    bgmodel_hw = (uint8_t *)malloc(bgmodel_bytes);
    bgmodel_cpu = (uint8_t *)malloc(bgmodel_bytes);
    chgsta_hw = (uint32_t *)malloc(chgsta_bytes);
    chgsta_cpu_u32 = (uint32_t *)malloc(chgsta_bytes);
    chgsta_img_cpu = (uint8_t *)malloc(fg_bytes);
    chgsta_fg_cpu = (int8_t *)malloc(fg_bytes);
    chgsta_life_cpu = (uint16_t *)malloc((size_t)(chgsta_stride[0] / 2) * (size_t)height * sizeof(uint16_t));

    if (!cur || !prev_cur || !fg_hw || !fg_cpu || !bg_hw || !bg_cpu || !bgmodel_hw || !bgmodel_cpu ||
        !chgsta_hw || !chgsta_cpu_u32 || !chgsta_img_cpu || !chgsta_fg_cpu || !chgsta_life_cpu) {
        printf("malloc failed in run_ive_updatebgmodel_case\n");
        goto cleanup;
    }

    memset(prev_cur, 0, cur_bytes);
    memset(fg_hw, 0, fg_bytes);
    memset(fg_cpu, 0, fg_bytes);
    memset(bg_hw, 0, bg_bytes);
    memset(bg_cpu, 0, bg_bytes);
    memset(bgmodel_hw, 0, bgmodel_bytes);
    memset(bgmodel_cpu, 0, bgmodel_bytes);
    memset(chgsta_hw, 0, chgsta_bytes);
    memset(chgsta_cpu_u32, 0, chgsta_bytes);
    memset(chgsta_img_cpu, 0, fg_bytes);
    memset(chgsta_fg_cpu, 0, fg_bytes);
    memset(chgsta_life_cpu, 0, (size_t)(chgsta_stride[0] / 2) * (size_t)height * sizeof(uint16_t));
    memset(&stat_hw, 0, sizeof(stat_hw));
    memset(stat_cpu, 0, sizeof(stat_cpu));

    if (!has_cpu_update && !g_quiet) {
        printf("warning: CVI_CPU_UpdateBgModel symbol not found, skip HW/CPU compare.\n");
    }

    if (cfg->use_real_img) {
        src_fp = fopen(cfg->src_path, "rb");
        if (!src_fp) {
            printf("Unable to open input file %s\n", cfg->src_path);
            goto cleanup;
        }
    }

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &cur_img, cur_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create cur_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    cur_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &fgflag_img, fg_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create fgflag_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    fg_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &bg_img, bg_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create bg_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bg_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U32, &chgsta_img, chgsta_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create chgsta_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    chg_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, bgmodel_row_bytes, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &bgmodel_img, bgmodel_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create bgmodel_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    model_created = 1;

    bm_ret = bm_image_alloc_dev_mem(cur_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem cur_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(fgflag_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem fgflag_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(bg_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bg_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(chgsta_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem chgsta_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(bgmodel_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bgmodel_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }

    bm_ret = bm_malloc_device_byte(g_bm_handle, &stat_mem, (unsigned int)sizeof(bmcv_ive_bg_stat_data));
    if (bm_ret != BM_SUCCESS) {
        printf("bm_malloc_device_byte stat_mem failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    stat_alloc = 1;

    long hw_total_us = 0;
    long cpu_total_us = 0;

    ive_updatebgmodel_case_ctx_t case_ctx;
    memset(&case_ctx, 0, sizeof(case_ctx));
    case_ctx.cur_img = &cur_img;
    case_ctx.fgflag_img = &fgflag_img;
    case_ctx.bg_img = &bg_img;
    case_ctx.chgsta_img = &chgsta_img;
    case_ctx.bgmodel_img = &bgmodel_img;
    case_ctx.stat_mem = stat_mem;
    case_ctx.width = width;
    case_ctx.height = height;
    case_ctx.cur_stride = cur_stride[0];
    case_ctx.fg_stride = fg_stride[0];
    case_ctx.bg_stride = bg_stride[0];
    case_ctx.chgsta_stride = chgsta_stride[0];
    case_ctx.bgmodel_stride = bgmodel_stride[0];
    case_ctx.bgmodel_row_bytes = bgmodel_row_bytes;
    case_ctx.attr = &attr;
    case_ctx.fg_hw = fg_hw;
    case_ctx.bg_hw = bg_hw;
    case_ctx.bgmodel_hw = bgmodel_hw;
    case_ctx.chgsta_hw = chgsta_hw;
    case_ctx.stat_hw = &stat_hw;
    case_ctx.fg_cpu = fg_cpu;
    case_ctx.bg_cpu = bg_cpu;
    case_ctx.bgmodel_cpu = bgmodel_cpu;
    case_ctx.chgsta_cpu_u32 = chgsta_cpu_u32;
    case_ctx.chgsta_img_cpu = chgsta_img_cpu;
    case_ctx.chgsta_fg_cpu = chgsta_fg_cpu;
    case_ctx.chgsta_life_cpu = chgsta_life_cpu;
    case_ctx.stat_cpu = stat_cpu;

    for (int frame_idx = 0; frame_idx < frame_num; ++frame_idx) {
        if (cfg->use_real_img) {
            if (read_frame_y(src_fp, cur, width, height, cur_stride[0]) != 0) {
                printf("input file is too short for frame %d\n", frame_idx);
                goto cleanup_file;
            }
        } else {
            fill_random_u8(cur, width, height, cur_stride[0], seed);
        }

        if (frame_idx > 0 && !g_quiet) {
            int input_diff_cnt = count_frame_diff(cur, prev_cur, width, height, cur_stride[0]);
            int meaningful_input_diff_cnt = count_frame_absdiff_ge(cur, prev_cur, width, height, cur_stride[0], 10);
            printf("Frame %d: input differs from previous frame at %d pixels, absdiff >= 10 at %d pixels\n",
                   frame_idx, input_diff_cnt, meaningful_input_diff_cnt);
        }

        if (frame_idx == 0) {
            init_bgmodel_hw_from_frame((bmcv_ive_bg_model_pix *)bgmodel_hw, width, height,
                                       bgmodel_stride[0], cur, cur_stride[0], 10);
            init_bgmodel_cpu_from_frame((IVE_BG_MODEL_PIX_S *)bgmodel_cpu, width, height,
                                        bgmodel_stride[0], cur, cur_stride[0], 10);
            memcpy(prev_cur, cur, cur_bytes);
            memset(fg_hw, 0, fg_bytes);
            memset(fg_cpu, 0, fg_bytes);
            memset(bg_hw, 0, bg_bytes);
            memset(bg_cpu, 0, bg_bytes);
            memset(chgsta_hw, 0, chgsta_bytes);
            memset(chgsta_cpu_u32, 0, chgsta_bytes);
            memset(chgsta_img_cpu, 0, fg_bytes);
            memset(chgsta_fg_cpu, 0, fg_bytes);
            memset(chgsta_life_cpu, 0, (size_t)(chgsta_stride[0] / 2) * (size_t)height * sizeof(uint16_t));
            {
                void *fg_plane[1] = { fg_hw };
                void *bgmodel_plane[1] = { bgmodel_hw };
                void *chg_plane[1] = { chgsta_hw };
                bm_image_copy_host_to_device(fgflag_img, fg_plane);
                bm_image_copy_host_to_device(bgmodel_img, bgmodel_plane);
                bm_image_copy_host_to_device(chgsta_img, chg_plane);
            }
            if (!g_quiet) {
                printf("Frame 0 initializes bgmodel and is not updated.\n");
            }
            attr.u32_cur_frm_num = 1;
            continue;
        }

        attr.u32_cur_frm_num = (uint32_t)(frame_idx + 1);
        if (ive_updatebgmodel_hw(&case_ctx, cur, &hw_total_us) != 0)
            goto cleanup_file;

        if (has_cpu_update) {
            if (ive_updatebgmodel_cpu(&case_ctx, &cpu_total_us) != 0)
                goto cleanup_file;

            if (cfg->use_real_img) {
                if (cfg->bg_path) {
                    char bg_path_hw[512];
                    snprintf(bg_path_hw, sizeof(bg_path_hw), "%s_hw", cfg->bg_path);
                    write_file_u8(bg_path_hw, bg_hw, width, height, bg_stride[0]);
                    if (has_cpu_update) {
                        char bg_path_cpu[512];
                        snprintf(bg_path_cpu, sizeof(bg_path_cpu), "%s_cpu", cfg->bg_path);
                        write_file_u8(bg_path_cpu, bg_cpu, width, height, bg_stride[0]);
                    }
                }
                if (cfg->chgsta_path) {
                    char chg_path_hw[512];
                    snprintf(chg_path_hw, sizeof(chg_path_hw), "%s_hw", cfg->chgsta_path);
                    write_file_u32(chg_path_hw, chgsta_hw, width, height, chgsta_stride[0]);
                    if (has_cpu_update) {
                        char chg_path_cpu[512];
                        snprintf(chg_path_cpu, sizeof(chg_path_cpu), "%s_cpu", cfg->chgsta_path);
                        write_file_u32(chg_path_cpu, (uint32_t *)chgsta_cpu_u32, width, height, chgsta_stride[0]);
                    }
                }
                if (cfg->bgmodel_path) {
                    char bgmodel_path_hw[512];
                    snprintf(bgmodel_path_hw, sizeof(bgmodel_path_hw), "%s_hw", cfg->bgmodel_path);
                    write_bgmodel(bgmodel_path_hw, bgmodel_hw, bgmodel_row_bytes, height, bgmodel_stride[0]);
                    if (has_cpu_update) {
                        char bgmodel_path_cpu[512];
                        snprintf(bgmodel_path_cpu, sizeof(bgmodel_path_cpu), "%s_cpu", cfg->bgmodel_path);
                        write_bgmodel(bgmodel_path_cpu, bgmodel_cpu, bgmodel_row_bytes, height, bgmodel_stride[0]);
                    }
                }
            }
            if (!g_quiet) {
                printf("Frame %d: HW stat pix=%u sum=%u, CPU stat pix=%u sum=%u, bg_nonzero hw=%d cpu=%d\n",
                       frame_idx, stat_hw.u32_pix_num, stat_hw.u32_sum_lum, stat_cpu[0], stat_cpu[1],
                       count_nonzero_u8(bg_hw, width, height, bg_stride[0]),
                       count_nonzero_u8(bg_cpu, width, height, bg_stride[0]));
            }
            if (cmp_ive_updatebgmodel(&case_ctx, frame_idx) != 0) {
                printf("Output files written before failure.\n");
                goto cleanup_file;
            }

            memcpy(case_ctx.fg_cpu, case_ctx.fg_hw, fg_bytes);
            memcpy(prev_cur, cur, cur_bytes);
        }
    }

    if (!g_quiet) {
        long frames = (long)frame_num;
        printf("IVE updatebgmodel hw avg = %ld(us), cpu avg = %ld(us), frames=%ld\n",
            hw_total_us / (frames ? frames : 1),
            has_cpu_update ? (cpu_total_us / (frames ? frames : 1)) : 0L,
            frames);
    }

    if (cfg->bg_path && write_file_u8(cfg->bg_path, bg_hw, width, height, bg_stride[0]) != 0)
        goto cleanup_file;
    if (cfg->chgsta_path && write_file_u32(cfg->chgsta_path, chgsta_hw, width, height, chgsta_stride[0]) != 0)
        goto cleanup_file;
    if (cfg->bgmodel_path && write_bgmodel(cfg->bgmodel_path, bgmodel_hw, bgmodel_row_bytes, height, bgmodel_stride[0]) != 0)
        goto cleanup_file;

    ret = 0;

cleanup_file:
    if (src_fp)
        fclose(src_fp);
cleanup:
    if (stat_alloc)
        bm_free_device(g_bm_handle, stat_mem);
    if (model_created)
        bm_image_destroy(&bgmodel_img);
    if (chg_created)
        bm_image_destroy(&chgsta_img);
    if (bg_created)
        bm_image_destroy(&bg_img);
    if (fg_created)
        bm_image_destroy(&fgflag_img);
    if (cur_created)
        bm_image_destroy(&cur_img);

    free(cur);
    free(prev_cur);
    free(fg_hw);
    free(fg_cpu);
    free(bg_hw);
    free(bg_cpu);
    free(bgmodel_hw);
    free(bgmodel_cpu);
    free(chgsta_hw);
    free(chgsta_cpu_u32);
    free(chgsta_img_cpu);
    free(chgsta_fg_cpu);
    free(chgsta_life_cpu);

    return ret;
}

static void *ive_updatebgmodel_thread(void *args)
{
    ive_updatebgmodel_thread_arg_t *cfg = (ive_updatebgmodel_thread_arg_t *)args;
    ive_updatebgmodel_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    if (g_quiet && !local_cfg.use_real_img) {
        const int total_width_steps = MAX_RANDOM_WIDTH / RANDOM_ALIGN;
        const int total_height_steps = MAX_RANDOM_HEIGHT / RANDOM_ALIGN;
        const int total_cases = total_width_steps * total_height_steps;
        const int progress_interval = 200;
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
                if (run_ive_updatebgmodel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
        printf("format = U8C1, width: %d , height: %d, frame_num: %d\n", cur_width, cur_height, local_cfg.frame_num);
        if (run_ive_updatebgmodel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_updatebgmodel FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_updatebgmodel PASSED!------\n");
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
    int frame_num = 16;
    const char *src_path = NULL;
    const char *bg_path = NULL;
    const char *chgsta_path = NULL;
    const char *bgmodel_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;
    pthread_t *threads = NULL;
    ive_updatebgmodel_thread_arg_t *thread_args = NULL;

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
    if (argc > 7 && !is_null_arg(argv[7])) bg_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) chgsta_path = argv[8];
    if (argc > 9 && !is_null_arg(argv[9])) bgmodel_path = argv[9];
    if (argc > 10) frame_num = atoi(argv[10]);
    if (argc > 11) quiet = atoi(argv[11]) != 0;
    if (argc > 12) dev_id = atoi(argv[12]);
    g_quiet = quiet;

    if (thread_num <= 0 || loop_num <= 0 || frame_num <= 0) {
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
    thread_args = (ive_updatebgmodel_thread_arg_t *)calloc(thread_num, sizeof(ive_updatebgmodel_thread_arg_t));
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
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].src_path = src_path;
        thread_args[i].bg_path = bg_path;
        thread_args[i].chgsta_path = chgsta_path;
        thread_args[i].bgmodel_path = bgmodel_path;

        if (pthread_create(&threads[i], NULL, ive_updatebgmodel_thread, &thread_args[i]) != 0) {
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
