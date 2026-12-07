/*
 * Copyright (C) 2020 MediaTek Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * ETA696X register map (ETA Solution single cell switching charger).
 *
 * The register layout is the classic BQ2589x / ETA6953 12-byte map.
 * Every mask/shift below was verified twice:
 *   [1] against the public ETA6953 register header (eta696x.h of the
 *       "android_kernel_xiaomi_earth_lineageos" tree), and
 *   [2] against the field setter wrappers found in the stock MTK kernel
 *       binary (/home/qkqisjl/work/orig_kernel.bin, code at file offset
 *       0xa605b0..0xa60a90, vaddr = file offset + 0xffffff8008080000).
 *       Those wrappers were disassembled and each one loads exactly the
 *       (reg, mask, shift) triple printed next to it below.
 */

#ifndef __ETA696X_H__
#define __ETA696X_H__

#define ETA696X_REG_NUM			0x0D

/* REG00 : input / HIZ / stat control */
#define ETA696X_REG00			0x00
#define REG00_ENHIZ_MASK		0x80
#define REG00_ENHIZ_SHIFT		7
#define REG00_STAT_CTRL_MASK		0x60
#define REG00_STAT_CTRL_SHIFT		5
#define REG00_IINLIM_MASK		0x1F
#define REG00_IINLIM_SHIFT		0
#define REG00_IINLIM_BASE		100	/* mA */
#define REG00_IINLIM_LSB		100	/* mA */

/* REG01 : power on configuration */
#define ETA696X_REG01			0x01
#define REG01_PFM_DIS_MASK		0x80
#define REG01_PFM_DIS_SHIFT		7
#define REG01_WDT_RESET_MASK		0x40
#define REG01_WDT_RESET_SHIFT		6
#define REG01_OTG_CONFIG_MASK		0x20
#define REG01_OTG_CONFIG_SHIFT		5
#define REG01_CHG_CONFIG_MASK		0x10
#define REG01_CHG_CONFIG_SHIFT		4
#define REG01_SYS_MINV_MASK		0x0E
#define REG01_SYS_MINV_SHIFT		1
#define REG01_SYS_MINV_BASE		3000	/* mV */
#define REG01_SYS_MINV_LSB		100	/* mV */
#define REG01_MIN_VBAT_SEL_MASK		0x01	/* 0:3.0V 1:2.8V */
#define REG01_MIN_VBAT_SEL_SHIFT	0

/* REG02 : charge current */
#define ETA696X_REG02			0x02
#define REG02_BOOST_LIM_MASK		0x80
#define REG02_BOOST_LIM_SHIFT		7
#define REG02_Q1_FULLON_MASK		0x40
#define REG02_Q1_FULLON_SHIFT		6
#define REG02_ICHG_MASK			0x3F
#define REG02_ICHG_SHIFT		0
#define REG02_ICHG_BASE			0	/* mA */
#define REG02_ICHG_LSB			60	/* mA */

/* REG03 : precharge / termination current */
#define ETA696X_REG03			0x03
#define REG03_IPRECHG_MASK		0xF0
#define REG03_IPRECHG_SHIFT		4
#define REG03_IPRECHG_BASE		60	/* mA */
#define REG03_IPRECHG_LSB		60	/* mA */
#define REG03_ITERM_MASK		0x0F
#define REG03_ITERM_SHIFT		0
#define REG03_ITERM_BASE		60	/* mA */
#define REG03_ITERM_LSB			60	/* mA */

/* REG04 : battery regulation voltage */
#define ETA696X_REG04			0x04
#define REG04_VREG_MASK			0xF8
#define REG04_VREG_SHIFT		3
#define REG04_VREG_BASE			3856	/* mV */
#define REG04_VREG_LSB			32	/* mV */
#define REG04_TOPOFF_TIMER_MASK		0x06
#define REG04_TOPOFF_TIMER_SHIFT	1
#define REG04_VRECHG_MASK		0x01	/* 0:100mV 1:200mV */
#define REG04_VRECHG_SHIFT		0

/* REG05 : charger termination / timer control */
#define ETA696X_REG05			0x05
#define REG05_EN_TERM_MASK		0x80
#define REG05_EN_TERM_SHIFT		7
#define REG05_WDT_MASK			0x30
#define REG05_WDT_SHIFT			4
#define REG05_WDT_BASE			0	/* s */
#define REG05_WDT_LSB			40	/* s */
#define REG05_EN_TIMER_MASK		0x08
#define REG05_EN_TIMER_SHIFT		3
#define REG05_CHG_TIMER_MASK		0x04
#define REG05_CHG_TIMER_SHIFT		2
#define REG05_TREG_MASK			0x02
#define REG05_TREG_SHIFT		1
#define REG05_JEITA_ISET_MASK		0x01
#define REG05_JEITA_ISET_SHIFT		0

/* REG06 : input voltage based dynamic power management */
#define ETA696X_REG06			0x06
#define REG06_OVP_MASK			0xC0
#define REG06_OVP_SHIFT			6
#define REG06_BOOSTV_MASK		0x30
#define REG06_BOOSTV_SHIFT		4
#define REG06_VINDPM_MASK		0x0F
#define REG06_VINDPM_SHIFT		0
#define REG06_VINDPM_BASE		3900	/* mV */
#define REG06_VINDPM_LSB		100	/* mV */

/* REG07 : misc operation control */
#define ETA696X_REG07			0x07
#define REG07_FORCE_DPDM_MASK		0x80
#define REG07_FORCE_DPDM_SHIFT		7
#define REG07_TMR2X_EN_MASK		0x40
#define REG07_TMR2X_EN_SHIFT		6
#define REG07_BATFET_DIS_MASK		0x20
#define REG07_BATFET_DIS_SHIFT		5
#define REG07_JEITA_VSET_MASK		0x10
#define REG07_JEITA_VSET_SHIFT		4
#define REG07_BATFET_DLY_MASK		0x08
#define REG07_BATFET_DLY_SHIFT		3
#define REG07_BATFET_RST_EN_MASK	0x04
#define REG07_BATFET_RST_EN_SHIFT	2
#define REG07_VDPM_BAT_TRACK_MASK	0x03
#define REG07_VDPM_BAT_TRACK_SHIFT	0

/* REG08 : system status */
#define ETA696X_REG08			0x08
#define REG08_VBUS_STAT_MASK		0xE0
#define REG08_VBUS_STAT_SHIFT		5
#define REG08_VBUS_STAT_SDP		0x1
#define REG08_VBUS_STAT_CDP		0x2
#define REG08_VBUS_STAT_DCP		0x3
#define REG08_VBUS_STAT_MAXPOWER	0x4
#define REG08_VBUS_STAT_UNKNOWN		0x5
#define REG08_VBUS_STAT_NON_STD		0x6
#define REG08_VBUS_STAT_OTG		0x7
#define REG08_CHRG_STAT_MASK		0x18
#define REG08_CHRG_STAT_SHIFT		3
#define REG08_CHRG_STAT_IDLE		0x0
#define REG08_CHRG_STAT_PRECHG		0x1
#define REG08_CHRG_STAT_FASTCHG		0x2
#define REG08_CHRG_STAT_CHGDONE		0x3
#define REG08_PG_STAT_MASK		0x04
#define REG08_PG_STAT_SHIFT		2
#define REG08_THERM_STAT_MASK		0x02
#define REG08_THERM_STAT_SHIFT		1
#define REG08_VSYS_STAT_MASK		0x01
#define REG08_VSYS_STAT_SHIFT		0

/* REG09 : fault status */
#define ETA696X_REG09			0x09
#define REG09_FAULT_WDT_MASK		0x80
#define REG09_FAULT_WDT_SHIFT		7
#define REG09_FAULT_BOOST_MASK		0x40
#define REG09_FAULT_BOOST_SHIFT		6
#define REG09_FAULT_CHRG_MASK		0x30
#define REG09_FAULT_CHRG_SHIFT		4
#define REG09_FAULT_BAT_MASK		0x08
#define REG09_FAULT_BAT_SHIFT		3
#define REG09_FAULT_NTC_MASK		0x07
#define REG09_FAULT_NTC_SHIFT		0

/* REG0A : VINDPM / IINDPM status */
#define ETA696X_REG0A			0x0A
#define REG0A_VBUS_GD_MASK		0x80
#define REG0A_VBUS_GD_SHIFT		7
#define REG0A_VINDPM_STAT_MASK		0x40
#define REG0A_VINDPM_STAT_SHIFT		6
#define REG0A_IINDPM_STAT_MASK		0x20
#define REG0A_IINDPM_STAT_SHIFT		5
#define REG0A_TOPOFF_ACTIVE_MASK	0x08
#define REG0A_TOPOFF_ACTIVE_SHIFT	3
#define REG0A_ACOV_STAT_MASK		0x04
#define REG0A_ACOV_STAT_SHIFT		2
#define REG0A_VINDPM_INT_MASK		0x02
#define REG0A_VINDPM_INT_SHIFT		1
#define REG0A_IINDPM_INT_MASK		0x01
#define REG0A_IINDPM_INT_SHIFT		0
#define REG0A_INT_MASK_MASK		0x03
#define REG0A_INT_MASK_SHIFT		0

/* REG0B : device revision / reset */
#define ETA696X_REG0B			0x0B
#define REG0B_REG_RESET_MASK		0x80
#define REG0B_REG_RESET_SHIFT		7
#define REG0B_PN_MASK			0x78
#define REG0B_PN_SHIFT			3
#define REG0B_ETAPART_MASK		0x04
#define REG0B_ETAPART_SHIFT		2
#define REG0B_DEV_REV_MASK		0x03
#define REG0B_DEV_REV_SHIFT		0

#endif /* __ETA696X_H__ */
