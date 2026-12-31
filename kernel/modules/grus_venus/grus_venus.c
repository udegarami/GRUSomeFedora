// SPDX-License-Identifier: GPL-2.0-only
/* Switches on the video codec of the Mi 9 SE in the running kernel, until it's enabled in the device tree of the boot image */
#include <linux/module.h>
#include <linux/of.h>
#include "grus_venus_dtbo.h"

static int id;

static int __init grus_venus_init(void)
{
	const char *model = "";

	of_property_read_string(of_root, "model", &model);
	if (!strstr(model, "Grus"))
		return -ENODEV;
	return of_overlay_fdt_apply(grus_venus_dtbo, grus_venus_dtbo_len, &id, NULL);
}

static void __exit grus_venus_exit(void)
{
	of_overlay_remove(&id);
}

module_init(grus_venus_init);
module_exit(grus_venus_exit);
MODULE_DESCRIPTION("Video codec of the Xiaomi Mi 9 SE");
MODULE_LICENSE("GPL");
