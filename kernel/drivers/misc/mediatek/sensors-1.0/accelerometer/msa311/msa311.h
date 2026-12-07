/*****************************************************************************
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
 *
 * Accelerometer Sensor Driver for MEMSensing MSA311
 *
 *****************************************************************************/
#ifndef MSA311_H
#define MSA311_H

#include <linux/ioctl.h>

/* MSA311 has two possible 7-bit i2c slave addresses:
 *   0x62 -> SDO pin tied to VDD (the value used by the k71v1_64_bsp dtbo)
 *   0x26 -> SDO pin tied to GND
 */
#define MSA311_I2C_SLAVE_ADDR		0x62
#define MSA311_I2C_SLAVE_ADDR_ALT	0x26

/* MSA311 Register Map (refer to the MSA311 datasheet) */
#define MSA311_REG_SOFT_RESET		0x00
#define MSA311_REG_PARTID		0x01
#define MSA311_REG_ACC_X_LSB		0x02
#define MSA311_REG_ACC_X_MSB		0x03
#define MSA311_REG_ACC_Y_LSB		0x04
#define MSA311_REG_ACC_Y_MSB		0x05
#define MSA311_REG_ACC_Z_LSB		0x06
#define MSA311_REG_ACC_Z_MSB		0x07
#define MSA311_REG_MOTION_INT		0x09
#define MSA311_REG_DATA_INT		0x0A
#define MSA311_REG_TAP_ACTIVE_STS	0x0B
#define MSA311_REG_ORIENT_STS		0x0C
#define MSA311_REG_RESOLUTION		0x0D
#define MSA311_REG_RANGE		0x0F
#define MSA311_REG_ODR			0x10
#define MSA311_REG_PWR_MODE		0x11
#define MSA311_REG_SWAP_POLARITY	0x12
#define MSA311_REG_INT_SET_0		0x16
#define MSA311_REG_INT_SET_1		0x17
#define MSA311_REG_INT_MAP_0		0x19
#define MSA311_REG_INT_MAP_1		0x1A
#define MSA311_REG_INT_CONFIG		0x20
#define MSA311_REG_INT_LATCH		0x21
#define MSA311_REG_OFFSET_X		0x38
#define MSA311_REG_OFFSET_Y		0x39
#define MSA311_REG_OFFSET_Z		0x3A

/* SOFT_RESET (0x00) */
#define MSA311_SR_I2C			(1 << 2)
#define MSA311_SR_SPI			(1 << 5)

/* PARTID (0x01) */
#define MSA311_PARTID_VAL		0x13

/* RANGE (0x0F), bits [1:0] */
#define MSA311_FS_2G			0x00
#define MSA311_FS_4G			0x01
#define MSA311_FS_8G			0x02
#define MSA311_FS_16G			0x03

/* ODR (0x10), bits [3:0] ; bits [7:5] disable X/Y/Z axis */
#define MSA311_ODR_1HZ			0x00
#define MSA311_ODR_1_95HZ		0x01
#define MSA311_ODR_3_9HZ		0x02
#define MSA311_ODR_7_81HZ		0x03
#define MSA311_ODR_15_63HZ		0x04
#define MSA311_ODR_31_25HZ		0x05
#define MSA311_ODR_62_5HZ		0x06
#define MSA311_ODR_125HZ		0x07
#define MSA311_ODR_250HZ		0x08
#define MSA311_ODR_500HZ		0x09
#define MSA311_ODR_1000HZ		0x0A

#define MSA311_ODR_MASK			0x0F
#define MSA311_AXIS_DIS_MASK		0xE0	/* X/Y/Z disable bits */
#define MSA311_ODR_NUM			11

/* PWR_MODE (0x11): bits [7:6] power mode, bits [4:1] low power bandwidth */
#define MSA311_PWR_MODE_MASK		0xC0
#define MSA311_PWR_NORMAL		0x00
#define MSA311_PWR_LOW			0x40
#define MSA311_PWR_SUSPEND		0xC0
#define MSA311_LOW_POWER_BW_MASK	0x1E

#define MSA311_AXIS_X			0
#define MSA311_AXIS_Y			1
#define MSA311_AXIS_Z			2
#define MSA311_AXES_NUM			3
#define MSA311_DATA_LEN			6

#define MSA311_SUCCESS			0
#define MSA311_ERR_I2C			-1
#define MSA311_ERR_STATUS		-3
#define MSA311_ERR_SETUP_FAILURE	-4
#define MSA311_ERR_GETGSENSORDATA	-5
#define MSA311_ERR_IDENTIFICATION	-6

#define MSA311_BUFSIZE			256

#endif /* MSA311_H */
