#ifndef CVI_IVE_CPU_H
#define CVI_IVE_CPU_H

#include "cvi_ive.h"
#include "cvi_comm_ive.h"

#ifdef __cplusplus
extern "C" {
#endif

int CVI_CPU_Add(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    CVI_U0Q16 u0q16X, CVI_U0Q16 u0q16Y,
    uint8_t round_mode);

int CVI_CPU_AlphaBetaBlending(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstDst, CVI_U16 mask_px, CVI_U16 bxl, CVI_U16 bxr);

int CVI_CPU_AlphaBetaBlending_v2(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstDst);

int CVI_CPU_AlphaBetaBlending_v3(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstDst, uint16_t *bxl, uint16_t *bxr);

int CVI_CPU_AlphaBetaBlending_yuv444p(
    IVE_SRC_IMAGE_S *pstSrc1, IVE_SRC_IMAGE_S *pstSrc2,
    IVE_SRC_IMAGE_S *pstAlpha, IVE_SRC_IMAGE_S *pstBeta,
    IVE_DST_IMAGE_S *pstOut, uint16_t *bxl, uint16_t *bxr);

int CVI_CPU_And(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_Or(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_Sub(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t enMode);

int CVI_CPU_Xor(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_Thresh(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t lowThr, uint8_t highThr,
    uint8_t minVal, uint8_t midVal, uint8_t maxVal,
    IVE_THRESH_MODE_E enMode);

int CVI_CPU_Thresh_S16(
    int16_t *pstSrc, uint16_t Src_u16Stride,
    int16_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int lowThr, int highThr,
    int minVal, int midVal, int maxVal,
    IVE_THRESH_S16_MODE_E enMode);

int CVI_CPU_Thresh_U16(
    uint16_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int lowThr, int highThr,
    int minVal, int midVal, int maxVal,
    IVE_THRESH_U16_MODE_E enMode);

int CVI_CPU_DMA(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint8_t u8HorSegSize, uint8_t u8ElemSize, uint8_t u8VerSegRows,
    uint32_t u64Val_L32b, uint32_t u64Val_H32b,
    uint16_t u16Width, uint16_t u16Height, uint8_t enMode);

int CVI_CPU_16BitTo8Bit(
    uint16_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t enMode, uint16_t u8Num_div_u16Den, int8_t u8Numerator, int8_t s8Bias);

int CVI_CPU_CSC(
    uint8_t **pstSrc, uint16_t *Src_u16Stride,
    uint8_t **pstDst, uint16_t *Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t enSrcType, uint8_t enMode, uint8_t enDstType);

int CVI_CPU_FilterAndCSC(
    uint8_t *pstSrc[], uint16_t Src_u16Stride[],
    uint8_t *pstDst[], uint16_t Dst_u16Stride[],
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint8_t u8Norm,
    uint8_t enSrcType, uint8_t enMode, uint8_t enDstType);

int CVI_CPU_UnpackUV(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst,
    uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_RepackUV(
    uint8_t *pstSrc,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height);

void CVI_CPU_Filter(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int8_t *au8Mask, uint8_t u8Norm);

int CVI_CPU_Hist(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint32_t *pstDst, uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_Map(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint8_t *pstMap, IVE_MAP_MODE_E enMode,
    uint16_t u16Width, uint16_t u16Height);

int CVI_CPU_NCC(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint64_t *u64Numerator, uint64_t *u64QuadSum1, uint64_t *u64QuadSum2,
    uint16_t SrcWidth, uint16_t SrcHeight);

int CVI_CPU_OrdStatFilter(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_ORD_STAT_FILTER_MODE_E enMode);

void CVI_CPU_Resize(
    uint8_t **pstSrc, uint16_t *Src_u16Stride,
    uint8_t **pstDst, uint16_t *Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t scale_x, uint16_t scale_y,
    uint8_t nChannels, IVE_RESIZE_MODE_E enMode);

void CVI_CPU_ResizeUnit(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t scale_x, uint16_t scale_y, uint8_t enMode);

uint16_t CVI_CPU_Resize_ComputeResizeAreaTab(
    uint16_t ssize, uint16_t dsize, uint16_t scale, uint16_t *tab);

int CVI_CPU_Resize_Bilinear(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t xmax, uint16_t *alpha, uint16_t *beta,
    uint16_t *xofs, uint16_t *yofs, int ksize, uint32_t *buffer_data);

int CVI_CPU_Resize_Bilinear_Hor(
    uint8_t *pstSrc[], uint32_t *pstDst[],
    int count, uint16_t *xofs, uint16_t *alpha, int Src_u16Width,
    uint16_t Dst_u16Width, uint16_t xmax);

int CVI_CPU_Resize_Bilinear_Ver(
    uint32_t *pstSrc[], uint8_t *pstDst, uint16_t *beta, uint16_t u16Width);

int CVI_CPU_Resize_Area(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t *xtab, unsigned int xtab_size,
    uint16_t *ytab, int ytab_size,
    uint16_t j_start, uint16_t j_end, uint16_t *buf);

int CVI_CPU_Resize_AreaFast(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Dst_u16Width, uint16_t Dst_u16Height,
    uint16_t *ofs, uint16_t *xofs, uint16_t scale_x, uint32_t scale_y, uint16_t area);

int CVI_CPU_CannyHysEdge(
    uint8_t *pstSrcAng, uint16_t SrcAng_u16Stride,
    uint16_t *pstSrcMag, uint16_t SrcMag_u16Stride,
    uint8_t *pstEdge, uint16_t EdgeStride,
    uint16_t *pstStack, uint32_t *u32StackSize,
    uint16_t u16LowThr, uint16_t u16HighThr,
    uint16_t Src_u16Width, uint16_t Src_u16Height);

int CVI_CPU_Integ(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint32_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height, IVE_INTEG_OUT_CTRL_E enOutCtrl);

int CVI_CPU_LBP(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_8BIT_U un8BitThr, uint8_t enMode);

int CVI_CPU_NormGrad(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    int8_t *pstDstH, uint16_t DstH_u16Stride,
    int8_t *pstDstV, uint16_t DstV_u16Stride,
    int8_t *pstDstHV, uint16_t DstHV_u16Stride,
    int8_t *as8Mask, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t u8Norm, IVE_NORM_GRAD_OUT_CTRL_E enOutCtrl);

int CVI_CPU_STBoxFltAndEigCalc(
    int16_t *pstGrad_S8C2, uint16_t Grad_u16Stride,
    uint16_t *pstEigen, uint16_t Eigen_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint16_t *u16MaxEig);

int CVI_CPU_STCandiCorner(
    uint8_t *pstPrev, uint16_t Prev_u16Stride,
    uint8_t *pstCurr, uint16_t Curr_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height);

int CVI_CPU_Sobel(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t *pstDstMag, uint16_t DstMag_u16Stride,
    uint8_t *pstDstAng, uint16_t DstAng_u16Stride,
    uint16_t *pstDstH, uint16_t DstH_u16Stride,
    uint16_t *pstDstV, uint16_t DstV_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint16_t u16Thr);

int CVI_CPU_MagAndAng_Top(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t *pstDstMag, uint16_t DstMag_u16Stride,
    uint8_t *pstDstAng, uint16_t DstAng_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    int8_t *as8Mask, uint16_t u16Thr, IVE_MAG_AND_ANG_OUT_CTRL_E enOutCtrl);

int CVI_CPU_Bernsen(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t u8WinSize, uint8_t u8Thr, uint8_t u8ContrastThreshold,
    IVE_BERNSEN_MODE_E enMode);

uint16_t *CVI_CPU_CCL(
    uint8_t *pstSrcDst, uint16_t SrcDst_u16Stride,
    uint16_t SrcDst_u16Width, uint16_t SrcDst_u16Height,
    IVE_REGION_S *pstRegion, uint16_t *u16CurAreaThr,
    uint16_t u16InitAreaThr, uint16_t u16Step,
    int8_t *s8LabelStatus, uint8_t *u8RegionNum, uint8_t enMode);

void CVI_CPU_Dilate(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t *au8Mask);

void CVI_CPU_Erode(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint8_t *pstDst, uint16_t Dst_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint8_t *au8Mask);

int *CVI_CPU_MatchBgModel(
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
    uint8_t u8DetChgRegion);

int *CVI_CPU_UpdateBgModel(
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
    uint8_t u8DetChgRegion);

    int CVI_CPU_GMM2(
    uint8_t *pstSrc, uint16_t Src_u16Stride,
    uint16_t *pstFactor, uint16_t Factor_u16Stride,
    uint8_t *pstFg, uint16_t Fg_u16Stride,
    uint8_t *pstBg, uint16_t FgBg_u16Stride,
    uint8_t *pstMatchModelInfo, uint16_t MatchModelInfo_u16Stride, uint8_t *pstModel,
    uint8_t u8ModelNum, uint16_t u16LifeThr,
    uint16_t u16FreqInitVal, uint16_t u16FreqReduFactor, uint16_t u16FreqAddFactor, uint16_t u16FreqThr,
    uint16_t u16VarRate, uint16_t u9q7MaxVar, uint16_t u9q7MinVar,
    uint8_t u8GlbSnsFactor, uint8_t enSnsFactorMode, uint16_t u16GlbLifeUpdateFactor, uint8_t enLifeUpdateFactorMode,
    uint16_t ncols, uint16_t nrows, uint8_t IsU8C3);

#ifdef __cplusplus
}
#endif

#endif

int CVI_CPU_GMM(
    uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstModel, uint8_t u8ModelNum,
    uint8_t *pstFg, uint16_t Fg_u16Stride, uint8_t *pstBg, uint16_t Bg_u16Stride,
    uint16_t u0q16LearnRate, uint16_t u0q16BgRatio, uint16_t u8q8VarThr,
    uint32_t u22q10NoiseVar, uint32_t u22q10MaxVar, uint32_t u22q10MinVar, uint16_t u0q16InitWeight,
    uint8_t enDetectShadow, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor, uint8_t IsU8C3);

uint8_t *CVI_CPU_Gmm2_Pixel_Mog(
    uint8_t *pstSrc0, uint8_t *pstSrc1, uint8_t *pstSrc2,
    uint8_t *pstFg, uint8_t *pstBg0, uint8_t *pstBg1, uint8_t *pstBg2, uint8_t *pstMatchModelInfo,
    uint16_t u16LifeUpdateFactor, uint8_t u8SnsFactor, uint8_t *pstModel, uint8_t u8ModelNum,
    uint16_t u16VarRate, uint16_t varMax, uint16_t varMin,
    uint16_t u16FreqReduFactor, uint16_t u16FreqThr, uint16_t u16FreqAddFactor, uint16_t u16FreqInitVal,
    uint16_t u16LifeThr, uint8_t Model_u16Stride, uint8_t IsU8C3);

int CVI_CPU_GradFg(
    int8_t *pstBgDiffFg, uint16_t BgDiffFg_u16Stride,
    int8_t *pstCurGrad, uint16_t CurGrad_u16Stride,
    int8_t *pstBgGrad, uint16_t BgGrad_u16Stride,
    uint8_t *pstGradFg, uint16_t GradFg_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    IVE_GRAD_FG_MODE_E enMode, uint16_t u16EdwFactor,
    uint8_t u8CrlCoefThr, uint8_t u8MagCrlThr,
    uint8_t u8MinMagDiff, uint8_t u8NoiseVal, uint8_t u8EdwDark);

int CVI_CPU_SAD(
    uint8_t *pstSrc1, uint16_t Src1_u16Stride,
    uint8_t *pstSrc2, uint16_t Src2_u16Stride,
    uint16_t *pstSad, uint16_t Sad_u16Stride,
    uint8_t *pstThr, uint16_t Thr_u16Stride,
    uint16_t u16Width, uint16_t u16Height,
    uint16_t u16Thr, uint8_t u8MinVal, uint8_t u8MaxVal,
    IVE_SAD_OUT_CTRL_E enOutCtrl, IVE_SAD_MODE_E enMode);

uint8_t *CVI_CPU_Sort3ElemAscend(uint8_t *Min, uint8_t *Mid, uint8_t *Max);

int CVI_CPU_DetectGMMShadow(
    uint8_t *pix_data, uint8_t *pstModel, uint8_t u8ModelNum, uint8_t IsU8C3,
    uint16_t u0q16BgRatio, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor);

int CVI_CPU_RGBGMM(
    uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstModel, uint8_t u8ModelNum,
    uint8_t *pstFg, uint16_t Fg_u16Stride, uint8_t *pstBg, uint16_t Bg_u16Stride,
    uint16_t u0q16LearnRate, uint16_t u0q16BgRatio, uint16_t u8q8VarThr,
    uint32_t u22q10NoiseVar, uint32_t u22q10MaxVar, uint32_t u22q10MinVar, uint16_t u0q16InitWeight,
    uint8_t enDetectShadow, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor);

int CVI_CPU_SingleGMM(
    uint8_t *pstSrc, uint16_t Src_u16Stride, uint16_t Src_u16Width, uint16_t Src_u16Height,
    uint8_t *pstModel, uint8_t u8ModelNum,
    uint8_t *pstFg, uint16_t Fg_u16Stride, uint8_t *pstBg, uint16_t Bg_u16Stride,
    uint16_t u0q16LearnRate, uint16_t u0q16BgRatio, uint16_t u8q8VarThr,
    uint32_t u22q10NoiseVar, uint32_t u22q10MaxVar, uint32_t u22q10MinVar, uint16_t u0q16InitWeight,
    uint8_t enDetectShadow, uint8_t u0q8ShadowThr, uint8_t u8SnsFactor);

int CVI_CPU_LKOpticalFlowPyr(
    uint8_t **astSrcPrevPyr, uint16_t *SrcPrevPyr_u16Stride,
    uint8_t **astSrcNextPyr, uint16_t *SrcNextPyr_u16Stride,
    uint16_t Src_u16Width, uint16_t Src_u16Height, uint8_t u8MaxLevel,
    IVE_POINT_S25Q7_S *pstPrevPts, IVE_POINT_S25Q7_S *pstNextPts,
    uint8_t *pstStatus, uint16_t *pstErr,
    uint16_t u16PtsNum, uint8_t u8IterCnt, uint8_t u0q8Eps, uint8_t u0q8MinEigThr,
    uint8_t bUseInitFlow, uint8_t enOutMode);

