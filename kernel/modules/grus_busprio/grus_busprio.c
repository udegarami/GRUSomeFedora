// SPDX-License-Identifier: GPL-2.0-only
/*
 * Priorities on the memory bus and the multimedia bus of SDM670/SDM710, as in Android's sdm670-bus.dtsi.
 * The IOMMU's table lookups go first; without that the camera's raw output overflows now and then.
 * Only for kernels without the bus priorities patch in kernel/patches. Load it while the display is on
 * (at start-up), the multimedia bus has no clock otherwise.
 */
#include <linux/bitfield.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>

#define URGENCY_ON	BIT(3)
#define PRIORITY	GENMASK(6, 4)
#define OFF		BIT(24)

static const struct port { u32 address; u8 priority; bool urgency; } ports[] = {
	{ 0x01390008, 7, false },	/* acm_tcu: IOMMU table lookups */
	{ 0x01392008, 0, false }, { 0x01393008, 0, false },	/* processor */
	{ 0x01394008, 0, true }, { 0x01395008, 0, true },	/* camera and display */
	{ 0x01397008, 0, true },	/* video and others */
	{ 0x01398008, 0, true }, { 0x01399008, 0, true },	/* system bus */
	{ 0x0139a008, 0, false }, { 0x0139b008, 0, false },	/* graphics */
	{ 0x01749008, 0, true }, { 0x0174a008, 0, true }, { 0x0174b008, 0, true },	/* camera sf, hf0, hf1 */
	{ 0x0174c008, 0, true }, { 0x0174d008, 0, true }, { 0x0174e008, 0, true },	/* display 0, 1, rotator */
	{ 0x0174f008, 0, true }, { 0x01750008, 0, true }, { 0x01751008, 0, true },	/* video 0, 1, its processor */
};

static int __init grus_busprio_init(void)
{
	void __iomem *reg;
	int i, changed = 0;
	u32 old, new;

	if (!of_machine_is_compatible("qcom,sdm670") && !of_machine_is_compatible("qcom,sdm710"))
		return -ENODEV;

	for (i = 0; i < ARRAY_SIZE(ports); i++) {
		reg = ioremap(ports[i].address, 4);
		if (!reg)
			return -ENOMEM;
		old = readl(reg);
		new = (old & ~(URGENCY_ON | PRIORITY | OFF)) | FIELD_PREP(PRIORITY, ports[i].priority) |
		      (ports[i].urgency ? URGENCY_ON : 0);
		if (new != old) {
			writel(new, reg);
			changed++;
		}
		iounmap(reg);
	}
	pr_info("grus_busprio: %d of %zu bus priorities changed\n", changed, ARRAY_SIZE(ports));
	return 0;
}
module_init(grus_busprio_init);

static void __exit grus_busprio_exit(void) {}
module_exit(grus_busprio_exit);

MODULE_DESCRIPTION("Bus priorities of SDM670/SDM710 as on Android");
MODULE_LICENSE("GPL");
