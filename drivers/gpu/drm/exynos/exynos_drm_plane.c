/*
 * Copyright (C) 2011 Samsung Electronics Co.Ltd
 * Authors: Joonyoung Shim <jy0922.shim@samsung.com>
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 */

#include <drm/drmP.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_plane_helper.h>
#include <drm/exynos_drm.h>
#include "exynos_drm_drv.h"
#include "exynos_drm_crtc.h"
#include "exynos_drm_fb.h"
#include "exynos_drm_gem.h"
#include "exynos_drm_plane.h"

/*
 * This function is to get X or Y size shown via screen. This needs length and
 * start position of CRTC.
 *
 *      <--- length --->
 * CRTC ----------------
 *      ^ start        ^ end
 *
 * There are six cases from a to f.
 *
 *             <----- SCREEN ----->
 *             0                 last
 *   ----------|------------------|----------
 * CRTCs
 * a -------
 *        b -------
 *        c --------------------------
 *                 d --------
 *                           e -------
 *                                  f -------
 */
static int exynos_plane_get_size(int start, unsigned length, unsigned last)
{
	int end = start + length;
	int size = 0;

	if (start <= 0) {
		if (end > 0)
			size = min_t(unsigned, end, last);
	} else if (start <= last) {
		size = min_t(unsigned, last - start, length);
	}

	return size;
}

static void exynos_plane_mode_set(struct exynos_drm_plane_state *exynos_state)
{
	struct drm_plane_state *state = &exynos_state->base;
	struct drm_crtc *crtc = state->crtc;
	struct drm_crtc_state *crtc_state =
			drm_atomic_get_existing_crtc_state(state->state, crtc);
	struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	int crtc_x, crtc_y;
	unsigned int crtc_w, crtc_h;
	unsigned int src_x, src_y;
	unsigned int src_w, src_h;
	unsigned int actual_w;
	unsigned int actual_h;

	/*
	 * The original src/dest coordinates are stored in exynos_state->base,
	 * but we want to keep another copy internal to our driver that we can
	 * clip/modify ourselves.
	 */

	crtc_x = state->crtc_x;
	crtc_y = state->crtc_y;
	crtc_w = state->crtc_w;
	crtc_h = state->crtc_h;

	src_x = state->src_x >> 16;
	src_y = state->src_y >> 16;
	src_w = state->src_w >> 16;
	src_h = state->src_h >> 16;

	/* set ratio */
	exynos_state->h_ratio = (src_w << 16) / crtc_w;
	exynos_state->v_ratio = (src_h << 16) / crtc_h;

	/* clip to visible area */
	actual_w = exynos_plane_get_size(crtc_x, crtc_w, mode->hdisplay);
	actual_h = exynos_plane_get_size(crtc_y, crtc_h, mode->vdisplay);

	if (crtc_x < 0) {
		if (actual_w)
			src_x += ((-crtc_x) * exynos_state->h_ratio) >> 16;
		crtc_x = 0;
	}

	if (crtc_y < 0) {
		if (actual_h)
			src_y += ((-crtc_y) * exynos_state->v_ratio) >> 16;
		crtc_y = 0;
	}

	/* set drm framebuffer data. */
	exynos_state->src.x = src_x;
	exynos_state->src.y = src_y;
	exynos_state->src.w = (actual_w == crtc_w) ? src_w :
		((actual_w * exynos_state->h_ratio) >> 16);
	exynos_state->src.h = (actual_h == crtc_h) ? src_h :
		((actual_h * exynos_state->v_ratio) >> 16);

	/* set plane range to be displayed. */
	exynos_state->crtc.x = crtc_x;
	exynos_state->crtc.y = crtc_y;
	exynos_state->crtc.w = actual_w;
	exynos_state->crtc.h = actual_h;

	DRM_DEBUG_KMS("plane : offset_x/y(%d,%d), width/height(%d,%d)",
			exynos_state->crtc.x, exynos_state->crtc.y,
			exynos_state->crtc.w, exynos_state->crtc.h);
}

static void exynos_drm_plane_reset(struct drm_plane *plane)
{
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);
	struct exynos_drm_plane_state *exynos_state;

	if (plane->state) {
		exynos_state = to_exynos_plane_state(plane->state);
		if (exynos_state->base.fb)
			drm_framebuffer_unreference(exynos_state->base.fb);
		kfree(exynos_state);
		plane->state = NULL;
	}

	exynos_state = kzalloc(sizeof(*exynos_state), GFP_KERNEL);
	if (exynos_state) {
		plane->state = &exynos_state->base;
		plane->state->plane = plane;
		plane->state->zpos = exynos_plane->config->zpos;
		exynos_state->alpha = 0xffff;
		exynos_state->pixel_blend_mode = 1; /* Pre-multiplied */
		exynos_state->standard = 0; /* Unspecified */
		exynos_state->transfer = 0; /* Unspecified */
		exynos_state->range = 0; /* Unspecified */
		exynos_state->colormap = 0;
	}
}

static struct drm_plane_state *
exynos_drm_plane_duplicate_state(struct drm_plane *plane)
{
	struct exynos_drm_plane_state *exynos_state;
	struct exynos_drm_plane_state *copy;

	exynos_state = to_exynos_plane_state(plane->state);
	copy = kzalloc(sizeof(*exynos_state), GFP_KERNEL);
	if (!copy)
		return NULL;

	__drm_atomic_helper_plane_duplicate_state(plane, &copy->base);
	copy->alpha = exynos_state->alpha;
	copy->pixel_blend_mode = exynos_state->pixel_blend_mode;
	copy->standard = exynos_state->standard;
	copy->transfer = exynos_state->transfer;
	copy->range = exynos_state->range;
	copy->colormap = exynos_state->colormap;
	return &copy->base;
}

static void exynos_drm_plane_destroy_state(struct drm_plane *plane,
					   struct drm_plane_state *old_state)
{
	struct exynos_drm_plane_state *old_exynos_state =
					to_exynos_plane_state(old_state);
	__drm_atomic_helper_plane_destroy_state(old_state);
	kfree(old_exynos_state);
}

static int exynos_drm_plane_atomic_get_property(
					struct drm_plane *plane,
					const struct drm_plane_state *state,
					struct drm_property *property,
					uint64_t *val)
{
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);
	const struct exynos_drm_plane_state *exynos_state =
		container_of(state, const struct exynos_drm_plane_state, base);

	if (property == exynos_plane->alpha_prop) {
		*val = exynos_state->alpha;
		return 0;
	}
	if (property == exynos_plane->blend_prop) {
		*val = exynos_state->pixel_blend_mode;
		return 0;
	}
	if (property == exynos_plane->standard_prop) {
		*val = exynos_state->standard;
		return 0;
	}
	if (property == exynos_plane->transfer_prop) {
		*val = exynos_state->transfer;
		return 0;
	}
	if (property == exynos_plane->range_prop) {
		*val = exynos_state->range;
		return 0;
	}
	if (property == exynos_plane->colormap_prop) {
		*val = exynos_state->colormap;
		return 0;
	}

	return -EINVAL;
}

static int exynos_drm_plane_atomic_set_property(
					struct drm_plane *plane,
					struct drm_plane_state *state,
					struct drm_property *property,
					uint64_t val)
{
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);
	struct exynos_drm_plane_state *exynos_state =
		to_exynos_plane_state(state);

	if (property == exynos_plane->alpha_prop) {
		exynos_state->alpha = val;
		return 0;
	}
	if (property == exynos_plane->blend_prop) {
		exynos_state->pixel_blend_mode = val;
		return 0;
	}
	if (property == exynos_plane->standard_prop) {
		exynos_state->standard = val;
		return 0;
	}
	if (property == exynos_plane->transfer_prop) {
		exynos_state->transfer = val;
		return 0;
	}
	if (property == exynos_plane->range_prop) {
		exynos_state->range = val;
		return 0;
	}
	if (property == exynos_plane->colormap_prop) {
		exynos_state->colormap = val;
		return 0;
	}

	return -EINVAL;
}

static struct drm_plane_funcs exynos_plane_funcs = {
	.update_plane	= drm_atomic_helper_update_plane,
	.disable_plane	= drm_atomic_helper_disable_plane,
	.destroy	= drm_plane_cleanup,
	.set_property	= drm_atomic_helper_plane_set_property,
	.reset		= exynos_drm_plane_reset,
	.atomic_duplicate_state = exynos_drm_plane_duplicate_state,
	.atomic_destroy_state = exynos_drm_plane_destroy_state,
	.atomic_get_property = exynos_drm_plane_atomic_get_property,
	.atomic_set_property = exynos_drm_plane_atomic_set_property,
};

static int
exynos_drm_plane_check_size(const struct exynos_drm_plane_config *config,
			    struct exynos_drm_plane_state *state)
{
	bool width_ok = false, height_ok = false;

	if (config->capabilities & EXYNOS_DRM_PLANE_CAP_SCALE)
		return 0;

	if (state->src.w == state->crtc.w)
		width_ok = true;

	if (state->src.h == state->crtc.h)
		height_ok = true;

	if ((config->capabilities & EXYNOS_DRM_PLANE_CAP_DOUBLE) &&
	    state->h_ratio == (1 << 15))
		width_ok = true;

	if ((config->capabilities & EXYNOS_DRM_PLANE_CAP_DOUBLE) &&
	    state->v_ratio == (1 << 15))
		height_ok = true;

	if (width_ok && height_ok)
		return 0;

	DRM_DEBUG_KMS("scaling mode is not supported");
	return -ENOTSUPP;
}

static int exynos_plane_atomic_check(struct drm_plane *plane,
				     struct drm_plane_state *state)
{
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);
	struct exynos_drm_plane_state *exynos_state =
						to_exynos_plane_state(state);
	int ret = 0;

	if (!state->crtc || !state->fb)
		return 0;

	/* translate state into exynos_state */
	exynos_plane_mode_set(exynos_state);

	ret = exynos_drm_plane_check_size(exynos_plane->config, exynos_state);
	return ret;
}

static void exynos_plane_atomic_update(struct drm_plane *plane,
				       struct drm_plane_state *old_state)
{
	struct drm_plane_state *state = plane->state;
	struct exynos_drm_crtc *exynos_crtc = to_exynos_crtc(state->crtc);
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);

	if (!state->crtc)
		return;

	plane->crtc = state->crtc;

	if (exynos_crtc->ops->update_plane)
		exynos_crtc->ops->update_plane(exynos_crtc, exynos_plane);
}

static void exynos_plane_atomic_disable(struct drm_plane *plane,
					struct drm_plane_state *old_state)
{
	struct exynos_drm_plane *exynos_plane = to_exynos_plane(plane);
	struct exynos_drm_crtc *exynos_crtc = to_exynos_crtc(old_state->crtc);

	if (!old_state->crtc)
		return;

	if (exynos_crtc->ops->disable_plane)
		exynos_crtc->ops->disable_plane(exynos_crtc, exynos_plane);
}

static const struct drm_plane_helper_funcs plane_helper_funcs = {
	.atomic_check = exynos_plane_atomic_check,
	.atomic_update = exynos_plane_atomic_update,
	.atomic_disable = exynos_plane_atomic_disable,
};

struct exynos_drm_format_modifier_blob {
	u32 version;
	u32 flags;
	u32 count_formats;
	u32 formats_offset;
	u32 count_modifiers;
	u32 modifiers_offset;
};

struct exynos_drm_format_modifier {
	u64 formats;
	u32 offset;
	u32 pad;
	u64 modifier;
};

static void exynos_plane_attach_in_formats_property(
					struct drm_device *dev,
					struct drm_plane *plane,
					const uint32_t *formats,
					unsigned int num_formats)
{
	struct drm_property *prop;
	struct drm_property_blob *blob;
	struct exynos_drm_format_modifier_blob *hdr;
	struct exynos_drm_format_modifier *mod;
	u32 *blob_formats;
	size_t hdr_size = sizeof(*hdr);
	size_t fmts_size = sizeof(u32) * num_formats;
	size_t mods_offset = ALIGN(hdr_size + fmts_size, 8);
	size_t blob_size = mods_offset + sizeof(*mod);
	void *data;
	unsigned int i;

	if (!num_formats || num_formats > 64)
		return;

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "IN_FORMATS"))
			goto have_prop;
	}
	prop = drm_property_create(dev,
				   DRM_MODE_PROP_IMMUTABLE | DRM_MODE_PROP_BLOB,
				   "IN_FORMATS", 0);
	if (!prop)
		return;

have_prop:
	data = kzalloc(blob_size, GFP_KERNEL);
	if (!data)
		return;

	hdr = data;
	hdr->version = 1;
	hdr->flags = 0;
	hdr->count_formats = num_formats;
	hdr->formats_offset = hdr_size;
	hdr->count_modifiers = 1;
	hdr->modifiers_offset = mods_offset;

	blob_formats = (u32 *)((u8 *)data + hdr->formats_offset);
	for (i = 0; i < num_formats; i++)
		blob_formats[i] = formats[i];

	mod = (struct exynos_drm_format_modifier *)((u8 *)data + hdr->modifiers_offset);
	mod->formats = (num_formats == 64) ? ~0ULL : ((1ULL << num_formats) - 1);
	mod->offset = 0;
	mod->pad = 0;
	mod->modifier = 0; /* DRM_FORMAT_MOD_LINEAR */

	blob = drm_property_create_blob(dev, blob_size, data);
	kfree(data);
	if (IS_ERR(blob))
		return;

	drm_object_attach_property(&plane->base, prop, blob->base.id);
}

static const struct drm_prop_enum_list exynos_blend_mode_enum_list[] = {
	{ 0, "None" },
	{ 1, "Pre-multiplied" },
	{ 2, "Coverage" },
};

static const struct drm_prop_enum_list exynos_standard_enum_list[] = {
	{ 0, "Unspecified" },
	{ 1, "BT709" },
	{ 2, "BT601_625" },
	{ 3, "BT601_625_UNADJUSTED" },
	{ 4, "BT601_525" },
	{ 5, "BT601_525_UNADJUSTED" },
	{ 6, "BT2020" },
	{ 7, "BT2020_CONSTANT_LUMINANCE" },
	{ 8, "DCI-P3" },
	{ 9, "BT470M" },
	{ 10, "FILM" },
	{ 11, "Adobe RGB" },
};

static const struct drm_prop_enum_list exynos_transfer_enum_list[] = {
	{ 0, "Unspecified" },
	{ 1, "Linear" },
	{ 2, "sRGB" },
	{ 3, "SMPTE 170M" },
	{ 4, "Gamma 2.2" },
	{ 5, "Gamma 2.6" },
	{ 6, "Gamma 2.8" },
	{ 7, "ST2084" },
	{ 8, "HLG" },
};

static const struct drm_prop_enum_list exynos_range_enum_list[] = {
	{ 0, "Unspecified" },
	{ 1, "Full" },
	{ 2, "Limited" },
	{ 3, "Extended" },
};

static void exynos_plane_attach_blend_properties(
					struct drm_device *dev,
					struct exynos_drm_plane *exynos_plane)
{
	struct drm_property *prop;

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "alpha")) {
			exynos_plane->alpha_prop = prop;
			break;
		}
	}
	if (!exynos_plane->alpha_prop)
		exynos_plane->alpha_prop = drm_property_create_range(
						dev, 0, "alpha", 0, 0xffff);
	if (exynos_plane->alpha_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->alpha_prop, 0xffff);

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "pixel blend mode")) {
			exynos_plane->blend_prop = prop;
			break;
		}
	}
	if (!exynos_plane->blend_prop)
		exynos_plane->blend_prop = drm_property_create_enum(
						dev, 0, "pixel blend mode",
						exynos_blend_mode_enum_list,
						ARRAY_SIZE(exynos_blend_mode_enum_list));
	if (exynos_plane->blend_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->blend_prop, 1);

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "standard")) {
			exynos_plane->standard_prop = prop;
			break;
		}
	}
	if (!exynos_plane->standard_prop)
		exynos_plane->standard_prop = drm_property_create_enum(
						dev, 0, "standard",
						exynos_standard_enum_list,
						ARRAY_SIZE(exynos_standard_enum_list));
	if (exynos_plane->standard_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->standard_prop, 0);

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "transfer")) {
			exynos_plane->transfer_prop = prop;
			break;
		}
	}
	if (!exynos_plane->transfer_prop)
		exynos_plane->transfer_prop = drm_property_create_enum(
						dev, 0, "transfer",
						exynos_transfer_enum_list,
						ARRAY_SIZE(exynos_transfer_enum_list));
	if (exynos_plane->transfer_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->transfer_prop, 0);

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "range")) {
			exynos_plane->range_prop = prop;
			break;
		}
	}
	if (!exynos_plane->range_prop)
		exynos_plane->range_prop = drm_property_create_enum(
						dev, 0, "range",
						exynos_range_enum_list,
						ARRAY_SIZE(exynos_range_enum_list));
	if (exynos_plane->range_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->range_prop, 0);

	list_for_each_entry(prop, &dev->mode_config.property_list, head) {
		if (!strcmp(prop->name, "colormap")) {
			exynos_plane->colormap_prop = prop;
			break;
		}
	}
	if (!exynos_plane->colormap_prop)
		exynos_plane->colormap_prop = drm_property_create_range(
						dev, 0, "colormap", 0, UINT_MAX);
	if (exynos_plane->colormap_prop)
		drm_object_attach_property(&exynos_plane->base.base,
					   exynos_plane->colormap_prop, 0);
}

static void exynos_plane_attach_rotation_property(struct drm_device *dev,
						  struct drm_plane *plane)
{
	unsigned int flags = DRM_ROTATE_0 | DRM_ROTATE_90 |
			     DRM_ROTATE_180 | DRM_ROTATE_270 |
			     DRM_REFLECT_X | DRM_REFLECT_Y;

	if (!dev->mode_config.rotation_property)
		dev->mode_config.rotation_property =
			drm_mode_create_rotation_property(dev, flags);

	if (dev->mode_config.rotation_property)
		drm_object_attach_property(&plane->base,
					   dev->mode_config.rotation_property,
					   DRM_ROTATE_0);
}

static void exynos_plane_attach_zpos_property(struct drm_plane *plane,
					      bool immutable)
{
	/* FIXME */
	if (immutable)
		drm_plane_create_zpos_immutable_property(plane, 0);
	else
		drm_plane_create_zpos_property(plane, 0, 0, MAX_PLANE - 1);
}

int exynos_plane_init(struct drm_device *dev,
		      struct exynos_drm_plane *exynos_plane,
		      unsigned int index, unsigned long possible_crtcs,
		      const struct exynos_drm_plane_config *config)
{
	int err;

	err = drm_universal_plane_init(dev, &exynos_plane->base,
				       possible_crtcs,
				       &exynos_plane_funcs,
				       config->pixel_formats,
				       config->num_pixel_formats,
				       config->type, NULL);
	if (err) {
		DRM_ERROR("failed to initialize plane\n");
		return err;
	}

	drm_plane_helper_add(&exynos_plane->base, &plane_helper_funcs);

	exynos_plane->index = index;
	exynos_plane->config = config;

	exynos_plane_attach_zpos_property(&exynos_plane->base,
			   !(config->capabilities & EXYNOS_DRM_PLANE_CAP_ZPOS));
	exynos_plane_attach_rotation_property(dev, &exynos_plane->base);
	exynos_plane_attach_blend_properties(dev, exynos_plane);
	exynos_plane_attach_in_formats_property(dev, &exynos_plane->base,
						config->pixel_formats,
						config->num_pixel_formats);

	return 0;
}
