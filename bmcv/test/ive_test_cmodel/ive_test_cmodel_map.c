#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <pthread.h>
#include <sys/time.h>
#include <time.h>

#include "cvi_ive.h"
#include "cvi_ive_cpu.h"
#include "bmcv_api_ext_c.h"

#define RANDOM_ALIGN 16
#define MAX_RANDOM_WIDTH 3840
#define MAX_RANDOM_HEIGHT 2160
#define QUIET_SWEEP_PROGRESS_STEP_PERCENT 5
#define TIME_COST_US(start, end) (((end).tv_sec - (start).tv_sec) * 1000000L + ((end).tv_usec - (start).tv_usec))

typedef struct {
	int loop_num;
	int width;
	int height;
	int use_real_img;
	int map_mode;
	const char *src_path;
	const char *dst_path;
} ive_map_thread_arg_t;

static int g_quiet = 0;
static bm_handle_t g_bm_handle = NULL;

static int is_null_arg(const char *arg)
{
	return arg && strcasecmp(arg, "NULL") == 0;
}

static void print_usage(const char *prog_name)
{
	printf("usage:\n");
	printf("%s thread_num loop_num use_real_img width height src dst [quiet] [dev_id] [map_mode]\n", prog_name);
	printf("when use_real_img = 1, src must be valid raw Y file (Y plane only), dst is optional.\n");
	printf("map_mode: 0=IVE_MAP_U8 (default), 1=IVE_MAP_S16, 2=IVE_MAP_U16\n");
	printf("example:\n");
	printf("%s\n", prog_name);
	printf("%s 2 10 0 352 288 NULL NULL 0 0 0\n", prog_name);
	printf("%s 1 1 1 352 288 ive_data/00_352x288_y.yuv out/ive_map_res.bin 0 0 0\n", prog_name);
}

static int get_dst_bytes_per_pixel(int map_mode)
{
	if (map_mode == IVE_MAP_U8) {
		return 1;
	}
	if (map_mode == IVE_MAP_S16 || map_mode == IVE_MAP_U16) {
		return 2;
	}
	return -1;
}

static bm_image_data_format_ext get_dst_data_type(int map_mode)
{
	if (map_mode == IVE_MAP_U8) {
		return DATA_TYPE_EXT_1N_BYTE;
	}
	if (map_mode == IVE_MAP_S16) {
		return DATA_TYPE_EXT_S16;
	}
	return DATA_TYPE_EXT_U16;
}

static int read_file(const char *path, uint8_t *buffer, int width, int height, int stride)
{
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		printf("Unable to open input file %s\n", path);
		return -1;
	}
	for (int y = 0; y < height; ++y) {
		size_t read = fread(buffer + y * stride, 1, width, fp);
		if (read != (size_t)width) {
			printf("Short read on %s (row %d)\n", path, y);
			fclose(fp);
			return -1;
		}
	}
	fclose(fp);
	return 0;
}

static int write_file(const char *path, const uint8_t *buffer, int width, int height, int stride, int pixel_bytes)
{
	FILE *fp = fopen(path, "wb");
	if (!fp) {
		printf("Unable to open output file %s\n", path);
		return -1;
	}
	const int row_bytes = width * pixel_bytes;
	for (int y = 0; y < height; ++y) {
		size_t written = fwrite(buffer + y * stride, 1, row_bytes, fp);
		if (written != (size_t)row_bytes) {
			printf("Short write on %s (row %d)\n", path, y);
			fclose(fp);
			return -1;
		}
	}
	fclose(fp);
	return 0;
}

static int write_real_img_hw_cpu_files(const char *base_path,
								   const uint8_t *dst_hw,
								   const uint8_t *dst_cpu,
								   int width,
								   int height,
								   int stride,
								   int pixel_bytes)
{
	const char *hw_suffix = ".hw";
	const char *cpu_suffix = ".cpu";
	char *hw_path = NULL;
	char *cpu_path = NULL;
	int ret = 0;
	size_t base_len;

	if (!base_path || !dst_hw || !dst_cpu) {
		return -1;
	}

	base_len = strlen(base_path);
	hw_path = (char *)malloc(base_len + strlen(hw_suffix) + 1);
	cpu_path = (char *)malloc(base_len + strlen(cpu_suffix) + 1);
	if (!hw_path || !cpu_path) {
		printf("malloc failed while composing output file paths\n");
		ret = -1;
		goto dump_cleanup;
	}

	memcpy(hw_path, base_path, base_len);
	memcpy(hw_path + base_len, hw_suffix, strlen(hw_suffix) + 1);
	memcpy(cpu_path, base_path, base_len);
	memcpy(cpu_path + base_len, cpu_suffix, strlen(cpu_suffix) + 1);

	if (write_file(hw_path, dst_hw, width, height, stride, pixel_bytes) != 0) {
		printf("failed to write hw output file: %s\n", hw_path);
		ret = -1;
	}
	if (write_file(cpu_path, dst_cpu, width, height, stride, pixel_bytes) != 0) {
		printf("failed to write cpu output file: %s\n", cpu_path);
		ret = -1;
	}

	dump_cleanup:
	free(hw_path);
	free(cpu_path);
	return ret;
}

static void fill_random_u8(uint8_t *buffer, int width, int height, int stride, unsigned int *seed)
{
	for (int y = 0; y < height; ++y) {
		uint8_t *row = buffer + y * stride;
		for (int x = 0; x < width; ++x) {
			row[x] = (uint8_t)(rand_r(seed) & 0xFF);
		}
	}
}

static void fill_fixed_map_table(uint8_t *table, int map_mode)
{
	if (map_mode == IVE_MAP_U8) {
		for (int i = 0; i < 256; ++i) {
			/* Deterministic non-trivial U8 LUT: good for stable regression checks. */
			table[i] = (uint8_t)((i * 13 + 17) & 0xFF);
		}
		return;
	}

	if (map_mode == IVE_MAP_S16) {
		int16_t *table_s16 = (int16_t *)table;
		for (int i = 0; i < 256; ++i) {
			/* Signed ramp centered around 0: easy to validate negative/positive outputs. */
			table_s16[i] = (int16_t)((i - 128) * 128);
		}
		return;
	}

	{
		uint16_t *table_u16 = (uint16_t *)table;
		for (int i = 0; i < 256; ++i) {
			/* Full-range U16 ramp. i*257 maps 0..255 to 0..65535. */
			table_u16[i] = (uint16_t)(i * 257);
		}
	}
}

static void print_map_table_debug(const uint8_t *table, int map_mode)
{
	if (!table) {
		return;
	}

	if (map_mode == IVE_MAP_U8) {
		printf("[MAP_DBG] full LUT U8 (index:value)\n");
		for (int i = 0; i < 256; ++i) {
			if ((i % 16) == 0) {
				printf("[MAP_DBG] %03d-%03d:", i, i + 15);
			}
			printf(" %3u", (unsigned)table[i]);
			if ((i % 16) == 15) {
				printf("\n");
			}
		}
		return;
	}

	if (map_mode == IVE_MAP_S16) {
		const int16_t *m = (const int16_t *)table;
		printf("[MAP_DBG] full LUT S16 (index:value)\n");
		for (int i = 0; i < 256; ++i) {
			if ((i % 8) == 0) {
				printf("[MAP_DBG] %03d-%03d:", i, i + 7);
			}
			printf(" %6d", (int)m[i]);
			if ((i % 8) == 7) {
				printf("\n");
			}
		}
		return;
	}

	{
		const uint16_t *m = (const uint16_t *)table;
		printf("[MAP_DBG] full LUT U16 (index:value)\n");
		for (int i = 0; i < 256; ++i) {
			if ((i % 8) == 0) {
				printf("[MAP_DBG] %03d-%03d:", i, i + 7);
			}
			printf(" %6u", (unsigned)m[i]);
			if ((i % 8) == 7) {
				printf("\n");
			}
		}
	}
}

static int clamp_random_limit(int requested, int absolute_max)
{
	int limit = requested;
	if (limit <= 0 || limit > absolute_max) {
		limit = absolute_max;
	}
	limit = (limit / RANDOM_ALIGN) * RANDOM_ALIGN;
	if (limit < RANDOM_ALIGN) {
		limit = RANDOM_ALIGN;
	}
	return limit;
}

static int random_aligned_side(unsigned int *seed, int requested_max, int absolute_max)
{
	int limit = clamp_random_limit(requested_max, absolute_max);
	int steps = limit / RANDOM_ALIGN;
	int step = (int)(rand_r(seed) % steps);
	return (step + 1) * RANDOM_ALIGN;
}

static int ive_map_hw(const uint8_t *src,
					  uint8_t *dst,
					  int width,
					  int height,
					  int map_mode,
					  const uint8_t *map_table,
					  int map_table_bytes)
{
	if (g_bm_handle == NULL) {
		printf("BM handle is not initialized, cannot run hardware map.\n");
		return -1;
	}

	bm_image src_img;
	bm_image dst_img;
	bm_device_mem_t map_dev;
	bm_status_t status;
	int ret = 0;
	int src_created = 0;
	int dst_created = 0;
	int map_created = 0;

	status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, DATA_TYPE_EXT_1N_BYTE, &src_img, NULL);
	if (status != BM_SUCCESS) {
		printf("bm_image_create src failed, status=%d\n", status);
		return -1;
	}
	src_created = 1;

	status = bm_image_create(g_bm_handle, height, width, FORMAT_GRAY, get_dst_data_type(map_mode), &dst_img, NULL);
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

	status = bm_malloc_device_byte(g_bm_handle, &map_dev, map_table_bytes);
	if (status != BM_SUCCESS) {
		printf("bm_malloc_device map table failed, status=%d\n", status);
		ret = -1;
		goto hw_cleanup;
	}
	map_created = 1;

	status = bm_memcpy_s2d(g_bm_handle, map_dev, (void *)map_table);
	if (status != BM_SUCCESS) {
		printf("bm_memcpy_s2d map table failed, status=%d\n", status);
		ret = -1;
		goto hw_cleanup;
	}

	void *src_planes[1] = { (void *)src };
	status = bm_image_copy_host_to_device(src_img, src_planes);
	if (status != BM_SUCCESS) {
		printf("bm_image_copy_host_to_device src failed, status=%d\n", status);
		ret = -1;
		goto hw_cleanup;
	}

	status = bmcv_ive_map(g_bm_handle, src_img, dst_img, map_dev);
	if (status != BM_SUCCESS) {
		printf("bmcv_ive_map failed, status=%d\n", status);
		ret = -1;
		goto hw_cleanup;
	}

	void *dst_planes[1] = { dst };
	status = bm_image_copy_device_to_host(dst_img, dst_planes);
	if (status != BM_SUCCESS) {
		printf("bm_image_copy_device_to_host dst failed, status=%d\n", status);
		ret = -1;
		goto hw_cleanup;
	}

hw_cleanup:
	if (map_created) {
		bm_free_device(g_bm_handle, map_dev);
	}
	if (dst_created) {
		bm_image_destroy(&dst_img);
	}
	if (src_created) {
		bm_image_destroy(&src_img);
	}
	return ret;
}

static int ive_map_cpu(const uint8_t *src,
					   uint8_t *dst,
					   int width,
					   int height,
					   int map_mode,
					   const uint8_t *map_table)
{
	int dst_stride = width;
	if (map_mode == IVE_MAP_S16 || map_mode == IVE_MAP_U16) {
		/* CVI_CPU_Map uses element stride for 16-bit dst modes. */
		dst_stride = width;
	}

	int32_t ret = CVI_CPU_Map(
		(CVI_U8 *)src, (CVI_U16)width,
		(CVI_U8 *)dst, (CVI_U16)dst_stride,
		(CVI_U8 *)map_table, (IVE_MAP_MODE_E)map_mode,
		(CVI_U16)width, (CVI_U16)height);

	if (ret == CVI_SUCCESS || ret == (int32_t)height) {
		return 0;
	}
	printf("CVI_CPU_Map failed, ret=%d\n", ret);
	return ret;
}

static int cmp_file(const uint8_t *got, const uint8_t *exp, int width, int height, int stride, int pixel_bytes)
{
	const int max_report = g_quiet ? 0 : 32;
	int mismatch_cnt = 0;
	const int row_bytes = width * pixel_bytes;
	for (int y = 0; y < height; ++y) {
		const uint8_t *row_got = got + y * stride;
		const uint8_t *row_exp = exp + y * stride;
		for (int x = 0; x < row_bytes; ++x) {
			if (row_got[x] != row_exp[x]) {
				if (max_report && mismatch_cnt < max_report) {
					printf("cmp error: (y=%d, byte=%d) exp=%u got=%u\n", y, x, row_exp[x], row_got[x]);
				} else if (max_report && mismatch_cnt == max_report) {
					printf("cmp error: too many mismatches, suppressing further logs...\n");
				}
				++mismatch_cnt;
			}
		}
		if (max_report && mismatch_cnt > max_report) {
			break;
		}
	}

	if (mismatch_cnt) {
		if (g_quiet) {
			printf("cmp error: %d mismatches (quiet mode)\n", mismatch_cnt);
		}
		return -1;
	}
	return 0;
}

static int cmp_hw_compat_u8_expand(const uint8_t *src,
							   const uint8_t *got,
							   const uint8_t *map_table,
							   int width,
							   int height,
							   int src_stride,
							   int dst_stride,
							   int map_mode)
{
	const uint8_t *lut_u8 = map_table;
	int mismatch = 0;
	const int max_report = g_quiet ? 0 : 16;

	for (int y = 0; y < height; ++y) {
		const uint8_t *src_row = src + y * src_stride;
		const uint8_t *got_row = got + y * dst_stride;
		for (int x = 0; x < width; ++x) {
			uint16_t exp_u16 = (uint16_t)lut_u8[src_row[x]];
			uint16_t got_u16 = (uint16_t)got_row[2 * x] | ((uint16_t)got_row[2 * x + 1] << 8);
			if (map_mode == IVE_MAP_S16) {
				int16_t exp_s16 = (int16_t)exp_u16;
				int16_t got_s16 = (int16_t)got_u16;
				if (exp_s16 != got_s16) {
					if (max_report && mismatch < max_report) {
						printf("[MAP_DBG] compat mismatch s16 (y=%d,x=%d) exp=%d got=%d src=%u lut=%u\n",
							   y, x, (int)exp_s16, (int)got_s16,
							   (unsigned)src_row[x], (unsigned)lut_u8[src_row[x]]);
					}
					++mismatch;
				}
			} else {
				if (exp_u16 != got_u16) {
					if (max_report && mismatch < max_report) {
						printf("[MAP_DBG] compat mismatch u16 (y=%d,x=%d) exp=%u got=%u src=%u lut=%u\n",
							   y, x, (unsigned)exp_u16, (unsigned)got_u16,
							   (unsigned)src_row[x], (unsigned)lut_u8[src_row[x]]);
					}
					++mismatch;
				}
			}
		}
	}

	if (mismatch == 0) {
		return 0;
	}
	return -1;
}

static int cmp_hw_passthrough_u8_to_16(const uint8_t *src,
							   const uint8_t *got,
							   int width,
							   int height,
							   int src_stride,
							   int dst_stride)
{
	int mismatch = 0;
	const int max_report = g_quiet ? 0 : 16;

	for (int y = 0; y < height; ++y) {
		const uint8_t *src_row = src + y * src_stride;
		const uint8_t *got_row = got + y * dst_stride;
		for (int x = 0; x < width; ++x) {
			uint8_t lo = got_row[2 * x];
			uint8_t hi = got_row[2 * x + 1];
			if (lo != src_row[x] || hi != 0) {
				if (max_report && mismatch < max_report) {
					printf("[MAP_DBG] passthrough mismatch (y=%d,x=%d) exp_lo=%u exp_hi=0 got_lo=%u got_hi=%u\n",
						   y, x, (unsigned)src_row[x], (unsigned)lo, (unsigned)hi);
				}
				++mismatch;
			}
		}
	}

	return mismatch == 0 ? 0 : -1;
}

static void print_hw_u16_layout_stats(const uint8_t *src,
						  const uint8_t *got,
						  int width,
						  int height,
						  int src_stride,
						  int dst_stride)
{
	long total = (long)width * (long)height;
	long lo_eq_src = 0;
	long hi_nonzero = 0;
	long hi_eq_4 = 0;

	if (!src || !got || width <= 0 || height <= 0) {
		return;
	}

	for (int y = 0; y < height; ++y) {
		const uint8_t *src_row = src + y * src_stride;
		const uint8_t *got_row = got + y * dst_stride;
		for (int x = 0; x < width; ++x) {
			uint8_t lo = got_row[2 * x];
			uint8_t hi = got_row[2 * x + 1];
			if (lo == src_row[x]) {
				++lo_eq_src;
			}
			if (hi != 0) {
				++hi_nonzero;
				if (hi == 4) {
					++hi_eq_4;
				}
			}
		}
	}

	if (total > 0) {
		printf("[MAP_DBG] hw16 layout stats: lo==src %ld/%ld (%.2f%%), hi!=0 %ld/%ld (%.2f%%), hi==4 %ld/%ld (%.2f%%)\n",
			   lo_eq_src, total, (double)lo_eq_src * 100.0 / (double)total,
			   hi_nonzero, total, (double)hi_nonzero * 100.0 / (double)total,
			   hi_eq_4, total, (double)hi_eq_4 * 100.0 / (double)total);
	}
}

static int run_ive_map_case(const ive_map_thread_arg_t *cfg,
							int width,
							int height,
							unsigned int *seed)
{
	const int src_stride = width;
	const int pixel_bytes = get_dst_bytes_per_pixel(cfg->map_mode);
	if (pixel_bytes < 0) {
		printf("Invalid map_mode=%d\n", cfg->map_mode);
		return -1;
	}

	const int dst_stride = width * pixel_bytes;
	const int map_table_bytes = 256 * pixel_bytes;
	size_t src_size = (size_t)src_stride * height;
	size_t dst_size = (size_t)dst_stride * height;

	uint8_t *src = (uint8_t *)malloc(src_size);
	uint8_t *dst_hw = (uint8_t *)malloc(dst_size);
	uint8_t *dst_cpu = (uint8_t *)malloc(dst_size);
	uint8_t *map_table = (uint8_t *)malloc((size_t)map_table_bytes);
	if (!src || !dst_hw || !dst_cpu || !map_table) {
		printf("malloc failed, src_size=%zu dst_size=%zu map_table_bytes=%d\n", src_size, dst_size, map_table_bytes);
		free(src);
		free(dst_hw);
		free(dst_cpu);
		free(map_table);
		return -1;
	}

	if (cfg->use_real_img) {
		if (!cfg->src_path) {
			printf("Real image mode requires src path\n");
			free(src);
			free(dst_hw);
			free(dst_cpu);
			free(map_table);
			return -1;
		}
		if (read_file(cfg->src_path, src, width, height, src_stride) != 0) {
			free(src);
			free(dst_hw);
			free(dst_cpu);
			free(map_table);
			return -1;
		}
	} else {
		fill_random_u8(src, width, height, src_stride, seed);
	}

	fill_fixed_map_table(map_table, cfg->map_mode);

	if (!g_quiet) {
		printf("[MAP_DBG] mode=%d src_w=%d src_h=%d src_stride(bytes)=%d dst_stride(bytes)=%d map_bytes=%d\n",
			   cfg->map_mode, width, height, src_stride, dst_stride, map_table_bytes);
		if (cfg->map_mode != IVE_MAP_U8) {
			printf("[MAP_DBG] note: bmcv MAP public macro MAP_TABLE_SIZE is 256; 16-bit mode behavior depends on hw/driver implementation.\n");
		}
		print_map_table_debug(map_table, cfg->map_mode);
	}

	struct timeval t1;
	struct timeval t2;
	gettimeofday(&t1, NULL);
	int ret = ive_map_hw(src, dst_hw, width, height, cfg->map_mode, map_table, map_table_bytes);
	gettimeofday(&t2, NULL);
	if (ret != 0) {
		free(src);
		free(dst_hw);
		free(dst_cpu);
		free(map_table);
		return ret;
	}
	if (!g_quiet) {
		printf("IVE MAP hardware using time = %ld(us)\n", TIME_COST_US(t1, t2));
	}

	gettimeofday(&t1, NULL);
	ret = ive_map_cpu(src, dst_cpu, width, height, cfg->map_mode, map_table);
	gettimeofday(&t2, NULL);
	if (ret != 0) {
		free(src);
		free(dst_hw);
		free(dst_cpu);
		free(map_table);
		return ret;
	}
	if (!g_quiet) {
		printf("IVE MAP cmodel using time = %ld(us)\n", TIME_COST_US(t1, t2));
		if (cfg->map_mode == IVE_MAP_S16 || cfg->map_mode == IVE_MAP_U16) {
			print_hw_u16_layout_stats(src, dst_hw, width, height, src_stride, dst_stride);
			int sample = width < 8 ? width : 8;
			int zero_hi = 0;
			for (int x = 0; x < (width < 64 ? width : 64); ++x) {
				if (dst_hw[2 * x + 1] == 0) {
					++zero_hi;
				}
			}
			printf("[MAP_DBG] first-row hi-byte zero count in first %d pixels: %d\n",
				   (width < 64 ? width : 64), zero_hi);
			if (cfg->map_mode == IVE_MAP_S16) {
				const int16_t *hw16 = (const int16_t *)dst_hw;
				const int16_t *cpu16 = (const int16_t *)dst_cpu;
				printf("[MAP_DBG] row0 first %d s16 hw:", sample);
				for (int i = 0; i < sample; ++i) printf(" %d", (int)hw16[i]);
				printf("\n");
				printf("[MAP_DBG] row0 first %d s16 cpu:", sample);
				for (int i = 0; i < sample; ++i) printf(" %d", (int)cpu16[i]);
				printf("\n");
			} else {
				const uint16_t *hw16 = (const uint16_t *)dst_hw;
				const uint16_t *cpu16 = (const uint16_t *)dst_cpu;
				printf("[MAP_DBG] row0 first %d u16 hw:", sample);
				for (int i = 0; i < sample; ++i) printf(" %u", (unsigned)hw16[i]);
				printf("\n");
				printf("[MAP_DBG] row0 first %d u16 cpu:", sample);
				for (int i = 0; i < sample; ++i) printf(" %u", (unsigned)cpu16[i]);
				printf("\n");
			}
		}
	}

	ret = cmp_file(dst_hw, dst_cpu, width, height, dst_stride, pixel_bytes);
	if (ret == 0) {
		if (!g_quiet) {
			printf("Compare hardware result with IVE cmodel successfully!\n");
		}
		if (cfg->use_real_img && cfg->dst_path) {
			if (write_real_img_hw_cpu_files(cfg->dst_path, dst_hw, dst_cpu,
									width, height, dst_stride, pixel_bytes) == 0 && !g_quiet) {
				printf("[MAP_DBG] wrote output files: %s.hw and %s.cpu\n", cfg->dst_path, cfg->dst_path);
			}
		}
	} else {
		if (!g_quiet) {
			printf("Hardware and IVE results mismatch\n");
			if (cfg->map_mode == IVE_MAP_S16 || cfg->map_mode == IVE_MAP_U16) {
				int compat = cmp_hw_compat_u8_expand(src, dst_hw, map_table,
									 width, height, src_stride, dst_stride, cfg->map_mode);
				if (compat == 0) {
					printf("[MAP_DBG] hw output matches U8 LUT zero-extend compatibility path (not CVI_CPU_Map %s mode).\n",
						   cfg->map_mode == IVE_MAP_S16 ? "S16" : "U16");
				} else {
					int passthrough = cmp_hw_passthrough_u8_to_16(src, dst_hw, width, height, src_stride, dst_stride);
					if (passthrough == 0) {
						printf("[MAP_DBG] hw output matches U8 passthrough-to-16 behavior (lo=src, hi=0), MAP transform likely not applied for mode=%d.\n",
							   cfg->map_mode);
					} else {
						printf("[MAP_DBG] hw output does NOT match CVI_CPU_Map, U8 LUT expansion, or pure passthrough-to-16.\n");
					}
				}
			}
		}
		if (cfg->use_real_img && cfg->dst_path) {
			if (write_real_img_hw_cpu_files(cfg->dst_path, dst_hw, dst_cpu,
									width, height, dst_stride, pixel_bytes) == 0 && !g_quiet) {
				printf("[MAP_DBG] wrote mismatch output files: %s.hw and %s.cpu\n", cfg->dst_path, cfg->dst_path);
			}
		}
	}

	free(src);
	free(dst_hw);
	free(dst_cpu);
	free(map_table);
	return ret;
}

static void *ive_map_thread(void *args)
{
	ive_map_thread_arg_t *cfg = (ive_map_thread_arg_t *)args;
	ive_map_thread_arg_t local_cfg = *cfg;
	unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(uintptr_t)pthread_self();

	if (g_quiet && !local_cfg.use_real_img) {
		const int total_width_steps = MAX_RANDOM_WIDTH / RANDOM_ALIGN;
		const int total_height_steps = MAX_RANDOM_HEIGHT / RANDOM_ALIGN;
		const int total_cases = total_width_steps * total_height_steps;
		int done_cases = 0;
		int passed_cases = 0;
		int next_progress_percent = QUIET_SWEEP_PROGRESS_STEP_PERCENT;
		struct timeval sweep_start;
		gettimeofday(&sweep_start, NULL);
		printf("quiet sweep mode enabled (non-real image).\n");
		printf("test space: aligned sizes from %dx%d to %dx%d, total=%d cases.\n",
			   RANDOM_ALIGN, RANDOM_ALIGN, MAX_RANDOM_WIDTH, MAX_RANDOM_HEIGHT, total_cases);
		printf("note: in quiet sweep mode, input width/height arguments are ignored.\n");
		for (int cur_height = RANDOM_ALIGN; cur_height <= MAX_RANDOM_HEIGHT; cur_height += RANDOM_ALIGN) {
			for (int cur_width = RANDOM_ALIGN; cur_width <= MAX_RANDOM_WIDTH; cur_width += RANDOM_ALIGN) {
				++done_cases;
				if (run_ive_map_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
					printf("quiet sweep failed at width=%d height=%d after %d cases\n",
						   cur_width, cur_height, done_cases);
					return (void *)(intptr_t)(-1);
				}
				++passed_cases;
				{
					int progress_percent = done_cases * 100 / total_cases;
					if (progress_percent >= next_progress_percent || done_cases == total_cases) {
						struct timeval now;
						gettimeofday(&now, NULL);
						long elapsed_us = TIME_COST_US(sweep_start, now);
						double elapsed_s = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0.0;
						double progress = (double)done_cases * 100.0 / (double)total_cases;
						double avg_per_case_s = done_cases > 0 ? elapsed_s / (double)done_cases : 0.0;
						double eta_s = avg_per_case_s * (double)(total_cases - done_cases);
						printf("quiet sweep progress: %d/%d (%.2f%%), current=%dx%d, elapsed=%.1fs, eta=%.1fs\n",
							   done_cases, total_cases, progress, cur_width, cur_height, elapsed_s, eta_s);
						while (progress_percent >= next_progress_percent) {
							next_progress_percent += QUIET_SWEEP_PROGRESS_STEP_PERCENT;
						}
					}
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
		printf("format = U8C1, width: %d , height: %d\n", cur_width, cur_height);
		if (run_ive_map_case(&local_cfg, cur_width, cur_height, &seed) != 0) {
			printf("------TEST IVE_MAP FAILED------\n");
			return (void *)(intptr_t)(-1);
		}
		printf("------TEST IVE_MAP PASSED!------\n");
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
	const char *src_path = NULL;
	const char *dst_path = NULL;
	int quiet = 0;
	int dev_id = 0;
	int map_mode = IVE_MAP_U8;
	int width_given = 0;
	int height_given = 0;
	int ret = 0;
	pthread_t *threads = NULL;
	ive_map_thread_arg_t *thread_args = NULL;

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
	if (argc > 10) map_mode = atoi(argv[10]);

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
	if (map_mode < IVE_MAP_U8 || map_mode >= IVE_MAP_BUTT) {
		printf("map_mode must be one of: 0(U8), 1(S16), 2(U16)\n");
		return -1;
	}

	bm_status_t bm_ret = bm_dev_request(&g_bm_handle, dev_id);
	if (bm_ret != BM_SUCCESS) {
		printf("Create bm handle failed. ret = %d\n", bm_ret);
		return -1;
	}

	threads = (pthread_t *)calloc(thread_num, sizeof(pthread_t));
	thread_args = (ive_map_thread_arg_t *)calloc(thread_num, sizeof(ive_map_thread_arg_t));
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
		thread_args[i].map_mode = map_mode;
		thread_args[i].src_path = src_path;
		thread_args[i].dst_path = dst_path;

		if (pthread_create(&threads[i], NULL, ive_map_thread, &thread_args[i]) != 0) {
			printf("pthread_create for thread %d failed\n", i);
			ret = -1;
			thread_num = i;
			break;
		}
	}

	for (int i = 0; i < thread_num; ++i) {
		void *thread_ret = NULL;
		if (pthread_join(threads[i], &thread_ret) != 0) {
			printf("pthread_join for thread %d failed\n", i);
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
