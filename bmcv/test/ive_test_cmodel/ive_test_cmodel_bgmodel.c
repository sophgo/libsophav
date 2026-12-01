#define _POSIX_C_SOURCE 200809L
#include<stdio.h>
#include<stdlib.h>
#include<stdint.h>
#include<string.h>
#include<strings.h>
#include<limits.h>
#include<stddef.h>
#include<pthread.h>
#include<sys/time.h>
#include<time.h>

#include"cvi_ive.h"
#include"cvi_ive_cpu.h"
#include"bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec) - (start.tv_usec))
#define align_up(num, align) (((num) + ((align) - 1)) & ~((align) - 1))

typedef struct {
    int loop_num;
    int width;
    int height;
    int frame_num;
    int use_real_img;
    const char *src_path;
    const char *bgmodel_hw_path;
    const char *bgmodel_cpu_path;
} ive_bgmodel_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

extern bm_status_t bm_ive_image_calc_stride(bm_handle_t handle, int img_h, int img_w,
    bm_image_format_ext image_format, bm_image_data_format_ext data_type, int *stride);

extern int *CVI_CPU_MatchBgModel(
    uint16_t pstFgFlag_u16Stride,
    uint8_t *pstCurImg,
    uint8_t *pstBgModel,
    int a4,
    uint16_t pstBgDiffFg_u16Stride,
    uint8_t *pstFgFlag,
    CVI_S16 *pstBgDiffFg,
    CVI_S16 *pstFrmDiffFg,
    uint32_t BgModel_u32Stride,
    uint16_t u16Width,
    uint16_t u16Height,
    uint32_t *pstStatData,
    uint32_t u32CurFrmNum,
    uint32_t u32PreFrmNum,
    uint16_t u16TimeThr,
    uint8_t u8DiffThrCrlCoef,
    uint8_t u8DiffMaxThr,
    uint8_t u8DiffMinThr,
    uint8_t u8DiffThrInc,
    uint8_t u8FastLearnRate,
    uint8_t u8DetChgRegion) __attribute__((weak));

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
    printf("%s thread_num loop_num use_real_img width height src bgmodel_hw bgmodel_cpu frame_num [quiet] [dev_id]\n", prog_name);
    printf("frame_num: number of sequential frames for one run.\n");
    printf("when use_real_img = 1, src must contain frame_num raw Y frames.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 NULL bgmodel_hw bgmodel_cpu 2 0 0\n", prog_name);
    printf("%s 1 1 1 3840 2160 test_2160p_2frames.bin bgmodel_hw bgmodel_cpu 2 0 0\n", prog_name);
    printf("Note: frame_num should be >= 2. First frame initializes, subsequent frames run MatchBgModel+UpdateBgModel.\n");
}

static int read_file(FILE *fp, const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = (size_t)width * (size_t)per_pixel_bytes;
        size_t row_base = fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("failed to read file %s, expected %zu bytes, but read %zu bytes\n",
                   file_path, expected, row_base);
            return -1;
        }
    }
    return 0;
}

static int write_bgmodel(const char *path, const uint8_t *buffer, int row_bytes, int height, int stride)
{
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        printf("Unable to open output file %s\n", path);
        return -1;
    }
    for (int i = 0; i < height; i++) {
        size_t n = fwrite(buffer + i * stride, 1, (size_t)row_bytes, fp);
        if (n != (size_t)row_bytes) {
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
                for (int j = 0; j < width; j++)
                    row_base[j] = (uint8_t)(rand_r(seed) & 0xFF);
                break;
            }
            case 2: {
                uint16_t *row_base = (uint16_t *)row;
                for (int j = 0; j < width; j++)
                    row_base[j] = (uint16_t)(rand_r(seed) & 0xFFFF);
                break;
            }
            default:
                break;
        }
    }
}

static void clear_padding_u8(uint8_t *buffer, int width, int height, int stride)
{
    if (stride <= width)
        return;
    int pad = stride - width;
    for (int i = 0; i < height; i++) {
        uint8_t *row = buffer + i * stride;
        memset(row + width, 0, (size_t)pad);
    }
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

static int random_aligned_side(unsigned int *seed, int requested_max, int absolute_max)
{
    int limit = requested_max;
    if (limit <= 0 || limit > absolute_max)
        limit = absolute_max;
    limit = (limit / RANDOM_ALIGN) * RANDOM_ALIGN;
    if (limit < RANDOM_ALIGN)
        limit = RANDOM_ALIGN;
    int steps = limit / RANDOM_ALIGN;
    int step = (int)(rand_r(seed) % steps);
    return (step + 1) * RANDOM_ALIGN;
}

static void init_match_attr(bmcv_ive_match_bgmodel_attr *attr)
{
    memset(attr, 0, sizeof(*attr));
    attr->u16_time_thr = 20;
    attr->u8_diff_thr_crl_coef = 0;
    attr->u8_diff_max_thr = 10;
    attr->u8_diff_min_thr = 10;
    attr->u8_diff_thr_inc = 0;
    attr->u8_fast_learn_rate = 4;
    attr->u8_det_chg_region = 1;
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

static void dump_match_attr(const char *label, const bmcv_ive_match_bgmodel_attr *attr)
{
    if (g_quiet)
        return;

    printf("%s: cur_frm=%u pre_frm=%u time_thr=%u diff_thr_crl_coef=%u diff_max_thr=%u diff_min_thr=%u diff_thr_inc=%u fast_learn_rate=%u det_chg_region=%u\n",
           label,
           attr->u32_cur_frm_num, attr->u32_pre_frm_num, attr->u16_time_thr,
           attr->u8_diff_thr_crl_coef, attr->u8_diff_max_thr, attr->u8_diff_min_thr,
           attr->u8_diff_thr_inc, attr->u8_fast_learn_rate, attr->u8_det_chg_region);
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


typedef struct {
    bm_image *cur_img;
    bm_image *bgmodel_img;
    bm_image *fgflag_img;
    bm_image *diff_img;
    bm_image *bg_img;
    bm_image *chgsta_img;
    bm_device_mem_t match_stat_mem;
    bm_device_mem_t update_stat_mem;
    int width;
    int height;
    int cur_stride;
    int fg_stride;
    int diff_stride;
    int bg_stride;
    int chgsta_stride;
    int bgmodel_stride;
    int bgmodel_row_bytes;
    bmcv_ive_match_bgmodel_attr *match_attr;
    bmcv_ive_update_bgmodel_attr *update_attr;
    uint8_t *fg_hw;
    int8_t *diff_hw;
    uint8_t *bg_hw;
    uint8_t *bgmodel_hw;
    uint32_t *chgsta_hw;
    bmcv_ive_bg_stat_data *match_stat_hw;
    bmcv_ive_bg_stat_data *update_stat_hw;
    uint8_t *fg_cpu;
    int16_t *diff_cpu;
    int16_t *frm_diff_cpu;
    uint8_t *bg_cpu;
    uint8_t *bgmodel_cpu;
    uint32_t *chgsta_cpu_u32;
    uint8_t *chgsta_img_cpu;
    int8_t *chgsta_fg_cpu;
    uint16_t *chgsta_life_cpu;
    uint32_t *match_stat_cpu;
    uint32_t *update_stat_cpu;
} ive_bgmodel_case_ctx_t;

static int cmp_bytes(const uint8_t *got, const uint8_t *exp, int row_bytes, int height, int got_stride, int exp_stride)
{
    const int max_report = g_quiet ? 0 : 32;
    int mismatch_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row_got = got + y * got_stride;
        const uint8_t *row_exp = exp + y * exp_stride;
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

static int ive_bgmodel_hw(ive_bgmodel_case_ctx_t *ctx, uint8_t *cur, long *hw_cost_us)
{
    struct timeval t1;
    struct timeval t2;
    bm_status_t bm_ret;

    void *cur_plane[1] = { cur };
    void *fg_plane[1] = { ctx->fg_hw };
    void *diff_plane[1] = { ctx->diff_hw };
    void *bg_plane[1] = { ctx->bg_hw };
    void *chgsta_plane[1] = { ctx->chgsta_hw };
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
    bm_ret = bm_image_copy_host_to_device(*ctx->diff_img, diff_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device diff failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->bg_img, bg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device bg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_host_to_device(*ctx->chgsta_img, chgsta_plane);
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
        printf("[HW] Calling bmcv_ive_match_bgmodel: w=%d h=%d cur_stride=%d fg_stride=%d diff_stride=%d bgmodel_row_bytes=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->cur_stride, ctx->fg_stride, ctx->diff_stride,
               ctx->bgmodel_row_bytes, ctx->bgmodel_stride);
        dump_match_attr("[HW] match attr", ctx->match_attr);
        dump_bgmodel_bytes("[HW] bgmodel before match", ctx->bgmodel_hw,
                           ctx->width, ctx->height, ctx->bgmodel_stride);
    }
    bm_ret = bmcv_ive_match_bgmodel(g_bm_handle, *ctx->cur_img, *ctx->bgmodel_img,
                                    *ctx->fgflag_img, *ctx->diff_img,
                                    ctx->match_stat_mem, *ctx->match_attr);
    if (bm_ret != BM_SUCCESS) {
        printf("bmcv_ive_match_bgmodel failed, ret=%d\n", bm_ret);
        return -1;
    }

    if (!g_quiet) {
        printf("[HW] Calling bmcv_ive_update_bgmodel: w=%d h=%d cur_stride=%d fg_stride=%d bg_stride=%d chgsta_stride=%d bgmodel_row_bytes=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->cur_stride, ctx->fg_stride, ctx->bg_stride,
               ctx->chgsta_stride, ctx->bgmodel_row_bytes, ctx->bgmodel_stride);
        dump_update_attr("[HW] update attr", ctx->update_attr);
    }
    bm_ret = bmcv_ive_update_bgmodel(g_bm_handle, ctx->cur_img, ctx->bgmodel_img, ctx->fgflag_img,
                                     ctx->bg_img, ctx->chgsta_img, ctx->update_stat_mem, *ctx->update_attr);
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
    bm_ret = bm_image_copy_device_to_host(*ctx->diff_img, diff_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host diff failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_device_to_host(*ctx->bg_img, bg_plane);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host bg failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_image_copy_device_to_host(*ctx->chgsta_img, chgsta_plane);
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

    bm_ret = bm_memcpy_d2s(g_bm_handle, ctx->match_stat_hw, ctx->match_stat_mem);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_memcpy_d2s match stat failed, ret=%d\n", bm_ret);
        return -1;
    }
    bm_ret = bm_memcpy_d2s(g_bm_handle, ctx->update_stat_hw, ctx->update_stat_mem);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_memcpy_d2s update stat failed, ret=%d\n", bm_ret);
        return -1;
    }

    return 0;
}

static int ive_bgmodel_cpu(ive_bgmodel_case_ctx_t *ctx, uint8_t *cur, long *cpu_cost_us)
{
    struct timeval t1;
    struct timeval t2;
    int diff_stride_elems = ctx->diff_stride / (int)sizeof(int16_t);

    gettimeofday(&t1, NULL);
    if (!g_quiet) {
        printf("[CPU] Calling CVI_CPU_MatchBgModel: w=%d h=%d cur_stride=%d fg_stride=%d diff_stride_elems=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->cur_stride, ctx->fg_stride,
               diff_stride_elems, ctx->bgmodel_stride);
        dump_match_attr("[CPU] match attr", ctx->match_attr);
        dump_bgmodel_bytes("[CPU] bgmodel before match", ctx->bgmodel_cpu,
                           ctx->width, ctx->height, ctx->bgmodel_stride);
    }

    int *match_ret = CVI_CPU_MatchBgModel(
        (CVI_U16)ctx->cur_stride,
        cur,
        ctx->bgmodel_cpu,
        0,
        (CVI_U16)diff_stride_elems,
        ctx->fg_cpu,
        ctx->diff_cpu,
        ctx->frm_diff_cpu,
        (CVI_U32)ctx->bgmodel_stride,
        (CVI_U16)ctx->width,
        (CVI_U16)ctx->height,
        ctx->match_stat_cpu,
        ctx->match_attr->u32_cur_frm_num,
        ctx->match_attr->u32_pre_frm_num,
        ctx->match_attr->u16_time_thr,
        ctx->match_attr->u8_diff_thr_crl_coef,
        ctx->match_attr->u8_diff_max_thr,
        ctx->match_attr->u8_diff_min_thr,
        ctx->match_attr->u8_diff_thr_inc,
        ctx->match_attr->u8_fast_learn_rate,
        ctx->match_attr->u8_det_chg_region);
    if (!match_ret)
        return -1;

    if (!g_quiet) {
        printf("[CPU] Calling CVI_CPU_UpdateBgModel: w=%d h=%d fg_stride=%d bg_stride=%d chgsta_life_stride=%d bgmodel_stride=%d\n",
               ctx->width, ctx->height, ctx->fg_stride, ctx->bg_stride,
               ctx->chgsta_stride / 2, ctx->bgmodel_stride);
        dump_update_attr("[CPU] update attr", ctx->update_attr);
    }
    int *update_ret = CVI_CPU_UpdateBgModel(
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
        ctx->update_stat_cpu,
        ctx->update_attr->u32_cur_frm_num,
        ctx->update_attr->u32_pre_chk_time,
        ctx->update_attr->u32_frm_chk_period,
        ctx->update_attr->u32_init_min_time,
        ctx->update_attr->u32_sty_bg_min_blend_time,
        ctx->update_attr->u32_sty_bg_max_blend_time,
        ctx->update_attr->u32_dyn_bg_min_blend_time,
        ctx->update_attr->u16_fg_max_fade_time,
        ctx->update_attr->u16_bg_max_fade_time,
        ctx->update_attr->u32_static_det_min_time,
        ctx->update_attr->u8_sty_bg_acc_time_rate_thr,
        ctx->update_attr->u8_chg_bg_acc_time_rate_thr,
        ctx->update_attr->u8_dyn_bg_acc_time_thr,
        ctx->update_attr->u8_dyn_bg_depth,
        ctx->update_attr->u8_bg_eff_sta_rate_thr,
        ctx->update_attr->u8_acce_bg_learn,
        ctx->update_attr->u8_det_chg_region);
    if (!update_ret)
        return -1;

    gettimeofday(&t2, NULL);
    *cpu_cost_us += TIME_COST_US(t1, t2);
    dump_bgmodel_bytes("[CPU] bgmodel after update", ctx->bgmodel_cpu,
                       ctx->width, ctx->height, ctx->bgmodel_stride);

    int chgsta_stride_u32 = ctx->chgsta_stride / (int)sizeof(uint32_t);
    int chgsta_life_stride = ctx->chgsta_stride / 2;
    for (int y = 0; y < ctx->height; y++) {
        uint32_t *row_dst = ctx->chgsta_cpu_u32 + y * chgsta_stride_u32;
        const uint8_t *row_img = ctx->chgsta_img_cpu + y * ctx->fg_stride;
        const int8_t *row_fg = ctx->chgsta_fg_cpu + y * ctx->fg_stride;
        const uint16_t *row_life = ctx->chgsta_life_cpu + y * chgsta_life_stride;
        for (int x = 0; x < ctx->width; x++) {
            row_dst[x] = (uint32_t)row_img[x] |
                         ((uint32_t)(uint8_t)row_fg[x] << 8) |
                         ((uint32_t)row_life[x] << 16);
        }
    }

    return 0;
}

static int cmp_ive_bgmodel(const ive_bgmodel_case_ctx_t *ctx, int frame_idx)
{
    if (cmp_bytes(ctx->bgmodel_hw, ctx->bgmodel_cpu,
                  ctx->bgmodel_row_bytes, ctx->height,
                  ctx->bgmodel_stride, ctx->bgmodel_stride) != 0) {
        printf("bgmodel mismatch at frame %d\n", frame_idx);
        return -1;
    }

    if ((uint32_t)ctx->match_stat_hw->u32_pix_num != ctx->match_stat_cpu[0] ||
        (uint32_t)ctx->match_stat_hw->u32_sum_lum != ctx->match_stat_cpu[1]) {
        printf("match stat mismatch at frame %d: hw(pix=%u,sum=%u) cpu(pix=%u,sum=%u)\n",
            frame_idx,
            ctx->match_stat_hw->u32_pix_num,
            ctx->match_stat_hw->u32_sum_lum,
            ctx->match_stat_cpu[0],
            ctx->match_stat_cpu[1]);
        return -1;
    }

    if ((uint32_t)ctx->update_stat_hw->u32_pix_num != ctx->update_stat_cpu[0] ||
        (uint32_t)ctx->update_stat_hw->u32_sum_lum != ctx->update_stat_cpu[1]) {
        printf("update stat mismatch at frame %d: hw(pix=%u,sum=%u) cpu(pix=%u,sum=%u)\n",
            frame_idx,
            ctx->update_stat_hw->u32_pix_num,
            ctx->update_stat_hw->u32_sum_lum,
            ctx->update_stat_cpu[0],
            ctx->update_stat_cpu[1]);
        return -1;
    }

    return 0;
}

static int run_ive_bgmodel_case(const ive_bgmodel_thread_arg_t *cfg,
                                int width,
                                int height,
                                unsigned int *seed)
{
    int cur_stride[4] = {0};
    int fg_stride[4] = {0};
    int diff_stride[4] = {0};
    int bg_stride[4] = {0};
    int chgsta_stride[4] = {0};
    int bgmodel_stride[4] = {0};

    bm_image cur_img;
    bm_image bgmodel_img;
    bm_image fgflag_img;
    bm_image diff_img;
    bm_image bg_img;
    bm_image chgsta_img;

    int cur_created = 0;
    int bgmodel_created = 0;
    int fg_created = 0;
    int diff_created = 0;
    int bg_created = 0;
    int chg_created = 0;

    bm_device_mem_t match_stat_mem;
    bm_device_mem_t update_stat_mem;
    int match_stat_alloc = 0;
    int update_stat_alloc = 0;

    const int frame_num = cfg->frame_num;
    const int bgmodel_row_bytes = width * (int)sizeof(bmcv_ive_bg_model_pix);

    size_t cur_bytes;
    size_t fg_bytes;
    size_t diff_bytes;
    size_t diff_cpu_bytes;
    size_t bg_bytes;
    size_t chgsta_bytes;
    size_t chgsta_life_bytes;
    size_t bgmodel_bytes;

    uint8_t *cur = NULL;
    uint8_t *prev_cur = NULL;
    uint8_t *fg_hw = NULL;
    uint8_t *fg_cpu = NULL;
    int8_t *diff_hw = NULL;
    int16_t *diff_cpu = NULL;
    int16_t *frm_diff_cpu = NULL;
    uint8_t *bg_hw = NULL;
    uint8_t *bg_cpu = NULL;
    uint8_t *bgmodel_hw = NULL;
    uint8_t *bgmodel_cpu = NULL;
    uint32_t *chgsta_hw = NULL;
    uint32_t *chgsta_cpu_u32 = NULL;
    uint8_t *chgsta_img_cpu = NULL;
    int8_t *chgsta_fg_cpu = NULL;
    uint16_t *chgsta_life_cpu = NULL;
    bmcv_ive_bg_stat_data match_stat_hw;
    bmcv_ive_bg_stat_data update_stat_hw;
    uint32_t match_stat_cpu[4] = {0};
    uint32_t update_stat_cpu[4] = {0};

    FILE *src_fp = NULL;

    bm_status_t bm_ret;
    int ret = -1;
    int has_cpu_bgmodel = (CVI_CPU_MatchBgModel != NULL && CVI_CPU_UpdateBgModel != NULL);

    bmcv_ive_match_bgmodel_attr match_attr;
    bmcv_ive_update_bgmodel_attr update_attr;
    init_match_attr(&match_attr);
    init_update_attr(&update_attr);

    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, cur_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, fg_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, diff_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, bg_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_U32, chgsta_stride);
    bm_ive_image_calc_stride(g_bm_handle, height, bgmodel_row_bytes, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, bgmodel_stride);

    cur_bytes = (size_t)cur_stride[0] * (size_t)height;
    fg_bytes = (size_t)fg_stride[0] * (size_t)height;
    diff_bytes = (size_t)diff_stride[0] * (size_t)height;
    diff_cpu_bytes = (size_t)align_up(width * (int)sizeof(int16_t), 16) * (size_t)height;
    bg_bytes = (size_t)bg_stride[0] * (size_t)height;
    chgsta_bytes = (size_t)chgsta_stride[0] * (size_t)height;
    chgsta_life_bytes = (size_t)(chgsta_stride[0] / 2) * (size_t)height * sizeof(uint16_t);
    bgmodel_bytes = (size_t)bgmodel_stride[0] * (size_t)height;

    cur = (uint8_t *)malloc(cur_bytes);
    prev_cur = (uint8_t *)malloc(cur_bytes);
    fg_hw = (uint8_t *)malloc(fg_bytes);
    fg_cpu = (uint8_t *)malloc(fg_bytes);
    diff_hw = (int8_t *)malloc(diff_bytes);
    diff_cpu = (int16_t *)malloc(diff_cpu_bytes);
    frm_diff_cpu = (int16_t *)malloc(diff_cpu_bytes);
    bg_hw = (uint8_t *)malloc(bg_bytes);
    bg_cpu = (uint8_t *)malloc(bg_bytes);
    bgmodel_hw = (uint8_t *)malloc(bgmodel_bytes);
    bgmodel_cpu = (uint8_t *)malloc(bgmodel_bytes);
    chgsta_hw = (uint32_t *)malloc(chgsta_bytes);
    chgsta_cpu_u32 = (uint32_t *)malloc(chgsta_bytes);
    chgsta_img_cpu = (uint8_t *)malloc(fg_bytes);
    chgsta_fg_cpu = (int8_t *)malloc(fg_bytes);
    chgsta_life_cpu = (uint16_t *)malloc(chgsta_life_bytes);

    if (!cur || !prev_cur || !fg_hw || !fg_cpu || !diff_hw || !diff_cpu || !frm_diff_cpu ||
        !bg_hw || !bg_cpu || !bgmodel_hw || !bgmodel_cpu || !chgsta_hw || !chgsta_cpu_u32 ||
        !chgsta_img_cpu || !chgsta_fg_cpu || !chgsta_life_cpu) {
        printf("malloc failed in run_ive_bgmodel_case\n");
        goto cleanup;
    }

    memset(prev_cur, 0, cur_bytes);
    memset(fg_hw, 0, fg_bytes);
    memset(fg_cpu, 0, fg_bytes);
    memset(diff_hw, 0, diff_bytes);
    memset(diff_cpu, 0, diff_cpu_bytes);
    memset(frm_diff_cpu, 0, diff_cpu_bytes);
    memset(bg_hw, 0, bg_bytes);
    memset(bg_cpu, 0, bg_bytes);
    memset(bgmodel_hw, 0, bgmodel_bytes);
    memset(bgmodel_cpu, 0, bgmodel_bytes);
    memset(chgsta_hw, 0, chgsta_bytes);
    memset(chgsta_cpu_u32, 0, chgsta_bytes);
    memset(chgsta_img_cpu, 0, fg_bytes);
    memset(chgsta_fg_cpu, 0, fg_bytes);
    memset(chgsta_life_cpu, 0, chgsta_life_bytes);
    memset(&match_stat_hw, 0, sizeof(match_stat_hw));
    memset(&update_stat_hw, 0, sizeof(update_stat_hw));
    memset(match_stat_cpu, 0, sizeof(match_stat_cpu));
    memset(update_stat_cpu, 0, sizeof(update_stat_cpu));

    if (!has_cpu_bgmodel && !g_quiet) {
        printf("warning: CVI bgmodel CPU symbols not found, skip HW/CPU compare.\n");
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

    bm_ret = bm_image_create(g_bm_handle, height, bgmodel_row_bytes, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &bgmodel_img, bgmodel_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create bgmodel_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bgmodel_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &fgflag_img, fg_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create fgflag_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    fg_created = 1;

    bm_ret = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, &diff_img, diff_stride);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_create diff_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    diff_created = 1;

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

    bm_ret = bm_image_alloc_dev_mem(cur_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem cur_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(bgmodel_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bgmodel_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(fgflag_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem fgflag_img failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    bm_ret = bm_image_alloc_dev_mem(diff_img, BMCV_HEAP1_ID);
    if (bm_ret != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem diff_img failed, ret=%d\n", bm_ret);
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

    bm_ret = bm_malloc_device_byte(g_bm_handle, &match_stat_mem, (unsigned int)sizeof(bmcv_ive_bg_stat_data));
    if (bm_ret != BM_SUCCESS) {
        printf("bm_malloc_device_byte match_stat_mem failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    match_stat_alloc = 1;

    bm_ret = bm_malloc_device_byte(g_bm_handle, &update_stat_mem, (unsigned int)sizeof(bmcv_ive_bg_stat_data));
    if (bm_ret != BM_SUCCESS) {
        printf("bm_malloc_device_byte update_stat_mem failed, ret=%d\n", bm_ret);
        goto cleanup_file;
    }
    update_stat_alloc = 1;

    long hw_total_us = 0;
    long cpu_total_us = 0;

    ive_bgmodel_case_ctx_t case_ctx;
    memset(&case_ctx, 0, sizeof(case_ctx));
    case_ctx.cur_img = &cur_img;
    case_ctx.bgmodel_img = &bgmodel_img;
    case_ctx.fgflag_img = &fgflag_img;
    case_ctx.diff_img = &diff_img;
    case_ctx.bg_img = &bg_img;
    case_ctx.chgsta_img = &chgsta_img;
    case_ctx.match_stat_mem = match_stat_mem;
    case_ctx.update_stat_mem = update_stat_mem;
    case_ctx.width = width;
    case_ctx.height = height;
    case_ctx.cur_stride = cur_stride[0];
    case_ctx.fg_stride = fg_stride[0];
    case_ctx.diff_stride = diff_cpu_bytes / height;
    case_ctx.bg_stride = bg_stride[0];
    case_ctx.chgsta_stride = chgsta_stride[0];
    case_ctx.bgmodel_stride = bgmodel_stride[0];
    case_ctx.bgmodel_row_bytes = bgmodel_row_bytes;
    case_ctx.match_attr = &match_attr;
    case_ctx.update_attr = &update_attr;
    case_ctx.fg_hw = fg_hw;
    case_ctx.diff_hw = diff_hw;
    case_ctx.bg_hw = bg_hw;
    case_ctx.bgmodel_hw = bgmodel_hw;
    case_ctx.chgsta_hw = chgsta_hw;
    case_ctx.match_stat_hw = &match_stat_hw;
    case_ctx.update_stat_hw = &update_stat_hw;
    case_ctx.fg_cpu = fg_cpu;
    case_ctx.diff_cpu = diff_cpu;
    case_ctx.frm_diff_cpu = frm_diff_cpu;
    case_ctx.bg_cpu = bg_cpu;
    case_ctx.bgmodel_cpu = bgmodel_cpu;
    case_ctx.chgsta_cpu_u32 = chgsta_cpu_u32;
    case_ctx.chgsta_img_cpu = chgsta_img_cpu;
    case_ctx.chgsta_fg_cpu = chgsta_fg_cpu;
    case_ctx.chgsta_life_cpu = chgsta_life_cpu;
    case_ctx.match_stat_cpu = match_stat_cpu;
    case_ctx.update_stat_cpu = update_stat_cpu;

    for (int frame_idx = 0; frame_idx < frame_num; ++frame_idx) {
        if (cfg->use_real_img) {
            if (read_file(src_fp, cfg->src_path, cur, width, height, cur_stride[0], 1) != 0) {
                printf("input file is too short for frame %d\n", frame_idx);
                goto cleanup_file;
            }
            clear_padding_u8(cur, width, height, cur_stride[0]);
        } else {
            fill_random(cur, width, height, cur_stride[0], 1, seed);
            clear_padding_u8(cur, width, height, cur_stride[0]);
        }

        if (frame_idx > 0 && !g_quiet) {
            int input_diff_cnt = count_frame_diff(cur, prev_cur, width, height, cur_stride[0]);
            int meaningful_input_diff_cnt = count_frame_absdiff_ge(cur, prev_cur, width, height, cur_stride[0], 10);
            printf("Frame %d: input differs from previous frame at %d pixels, absdiff >= 10 at %d pixels\n",
                   frame_idx, input_diff_cnt, meaningful_input_diff_cnt);
        }

        if (frame_idx == 0) {
            init_bgmodel_hw_from_frame((bmcv_ive_bg_model_pix *)bgmodel_hw, width, height,
                                       bgmodel_stride[0], cur, cur_stride[0], match_attr.u8_diff_min_thr);
            init_bgmodel_cpu_from_frame((IVE_BG_MODEL_PIX_S *)bgmodel_cpu, width, height,
                                        bgmodel_stride[0], cur, cur_stride[0], match_attr.u8_diff_min_thr);
            memcpy(prev_cur, cur, cur_bytes);
            memset(fg_hw, 0, fg_bytes);
            memset(fg_cpu, 0, fg_bytes);
            memset(diff_hw, 0, diff_bytes);
            memset(diff_cpu, 0, diff_cpu_bytes);
            memset(frm_diff_cpu, 0, diff_cpu_bytes);
            memset(bg_hw, 0, bg_bytes);
            memset(bg_cpu, 0, bg_bytes);
            memset(chgsta_hw, 0, chgsta_bytes);
            memset(chgsta_cpu_u32, 0, chgsta_bytes);
            memset(chgsta_img_cpu, 0, fg_bytes);
            memset(chgsta_fg_cpu, 0, fg_bytes);
            memset(chgsta_life_cpu, 0, chgsta_life_bytes);
            if (!g_quiet) {
                printf("Frame 0 initializes bgmodel and is not processed.\n");
            }
            match_attr.u32_cur_frm_num = 1;
            update_attr.u32_cur_frm_num = 1;
            update_attr.u32_pre_chk_time = 1;
            continue;
        }

        memset(fg_hw, 0, fg_bytes);
        memset(fg_cpu, 0, fg_bytes);
        memset(diff_hw, 0, diff_bytes);
        memset(diff_cpu, 0, diff_cpu_bytes);
        memset(frm_diff_cpu, 0, diff_cpu_bytes);
        memset(bg_hw, 0, bg_bytes);
        memset(bg_cpu, 0, bg_bytes);
        memset(chgsta_hw, 0, chgsta_bytes);
        memset(chgsta_cpu_u32, 0, chgsta_bytes);
        memset(chgsta_img_cpu, 0, fg_bytes);
        memset(chgsta_fg_cpu, 0, fg_bytes);
        memset(chgsta_life_cpu, 0, chgsta_life_bytes);
        memset(match_stat_cpu, 0, sizeof(match_stat_cpu));
        memset(update_stat_cpu, 0, sizeof(update_stat_cpu));
        memset(&match_stat_hw, 0, sizeof(match_stat_hw));
        memset(&update_stat_hw, 0, sizeof(update_stat_hw));

        match_attr.u32_pre_frm_num = match_attr.u32_cur_frm_num;
        match_attr.u32_cur_frm_num = (uint32_t)(frame_idx + 1);
        update_attr.u32_cur_frm_num = match_attr.u32_cur_frm_num;

        if (ive_bgmodel_hw(&case_ctx, cur, &hw_total_us) != 0)
            goto cleanup_file;

        if (has_cpu_bgmodel) {
            if (ive_bgmodel_cpu(&case_ctx, cur, &cpu_total_us) != 0)
                goto cleanup_file;

            if (!g_quiet) {
                printf("Frame %d: HW match pix=%u sum=%u, CPU match pix=%u sum=%u, HW update pix=%u sum=%u, CPU update pix=%u sum=%u\n",
                       frame_idx,
                       match_stat_hw.u32_pix_num, match_stat_hw.u32_sum_lum,
                       match_stat_cpu[0], match_stat_cpu[1],
                       update_stat_hw.u32_pix_num, update_stat_hw.u32_sum_lum,
                       update_stat_cpu[0], update_stat_cpu[1]);
            }
            if (cmp_ive_bgmodel(&case_ctx, frame_idx) != 0) {
                printf("Output files written before failure.\n");
                goto cleanup_file;
            }

            memcpy(prev_cur, cur, cur_bytes);
        }
    }

    if (!g_quiet) {
        long frames = (long)frame_num;
        printf("IVE bgmodel hw avg = %ld(us), cpu avg = %ld(us), frames=%ld\n",
            hw_total_us / (frames ? frames : 1),
            has_cpu_bgmodel ? (cpu_total_us / (frames ? frames : 1)) : 0L,
            frames);
    }

    if (cfg->bgmodel_hw_path && write_bgmodel(cfg->bgmodel_hw_path, bgmodel_hw, bgmodel_row_bytes, height, bgmodel_stride[0]) != 0)
        goto cleanup_file;
    if (cfg->bgmodel_cpu_path && write_bgmodel(cfg->bgmodel_cpu_path, bgmodel_cpu, bgmodel_row_bytes, height, bgmodel_stride[0]) != 0)
        goto cleanup_file;

    ret = 0;

cleanup_file:
    if (src_fp)
        fclose(src_fp);
cleanup:
    if (update_stat_alloc)
        bm_free_device(g_bm_handle, update_stat_mem);
    if (match_stat_alloc)
        bm_free_device(g_bm_handle, match_stat_mem);
    if (chg_created)
        bm_image_destroy(&chgsta_img);
    if (bg_created)
        bm_image_destroy(&bg_img);
    if (diff_created)
        bm_image_destroy(&diff_img);
    if (fg_created)
        bm_image_destroy(&fgflag_img);
    if (bgmodel_created)
        bm_image_destroy(&bgmodel_img);
    if (cur_created)
        bm_image_destroy(&cur_img);

    free(cur);
    free(prev_cur);
    free(fg_hw);
    free(fg_cpu);
    free(diff_hw);
    free(diff_cpu);
    free(frm_diff_cpu);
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

static void *ive_bgmodel_thread(void *args)
{
    ive_bgmodel_thread_arg_t *cfg = (ive_bgmodel_thread_arg_t *)args;
    ive_bgmodel_thread_arg_t local_cfg = *cfg;
    unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

    for (int i = 0; i < local_cfg.loop_num; i++) {
        int cur_width = local_cfg.width;
        int cur_height = local_cfg.height;
        if (!local_cfg.use_real_img && (local_cfg.width <= 0 || local_cfg.height <= 0)) {
            cur_width = random_aligned_side(&seed, local_cfg.width, MAX_RANDOM_WIDTH);
            cur_height = random_aligned_side(&seed, local_cfg.height, MAX_RANDOM_HEIGHT);
        }
        printf("format = U8C1, width: %d, height: %d, frames: %d\n", cur_width, cur_height, local_cfg.frame_num);
        if (run_ive_bgmodel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_bgmodel FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_bgmodel PASSED!------\n");
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int thread_num = 1;
    int loop_num = 1;
    int use_real_img = 0;
    int width = 3840;
    int height = 2160;
    int frame_num = 2;
    const char *src_path = NULL;
    const char *bgmodel_hw_path = NULL;
    const char *bgmodel_cpu_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;
    pthread_t *threads = NULL;
    ive_bgmodel_thread_arg_t *thread_args = NULL;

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
    if (argc > 7 && !is_null_arg(argv[7])) bgmodel_hw_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) bgmodel_cpu_path = argv[8];
    if (argc > 9) frame_num = atoi(argv[9]);
    if (argc > 10) quiet = atoi(argv[10]) != 0;
    if (argc > 11) dev_id = atoi(argv[11]);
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

    threads = (pthread_t *)calloc((size_t)thread_num, sizeof(pthread_t));
    thread_args = (ive_bgmodel_thread_arg_t *)calloc((size_t)thread_num, sizeof(ive_bgmodel_thread_arg_t));
    if (!threads || !thread_args) {
        printf("Failed to allocate thread resources\n");
        ret = -1;
        goto exit;
    }

    for (int i = 0; i < thread_num; i++) {
        thread_args[i].loop_num = loop_num;
        thread_args[i].width = width;
        thread_args[i].height = height;
        thread_args[i].frame_num = frame_num;
        thread_args[i].use_real_img = use_real_img;
        thread_args[i].src_path = src_path;
        thread_args[i].bgmodel_hw_path = bgmodel_hw_path;
        thread_args[i].bgmodel_cpu_path = bgmodel_cpu_path;
        if (pthread_create(&threads[i], NULL, ive_bgmodel_thread, &thread_args[i]) != 0) {
            printf("pthread_create failed\n");
            ret = -1;
            thread_num = i;
            goto join_threads;
        }
    }

join_threads:
    for (int i = 0; i < thread_num; i++) {
        void *thread_ret = NULL;
        pthread_join(threads[i], &thread_ret);
        if ((intptr_t)thread_ret != 0)
            ret = -1;
    }

exit:
    free(threads);
    free(thread_args);
    if (g_bm_handle)
        bm_dev_free(g_bm_handle);
    return ret;
}
