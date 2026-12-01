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
    const char *fg_path;
    const char *diff_path;
    const char *bgmodel_path;
} ive_matchbgmodel_thread_arg_t;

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


static int is_null_arg(const char *arg)
{
    return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
    printf("usage:\n");
    printf("%s thread_num loop_num use_real_img width height src fg_dst diff_dst bgmodel_dst frame_num [quiet] [dev_id]\n", prog_name);
    printf("frame_num: number of sequential frames for one run.\n");
    printf("when use_real_img = 1, src must contain frame_num raw Y frames.\n");
    printf("example:\n");
    printf("%s\n", prog_name);
    printf("%s 1 1 0 352 288 NULL NULL NULL NULL 2 0 0\n", prog_name);
    printf("%s 1 1 1 352 288 ive_data/campus.u8c1.1_100.raw out/fg.bin out/diff.bin out/bgmodel.bin 2 0 0\n", prog_name);
    printf("Note: frame_num should be >= 2 for proper bgmodel testing.\n");
    printf("First frame initializes bgmodel, subsequent frames use the updated bgmodel.\n");
}

static int read_file(FILE *fp, const char *file_path, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    for (int i = 0; i < height; i++) {
        uint8_t *row = (uint8_t *)buffer + i * stride;
        size_t expected = width * per_pixel_bytes;
        size_t row_base = fread(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("failed to read file %s, expected %zu bytes, but read %zu bytes\n",
                   file_path, expected, row_base);
            return -1;
        }
    }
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
        size_t expected = width * per_pixel_bytes;
        size_t row_base = fwrite(row, sizeof(uint8_t), expected, fp);
        if (expected != row_base) {
            printf("failed to write file %s\n", file_path);
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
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
            case 4: {
                uint32_t *row_base = (uint32_t *)row;
                for (int j = 0; j < width; j++)
                    row_base[j] = (uint32_t)rand_r(seed);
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

static int write_file_with_suffix(const char *path, const char *suffix, void *buffer, int width, int height, int stride, int per_pixel_bytes)
{
    char out_path[512];
    if (path == NULL)
        return 0;
    snprintf(out_path, sizeof(out_path), "%s%s", path, suffix);
    return write_file(out_path, buffer, width, height, stride, per_pixel_bytes);
}

static void dump_bytes(const char *tag, const void *ptr, int bytes)
{
    const uint8_t *p = (const uint8_t *)ptr;
    printf("%s:", tag);
    for (int i = 0; i < bytes; i++)
        printf(" %02x", p[i]);
    printf("\n");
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


static int count_active_fg_flag(const uint8_t *buffer, int width, int height, int stride)
{
    int active_cnt = 0;
    for (int y = 0; y < height; y++) {
        const uint8_t *row = buffer + y * stride;
        for (int x = 0; x < width; x++) {
            if ((row[x] & 0x3) != 0)
                ++active_cnt;
        }
    }
    return active_cnt;
}

static int count_nonzero_s8(const int8_t *buffer, int width, int height, int stride)
{
    int nonzero_cnt = 0;
    for (int y = 0; y < height; y++) {
        const int8_t *row = buffer + y * stride;
        for (int x = 0; x < width; x++) {
            if (row[x] != 0)
                ++nonzero_cnt;
        }
    }
    return nonzero_cnt;
}


static int count_nonzero_s16(const int16_t *buffer, int width, int height, int stride_bytes)
{
    int nonzero_cnt = 0;
    int stride_elems = stride_bytes / (int)sizeof(int16_t);
    for (int y = 0; y < height; y++) {
        const int16_t *row = buffer + y * stride_elems;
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

static void setup_image(IVE_IMAGE_S *image, void *buffer, int width, int height, int stride, IVE_IMAGE_TYPE_E type)
{
    memset(image, 0, sizeof(*image));
    image->enType = type;
    image->u32Width = (uint32_t)width;
    image->u32Height = (uint32_t)height;
    image->au32Stride[0] = (uint32_t)stride;
    image->au64VirAddr[0] = (uint64_t)(uintptr_t)buffer;
}

static int ive_matchbgmodel_hw(bm_handle_t handle,
                               uint8_t *src,
                               uint8_t *bg,
                               uint8_t *fg,
                               int8_t *diff,
                               bmcv_ive_bg_stat_data *stat,
                               int width,
                               int height,
                               int src_stride,
                               int fg_stride,
                               int diff_stride,
                               int bg_stride,
                               bmcv_ive_match_bgmodel_attr *attr)
{
    bm_image src_img, bg_img, fg_img, diff_img;
    bm_device_mem_t stat_mem;
    bm_status_t status;
    int ret = 0;
    int src_created = 0, bg_created = 0, fg_created = 0, diff_created = 0;
    int stat_alloc = 0;

    int src_strides[4] = { src_stride, 0, 0, 0 };
    int fg_strides[4] = { fg_stride, 0, 0, 0 };
    int diff_strides[4] = { diff_stride, 0, 0, 0 };
    int bg_strides[4] = { bg_stride, 0, 0, 0 };

    status = bm_image_create(handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, src_strides);
    if (status != BM_SUCCESS) {
        printf("bm_image_create src failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    src_created = 1;

    int bg_row_bytes = width * (int)sizeof(bmcv_ive_bg_model_pix);
    status = bm_image_create(handle, height, bg_row_bytes, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &bg_img, bg_strides);
    if (status != BM_SUCCESS) {
        printf("bm_image_create bg failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    bg_created = 1;

    status = bm_image_create(handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &fg_img, fg_strides);
    if (status != BM_SUCCESS) {
        printf("bm_image_create fg failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    fg_created = 1;

    status = bm_image_create(handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, &diff_img, diff_strides);
    if (status != BM_SUCCESS) {
        printf("bm_image_create diff failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }
    diff_created = 1;

    if (bm_image_alloc_dev_mem(src_img, BMCV_HEAP1_ID) != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem src failed\n");
        ret = -1;
        goto hw_cleanup;
    }
    if (bm_image_alloc_dev_mem(bg_img, BMCV_HEAP1_ID) != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem bg failed\n");
        ret = -1;
        goto hw_cleanup;
    }
    if (bm_image_alloc_dev_mem(fg_img, BMCV_HEAP1_ID) != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem fg failed\n");
        ret = -1;
        goto hw_cleanup;
    }
    if (bm_image_alloc_dev_mem(diff_img, BMCV_HEAP1_ID) != BM_SUCCESS) {
        printf("bm_image_alloc_dev_mem diff failed\n");
        ret = -1;
        goto hw_cleanup;
    }
    if (bm_malloc_device_byte(handle, &stat_mem, sizeof(bmcv_ive_bg_stat_data)) != BM_SUCCESS) {
        printf("bm_malloc_device_byte stat failed\n");
        ret = -1;
        goto hw_cleanup;
    }
    stat_alloc = 1;

    void *src_planes[1] = { src };
    if (bm_image_copy_host_to_device(src_img, src_planes) != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device src failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    void *bg_planes[1] = { bg };
    if (bm_image_copy_host_to_device(bg_img, bg_planes) != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device bg failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    void *fg_planes_in[1] = { fg };
    if (bm_image_copy_host_to_device(fg_img, fg_planes_in) != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device fg failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    void *diff_planes_in[1] = { diff };
    if (bm_image_copy_host_to_device(diff_img, diff_planes_in) != BM_SUCCESS) {
        printf("bm_image_copy_host_to_device diff failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    if (!g_quiet) {
        printf("[HW] Calling bmcv_ive_match_bgmodel: w=%d, h=%d, src_stride=%d, bg_stride=%d, cur=%u, pre=%u\n",
               width, height, src_stride, bg_stride, attr->u32_cur_frm_num, attr->u32_pre_frm_num);
    }

    status = bmcv_ive_match_bgmodel(handle, src_img, bg_img, fg_img, diff_img, stat_mem, *attr);
    if (status != BM_SUCCESS) {
        printf("bmcv_ive_match_bgmodel failed, status=%d\n", status);
        ret = -1;
        goto hw_cleanup;
    }

    void *fg_planes[1] = { fg };
    if (bm_image_copy_device_to_host(fg_img, fg_planes) != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host fg failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    void *diff_planes[1] = { diff };
    if (bm_image_copy_device_to_host(diff_img, diff_planes) != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host diff failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    if (bm_image_copy_device_to_host(bg_img, bg_planes) != BM_SUCCESS) {
        printf("bm_image_copy_device_to_host bg failed\n");
        ret = -1;
        goto hw_cleanup;
    }

    if (bm_memcpy_d2s(handle, (void *)stat, stat_mem) != BM_SUCCESS) {
        printf("bm_memcpy_d2s stat failed\n");
        ret = -1;
        goto hw_cleanup;
    }

hw_cleanup:
    if (stat_alloc) {
        bm_free_device(handle, stat_mem);
    }
    if (diff_created) {
        bm_image_destroy(&diff_img);
    }
    if (fg_created) {
        bm_image_destroy(&fg_img);
    }
    if (bg_created) {
        bm_image_destroy(&bg_img);
    }
    if (src_created) {
        bm_image_destroy(&src_img);
    }
    return ret;
}

static int ive_matchbgmodel_cpu(uint8_t *src,
                                uint8_t *bg_model,
                                uint8_t *fg_flag,
                                int16_t *diff_fg,
                                int16_t *frm_diff,
                                uint32_t *stat_cpu,
                                int width,
                                int height,
                                int src_stride,
                                int fg_stride,
                                int diff_stride_bytes,
                                int bg_stride,
                                bmcv_ive_match_bgmodel_attr *attr)
{
    if (CVI_CPU_MatchBgModel == NULL) {
        printf("CVI_CPU_MatchBgModel is not linked, cannot run CPU reference.\n");
        return -1;
    }

    IVE_SRC_IMAGE_S stSrc;
    IVE_DST_IMAGE_S stBgModel;
    IVE_DST_IMAGE_S stFg;
    IVE_DST_IMAGE_S stDiff;
    IVE_DST_IMAGE_S stFrmDiff;

    int diff_stride_elems = diff_stride_bytes / (int)sizeof(int16_t);

    setup_image(&stSrc, src, width, height, src_stride, IVE_IMAGE_TYPE_U8C1);
    setup_image(&stBgModel, bg_model, width, height, bg_stride, IVE_IMAGE_TYPE_U8C1);
    setup_image(&stFg, fg_flag, width, height, fg_stride, IVE_IMAGE_TYPE_U8C1);
    setup_image(&stDiff, diff_fg, width, height, diff_stride_bytes, IVE_IMAGE_TYPE_S16C1);
    setup_image(&stFrmDiff, frm_diff, width, height, diff_stride_bytes, IVE_IMAGE_TYPE_S16C1);

    if (!g_quiet) {
        printf("[CPU] Calling CVI_CPU_MatchBgModel: w=%d, h=%d, src_stride=%d, bg_stride=%d, diff_stride_elems=%d, cur=%u, pre=%u\n",
               width, height, src_stride, bg_stride, diff_stride_elems,
               attr->u32_cur_frm_num, attr->u32_pre_frm_num);
    }

    int *ret_ptr = CVI_CPU_MatchBgModel(
        (CVI_U16)stSrc.au32Stride[0],
        (CVI_U8 *)(uintptr_t)stSrc.au64VirAddr[0],
        (CVI_U8 *)(uintptr_t)stBgModel.au64VirAddr[0],
        0,
        (CVI_U16)diff_stride_elems,
        (CVI_U8 *)(uintptr_t)stFg.au64VirAddr[0],
        (CVI_S16 *)(uintptr_t)stDiff.au64VirAddr[0],
        (CVI_S16 *)(uintptr_t)stFrmDiff.au64VirAddr[0],
        (CVI_U32)stBgModel.au32Stride[0],
        (CVI_U16)width,
        (CVI_U16)height,
        stat_cpu,
        attr->u32_cur_frm_num,
        attr->u32_pre_frm_num,
        attr->u16_time_thr,
        attr->u8_diff_thr_crl_coef,
        attr->u8_diff_max_thr,
        attr->u8_diff_min_thr,
        attr->u8_diff_thr_inc,
        attr->u8_fast_learn_rate,
        attr->u8_det_chg_region
    );

    if (ret_ptr)
        return 0;
    return -1;
}

static int run_ive_matchbgmodel_case(const ive_matchbgmodel_thread_arg_t *cfg,
                                     int width,
                                     int height,
                                     unsigned int *seed)
{
    int ret = 0;
    int bg_row_bytes = width * (int)sizeof(bmcv_ive_bg_model_pix);
    int bg_stride_cpu = align_up(bg_row_bytes, 16);
    int src_stride = 0;
    int fg_stride = 0;
    int diff_stride = 0;
    int diff_stride_cpu = 0;
    int bg_stride_hw = 0;
    int stride_tmp[4] = { 0 };
    FILE *src_fp = NULL;

    if (g_bm_handle == NULL) {
        printf("BM handle is not initialized.\n");
        return -1;
    }

    if (bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, stride_tmp) != BM_SUCCESS) {
        printf("bm_ive_image_calc_stride failed for src\n");
        return -1;
    }
    src_stride = stride_tmp[0];
    fg_stride = stride_tmp[0];

    if (bm_ive_image_calc_stride(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE_SIGNED, stride_tmp) != BM_SUCCESS) {
        printf("bm_ive_image_calc_stride failed for diff\n");
        return -1;
    }
    diff_stride = stride_tmp[0];
    diff_stride_cpu = align_up(width * (int)sizeof(int16_t), 16);

    bg_stride_hw = bg_stride_cpu;

    size_t src_size = (size_t)src_stride * height;
    size_t fg_size = (size_t)fg_stride * height;
    size_t diff_size = (size_t)diff_stride * height;
    size_t diff_cpu_size = (size_t)diff_stride_cpu * height;
    size_t bg_size = (size_t)bg_stride_hw * height;
    size_t bg_cpu_size = (size_t)bg_stride_cpu * height;

    uint8_t *src = (uint8_t *)malloc(src_size);
    uint8_t *prev_src = (uint8_t *)malloc(src_size);
    uint8_t *bg_hw = (uint8_t *)malloc(bg_size);
    uint8_t *fg_hw = (uint8_t *)malloc(fg_size);
    int8_t *diff_hw = (int8_t *)malloc(diff_size);
    bmcv_ive_bg_stat_data stat_hw;

    uint8_t *bg_cpu = (uint8_t *)malloc(bg_cpu_size);
    uint8_t *fg_cpu = (uint8_t *)malloc(fg_size);
    int16_t *diff_cpu = (int16_t *)malloc(diff_cpu_size);
    int16_t *frm_diff_cpu = (int16_t *)malloc(diff_cpu_size);
    uint32_t stat_cpu[4] = { 0 };

    if (!src || !prev_src || !bg_hw || !fg_hw || !diff_hw || !bg_cpu || !fg_cpu || !diff_cpu || !frm_diff_cpu) {
        printf("malloc failed\n");
        ret = -1;
        goto case_cleanup;
    }

    memset(src, 0, src_size);
    memset(prev_src, 0, src_size);
    memset(bg_hw, 0, bg_size);
    memset(bg_cpu, 0, bg_cpu_size);
    memset(fg_hw, 0, fg_size);
    memset(fg_cpu, 0, fg_size);
    memset(diff_hw, 0, diff_size);
    memset(diff_cpu, 0, diff_cpu_size);
    memset(frm_diff_cpu, 0, diff_cpu_size);

    if (cfg->use_real_img) {
        src_fp = fopen(cfg->src_path, "rb");
        if (!src_fp) {
            printf("Unable to open input file %s\n", cfg->src_path);
            ret = -1;
            goto case_cleanup;
        }
    }

    bmcv_ive_match_bgmodel_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.u16_time_thr = 20;
    attr.u8_diff_thr_crl_coef = 0;
    attr.u8_diff_max_thr = 10;
    attr.u8_diff_min_thr = 10;
    attr.u8_diff_thr_inc = 0;
    attr.u8_fast_learn_rate = 4;
    attr.u8_det_chg_region = 1;
    attr.u32_cur_frm_num = 0;
    attr.u32_pre_frm_num = 0;

    int frame_width = width;
    int frame_height = height;
    int frame_stride = src_stride;
    int frame_num = cfg->frame_num;
    int meaningful_frame_diff_seen = 0;
    int nonzero_result_seen = 0;

    for (int frame_idx = 0; frame_idx < frame_num; ++frame_idx) {
        if (cfg->use_real_img) {
            if (read_file(src_fp, cfg->src_path, src, frame_width, frame_height, frame_stride, 1) != 0) {
                printf("failed to read frame %d from file\n", frame_idx);
                ret = -1;
                goto case_cleanup;
            }
            clear_padding_u8(src, frame_width, frame_height, frame_stride);
        } else {
            fill_random(src, frame_width, frame_height, frame_stride, 1, seed);
            clear_padding_u8(src, frame_width, frame_height, frame_stride);
        }

        int input_diff_cnt = 0;
        int meaningful_input_diff_cnt = 0;
        if (frame_idx > 0) {
            input_diff_cnt = count_frame_diff(src, prev_src, frame_width, frame_height, frame_stride);
            meaningful_input_diff_cnt = count_frame_absdiff_ge(src, prev_src, frame_width, frame_height, frame_stride, attr.u8_diff_min_thr);
            if (meaningful_input_diff_cnt > 0)
                meaningful_frame_diff_seen = 1;
            if (!g_quiet) {
                printf("Frame %d: input differs from previous frame at %d pixels, absdiff >= %u at %d pixels\n",
                       frame_idx, input_diff_cnt, attr.u8_diff_min_thr, meaningful_input_diff_cnt);
            }
        }

        if (frame_idx == 0) {
            init_bgmodel_hw_from_frame((bmcv_ive_bg_model_pix *)bg_hw, frame_width, frame_height,
                                       bg_stride_hw, src, frame_stride, attr.u8_diff_min_thr);
            init_bgmodel_cpu_from_frame((IVE_BG_MODEL_PIX_S *)bg_cpu, frame_width, frame_height,
                                        bg_stride_cpu, src, frame_stride, attr.u8_diff_min_thr);
            memcpy(prev_src, src, src_size);
            if (!g_quiet) {
                printf("[Init] bg_stride_hw=%d, bg_stride_cpu=%d\n", bg_stride_hw, bg_stride_cpu);
                printf("[Init] sizeof(bmcv_ive_bg_model_pix)=%zu, sizeof(IVE_BG_MODEL_PIX_S)=%zu\n",
                       sizeof(bmcv_ive_bg_model_pix), sizeof(IVE_BG_MODEL_PIX_S));
                printf("[Init] bg_hw[0] mean=%u, acc_time=%u, pre_gray=%u, diff_thr=%u\n",
                       ((bmcv_ive_bg_model_pix *)bg_hw)[0].st_work_bg_pixel.u8q4f4_mean,
                       ((bmcv_ive_bg_model_pix *)bg_hw)[0].st_work_bg_pixel.u16_acc_time,
                       ((bmcv_ive_bg_model_pix *)bg_hw)[0].st_work_bg_pixel.u8_pre_gray,
                       ((bmcv_ive_bg_model_pix *)bg_hw)[0].st_work_bg_pixel.u5q3_diff_thr);
                printf("[Init] bg_cpu[0] mean=%u, acc_time=%u, pre_gray=%u, diff_thr=%u\n",
                       ((IVE_BG_MODEL_PIX_S *)bg_cpu)[0].stWorkBgPixel.u8q4f4Mean,
                       ((IVE_BG_MODEL_PIX_S *)bg_cpu)[0].stWorkBgPixel.u16AccTime,
                       ((IVE_BG_MODEL_PIX_S *)bg_cpu)[0].stWorkBgPixel.u8PreGray,
                       ((IVE_BG_MODEL_PIX_S *)bg_cpu)[0].stWorkBgPixel.u5q3DiffThr);
                dump_bytes("[Init] bg_hw", bg_hw, 32);
                dump_bytes("[Init] bg_cpu", bg_cpu, 32);
                printf("Frame 0 initializes bgmodel and is not compared.\n");
            }
            attr.u32_cur_frm_num = 1;
            continue;
        }

        memset(fg_hw, 0, fg_size);
        memset(fg_cpu, 0, fg_size);
        memset(diff_hw, 0, diff_size);
        memset(diff_cpu, 0, diff_cpu_size);
        memset(frm_diff_cpu, 0, diff_cpu_size);

        attr.u32_pre_frm_num = attr.u32_cur_frm_num;
        attr.u32_cur_frm_num = (unsigned int)(frame_idx + 1);

        if (!g_quiet) {
            printf("Frame %d: u32CurFrmNum=%u, u32PreFrmNum=%u\n",
                   frame_idx, attr.u32_cur_frm_num, attr.u32_pre_frm_num);
        }

        struct timeval t1, t2;

        gettimeofday(&t1, NULL);
        ret = ive_matchbgmodel_hw(g_bm_handle, src, bg_hw, fg_hw, diff_hw, &stat_hw,
                                  frame_width, frame_height, frame_stride, frame_stride,
                                  diff_stride, bg_stride_hw, &attr);
        gettimeofday(&t2, NULL);
        if (!g_quiet) {
            printf("Frame %d: HW cost %ld us, stat_pix_num=%u, stat_sum_lum=%u\n",
                   frame_idx, TIME_COST_US(t1, t2), stat_hw.u32_pix_num, stat_hw.u32_sum_lum);
            printf("Frame %d: HW output active_fg=%d, nonzero_diff=%d\n", frame_idx,
                   count_active_fg_flag(fg_hw, frame_width, frame_height, frame_stride),
                   count_nonzero_s8(diff_hw, frame_width, frame_height, diff_stride));
        }
        if (ret != 0) {
            printf("ive_matchbgmodel_hw failed at frame %d\n", frame_idx);
            goto case_cleanup;
        }
        if (cfg->use_real_img) {
            write_file_with_suffix(cfg->fg_path, "_hw", fg_hw, frame_width, frame_height, frame_stride, sizeof(uint8_t));
            write_file_with_suffix(cfg->diff_path, "_hw", diff_hw, frame_width, frame_height, diff_stride, sizeof(int8_t));
            if (cfg->bgmodel_path) {
                char bg_path_hw[512];
                snprintf(bg_path_hw, sizeof(bg_path_hw), "%s_hw", cfg->bgmodel_path);
                write_bgmodel(bg_path_hw, bg_hw, bg_row_bytes, frame_height, bg_stride_hw);
            }
        }

        gettimeofday(&t1, NULL);
        ret = ive_matchbgmodel_cpu(src, bg_cpu, fg_cpu, diff_cpu, frm_diff_cpu, stat_cpu,
                                    frame_width, frame_height, frame_stride, frame_stride,
                                    diff_stride_cpu, bg_stride_cpu, &attr);
        gettimeofday(&t2, NULL);
        if (!g_quiet) {
            printf("Frame %d: CPU cost %ld us, stat_pix_num=%u, stat_sum_lum=%u\n",
                   frame_idx, TIME_COST_US(t1, t2), stat_cpu[0], stat_cpu[1]);
            printf("Frame %d: CPU output active_fg=%d, bg_nonzero_diff=%d, frm_nonzero_diff=%d\n", frame_idx,
                   count_active_fg_flag(fg_cpu, frame_width, frame_height, frame_stride),
                   count_nonzero_s16(diff_cpu, frame_width, frame_height, diff_stride_cpu),
                   count_nonzero_s16(frm_diff_cpu, frame_width, frame_height, diff_stride_cpu));
        }
        if (ret != 0) {
            printf("ive_matchbgmodel_cpu failed at frame %d\n", frame_idx);
            goto case_cleanup;
        }
        if (cfg->use_real_img) {
            write_file_with_suffix(cfg->fg_path, "_cpu", fg_cpu, frame_width, frame_height, frame_stride, sizeof(uint8_t));
            write_file_with_suffix(cfg->diff_path, "_cpu", diff_cpu, frame_width, frame_height, diff_stride_cpu, sizeof(int16_t));
            if (cfg->bgmodel_path) {
                char bg_path_cpu[512];
                snprintf(bg_path_cpu, sizeof(bg_path_cpu), "%s_cpu", cfg->bgmodel_path);
                write_bgmodel(bg_path_cpu, bg_cpu, bg_row_bytes, frame_height, bg_stride_cpu);
            }
        }

        if ((uint32_t)stat_hw.u32_sum_lum != stat_cpu[1]) {
            printf("stat sum_lum mismatch at frame %d\n", frame_idx);
            ret = -1;
            goto case_cleanup;
        }
        if (count_active_fg_flag(fg_hw, frame_width, frame_height, frame_stride) > 0 ||
            count_nonzero_s8(diff_hw, frame_width, frame_height, diff_stride) > 0) {
            nonzero_result_seen = 1;
        }
        if (meaningful_input_diff_cnt > 0 &&
            count_active_fg_flag(fg_hw, frame_width, frame_height, frame_stride) == 0 &&
            count_nonzero_s8(diff_hw, frame_width, frame_height, diff_stride) == 0) {
            printf("pseudo-compare guard failed at frame %d: input changed but HW frm diff is all zero\n", frame_idx);
            ret = -1;
            goto case_cleanup;
        }

        if (!g_quiet) {
            printf("Frame %d: Compare successfully!\n", frame_idx);
        }
        memcpy(prev_src, src, src_size);
    }

    if (ret == 0 && frame_num > 1 && meaningful_frame_diff_seen && !nonzero_result_seen) {
        printf("pseudo-compare guard failed: changed input frames produced only zero frm diff\n");
        ret = -1;
    }

    if (ret == 0) {
        if (!g_quiet) {
            printf("Compare hardware result with IVE cmodel successfully!\n");
        }
        if (cfg->use_real_img && cfg->fg_path) {
            write_file(cfg->fg_path, fg_hw, frame_width, frame_height, frame_stride, sizeof(uint8_t));
        }
        if (cfg->use_real_img && cfg->diff_path) {
            write_file(cfg->diff_path, diff_hw, frame_width, frame_height, diff_stride, sizeof(int8_t));
        }
        if (cfg->use_real_img && cfg->bgmodel_path) {
            write_bgmodel(cfg->bgmodel_path, bg_hw, bg_row_bytes, frame_height, bg_stride_hw);
        }
    } else {
        if (!g_quiet) {
            printf("Hardware and IVE results mismatch\n");
        }
    }

case_cleanup:
    free(src);
    free(prev_src);
    free(bg_hw);
    free(fg_hw);
    free(diff_hw);
    free(bg_cpu);
    free(fg_cpu);
    free(diff_cpu);
    free(frm_diff_cpu);
    if (src_fp) {
        fclose(src_fp);
    }
    return ret;
}

static void *ive_matchbgmodel_thread(void *args)
{
    ive_matchbgmodel_thread_arg_t *cfg = (ive_matchbgmodel_thread_arg_t *)args;
    ive_matchbgmodel_thread_arg_t local_cfg = *cfg;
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
                if (run_ive_matchbgmodel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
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
        printf("format = U8C1, width: %d, height: %d, frames: %d\n", cur_width, cur_height, local_cfg.frame_num);
        if (run_ive_matchbgmodel_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
            printf("------TEST IVE_matchbgmodel FAILED------\n");
            return (void *)(intptr_t)(-1);
        }
        printf("------TEST IVE_matchbgmodel PASSED!------\n");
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
    int frame_num = 2;
    const char *src_path = NULL;
    const char *fg_path = NULL;
    const char *diff_path = NULL;
    const char *bgmodel_path = NULL;
    int quiet = 0;
    int dev_id = 0;
    int width_given = 0;
    int height_given = 0;
    int ret = 0;
    pthread_t *threads = NULL;
    ive_matchbgmodel_thread_arg_t *thread_args = NULL;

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
    if (argc > 7 && !is_null_arg(argv[7])) fg_path = argv[7];
    if (argc > 8 && !is_null_arg(argv[8])) diff_path = argv[8];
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
    thread_args = (ive_matchbgmodel_thread_arg_t *)calloc(thread_num, sizeof(ive_matchbgmodel_thread_arg_t));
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
        thread_args[i].fg_path = fg_path;
        thread_args[i].diff_path = diff_path;
        thread_args[i].bgmodel_path = bgmodel_path;

        if (pthread_create(&threads[i], NULL, ive_matchbgmodel_thread, &thread_args[i]) != 0) {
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