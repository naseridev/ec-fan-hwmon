// SPDX-License-Identifier: GPL-3.0-only
/*
 * Generic ACPI EC Fan Tachometer hwmon Driver
 *
 * Strictly read-only driver that reads laptop fan tachometer registers
 * from the ACPI Embedded Controller (EC) via ec_read() and exposes them
 * through the standard Linux hwmon interface.
 */

#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/hwmon.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/string.h>

#define DRIVER_NAME "ec_fan_hwmon"

/* Supported RPM conversion formulas */
enum rpm_mode
{
	RPM_MODE_PERIOD = 0, /* RPM = factor / raw */
	RPM_MODE_LINEAR,	 /* RPM = raw * factor */
};

/* Per-laptop EC register layout and conversion configuration */
struct ec_fan_config
{
	int fan1_reg;
	int fan2_reg;
	int reg_width;
	bool big_endian;
	enum rpm_mode mode;
	unsigned int factor;
	const char *fan1_label;
	const char *fan2_label;
};

/* Module parameters (override DMI auto-detection when fan1_reg or fan2_reg >= 0) */
static int fan1_reg = -1;
module_param(fan1_reg, int, 0444);
MODULE_PARM_DESC(fan1_reg, "EC register address for Fan 1 (e.g. 0x66, -1 to disable)");

static int fan2_reg = -1;
module_param(fan2_reg, int, 0444);
MODULE_PARM_DESC(fan2_reg, "EC register address for Fan 2 (e.g. 0x68, -1 to disable)");

static int reg_width = 16;
module_param(reg_width, int, 0444);
MODULE_PARM_DESC(reg_width, "Register width in bits: 8 or 16 (default: 16)");

static bool big_endian;
module_param(big_endian, bool, 0444);
MODULE_PARM_DESC(big_endian, "Use big-endian byte order for 16-bit reads (default: false)");

static char *mode = "period";
module_param(mode, charp, 0444);
MODULE_PARM_DESC(mode, "RPM formula: 'period' (factor/raw) or 'linear' (raw*factor)");

static unsigned int factor = 2156220;
module_param(factor, uint, 0444);
MODULE_PARM_DESC(factor, "Conversion factor (default: 2156220)");

static char *fan1_label = "CPU Fan";
module_param(fan1_label, charp, 0444);
MODULE_PARM_DESC(fan1_label, "Label for Fan 1 (default: CPU Fan)");

static char *fan2_label = "GPU Fan";
module_param(fan2_label, charp, 0444);
MODULE_PARM_DESC(fan2_label, "Label for Fan 2 (default: GPU Fan)");

/* Built-in laptop profiles */
static const struct ec_fan_config cfg_asus_fx506lh = {
	.fan1_reg = 0x66,
	.fan2_reg = 0x68,
	.reg_width = 16,
	.big_endian = false,
	.mode = RPM_MODE_PERIOD,
	.factor = 2156220,
	.fan1_label = "CPU Fan",
	.fan2_label = "GPU Fan",
};

static const struct ec_fan_config cfg_lenovo_81y3 = {
	.fan1_reg = 0x06, /* DSDT ERAX field FANS (8-bit linear, raw * 100) */
	.fan2_reg = -1,
	.reg_width = 8,
	.big_endian = false,
	.mode = RPM_MODE_LINEAR,
	.factor = 100,
	.fan1_label = "CPU Fan",
	.fan2_label = "GPU Fan",
};

/* DMI match table for automatic laptop detection */
static const struct dmi_system_id ec_fan_dmi_table[] = {
	{
		.ident = "ASUS TUF Gaming F15 FX506LH",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "ASUSTeK COMPUTER INC."),
			DMI_MATCH(DMI_PRODUCT_NAME, "ASUS TUF Gaming F15 FX506LH"),
		},
		.driver_data = (void *)&cfg_asus_fx506lh,
	},
	{
		.ident = "Lenovo IdeaPad L3 15IML05",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "LENOVO"),
			DMI_MATCH(DMI_PRODUCT_NAME, "81Y3"),
			DMI_MATCH(DMI_PRODUCT_VERSION, "IdeaPad L3 15IML05"),
		},
		.driver_data = (void *)&cfg_lenovo_81y3,
	},
	{}};
MODULE_DEVICE_TABLE(dmi, ec_fan_dmi_table);

static struct ec_fan_config active_cfg;
static struct platform_device *ec_fan_pdev;

/* Read raw tachometer register(s) from EC and convert to RPM */
static int ec_fan_read_rpm(int reg, long *val)
{
	u8 b0, b1;
	u16 raw;
	int ret;

	if (reg < 0 || (active_cfg.reg_width == 16 ? reg > 0xfe : reg > 0xff))
		return -EINVAL;

	ret = ec_read(reg, &b0);
	if (ret)
		return ret;

	if (active_cfg.reg_width == 8)
	{
		raw = b0;
	}
	else
	{
		ret = ec_read(reg + 1, &b1);
		if (ret)
			return ret;
		raw = active_cfg.big_endian ? ((u16)b0 << 8) | b1 : ((u16)b1 << 8) | b0;
	}

	/* Treat 0 (or 0xffff for 16-bit period counters) as fan stopped */
	if (raw == 0 || (active_cfg.reg_width == 16 && raw == 0xffff))
	{
		*val = 0;
		return 0;
	}

	if (active_cfg.mode == RPM_MODE_LINEAR)
		*val = (long)raw * active_cfg.factor;
	else
		*val = active_cfg.factor / raw;

	return 0;
}

/* hwmon callbacks */
static umode_t ec_fan_is_visible(const void *data, enum hwmon_sensor_types type,
								 u32 attr, int channel)
{
	if (type != hwmon_fan)
		return 0;

	if (channel == 0 && active_cfg.fan1_reg < 0)
		return 0;
	if (channel == 1 && active_cfg.fan2_reg < 0)
		return 0;

	if (attr == hwmon_fan_input || attr == hwmon_fan_label)
		return 0444;

	return 0;
}

static int ec_fan_read(struct device *dev, enum hwmon_sensor_types type,
					   u32 attr, int channel, long *val)
{
	if (type != hwmon_fan || attr != hwmon_fan_input)
		return -EOPNOTSUPP;

	if (channel == 0)
		return ec_fan_read_rpm(active_cfg.fan1_reg, val);
	if (channel == 1)
		return ec_fan_read_rpm(active_cfg.fan2_reg, val);

	return -EOPNOTSUPP;
}

static int ec_fan_read_string(struct device *dev, enum hwmon_sensor_types type,
							  u32 attr, int channel, const char **str)
{
	if (type != hwmon_fan || attr != hwmon_fan_label)
		return -EOPNOTSUPP;

	*str = (channel == 0) ? active_cfg.fan1_label : active_cfg.fan2_label;
	return 0;
}

static const struct hwmon_channel_info *const ec_fan_info[] = {
	HWMON_CHANNEL_INFO(fan,
					   HWMON_F_INPUT | HWMON_F_LABEL,
					   HWMON_F_INPUT | HWMON_F_LABEL),
	NULL};

static const struct hwmon_ops ec_fan_hwmon_ops = {
	.is_visible = ec_fan_is_visible,
	.read = ec_fan_read,
	.read_string = ec_fan_read_string,
};

static const struct hwmon_chip_info ec_fan_chip_info = {
	.ops = &ec_fan_hwmon_ops,
	.info = ec_fan_info,
};

/* Module initialization and cleanup */
static int __init ec_fan_init(void)
{
	const struct dmi_system_id *dmi_id;
	struct device *hwmon_dev;

	if (fan1_reg >= 0 || fan2_reg >= 0)
	{
		if (reg_width != 8 && reg_width != 16)
		{
			pr_err(DRIVER_NAME ": reg_width must be 8 or 16\n");
			return -EINVAL;
		}
		active_cfg.fan1_reg = fan1_reg;
		active_cfg.fan2_reg = fan2_reg;
		active_cfg.reg_width = reg_width;
		active_cfg.big_endian = big_endian;
		active_cfg.mode = (mode && !strcmp(mode, "linear")) ? RPM_MODE_LINEAR : RPM_MODE_PERIOD;
		active_cfg.factor = factor;
		active_cfg.fan1_label = fan1_label;
		active_cfg.fan2_label = fan2_label;
		pr_info(DRIVER_NAME ": using custom parameters (fan1=0x%x, fan2=0x%x)\n",
				fan1_reg, fan2_reg);
	}
	else
	{
		dmi_id = dmi_first_match(ec_fan_dmi_table);
		if (!dmi_id)
		{
			pr_info(DRIVER_NAME ": no matching DMI profile and no registers provided\n");
			return -ENODEV;
		}
		active_cfg = *(const struct ec_fan_config *)dmi_id->driver_data;
		pr_info(DRIVER_NAME ": matched DMI profile '%s'\n", dmi_id->ident);
	}

	ec_fan_pdev = platform_device_register_simple(DRIVER_NAME, -1, NULL, 0);
	if (IS_ERR(ec_fan_pdev))
		return PTR_ERR(ec_fan_pdev);

	hwmon_dev = devm_hwmon_device_register_with_info(&ec_fan_pdev->dev,
													 "ec_fan", NULL,
													 &ec_fan_chip_info, NULL);
	if (IS_ERR(hwmon_dev))
	{
		platform_device_unregister(ec_fan_pdev);
		return PTR_ERR(hwmon_dev);
	}

	return 0;
}

static void __exit ec_fan_exit(void)
{
	platform_device_unregister(ec_fan_pdev);
}

module_init(ec_fan_init);
module_exit(ec_fan_exit);

MODULE_AUTHOR("Nima <naseridev@gmail.com>");
MODULE_DESCRIPTION("Generic ACPI EC Fan Tachometer hwmon Driver");
MODULE_LICENSE("GPL");