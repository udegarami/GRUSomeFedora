// SPDX-License-Identifier: GPL-2.0-only
/* Describes the flash LEDs of the Mi 9 SE to the running kernel, until they are in the device tree of the boot image */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/spmi.h>
#include "grus_flash_dtbo.h"

static int id;

static int __init grus_flash_init(void)
{
	const char *model = "";
	struct platform_device *pdev;
	struct spmi_device *pmic;
	struct device_node *np;
	int ret;

	/* The compatible string is the generic one which the boot loader wants */
	of_property_read_string(of_root, "model", &model);
	if (!strstr(model, "Grus"))
		return -ENODEV;
	/* Newer boot images describe the LEDs themselves: nothing to do */
	np = of_find_node_by_path("/soc@0/spmi@c440000/pmic@3/led-controller@d300");
	if (np && of_device_is_available(np)) {
		of_node_put(np);
		return 0;
	}
	of_node_put(np);
	ret = of_overlay_fdt_apply(grus_flash_dtbo, grus_flash_dtbo_len, &id, NULL);
	if (ret)
		return ret;

	/* The overlay code only knows platform devices as parents, but the driver needs the PMIC as its parent */
	np = of_find_node_by_path("/soc@0/spmi@c440000/pmic@3/led-controller@d300");
	pmic = np ? spmi_find_device_by_of_node(np->parent) : NULL;
	pdev = np ? of_find_device_by_node(np) : NULL;
	if (pdev) {
		of_platform_device_destroy(&pdev->dev, NULL);
		put_device(&pdev->dev);
	}
	if (!pmic || !of_platform_device_create(np, NULL, &pmic->dev)) {
		pr_err("grus_flash: no device for the flash LEDs\n");
		of_overlay_remove(&id);
		ret = -ENODEV;
	}
	if (pmic)
		put_device(&pmic->dev);
	of_node_put(np);
	return ret;
}

static void __exit grus_flash_exit(void)
{
	if (id)
		of_overlay_remove(&id);
}

module_init(grus_flash_init);
module_exit(grus_flash_exit);
MODULE_DESCRIPTION("Flash LEDs of the Xiaomi Mi 9 SE");
MODULE_SOFTDEP("post: leds-qcom-flash");
MODULE_LICENSE("GPL");
