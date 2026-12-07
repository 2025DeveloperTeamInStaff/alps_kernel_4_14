/*
 * ST7701S 400x960 DSI VDO IPS panel (BOE), board k71v1_64_bsp / MT6771.
 *
 * This driver was reconstructed by reverse engineering the vendor kernel
 * shipped in boot_a.bin (Linux 4.14.186, arm64 Image without symbols):
 *   - the factory LCM_DRIVER instance and its ops were located through the
 *     embedded .rela.dyn, then disassembled;
 *   - lcm_init_setting below is a byte-exact dump of the factory init table
 *     (48 x 72-byte entries at file offset 0x18d39a0 / VA 0xffffff80099539a0);
 *   - lcm_suspend_setting likewise (5 entries, inlined into lcm_suspend());
 *   - every value stored by lcm_get_params() was read back from the
 *     disassembly of the factory get_params(), see comments in that function.
 *
 * Copyright (C) 2016 MediaTek Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See http://www.gnu.org/licenses/gpl-2.0.html for more details.
 */

#ifdef BUILD_LK
#include <platform/mt_gpio.h>
#include <platform/mt_i2c.h>
#include <platform/mt_pmic.h>
#include <string.h>
#else
#include <linux/string.h>
#include <linux/wait.h>
#include <linux/platform_device.h>
#include <linux/gpio.h>
#include <linux/pinctrl/consumer.h>
#include <linux/of_gpio.h>
#include <asm-generic/gpio.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/mm_types.h>
#include <linux/module.h>
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/list.h>
#include <linux/i2c.h>
#include <linux/irq.h>
#include <linux/uaccess.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/delay.h>

#ifdef CONFIG_OF
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/regulator/consumer.h>
#endif
#endif
#include "lcm_drv.h"

/* ----------------------------------------------------------------- */
/*  Local Constants */
/* ----------------------------------------------------------------- */
#define LCM_DSI_CMD_MODE           0
#define FRAME_WIDTH                (400)
#define FRAME_HEIGHT               (960)

/*
 * The factory table uses 32-bit command words with 0xFFE = delay(ms) and
 * 0xFFF = end of table, so command 0xFF (ST7701S page select) stays usable.
 * Keep the same encoding here.
 */
#define REGFLAG_DELAY              0xFFE
#define REGFLAG_END_OF_TABLE       0xFFF

/* ----------------------------------------------------------------- */
/*  Local Variables */
/* ----------------------------------------------------------------- */
static struct LCM_UTIL_FUNCS lcm_util = {0};
/* <linux/delay.h> declares mdelay()/udelay() as function-like macros, which
 * would expand inside lcm_util.mdelay(...) below; drop them again. */
#undef mdelay
#undef udelay
#define SET_RESET_PIN(v)     (lcm_util.set_reset_pin((v)))
#define UDELAY(n)            (lcm_util.udelay(n))
#define MDELAY(n)            (lcm_util.mdelay(n))

/* ----------------------------------------------------------------- */
/*  Local Functions */
/* ----------------------------------------------------------------- */
#define dsi_set_cmdq_V2(cmd, count, ppara, force_update) \
	lcm_util.dsi_set_cmdq_V2(cmd, count, ppara, force_update)

struct lcm_setting_table {
	unsigned int cmd;
	unsigned char count;
	unsigned char para_list[64];
};

/*
 * Recovered verbatim from the factory image (48 entries, 72 bytes each).
 * Entries whose cmd is REGFLAG_DELAY are delays, not MIPI commands.
 */
static struct lcm_setting_table lcm_init_setting[] = {
	{0x0ff,  5, {0x77, 0x01, 0x00, 0x00, 0x13} },
	{0x0ef,  1, {0x08} },
	{0x0ff,  5, {0x77, 0x01, 0x00, 0x00, 0x10} },
	{0x0c0,  2, {0x77, 0x00} },
	{0x0c1,  2, {0x0e, 0x0c} },
	{0x0c2,  2, {0x07, 0x02} },
	{0x0cc,  1, {0x30} },
	{0x0b0, 16, {0x00, 0x17, 0x1f, 0x0e, 0x11, 0x06, 0x0d, 0x08, 0x07, 0x26, 0x03, 0x11, 0x0f, 0x2a, 0x31, 0x1c} },
	{0x0b1, 16, {0x00, 0x17, 0x1f, 0x0d, 0x11, 0x07, 0x0c, 0x08, 0x08, 0x26, 0x04, 0x11, 0x0f, 0x2a, 0x31, 0x1c} },
	{0x0ff,  5, {0x77, 0x01, 0x00, 0x00, 0x11} },
	{0x0b0,  1, {0x75} },
	{0x0b1,  1, {0x69} },
	{0x0b2,  1, {0x85} },
	{0x0b3,  1, {0x80} },
	{0x0b5,  1, {0x49} },
	{0x0b7,  1, {0x87} },
	{0x0b8,  1, {0x13} },
	{0x0b9,  2, {0x10, 0x1f} },
	{0x0bb,  1, {0x03} },
	{0x0c0,  1, {0x01} },
	{0x0c1,  1, {0x88} },
	{0x0c2,  1, {0x88} },
	{0x0d0,  1, {0x88} },
	{0x0e0,  6, {0x00, 0x00, 0x02, 0x00, 0x00, 0x0c} },
	{0x0e1, 11, {0x03, 0x96, 0x05, 0x96, 0x02, 0x96, 0x04, 0x96, 0x00, 0x44, 0x44} },
	{0x0e2, 12, {0x00, 0x00, 0x03, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00} },
	{0x0e3,  4, {0x00, 0x00, 0x33, 0x33} },
	{0x0e4,  2, {0x44, 0x44} },
	{0x0e5, 16, {0x0b, 0xd4, 0x28, 0x9c, 0x0d, 0xd6, 0x28, 0x9c, 0x07, 0xd0, 0x28, 0x9c, 0x09, 0xd2, 0x28, 0x9c} },
	{0x0e6,  4, {0x00, 0x00, 0x33, 0x33} },
	{0x0e7,  2, {0x44, 0x44} },
	{0x0e8, 16, {0x0a, 0xd5, 0x28, 0x9c, 0x0c, 0xd7, 0x28, 0x9c, 0x06, 0xd1, 0x28, 0x9c, 0x08, 0xd3, 0x28, 0x9c} },
	{0x0eb,  7, {0x00, 0x01, 0xe4, 0xe4, 0x44, 0x88, 0x40} },
	{0x0ed, 16, {0xff, 0x45, 0x67, 0xfc, 0x01, 0x3f, 0xab, 0xff, 0xff, 0xba, 0xf3, 0x10, 0xcf, 0x76, 0x54, 0xff} },
	{0x0ef,  6, {0x08, 0x08, 0x08, 0x45, 0x3f, 0x54} },
	{0x0ff,  5, {0x77, 0x01, 0x00, 0x00, 0x13} },
	{0x0e8,  2, {0x00, 0x0e} },
	{0x011,  1, {0x00} },
	{REGFLAG_DELAY, 120, {} },
	{0x0e8,  2, {0x00, 0x0c} },
	{REGFLAG_DELAY, 20, {} },
	{0x0e8,  2, {0x40, 0x00} },
	{0x0ff,  5, {0x77, 0x01, 0x00, 0x00, 0x00} },
	{0x029,  1, {0x00} },
	{0x036,  1, {0x00} },
	{0x035,  1, {0x00} },
	{REGFLAG_DELAY, 20, {} },
	{REGFLAG_END_OF_TABLE, 0, {} },
};

/* Recovered verbatim: display off, 20 ms, sleep in, 120 ms, end. */
static struct lcm_setting_table lcm_suspend_setting[] = {
	{0x028, 0, {} },
	{REGFLAG_DELAY, 20, {} },
	{0x010, 0, {} },
	{REGFLAG_DELAY, 120, {} },
	{REGFLAG_END_OF_TABLE, 0, {} },
};

static void push_table(struct lcm_setting_table *table,
	unsigned int count, unsigned char force_update)
{
	unsigned int i;

	for (i = 0; i < count; i++) {
		unsigned int cmd;

		cmd = table[i].cmd;
		switch (cmd) {
		case REGFLAG_DELAY:
			MDELAY(table[i].count);
			break;

		case REGFLAG_END_OF_TABLE:
			break;

		default:
			dsi_set_cmdq_V2(cmd,
				table[i].count,
				table[i].para_list,
				force_update);
		}
	}
}

/* ----------------------------------------------------------------- */
/*  LCM Driver Implementations */
/* ----------------------------------------------------------------- */
static void lcm_set_util_funcs(const struct LCM_UTIL_FUNCS *util)
{
	memcpy(&lcm_util, util, sizeof(struct LCM_UTIL_FUNCS));
}

static void lcm_get_params(struct LCM_PARAMS *params)
{
	memset(params, 0, sizeof(struct LCM_PARAMS));

	params->type   = LCM_TYPE_DSI;

	params->width  = FRAME_WIDTH;	/* 400, factory: str [x19,#24] 400/960 pair */
	params->height = FRAME_HEIGHT;

	/* factory: str w3 -> [x19,#484] */
	params->dsi.mode                    = BURST_VDO_MODE;

	/* factory: str w2 -> [x19,#504] */
	params->dsi.LANE_NUM                = LCM_TWO_LANE;

	params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
	params->dsi.data_format.trans_seq   = LCM_DSI_TRANS_SEQ_MSB_FIRST;
	params->dsi.data_format.padding     = LCM_DSI_PADDING_ON_LSB;
	/* factory: str w2 -> [x19,#520] */
	params->dsi.data_format.format      = LCM_DSI_FORMAT_RGB666;

	/* factory: str w2 -> [x19,#524] */
	params->dsi.intermediat_buffer_num  = 2;

	/* factory: str w2 -> [x19,#528]; str w0x100 -> [x19,#536] */
	params->dsi.PS                      = LCM_PACKED_PS_24BIT_RGB888;
	params->dsi.packet_size             = 256;

	/* factory: str x {10,20} -> [x19,#544]; str w20 -> [x19,#552] */
	params->dsi.vertical_sync_active    = 10;
	params->dsi.vertical_backporch      = 20;
	params->dsi.vertical_frontporch     = 20;
	/* factory: str x {960,10} -> [x19,#560] */
	params->dsi.vertical_active_line    = FRAME_HEIGHT;

	/* factory: str x {10,60} -> [x19,#564..568]; str w20 -> [x19,#572] */
	params->dsi.horizontal_sync_active  = 10;
	params->dsi.horizontal_backporch    = 60;
	params->dsi.horizontal_frontporch   = 20;
	/* factory: str w400 -> [x19,#580] */
	params->dsi.horizontal_active_pixel = FRAME_WIDTH;

	/* factory: str w180 -> [x19,#680] */
	params->dsi.PLL_CLOCK               = 180;

	/* factory: str w1 -> [x19,#860] (noncont_clock in the factory header) */
	params->dsi.noncont_clock           = 1;

	/* factory: str w1 -> [x19,#836]/[x19,#840] in the factory layout, i.e.
	 * customization_esd_check_enable / esd_check_enable (the factory header
	 * is 8 bytes smaller in the dsi part, so these two u32 fields sit 8
	 * bytes earlier there). */
	params->dsi.customization_esd_check_enable = 1;
	params->dsi.esd_check_enable        = 1;

	/* factory: strh 0x010a -> [x19,#872], strb 0x9c -> [x19,#874] =
	 * {cmd 0x0A (RDDPM), count 1, para[0] 0x9C} at lcm_esd_check_table[0] */
	params->dsi.lcm_esd_check_table[0].cmd          = 0x0A;
	params->dsi.lcm_esd_check_table[0].count        = 1;
	params->dsi.lcm_esd_check_table[0].para_list[0] = 0x9C;
}

/* Factory lcm_init: reset pulse 1 -> 5 ms -> 0 -> 10 ms -> 1 -> 120 ms,
 * then the whole init table. No regulator / power-IC calls in the factory
 * code: power sequencing is done by the LCM platform layer + dts. */
static void lcm_init_lcm(void)
{
	SET_RESET_PIN(1);
	MDELAY(5);
	SET_RESET_PIN(0);
	MDELAY(10);
	SET_RESET_PIN(1);
	MDELAY(120);

	push_table(lcm_init_setting,
		ARRAY_SIZE(lcm_init_setting),
		1);
}

/* Factory lcm_suspend: sleep table, then reset pulse 1 -> 10 ms -> 0 ->
 * 10 ms -> 1 -> 120 ms (identical in the factory binary). */
static void lcm_suspend(void)
{
	push_table(lcm_suspend_setting,
		ARRAY_SIZE(lcm_suspend_setting),
		1);

	SET_RESET_PIN(1);
	MDELAY(10);
	SET_RESET_PIN(0);
	MDELAY(10);
	SET_RESET_PIN(1);
	MDELAY(120);
}

/* Factory lcm_resume is a second, byte-identical copy of the init sequence
 * (two inlined copies of the same static helper in the factory image). */
static void lcm_resume(void)
{
	lcm_init_lcm();
}

/* Not present in the factory driver (no reloc slot for it); VDO panels are
 * fully refreshed, so a no-op is the expected behaviour. */
static void lcm_update(unsigned int x, unsigned int y,
	unsigned int width, unsigned int height)
{
}

struct LCM_DRIVER st7701s_400x960_dsi_vdo_ips_boe_3p99_lcm_drv = {
	.name               = "st7701s_400x960_dsi_vdo_ips_boe_3p99",
	.set_util_funcs     = lcm_set_util_funcs,
	.get_params         = lcm_get_params,
	.init               = lcm_init_lcm,
	.resume             = lcm_resume,
	.suspend            = lcm_suspend,
	.update             = lcm_update,
};
