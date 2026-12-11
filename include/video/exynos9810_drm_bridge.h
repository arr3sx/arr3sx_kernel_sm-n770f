#ifndef _EXYNOS9810_DRM_BRIDGE_H_
#define _EXYNOS9810_DRM_BRIDGE_H_

#include <linux/types.h>

struct dma_buf;

struct exynos9810_drm_win_cfg {
	bool enabled;
	struct dma_buf *dmabufs[3];
	u8 num_planes;
	u8 rotation;
	u32 drm_format;
	u32 src_x;
	u32 src_y;
	u32 src_w;
	u32 src_h;
	u32 src_f_w;
	u32 src_f_h;
	int dst_x;
	int dst_y;
	u32 dst_w;
	u32 dst_h;
	u8 plane_alpha;
	u8 blending; /* 0=NONE, 1=PREMULT, 2=COVERAGE */
	bool is_colormap;
	u32 colormap;
	bool is_protected;
	bool is_afbc;
	u8 comp_src;
};

int exynos9810_dpu_commit_drm(const struct exynos9810_drm_win_cfg *wins, int count);
int exynos9810_dpu_power_set(bool on);
void exynos9810_dpu_register_vblank_cb(void (*cb)(void *), void *data);
void exynos9810_dpu_notify_drm_vblank(void);
void exynos9810_dpu_register_frame_done_cb(void (*cb)(void *), void *data);
void exynos9810_dpu_notify_drm_frame_done(void);

#endif /* _EXYNOS9810_DRM_BRIDGE_H_ */
