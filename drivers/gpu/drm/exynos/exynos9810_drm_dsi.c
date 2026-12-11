/*
 * Exynos9810 MIPI-DSI (DSIM) DRM Encoder / Connector driver
 *
 * Based on drivers/gpu/drm/exynos/exynos_drm_dsi.c and
 * drivers/video/fbdev/exynos/dpu_9810/dsim_drv.c.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published by
 * the Free Software Foundation.
 */

#include <drm/drmP.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_mipi_dsi.h>

#include <linux/clk.h>
#include <linux/component.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>

#include "exynos_drm_crtc.h"
#include "exynos_drm_drv.h"

/* Samsung Galaxy Note 10 Lite (SM-N770F) S6E3FA9 1080x2400@60Hz AMOLED */
static const struct drm_display_mode s6e3fa9_default_mode = {
	.clock = 162000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 16,
	.hsync_end = 1080 + 16 + 16,
	.htotal = 1080 + 16 + 16 + 16,
	.vdisplay = 2400,
	.vsync_start = 2400 + 8,
	.vsync_end = 2400 + 8 + 4,
	.vtotal = 2400 + 8 + 4 + 4,
	.vrefresh = 60,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

struct exynos9810_dsi {
	struct drm_encoder	encoder;
	struct mipi_dsi_host	dsi_host;
	struct drm_connector	connector;
	struct drm_property	*adj_fps_prop;
	u64			adjusted_fps;
	struct device		*dev;
	void __iomem		*reg_base;
	void __iomem		*phy_base;
	struct clk		*aclk;
	struct phy		*phy;
	bool			enabled;
};

#define encoder_to_dsi9810(e)	container_of(e, struct exynos9810_dsi, encoder)
#define connector_to_dsi9810(c)	container_of(c, struct exynos9810_dsi, connector)

static ssize_t exynos9810_dsi_host_transfer(struct mipi_dsi_host *host,
					    const struct mipi_dsi_msg *msg)
{
	return msg->tx_len;
}

static int exynos9810_dsi_host_attach(struct mipi_dsi_host *host,
				      struct mipi_dsi_device *device)
{
	return 0;
}

static int exynos9810_dsi_host_detach(struct mipi_dsi_host *host,
				      struct mipi_dsi_device *device)
{
	return 0;
}

static const struct mipi_dsi_host_ops exynos9810_dsi_host_ops = {
	.attach = exynos9810_dsi_host_attach,
	.detach = exynos9810_dsi_host_detach,
	.transfer = exynos9810_dsi_host_transfer,
};

static enum drm_connector_status
exynos9810_dsi_detect(struct drm_connector *connector, bool force)
{
	return connector_status_connected;
}

static void exynos9810_dsi_connector_destroy(struct drm_connector *connector)
{
	drm_connector_unregister(connector);
	drm_connector_cleanup(connector);
}

static int exynos9810_dsi_connector_atomic_get_property(
					struct drm_connector *connector,
					const struct drm_connector_state *state,
					struct drm_property *property,
					uint64_t *val)
{
	struct exynos9810_dsi *dsi = connector_to_dsi9810(connector);

	if (property == dsi->adj_fps_prop) {
		*val = dsi->adjusted_fps;
		return 0;
	}

	return -EINVAL;
}

static int exynos9810_dsi_connector_atomic_set_property(
					struct drm_connector *connector,
					struct drm_connector_state *state,
					struct drm_property *property,
					uint64_t val)
{
	struct exynos9810_dsi *dsi = connector_to_dsi9810(connector);

	if (property == dsi->adj_fps_prop) {
		dsi->adjusted_fps = val;
		return 0;
	}

	return -EINVAL;
}

static const struct drm_connector_funcs exynos9810_dsi_connector_funcs = {
	.dpms = drm_atomic_helper_connector_dpms,
	.detect = exynos9810_dsi_detect,
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = exynos9810_dsi_connector_destroy,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
	.atomic_get_property = exynos9810_dsi_connector_atomic_get_property,
	.atomic_set_property = exynos9810_dsi_connector_atomic_set_property,
};

static int exynos9810_dsi_get_modes(struct drm_connector *connector)
{
	struct drm_display_mode *mode;

	mode = drm_mode_duplicate(connector->dev, &s6e3fa9_default_mode);
	if (!mode)
		return 0;

	mode->width_mm = 69;
	mode->height_mm = 154;
	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = 69;
	connector->display_info.height_mm = 154;

	return 1;
}

static const struct drm_connector_helper_funcs exynos9810_dsi_connector_helper_funcs = {
	.get_modes = exynos9810_dsi_get_modes,
};

static void exynos9810_dsi_enable(struct drm_encoder *encoder)
{
	struct exynos9810_dsi *dsi = encoder_to_dsi9810(encoder);

	if (dsi->enabled)
		return;

	pm_runtime_get_sync(dsi->dev);
	if (!IS_ERR_OR_NULL(dsi->aclk))
		clk_prepare_enable(dsi->aclk);
	dsi->enabled = true;
}

static void exynos9810_dsi_disable(struct drm_encoder *encoder)
{
	struct exynos9810_dsi *dsi = encoder_to_dsi9810(encoder);

	if (!dsi->enabled)
		return;

	if (!IS_ERR_OR_NULL(dsi->aclk))
		clk_disable_unprepare(dsi->aclk);
	pm_runtime_put_sync(dsi->dev);
	dsi->enabled = false;
}

static const struct drm_encoder_helper_funcs exynos9810_dsi_encoder_helper_funcs = {
	.enable = exynos9810_dsi_enable,
	.disable = exynos9810_dsi_disable,
};

static const struct drm_encoder_funcs exynos9810_dsi_encoder_funcs = {
	.destroy = drm_encoder_cleanup,
};

static int exynos9810_dsi_create_connector(struct drm_encoder *encoder)
{
	struct exynos9810_dsi *dsi = encoder_to_dsi9810(encoder);
	struct drm_connector *connector = &dsi->connector;
	int ret;

	connector->polled = DRM_CONNECTOR_POLL_HPD;

	ret = drm_connector_init(encoder->dev, connector,
				 &exynos9810_dsi_connector_funcs,
				 DRM_MODE_CONNECTOR_DSI);
	if (ret) {
		DRM_ERROR("exynos9810_dsi: connector_init failed (%d)\n", ret);
		return ret;
	}

	drm_connector_helper_add(connector, &exynos9810_dsi_connector_helper_funcs);
	drm_mode_connector_attach_encoder(connector, encoder);

	dsi->adj_fps_prop = drm_property_create_range(encoder->dev, 0,
						      "adjusted_fps", 0, 120);
	if (dsi->adj_fps_prop)
		drm_object_attach_property(&connector->base, dsi->adj_fps_prop,
					   dsi->adjusted_fps);

	return 0;
}

static int exynos9810_dsi_bind(struct device *dev, struct device *master,
			       void *data)
{
	struct drm_encoder *encoder = dev_get_drvdata(dev);
	struct exynos9810_dsi *dsi = encoder_to_dsi9810(encoder);
	struct drm_device *drm_dev = data;
	int ret;

	ret = exynos_drm_crtc_get_pipe_from_type(drm_dev,
						 EXYNOS_DISPLAY_TYPE_LCD);
	if (ret < 0)
		return ret;

	encoder->possible_crtcs = 1 << ret;

	ret = drm_encoder_init(drm_dev, encoder, &exynos9810_dsi_encoder_funcs,
			       DRM_MODE_ENCODER_DSI, NULL);
	if (ret) {
		DRM_ERROR("exynos9810_dsi: drm_encoder_init failed (%d)\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &exynos9810_dsi_encoder_helper_funcs);

	ret = exynos9810_dsi_create_connector(encoder);
	if (ret) {
		drm_encoder_cleanup(encoder);
		return ret;
	}

	ret = mipi_dsi_host_register(&dsi->dsi_host);
	if (ret) {
		DRM_ERROR("exynos9810_dsi: mipi_dsi_host_register failed (%d)\n", ret);
		drm_connector_cleanup(&dsi->connector);
		drm_encoder_cleanup(encoder);
		return ret;
	}

	dev_info(dev, "bound DSIM encoder/connector (DSI-1, 1080x2400@60Hz)\n");
	return 0;
}

static void exynos9810_dsi_unbind(struct device *dev, struct device *master,
				  void *data)
{
	struct drm_encoder *encoder = dev_get_drvdata(dev);
	struct exynos9810_dsi *dsi = encoder_to_dsi9810(encoder);

	exynos9810_dsi_disable(encoder);
	mipi_dsi_host_unregister(&dsi->dsi_host);
}

static const struct component_ops exynos9810_dsi_component_ops = {
	.bind = exynos9810_dsi_bind,
	.unbind = exynos9810_dsi_unbind,
};

static int exynos9810_dsi_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct exynos9810_dsi *dsi;
	int ret;

	dsi = devm_kzalloc(dev, sizeof(*dsi), GFP_KERNEL);
	if (!dsi)
		return -ENOMEM;

	dsi->dev = dev;
	dsi->adjusted_fps = 60;
	dsi->dsi_host.ops = &exynos9810_dsi_host_ops;
	dsi->dsi_host.dev = dev;
	dsi->enabled = true;

	dev_set_drvdata(dev, &dsi->encoder);

	ret = component_add(dev, &exynos9810_dsi_component_ops);
	if (ret)
		return ret;

	dev_info(dev, "exynos9810 DRM DSIM virtual bridge probed\n");
	return 0;
}

static int exynos9810_dsi_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &exynos9810_dsi_component_ops);
	return 0;
}

struct platform_driver exynos9810_dsi_driver = {
	.probe = exynos9810_dsi_probe,
	.remove = exynos9810_dsi_remove,
	.driver = {
		.name = "exynos9810-drm-dsi",
		.owner = THIS_MODULE,
	},
};
