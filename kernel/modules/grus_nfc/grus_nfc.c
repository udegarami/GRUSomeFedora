// SPDX-License-Identifier: GPL-2.0-only
/* Describes the NFC chip of the Mi 9 SE to the running kernel, until it is in the device tree of the boot image */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/unaligned.h>
#include "grus_nfc_dtbo.h"

#define TLMM_MARK 0xfeed0001

static int id;

static int __init grus_nfc_init(void)
{
	const char *model = "";
	struct device_node *np;
	phandle tlmm;
	u8 *blob;
	int i, n = 0, ret;

	/* The compatible string is the generic one which the boot loader wants */
	of_property_read_string(of_root, "model", &model);
	if (!strstr(model, "Grus"))
		return -ENODEV;
	/* Newer boot images describe the chip themselves: nothing to do */
	np = of_find_node_by_path("/soc@0/geniqup@8c0000/i2c@88c000/nfc@28");
	if (np) {
		of_node_put(np);
		return 0;
	}
	np = of_find_node_by_path("/soc@0/pinctrl@3400000");
	tlmm = np ? np->phandle : 0;
	of_node_put(np);
	if (!tlmm)
		return -ENODEV;

	blob = kmemdup(grus_nfc_dtbo, grus_nfc_dtbo_len, GFP_KERNEL);
	if (!blob)
		return -ENOMEM;
	for (i = 0; i + 4 <= grus_nfc_dtbo_len; i += 4) {
		if (get_unaligned_be32(blob + i) == TLMM_MARK) {
			put_unaligned_be32(tlmm, blob + i);
			n++;
		}
	}
	if (n != 3) {
		pr_err("grus_nfc: %d places for the pin controller, expected 3\n", n);
		kfree(blob);
		return -EINVAL;
	}
	ret = of_overlay_fdt_apply(blob, grus_nfc_dtbo_len, &id, NULL);
	kfree(blob);
	if (ret && id)
		of_overlay_remove(&id);
	return ret;
}

static void __exit grus_nfc_exit(void)
{
	if (id)
		of_overlay_remove(&id);
}

module_init(grus_nfc_init);
module_exit(grus_nfc_exit);
MODULE_DESCRIPTION("Xiaomi Mi 9 SE: NFC chip for the running kernel");
MODULE_LICENSE("GPL");
