#include <memory.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include "bmcv_a2_vpss_internal.h"
#ifdef __linux__
#include <sys/ioctl.h>
#endif

#define VPSS_TIMEOUT_MS 1000
#define BM_VPSS_EXTERNAL_TILE_SCENE 0xA5
/* vpss_thread() only calls bm_send_image_frame() and ioctl(), the platform
 * minimum (PTHREAD_STACK_MIN) is enough, 256K keeps a safe margin. Grow it if
 * anything heavier is ever added to that thread. */
#define VPSS_THREAD_STACK_SIZE (256 * 1024)

#define bm_min(x, y) (((x)) < ((y)) ? (x) : (y))
#define bm_max(x, y) (((x)) > ((y)) ? (x) : (y))

#define DEFINE_CSC_COEF0(a, b, c) \
		.coef[0][0] = a, .coef[0][1] = b, .coef[0][2] = c,
#define DEFINE_CSC_COEF1(a, b, c) \
		.coef[1][0] = a, .coef[1][1] = b, .coef[1][2] = c,
#define DEFINE_CSC_COEF2(a, b, c) \
		.coef[2][0] = a, .coef[2][1] = b, .coef[2][2] = c,
#define BIT(nr) (1U << (nr))

/* a csc coefficient is 13 bits of magnitude, BIT(13) carries the sign flag */
#define CSC_COEF_MAX 8191

static pthread_once_t bmcv_tile_cfg_once = PTHREAD_ONCE_INIT;
static int bmcv_tile_cfg_cols = 0;
static int bmcv_tile_cfg_rows = 0;
static bmcv_tile_mode_e bmcv_tile_mode = BM_TILE_UNSET;

static bmcv_vpss_csc_matrix csc_default_matrix[9] = {
	/*YUV2RGB 601 NOT FULL RANGE YCbCr2RGB_BT601*/
	// {1.1643835616438400, 0.0000000000000000, 1.5958974359999800, 0.0,
	//  1.1643835616438400,-0.3936638456015240,-0.8138402992560010, 0.0,
	//  1.1643835616438400, 2.0160738896544600, 0.0000000000000000, 0.0,
	//  16.0, 128.0, 128.0},
	{
		DEFINE_CSC_COEF0(1192,	0,		1634)
		DEFINE_CSC_COEF1(1192,	BIT(13) | 403,	BIT(13) | 833)
		DEFINE_CSC_COEF2(1192,	2064,		0)
		.sub[0] = 16,  .sub[1] = 128, .sub[2] = 128,
		.add[0] = 0,   .add[1] = 0,   .add[2] = 0
	},
	/*YUV2RGB 601 FULL RANGE YPbPr2RGB_BT601*/
	// {1.0000000000000000, 0.0000000000000000, 1.4018863751529200, 0.0,
	//  1.0000000000000000,-0.3458066722146720,-0.7149028511111540, 0.0,
	//  1.0000000000000000, 1.7709825540494100, 0.0000000000000000, 0.0,
	//  0.0, 128.0, 128.0},
	{
		DEFINE_CSC_COEF0(BIT(10),	0,		1436)
		DEFINE_CSC_COEF1(BIT(10),	BIT(13) | 354,	BIT(13) | 732)
		DEFINE_CSC_COEF2(BIT(10),	1813,		0)
		.sub[0] = 0,   .sub[1] = 128, .sub[2] = 128,
		.add[0] = 0,   .add[1] = 0,   .add[2] = 0
	},
	/*RGB2YUV 601 NOT FULL RANGE RGB2YCbCr_BT601*/
	// {0.2568370271402130, 0.5036437166574750, 0.0983427856140760, 16.0,
	// -0.1483362360666210,-0.2908794502078890, 0.4392156862745100, 128.0,
	//  0.4392156862745100,-0.3674637551088690,-0.0717519311656413, 128.0,
	//  0.0, 0.0, 0.0},
	{
		DEFINE_CSC_COEF0(263,		516,		101)
		DEFINE_CSC_COEF1(BIT(13)|152,	BIT(13)|298,	450)
		DEFINE_CSC_COEF2(450,		BIT(13)|376,	BIT(13)|73)
		.sub[0] = 0,   .sub[1] = 0,   .sub[2] = 0,
		.add[0] = 16,  .add[1] = 128, .add[2] = 128
	},
	/*YUV2RGB 709 NOT FULL RANGE YCbCr2RGB_BT709*/
	// {1.1643835616438400, 0.0000000000000000, 1.7926522634175300, 0.0,
	//  1.1643835616438400,-0.2132370215686210,-0.5330040401422640, 0.0,
	//  1.1643835616438400, 2.1124192819911800, 0.0000000000000000, 0.0,
	//  16.0, 128.0, 128.0},
	{
		DEFINE_CSC_COEF0(1192,	0,		1836)
		DEFINE_CSC_COEF1(1192,	BIT(13) | 218,	BIT(13) | 546)
		DEFINE_CSC_COEF2(1192,	2163,		0)
		.sub[0] = 16,  .sub[1] = 128, .sub[2] = 128,
		.add[0] = 0,   .add[1] = 0,   .add[2] = 0
	},
	/*RGB2YUV 709 NOT FULL RANGE RGB2YCbCr_BT709*/
	// {0.1826193815131790, 0.6142036888240730, 0.0620004590745127, 16.0,
	// -0.1006613638136630,-0.3385543224608470, 0.4392156862745100, 128.0,
	//  0.4392156862745100,-0.3989444541822880,-0.0402712320922214, 128.0,
	//  0.0, 0.0, 0.0},
	{
		DEFINE_CSC_COEF0(187,		629,		63)
		DEFINE_CSC_COEF1(BIT(13)|103,	BIT(13)|347,	450)
		DEFINE_CSC_COEF2(450,		BIT(13)|409,	BIT(13)|41)
		.sub[0] = 0,   .sub[1] = 0,   .sub[2] = 0,
		.add[0] = 16,  .add[1] = 128, .add[2] = 128
	},
	/*RGB2YUV 601 FULL RANGE RGB2YPbPr_BT601*/
	// {0.2990568124235360, 0.5864344646011700, 0.1145087229752940, 0.0,
	// -0.1688649115936980,-0.3311350884063020, 0.5000000000000000, 128.0,
	//  0.5000000000000000,-0.4183181140748280,-0.0816818859251720, 128.0,
	//  0.0, 0.0, 0.0},
	{
		DEFINE_CSC_COEF0(306,		601,		117)
		DEFINE_CSC_COEF1(BIT(13)|173,	BIT(13)|339,	512)
		DEFINE_CSC_COEF2(512,		BIT(13)|428,	BIT(13)|83)
		.sub[0] = 0,   .sub[1] = 0,   .sub[2] = 0,
		.add[0] = 0,   .add[1] = 128, .add[2] = 128
	},
	/*YUV2RGB 709 FULL RANGE YPbPr2RGB_BT709*/
	// {1.0000000000000000, 0.0000000000000000, 1.5747219882569700, 0,
	//  1.0000000000000000,-0.1873140895347890,-0.4682074705563420, 0,
	//  1.0000000000000000, 1.8556153692785300, 0.0000000000000000, 0,
	//  0.0, 128.0, 128.0},
	{
		DEFINE_CSC_COEF0(BIT(10),	0,		1613)
		DEFINE_CSC_COEF1(BIT(10),	BIT(13) | 192,	BIT(13) | 479)
		DEFINE_CSC_COEF2(BIT(10),	1900,		0)
		.sub[0] = 0,   .sub[1] = 128, .sub[2] = 128,
		.add[0] = 0,   .add[1] = 0,   .add[2] = 0
	},
	/*RGB2YUV 709 FULL RANGE RGB2YPbPr_BT709*/
	// {0.2126390058715100, 0.7151686787677560, 0.0721923153607340, 0.0,
	// -0.1145921775557320,-0.3854078224442680, 0.5000000000000000, 128.0,
	//  0.5000000000000000,-0.4541555170378730,-0.0458444829621270, 128.0,
	//  0.0, 0.0, 0.0},
	{
		DEFINE_CSC_COEF0(218,		732,		74)
		DEFINE_CSC_COEF1(BIT(13)|117,	BIT(13)|395,	512)
		DEFINE_CSC_COEF2(512,		BIT(13)|465,	BIT(13)|47)
		.sub[0] = 0,   .sub[1] = 0,   .sub[2] = 0,
		.add[0] = 0,   .add[1] = 128, .add[2] = 128
	},
	// none
	{
		DEFINE_CSC_COEF0(BIT(10),	0,		0)
		DEFINE_CSC_COEF1(0,		BIT(10),	0)
		DEFINE_CSC_COEF2(0,		0,		BIT(10))
		.sub[0] = 0,   .sub[1] = 0,   .sub[2] = 0,
		.add[0] = 0,   .add[1] = 0,   .add[2] = 0
	},
#if 0
		1                                1.140014648       -145.921874944
		1            -0.395019531       -0.580993652       124.929687424
		1             2.031982422                          -260.093750016

	/*YUV2RGB 601 opencv: YUV2RGB  maosi simulation   8*/
	{0x3F800000, 0x00000000, 0x3F91EBFF, 0xC311EBFF,
	0x3F800000, 0xBECA3FFF, 0xBF14BBFF, 0x42F9DBFF,
	0x3F800000, 0x40020C00, 0x00000000, 0xC3820C00},

		// Coefficients for RGB to YUV420p conversion
		const int ITUR_BT_601_CRY =  269484;
		const int ITUR_BT_601_CGY =  528482;
		const int ITUR_BT_601_CBY =  102760;
		const int ITUR_BT_601_CRU = -155188;
		const int ITUR_BT_601_CGU = -305135;
		const int ITUR_BT_601_CBU =  460324;
		const int ITUR_BT_601_CGV = -385875;
		const int ITUR_BT_601_CBV = -74448;
		 269484    528482   102760    16.5
		-155188   -305135   460324    128.5
		 460324   -385875   -74448    128.5

		shift=1024*1024

	/*RGB2YUV420P, opencv:RGB2YUVi420 601 NOT FULL RANGE  9*/
	{0x3E83957F, 0x3F01061F, 0x3DC8B400, 0x41840000,
	0xBE178D00, 0xBE94FDE0, 0x3EE0C47F, 0x43008000,
	0x3EE0C47F, 0xBEBC6A60, 0xBD916800, 0x43008000},

	 8414, 16519, 3208,     16
	 -4865, -9528, 14392,   128
	 14392, -12061, -2332,  128

	 0.256774902     0.504119873       0.097900391          16
	 -0.148468018    -0.290771484       0.439208984          128
	 0.439208984    -0.36807251       -0.071166992          128

	/*RGB2YUV420P,  FFMPEG : BGR2i420  601 NOT FULL RANGE    10*/
	{0x3E8377FF, 0x3F010DFF, 0x3DC88000, 0x41800000,
	0xBE180800, 0xBE94DFFF, 0x3EE0DFFF, 0x43000000,
	0x3EE0DFFF, 0xBEBC7400, 0xBD91BFFF, 0x43000000},

	1.163999557               1.595999718   -204.787963904
	1.163999557 -0.390999794 -0.812999725    154.611938432
	1.163999557  2.017999649                -258.803955072

	/*YUV420P2bgr  OPENCV : i4202BGR  601   11*/
	{0x3F94FDEF, 0x0,        0x3FCC49B8, 0xC34CC9B8,
	0x3F94FDEF, 0xBEC8311F, 0xBF5020BF, 0x431A9CA7,
	0x3F94FDEF, 0x400126E7, 0x0,        0xC38166E7},
#endif
};

bm_status_t simple_check_bm_vpss_input_param(
	bm_handle_t             handle,
	bm_image*               input_or_output,
	int                     frame_number
)
{
	if (handle == NULL) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "handle is nullptr");
		return BM_ERR_DEVNOTREADY;
	}
	if (input_or_output == NULL) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "input or output is nullptr");
		return BM_ERR_DATA;
	}
	if ((frame_number > VPSS_MAX_NUM) || (frame_number <= 0)) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "input num should less than %d", VPSS_MAX_NUM);
		return BM_ERR_PARAM;
	}

	return BM_SUCCESS;
}

bm_status_t check_bm_vpss_bm_image_param(
	int                     frame_number,
	bm_image*               input,
	bm_image*               output)
{
	int stride[4];
	int frame_idx = 0;
	int plane_num = 0;
	bm_device_mem_t device_mem[4];

	for (frame_idx = 0; frame_idx < frame_number; frame_idx++) {

		if (!input[frame_idx].image_private->attached ||
			 !output[frame_idx].image_private->attached) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"not correctly create bm_image ,frame [%d] input or output not attache mem %s: %s: %d\n",
				frame_idx,filename(__FILE__), __func__, __LINE__);
			return BM_ERR_PARAM;
		}
		if (input[frame_idx].data_type != DATA_TYPE_EXT_1N_BYTE) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"input only support DATA_TYPE_EXT_1N_BYTE,frame [%d], %s: %s: %d\n",
				frame_idx, filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}

		if ((output[frame_idx].data_type != DATA_TYPE_EXT_FLOAT32) &&
			(output[frame_idx].data_type != DATA_TYPE_EXT_1N_BYTE) &&
			(output[frame_idx].data_type != DATA_TYPE_EXT_1N_BYTE_SIGNED) &&
			(output[frame_idx].data_type != DATA_TYPE_EXT_FP16) &&
			(output[frame_idx].data_type != DATA_TYPE_EXT_BF16)) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"bm_vpss [%d] output data type %d not support %s: %s: %d\n",
				frame_idx ,output[frame_idx].data_type, filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}

		if ((bm_image_get_stride(input[frame_idx], stride) != BM_SUCCESS) ||
			 (bm_image_get_stride(output[frame_idx], stride) != BM_SUCCESS)) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"not correctly create input bm_image , frame [%d],input or output get stride err %s: %s: %d\n",
				frame_idx,filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}

		plane_num = bm_image_get_plane_num(input[frame_idx]);
		if (plane_num == 0 || bm_image_get_device_mem(input[frame_idx], device_mem) != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"not correctly create input[%d] bm_image, get plane num or device mem err %s: %s: %d\n",
				frame_idx, filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}
#ifndef USING_CMODEL
		u64 device_addr = 0;
		int i = 0;

		for (i = 0; i < plane_num; i++) {
			device_addr = device_mem[i].u.device.device_addr;
			if ((device_addr > MAX_ADDR) || (device_addr < MIN_ADDR)) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				  "input[%d] device memory[0x%lx] should between 0x%lx and 0x%lx, %s: %s: %d\n",
				  frame_idx, device_addr, MIN_ADDR, MAX_ADDR, filename(__FILE__), __func__, __LINE__);
				return BM_ERR_DATA;
			}
		}
#endif
		plane_num = bm_image_get_plane_num(output[frame_idx]);
		if (plane_num == 0 || bm_image_get_device_mem(output[frame_idx], device_mem) != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"not correctly create output[%d] bm_image, get plane num or device mem err %s: %s: %d\n",
				frame_idx, filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}
#ifndef USING_CMODEL
		for (i = 0; i < plane_num; i++) {
			device_addr = device_mem[i].u.device.device_addr;
			if ((device_addr > MAX_ADDR) || ((device_addr < MIN_ADDR) &&
				(device_addr > 0x10000)) || (device_addr <= 0)) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				  "output[%d] device memory[0x%lx] should between 0x%lx and 0x%lx, %s: %s: %d\n",
				  frame_idx, device_addr, MIN_ADDR, MAX_ADDR, filename(__FILE__), __func__, __LINE__);
				return BM_ERR_DATA;
			}
		}
#endif
	}

	return BM_SUCCESS;
}
bm_status_t check_bm_vpss_csctype(
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	csc_type_t*             csc_type,
	csc_matrix_t*           matrix,
	bmcv_csc_cfg*           csc_cfg)
{
	bm_status_t ret = BM_SUCCESS;
	int input_color_space = COLOR_SPACE_YUV, output_color_space = COLOR_SPACE_YUV;
	int idx = 0;

	for (idx = 0; idx < frame_number; idx++) {
		input_color_space = is_csc_yuv_or_rgb(input[idx].image_format);
		output_color_space = is_csc_yuv_or_rgb(output[idx].image_format);

		if ((is_csc_yuv_or_rgb(input[0].image_format) != is_csc_yuv_or_rgb(input[idx].image_format)) ||
			(is_csc_yuv_or_rgb(output[0].image_format) != is_csc_yuv_or_rgb(output[idx].image_format))) {
			ret = BM_ERR_PARAM;
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"bm_vpss Input and output color space changes will cause hardware hang,"
				" %s: %s: %d\n",
				filename(__FILE__), __func__, __LINE__);
			return ret;
		}
	}

	csc_cfg->is_fancy = false;
	csc_cfg->is_user_defined_matrix = false;

	if (*csc_type <= CSC_RGB2YPbPr_BT709)
		csc_cfg->csc_type = *csc_type;

	switch(*csc_type) {
		case CSC_YCbCr2RGB_BT601:
		case CSC_YPbPr2RGB_BT601:
		case CSC_YPbPr2RGB_BT709:
		case CSC_YCbCr2RGB_BT709:
			if (COLOR_SPACE_YUV != input_color_space)
			{
				ret = BM_ERR_PARAM;
				break;
			}
			if ((COLOR_SPACE_RGB != output_color_space) &&
					(COLOR_SPACE_HSV != output_color_space) &&
					(COLOR_SPACE_RGBY != output_color_space))
			{
				ret = BM_ERR_PARAM;
				break;
			}
			break;
		case CSC_RGB2YCbCr_BT709:
		case CSC_RGB2YPbPr_BT601:
		case CSC_RGB2YCbCr_BT601:
		case CSC_RGB2YPbPr_BT709:
			if (COLOR_SPACE_RGB != input_color_space)
			{
				ret = BM_ERR_PARAM;
				break;
			}
			if ((COLOR_SPACE_YUV != output_color_space) &&
					(COLOR_SPACE_RGBY != output_color_space))
			{
				ret = BM_ERR_PARAM;
				break;
			}
			break;
		case CSC_USER_DEFINED_MATRIX:
			if (NULL == matrix)
			{
				ret = BM_ERR_PARAM;
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"bm_vpss csc_type param %d is CSC_USER_DEFINED_MATRIX ,"
					"matrix can not be null, %s: %s: %d\n",
					*csc_type, filename(__FILE__), __func__, __LINE__);
				return ret;
			} else {
				short csc_coe[9] = {
					matrix->csc_coe00, matrix->csc_coe01, matrix->csc_coe02,
					matrix->csc_coe10, matrix->csc_coe11, matrix->csc_coe12,
					matrix->csc_coe20, matrix->csc_coe21, matrix->csc_coe22
				};
				int k = 0;

				for (k = 0; k < 9; k++) {
					if ((csc_coe[k] > CSC_COEF_MAX) || (csc_coe[k] < -CSC_COEF_MAX)) {
						ret = BM_ERR_PARAM;
						bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
							"bm_vpss csc matrix coefficient %d out of range [-%d, %d],"
							" %s: %s: %d\n",
							csc_coe[k], CSC_COEF_MAX, CSC_COEF_MAX,
							filename(__FILE__), __func__, __LINE__);
						return ret;
					}
				}

				csc_cfg->is_user_defined_matrix = true;
				csc_cfg->csc_matrix.coef[0][0] = csc_coe[0] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[0]) : (unsigned short)csc_coe[0];
				csc_cfg->csc_matrix.coef[0][1] = csc_coe[1] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[1]) : (unsigned short)csc_coe[1];
				csc_cfg->csc_matrix.coef[0][2] = csc_coe[2] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[2]) : (unsigned short)csc_coe[2];
				csc_cfg->csc_matrix.coef[1][0] = csc_coe[3] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[3]) : (unsigned short)csc_coe[3];
				csc_cfg->csc_matrix.coef[1][1] = csc_coe[4] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[4]) : (unsigned short)csc_coe[4];
				csc_cfg->csc_matrix.coef[1][2] = csc_coe[5] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[5]) : (unsigned short)csc_coe[5];
				csc_cfg->csc_matrix.coef[2][0] = csc_coe[6] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[6]) : (unsigned short)csc_coe[6];
				csc_cfg->csc_matrix.coef[2][1] = csc_coe[7] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[7]) : (unsigned short)csc_coe[7];
				csc_cfg->csc_matrix.coef[2][2] = csc_coe[8] < 0 ?
					BIT(13)|(unsigned short)(-csc_coe[8]) : (unsigned short)csc_coe[8];
				csc_cfg->csc_matrix.add[0] = matrix->csc_add0;
				csc_cfg->csc_matrix.add[1] = matrix->csc_add1;
				csc_cfg->csc_matrix.add[2] = matrix->csc_add2;
				csc_cfg->csc_matrix.sub[0] = matrix->csc_sub0;
				csc_cfg->csc_matrix.sub[1] = matrix->csc_sub1;
				csc_cfg->csc_matrix.sub[2] = matrix->csc_sub2;
			}
		case CSC_MAX_ENUM:
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_YCbCr2RGB_BT601;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_RGB2YCbCr_BT601;
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_YCbCr2YCbCr_BT601;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_RGB2RGB;
			break;
		case CSC_YUV2YUV:
			if ((input_color_space != COLOR_SPACE_YUV) ||
			    (output_color_space != COLOR_SPACE_YUV)) {
				ret = BM_ERR_PARAM;
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"CSC_YUV2YUV needs YUV input and YUV output, %s: %s: %d\n",
					filename(__FILE__), __func__, __LINE__);
				break;
			}
			csc_cfg->csc_type = VPSS_CSC_YUV2YUV;
			break;
		case CSC_FANCY_PbPr_BT601:
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_YPbPr2RGB_BT601;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_RGB2YPbPr_BT601;
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_YPbPr2YPbPr_BT601;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_RGB2RGB;
			csc_cfg->is_fancy = true;
			break;
		case CSC_FANCY_PbPr_BT709:
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_YPbPr2RGB_BT709;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_RGB2YPbPr_BT709;
			if ((input_color_space == COLOR_SPACE_YUV) && (output_color_space == COLOR_SPACE_YUV))
				csc_cfg->csc_type = VPSS_CSC_YPbPr2YPbPr_BT709;
			if ((input_color_space == COLOR_SPACE_RGB) && (output_color_space == COLOR_SPACE_RGB))
				csc_cfg->csc_type = VPSS_CSC_RGB2RGB;
			csc_cfg->is_fancy = true;
			break;
		default:
			ret = BM_ERR_PARAM;
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"bm_vpss csc_type param %d not support,%s: %s: %d\n",
				*csc_type, filename(__FILE__), __func__, __LINE__);
			return ret;
	}

	if (csc_cfg->is_user_defined_matrix && (csc_cfg->csc_type == VPSS_CSC_RGB2RGB)) {
		ret = BM_ERR_PARAM;
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"CSC_USER_DEFINED_MATRIX with RGB->RGB input/output is not supported,"
			" the matrix would be ignored, %s: %s: %d\n",
			filename(__FILE__), __func__, __LINE__);
		return ret;
	}

	return ret;
}

bm_status_t check_bm_vpss_image_param(
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_border*            border_param)
{
	bm_status_t ret = BM_SUCCESS;
	int frame_idx = 0;
	bmcv_rect_t  src_crop_rect, dst_crop_rect;


	if ((frame_number > VPSS_MAX_NUM) || (frame_number <= 0)) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			" input num should less than %d  %s: %s: %d\n",
			VPSS_MAX_NUM, filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}
	for (frame_idx = 0; frame_idx < frame_number; frame_idx++) {
		if (NULL == input_crop_rect) {
			src_crop_rect.start_x = 0;
			src_crop_rect.start_y = 0;
			src_crop_rect.crop_w  = input[frame_idx].width;
			src_crop_rect.crop_h  = input[frame_idx].height;
		} else
			src_crop_rect = input_crop_rect[frame_idx];

		if (NULL == padding_attr) {
			dst_crop_rect.start_x = 0;
			dst_crop_rect.start_y = 0;
			dst_crop_rect.crop_w  = output[frame_idx].width;
			dst_crop_rect.crop_h  = output[frame_idx].height;
		} else {
			if ((padding_attr[frame_idx].if_memset != 0) && (padding_attr[frame_idx].if_memset != 1)) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"frame [%d], padding_attr if_memset(%d) wrong  %s: %s: %d\n",
					frame_idx, padding_attr[frame_idx].if_memset, filename(__FILE__), __func__, __LINE__);
				return BM_ERR_PARAM;
			} else {
				dst_crop_rect.start_x = padding_attr[frame_idx].dst_crop_stx;
				dst_crop_rect.start_y = padding_attr[frame_idx].dst_crop_sty;
				dst_crop_rect.crop_w  = padding_attr[frame_idx].dst_crop_w;
				dst_crop_rect.crop_h  = padding_attr[frame_idx].dst_crop_h;
			}
		}

		if ((input[frame_idx].width  > VPSS_MAX_W) ||
			 (input[frame_idx].height > VPSS_MAX_H) ||
			 (input[frame_idx].height < VPSS_MIN_H) ||
			 (input[frame_idx].width  < VPSS_MIN_W) ||
			 (src_crop_rect.crop_w > VPSS_MAX_W) ||
			 (src_crop_rect.crop_h > VPSS_MAX_H) ||
			 (src_crop_rect.crop_w < VPSS_MIN_CROP_SIZE) ||
			 (src_crop_rect.crop_h < VPSS_MIN_CROP_SIZE) ||
			 (output[frame_idx].width  > VPSS_MAX_W) ||
			 (output[frame_idx].height > VPSS_MAX_H) ||
			 (output[frame_idx].width  < VPSS_MIN_W) ||
			 (output[frame_idx].height < VPSS_MIN_H) ||
			 (dst_crop_rect.crop_w > VPSS_MAX_W) ||
			 (dst_crop_rect.crop_h > VPSS_MAX_H) ||
			 (dst_crop_rect.crop_w < VPSS_MIN_CROP_SIZE) ||
			 (dst_crop_rect.crop_h < VPSS_MIN_CROP_SIZE)) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,\
				"bm_vpss frame_idx %d, width or height abnormal,"
				"input(%d %d),"
				"src_crop_rect.w(%d),h(%d),"
				"output(%d %d),"
				"dst_crop_rect.w(%d),h(%d),"
				"%s: %s: %d\n",\
				frame_idx,input[frame_idx].width,input[frame_idx].height,src_crop_rect.crop_w,
				src_crop_rect.crop_h, output[frame_idx].width, output[frame_idx].height,
				dst_crop_rect.crop_w,dst_crop_rect.crop_h,
				filename(__FILE__), __func__, __LINE__);
			return BM_ERR_PARAM;
		}
#if 0
		if (((!is_full_image(output[frame_idx].image_format)) && (output[frame_idx].width % 2 != 0)) ||
			(is_yuv420_image(output[frame_idx].image_format) && (output[frame_idx].height % 2 != 0))) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,\
				"bm_vpss frame_idx(%d), width or height not be 2 align,"
				"output[frame_idx].width(%d),output[frame_idx].height(%d),"
				"output[frame_idx].image_format(%d),"
				"%s: %s: %d\n",\
				frame_idx,output[frame_idx].width,output[frame_idx].height,
				output[frame_idx].image_format,
				filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}
#endif
		if ((src_crop_rect.start_x > VPSS_MAX_W) ||
			 (src_crop_rect.start_y > VPSS_MAX_H) ||
			 (dst_crop_rect.start_x > VPSS_MAX_W) ||
			 (dst_crop_rect.start_y > VPSS_MAX_H) ||
			 (src_crop_rect.start_x + src_crop_rect.crop_w > input[frame_idx].width) ||
			 (src_crop_rect.start_y + src_crop_rect.crop_h > input[frame_idx].height) ||
			 (dst_crop_rect.start_x + dst_crop_rect.crop_w > output[frame_idx].width) ||
			 (dst_crop_rect.start_y + dst_crop_rect.crop_h > output[frame_idx].height)) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"frame [%d], input or output crop is out of range, "
				"src_crop_rect(%d %d %d %d), dst_crop_rect(%d %d %d %d), input(%d %d), output(%d %d), "
				"%s: %s: %d\n",
				frame_idx, src_crop_rect.start_x, src_crop_rect.start_y, src_crop_rect.crop_w, src_crop_rect.crop_h,
				dst_crop_rect.start_x, dst_crop_rect.start_y, dst_crop_rect.crop_w, dst_crop_rect.crop_h,
				input[frame_idx].width, input[frame_idx].height, output[frame_idx].width, output[frame_idx].height,
				filename(__FILE__), __func__, __LINE__);
			return BM_ERR_PARAM;
		}

		if (NULL != border_param) {
			for (int i = 0; i < border_param[frame_idx].border_num; i++) {
				if (border_param[frame_idx].border_cfg[i].rect_border_enable == 1) {
					if ((border_param[frame_idx].border_cfg[i].st_x > dst_crop_rect.crop_w) ||
						(border_param[frame_idx].border_cfg[i].st_y > dst_crop_rect.crop_h) ||
						(border_param[frame_idx].border_cfg[i].thickness > (border_param[frame_idx].border_cfg[i].width / 2)) ||
						(border_param[frame_idx].border_cfg[i].thickness > (border_param[frame_idx].border_cfg[i].height / 2)) ||
						(output[frame_idx].data_type != DATA_TYPE_EXT_1N_BYTE)) {
						bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
							"bm_vpss draw rectangle param wrong,"
							"frame(%d) idx(%d) rect(%d %d %d %d) thick(%d) out_frame(%d %d) wrong or "
							"data_type(%d) not supported, %s: %s: %d\n",
							frame_idx, i, border_param[frame_idx].border_cfg[i].st_x, border_param[frame_idx].border_cfg[i].st_y,
							border_param[frame_idx].border_cfg[i].width, border_param[frame_idx].border_cfg[i].height,
							border_param[frame_idx].border_cfg[i].thickness, dst_crop_rect.crop_w, dst_crop_rect.crop_h,
							output[frame_idx].data_type, filename(__FILE__), __func__, __LINE__);
						return BM_ERR_PARAM;
					}
				}
			}
		}
	}

	return ret;
}

bm_status_t check_bm_vpss_param(
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t*             csc_type,
	csc_matrix_t*           matrix,
	bmcv_border*            border_param,
	bmcv_csc_cfg*           csc_cfg)
{

	bm_status_t ret = BM_SUCCESS;

	if ((input == NULL) || (output == NULL)) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"input or output is nullptr , %s: %s: %d\n", filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}

	ret = check_bm_vpss_bm_image_param(frame_number, input, output);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_image_param(frame_number, input, output, input_crop_rect, padding_attr, border_param);
	if (ret != BM_SUCCESS)
		return ret;

	if ((algorithm != BMCV_INTER_NEAREST) &&
		(algorithm != BMCV_INTER_LINEAR) &&
		(algorithm != BMCV_INTER_BICUBIC) &&
		(algorithm != BMCV_INTER_AREA)) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bm_vpss not support algorithm %d,%s: %s: %d\n",
			algorithm, filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}

	ret = check_bm_vpss_csctype(frame_number, input,output, csc_type, matrix, csc_cfg);
	if (ret != BM_SUCCESS) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bm_vpss csctype %d, %s: %s: %d\n",
			*csc_type, filename(__FILE__), __func__, __LINE__);
		return ret;
	}

	return BM_SUCCESS;
}

bm_status_t check_bm_vpss_continuity(
	int                     frame_number,
	bm_image*               input_or_output)
{
	for (int i = 0; i < frame_number; i++) {
		if (input_or_output[i].image_private == NULL) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"bm_image image_private cannot be empty, %s: %s: %d\n",
				filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
		}
	}
	return BM_SUCCESS;
}

bm_status_t bm_image_format_to_cvi(bm_image_format_ext fmt, bm_image_data_format_ext datatype, pixel_format_e * cvi_fmt)
{
	if (datatype != DATA_TYPE_EXT_1N_BYTE) {
		switch(datatype) {
			case DATA_TYPE_EXT_1N_BYTE_SIGNED:
				*cvi_fmt = PIXEL_FORMAT_INT8_C3_PLANAR;
				break;
			case DATA_TYPE_EXT_FLOAT32:
				*cvi_fmt = PIXEL_FORMAT_FP32_C3_PLANAR;
				break;
			case DATA_TYPE_EXT_FP16:
				*cvi_fmt = PIXEL_FORMAT_FP16_C3_PLANAR;
				break;
			case DATA_TYPE_EXT_BF16:
				*cvi_fmt = PIXEL_FORMAT_BF16_C3_PLANAR;
				break;
			default:
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "datatype(%d) not supported, %s: %s: %d\n",
					datatype, filename(__FILE__), __func__, __LINE__);
				return BM_ERR_DATA;
		}
		return BM_SUCCESS;
	}
	switch(fmt) {
		case FORMAT_YUV420P:
		case FORMAT_COMPRESSED:
			*cvi_fmt = PIXEL_FORMAT_YUV_PLANAR_420;
			break;
		case FORMAT_YUV422P:
			*cvi_fmt = PIXEL_FORMAT_YUV_PLANAR_422;
			break;
		case FORMAT_YUV444P:
			*cvi_fmt = PIXEL_FORMAT_YUV_PLANAR_444;
			break;
		case FORMAT_NV12:
			*cvi_fmt = PIXEL_FORMAT_NV12;
			break;
		case FORMAT_NV21:
			*cvi_fmt = PIXEL_FORMAT_NV21;
			break;
		case FORMAT_NV16:
			*cvi_fmt = PIXEL_FORMAT_NV16;
			break;
		case FORMAT_NV61:
			*cvi_fmt = PIXEL_FORMAT_NV61;
			break;
		case FORMAT_RGBP_SEPARATE:
		case FORMAT_RGB_PLANAR:
			*cvi_fmt = PIXEL_FORMAT_RGB_888_PLANAR;
			break;
		case FORMAT_BGRP_SEPARATE:
		case FORMAT_BGR_PLANAR:
			*cvi_fmt = PIXEL_FORMAT_BGR_888_PLANAR;
			break;
		case FORMAT_RGB_PACKED:
			*cvi_fmt = PIXEL_FORMAT_RGB_888;
			break;
		case FORMAT_BGR_PACKED:
			*cvi_fmt = PIXEL_FORMAT_BGR_888;
			break;
		case FORMAT_HSV_PLANAR:
			*cvi_fmt = PIXEL_FORMAT_HSV_888_PLANAR;
			break;
		case FORMAT_ARGB_PACKED:
			*cvi_fmt = PIXEL_FORMAT_ARGB_8888;
			break;
		case FORMAT_YUV444_PACKED:
			*cvi_fmt = PIXEL_FORMAT_YUV_444;
			break;
		case FORMAT_GRAY:
			*cvi_fmt = PIXEL_FORMAT_YUV_400;
			break;
		case FORMAT_YUV422_YUYV:
			*cvi_fmt = PIXEL_FORMAT_YUYV;
			break;
		case FORMAT_YUV422_YVYU:
			*cvi_fmt = PIXEL_FORMAT_YVYU;
			break;
		case FORMAT_YUV422_UYVY:
			*cvi_fmt = PIXEL_FORMAT_UYVY;
			break;
		case FORMAT_YUV422_VYUY:
			*cvi_fmt = PIXEL_FORMAT_VYUY;
			break;
		case FORMAT_HSV180_PACKED:
			*cvi_fmt = PIXEL_FORMAT_HSV_888;
			break;
		default:
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "fmt(%d) not supported, %s: %s: %d\n",
				fmt, filename(__FILE__), __func__, __LINE__);
			return BM_ERR_DATA;
	}
	return BM_SUCCESS;
}

bm_status_t bm_algorithm_to_cvi(bmcv_resize_algorithm algorithm, vpss_scale_coef_e * enCoef)
{
	switch (algorithm) {
	case BMCV_INTER_NEAREST:
		*enCoef = VPSS_SCALE_COEF_NEAREST;
		break;
	case BMCV_INTER_LINEAR:
		*enCoef = VPSS_SCALE_COEF_BILINEAR;
		break;
	case BMCV_INTER_BICUBIC:
		*enCoef = VPSS_SCALE_COEF_BICUBIC_OPENCV;
		break;
	case BMCV_INTER_AREA:
		*enCoef = VPSS_SCALE_COEF_AREA;
		break;
	default:
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "algorithm(%d) not supported, %s: %s: %d\n",
			algorithm, filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}
	return BM_SUCCESS;
}

bm_status_t bm_send_image_frame(bm_image image, video_frame_info_s *stVideoFrame, pixel_format_e pixel_format)
{
	int planar_to_seperate = 0;
	if ((image.image_format == FORMAT_RGB_PLANAR || image.image_format == FORMAT_BGR_PLANAR))
		planar_to_seperate = 1;

	stVideoFrame->video_frame.compress_mode = COMPRESS_MODE_NONE;
	stVideoFrame->video_frame.pixel_format = pixel_format;
	stVideoFrame->video_frame.video_format = VIDEO_FORMAT_LINEAR;
	stVideoFrame->video_frame.width = image.width;
	stVideoFrame->video_frame.height = image.height;
	if ((!is_full_image(image.image_format)) || image.image_format == FORMAT_COMPRESSED)
		stVideoFrame->video_frame.width = stVideoFrame->video_frame.width & (~0x1);
	if (is_yuv420_image(image.image_format) || image.image_format == FORMAT_COMPRESSED)
		stVideoFrame->video_frame.height = stVideoFrame->video_frame.height & (~0x1);
	for (int i = 0; i < image.image_private->plane_num; ++i) {
		if ((i == 3) && (image.image_format == FORMAT_COMPRESSED)) {
			stVideoFrame->video_frame.ext_phy_addr = image.image_private->data[i].u.device.device_addr;
			stVideoFrame->video_frame.ext_length = image.image_private->memory_layout[i].size;
			stVideoFrame->video_frame.ext_virt_addr = (unsigned char*)image.image_private->data[i].u.system.system_addr;
			stVideoFrame->video_frame.compress_mode = COMPRESS_MODE_FRAME;
		} else if ((i > 0) && (image.image_format == FORMAT_COMPRESSED)) {
			continue;
		} else {
			stVideoFrame->video_frame.stride[i] = image.image_private->memory_layout[i].pitch_stride;
			stVideoFrame->video_frame.length[i] = image.image_private->memory_layout[i].size;
			stVideoFrame->video_frame.phyaddr[i] = image.image_private->data[i].u.device.device_addr;
			stVideoFrame->video_frame.viraddr[i] = (unsigned char*)image.image_private->data[i].u.system.system_addr;
		}
	}

	if (planar_to_seperate) {
		for (int i = 1; i < 3; ++i) {
			stVideoFrame->video_frame.stride[i] = image.image_private->memory_layout[0].pitch_stride;
			stVideoFrame->video_frame.length[i] = image.image_private->memory_layout[0].pitch_stride * image.height;
			stVideoFrame->video_frame.phyaddr[i] = image.image_private->data[0].u.device.device_addr +
				image.image_private->memory_layout[0].pitch_stride * image.height * i;
		}
	}

	if (image.image_format == FORMAT_COMPRESSED) {
		for (int i = 1, j = 2; i < 3; ++i, --j) {
			stVideoFrame->video_frame.stride[i] = image.image_private->memory_layout[j].pitch_stride;
			stVideoFrame->video_frame.length[i] = image.image_private->memory_layout[j].size;
			stVideoFrame->video_frame.phyaddr[i] = image.image_private->data[j].u.device.device_addr;
			stVideoFrame->video_frame.viraddr[i] = (unsigned char*)image.image_private->data[j].u.system.system_addr;
		}
	}

	if ((pixel_format == PIXEL_FORMAT_UINT8_C3_PLANAR || pixel_format == PIXEL_FORMAT_INT8_C3_PLANAR ||
		pixel_format == PIXEL_FORMAT_BF16_C3_PLANAR || pixel_format == PIXEL_FORMAT_FP16_C3_PLANAR ||
		pixel_format == PIXEL_FORMAT_FP32_C3_PLANAR) &&
		(image.image_format == FORMAT_BGR_PLANAR || image.image_format == FORMAT_BGRP_SEPARATE)) {
		stVideoFrame->video_frame.stride[0] = stVideoFrame->video_frame.stride[2];
		stVideoFrame->video_frame.length[0] = stVideoFrame->video_frame.length[2];
		stVideoFrame->video_frame.phyaddr[0] = stVideoFrame->video_frame.phyaddr[2];
		stVideoFrame->video_frame.stride[2] = image.image_private->memory_layout[0].pitch_stride;
		stVideoFrame->video_frame.length[2] = image.image_private->memory_layout[0].pitch_stride * image.height;
		stVideoFrame->video_frame.phyaddr[2] = image.image_private->data[0].u.device.device_addr;
	}

	stVideoFrame->video_frame.align = 1;
	stVideoFrame->video_frame.time_ref = 0;
	stVideoFrame->video_frame.pts = 0;
	stVideoFrame->video_frame.dynamic_range = DYNAMIC_RANGE_SDR8;
	stVideoFrame->pool_id = 0xffff;

	return BM_SUCCESS;
}

bm_status_t bm_vpss_set_grp_csc(u8 is_fancy, bmcv_vpss_csc_matrix *csc_cfg, struct vpss_grp_csc_cfg *cfg)
{
	for (u8 i = 0; i < 3; i++) {
		for (u8 j = 0; j < 3; j++)
			cfg->coef[i][j] = csc_cfg->coef[i][j];
		cfg->add[i] = csc_cfg->add[i];
		cfg->sub[i] = csc_cfg->sub[i];
	}

	if (!is_fancy)
		cfg->is_copy_upsample = true;

	cfg->enable = true;

	return BM_SUCCESS;
}

bm_status_t bm_vpss_set_chn_csc(bmcv_vpss_csc_matrix *csc_cfg, struct vpss_chn_csc_cfg *cfg)
{
	for (u8 i = 0; i < 3; i++) {
		for (u8 j = 0; j < 3; j++)
			cfg->coef[i][j] = csc_cfg->coef[i][j];
		cfg->add[i] = csc_cfg->add[i];
		cfg->sub[i] = csc_cfg->sub[i];
	}

	cfg->enable = true;

	return BM_SUCCESS;
}

bm_status_t bm_vpss_set_csc(bmcv_csc_cfg *csc_cfg, bm_vpss_cfg *vpss_cfg)
{
	bmcv_vpss_csc_matrix csc_matrix;
	if (csc_cfg->csc_type == VPSS_CSC_RGB2RGB)
		return BM_SUCCESS;
	if (csc_cfg->csc_type == VPSS_CSC_YUV2YUV) {
		bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_default_matrix[8], &vpss_cfg->grp_csc_cfg);
		bm_vpss_set_chn_csc(&csc_default_matrix[8], &vpss_cfg->chn_csc_cfg);
		return BM_SUCCESS;
	}
	if (csc_cfg->is_user_defined_matrix) {
		csc_matrix = csc_cfg->csc_matrix;
		if (csc_cfg->csc_type == VPSS_CSC_RGB2YCbCr_BT601 ||
			csc_cfg->csc_type == VPSS_CSC_RGB2YCbCr_BT709 ||
			csc_cfg->csc_type == VPSS_CSC_RGB2YPbPr_BT601 ||
			csc_cfg->csc_type == VPSS_CSC_RGB2YPbPr_BT709)
			bm_vpss_set_chn_csc(&csc_matrix, &vpss_cfg->chn_csc_cfg);
		else
			bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_matrix, &vpss_cfg->grp_csc_cfg);
	} else {
		if (csc_cfg->csc_type <= VPSS_CSC_RGB2YPbPr_BT709) {
			csc_matrix = csc_default_matrix[csc_cfg->csc_type];
			if (csc_cfg->csc_type == VPSS_CSC_YCbCr2RGB_BT601 ||
				csc_cfg->csc_type == VPSS_CSC_YCbCr2RGB_BT709 ||
				csc_cfg->csc_type == VPSS_CSC_YPbPr2RGB_BT601 ||
				csc_cfg->csc_type == VPSS_CSC_YPbPr2RGB_BT709)
				bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_matrix, &vpss_cfg->grp_csc_cfg);
			else
				bm_vpss_set_chn_csc(&csc_matrix, &vpss_cfg->chn_csc_cfg);
		} else if (csc_cfg->csc_type == VPSS_CSC_YCbCr2YCbCr_BT601) {
				bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_default_matrix[VPSS_CSC_YCbCr2RGB_BT601], &vpss_cfg->grp_csc_cfg);
				bm_vpss_set_chn_csc(&csc_default_matrix[VPSS_CSC_RGB2YCbCr_BT601], &vpss_cfg->chn_csc_cfg);
		} else if (csc_cfg->csc_type == VPSS_CSC_YCbCr2YCbCr_BT709) {
				bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_default_matrix[VPSS_CSC_YCbCr2RGB_BT709], &vpss_cfg->grp_csc_cfg);
				bm_vpss_set_chn_csc(&csc_default_matrix[VPSS_CSC_RGB2YCbCr_BT709], &vpss_cfg->chn_csc_cfg);
		} else if (csc_cfg->csc_type == VPSS_CSC_YPbPr2YPbPr_BT601) {
				bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_default_matrix[VPSS_CSC_YPbPr2RGB_BT601], &vpss_cfg->grp_csc_cfg);
				bm_vpss_set_chn_csc(&csc_default_matrix[VPSS_CSC_RGB2YPbPr_BT601], &vpss_cfg->chn_csc_cfg);
		} else if (csc_cfg->csc_type == VPSS_CSC_YPbPr2YPbPr_BT709) {
				bm_vpss_set_grp_csc(csc_cfg->is_fancy, &csc_default_matrix[VPSS_CSC_YPbPr2RGB_BT709], &vpss_cfg->grp_csc_cfg);
				bm_vpss_set_chn_csc(&csc_default_matrix[VPSS_CSC_RGB2YPbPr_BT709], &vpss_cfg->chn_csc_cfg);
		}
	}
	return BM_SUCCESS;
}

bm_status_t bm_vpss_set_chn_draw_rect(bmcv_border* border_param, struct vpss_chn_draw_rect_cfg *draw_cfg)
{
	for (int i = 0; i < border_param->border_num; i++) {
		draw_cfg->draw_rect.rects[i].enable = true;
		draw_cfg->draw_rect.rects[i].rect.x = border_param->border_cfg[i].st_x;
		draw_cfg->draw_rect.rects[i].rect.y = border_param->border_cfg[i].st_y;
		draw_cfg->draw_rect.rects[i].rect.width = border_param->border_cfg[i].width;
		draw_cfg->draw_rect.rects[i].rect.height = border_param->border_cfg[i].height;
		draw_cfg->draw_rect.rects[i].thick = border_param->border_cfg[i].thickness;
		draw_cfg->draw_rect.rects[i].bg_color = border_param->border_cfg[i].color;
	}
	return BM_SUCCESS;
}

bm_status_t bm_vpss_set_convertto(bmcv_convert_to_attr convertto_attr, struct vpss_chn_convert_cfg *cfg)
{
	cfg->convert.enable = true;
	cfg->convert.a_factor[0] = convertto_attr.alpha_0 < 0 ?
		((u32)(-convertto_attr.alpha_0 * 8192) | (1 << 25)) : (u32)(convertto_attr.alpha_0 * 8192);
	cfg->convert.a_factor[1] = convertto_attr.alpha_1 < 0 ?
		((u32)(-convertto_attr.alpha_1 * 8192) | (1 << 25)) : (u32)(convertto_attr.alpha_1 * 8192);
	cfg->convert.a_factor[2] = convertto_attr.alpha_2 < 0 ?
		((u32)(-convertto_attr.alpha_2 * 8192) | (1 << 25)) : (u32)(convertto_attr.alpha_2 * 8192);
	cfg->convert.b_factor[0] = convertto_attr.beta_0 < 0 ?
		((u32)(-convertto_attr.beta_0 * 8192) | (1 << 25)) : (u32)(convertto_attr.beta_0 * 8192);
	cfg->convert.b_factor[1] = convertto_attr.beta_1 < 0 ?
		((u32)(-convertto_attr.beta_1 * 8192) | (1 << 25)) : (u32)(convertto_attr.beta_1 * 8192);
	cfg->convert.b_factor[2] = convertto_attr.beta_2 < 0 ?
		((u32)(-convertto_attr.beta_2 * 8192) | (1 << 25)) : (u32)(convertto_attr.beta_2 * 8192);

	return BM_SUCCESS;
}

bm_status_t bm_vpss_chn_set_gop(bmcv_rgn_cfg* gop_attr, struct rgn_cfg *cfg)
{
	unsigned char layer_num = (gop_attr->rgn_num + 7) >> 3;
	unsigned char gop_num = 0;
	for (int i = 0; i < layer_num; i++) {
		gop_num = (i == layer_num - 1) ? (gop_attr->rgn_num - (i << 3)) : 8;
		cfg[i].num_of_rgn = gop_num;
		for (int j = 0; j < gop_num; j++)
			cfg[i].param[j] = gop_attr->param[(i * 8 + j)];
	}
	return BM_SUCCESS;
}

bm_status_t bm_vpss_chn_set_circle(bmcv_circle_cfg *circle_attr, bm_vpss_cfg *vpss_cfg)
{
	// borrowing unused structures to maintain compatibility with the previous ioctl
	vpss_cfg->chn_attr.chn_attr.frame_rate.src_frame_rate = circle_attr->cfg0.raw;
	vpss_cfg->chn_attr.chn_attr.frame_rate.dst_frame_rate = circle_attr->cfg1.raw;
	vpss_cfg->chn_attr.chn_attr.video_format = circle_attr->radius;
	return BM_SUCCESS;
}

static void dump_vpss_param(
	int                     frame_idx,
	bm_image                input,
	bm_image                output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	bmcv_csc_cfg*           csc_cfg,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_border*            border_param,
	coverex_cfg*            coverex_param,
	bmcv_rgn_cfg*           gop_attr)
{
	bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "frame_idx(%d)\n", frame_idx);
	bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "input(%d %d) format(%d) data_type(%d)\n",
		input.width, input.height, input.image_format, input.data_type);
	for (int i = 0; i < input.image_private->plane_num; i++)
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "planeidx(%d), device_addr(%lx), stride(%d)\n",
			i, input.image_private->data[i].u.device.device_addr, input.image_private->memory_layout[i].pitch_stride);
	bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
		"output(%d %d) format(%d) data_type(%d)\n",
		output.width, output.height, output.image_format, output.data_type);
	for (int i = 0; i < output.image_private->plane_num; i++)
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
			"planeidx(%d), device_addr(%lx), stride(%d)\n", i, output.image_private->data[i].u.device.device_addr,
			output.image_private->memory_layout[i].pitch_stride);
	bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "algorithm(%d), csc_type(%d) is_fancy(%d), flip(%d)\n",
		algorithm, csc_cfg->csc_type, csc_cfg->is_fancy, csc_cfg->flip_mode);
	if (csc_cfg->is_user_defined_matrix) {
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "matrix.csc_coe0(%d %d %d)\n",
			csc_cfg->csc_matrix.coef[0][0], csc_cfg->csc_matrix.coef[0][1], csc_cfg->csc_matrix.coef[0][2]);
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "matrix.csc_coe1(%d %d %d)\n",
			csc_cfg->csc_matrix.coef[1][0], csc_cfg->csc_matrix.coef[1][1], csc_cfg->csc_matrix.coef[1][2]);
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "matrix.csc_coe2(%d %d %d)\n",
			csc_cfg->csc_matrix.coef[2][0], csc_cfg->csc_matrix.coef[2][1], csc_cfg->csc_matrix.coef[2][2]);
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "matrix.csc_add(%d %d %d)\n",
			csc_cfg->csc_matrix.add[0], csc_cfg->csc_matrix.add[1], csc_cfg->csc_matrix.add[2]);
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "matrix.csc_sub(%d %d %d)\n",
			csc_cfg->csc_matrix.sub[0], csc_cfg->csc_matrix.sub[1], csc_cfg->csc_matrix.sub[2]);
	}
	if (input_crop_rect) {
		input_crop_rect += frame_idx;
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "input_crop_rect(%d %d %d %d)\n",
			input_crop_rect->start_x, input_crop_rect->start_y, input_crop_rect->crop_w, input_crop_rect->crop_h);
	}
	if (padding_attr) {
		padding_attr += frame_idx;
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
			"padding_attr.dst_rect(%d %d %d %d), r(%d), g(%d), b(%d), if_memset(%d)\n",
			padding_attr->dst_crop_stx, padding_attr->dst_crop_sty, padding_attr->dst_crop_w,
			padding_attr->dst_crop_h, padding_attr->padding_r, padding_attr->padding_g,
			padding_attr->padding_b, padding_attr->if_memset);
	}
	if (convert_to_attr) {
		bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR, "convert_to_attr.alpha(%f %f %f), beta(%f %f %f)\n",
			convert_to_attr->alpha_0, convert_to_attr->alpha_1, convert_to_attr->alpha_2,
			convert_to_attr->beta_0, convert_to_attr->beta_1, convert_to_attr->beta_2);
	}
	if (border_param) {
		border_param += frame_idx;
		for (int i = 0; i < 4; i++) {
			if (border_param->border_cfg[i].rect_border_enable) {
				bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
					"border_idx(%d) enable(%d), rect(%d %d %d %d), color(%d), thick(%d)\n",
					i, border_param->border_cfg[i].rect_border_enable, border_param->border_cfg[i].st_x,
					border_param->border_cfg[i].st_y, border_param->border_cfg[i].width,
					border_param->border_cfg[i].height, border_param->border_cfg[i].color,
					border_param->border_cfg[i].thickness);
			}
		}
	}
	if (coverex_param) {
		coverex_param += frame_idx;
		for (int i = 0; i < coverex_param->cover_num; i++) {
			bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
				"cover_idx(%d) enable(%d), color(%lx), rect(%d %d %d %d)\n",
				i, coverex_param->coverex_param[i].enable, coverex_param->coverex_param[i].color,
				coverex_param->coverex_param[i].rect.left, coverex_param->coverex_param[i].rect.top,
				coverex_param->coverex_param[i].rect.width, coverex_param->coverex_param[i].rect.height);
		}
	}
	if (gop_attr) {
		gop_attr += frame_idx;
		for (int i = 0; i < gop_attr->rgn_num; i++) {
			bmlib_log("bmcv_vpss", BMLIB_LOG_ERROR,
				"gop_idx(%d) fmt(%d), stride(%d) phy_addr(%lx) rect(%d %d %d %d)\n",
				i, gop_attr->param[i].fmt, gop_attr->param[i].stride,
				gop_attr->param[i].phy_addr, gop_attr->param[i].rect.left,
				gop_attr->param[i].rect.top, gop_attr->param[i].rect.width, gop_attr->param[i].rect.height);
		}
	}
}

static void* vpss_thread(void* arg)
{
	vpss_thread_ctx *ctx = (vpss_thread_ctx*)arg;
	for (int k = 0; k < 3; k++) {
		bm_send_image_frame(ctx->output, &ctx->vpss_cfg.chn_frm_cfg.video_frame,
			ctx->vpss_cfg.chn_attr.chn_attr.pixel_format);
#ifndef BM_PCIE_MODE
		ctx->ret = (bm_status_t)ioctl(ctx->fd, VPSS_BM_SEND_FRAME, &ctx->vpss_cfg);
#else
		struct vpp_batch_n batch = {.cmd = &ctx->vpss_cfg};
		if (0 != bm_trigger_vpp(ctx->handle, &batch))
			ctx->ret = BM_ERR_TIMEOUT;
#endif
		if (ctx->ret == BM_SUCCESS) break;
	}
	return 0;
}

bm_status_t bm_vpss_asic(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	bmcv_csc_cfg*           csc_cfg,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_border*            border_param,
	coverex_cfg*            coverex_param,
	bmcv_rgn_cfg*           gop_attr,
	bmcv_circle_cfg*        circle_attr,
	bmcv_tile_cfg*          tile_cfg)
{
	bm_status_t ret = BM_SUCCESS;
	vpss_thread_ctx ctx[frame_number];
	vpss_crop_info_s pstCropInfo;
	const char *info = NULL;
	int fd = 0;
#ifndef BM_PCIE_MODE
	ret = bm_get_vpss_fd(&fd);
	if (ret != BM_SUCCESS) return ret;
	info = getenv("DUMP_BMCV_INFO");
#endif
	char is_dump_info = info ? atoi(info) : 0;
	memset(&ctx, 0, sizeof(vpss_thread_ctx) * frame_number);
	for (int i = 0; i < frame_number; i++) {
		ctx[i].fd = fd;
		ctx[i].handle = handle;
		ctx[i].output = output[i];
		ctx[i].vpss_cfg.grp_attr.grp_attr.frame_rate.src_frame_rate = 0x7fff;
		ctx[i].vpss_cfg.grp_attr.grp_attr.frame_rate.dst_frame_rate = 0x7fff;
		ctx[i].vpss_cfg.grp_attr.grp_attr.w = input[i].width;
		ctx[i].vpss_cfg.grp_attr.grp_attr.h = input[i].height;

		if ((!is_full_image(input[i].image_format)) || input[i].image_format == FORMAT_COMPRESSED)
			ctx[i].vpss_cfg.grp_attr.grp_attr.w = ctx[i].vpss_cfg.grp_attr.grp_attr.w & (~0x1);
		if (is_yuv420_image(input[i].image_format) || input[i].image_format == FORMAT_COMPRESSED)
			ctx[i].vpss_cfg.grp_attr.grp_attr.h = ctx[i].vpss_cfg.grp_attr.grp_attr.h & (~0x1);
		ret = bm_image_format_to_cvi(input[i].image_format, input[i].data_type,
			&ctx[i].vpss_cfg.grp_attr.grp_attr.pixel_format);
		if (ret != BM_SUCCESS) return ret;

		ctx[i].vpss_cfg.chn_attr.chn_attr.width = output[i].width;
		ctx[i].vpss_cfg.chn_attr.chn_attr.height = output[i].height;
		if (!is_full_image(output[i].image_format))
			ctx[i].vpss_cfg.chn_attr.chn_attr.width = ctx[i].vpss_cfg.chn_attr.chn_attr.width & (~0x1);
		if (is_yuv420_image(output[i].image_format))
			ctx[i].vpss_cfg.chn_attr.chn_attr.height = ctx[i].vpss_cfg.chn_attr.chn_attr.height & (~0x1);
		ctx[i].vpss_cfg.chn_attr.chn_attr.video_format = VIDEO_FORMAT_LINEAR;
		ret = bm_image_format_to_cvi(output[i].image_format, output[i].data_type,
			&ctx[i].vpss_cfg.chn_attr.chn_attr.pixel_format);
		if (ret != BM_SUCCESS) return ret;

		if (convert_to_attr != NULL && output[i].data_type == DATA_TYPE_EXT_1N_BYTE)
			ctx[i].vpss_cfg.chn_attr.chn_attr.pixel_format = PIXEL_FORMAT_UINT8_C3_PLANAR;

		ctx[i].vpss_cfg.chn_attr.chn_attr.frame_rate.src_frame_rate = 30;
		ctx[i].vpss_cfg.chn_attr.chn_attr.frame_rate.dst_frame_rate = 30;
		ctx[i].vpss_cfg.chn_attr.chn_attr.depth = 1;
		if (csc_cfg->flip_mode != NO_FLIP) {
			ctx[i].vpss_cfg.chn_attr.chn_attr.mirror =
				(csc_cfg->flip_mode == HORIZONTAL_FLIP || csc_cfg->flip_mode == ROTATE_180);
			ctx[i].vpss_cfg.chn_attr.chn_attr.flip =
				(csc_cfg->flip_mode == VERTICAL_FLIP || csc_cfg->flip_mode == ROTATE_180);
		}
		if ((padding_attr != NULL) && (padding_attr[i].dst_crop_stx != 0 || padding_attr[i].dst_crop_sty != 0 ||
				padding_attr[i].dst_crop_w != output[i].width || padding_attr[i].dst_crop_h != output[i].height)) {
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.mode = ASPECT_RATIO_MANUAL;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.x = padding_attr[i].dst_crop_stx;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.y = padding_attr[i].dst_crop_sty;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.width = padding_attr[i].dst_crop_w;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.height = padding_attr[i].dst_crop_h;
			if (!is_full_image(output[i].image_format))
				ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.width =
					ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.width & (~0x1);
			if (is_yuv420_image(output[i].image_format))
				ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.height =
					ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.height & (~0x1);
			if (padding_attr[i].if_memset == 1) {
				ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.enable_bgcolor = 1;
				ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.bgcolor =
					RGB_8BIT(padding_attr[i].padding_r, padding_attr[i].padding_g, padding_attr[i].padding_b);
			}
		} else {
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.mode = ASPECT_RATIO_MANUAL;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.x = 0;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.y = 0;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.width = ctx[i].vpss_cfg.chn_attr.chn_attr.width;
			ctx[i].vpss_cfg.chn_attr.chn_attr.aspect_ratio.video_rect.height = ctx[i].vpss_cfg.chn_attr.chn_attr.height;
		}

		ret = bm_algorithm_to_cvi(algorithm, &ctx[i].vpss_cfg.chn_coef_level_cfg.coef);
		if (ret != BM_SUCCESS) return ret;

		bm_vpss_set_csc(csc_cfg, &ctx[i].vpss_cfg);

		if (tile_cfg != NULL) {
			ctx[i].vpss_cfg.grp_csc_cfg.scene = BM_VPSS_EXTERNAL_TILE_SCENE;
			ctx[i].vpss_cfg.grp_csc_cfg.proc_amp[0] = (int)tile_cfg[i].h_cfg;
			ctx[i].vpss_cfg.grp_csc_cfg.proc_amp[1] = (int)tile_cfg[i].v_cfg;
			ctx[i].vpss_cfg.grp_csc_cfg.proc_amp[2] = (int)tile_cfg[i].h_ini_ph;
			ctx[i].vpss_cfg.grp_csc_cfg.proc_amp[3] = (int)tile_cfg[i].v_ini_ph;
		}

		if (input_crop_rect != NULL) {
			if (input_crop_rect[i].start_x != 0 || input_crop_rect[i].start_y != 0 ||
					input_crop_rect[i].crop_w != input[i].width || input_crop_rect[i].crop_h != input[i].height) {
				pstCropInfo.enable = true;
				pstCropInfo.crop_coordinate = VPSS_CROP_ABS_COOR;
				pstCropInfo.crop_rect.x = input_crop_rect[i].start_x;
				pstCropInfo.crop_rect.y = input_crop_rect[i].start_y;
				pstCropInfo.crop_rect.width = input_crop_rect[i].crop_w;
				pstCropInfo.crop_rect.height = input_crop_rect[i].crop_h;
				if (pstCropInfo.crop_rect.width > 4608 || pstCropInfo.crop_rect.height > 8189)
					ctx[i].vpss_cfg.chn_crop_cfg.crop_info = pstCropInfo;
				else {
					if ((!is_full_image(input[i].image_format)) || input[i].image_format == FORMAT_COMPRESSED)
						pstCropInfo.crop_rect.width = pstCropInfo.crop_rect.width & (~0x1);
					if (is_yuv420_image(input[i].image_format) || input[i].image_format == FORMAT_COMPRESSED)
						pstCropInfo.crop_rect.height = pstCropInfo.crop_rect.height & (~0x1);
					ctx[i].vpss_cfg.grp_crop_cfg.crop_info = pstCropInfo;
				}
			}
		}

		if (convert_to_attr != NULL)
			bm_vpss_set_convertto(convert_to_attr[0], &ctx[i].vpss_cfg.chn_convert_cfg);

		if (border_param != NULL && border_param[i].border_num > 0)
			bm_vpss_set_chn_draw_rect(border_param + i, &ctx[i].vpss_cfg.chn_draw_rect_cfg);

		if (coverex_param != NULL && coverex_param[i].cover_num > 0) {
			for (int j = 0; j < coverex_param[i].cover_num; j++)
				ctx[i].vpss_cfg.coverex_cfg.rgn_coverex_cfg.rgn_coverex_param[j] = coverex_param[i].coverex_param[j];
		}

		if (gop_attr != NULL && gop_attr->rgn_num > 0)
			bm_vpss_chn_set_gop(gop_attr, ctx[i].vpss_cfg.rgn_cfg);

		if (circle_attr != NULL && circle_attr->cfg0.b.enable)
			bm_vpss_chn_set_circle(circle_attr, &ctx[i].vpss_cfg);

		bm_send_image_frame(input[i], &ctx[i].vpss_cfg.snd_frm_cfg.video_frame, ctx[i].vpss_cfg.grp_attr.grp_attr.pixel_format);

		ctx[i].vpss_cfg.chn_frm_cfg.milli_sec = VPSS_TIMEOUT_MS;
	}
	if (frame_number > 1) {
		pthread_t pid[frame_number];
		pthread_attr_t attr;
		int use_attr = (pthread_attr_init(&attr) == 0);

		if (use_attr && pthread_attr_setstacksize(&attr, VPSS_THREAD_STACK_SIZE) != 0)
			use_attr = 0; /* keep the default stack if the small one is refused */
		for (int i = 0; i < frame_number; i++) {
			if (pthread_create(
					&pid[i], use_attr ? &attr : NULL, vpss_thread, (void *)(ctx + i))) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "create thread failed\n");
				if (use_attr)
					pthread_attr_destroy(&attr);
				return BM_ERR_PARAM;
			}
		}
		if (use_attr)
			pthread_attr_destroy(&attr);
		for (int i = 0; i < frame_number; i++) {
			ret = pthread_join(pid[i], NULL);
			if (ret != 0) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "Thread join failed\n");
				return BM_ERR_PARAM;
			}
		}
	} else
		vpss_thread((void*)ctx);

	for (int i = 0; i < frame_number; i++) {
		if (ctx[i].ret != BM_SUCCESS || is_dump_info) {
			dump_vpss_param(i, input[i], output[i], input_crop_rect, padding_attr,
				algorithm, csc_cfg, convert_to_attr, border_param, coverex_param, gop_attr);
#ifndef BM_PCIE_MODE
			system("cat /proc/soph/vpss");
#endif
		}
		if (ctx[i].ret != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "ret(%d), bm_send_frame fail\n", ctx[i].ret);
		}
		ret |= ctx[i].ret;
	}
	return ret;
}

/* BMCV_VPSS_TILE_ENABLE overrides bmcv_vpss_tile_enable(), read once per process:
 * "0x0" splits automatically, "NxM" (not 1x1) splits into N x M tiles. */
static void bmcv_tile_cfg_init(void)
{
	const char *tile_env = getenv("BMCV_VPSS_TILE_ENABLE");
	int env_cols = 0;
	int env_rows = 0;

	if (tile_env == NULL || tile_env[0] == '\0')
		return;

	bmcv_tile_mode = BM_TILE_ENV;
	if ((sscanf(tile_env, "%dx%d", &env_cols, &env_rows) == 2 ||
		 sscanf(tile_env, "%dX%d", &env_cols, &env_rows) == 2) &&
		(env_cols > 0 && env_rows > 0)) {
		bmcv_tile_cfg_cols = env_cols;
		bmcv_tile_cfg_rows = env_rows;
	}
}

/* Switch the multi-block (external tile) VPSS pipeline on/off, one call overwrites
 * the previous one; ignored while BMCV_VPSS_TILE_ENABLE owns the switch. */
bm_status_t bmcv_vpss_tile_enable(int enable)
{
	if (enable != 0 && enable != 1) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bmcv vpss tile enable should be 0 or 1, but %d, %s: %s: %d\n",
			enable, filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}

	/* freeze the environment value first, it may own the switch */
	pthread_once(&bmcv_tile_cfg_once, bmcv_tile_cfg_init);
	if (bmcv_tile_mode != BM_TILE_ENV)
		bmcv_tile_mode = enable ? BM_TILE_ON : BM_TILE_OFF;

	return BM_SUCCESS;
}

static void bm_vpss_get_tile_split(
	bm_image input,
	bm_image output,
	int*     split_cols,
	int*     split_rows)
{
	const unsigned long long target_pixels = (unsigned long long)1920 * 360;
#ifdef MEDIA_V3
	const int max_split_num = 12; /* 2x6 */
#else
	const int max_split_num = 8; /* 2x4 */
#endif
	unsigned long long input_pixels = (unsigned long long)input.width * input.height;
	unsigned long long output_pixels = (unsigned long long)output.width * output.height;
	unsigned int work_width = (input_pixels >= output_pixels) ? input.width : output.width;
	unsigned long long pixels = (input_pixels >= output_pixels) ? input_pixels : output_pixels;
	int cols = (work_width > 4608) ? 2 : 1;
	int rows = 1;
	int max_rows = max_split_num / cols;

	rows = (int)((pixels + (target_pixels * cols) - 1) / (target_pixels * cols));
	if (rows < 1)
		rows = 1;
	if (rows > max_rows)
		rows = max_rows;

	/* bm_vpss_asic_tile() already ran the one-shot read, use the cached values */
	if (bmcv_tile_cfg_cols > 0 && bmcv_tile_cfg_rows > 0) {
		cols = bmcv_tile_cfg_cols;
		rows = bmcv_tile_cfg_rows;
	}

	if (cols * rows > max_split_num) { /* keep the ioctl batch within bounds */
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_DEBUG,
			"vpss tile split %dx%d is too large, fallback to no split\n", cols, rows);
		cols = 1;
		rows = 1;
	}

	*split_cols = cols;
	*split_rows = rows;
}

/* The environment wins while it owns the switch, otherwise it stays off until
 * bmcv_vpss_tile_enable(1) is called. */
static int bm_vpss_tile_disabled(void)
{
	pthread_once(&bmcv_tile_cfg_once, bmcv_tile_cfg_init);
	return (bmcv_tile_mode == BM_TILE_UNSET ||
		bmcv_tile_mode == BM_TILE_OFF);
}

static int bm_vpss_is_full_crop(bm_image input, bmcv_rect_t* input_crop_rect)
{
	return input_crop_rect == NULL ||
		(input_crop_rect[0].start_x == 0 && input_crop_rect[0].start_y == 0 &&
		 input_crop_rect[0].crop_w == (unsigned int)input.width &&
		 input_crop_rect[0].crop_h == (unsigned int)input.height);
}

static int bm_vpss_is_full_padding(bm_image output, bmcv_padding_attr_t* padding_attr)
{
	return padding_attr == NULL ||
		(padding_attr[0].dst_crop_stx == 0 && padding_attr[0].dst_crop_sty == 0 &&
		 padding_attr[0].dst_crop_w == (unsigned int)output.width &&
		 padding_attr[0].dst_crop_h == (unsigned int)output.height);
}

bm_status_t bm_vpss_asic_tile(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	bmcv_csc_cfg*           csc_cfg,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_border*            border_param,
	coverex_cfg*            coverex_param,
	bmcv_rgn_cfg*           gop_attr,
	bmcv_circle_cfg*        circle_attr)
{
	int split_cols = 1;
	int split_rows = 1;
	int split_num = 1;
	int idx = 0;

	if (bm_vpss_tile_disabled() || frame_number != 1 ||
		!bm_vpss_is_full_padding(output[0], padding_attr) ||
		convert_to_attr != NULL || border_param != NULL || coverex_param != NULL ||
		gop_attr != NULL || circle_attr != NULL || csc_cfg->flip_mode != NO_FLIP ||
		!bm_vpss_is_full_crop(input[0], input_crop_rect) ||
		(algorithm != BMCV_INTER_LINEAR && algorithm != BMCV_INTER_NEAREST &&
		 algorithm != BMCV_INTER_BICUBIC)) {
		return bm_vpss_asic(handle, frame_number, input, output, input_crop_rect, padding_attr,
			algorithm, csc_cfg, convert_to_attr, border_param, coverex_param, gop_attr,
			circle_attr, NULL);
	}

	bm_vpss_get_tile_split(input[0], output[0], &split_cols, &split_rows);
	split_num = split_cols * split_rows;
	if (split_num <= 1) {
		return bm_vpss_asic(handle, frame_number, input, output, input_crop_rect, padding_attr,
			algorithm, csc_cfg, convert_to_attr, border_param, coverex_param, gop_attr,
			circle_attr, NULL);
	}

	bm_image input_tile[split_num];
	bm_image output_tile[split_num];
	bmcv_rect_t crop_rect[split_num];
	bmcv_padding_attr_t pad_attr[split_num];
	bmcv_tile_cfg tile_cfg[split_num];
	unsigned int fix = 23;
	unsigned long long h_fac = ((unsigned long long)input[0].width << fix) / output[0].width;
	unsigned long long v_fac = ((unsigned long long)input[0].height << fix) / output[0].height;
	unsigned int overlap_before = (algorithm == BMCV_INTER_BICUBIC) ? 2 : 1;
	unsigned int overlap_after = (algorithm == BMCV_INTER_BICUBIC) ? 4 : 1;
	/* a sub-sampled plane can only be cut on an even border, as the driver does too */
	int in_sub_w = !is_full_image(input[0].image_format);
	int in_sub_h = is_yuv420_image(input[0].image_format);
	int out_sub_w = !is_full_image(output[0].image_format);
	int out_sub_h = is_yuv420_image(output[0].image_format);
	long long h_base = 0;
	long long v_base = 0;

	if (in_sub_w || in_sub_h) {
		if (overlap_before < 2)
			overlap_before = 2;
		if (overlap_after < 2)
			overlap_after = 2;
	}

	if (algorithm == BMCV_INTER_NEAREST) {
		h_base = -(long long)(1U << 22);
		v_base = -(long long)(1U << 22);
	} else {
		h_base = (h_fac >= (1ULL << 23)) ?
			(long long)((h_fac - (1ULL << 23)) >> 1) :
			-(long long)(((1ULL << 23) - h_fac) >> 1);
		v_base = (v_fac >= (1ULL << 23)) ?
			(long long)((v_fac - (1ULL << 23)) >> 1) :
			-(long long)(((1ULL << 23) - v_fac) >> 1);
	}

	memset(pad_attr, 0, sizeof(pad_attr));
	for (int row = 0; row < split_rows; row++) {
		unsigned int dst_start_y = output[0].height * row / split_rows;
		unsigned int dst_end_y = output[0].height * (row + 1) / split_rows;
		unsigned int src_start_y;
		unsigned int src_end_y;
		unsigned int crop_start_y;
		unsigned int crop_end_y;

		/* even borders for sub-sampled planes, rounded up so neighbours stay adjacent */
		if (out_sub_h) {
			dst_start_y = (dst_start_y + 1) & ~1U;
			dst_end_y = (dst_end_y + 1) & ~1U;
			if (dst_end_y > (unsigned int)output[0].height)
				dst_end_y = (unsigned int)output[0].height & ~1U;
		}
		src_start_y = (unsigned int)(((unsigned long long)dst_start_y *
			input[0].height) / output[0].height);
		src_end_y = (unsigned int)(((unsigned long long)dst_end_y *
			input[0].height + output[0].height - 1) / output[0].height);
		crop_start_y = (row == 0 || src_start_y < overlap_before) ?
			src_start_y : src_start_y - overlap_before;
		crop_end_y = (row == split_rows - 1 ||
			src_end_y + overlap_after > (unsigned int)input[0].height) ?
			src_end_y : src_end_y + overlap_after;
		if (in_sub_h) {
			crop_start_y &= ~1U;
			crop_end_y = (crop_end_y + 1) & ~1U;
			if (crop_end_y > (unsigned int)input[0].height)
				crop_end_y = (unsigned int)input[0].height & ~1U;
		}

		for (int col = 0; col < split_cols; col++) {
			unsigned int dst_start_x = output[0].width * col / split_cols;
			unsigned int dst_end_x = output[0].width * (col + 1) / split_cols;
			unsigned int src_start_x;
			unsigned int src_end_x;
			unsigned int crop_start_x;
			unsigned int crop_end_x;

			if (out_sub_w) {
				dst_start_x = (dst_start_x + 1) & ~1U;
				dst_end_x = (dst_end_x + 1) & ~1U;
				if (dst_end_x > (unsigned int)output[0].width)
					dst_end_x = (unsigned int)output[0].width & ~1U;
			}
			src_start_x = (unsigned int)(((unsigned long long)dst_start_x *
				input[0].width) / output[0].width);
			src_end_x = (unsigned int)(((unsigned long long)dst_end_x *
				input[0].width + output[0].width - 1) / output[0].width);
			crop_start_x = (col == 0 || src_start_x < overlap_before) ?
				src_start_x : src_start_x - overlap_before;
			crop_end_x = (col == split_cols - 1 ||
				src_end_x + overlap_after > (unsigned int)input[0].width) ?
				src_end_x : src_end_x + overlap_after;
			if (in_sub_w) {
				crop_start_x &= ~1U;
				crop_end_x = (crop_end_x + 1) & ~1U;
				if (crop_end_x > (unsigned int)input[0].width)
					crop_end_x = (unsigned int)input[0].width & ~1U;
			}

			if (dst_end_x <= dst_start_x || dst_end_y <= dst_start_y)
				continue;
			if (crop_end_x <= crop_start_x || crop_end_y <= crop_start_y)
				continue;

			/* keep the phase the pixel has in the un-tiled pass, offset by crop start */
			input_tile[idx] = input[0];
			output_tile[idx] = output[0];
			crop_rect[idx].start_x = crop_start_x;
			crop_rect[idx].start_y = crop_start_y;
			crop_rect[idx].crop_w = crop_end_x - crop_start_x;
			crop_rect[idx].crop_h = crop_end_y - crop_start_y;
			pad_attr[idx].dst_crop_stx = dst_start_x;
			pad_attr[idx].dst_crop_sty = dst_start_y;
			pad_attr[idx].dst_crop_w = dst_end_x - dst_start_x;
			pad_attr[idx].dst_crop_h = dst_end_y - dst_start_y;
			pad_attr[idx].if_memset = 0;
			tile_cfg[idx].h_cfg = (unsigned int)h_fac;
			tile_cfg[idx].v_cfg = (unsigned int)v_fac;
			tile_cfg[idx].h_ini_ph = (unsigned int)(h_base +
				(long long)((unsigned long long)dst_start_x * h_fac) -
				(long long)((unsigned long long)crop_start_x << fix));
			tile_cfg[idx].v_ini_ph = (unsigned int)(v_base +
				(long long)((unsigned long long)dst_start_y * v_fac) -
				(long long)((unsigned long long)crop_start_y << fix));
			idx++;
		}
	}

	/* every split has at least one non-empty tile while the frame is >= 2x2 */
	return bm_vpss_asic(handle, idx, input_tile, output_tile, crop_rect, pad_attr,
		algorithm, csc_cfg, convert_to_attr, border_param, coverex_param, gop_attr,
		circle_attr, tile_cfg);
}

int is_need_width_align_input(bm_image input, int chipid)
{
	switch(chipid) {
        case BM1688_PREV:
        case BM1688:
		    if (((input.image_private->memory_layout[1].pitch_stride % 16) != 0) && is_yuv420_image(input.image_format))
		        return 1;
		    break;
        default:
			break;
	}
	if ((input.image_private->data[0].u.device.device_addr % 2 != 0) &&
		(input.image_format == FORMAT_GRAY || is_yuv420_image(input.image_format) ||
		input.image_format == FORMAT_NV16 || input.image_format == FORMAT_NV61 ||
		input.image_format == FORMAT_YUV422_UYVY || input.image_format == FORMAT_YUV422_VYUY ||
		input.image_format == FORMAT_YUV422_YUYV || input.image_format == FORMAT_YUV422_YVYU))
		return 1;
	if ((input.image_private->data[1].u.device.device_addr % 2 != 0) &&
		(input.image_format == FORMAT_NV12 || input.image_format == FORMAT_NV21 ||
		input.image_format == FORMAT_NV16 || input.image_format == FORMAT_NV61))
		return 1;
	if ((input.image_private->memory_layout[0].pitch_stride % 4 != 0) &&
		(input.image_format == FORMAT_YUV422_UYVY || input.image_format == FORMAT_YUV422_VYUY ||
		input.image_format == FORMAT_YUV422_YUYV || input.image_format == FORMAT_YUV422_YVYU))
		return 1;
	return 0;
};

int is_need_width_align_output(bm_image output)
{
	if (output.image_format == FORMAT_NV12 || output.image_format == FORMAT_NV21 ||
		output.image_format == FORMAT_NV16 || output.image_format == FORMAT_NV61 ||
		output.image_format == FORMAT_YUV422_UYVY || output.image_format == FORMAT_YUV422_VYUY ||
		output.image_format == FORMAT_YUV422_YUYV || output.image_format == FORMAT_YUV422_YVYU)
		for (int i = 0; i < output.image_private->plane_num; i++) {
			if (output.image_private->data[0].u.device.device_addr < 0x1000) //for dma buf
				return 0;
			if (output.image_private->data[i].u.device.device_addr % 2 != 0)
				return 1;
		}
	return 0;
};

int out_need_reset_stride(bm_image output)
{
	if ((output.image_format == FORMAT_NV12 || output.image_format == FORMAT_NV21 ||
		output.image_format == FORMAT_NV16 || output.image_format == FORMAT_NV61) &&
		output.image_private->memory_layout[0].pitch_stride * output.height % 2 != 0)
		return 1;
	else
		return 0;
};

bm_status_t fill_image_private(bm_image *res, int *stride);

static bm_status_t bm_vpss_multi_parameter_processing_inner(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_border*            border_param,
	coverex_cfg*          	coverex_param,
	bmcv_rgn_cfg*           gop_attr,
	bmcv_flip_mode          flip_mode,
	bmcv_circle_cfg*        circle_attr)
{
	bm_status_t ret = BM_SUCCESS;
	bm_image in_align[frame_number], out_align[frame_number];
	bmcv_csc_cfg csc_cfg = {0};
	char out_need_alloc[frame_number];
	char out_need_create[frame_number];
	char out_need_copy[frame_number];
	char in_need_copy[frame_number];
	int i;

	/* the arrays above are VLAs, C forbids initializing those at declaration */
	memset(in_align, 0, sizeof(in_align));
	memset(out_align, 0, sizeof(out_align));
	memset(out_need_alloc, 0, sizeof(out_need_alloc));
	memset(out_need_create, 0, sizeof(out_need_create));
	memset(out_need_copy, 0, sizeof(out_need_copy));
	memset(in_need_copy, 0, sizeof(in_need_copy));

	for (i = 0; i < frame_number; i++) {
		int dst_stride[3] = {2, 2, 2};
		out_need_create[i] = output[i].image_private->attached && is_need_width_align_output(output[i]);
		if (out_need_create[i]) {
			bm_image_create(handle, output[i].height, output[i].width, output[i].image_format,
				output[i].data_type, out_align + i, dst_stride);
			out_need_copy[i] = !output[i].image_private->data_owned;
		} else {
			out_align[i] = output[i];
			out_need_copy[i] = 0;
		}

		out_need_alloc[i] = !out_align[i].image_private->attached;
		if (out_need_alloc[i]) {
			if (out_need_reset_stride(output[i]))
				fill_image_private(out_align + i, dst_stride);
			if (bm_image_alloc_dev_mem(out_align[i], BMCV_HEAP1_ID) != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"output dev alloc fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
				ret = BM_ERR_NOMEM;
				goto fail;
			}
		}
	}

	unsigned int chipid = CV84X6;
	ret = bm_get_chipid(handle, &chipid);
	if(ret != BM_SUCCESS) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "VPSS get chipid error! \n");
		return ret;
	}

	for (i = 0; i < frame_number; i++) {
		in_need_copy[i] = is_need_width_align_input(input[i], chipid);
		if (in_need_copy[i]) {
			int src_stride[3];
			int align_stride[3];
			bm_image_get_stride(input[i], src_stride);
			for (int m = 0; m < input[i].image_private->plane_num; m++) {
				if ((m == 0) && (!(input[i].image_format == FORMAT_NV12 || input[i].image_format == FORMAT_NV21 ||
						input[i].image_format == FORMAT_NV16 || input[i].image_format == FORMAT_NV61 ||
						input[i].image_format == FORMAT_YUV422_UYVY || input[i].image_format == FORMAT_YUV422_VYUY ||
						input[i].image_format == FORMAT_YUV422_YUYV || input[i].image_format == FORMAT_YUV422_YVYU)))
					align_stride[m] = src_stride[m];
				else {
					align_stride[m] = ALIGN(src_stride[m], 16);
				}
			}
			bm_image_create(handle, input[i].height, input[i].width, input[i].image_format,
				input[i].data_type, in_align + i, align_stride);
			if (bm_image_alloc_dev_mem(in_align[i], BMCV_HEAP1_ID) != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"input align alloc fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
				ret = BM_ERR_NOMEM;
				goto fail;
			}
			ret = bmcv_width_align(handle, input[i], in_align[i]);
			if (ret != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"bmcv_width_align in fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
				goto fail;
			}
		} else
			in_align[i] = input[i];
	}

	ret = check_bm_vpss_param(frame_number, in_align, out_align, input_crop_rect, padding_attr,
		algorithm, &csc_type, matrix, border_param, &csc_cfg);
	if (ret != BM_SUCCESS) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "bm_vpss error parameters found,%s: %s: %d\n",
			filename(__FILE__), __func__, __LINE__);
		goto fail;
	}

	csc_cfg.flip_mode = flip_mode;

	ret = bm_vpss_asic_tile(handle, frame_number, in_align, out_align, input_crop_rect, padding_attr,
		algorithm, &csc_cfg, convert_to_attr, border_param, coverex_param, gop_attr, circle_attr);
	if (ret != BM_SUCCESS)
		goto fail;

	for (i = 0; i < frame_number; i++) {
		if (out_need_copy[i]) {
			ret = bmcv_width_align(handle, out_align[i], output[i]);
			if (ret != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"bmcv_width_align out fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
				goto fail;
			}
		}
	}

	for (i = 0; i < frame_number; i++) {
		if (in_need_copy[i])
			bm_image_destroy(in_align + i);
		if (out_need_copy[i])
			bm_image_destroy(out_align + i);
		if (out_need_create[i] && !out_need_copy[i]) {
			bm_image_detach(output[i]);
			memcpy(output[i].image_private, out_align[i].image_private,
				sizeof(struct bm_image_private));
			free(out_align[i].image_private);
		}
	}
	return ret;

fail:
	for (i = 0; i < frame_number; i++) {
		if (in_need_copy[i])
			bm_image_destroy(in_align + i);
		if (out_need_alloc[i])
			bm_image_detach(out_align[i]);
		if (out_need_create[i])
			bm_image_destroy(out_align + i);
	}
	return ret;
}

#ifdef MEDIA_V3
/* CV84X6 FBD two-pass decompress writes a full-size I420 frame (pass1 fills
 * the 3 planes, pass2 appends the rest of luma); scratch must be full source size. */
static bm_status_t cv84x6_fbd_decompress(bm_handle_t handle, bm_image *cmp, bm_image *lin)
{
	int w = cmp->width, h = cmp->height;
	int chroma_pitch = ALIGN(w / 2, 16);
	int stride[3];
	bm_status_t ret;

	/* pass2 walks the luma as w/2-wide rows, so two of them only rejoin into one
	 * real row when w/2 needs no padding to reach the 16 byte pitch alignment. */
	if (w & 0x1f) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"fbd width(%d) must be 32 aligned %s: %s: %d\n",
			w, filename(__FILE__), __func__, __LINE__);
		return BM_ERR_PARAM;
	}

	stride[0] = chroma_pitch * 2;
	stride[1] = chroma_pitch;
	stride[2] = chroma_pitch;

	ret = bm_image_create(handle, h, w, FORMAT_YUV420P, DATA_TYPE_EXT_1N_BYTE, lin, stride);
	if (ret != BM_SUCCESS) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"fbd scratch create fail %s: %s: %d\n", filename(__FILE__), __func__, __LINE__);
		return ret;
	}
	if (bm_image_alloc_dev_mem(*lin, BMCV_HEAP1_ID) != BM_SUCCESS) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"fbd scratch dev alloc fail %s: %s: %d\n", filename(__FILE__), __func__, __LINE__);
		bm_image_destroy(lin);
		return BM_ERR_NOMEM;
	}

	/* full size, no crop, no padding, no CSC: the only shape the two-pass handles */
	ret = bm_vpss_multi_parameter_processing_inner(handle, 1, cmp, lin, NULL, NULL,
		BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
	if (ret != BM_SUCCESS)
		bm_image_destroy(lin);

	return ret;
}

/* Expand every compressed input into lin[] and point vpss_in at it; leave
 * vpss_in alone when nothing to do. created[] slots are caller-owned on failure. */
static bm_status_t cv84x6_fbd_prepass(bm_handle_t handle, int frame_number, bm_image *input,
	bm_image *lin, int *created, bm_image **vpss_in)
{
	unsigned int chipid = BM1688;
	bm_status_t ret;
	int i, cmp_num = 0;

	if (bm_get_chipid(handle, &chipid) != BM_SUCCESS || chipid != CV84X6)
		return BM_SUCCESS;

	for (i = 0; i < frame_number; i++)
		if (input[i].image_format == FORMAT_COMPRESSED)
			cmp_num++;
	if (cmp_num == 0)
		return BM_SUCCESS;

	for (i = 0; i < frame_number; i++) {
		if (input[i].image_format != FORMAT_COMPRESSED) {
			lin[i] = input[i];
			continue;
		}
		ret = cv84x6_fbd_decompress(handle, &input[i], &lin[i]);
		if (ret != BM_SUCCESS)
			return ret;
		created[i] = 1;
	}

	*vpss_in = lin;
	return BM_SUCCESS;
}

/* CV84X6 FBD two-pass writes a full-size I420 frame straight into the channel
 * output addr; a 1:1 YUV420P copy with no crop/pad/CSC/flip needs no scratch. */
static bool cv84x6_fbd_stride_match(bm_image *img)
{
	int w = img->width;
	int chroma_pitch = ALIGN(w / 2, 16);
	int stride[3];

	if (bm_image_get_stride(*img, stride) != BM_SUCCESS)
		return false;
	return stride[0] == chroma_pitch * 2 &&
	       stride[1] == chroma_pitch &&
	       stride[2] == chroma_pitch;
}

static bool cv84x6_fbd_passthrough_check(bm_handle_t handle, int frame_number,
	bm_image *input, bm_image *output, bmcv_rect_t *input_crop_rect,
	bmcv_padding_attr_t *padding_attr, csc_type_t csc_type, csc_matrix_t *matrix,
	bmcv_convert_to_attr *convert_to_attr, bmcv_border *border_param,
	coverex_cfg *coverex_param, bmcv_rgn_cfg *gop_attr, bmcv_flip_mode flip_mode,
	bmcv_circle_cfg *circle_attr)
{
	unsigned int chipid = BM1688;
	int i;

	if (bm_get_chipid(handle, &chipid) != BM_SUCCESS || chipid != CV84X6)
		return false;

	/* no optional post-processing may be requested */
	if (padding_attr || matrix || convert_to_attr || border_param ||
	    coverex_param || gop_attr || circle_attr)
		return false;
	if (csc_type != CSC_MAX_ENUM)
		return false;
	if (flip_mode != NO_FLIP)
		return false;

	for (i = 0; i < frame_number; i++) {
		if (input[i].image_format != FORMAT_COMPRESSED)
			return false;
		if (output[i].image_format != FORMAT_YUV420P)
			return false;
		if (output[i].width != input[i].width ||
		    output[i].height != input[i].height)
			return false;
		if (!cv84x6_fbd_stride_match(&output[i]))
			return false;
		if (input_crop_rect) {
			bmcv_rect_t *r = &input_crop_rect[i];
			if (r->start_x != 0 || r->start_y != 0 ||
			    r->crop_w != input[i].width || r->crop_h != input[i].height)
				return false;
		}
	}
	return true;
}
#endif

bm_status_t bm_vpss_multi_parameter_processing(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            input_crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_border*            border_param,
	coverex_cfg*          	coverex_param,
	bmcv_rgn_cfg*          	gop_attr,
	bmcv_flip_mode          flip_mode,
	bmcv_circle_cfg*        circle_attr)
{
#ifdef MEDIA_V3
	bm_image pass1_out[frame_number];
	bm_image rgb_hit[frame_number], out_hit[frame_number];
	bm_image fbd_lin[frame_number];
	int fbd_created[frame_number];
	int hit_idx[frame_number];
	bm_status_t ret = BM_SUCCESS;
	bm_image *vpss_in = input;
	int hit = 0, i;

	/* CV84X6 FBD two-pass already writes a 1:1 I420 frame into the output addr;
	 * with nothing else requested, skip the scratch + second VPSS pass. */
	if (cv84x6_fbd_passthrough_check(handle, frame_number, input, output,
			input_crop_rect, padding_attr, csc_type, matrix, convert_to_attr,
			border_param, coverex_param, gop_attr, flip_mode, circle_attr)) {
		return bm_vpss_multi_parameter_processing_inner(handle, frame_number, input, output,
			input_crop_rect, padding_attr, algorithm, csc_type, matrix, convert_to_attr,
			border_param, coverex_param, gop_attr, flip_mode, circle_attr);
	}

	/* CV84X6 cannot scale straight out of a compressed frame, so turn any such
	 * input into a linear one before the rest of the pipeline looks at it. */
	memset(fbd_created, 0, sizeof(fbd_created));
	ret = cv84x6_fbd_prepass(handle, frame_number, input, fbd_lin, fbd_created, &vpss_in);
	if (ret != BM_SUCCESS)
		goto fbd_out;

	if (flip_mode == HORIZONTAL_FLIP || flip_mode == ROTATE_180) {
		memset(rgb_hit, 0, sizeof(rgb_hit));
		for (i = 0; i < frame_number; i++) {
			if (output[i].image_format == FORMAT_NV12 ||
				output[i].image_format == FORMAT_NV21) {
				hit_idx[hit] = i;
				out_hit[hit] = output[i];
				hit++;
			} else
				pass1_out[i] = output[i];
		}
	}

	if (hit == 0) {
		ret = bm_vpss_multi_parameter_processing_inner(handle, frame_number, vpss_in, output,
			input_crop_rect, padding_attr, algorithm, csc_type, matrix, convert_to_attr,
			border_param, coverex_param, gop_attr, flip_mode, circle_attr);
		goto fbd_out;
	}

	for (i = 0; i < hit; i++) {
		ret = bm_image_create(handle, out_hit[i].height, out_hit[i].width,
			FORMAT_RGB_PLANAR, DATA_TYPE_EXT_1N_BYTE, &rgb_hit[i], NULL);
		if (ret != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"rgb scratch create fail %s: %s: %d\n", filename(__FILE__), __func__, __LINE__);
			goto fail;
		}
		if (bm_image_alloc_dev_mem(rgb_hit[i], BMCV_HEAP1_ID) != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
				"rgb scratch dev alloc fail %s: %s: %d\n", filename(__FILE__), __func__, __LINE__);
			ret = BM_ERR_NOMEM;
			goto fail;
		}
		/* assign into pass1_out only after create, otherwise the copy is an empty shell */
		pass1_out[hit_idx[i]] = rgb_hit[i];
	}

	/* pass 1: original params + flip; hit frames land in the RGB scratch, the rest in their own output */
	ret = bm_vpss_multi_parameter_processing_inner(handle, frame_number, vpss_in, pass1_out,
		input_crop_rect, padding_attr, algorithm, csc_type, matrix, convert_to_attr,
		border_param, coverex_param, gop_attr, flip_mode, circle_attr);
	if (ret != BM_SUCCESS)
		goto fail;

	/* pass 2: RGB -> NV12/NV21, plain CSC, no flip, so it never re-enters this wrapper */
	ret = bm_vpss_multi_parameter_processing_inner(handle, hit, rgb_hit, out_hit,
		NULL, NULL, algorithm, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);

fail:
	/* rgb_hit is memset, so destroying slots that were never created is safe */
	for (i = 0; i < hit; i++)
		bm_image_destroy(&rgb_hit[i]);
fbd_out:
	for (i = 0; i < frame_number; i++)
		if (fbd_created[i])
			bm_image_destroy(&fbd_lin[i]);
	return ret;
#else
	return bm_vpss_multi_parameter_processing_inner(handle, frame_number, input, output,
		input_crop_rect, padding_attr, algorithm, csc_type, matrix, convert_to_attr,
		border_param, coverex_param, gop_attr, flip_mode, circle_attr);
#endif
}

bm_status_t check_bm_vpss_convert_to_param(bm_image* input, bm_image* output, int input_num)
{
	for (int i = 0; i < input_num; i++) {
		if ((input[0].image_format != input[i].image_format) ||
			(output[0].image_format != output[i].image_format)) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
					"input and output different formats not supported, %s: %s: %d\n",
					filename(__FILE__), __func__, __LINE__);
				return BM_ERR_DATA;
		}
	}
	return BM_SUCCESS;
}

/*ax+b*/
bm_status_t bm_vpss_convert_to(
	bm_handle_t          handle,
	int                  input_num,
	bmcv_convert_to_attr convert_to_attr,
	bm_image *           input,
	bm_image *           output)
{
	bm_status_t ret = BM_SUCCESS;

	ret = simple_check_bm_vpss_input_param(handle, input, input_num);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_continuity(input_num, input);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_continuity(input_num, output);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_convert_to_param(input, output, input_num);
	if (ret != BM_SUCCESS)
		return ret;

	if (input->image_format == FORMAT_BGR_PLANAR ||
	    input->image_format == FORMAT_BGRP_SEPARATE) {
		float exc = convert_to_attr.alpha_0;
		convert_to_attr.alpha_0 = convert_to_attr.alpha_2;
		convert_to_attr.alpha_2 = exc;
		exc = convert_to_attr.beta_0;
		convert_to_attr.beta_0 = convert_to_attr.beta_2;
		convert_to_attr.beta_2 = exc;
	}

	csc_type_t csc = CSC_MAX_ENUM;
	if (input->image_format == FORMAT_GRAY && output->image_format == FORMAT_GRAY)
		csc = CSC_YUV2YUV;

	ret = bm_vpss_multi_parameter_processing(handle, input_num, input, output, NULL, NULL,
		BMCV_INTER_LINEAR, csc, NULL, &convert_to_attr, NULL, NULL, NULL, NO_FLIP, NULL);

	return ret;
}

bm_status_t bm_vpss_multi_input_multi_output(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image*               output,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix)
{
	bm_status_t ret = BM_SUCCESS;

	ret = bm_vpss_multi_parameter_processing(handle, frame_number, input, output, crop_rect,
		padding_attr, algorithm, csc_type, matrix, NULL, NULL, NULL, NULL, NO_FLIP, NULL);

	return ret;

}

bm_status_t bm_vpss_single_input_multi_output(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image                input,
	bm_image*               output,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix)
{
	int i;
	bm_status_t ret = BM_SUCCESS;

	ret = check_bm_vpss_continuity(frame_number, output);
	if (ret != BM_SUCCESS)
		return ret;

	bm_image *input_inner = (bm_image *)malloc(sizeof(bm_image) * frame_number);

	for (i = 0; i< frame_number; i++) {
		input_inner[i] = input;
	}

	ret = bm_vpss_multi_input_multi_output(
		handle, frame_number, input_inner, output, crop_rect, padding_attr, algorithm, csc_type, matrix);

	free(input_inner);
	return ret;
}

bm_status_t bm_vpss_multi_input_single_output(
	bm_handle_t             handle,
	int                     frame_number,
	bm_image*               input,
	bm_image                output,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix)
{
	int i;
	bm_status_t ret = BM_SUCCESS;
	ret = check_bm_vpss_continuity( frame_number, input);
	if (ret != BM_SUCCESS)
		return ret;

	bm_image *output_inner = (bm_image *)malloc(sizeof(bm_image) * frame_number);

	for (i = 0; i< frame_number; i++) {
		output_inner[i] = output;
	}

	ret = bm_vpss_multi_input_multi_output(
		handle, frame_number, input, output_inner, crop_rect, padding_attr, algorithm, csc_type, matrix);

	free(output_inner);

	return ret;
}

bm_status_t bm_vpss_csc_matrix_convert(
	bm_handle_t           handle,
	int                   output_num,
	bm_image              input,
	bm_image*             output,
	csc_type_t            csc,
	csc_matrix_t*         matrix,
	bmcv_resize_algorithm algorithm,
	bmcv_rect_t *         crop_rect)
{
	bm_status_t ret = BM_SUCCESS;

	ret = simple_check_bm_vpss_input_param(handle, output, output_num);
	if (ret != BM_SUCCESS)
		return ret;

	ret = bm_vpss_single_input_multi_output(
		handle, output_num, input, output, crop_rect, NULL, algorithm, csc, matrix);

	return ret;
}

bm_status_t bm_vpss_convert_internal(
	bm_handle_t             handle,
	int                     output_num,
	bm_image                input,
	bm_image*               output,
	bmcv_rect_t*            crop_rect_,
	bmcv_resize_algorithm   algorithm,
	csc_matrix_t *          matrix)
{
	bm_status_t ret = BM_SUCCESS;
	csc_type_t csc_type = CSC_MAX_ENUM;

	ret = bm_vpss_csc_matrix_convert(
		handle, output_num, input, output, csc_type, matrix, algorithm, crop_rect_);

	return ret;
}

bm_status_t bm_vpss_basic(
	bm_handle_t             handle,
	int                     in_img_num,
	bm_image*               input,
	bm_image*               output,
	int*                    crop_num_vec,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix)
{

	int out_img_num = 0, i = 0, j = 0;
	bm_image *input_inner;
	int out_idx = 0;
	bm_status_t ret = BM_SUCCESS;

	ret = simple_check_bm_vpss_input_param(handle, input, in_img_num);
	if (ret != BM_SUCCESS) {
		return ret;
	}

	if (crop_rect == NULL) {
		if (crop_num_vec != NULL) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
				"crop_num_vec should be NULL err %s: %s: %d\n", __FILE__, __func__, __LINE__);
			return BM_ERR_PARAM;
		}

		out_img_num = in_img_num;
		input_inner = input;

	} else {
		if (crop_num_vec == NULL) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
				"crop_num_vec should not be NULL err %s: %s: %d\n", __FILE__, __func__, __LINE__);
			return BM_ERR_PARAM;
		}

		for (i = 0; i < in_img_num; i++) {
			out_img_num += crop_num_vec[i];
		}
		input_inner = (bm_image *)malloc(sizeof(bm_image) * out_img_num);

		for (i = 0; i < in_img_num; i++) {
			for (j = 0; j < crop_num_vec[i]; j++) {
				input_inner[out_idx + j]= input[i];
			}
			out_idx += crop_num_vec[i];
		}
	}

	ret = check_bm_vpss_continuity( in_img_num, input);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_continuity( out_img_num, output);
	if (ret != BM_SUCCESS)
		return ret;

	ret = bm_vpss_multi_input_multi_output(
		handle, out_img_num, input_inner, output, crop_rect, padding_attr, algorithm, csc_type, matrix);

	if (crop_rect != NULL)
		free(input_inner);
	return ret;
}

bm_status_t bm_vpss_storage_convert(
	bm_handle_t      handle,
	int              image_num,
	bm_image*        input_,
	bm_image*        output_,
	csc_type_t       csc_type)
{
	bm_status_t ret = BM_SUCCESS;

	ret = bm_vpss_multi_input_multi_output(
		handle, image_num, input_, output_, NULL, NULL, BMCV_INTER_LINEAR, csc_type, NULL);

	return ret;
}

bm_status_t bm_vpss_cvt_padding(
	bm_handle_t             handle,
	int                     output_num,
	bm_image                input,
	bm_image*               output,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_rect_t*            crop_rect,
	bmcv_resize_algorithm   algorithm,
	csc_matrix_t*           matrix)
{
	bm_status_t ret = BM_SUCCESS;
	csc_type_t csc_type = CSC_MAX_ENUM;

	ret = simple_check_bm_vpss_input_param(handle, output, output_num);
	if (ret != BM_SUCCESS)
		return ret;

	if (padding_attr == NULL) {
			bmlib_log("VPSS_PADDING", BMLIB_LOG_ERROR, "vpp padding info is nullptr");
			return BM_ERR_PARAM;
	}

	ret = bm_vpss_single_input_multi_output(
		handle, output_num, input, output, crop_rect, padding_attr, algorithm, csc_type, matrix);

	return ret;
}

bm_status_t bm_vpss_quick_drawrect(
	bm_handle_t          handle,
	bm_image             image,
	bmcv_rect_t          rects,
	int                  line_width,
	unsigned char        r,
	unsigned char        g,
	unsigned char        b)
{
	bm_status_t ret = BM_SUCCESS;
	bmcv_border border_cfg;
	border_cfg.border_num = 1;
	border_cfg.border_cfg[0].rect_border_enable = true;
	border_cfg.border_cfg[0].st_x = 0;
	border_cfg.border_cfg[0].st_y = 0;
	border_cfg.border_cfg[0].width = rects.crop_w;
	border_cfg.border_cfg[0].height = rects.crop_h;
	border_cfg.border_cfg[0].color = ((r << 16) | (g << 8) | b);
	border_cfg.border_cfg[0].thickness = line_width;

	if (rects.start_x >= image.width || rects.start_y >= image.height) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"drawrect rects.stx(%d), sty(%d), image_w(%d), h(%d) out range %s: %s: %d\n",
			rects.start_x, rects.start_y, image.width, image.height, __FILE__, __func__, __LINE__);
		return BM_ERR_PARAM;
	}
	if (++rects.crop_w + rects.start_x > image.width)
		rects.crop_w = image.width - rects.start_x;
	if (++rects.crop_h + rects.start_y > image.height)
		rects.crop_h = image.height - rects.start_y;

	bmcv_padding_attr_t padding_attr = {
		.if_memset = 0,
		.dst_crop_stx = rects.start_x,
		.dst_crop_sty = rects.start_y,
		.dst_crop_w = rects.crop_w,
		.dst_crop_h = rects.crop_h};
	ret = bm_vpss_multi_parameter_processing(
		handle, 1, &image, &image, &rects, &padding_attr, BMCV_INTER_LINEAR,
		CSC_MAX_ENUM, NULL, NULL, &border_cfg, NULL, NULL, NO_FLIP, NULL);
	return ret;
}

bm_status_t bm_vpss_draw_rectangle(
	bm_handle_t   handle,
	bm_image      image,
	int           rect_num,
	bmcv_rect_t * rects,
	int           line_width,
	unsigned char r,
	unsigned char g,
	unsigned char b)
{
	bm_status_t ret = BM_SUCCESS;
	bmcv_border border_cfg;

	if (rect_num == 1) {
		ret = bm_vpss_quick_drawrect(handle, image, rects[0], line_width, r, g, b);
		return ret;
	}
	int draw_num = (rect_num - 1) / 4 + 1;
	for (int j = 0; j < draw_num; j++) {
		memset(&border_cfg, 0, sizeof(border_cfg));
		border_cfg.border_num = (j == (draw_num - 1)) ? (rect_num - j * 4) : 4;
		for (int k = 0; k < border_cfg.border_num; k++) {
			int draw_idx = ((j << 2) + k);
			border_cfg.border_cfg[k].rect_border_enable = 1;
			border_cfg.border_cfg[k].st_x = rects[draw_idx].start_x;
			border_cfg.border_cfg[k].st_y = rects[draw_idx].start_y;
			border_cfg.border_cfg[k].width = rects[draw_idx].crop_w;
			border_cfg.border_cfg[k].height = rects[draw_idx].crop_h;
			border_cfg.border_cfg[k].color = ((r << 16) | (g << 8) | b);
			border_cfg.border_cfg[k].thickness = line_width;
		}
		ret = bm_vpss_multi_parameter_processing(handle, 1, &image, &image,
			NULL, NULL, BMCV_INTER_LINEAR, CSC_MAX_ENUM, NULL, NULL, &border_cfg,
			NULL, NULL, NO_FLIP, NULL);
		if (ret != BM_SUCCESS)
			break;
	}
	return ret;
}

bm_status_t bm_vpss_csc_convert_to(
	bm_handle_t             handle,
	int                     img_num,
	bm_image*               input,
	bm_image*               output,
	int*                    crop_num_vec,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	csc_matrix_t*           matrix,
	bmcv_convert_to_attr*   convert_to_attr_)
{

	int out_crop_num = 0, i = 0, j = 0;
	bm_image *input_inner, *output_inner;
	int out_idx = 0;
	bm_status_t ret = BM_SUCCESS;

	ret = simple_check_bm_vpss_input_param(handle, input, img_num);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_continuity(img_num, input);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_bm_vpss_continuity(out_crop_num, output);
	if (ret != BM_SUCCESS)
		return ret;

	if (crop_rect == NULL) {
		if (crop_num_vec != NULL) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
				"crop_num_vec should be NULL err %s: %s: %d\n", __FILE__, __func__, __LINE__);
			return BM_ERR_PARAM;
		}

		out_crop_num = img_num;
	} else {
		if (crop_num_vec == NULL) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
				"crop_num_vec should not be NULL err %s: %s: %d\n", __FILE__, __func__, __LINE__);
			return BM_ERR_PARAM;
		}
		for (i = 0; i < img_num; i++) {
			out_crop_num += crop_num_vec[i];
		}
	}

	if (crop_rect != NULL) {
		input_inner = (bm_image *)malloc(sizeof(bm_image) * out_crop_num);
		output_inner = (bm_image *)malloc(sizeof(bm_image) * out_crop_num);

		for (i = 0; i < img_num; i++) {
			for (j = 0; j < crop_num_vec[i]; j++) {
					input_inner[out_idx + j]= input[i];
					output_inner[out_idx + j]= output[out_idx + j];
			}
			out_idx += crop_num_vec[i];
		}
	} else {
		input_inner = input;
		output_inner = output;
	}

	ret = bm_vpss_multi_parameter_processing(handle, out_crop_num, input_inner, output_inner,
		crop_rect, padding_attr, algorithm, csc_type, matrix, convert_to_attr_, NULL, NULL, NULL, NO_FLIP, NULL);

	if (crop_rect != NULL) {
		free(input_inner);
		free(output_inner);
	}
	return ret;
}

bm_status_t bm_vpss_copy_to(
	bm_handle_t         handle,
	bmcv_copy_to_atrr_t copy_to_attr,
	bm_image            input,
	bm_image            output)
{
	bm_status_t ret = BM_SUCCESS;

	bmcv_padding_attr_t padding_attr;

	padding_attr.dst_crop_stx = copy_to_attr.start_x;
	padding_attr.dst_crop_sty = copy_to_attr.start_y;
	padding_attr.dst_crop_w   = input.width;
	padding_attr.dst_crop_h   = input.height;
	padding_attr.padding_r = copy_to_attr.padding_r;
	padding_attr.padding_g = copy_to_attr.padding_g;
	padding_attr.padding_b = copy_to_attr.padding_b;
	padding_attr.if_memset = copy_to_attr.if_padding;

	ret = bm_vpss_cvt_padding(handle, 1, input, &output, &padding_attr, NULL, BMCV_INTER_LINEAR, NULL);

	return ret;
}

static void* stitch_thread(void* arg)
{
	stitch_ctx *ctx = (stitch_ctx*)arg;
	ctx->ret = bm_vpss_multi_input_single_output(ctx->handle, 1, &ctx->input, ctx->output, &ctx->src_crop_rect,
		&ctx->padding_attr, ctx->algorithm, CSC_MAX_ENUM, NULL);
	if (ctx->ret)
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
			"stitch_thread idx(%d) err\n", ctx->idx);
	return 0;
}

int rectangles_overlap(bmcv_rect_t r1, bmcv_rect_t r2)
{
	// check if there is no overlap
	if ((r1.start_x >= r2.start_x + r2.crop_w) ||
		r1.start_x + r1.crop_w <= r2.start_x ||
		r1.start_y >= r2.start_y + r2.crop_h ||
		r1.start_y + r1.crop_h <= r2.start_y) {
		return BM_SUCCESS; // no overlap
	}
	return BM_ERR_PARAM; // overlap
}

// determine if multiple rectangles overlap
int check_stitch_any_overlap(int count, bmcv_rect_t *rectangles)
{
	for (int i = 0; i < count; i++) {
		for (int j = i + 1; j < count; j++) {
			if (rectangles_overlap(rectangles[i], rectangles[j])) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, \
					"stitch dst_rect overlap err.\n"
					"idx(%d) stx(%d) sty(%d) w(%d) h(%d)\n"
					"idx(%d) stx(%d) sty(%d) w(%d) h(%d)\n", \
					i, rectangles[i].start_x, rectangles[i].start_y, rectangles[i].crop_w, rectangles[i].crop_h,
					j, rectangles[j].start_x, rectangles[j].start_y, rectangles[j].crop_w, rectangles[j].crop_h);
				return BM_ERR_PARAM; // overlap
			}
		}
	}
	return BM_SUCCESS; // no overlap
}

bm_status_t bm_vpss_stitch(
	bm_handle_t             handle,
	int                     input_num,
	bm_image*               input,
	bm_image                output,
	bmcv_rect_t*            dst_crop_rect,
	bmcv_rect_t*            src_crop_rect,
	bmcv_resize_algorithm   algorithm)
{
	int i;
	bm_status_t ret = BM_SUCCESS;

	ret = simple_check_bm_vpss_input_param(handle, input, input_num);
	if (ret != BM_SUCCESS)
		return ret;

	ret = check_stitch_any_overlap(input_num, dst_crop_rect);
	if (ret != BM_SUCCESS)
		return ret;

	if (dst_crop_rect == NULL) {
		bmlib_log("VPP-STITCH", BMLIB_LOG_ERROR, "dst_crop_rect is nullptr");
		return BM_ERR_PARAM;
	}
	pthread_t pid[input_num];
	stitch_ctx ctx[input_num];
	for (i = 0; i < input_num; i++) {
		bmcv_rect_t org_rect = {0, 0, input[i].width, input[i].height};
		ctx[i].padding_attr.dst_crop_stx = dst_crop_rect[i].start_x;
		ctx[i].padding_attr.dst_crop_sty = dst_crop_rect[i].start_y;
		ctx[i].padding_attr.dst_crop_w   = dst_crop_rect[i].crop_w;
		ctx[i].padding_attr.dst_crop_h   = dst_crop_rect[i].crop_h;
		ctx[i].padding_attr.if_memset = 0;
		ctx[i].idx = i;
		ctx[i].handle = handle;
		ctx[i].input = input[i];
		ctx[i].output = output;
		ctx[i].src_crop_rect = src_crop_rect ? src_crop_rect[i] : org_rect;
		ctx[i].algorithm = algorithm;
		if (pthread_create(
				&pid[i], NULL, stitch_thread, (void *)(ctx + i))) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "create thread failed\n");
			return BM_ERR_PARAM;
		}
	}
	for (int i = 0; i < input_num; i++) {
		ret = pthread_join(pid[i], NULL);
		if (ret != 0) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR, "Thread join failed\n");
			return BM_ERR_PARAM;
		}
	}

	for (int i = 0; i < input_num; i++) {
		ret |= ctx[i].ret;
	}

	return ret;
}

bm_status_t bm_vpss_mosaic_special(
	bm_handle_t          handle,
	int                  mosaic_num,
	bm_image             image,
	bmcv_rect_t *        mosaic_rect)
{
	bm_status_t ret = BM_SUCCESS;
	bm_image * input = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bm_image * output = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bm_image * masaic_pad = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bm_image * masaic_narrow = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bmcv_padding_attr_t * padding_pad = (bmcv_padding_attr_t *)malloc(sizeof(bmcv_padding_attr_t) * mosaic_num);
	bmcv_padding_attr_t * padding_enlarge = (bmcv_padding_attr_t *)malloc(sizeof(bmcv_padding_attr_t) * mosaic_num);
	bmcv_rect_t * crop_pad = (bmcv_rect_t *)malloc(sizeof(bmcv_rect_t) * mosaic_num);
	bmcv_rect_t * crop_enlarge = (bmcv_rect_t *)malloc(sizeof(bmcv_rect_t) * mosaic_num);
	for (int i = 0; i < mosaic_num; i++) {
		input[i] = image;
		crop_pad[i].start_x = mosaic_rect[i].start_x;
		crop_pad[i].start_y = mosaic_rect[i].start_y;
		crop_pad[i].crop_w = mosaic_rect[i].crop_w;
		crop_pad[i].crop_h = mosaic_rect[i].crop_h;
		padding_pad[i].dst_crop_stx = 0;
		padding_pad[i].dst_crop_sty = 0;
		padding_pad[i].dst_crop_w = crop_pad[i].crop_w;
		padding_pad[i].dst_crop_h = crop_pad[i].crop_h;
		padding_pad[i].if_memset = 1;
		padding_pad[i].padding_r = 0;
		padding_pad[i].padding_g = 0;
		padding_pad[i].padding_b = 0;
		int masaic_pad_h = mosaic_rect[i].crop_h > 128 ? mosaic_rect[i].crop_h : 128;
		int masaic_pad_w = mosaic_rect[i].crop_w > 128 ? mosaic_rect[i].crop_w : 128;
		bm_image_create(handle, masaic_pad_h, masaic_pad_w, image.image_format,
			image.data_type, &masaic_pad[i], NULL);
		ret = bm_image_alloc_dev_mem(masaic_pad[i], BMCV_HEAP1_ID);
		if (ret != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bm_image alloc dev mem fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
			goto fail2;
		}
	}
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, input, masaic_pad, crop_pad,
			padding_pad, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
	if (ret != BM_SUCCESS)
		goto fail2;
	for (int i = 0; i < mosaic_num; i++) {
		output[i] = image;
		int masaic_narrow_h = masaic_pad[i].height >> 3;
		int masaic_narrow_w = masaic_pad[i].width >> 3;
		bm_image_create(handle, masaic_narrow_h, masaic_narrow_w, image.image_format,
			image.data_type, &masaic_narrow[i], NULL);
		ret = bm_image_alloc_dev_mem(masaic_narrow[i], BMCV_HEAP1_ID);
		if (ret != BM_SUCCESS) {
				bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bm_image alloc dev mem fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
			goto fail1;
		}
		padding_enlarge[i].dst_crop_stx = mosaic_rect[i].start_x;
		padding_enlarge[i].dst_crop_sty = mosaic_rect[i].start_y;
		padding_enlarge[i].dst_crop_w = crop_pad[i].crop_w;
		padding_enlarge[i].dst_crop_h = crop_pad[i].crop_h;
		padding_enlarge[i].if_memset = 0;
		crop_enlarge[i].start_x = 0;
		crop_enlarge[i].start_y = 0;
		crop_enlarge[i].crop_w = crop_pad[i].crop_w;
		crop_enlarge[i].crop_h = crop_pad[i].crop_h;
	}
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, masaic_pad, masaic_narrow, NULL,
			NULL, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
	if (ret != BM_SUCCESS)
		goto fail1;
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, masaic_narrow, masaic_pad, NULL,
			NULL, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
	if (ret != BM_SUCCESS)
		goto fail1;
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, masaic_pad, output, crop_enlarge,
			padding_enlarge, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
fail1:
	for (int i = 0; i < mosaic_num; i++) {
		bm_image_destroy(masaic_narrow + i);
	}
fail2:
	for (int i = 0; i < mosaic_num; i++) {
		bm_image_destroy(masaic_pad + i);
	}
	free(masaic_narrow);
	free(masaic_pad);
	free(padding_pad);
	free(padding_enlarge);
	free(crop_pad);
	free(crop_enlarge);
	free(input);
	free(output);
	return ret;
}

bm_status_t bm_vpss_mosaic_normal(
	bm_handle_t           handle,
	int                   mosaic_num,
	bm_image              input,
	bmcv_rect_t *         mosaic_rect)
{
	bm_status_t ret = BM_SUCCESS;
	bm_image * image = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bm_image * masaic_narrow = (bm_image *)malloc(sizeof(bm_image) * mosaic_num);
	bmcv_rect_t * crop_narrow = (bmcv_rect_t *)malloc(sizeof(bmcv_rect_t) * mosaic_num);
	bmcv_padding_attr_t * padding_enlarge = (bmcv_padding_attr_t *)malloc(sizeof(bmcv_padding_attr_t) * mosaic_num);
	for (int i = 0; i < mosaic_num; i++) {
		image[i] = input;
		crop_narrow[i].start_x = mosaic_rect[i].start_x;
		crop_narrow[i].start_y = mosaic_rect[i].start_y;
		crop_narrow[i].crop_w = mosaic_rect[i].crop_w;
		crop_narrow[i].crop_h = mosaic_rect[i].crop_h;
		padding_enlarge[i].dst_crop_stx = mosaic_rect[i].start_x;
		padding_enlarge[i].dst_crop_sty = mosaic_rect[i].start_y;
		padding_enlarge[i].dst_crop_w = mosaic_rect[i].crop_w;
		padding_enlarge[i].dst_crop_h = mosaic_rect[i].crop_h;
		padding_enlarge[i].if_memset = 0;
		bm_image_create(handle, mosaic_rect[i].crop_h >> 3, mosaic_rect[i].crop_w >> 3, input.image_format,
			input.data_type, &masaic_narrow[i], NULL);
		ret = bm_image_alloc_dev_mem(masaic_narrow[i], BMCV_HEAP1_ID);
		if (ret != BM_SUCCESS) {
			bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"bm_image alloc dev mem fail %s: %s: %d\n", __FILE__, __func__, __LINE__);
			goto fail;
		}
	}
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, image, masaic_narrow, crop_narrow,
		NULL, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
	if (ret != BM_SUCCESS)
		goto fail;
	ret = bm_vpss_multi_parameter_processing(handle, mosaic_num, masaic_narrow, image, NULL,
		padding_enlarge, BMCV_INTER_NEAREST, CSC_MAX_ENUM, NULL, NULL, NULL, NULL, NULL, NO_FLIP, NULL);
fail:
	for (int i = 0; i < mosaic_num; i++)
		bm_image_destroy(masaic_narrow + i);
	free(image);
	free(masaic_narrow);
	free(crop_narrow);
	free(padding_enlarge);
	return ret;
}

bm_status_t bm_vpss_mosaic(
	bm_handle_t          handle,
	int                  mosaic_num,
	bm_image             image,
	bmcv_rect_t *        mosaic_rect)
{
	bm_status_t ret = BM_SUCCESS;
	int normal_num = 0, special_num = 0;
	bmcv_rect_t * normal_masaic = (bmcv_rect_t *)malloc(sizeof(bmcv_rect_t) * mosaic_num);
	bmcv_rect_t * special_masaic = (bmcv_rect_t *)malloc(sizeof(bmcv_rect_t) * mosaic_num);
	for (int i = 0; i < mosaic_num; i++) {
		if (mosaic_rect[i].crop_w < 128 || mosaic_rect[i].crop_h < 128) {
				special_masaic[special_num] = mosaic_rect[i];
				special_num += 1;
		} else {
				normal_masaic[normal_num] = mosaic_rect[i];
				normal_num += 1;
		}
	}
	if (special_num > 0) {
		ret = bm_vpss_mosaic_special(handle, special_num, image, special_masaic);
	}
	if (normal_num > 0) {
		ret = bm_vpss_mosaic_normal(handle, normal_num, image, normal_masaic);
	}
	free(normal_masaic);
	free(special_masaic);
	return ret;
}

bm_status_t bm_vpss_quick_fillrect(
	bm_handle_t          handle,
	bm_image             image,
	bmcv_rect_t          rects,
	unsigned char        r,
	unsigned char        g,
	unsigned char        b)
{
	bm_status_t ret = BM_SUCCESS;
	coverex_cfg coverex;
	coverex.cover_num = 1;
	coverex.coverex_param[0].enable = true;
	coverex.coverex_param[0].color = ((r << 16) | (g << 8) | (b));
	coverex.coverex_param[0].rect.left = 0;
	coverex.coverex_param[0].rect.top = 0;
	coverex.coverex_param[0].rect.width = rects.crop_w;
	coverex.coverex_param[0].rect.height = rects.crop_h;

	if (rects.start_x >= image.width || rects.start_y >= image.height) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"fillrect rects.stx(%d), sty(%d), image_w(%d), h(%d) out range %s: %s: %d\n",
			rects.start_x, rects.start_y, image.width, image.height, __FILE__, __func__, __LINE__);
		return BM_ERR_PARAM;
	}
	if (++rects.crop_w + rects.start_x > image.width)
		rects.crop_w = image.width - rects.start_x;
	if (++rects.crop_h + rects.start_y > image.height)
		rects.crop_h = image.height - rects.start_y;
	bmcv_padding_attr_t padding_attr = {
		.if_memset = 0,
		.dst_crop_stx = rects.start_x,
		.dst_crop_sty = rects.start_y,
		.dst_crop_w = rects.crop_w,
		.dst_crop_h = rects.crop_h};
	ret = bm_vpss_multi_parameter_processing(
		handle, 1, &image, &image, &rects, &padding_attr, BMCV_INTER_LINEAR,
		CSC_MAX_ENUM, NULL, NULL, NULL, &coverex, NULL, NO_FLIP, NULL);
	return ret;
}

bm_status_t bm_vpss_fill_rectangle(
	bm_handle_t          handle,
	bm_image *           image,
	int                  rect_num,
	bmcv_rect_t *        rects,
	unsigned char        r,
	unsigned char        g,
	unsigned char        b)
{
	bm_status_t ret = BM_SUCCESS;
	coverex_cfg coverex;
	ret = simple_check_bm_vpss_input_param(handle, image, 1);
	if (ret != BM_SUCCESS)
		return ret;
	if (rect_num == 1) {
		ret = bm_vpss_quick_fillrect(handle, image[0], rects[0], r, g, b);
		return ret;
	}
	int execution_num = ((rect_num - 1) >> 2) + 1, end_cover_num = (rect_num % 4);
	for (int i = 0; i < execution_num; i++) {
		memset(&coverex, 0, sizeof(coverex));
		coverex.cover_num = (i == (execution_num - 1)) ? end_cover_num : 4;
		for (int j = 0; j < coverex.cover_num; j++) {
			int fill_idx = (i << 2) + j;
			coverex.coverex_param[j].enable = true;
			coverex.coverex_param[j].color = ((r << 16) | (g << 8) | (b));
			coverex.coverex_param[j].rect.left = rects[fill_idx].start_x;
			coverex.coverex_param[j].rect.top = rects[fill_idx].start_y;
			coverex.coverex_param[j].rect.width = rects[fill_idx].crop_w;
			coverex.coverex_param[j].rect.height = rects[fill_idx].crop_h;
		}
		ret = bm_vpss_multi_parameter_processing(
			handle, 1, image, image, NULL, NULL, BMCV_INTER_LINEAR, CSC_MAX_ENUM,
			NULL, NULL, NULL, &coverex, NULL, NO_FLIP, NULL);
		if (ret != BM_SUCCESS)
			break;
	}
	return ret;
}

bm_status_t bm_vpss_quick_overlay(
	bm_handle_t          handle,
	bm_image             image,
	bmcv_rect_t          rects,
	bm_image             overlay_image)
{
	bm_status_t ret = BM_SUCCESS;
	struct rgn_param gop_cfg;
	bmcv_rgn_cfg gop_attr;

	if (!is_full_image(image.image_format)) {
		rects.start_x = rects.start_x & (~0x1);
		rects.start_y = rects.start_y & (~0x1);
	}
	rects.crop_w = overlay_image.width;
	rects.crop_h = overlay_image.height;
	if (rects.start_x >= image.width || rects.start_y >= image.height) {
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
			"overlay rects.stx(%d), sty(%d), image_w(%d), h(%d) out range %s: %s: %d\n",
			rects.start_x, rects.start_y, image.width, image.height, __FILE__, __func__, __LINE__);
		return BM_ERR_PARAM;
	}
	if (++rects.crop_w + rects.start_x > image.width)
		rects.crop_w = image.width - rects.start_x;
	if (++rects.crop_h + rects.start_y > image.height)
		rects.crop_h = image.height - rects.start_y;
	switch(overlay_image.image_format) {
		case FORMAT_ARGB_PACKED:
			gop_cfg.fmt = RGN_FMT_ARGB8888;
			break;
		case FORMAT_ARGB4444_PACKED:
			gop_cfg.fmt = RGN_FMT_ARGB4444;
			break;
		case FORMAT_ARGB1555_PACKED:
			gop_cfg.fmt = RGN_FMT_ARGB1555;
			break;
		default:
			printf("image format not supported \n");
			ret = BM_ERR_DATA;
			return ret;
	}
	gop_cfg.phy_addr = overlay_image.image_private->data[0].u.device.device_addr;
	gop_cfg.rect.left = 0;
	gop_cfg.rect.top = 0;
	gop_cfg.rect.width = overlay_image.width;
	gop_cfg.rect.height = overlay_image.height;
	gop_cfg.stride = overlay_image.image_private->memory_layout[0].pitch_stride;
	gop_attr.rgn_num = 1;
	gop_attr.param = &gop_cfg;
	bmcv_padding_attr_t padding_attr = {
		.if_memset = 0,
		.dst_crop_stx = rects.start_x,
		.dst_crop_sty = rects.start_y,
		.dst_crop_w = rects.crop_w,
		.dst_crop_h = rects.crop_h};
	ret = bm_vpss_multi_parameter_processing(
		handle, 1, &image, &image, &rects, &padding_attr, BMCV_INTER_LINEAR,
		CSC_MAX_ENUM, NULL, NULL, NULL, NULL, &gop_attr, NO_FLIP, NULL);
	return ret;
}

bm_status_t bm_vpss_overlay(
	bm_handle_t          handle,
	bm_image             image,
	int                  rect_num,
	bmcv_rect_t *        rects,
	bm_image *           overlay_image)
{
	bm_status_t ret = BM_SUCCESS;
	if (rect_num == 1) {
		ret = bm_vpss_quick_overlay(handle, image, rects[0], overlay_image[0]);
		return ret;
	}
	unsigned char overlay_time = (rect_num + 15) >> 4;
	unsigned char overlay_num = 0;
	bmcv_rgn_cfg gop_attr;
	struct rgn_param *gop_cfg = (struct rgn_param *)malloc(sizeof(struct rgn_param) * rect_num);
	for (int i = 0; i < overlay_time; i++) {
		overlay_num = (i == (overlay_time - 1)) ? (rect_num - (i << 4)) : 16;
		for (int j = 0; j < overlay_num; j++) {
			int idx = ((i << 4) + j);
			switch(overlay_image[idx].image_format) {
				case FORMAT_ARGB_PACKED:
				    gop_cfg[idx].fmt = RGN_FMT_ARGB8888;
					break;
				case FORMAT_ARGB4444_PACKED:
				    gop_cfg[idx].fmt = RGN_FMT_ARGB4444;
					break;
				case FORMAT_ARGB1555_PACKED:
				    gop_cfg[idx].fmt = RGN_FMT_ARGB1555;
					break;
				default:
				    printf("image format not supported \n");
					ret = BM_ERR_DATA;
					break;
			}
			if (ret != BM_SUCCESS) return ret;

			gop_cfg[idx].phy_addr = overlay_image[idx].image_private->data[0].u.device.device_addr;
			gop_cfg[idx].rect.left = rects[idx].start_x;
			gop_cfg[idx].rect.top = rects[idx].start_y;
			gop_cfg[idx].rect.width = overlay_image[idx].width;
			gop_cfg[idx].rect.height = overlay_image[idx].height;
			gop_cfg[idx].stride = overlay_image[idx].image_private->memory_layout[0].pitch_stride;
		}
		gop_attr.rgn_num = overlay_num;
		gop_attr.param = gop_cfg + (i << 4);
		ret = bm_vpss_multi_parameter_processing(
			handle, 1, &image, &image, NULL, NULL, BMCV_INTER_LINEAR, CSC_MAX_ENUM,
			NULL, NULL, NULL, NULL, &gop_attr, NO_FLIP, NULL);
		if (ret != BM_SUCCESS)
			break;
	}
	free(gop_cfg);
	return ret;
}

bm_status_t bm_vpss_flip(
	bm_handle_t          handle,
	bm_image             input,
	bm_image             output,
	bmcv_flip_mode       flip_mode)
{
	bm_status_t ret = BM_SUCCESS;
	ret = bm_vpss_multi_parameter_processing(
		handle, 1, &input, &output, NULL, NULL, BMCV_INTER_LINEAR, CSC_MAX_ENUM,
		NULL, NULL, NULL, NULL, NULL, flip_mode, NULL);
	return ret;
}

bm_status_t bm_vpss_circle(
	bm_handle_t          handle,
	bm_image             image,
	bmcv_cir_mode        cir_mode,
	bmcv_point_t         center,
	int                  radius,
	unsigned char        line_width,
	unsigned char        r,
	unsigned char        g,
	unsigned char        b)
{
	bm_status_t ret = BM_SUCCESS;
	bmcv_circle_cfg cfg;
	bmcv_rect_t input_crop_rect;
	bmcv_padding_atrr_t padding_attr;
	input_crop_rect.start_x = bm_max((center.x - radius), 0);
	if (input_crop_rect.start_x > image.width)
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
		"circle area should be within the original image, center.x(%d), image.w(%d), radius(%d)\n",
		center.x, image.width, radius);

	input_crop_rect.start_y = bm_max((center.y - radius), 0);
	if (input_crop_rect.start_y > image.height)
		bmlib_log(BMCV_LOG_TAG, BMLIB_LOG_ERROR,
		"circle area should be within the original image, center.y(%d), image.h(%d), radius(%d)\n",
		center.y, image.height, radius);

	input_crop_rect.crop_w = radius * 2 + 2;
	input_crop_rect.crop_h = input_crop_rect.crop_w;
	if (input_crop_rect.start_x + input_crop_rect.crop_w > image.width)
		input_crop_rect.crop_w = (image.width - input_crop_rect.start_x);
	if (input_crop_rect.start_y + input_crop_rect.crop_h > image.height)
		input_crop_rect.crop_h = (image.height - input_crop_rect.start_y);

	padding_attr.dst_crop_stx = input_crop_rect.start_x;
	padding_attr.dst_crop_sty = input_crop_rect.start_y;
	padding_attr.dst_crop_w = input_crop_rect.crop_w;
	padding_attr.dst_crop_h = input_crop_rect.crop_h;
	padding_attr.if_memset = 0;

	switch (cir_mode) {
		case CIR_EMPTY: cfg.cfg0.b.mode = 0; break;
		case CIR_SHAPE: cfg.cfg0.b.mode = 2; break;
		default: cfg.cfg0.b.mode = 3; break;
	}

	cfg.cfg0.b.enable = true;
	cfg.cfg0.b.line_width = (line_width > 15) ? 15 : ((line_width < 1) ? 1 : line_width);
	cfg.cfg0.b.value_r = r;
	cfg.cfg0.b.value_g = g;
	cfg.cfg0.b.value_b = b;
	cfg.cfg1.b.center_x = center.x - input_crop_rect.start_x;
	cfg.cfg1.b.center_y = center.y - input_crop_rect.start_y;
	cfg.radius = radius;
	ret = bm_vpss_multi_parameter_processing(
		handle, 1, &image, &image, &input_crop_rect, &padding_attr, BMCV_INTER_LINEAR, CSC_MAX_ENUM,
		NULL, NULL, NULL, NULL, NULL, NO_FLIP, &cfg);
	return ret;
}

bm_status_t bm_vpss_all_func(
	bm_handle_t             handle,
	int                     crop_num,
	bm_image                input,
	bm_image*               output,
	bmcv_rect_t*            crop_rect,
	bmcv_padding_attr_t*    padding_attr,
	bmcv_resize_algorithm   algorithm,
	csc_type_t              csc_type,
	bmcv_flip_mode          flip_mode,
	bmcv_convert_to_attr*   convert_to_attr,
	bmcv_overlay_attr*      overlay_attr,
	bmcv_draw_rect_attr*    draw_rect_attr,
	bmcv_fill_rect_attr*    fill_rect_attr,
	bmcv_circle_attr*       circle_attr)
{
	bm_status_t ret = BM_SUCCESS;
	bmcv_border border_cfg[crop_num];
	coverex_cfg coverex_param[crop_num];
	bmcv_rgn_cfg gop_attr[crop_num];
	bmcv_circle_cfg cir_cfg[crop_num];
	bm_image input_inner[crop_num];

	memset(border_cfg, 0, sizeof(border_cfg) * crop_num);
	if (draw_rect_attr != NULL) {
		for (int i = 0; i < crop_num; i++) {
			if (draw_rect_attr[i].rect_num > 4) {
				printf("draw_rect.rect_num(%d) should less than 4\n", draw_rect_attr[i].rect_num);
				return BM_ERR_PARAM;
			}
			border_cfg[i].border_num = draw_rect_attr[i].rect_num;
			for (int k = 0; k < border_cfg[i].border_num; k++) {
				border_cfg[i].border_cfg[k].rect_border_enable = 1;
				border_cfg[i].border_cfg[k].st_x = draw_rect_attr[i].draw_rect[k].start_x;
				border_cfg[i].border_cfg[k].st_y = draw_rect_attr[i].draw_rect[k].start_y;
				border_cfg[i].border_cfg[k].width = draw_rect_attr[i].draw_rect[k].crop_w;
				border_cfg[i].border_cfg[k].height = draw_rect_attr[i].draw_rect[k].crop_h;
				border_cfg[i].border_cfg[k].color = draw_rect_attr[i].color[k];
				border_cfg[i].border_cfg[k].thickness = draw_rect_attr[i].line_width[k];
			}
		}
	}

	memset(coverex_param, 0, sizeof(coverex_param) * crop_num);
	if (fill_rect_attr != NULL) {
		for (int i = 0; i < crop_num; i++) {
			if (fill_rect_attr[i].rect_num > 4) {
				printf("fill_rect.rect_num(%d) should less than 4\n", fill_rect_attr[i].rect_num);
				return BM_ERR_PARAM;
			}
			coverex_param[i].cover_num = fill_rect_attr[i].rect_num;
			for (int k = 0; k < coverex_param[i].cover_num; k++) {
				coverex_param[i].coverex_param[k].enable = 1;
				coverex_param[i].coverex_param[k].rect.left = fill_rect_attr[i].fill_rect[k].start_x;
				coverex_param[i].coverex_param[k].rect.top = fill_rect_attr[i].fill_rect[k].start_y;
				coverex_param[i].coverex_param[k].rect.width = fill_rect_attr[i].fill_rect[k].crop_w;
				coverex_param[i].coverex_param[k].rect.height = fill_rect_attr[i].fill_rect[k].crop_h;
				coverex_param[i].coverex_param[k].color = fill_rect_attr[i].color[k];
			}
		}
	}

	memset(cir_cfg, 0, sizeof(cir_cfg));
	if (circle_attr != NULL) {
		for (int i = 0; i < crop_num; i++) {
			switch (circle_attr[i].line_width) {
				case CIR_EMPTY: cir_cfg[i].cfg0.b.mode = 0; break;
				case CIR_SHAPE: cir_cfg[i].cfg0.b.mode = 2; break;
				default: cir_cfg[i].cfg0.b.mode = 3; break;
			}
			cir_cfg[i].cfg0.b.enable = true;
			cir_cfg[i].cfg0.b.line_width = (circle_attr[i].line_width > 15) ?
				15 : ((circle_attr[i].line_width < 1) ? 1 : circle_attr[i].line_width);
			cir_cfg[i].cfg0.b.value_r = circle_attr[i].color.r;
			cir_cfg[i].cfg0.b.value_g = circle_attr[i].color.g;
			cir_cfg[i].cfg0.b.value_b = circle_attr[i].color.b;
			cir_cfg[i].cfg1.b.center_x = circle_attr[i].center.x;
			cir_cfg[i].cfg1.b.center_y = circle_attr[i].center.y;
			cir_cfg[i].radius = circle_attr[i].radius;
		}
	}

	memset(gop_attr, 0, sizeof(gop_attr) * crop_num);
	if (overlay_attr != NULL) {
		for (int i = 0; i < crop_num; i++) {
			if (overlay_attr[i].overlay_num > 16) {
				printf("overlay.overlay_num(%d) should less than 16\n", overlay_attr[i].overlay_num);
				return BM_ERR_PARAM;
			}
			gop_attr[i].rgn_num = overlay_attr[i].overlay_num;
			gop_attr[i].param = (struct rgn_param *)malloc(sizeof(struct rgn_param) * gop_attr[i].rgn_num);
			for (int j = 0; j < gop_attr[i].rgn_num; j++) {
				switch(overlay_attr[i].overlay_image[j].image_format) {
					case FORMAT_ARGB_PACKED:
						gop_attr[i].param[j].fmt = RGN_FMT_ARGB8888;
						break;
					case FORMAT_ARGB4444_PACKED:
						gop_attr[i].param[j].fmt = RGN_FMT_ARGB4444;
						break;
					case FORMAT_ARGB1555_PACKED:
						gop_attr[i].param[j].fmt = RGN_FMT_ARGB1555;
						break;
					default:
						printf("image format not supported \n");
						ret = BM_ERR_DATA;
						break;
				}
				if (ret != BM_SUCCESS) goto fail;

				gop_attr[i].param[j].phy_addr =
					overlay_attr[i].overlay_image[j].image_private->data[0].u.device.device_addr;
				gop_attr[i].param[j].rect.left = overlay_attr[i].overlay_info[j].start_x;
				gop_attr[i].param[j].rect.top = overlay_attr[i].overlay_info[j].start_y;
				gop_attr[i].param[j].rect.width = overlay_attr[i].overlay_image[j].width;
				gop_attr[i].param[j].rect.height = overlay_attr[i].overlay_image[j].height;
				gop_attr[i].param[j].stride =
					overlay_attr[i].overlay_image[j].image_private->memory_layout[0].pitch_stride;
			}
		}
	}

	for (int i = 0; i < crop_num; i++)
		input_inner[i] = input;

	ret = bm_vpss_multi_parameter_processing(handle, crop_num, input_inner, output,
		crop_rect, padding_attr, algorithm, csc_type, NULL, convert_to_attr,
		border_cfg, coverex_param, gop_attr, flip_mode, cir_cfg);
fail:
	if (overlay_attr != NULL) {
		for (int i = 0; i < crop_num; i++) {
			if (gop_attr[i].param)
				free(gop_attr[i].param);
		}
	}
	return ret;
}