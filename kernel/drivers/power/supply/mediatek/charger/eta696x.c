// SPDX-License-Identifier: GPL-2.0
/*
 * ETA696X single cell switching charger driver
 *
 * Copyright (C) 2020 MediaTek Inc.
 *
 * This driver was written for a self built MT6771 (k71v1_64_bsp) 4.14.186
 * kernel whose stock firmware drives an ETA Solution "ETA696X" charger IC
 * through the MediaTek charger_class framework.  No ETA696X source was ever
 * published, therefore this file is derived from two independent sources:
 *
 *  1. drivers/power/supply/mediatek/charger/bq25601.c  (MediaTek, GPL-2.0)
 *     The stock ETA696X driver was clearly a copy of it: the stock kernel
 *     image still contains its log strings
 *       "[eta696x_init] init start with i2c DTS"
 *       "[eta696x_init] Success to register eta696x i2c driver."
 *       "eta696x-user" / "eta696x_access" / "mediatek,eta696x_chg_driver"
 *     which are byte identical to bq25601.c's messages.  The overall
 *     file layout (init/probe/dump/user access) is therefore kept.
 *
 *  2. Reverse engineering of the stock kernel image
 *     (/home/qkqisjl/work/orig_kernel.bin, 4.14.186, linked at
 *      0xffffff8008080000, i.e. vaddr = file offset + K,
 *      K = 0xffffff8008080000).
 *     eta696x_i2c_probe() lives at file offset 0xa60c78 and contains the
 *     board hardware init sequence which is reproduced verbatim in
 *     eta696x_init_seq[] below.  The register read/write helpers are at
 *     file offsets 0xa60138 (read) and 0xa602e8 (write) and take
 *     (reg, val, mask_right_aligned, shift).
 *
 * Everything that came out of the binary is marked "RE:" in the comments.
 * Everything that is a guess is marked "GUESS:".
 */

#include <linux/types.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/platform_device.h>
#include <linux/i2c.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/power_supply.h>
#include <linux/string.h>

#include "eta696x.h"
#include "mtk_charger_intf.h"

/**********************************************************************
 *  Module parameters (all of them are emergency escape hatches)
 **********************************************************************/

/*
 * Default I2C slave address.  ETA6953/ETA696X are BQ2589x register
 * compatible parts and use 0x6B (7 bit address).  THIS ADDRESS IS A GUESS:
 * the stock DTB node ("eta696x" under /) has no "reg" property, all I2C
 * device nodes are supplied by a dtbo overlay which is not part of boot_a,
 * so the address could not be recovered from the binary.  When the driver
 * is instantiated through a normal i2c device tree node the "reg" property
 * is used instead and this parameter is ignored.
 */
static unsigned short eta696x_slave_addr = 0x6B;
module_param(eta696x_slave_addr, ushort, 0644);
MODULE_PARM_DESC(eta696x_slave_addr,
	"I2C slave address used for the root-node fallback path (default 0x6b)");

/*
 * I2C bus used by the root-node fallback path (see eta696x_plt_probe()).
 * -1  : scan bus 0..7 and bind to the first bus where the chip answers
 * >=0 : only try this bus number
 */
static int eta696x_i2c_bus = -1;
module_param(eta696x_i2c_bus, int, 0644);
MODULE_PARM_DESC(eta696x_i2c_bus,
	"I2C bus number for the root-node fallback path, -1 = auto scan 0..7");

/*
 * Do not touch the charger IC at all during probe.  Useful when the
 * hardware init sequence turns out to be wrong for a board revision.
 */
static bool eta696x_skip_hw_init;
module_param(eta696x_skip_hw_init, bool, 0644);
MODULE_PARM_DESC(eta696x_skip_hw_init,
	"1 = skip the reverse engineered hardware init sequence (default 0)");

/*
 * Force CHG_CONFIG=1 at the end of probe.  Kept at 0 by default: the
 * charger_class framework (mtk_switch_charging) is supposed to decide when
 * charging is enabled.  Set to 1 only for bring-up debugging.
 */
static bool eta696x_force_enable;
module_param(eta696x_force_enable, bool, 0644);
MODULE_PARM_DESC(eta696x_force_enable,
	"1 = force charging enabled at probe time (default 0)");

#define ETA696X_MAX_I2C_BUS	7

/**********************************************************************
 *  Driver data
 **********************************************************************/

struct eta696x_info {
	struct charger_device *chg_dev;
	struct charger_properties chg_props;
	struct i2c_client *client;
	struct device *dev;
	const char *chg_dev_name;
	const char *alias_name;
};

static DEFINE_MUTEX(eta696x_i2c_access);
static DEFINE_MUTEX(eta696x_access_lock);

static struct i2c_client *g_eta_client;
static struct eta696x_info *g_eta_info;
static bool g_eta_hw_exist;
static unsigned char g_eta_reg_value;

static const struct i2c_device_id eta696x_i2c_id[] = {
	{"eta696x", 0},
	{}
};
MODULE_DEVICE_TABLE(i2c, eta696x_i2c_id);

/**********************************************************************
 *  I2C register access
 **********************************************************************/

static int eta696x_read_byte(unsigned char cmd, unsigned char *returnData)
{
	struct i2c_client *client = g_eta_client;
	struct i2c_msg msgs[2];
	int ret, retries = 3;

	if (client == NULL)
		return -ENODEV;

	msgs[0].addr = client->addr;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &cmd;
	msgs[1].addr = client->addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = 1;
	msgs[1].buf = returnData;

	mutex_lock(&eta696x_i2c_access);
	do {
		ret = i2c_transfer(client->adapter, msgs, 2);
	} while (ret != 2 && --retries > 0);
	mutex_unlock(&eta696x_i2c_access);

	if (ret != 2) {
		pr_err("%s: read reg 0x%02x failed (%d)\n", __func__, cmd, ret);
		return -EIO;
	}

	return 0;
}

static int eta696x_write_byte(unsigned char cmd, unsigned char writeData)
{
	struct i2c_client *client = g_eta_client;
	unsigned char buf[2];
	int ret, retries = 3;

	if (client == NULL)
		return -ENODEV;

	buf[0] = cmd;
	buf[1] = writeData;

	mutex_lock(&eta696x_i2c_access);
	do {
		ret = i2c_master_send(client, buf, 2);
	} while (ret != 2 && --retries > 0);
	mutex_unlock(&eta696x_i2c_access);

	if (ret != 2) {
		pr_err("%s: write reg 0x%02x failed (%d)\n", __func__, cmd, ret);
		return -EIO;
	}

	return 0;
}

/*
 * RE: reverse counterpart of the stock helper at file offset 0xa602e8.
 * Read-modify-write one field, mask is right aligned, SHIFT is the LSB.
 */
static int eta696x_config_interface(unsigned char RegNum, unsigned char val,
				    unsigned char MASK, unsigned char SHIFT)
{
	unsigned char data = 0;
	int ret;

	mutex_lock(&eta696x_access_lock);
	ret = eta696x_read_byte(RegNum, &data);
	if (ret < 0)
		goto out;

	data &= ~(MASK << SHIFT);
	data |= (val & MASK) << SHIFT;

	ret = eta696x_write_byte(RegNum, data);
out:
	mutex_unlock(&eta696x_access_lock);
	pr_debug("[%s] Reg[0x%x]=0x%x (mask 0x%x shift %d)\n", __func__,
		 RegNum, data, MASK, SHIFT);
	return ret;
}

/* RE: reverse counterpart of the stock helper at file offset 0xa60138 */
static int eta696x_read_interface(unsigned char RegNum, unsigned char *val,
				  unsigned char MASK, unsigned char SHIFT)
{
	unsigned char data = 0;
	int ret;

	ret = eta696x_read_byte(RegNum, &data);
	if (ret < 0)
		return ret;

	*val = (data & (MASK << SHIFT)) >> SHIFT;
	return 0;
}

/* raw register dump helper used by the sysfs access node */
static int eta696x_reg_config_interface(unsigned char RegNum, unsigned char val)
{
	return eta696x_write_byte(RegNum, val);
}

/**********************************************************************
 *  Field setters (only the fields this driver really uses)
 **********************************************************************/

static int eta696x_set_en_hiz(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG00, val,
					REG00_ENHIZ_MASK, REG00_ENHIZ_SHIFT);
}

static int eta696x_set_iinlim(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG00, val,
					REG00_IINLIM_MASK, REG00_IINLIM_SHIFT);
}

static int eta696x_set_chg_config(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG01, val,
					REG01_CHG_CONFIG_MASK,
					REG01_CHG_CONFIG_SHIFT);
}

static int eta696x_set_otg_config(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG01, val,
					REG01_OTG_CONFIG_MASK,
					REG01_OTG_CONFIG_SHIFT);
}

static int eta696x_set_wdt_rst(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG01, val,
					REG01_WDT_RESET_MASK,
					REG01_WDT_RESET_SHIFT);
}

static int eta696x_set_ichg(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG02, val,
					REG02_ICHG_MASK, REG02_ICHG_SHIFT);
}

static int eta696x_set_iterm(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG03, val,
					REG03_ITERM_MASK, REG03_ITERM_SHIFT);
}

static int eta696x_set_vreg(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG04, val,
					REG04_VREG_MASK, REG04_VREG_SHIFT);
}

static int eta696x_set_en_term(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG05, val,
					REG05_EN_TERM_MASK,
					REG05_EN_TERM_SHIFT);
}

static int eta696x_set_watchdog(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG05, val,
					REG05_WDT_MASK, REG05_WDT_SHIFT);
}

static int eta696x_set_en_timer(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG05, val,
					REG05_EN_TIMER_MASK,
					REG05_EN_TIMER_SHIFT);
}

static int eta696x_set_vindpm(unsigned int val)
{
	return eta696x_config_interface(ETA696X_REG06, val,
					REG06_VINDPM_MASK,
					REG06_VINDPM_SHIFT);
}

/**********************************************************************
 *  RE: hardware init sequence, copied 1:1 from eta696x_i2c_probe
 *      (stock image file offset 0xa60cc4 .. 0xa60e48)
 **********************************************************************/

struct eta696x_init_reg {
	unsigned char reg;
	unsigned char val;
	unsigned char mask;
	unsigned char shift;
	const char *note;
};

static const struct eta696x_init_reg eta696x_init_seq[] = {
	/* 0xa60cdc */ {0x00, 0x0, 0x1, 0x7, "ENHIZ=0 (leave HIZ mode)"},
	/* 0xa60cfc */ {0x06, 0x5, 0xf, 0x0, "VINDPM=4400mV"},
	/* 0xa60d24 */ {0x0b, 0x1, 0x1, 0x7, "REG_RESET=1 (soft reset)"},
	/* 0xa60d48 */ {0x01, 0x1, 0x1, 0x6, "WDT_RESET=1"},
	/* 0xa60d6c */ {0x01, 0x5, 0x7, 0x1, "SYS_MINV=3.5V"},
	/* 0xa60d90 */ {0x03, 0x8, 0xf, 0x4, "IPRECHG=540mA"},
	/* 0xa60db4 */ {0x03, 0x5, 0xf, 0x0, "ITERM=360mA"},
	/* 0xa60dd8 */ {0x04, 0x11, 0x1f, 0x3, "VREG=4400mV"},
	/* 0xa60df8 */ {0x01, 0x0, 0x1, 0x7, "PFM_DIS=0 (PFM on)"},
	/* 0xa60e18 */ {0x02, 0x0, 0x1, 0x6, "Q1_FULLON=0"},
	/* 0xa60e30 */ {0x01, 0x1, 0x1, 0x0, "MIN_VBAT_SEL=1 (2.8V)"},
	/* 0xa60e48 */ {0x04, 0x1, 0x1, 0x0, "VRECHG=1 (200mV)"},
	/* 0xa60e68 */ {0x05, 0x1, 0x1, 0x7, "EN_TERM=1"},
	/* 0xa60e88 */ {0x05, 0x0, 0x3, 0x4, "WDT disabled"},
	/* 0xa60ea8 */ {0x05, 0x0, 0x1, 0x3, "EN_TIMER=0 (safety timer off)"},
	/* 0xa60ec8 */ {0x0a, 0x0, 0x3, 0x0, "VINDPM/IINDPM int unmasked"},
};

static unsigned int eta696x_hw_component_detect(void)
{
	unsigned char val = 0;
	int ret;

	/* RE: stock code reads REG0B and treats 0 as "no chip" */
	ret = eta696x_read_interface(ETA696X_REG0B, &val, 0xFF, 0x0);
	if (ret < 0) {
		g_eta_hw_exist = false;
		pr_info("[%s] i2c read failed, no ETA696X\n", __func__);
		return ret;
	}

	g_eta_hw_exist = (val != 0);
	pr_info("[%s] exist=%d, Reg[0x0B]=0x%x (PN=0x%x rev=0x%x)\n",
		__func__, g_eta_hw_exist, val,
		(val & REG0B_PN_MASK) >> REG0B_PN_SHIFT,
		(val & REG0B_DEV_REV_MASK) >> REG0B_DEV_REV_SHIFT);

	return 0;
}

static int eta696x_hw_init(void)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(eta696x_init_seq); i++) {
		const struct eta696x_init_reg *r = &eta696x_init_seq[i];

		ret = eta696x_config_interface(r->reg, r->val, r->mask,
					       r->shift);
		if (ret < 0) {
			pr_err("[%s] step %d (reg 0x%02x) failed %d\n",
			       __func__, i, r->reg, ret);
			return ret;
		}
		pr_debug("[%s] step %d reg 0x%02x <= 0x%x : %s\n", __func__,
			 i, r->reg, r->val, r->note);

		/*
		 * Delay after the soft reset, otherwise the following
		 * writes are lost.  This delay is NOT in the stock code
		 * as far as it could be decoded, it is added for safety.
		 */
		if (r->reg == ETA696X_REG0B && r->shift == 7)
			msleep(20);
	}

	pr_info("[%s] hardware init done\n", __func__);
	return 0;
}

/**********************************************************************
 *  charger_ops
 **********************************************************************/

static int eta696x_dump_registers(struct charger_device *chg_dev)
{
	unsigned char val = 0;
	int i, ret;

	pr_info("[eta696x] register dump:\n");
	for (i = 0; i < ETA696X_REG_NUM; i++) {
		ret = eta696x_read_byte(i, &val);
		if (ret < 0) {
			pr_info("[eta696x] read 0x%02x failed\n", i);
			continue;
		}
		pr_info("[eta696x] [0x%02x]=0x%02x\n", i, val);
	}
	return 0;
}

static int eta696x_enable_charging(struct charger_device *chg_dev, bool en)
{
	pr_info("[%s] en=%d\n", __func__, en);

	if (en) {
		eta696x_set_en_hiz(0x0);
		return eta696x_set_chg_config(0x1);
	}

	return eta696x_set_chg_config(0x0);
}

static int eta696x_is_charging_enabled(struct charger_device *chg_dev, bool *en)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG01, &val,
				     REG01_CHG_CONFIG_MASK,
				     REG01_CHG_CONFIG_SHIFT);
	if (ret < 0)
		return ret;

	*en = (val != 0);
	return 0;
}

static int eta696x_get_charging_current(struct charger_device *chg_dev,
					u32 *uA)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG02, &val, REG02_ICHG_MASK,
				     REG02_ICHG_SHIFT);
	if (ret < 0)
		return ret;

	*uA = (REG02_ICHG_BASE + val * REG02_ICHG_LSB) * 1000;
	return 0;
}

static int eta696x_set_charging_current(struct charger_device *chg_dev,
					u32 uA)
{
	int mA = uA / 1000;
	int val;

	if (mA <= REG02_ICHG_BASE)
		val = 0;
	else
		val = DIV_ROUND_CLOSEST(mA - REG02_ICHG_BASE, REG02_ICHG_LSB);

	if (val > REG02_ICHG_MASK)
		val = REG02_ICHG_MASK;

	pr_info("[%s] %d uA -> 0x%x (%d mA)\n", __func__, uA, val,
		REG02_ICHG_BASE + val * REG02_ICHG_LSB);

	return eta696x_set_ichg(val);
}

static int eta696x_get_min_charging_current(struct charger_device *chg_dev,
					    u32 *uA)
{
	*uA = (REG02_ICHG_BASE + REG02_ICHG_LSB) * 1000;
	return 0;
}

static int eta696x_get_input_current(struct charger_device *chg_dev, u32 *uA)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG00, &val, REG00_IINLIM_MASK,
				     REG00_IINLIM_SHIFT);
	if (ret < 0)
		return ret;

	*uA = (REG00_IINLIM_BASE + val * REG00_IINLIM_LSB) * 1000;
	return 0;
}

static int eta696x_set_input_current(struct charger_device *chg_dev, u32 uA)
{
	int mA = uA / 1000;
	int val;

	if (mA <= REG00_IINLIM_BASE)
		val = 0;
	else
		val = DIV_ROUND_CLOSEST(mA - REG00_IINLIM_BASE,
					REG00_IINLIM_LSB);

	if (val > REG00_IINLIM_MASK)
		val = REG00_IINLIM_MASK;

	pr_info("[%s] %d uA -> 0x%x (%d mA)\n", __func__, uA, val,
		REG00_IINLIM_BASE + val * REG00_IINLIM_LSB);

	return eta696x_set_iinlim(val);
}

static int eta696x_get_min_input_current(struct charger_device *chg_dev,
					 u32 *uA)
{
	*uA = REG00_IINLIM_BASE * 1000;
	return 0;
}

static int eta696x_set_constant_voltage(struct charger_device *chg_dev, u32 uV)
{
	int mV = uV / 1000;
	int val;

	if (mV <= REG04_VREG_BASE)
		val = 0;
	else
		val = DIV_ROUND_CLOSEST(mV - REG04_VREG_BASE, REG04_VREG_LSB);

	if (val > (REG04_VREG_MASK >> REG04_VREG_SHIFT))
		val = REG04_VREG_MASK >> REG04_VREG_SHIFT;

	pr_info("[%s] %d uV -> 0x%x (%d mV)\n", __func__, uV, val,
		REG04_VREG_BASE + val * REG04_VREG_LSB);

	return eta696x_set_vreg(val);
}

static int eta696x_get_constant_voltage(struct charger_device *chg_dev,
					u32 *uV)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG04, &val, REG04_VREG_MASK,
				     REG04_VREG_SHIFT);
	if (ret < 0)
		return ret;

	*uV = (REG04_VREG_BASE + val * REG04_VREG_LSB) * 1000;
	return 0;
}

static int eta696x_set_eoc_current(struct charger_device *chg_dev, u32 uA)
{
	int mA = uA / 1000;
	int val;

	if (mA <= REG03_ITERM_BASE)
		val = 0;
	else
		val = DIV_ROUND_CLOSEST(mA - REG03_ITERM_BASE, REG03_ITERM_LSB);

	if (val > REG03_ITERM_MASK)
		val = REG03_ITERM_MASK;

	pr_info("[%s] %d uA -> 0x%x (%d mA)\n", __func__, uA, val,
		REG03_ITERM_BASE + val * REG03_ITERM_LSB);

	return eta696x_set_iterm(val);
}

static int eta696x_get_eoc_current(struct charger_device *chg_dev, u32 *uA)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG03, &val, REG03_ITERM_MASK,
				     REG03_ITERM_SHIFT);
	if (ret < 0)
		return ret;

	*uA = (REG03_ITERM_BASE + val * REG03_ITERM_LSB) * 1000;
	return 0;
}

static int eta696x_kick_wdt(struct charger_device *chg_dev)
{
	/* RE: stock code writes WDT_RESET=1 then WDT=0x3 (160s) */
	eta696x_set_wdt_rst(0x1);
	return eta696x_set_watchdog(0x3);
}

static int eta696x_is_charging_done(struct charger_device *chg_dev, bool *done)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG08, &val, REG08_CHRG_STAT_MASK,
				     REG08_CHRG_STAT_SHIFT);
	if (ret < 0)
		return ret;

	*done = (val == REG08_CHRG_STAT_CHGDONE);
	return 0;
}

static int eta696x_enable_termination(struct charger_device *chg_dev, bool en)
{
	return eta696x_set_en_term(en ? 0x1 : 0x0);
}

static int eta696x_enable_safety_timer(struct charger_device *chg_dev, bool en)
{
	return eta696x_set_en_timer(en ? 0x1 : 0x0);
}

static int eta696x_is_safety_timer_enabled(struct charger_device *chg_dev,
					   bool *en)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG05, &val, REG05_EN_TIMER_MASK,
				     REG05_EN_TIMER_SHIFT);
	if (ret < 0)
		return ret;

	*en = (val != 0);
	return 0;
}

static int eta696x_set_mivr(struct charger_device *chg_dev, u32 uV)
{
	int mV = uV / 1000;
	int val;

	if (mV <= REG06_VINDPM_BASE)
		val = 0;
	else
		val = DIV_ROUND_CLOSEST(mV - REG06_VINDPM_BASE,
					REG06_VINDPM_LSB);

	if (val > REG06_VINDPM_MASK)
		val = REG06_VINDPM_MASK;

	pr_info("[%s] %d uV -> 0x%x (%d mV)\n", __func__, uV, val,
		REG06_VINDPM_BASE + val * REG06_VINDPM_LSB);

	return eta696x_set_vindpm(val);
}

static int eta696x_get_mivr(struct charger_device *chg_dev, u32 *uV)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG06, &val, REG06_VINDPM_MASK,
				     REG06_VINDPM_SHIFT);
	if (ret < 0)
		return ret;

	*uV = (REG06_VINDPM_BASE + val * REG06_VINDPM_LSB) * 1000;
	return 0;
}

static int eta696x_get_mivr_state(struct charger_device *chg_dev, bool *in_loop)
{
	unsigned char val = 0;
	int ret;

	ret = eta696x_read_interface(ETA696X_REG0A, &val,
				     REG0A_VINDPM_STAT_MASK,
				     REG0A_VINDPM_STAT_SHIFT);
	if (ret < 0)
		return ret;

	*in_loop = (val != 0);
	return 0;
}

static int eta696x_enable_otg(struct charger_device *chg_dev, bool en)
{
	pr_info("[%s] en=%d\n", __func__, en);

	if (en) {
		eta696x_set_chg_config(0x0);
		eta696x_set_watchdog(0x3);
		return eta696x_set_otg_config(0x1);
	}

	eta696x_set_otg_config(0x0);
	return 0;
}

static int eta696x_plug_in(struct charger_device *chg_dev)
{
	pr_info("[%s]\n", __func__);
	return eta696x_set_en_hiz(0x0);
}

static int eta696x_plug_out(struct charger_device *chg_dev)
{
	pr_info("[%s]\n", __func__);
	return 0;
}

static int eta696x_do_event(struct charger_device *chg_dev, u32 event,
			    u32 args)
{
	if (chg_dev == NULL)
		return -EINVAL;

	pr_info("[%s] event=%d\n", __func__, event);

	switch (event) {
	case EVENT_EOC:
		charger_dev_notify(chg_dev, CHARGER_DEV_NOTIFY_EOC);
		break;
	case EVENT_RECHARGE:
		charger_dev_notify(chg_dev, CHARGER_DEV_NOTIFY_RECHG);
		break;
	default:
		break;
	}

	return 0;
}

static struct charger_ops eta696x_chg_ops = {
	/* cable plug in/out */
	.plug_in = eta696x_plug_in,
	.plug_out = eta696x_plug_out,

	/* enable/disable charger */
	.enable = eta696x_enable_charging,
	.is_enabled = eta696x_is_charging_enabled,

	/* charging current */
	.get_charging_current = eta696x_get_charging_current,
	.set_charging_current = eta696x_set_charging_current,
	.get_min_charging_current = eta696x_get_min_charging_current,

	/* input current */
	.get_input_current = eta696x_get_input_current,
	.set_input_current = eta696x_set_input_current,
	.get_min_input_current = eta696x_get_min_input_current,

	/* cv / mivr */
	.set_constant_voltage = eta696x_set_constant_voltage,
	.get_constant_voltage = eta696x_get_constant_voltage,
	.set_mivr = eta696x_set_mivr,
	.get_mivr = eta696x_get_mivr,
	.get_mivr_state = eta696x_get_mivr_state,

	/* termination */
	.get_eoc_current = eta696x_get_eoc_current,
	.set_eoc_current = eta696x_set_eoc_current,
	.enable_termination = eta696x_enable_termination,

	/* watchdog / safety timer */
	.kick_wdt = eta696x_kick_wdt,
	.enable_safety_timer = eta696x_enable_safety_timer,
	.is_safety_timer_enabled = eta696x_is_safety_timer_enabled,

	/* status */
	.is_charging_done = eta696x_is_charging_done,
	.dump_registers = eta696x_dump_registers,
	.event = eta696x_do_event,

	/* OTG */
	.enable_otg = eta696x_enable_otg,
};

/**********************************************************************
 *  device tree
 **********************************************************************/

static int eta696x_parse_dt(struct eta696x_info *info, struct device *dev)
{
	struct device_node *np = dev->of_node;

	if (!np) {
		pr_info("[%s] no of node\n", __func__);
		return -ENODEV;
	}

	/*
	 * RE: the stock driver reads exactly these two properties, with the
	 * defaults "primary_chg" and "eta696x" (strings found in the stock
	 * image at file offsets 0x10cee63 / 0x10cee46 / 0x1087ec9).
	 */
	if (of_property_read_string(np, "charger_name",
				    &info->chg_dev_name) < 0) {
		info->chg_dev_name = "primary_chg";
		pr_info("[%s] no charger name, use primary_chg\n", __func__);
	}

	if (of_property_read_string(np, "alias_name",
				    &info->chg_props.alias_name) < 0) {
		info->chg_props.alias_name = "eta696x";
		pr_info("[%s] no alias name, use eta696x\n", __func__);
	}

	return 0;
}

/* optional per board tuning from DT, applied after the init sequence */
static void eta696x_apply_dt_tuning(struct device_node *np)
{
	u32 tmp;

	if (!np)
		return;

	/* GUESS: property names follow the rt9465 node style of this tree */
	if (!of_property_read_u32(np, "ichg", &tmp))
		eta696x_set_charging_current(NULL, tmp);
	if (!of_property_read_u32(np, "aicr", &tmp))
		eta696x_set_input_current(NULL, tmp);
	if (!of_property_read_u32(np, "cv", &tmp))
		eta696x_set_constant_voltage(NULL, tmp);
	if (!of_property_read_u32(np, "ieoc", &tmp))
		eta696x_set_eoc_current(NULL, tmp);
	if (!of_property_read_u32(np, "mivr", &tmp))
		eta696x_set_mivr(NULL, tmp);
}

/**********************************************************************
 *  probe
 **********************************************************************/

static int eta696x_core_probe(struct i2c_client *client)
{
	struct eta696x_info *info;
	int ret;

	pr_info("[eta696x_i2c_probe] ++ (addr 0x%02x, bus %d)\n",
		client->addr, client->adapter->nr);

	info = devm_kzalloc(&client->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->client = client;
	info->dev = &client->dev;
	i2c_set_clientdata(client, info);

	g_eta_client = client;
	g_eta_info = info;

	ret = eta696x_parse_dt(info, &client->dev);
	if (ret < 0 && ret != -ENODEV) {
		g_eta_client = NULL;
		return ret;
	}
	if (ret == -ENODEV) {
		info->chg_dev_name = "primary_chg";
		info->chg_props.alias_name = "eta696x";
	}

	ret = eta696x_hw_component_detect();
	if (ret < 0)
		return -ENODEV;

	if (!g_eta_hw_exist && !eta696x_force_enable) {
		pr_info("[eta696x_i2c_probe] no ETA696X at 0x%02x, abort\n",
			client->addr);
		return -ENODEV;
	}

	if (!eta696x_skip_hw_init) {
		ret = eta696x_hw_init();
		if (ret < 0)
			return ret;
	} else {
		pr_info("[eta696x_i2c_probe] hw init skipped by module param\n");
	}

	eta696x_apply_dt_tuning(client->dev.of_node);

	if (eta696x_force_enable) {
		pr_info("[eta696x_i2c_probe] force_enable=1, enabling charge\n");
		eta696x_enable_charging(NULL, true);
	}

	info->chg_dev = charger_device_register(info->chg_dev_name,
						&client->dev, info,
						&eta696x_chg_ops,
						&info->chg_props);
	if (IS_ERR_OR_NULL(info->chg_dev)) {
		pr_info("[%s] register charger device failed\n", __func__);
		return PTR_ERR(info->chg_dev);
	}

	eta696x_dump_registers(info->chg_dev);

	pr_info("[eta696x_i2c_probe] -- ok\n");
	return 0;
}

static int eta696x_driver_probe(struct i2c_client *client,
				const struct i2c_device_id *id)
{
	return eta696x_core_probe(client);
}

/*
 * Fallback for the stock firmware's device tree style: the original DTB has
 *   eta696x { compatible = "mediatek,eta696x_chg_driver"; };
 * directly under the root node, without a "reg" property, because the I2C
 * device nodes of this board come from a dtbo overlay which is not part of
 * boot_a.  In that case the I2C client has to be created by the driver
 * itself, so scan the I2C buses for the chip.
 */
static int eta696x_plt_probe(struct platform_device *pdev)
{
	struct i2c_adapter *adap;
	struct i2c_client *client;
	struct i2c_board_info board_info;
	int bus, first, last, nr_adapters = 0;

	if (g_eta_client != NULL)
		return 0;	/* already instantiated through i2c DT */

	if (eta696x_i2c_bus >= 0) {
		first = last = eta696x_i2c_bus;
	} else {
		first = 0;
		last = ETA696X_MAX_I2C_BUS;
	}

	memset(&board_info, 0, sizeof(board_info));
	strncpy(board_info.type, "eta696x", I2C_NAME_SIZE - 1);
	board_info.addr = eta696x_slave_addr;

	for (bus = first; bus <= last; bus++) {
		adap = i2c_get_adapter(bus);
		if (adap == NULL)
			continue;
		nr_adapters++;

		client = i2c_new_device(adap, &board_info);
		i2c_put_adapter(adap);

		if (client == NULL)
			continue;

		/* probe() runs synchronously inside i2c_new_device() */
		if (client->dev.driver != NULL) {
			pr_info("[%s] bound on i2c bus %d addr 0x%02x\n",
				__func__, bus, eta696x_slave_addr);
			return 0;
		}

		i2c_unregister_device(client);
	}

	pr_info("[%s] no ETA696X found on i2c bus %d..%d addr 0x%02x\n",
		__func__, first, last, eta696x_slave_addr);

	/* the i2c adapters may not be registered yet: try again later */
	if (nr_adapters == 0)
		return -EPROBE_DEFER;

	return -ENODEV;
}

/**********************************************************************
 *  register access node: /sys/devices/platform/eta696x-user/eta696x_access
 *  RE: the stock driver exports exactly this node (strings "eta696x-user",
 *      "eta696x_access", "use \"cat eta696x_access\" to get value").
 **********************************************************************/

static ssize_t show_eta696x_access(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	pr_info("[%s] 0x%x\n", __func__, g_eta_reg_value);
	return sprintf(buf, "%u\n", g_eta_reg_value);
}

static ssize_t store_eta696x_access(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t size)
{
	char *pvalue = NULL, *addr, *val;
	unsigned int reg_value = 0;
	unsigned int reg_address = 0;

	if (buf != NULL && size != 0) {
		pvalue = (char *)buf;

		if (size > 3) {
			addr = strsep(&pvalue, " ");
			if (kstrtou32(addr, 16, &reg_address) < 0)
				return -EINVAL;
		} else {
			if (kstrtou32(pvalue, 16, &reg_address) < 0)
				return -EINVAL;
		}

		if (size > 3) {
			val = strsep(&pvalue, " ");
			if (kstrtou32(val, 16, &reg_value) < 0)
				return -EINVAL;
			pr_info("[%s] write eta696x reg 0x%x with value 0x%x !\n",
				__func__, reg_address, reg_value);
			eta696x_reg_config_interface(reg_address, reg_value);
		} else {
			pr_info("[%s] read eta696x reg 0x%x\n", __func__,
				reg_address);
			eta696x_read_byte(reg_address, &g_eta_reg_value);
			pr_info("[%s] use \"cat eta696x_access\" to get value\n",
				__func__);
		}
	}

	return size;
}

static DEVICE_ATTR(eta696x_access, 0664, show_eta696x_access,
		   store_eta696x_access);

static int eta696x_user_space_probe(struct platform_device *dev)
{
	pr_info("******** %s!! ********\n", __func__);
	return device_create_file(&(dev->dev), &dev_attr_eta696x_access);
}

static struct platform_device eta696x_user_space_device = {
	.name = "eta696x-user",
	.id = -1,
};

static struct platform_driver eta696x_user_space_driver = {
	.probe = eta696x_user_space_probe,
	.driver = {
		.name = "eta696x-user",
	},
};

/**********************************************************************
 *  driver registration
 **********************************************************************/

static const struct of_device_id eta696x_of_match[] = {
	{.compatible = "mediatek,eta696x_chg_driver"},
	{.compatible = "mediatek,eta696x"},
	{.compatible = "eta,eta696x"},
	{.compatible = "eta,eta696x_charger"},
	{.compatible = "eta,eta6953"},
	{},
};
MODULE_DEVICE_TABLE(of, eta696x_of_match);

static struct i2c_driver eta696x_driver = {
	.driver = {
		.name = "eta696x_chg_driver",
		.owner = THIS_MODULE,
		.of_match_table = eta696x_of_match,
	},
	.probe = eta696x_driver_probe,
	.id_table = eta696x_i2c_id,
};

static struct platform_driver eta696x_plt_driver = {
	.probe = eta696x_plt_probe,
	.driver = {
		.name = "eta696x-plt",
		.owner = THIS_MODULE,
		.of_match_table = eta696x_of_match,
	},
};

static int __init eta696x_init(void)
{
	int ret;

	pr_info("[eta696x_init] init start with i2c DTS\n");

	if (i2c_add_driver(&eta696x_driver) != 0)
		pr_info("[eta696x_init] failed to register eta696x i2c driver.\n");
	else
		pr_info("[eta696x_init] Success to register eta696x i2c driver.\n");

	/* optional: stock style root node without "reg" */
	if (platform_driver_register(&eta696x_plt_driver) != 0)
		pr_info("[eta696x_init] root node fallback driver not registered\n");

	ret = platform_device_register(&eta696x_user_space_device);
	if (ret) {
		pr_info("****[%s] Unable to device register(%d)\n", __func__,
			ret);
		return ret;
	}

	ret = platform_driver_register(&eta696x_user_space_driver);
	if (ret) {
		pr_info("****[%s] Unable to register driver (%d)\n", __func__,
			ret);
		return ret;
	}

	return 0;
}

static void __exit eta696x_exit(void)
{
	platform_driver_unregister(&eta696x_user_space_driver);
	platform_device_unregister(&eta696x_user_space_device);
	platform_driver_unregister(&eta696x_plt_driver);
	i2c_del_driver(&eta696x_driver);
}
module_init(eta696x_init);
module_exit(eta696x_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ETA696X charger driver");
MODULE_AUTHOR("MT6771 port, reverse engineered from stock kernel image");
