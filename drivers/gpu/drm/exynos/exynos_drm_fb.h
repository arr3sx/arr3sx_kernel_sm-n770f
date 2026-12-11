/*
 * Copyright (c) 2011 Samsung Electronics Co., Ltd.
 * Authors:
 *	Inki Dae <inki.dae@samsung.com>
 *	Joonyoung Shim <jy0922.shim@samsung.com>
 *	Seung-Woo Kim <sw0312.kim@samsung.com>
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */

#ifndef _EXYNOS_DRM_FB_H_
#define _EXYNOS_DRM_FB_H_

#include "exynos_drm_gem.h"

struct drm_framebuffer *
exynos_drm_framebuffer_init(struct drm_device *dev,
			    const struct drm_mode_fb_cmd2 *mode_cmd,
			    struct exynos_drm_gem **exynos_gem,
			    int count);

dma_addr_t exynos_drm_fb_dma_addr(struct drm_framebuffer *fb, int index);
struct exynos_drm_gem *exynos_drm_fb_gem(struct drm_framebuffer *fb, int index);
bool exynos_drm_fb_is_colormap(struct drm_framebuffer *fb);
u32 exynos_drm_fb_colormap(struct drm_framebuffer *fb);
bool exynos_drm_fb_is_protected(struct drm_framebuffer *fb);
bool exynos_drm_fb_is_afbc(struct drm_framebuffer *fb);
u8 exynos_drm_fb_comp_src(struct drm_framebuffer *fb);

void exynos_drm_mode_config_init(struct drm_device *dev);

#endif
