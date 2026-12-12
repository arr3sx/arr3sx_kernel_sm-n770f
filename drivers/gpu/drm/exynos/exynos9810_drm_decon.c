/*
 * Exynos9810 DPU/DECON DRM CRTC driver
 *
 * Based on drivers/gpu/drm/exynos/exynos7_drm_decon.c and
 * drivers/video/fbdev/exynos/dpu_9810/decon_core.c.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published by
 * the Free Software Foundation.
 */

#include <drm/drmP.h>
#include <drm/exynos_drm.h>

#include <linux/component.h>
#include <linux/dma-buf.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <video/exynos9810_drm_bridge.h>

#include "exynos_drm_crtc.h"
#include "exynos_drm_drv.h"
#include "exynos_drm_fb.h"
#include "exynos_drm_gem.h"
#include "exynos_drm_plane.h"

#define EXYNOS9810_VBLANK_PERIOD_NS	16666667ULL
#define EXYNOS9810_VBLANK_FALLBACK_NS	17500000ULL
#define EXYNOS9810_MAX_WIN		6

struct exynos9810_decon_context {
	struct device			*dev;
	struct drm_device		*drm_dev;
	struct exynos_drm_crtc		*crtc;
	struct exynos_drm_plane		planes[EXYNOS9810_MAX_WIN];
	struct exynos_drm_plane_config	plane_configs[EXYNOS9810_MAX_WIN];
	void __iomem			*regs;
	int				pipe;
	bool				enabled;
	bool				vblank_enabled;
	struct hrtimer			vblank_timer;
	spinlock_t			vblank_lock;
};

static const uint32_t exynos9810_decon_formats[] = {
	DRM_FORMAT_XRGB8888,
	DRM_FORMAT_ARGB8888,
	DRM_FORMAT_XBGR8888,
	DRM_FORMAT_ABGR8888,
	DRM_FORMAT_BGRX8888,
	DRM_FORMAT_BGRA8888,
	DRM_FORMAT_RGBX8888,
	DRM_FORMAT_RGBA8888,
	DRM_FORMAT_ARGB2101010,
	DRM_FORMAT_ABGR2101010,
	DRM_FORMAT_RGBA1010102,
	DRM_FORMAT_BGRA1010102,
	DRM_FORMAT_RGB565,
	DRM_FORMAT_NV12,
	DRM_FORMAT_NV21,
};

static void exynos9810_decon_hw_vblank_cb(void *data)
{
	struct exynos9810_decon_context *ctx = data;
	unsigned long flags;
	struct exynos_drm_crtc *crtc = NULL;

	if (!ctx)
		return;

	spin_lock_irqsave(&ctx->vblank_lock, flags);
	if (ctx->vblank_enabled && ctx->crtc) {
		crtc = ctx->crtc;
		hrtimer_start(&ctx->vblank_timer,
			      ns_to_ktime(EXYNOS9810_VBLANK_FALLBACK_NS),
			      HRTIMER_MODE_REL);
	}
	spin_unlock_irqrestore(&ctx->vblank_lock, flags);

	if (crtc)
		drm_crtc_handle_vblank(&crtc->base);
}

static enum hrtimer_restart exynos9810_decon_vblank_timer(struct hrtimer *timer)
{
	struct exynos9810_decon_context *ctx =
		container_of(timer, struct exynos9810_decon_context, vblank_timer);
	unsigned long flags;
	bool active;

	spin_lock_irqsave(&ctx->vblank_lock, flags);
	active = ctx->vblank_enabled;
	spin_unlock_irqrestore(&ctx->vblank_lock, flags);

	if (!active || !ctx->crtc)
		return HRTIMER_NORESTART;

	drm_crtc_handle_vblank(&ctx->crtc->base);
	hrtimer_forward_now(timer, ns_to_ktime(EXYNOS9810_VBLANK_PERIOD_NS));

	return HRTIMER_RESTART;
}

static int exynos9810_decon_enable_vblank(struct exynos_drm_crtc *crtc)
{
	struct exynos9810_decon_context *ctx = crtc->ctx;
	unsigned long flags;

	spin_lock_irqsave(&ctx->vblank_lock, flags);
	if (!ctx->vblank_enabled) {
		ctx->vblank_enabled = true;
		hrtimer_start(&ctx->vblank_timer,
			      ns_to_ktime(EXYNOS9810_VBLANK_FALLBACK_NS),
			      HRTIMER_MODE_REL);
	}
	spin_unlock_irqrestore(&ctx->vblank_lock, flags);

	return 0;
}

static void exynos9810_decon_disable_vblank(struct exynos_drm_crtc *crtc)
{
	struct exynos9810_decon_context *ctx = crtc->ctx;
	unsigned long flags;

	spin_lock_irqsave(&ctx->vblank_lock, flags);
	ctx->vblank_enabled = false;
	spin_unlock_irqrestore(&ctx->vblank_lock, flags);

	hrtimer_cancel(&ctx->vblank_timer);
}

static void exynos9810_decon_enable(struct exynos_drm_crtc *crtc)
{
	struct exynos9810_decon_context *ctx = crtc->ctx;

	if (ctx->enabled)
		return;

	exynos9810_dpu_power_set(true);
	ctx->enabled = true;
}

static void exynos9810_decon_disable(struct exynos_drm_crtc *crtc)
{
	struct exynos9810_decon_context *ctx = crtc->ctx;

	if (!ctx->enabled)
		return;

	exynos9810_decon_disable_vblank(crtc);
	exynos9810_dpu_power_set(false);
	ctx->enabled = false;
}

static void exynos9810_decon_update_plane(struct exynos_drm_crtc *crtc,
					  struct exynos_drm_plane *plane)
{
}

static void exynos9810_decon_disable_plane(struct exynos_drm_crtc *crtc,
					   struct exynos_drm_plane *plane)
{
}

static void exynos9810_decon_atomic_flush(struct exynos_drm_crtc *crtc)
{
	struct exynos9810_decon_context *ctx = crtc->ctx;
	struct exynos9810_drm_win_cfg wins[EXYNOS9810_MAX_WIN];
	struct dma_buf *temp_dbufs[EXYNOS9810_MAX_WIN * 3];
	unsigned int i, k, num_temp = 0;
	int ret;

	if (!ctx->enabled) {
		if (crtc->base.state && crtc->base.state->active) {
			pr_warn_ratelimited("exynos9810_decon: auto-enabling CRTC on active commit\n");
			exynos9810_decon_enable(crtc);
		} else {
			pr_warn_ratelimited("exynos9810_decon: flush skipped (ctx disabled, active=%d)\n",
					    crtc->base.state ? crtc->base.state->active : -1);
			return;
		}
	}

	memset(wins, 0, sizeof(wins));

	for (i = 0; i < EXYNOS9810_MAX_WIN; i++) {
		struct drm_plane *plane = &ctx->planes[i].base;
		struct drm_plane_state *state = plane->state;
		struct exynos_drm_plane_state *exynos_state;
		unsigned int slot, bpp, f_w, p, num_planes;

		if (!state || !state->crtc || !state->fb)
			continue;

		slot = state->normalized_zpos;
		if (slot >= EXYNOS9810_MAX_WIN || wins[slot].enabled) {
			for (k = 0; k < EXYNOS9810_MAX_WIN; k++) {
				if (!wins[k].enabled) {
					slot = k;
					break;
				}
			}
			if (k == EXYNOS9810_MAX_WIN)
				continue;
		}

		exynos_state = to_exynos_plane_state(state);
		num_planes = 0;
		wins[slot].is_protected = exynos_drm_fb_is_protected(state->fb);
		wins[slot].is_afbc = exynos_drm_fb_is_afbc(state->fb);
		wins[slot].comp_src = exynos_drm_fb_comp_src(state->fb);
		if (exynos_drm_fb_is_colormap(state->fb)) {
			wins[slot].is_colormap = true;
			wins[slot].colormap = exynos_state->colormap ?
				exynos_state->colormap :
				exynos_drm_fb_colormap(state->fb);
		} else {
			for (p = 0; p < 3; p++) {
				struct exynos_drm_gem *gem = exynos_drm_fb_gem(state->fb, p);
				struct dma_buf *dbuf = NULL;

				if (gem) {
					if (gem->ion_dmabuf)
						dbuf = gem->ion_dmabuf;
					else
						dbuf = gem->base.dma_buf;
					if (!dbuf && gem->base.import_attach)
						dbuf = gem->base.import_attach->dmabuf;
					if (!dbuf && gem->cookie) {
						dbuf = drm_gem_prime_export(ctx->drm_dev,
									    &gem->base,
									    O_RDWR);
						if (!IS_ERR(dbuf))
							temp_dbufs[num_temp++] = dbuf;
						else
							dbuf = NULL;
					}
				}
				wins[slot].dmabufs[p] = dbuf;
				if (dbuf)
					num_planes++;
			}
			if (!wins[slot].dmabufs[0])
				continue;
		}

		bpp = drm_format_plane_cpp(state->fb->pixel_format, 0);
		if (!bpp)
			bpp = state->fb->bits_per_pixel >> 3;
		f_w = bpp ? (state->fb->pitches[0] / bpp) : state->fb->width;
		if (f_w < state->fb->width)
			f_w = state->fb->width;

		wins[slot].enabled = true;
		wins[slot].num_planes = num_planes;
		wins[slot].rotation = state->rotation;
		wins[slot].drm_format = state->fb->pixel_format;
		wins[slot].src_f_w = f_w;
		wins[slot].src_f_h = state->fb->height;
		if (exynos_state->crtc.w > 0 && exynos_state->crtc.h > 0) {
			wins[slot].src_x = exynos_state->src.x;
			wins[slot].src_y = exynos_state->src.y;
			wins[slot].src_w = exynos_state->src.w;
			wins[slot].src_h = exynos_state->src.h;
			wins[slot].dst_x = exynos_state->crtc.x;
			wins[slot].dst_y = exynos_state->crtc.y;
			wins[slot].dst_w = exynos_state->crtc.w;
			wins[slot].dst_h = exynos_state->crtc.h;
		} else {
			wins[slot].src_x = state->src_x >> 16;
			wins[slot].src_y = state->src_y >> 16;
			wins[slot].src_w = state->src_w >> 16;
			wins[slot].src_h = state->src_h >> 16;
			wins[slot].dst_x = state->crtc_x;
			wins[slot].dst_y = state->crtc_y;
			wins[slot].dst_w = state->crtc_w;
			wins[slot].dst_h = state->crtc_h;
		}
		wins[slot].plane_alpha = exynos_state->alpha >> 8;
		wins[slot].blending = exynos_state->pixel_blend_mode;
	}

	ret = exynos9810_dpu_commit_drm(wins, EXYNOS9810_MAX_WIN);
	for (i = 0; i < num_temp; i++)
		dma_buf_put(temp_dbufs[i]);
	if (ret)
		pr_warn_ratelimited("exynos9810_decon: dpu_commit_drm failed (%d)\n",
				    ret);
}

static const struct exynos_drm_crtc_ops exynos9810_decon_crtc_ops = {
	.enable = exynos9810_decon_enable,
	.disable = exynos9810_decon_disable,
	.enable_vblank = exynos9810_decon_enable_vblank,
	.disable_vblank = exynos9810_decon_disable_vblank,
	.update_plane = exynos9810_decon_update_plane,
	.disable_plane = exynos9810_decon_disable_plane,
	.atomic_flush = exynos9810_decon_atomic_flush,
};

static int exynos9810_decon_bind(struct device *dev, struct device *master,
				 void *data)
{
	struct exynos9810_decon_context *ctx = dev_get_drvdata(dev);
	struct drm_device *drm_dev = data;
	struct exynos_drm_private *priv = drm_dev->dev_private;
	unsigned int i;
	int ret;

	ctx->drm_dev = drm_dev;
	ctx->pipe = priv->pipe++;

	for (i = 0; i < EXYNOS9810_MAX_WIN; i++) {
		ctx->plane_configs[i].pixel_formats = exynos9810_decon_formats;
		ctx->plane_configs[i].num_pixel_formats =
			ARRAY_SIZE(exynos9810_decon_formats);
		ctx->plane_configs[i].zpos = i;
		ctx->plane_configs[i].type = (i == 0) ?
			DRM_PLANE_TYPE_PRIMARY : DRM_PLANE_TYPE_OVERLAY;
		ctx->plane_configs[i].capabilities =
			EXYNOS_DRM_PLANE_CAP_ZPOS | EXYNOS_DRM_PLANE_CAP_SCALE;

		ret = exynos_plane_init(drm_dev, &ctx->planes[i], i,
					1 << ctx->pipe, &ctx->plane_configs[i]);
		if (ret) {
			DRM_ERROR("exynos9810_decon: failed to init plane %u (%d)\n",
				  i, ret);
			priv->pipe--;
			return ret;
		}
	}

	ctx->crtc = exynos_drm_crtc_create(drm_dev, &ctx->planes[0].base,
					   ctx->pipe, EXYNOS_DISPLAY_TYPE_LCD,
					   &exynos9810_decon_crtc_ops, ctx);
	if (IS_ERR(ctx->crtc)) {
		ret = PTR_ERR(ctx->crtc);
		DRM_ERROR("exynos9810_decon: failed to create crtc (%d)\n", ret);
		ctx->crtc = NULL;
		priv->pipe--;
		return ret;
	}

	exynos9810_dpu_register_vblank_cb(exynos9810_decon_hw_vblank_cb, ctx);
	dev_info(dev, "bound DPU CRTC on pipe %d\n", ctx->pipe);
	return 0;
}

static void exynos9810_decon_unbind(struct device *dev, struct device *master,
				    void *data)
{
	struct exynos9810_decon_context *ctx = dev_get_drvdata(dev);

	exynos9810_dpu_register_vblank_cb(NULL, NULL);
	if (ctx->crtc)
		exynos9810_decon_disable(ctx->crtc);
}

static const struct component_ops exynos9810_decon_component_ops = {
	.bind = exynos9810_decon_bind,
	.unbind = exynos9810_decon_unbind,
};

static int exynos9810_decon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct exynos9810_decon_context *ctx;
	int ret;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->dev = dev;
	ctx->enabled = true;
	spin_lock_init(&ctx->vblank_lock);
	hrtimer_init(&ctx->vblank_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	ctx->vblank_timer.function = exynos9810_decon_vblank_timer;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		dev_warn(dev, "failed to set 32-bit DMA mask (%d)\n", ret);

	platform_set_drvdata(pdev, ctx);

	ret = component_add(dev, &exynos9810_decon_component_ops);
	if (ret)
		return ret;

	dev_info(dev, "exynos9810 DRM DECON virtual bridge probed\n");
	return 0;
}

static int exynos9810_decon_remove(struct platform_device *pdev)
{
	struct exynos9810_decon_context *ctx = platform_get_drvdata(pdev);

	component_del(&pdev->dev, &exynos9810_decon_component_ops);
	hrtimer_cancel(&ctx->vblank_timer);
	return 0;
}

struct platform_driver exynos9810_decon_driver = {
	.probe = exynos9810_decon_probe,
	.remove = exynos9810_decon_remove,
	.driver = {
		.name = "exynos9810-drm-decon",
		.owner = THIS_MODULE,
	},
};
