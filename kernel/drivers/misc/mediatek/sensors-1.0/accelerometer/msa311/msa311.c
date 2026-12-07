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
 * Accelerometer Sensor Driver for MEMSensing MSA311 (Memsic/MEMSensing)
 *
 * Ported to the MediaTek sensors-1.0 hwmsen framework (Linux 4.14 alps).
 * Chip register map taken from the upstream IIO driver
 * drivers/iio/accel/msa311.c and the MSA311 datasheet.
 *
 *****************************************************************************/

#include <linux/interrupt.h>
#include <linux/i2c.h>
#include <linux/slab.h>
#include <linux/irq.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/workqueue.h>
#include <linux/kobject.h>
#include <linux/platform_device.h>
#include <linux/atomic.h>
#include <linux/of.h>

#include "cust_acc.h"
#include "accel.h"
#include "sensors_io.h"
#include "msa311.h"

#define MSA311_DEV_NAME			"msa311"

/* The vendor driver used the same tags on the reference boot log, keep them
 * so that a factory/kernel log diff stays readable.
 */
#define MSA311_TAG			"[_MSA311_H_Gsensor] "
#define MSA311_GSE_TAG			"[Gsensor]"
#define MSA311_PROBE_TAG		"[msa311Gsensor]"

#define ACC_TAG		"<ACCELEROMETER> "
#define ACC_LOG(fmt, args...)	pr_debug(ACC_TAG"%s %d : "fmt, \
					 __func__, __LINE__, ##args)
#define GSE_LOG(fmt, args...)	pr_err(MSA311_PROBE_TAG"%s: "fmt, \
				       __func__, ##args)

#define C_MAX_FIR_LENGTH (32)

static const struct i2c_device_id msa311_i2c_id[] = {
	{MSA311_DEV_NAME, 0},
	{}
};

/* Maintain cust info here */
static struct acc_hw accel_cust;
static struct acc_hw *hw = &accel_cust;

struct acc_hw *get_cust_acc(void)
{
	return &accel_cust;
}

static int msa311_i2c_probe(struct i2c_client *client,
	const struct i2c_device_id *id);
static int msa311_i2c_remove(struct i2c_client *client);
static int msa311_i2c_detect(struct i2c_client *client,
	struct i2c_board_info *info);
#ifdef CONFIG_PM_SLEEP
static int msa311_suspend(struct device *dev);
static int msa311_resume(struct device *dev);
#endif

static int msa311_local_init(void);
static int msa311_remove(void);
static int msa311_init_flag = -1;/* 0<==>OK -1 <==> fail */

enum {
	ADX_TRC_FILTER	= 0x01,
	ADX_TRC_RAWDATA	= 0x02,
	ADX_TRC_IOCTL	= 0x04,
	ADX_TRC_CALI	= 0X08,
	ADX_TRC_INFO	= 0X10,
} ADX_TRC;

struct scale_factor {
	u8  whole;
	u8  fraction;
};

struct data_resolution {
	struct scale_factor scalefactor;
	int sensitivity;
};

struct data_filter {
	s16 raw[C_MAX_FIR_LENGTH][MSA311_AXES_NUM];
	int sum[MSA311_AXES_NUM];
	int num;
	int idx;
};

static struct acc_init_info msa311_init_info = {
	.name = MSA311_DEV_NAME,
	.init = msa311_local_init,
	.uninit = msa311_remove,
};

#ifdef CONFIG_OF
static const struct of_device_id msa311_of_match[] = {
	{.compatible = "mediatek,gsensor"},
	{.compatible = "mediatek,msa311"},
	{.compatible = "memsensing,msa311"},
	{.compatible = "msa311"},
	{},
};
#endif

struct msa311_i2c_data {
	struct i2c_client *client;
	struct acc_hw *hw;
	struct hwmsen_convert   cvt;

	/*misc*/
	struct data_resolution *reso;
	atomic_t trace;
	atomic_t suspend;
	atomic_t selftest;
	atomic_t filter;
	s16 cali_sw[MSA311_AXES_NUM+1];

	/*data*/
	s8 offset[MSA311_AXES_NUM+1];  /*+1: for 4-byte alignment*/
	s16 data[MSA311_AXES_NUM+1];

#if defined(CONFIG_MSA311_LOWPASS)
	atomic_t firlen;
	atomic_t fir_en;
	struct data_filter fir;
#endif
};

#ifdef CONFIG_PM_SLEEP
static const struct dev_pm_ops msa311_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(msa311_suspend, msa311_resume)
};
#endif

static struct i2c_driver msa311_i2c_driver = {
	.driver = {
		.name		= MSA311_DEV_NAME,
#ifdef CONFIG_PM_SLEEP
		.pm		= &msa311_pm_ops,
#endif
#ifdef CONFIG_OF
		.of_match_table = msa311_of_match,
#endif
	},
	.probe		= msa311_i2c_probe,
	.remove		= msa311_i2c_remove,
	.detect		= msa311_i2c_detect,
	.id_table	= msa311_i2c_id,
};

static struct i2c_client *msa311_i2c_client;
static struct msa311_i2c_data *obj_i2c_data;
static bool sensor_power = true;
static struct GSENSOR_VECTOR3D gsensor_gain;
static DEFINE_MUTEX(msa311_i2c_mutex);
static DEFINE_MUTEX(msa311_op_mutex);
static bool enable_status;
static int sensor_suspend;

/* MSA311 ADC is a fixed 12 bit signed value, so
 * sensitivity = (2^12 / 2) / full_scale_g = 2048 / g
 */
static struct data_resolution msa311_data_resolution[] = {
	/* +/-2g  in 12-bit resolution; 1024 LSB/g */
	{{ 0, 9}, 1024},
	/* +/-4g  in 12-bit resolution; 512 LSB/g */
	{{ 0, 19}, 512},
	/* +/-8g  in 12-bit resolution; 256 LSB/g */
	{{ 0, 38}, 256},
	/* +/-16g in 12-bit resolution; 128 LSB/g */
	{{ 0, 76}, 128},
};

static struct data_resolution msa311_offset_resolution = {{15, 6}, 64};

/* requested sample period (ms, upper bound) -> ODR index */
static const struct {
	int max_ms;
	u8 odr;
} msa311_odr_map[] = {
	{1,	MSA311_ODR_1000HZ},
	{2,	MSA311_ODR_500HZ},
	{4,	MSA311_ODR_250HZ},
	{8,	MSA311_ODR_125HZ},
	{16,	MSA311_ODR_62_5HZ},
	{32,	MSA311_ODR_31_25HZ},
	{64,	MSA311_ODR_15_63HZ},
	{128,	MSA311_ODR_7_81HZ},
	{256,	MSA311_ODR_3_9HZ},
	{512,	MSA311_ODR_1_95HZ},
	{100000, MSA311_ODR_1HZ},
};

/*--------------------i2c access --------------------------------*/
static int msa311_i2c_read_block(struct i2c_client *client, u8 addr,
	u8 *data, u8 len)
{
	u8 beg = addr;
	int err;
	struct i2c_msg msgs[2] = { {0}, {0} };

	if (!client)
		return -EINVAL;
	if (len > C_I2C_FIFO_SIZE) {
		ACC_LOG(" length %d exceeds %d\n", len, C_I2C_FIFO_SIZE);
		return -EINVAL;
	}

	mutex_lock(&msa311_i2c_mutex);

	msgs[0].addr = client->addr;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &beg;

	msgs[1].addr = client->addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = data;

	err = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (err < 0) {
		pr_err(MSA311_TAG MSA311_GSE_TAG
			"MSA311_i2c_read_block: transfer error (%d %d)\n",
			addr, err);
		err = -EIO;
	} else {
		err = 0;
	}

	mutex_unlock(&msa311_i2c_mutex);
	return err;
}

static int msa311_i2c_write_block(struct i2c_client *client, u8 addr,
	u8 *data, u8 len)
{
	/*
	 * because address also occupies one byte,
	 * the maximum length for write is 7 bytes
	 */
	int err, idx, num;
	char buf[C_I2C_FIFO_SIZE];

	if (!client)
		return -EINVAL;
	if (len >= C_I2C_FIFO_SIZE) {
		ACC_LOG(" length %d exceeds %d\n", len, C_I2C_FIFO_SIZE);
		return -EINVAL;
	}

	mutex_lock(&msa311_i2c_mutex);

	num = 0;
	buf[num++] = addr;
	for (idx = 0; idx < len; idx++)
		buf[num++] = data[idx];

	err = i2c_master_send(client, buf, num);
	if (err < 0) {
		/* keep the vendor wording, it is grep-able in factory logs */
		pr_err(MSA311_TAG MSA311_GSE_TAG
			"MSA311_i2c_write_block:send command error!!\n");
		mutex_unlock(&msa311_i2c_mutex);
		return -EFAULT;
	}

	mutex_unlock(&msa311_i2c_mutex);
	return err;
}

static int msa311_reg_read(struct i2c_client *client, u8 reg, u8 *val)
{
	return msa311_i2c_read_block(client, reg, val, 1);
}

static int msa311_reg_write(struct i2c_client *client, u8 reg, u8 val)
{
	return msa311_i2c_write_block(client, reg, &val, 1);
}

static int msa311_reg_update_bits(struct i2c_client *client, u8 reg,
	u8 mask, u8 val)
{
	u8 tmp;
	int err;

	err = msa311_reg_read(client, reg, &tmp);
	if (err)
		return err;

	tmp &= ~mask;
	tmp |= (val & mask);
	return msa311_reg_write(client, reg, tmp);
}

/*--------------------chip control -------------------------------*/
static int msa311_check_partid(struct i2c_client *client)
{
	u8 partid = 0;
	int err;

	err = msa311_reg_read(client, MSA311_REG_PARTID, &partid);
	if (err) {
		GSE_LOG("read part id fail (%d)\n", err);
		return MSA311_ERR_I2C;
	}

	pr_info(MSA311_TAG "msa311 part id = 0x%02x (expect 0x%02x)\n",
		partid, MSA311_PARTID_VAL);

	if (partid != MSA311_PARTID_VAL)
		return MSA311_ERR_IDENTIFICATION;

	return MSA311_SUCCESS;
}

static int msa311_soft_reset(struct i2c_client *client)
{
	int err;

	err = msa311_reg_write(client, MSA311_REG_SOFT_RESET,
		MSA311_SR_I2C | MSA311_SR_SPI);
	if (err < 0) {
		GSE_LOG("soft reset fail\n");
		return MSA311_ERR_I2C;
	}

	/* the chip needs some time to reload the OTP trimming values */
	msleep(20);
	return MSA311_SUCCESS;
}

static int msa311_set_range(struct i2c_client *client, u8 fs)
{
	int err;

	err = msa311_reg_update_bits(client, MSA311_REG_RANGE, 0x03, fs);
	if (err < 0) {
		GSE_LOG("set range 0x%x fail\n", fs);
		return MSA311_ERR_I2C;
	}
	return MSA311_SUCCESS;
}

static int msa311_set_odr(struct i2c_client *client, u8 odr)
{
	int err;

	err = msa311_reg_update_bits(client, MSA311_REG_ODR,
		MSA311_ODR_MASK, odr & MSA311_ODR_MASK);
	if (err < 0) {
		GSE_LOG("set odr 0x%x fail\n", odr);
		return MSA311_ERR_I2C;
	}
	return MSA311_SUCCESS;
}

/* enable all three axes (the chip disables X/Y/Z after reset) */
static int msa311_enable_axes(struct i2c_client *client)
{
	int err;

	err = msa311_reg_update_bits(client, MSA311_REG_ODR,
		MSA311_AXIS_DIS_MASK, 0x00);
	if (err < 0) {
		GSE_LOG("enable axis fail\n");
		return MSA311_ERR_I2C;
	}
	return MSA311_SUCCESS;
}

static int msa311_set_power_mode(struct i2c_client *client, bool enable)
{
	int err;
	u8 mode;

	if (enable == sensor_power) {
		ACC_LOG("Sensor power status is newest!\n");
		return MSA311_SUCCESS;
	}

	mode = enable ? MSA311_PWR_NORMAL : MSA311_PWR_SUSPEND;
	err = msa311_reg_update_bits(client, MSA311_REG_PWR_MODE,
		MSA311_PWR_MODE_MASK, mode);
	if (err < 0) {
		GSE_LOG("set power mode failed!\n");
		return MSA311_ERR_I2C;
	}

	sensor_power = enable;
	return MSA311_SUCCESS;
}

static int msa311_set_data_resolution(struct msa311_i2c_data *obj)
{
	u8 range = 0;
	int err;

	err = msa311_reg_read(obj->client, MSA311_REG_RANGE, &range);
	if (err)
		return MSA311_ERR_I2C;

	range &= 0x03;
	obj->reso = &msa311_data_resolution[range];
	gsensor_gain.x = gsensor_gain.y = gsensor_gain.z =
		obj->reso->sensitivity;

	return MSA311_SUCCESS;
}

/*--------------------data path -------------------------------*/
static int msa311_read_data(struct i2c_client *client,
	s16 data[MSA311_AXES_NUM])
{
	u8 buf[MSA311_DATA_LEN] = {0};
	struct msa311_i2c_data *priv = i2c_get_clientdata(client);
	int i, v, err;

	if (client == NULL)
		return -EINVAL;

	/* one burst read of 0x02..0x07 */
	err = msa311_i2c_read_block(client, MSA311_REG_ACC_X_LSB,
		buf, MSA311_DATA_LEN);
	if (err < 0) {
		ACC_LOG("read MSA311 sensor data register err!\n");
		return -1;
	}

	for (i = 0; i < MSA311_AXES_NUM; i++) {
		/* ACC = (MSB[7:0] << 4) | LSB[7:4] */
		v = ((buf[i * 2 + 1] << 8) | buf[i * 2]) >> 4;
		/* 12 bit two's complement sign extension */
		if (v & 0x800)
			v -= 0x1000;
		data[i] = (s16)v;
	}

	if (priv && (atomic_read(&priv->trace) & ADX_TRC_RAWDATA))
		ACC_LOG("raw [%5d %5d %5d]\n", data[MSA311_AXIS_X],
			data[MSA311_AXIS_Y], data[MSA311_AXIS_Z]);

	return 0;
}

/* fill acc[] with the value in the HAL unit: m/s^2 * 1000 */
static int msa311_read_accel(struct i2c_client *client, int acc[MSA311_AXES_NUM])
{
	struct msa311_i2c_data *obj =
		(struct msa311_i2c_data *)i2c_get_clientdata(client);
	s16 data[MSA311_AXES_NUM] = {0};
	int i, res;

	res = msa311_read_data(client, data);
	if (res)
		return res;

	data[MSA311_AXIS_X] += obj->cali_sw[MSA311_AXIS_X];
	data[MSA311_AXIS_Y] += obj->cali_sw[MSA311_AXIS_Y];
	data[MSA311_AXIS_Z] += obj->cali_sw[MSA311_AXIS_Z];

	/* remap coordinate */
	for (i = 0; i < MSA311_AXES_NUM; i++)
		acc[obj->cvt.map[i]] = obj->cvt.sign[i] * data[i];

	/* the HAL divides the reported value by vender_div (1000) */
	for (i = 0; i < MSA311_AXES_NUM; i++)
		acc[i] = acc[i] * GRAVITY_EARTH_1000 / obj->reso->sensitivity;

	return 0;
}

static int msa311_read_sensor_data(struct i2c_client *client,
	char *buf, int bufsize)
{
	struct msa311_i2c_data *obj =
		(struct msa311_i2c_data *)i2c_get_clientdata(client);
	int acc[MSA311_AXES_NUM] = {0};

	if (buf == NULL || bufsize < 20)
		return -1;

	if (sensor_suspend == 1)
		return 0;

	if (msa311_read_accel(client, acc) != 0)
		return -3;

	sprintf(buf, "%04x %04x %04x", acc[MSA311_AXIS_X],
		acc[MSA311_AXIS_Y], acc[MSA311_AXIS_Z]);

	if (atomic_read(&obj->trace) & ADX_TRC_IOCTL)
		ACC_LOG("gsensor data: %s\n", buf);

	return 0;
}

static int msa311_read_raw_data(struct i2c_client *client, char *buf)
{
	s16 data[MSA311_AXES_NUM] = {0};

	if (buf == NULL)
		return -1;

	if (msa311_read_data(client, data) != 0)
		return -3;

	sprintf(buf, "%04x %04x %04x", data[MSA311_AXIS_X],
		data[MSA311_AXIS_Y], data[MSA311_AXIS_Z]);

	return 0;
}

/*--------------------calibration -------------------------------*/
static int msa311_reset_calibration(struct i2c_client *client)
{
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);

	memset(obj->cali_sw, 0x00, sizeof(obj->cali_sw));
	memset(obj->offset, 0x00, sizeof(obj->offset));

	return MSA311_SUCCESS;
}

static int msa311_read_calibration(struct i2c_client *client,
	struct SENSOR_DATA *data, int size)
{
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);
	int err = 0;

	if (size != sizeof(struct SENSOR_DATA)) {
		ACC_LOG("size mismatch\n");
		err = -1;
	} else {
		data->x = obj->cali_sw[MSA311_AXIS_X];
		data->y = obj->cali_sw[MSA311_AXIS_Y];
		data->z = obj->cali_sw[MSA311_AXIS_Z];
	}
	return err;
}

static int msa311_write_calibration(struct i2c_client *client,
	struct SENSOR_DATA *data, int size)
{
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);
	struct data_resolution *reso = obj->reso;
	int err = 0;

	if (size != sizeof(struct SENSOR_DATA)) {
		ACC_LOG("size mismatch\n");
		err = -1;
	} else {
		if (NULL == reso) {
			ACC_LOG("null pointer!!\n");
			return -1;
		}

		obj->cali_sw[MSA311_AXIS_X] =
			(s16)((data->x * reso->sensitivity +
				GRAVITY_EARTH_1000 / 2) / GRAVITY_EARTH_1000);
		obj->cali_sw[MSA311_AXIS_Y] =
			(s16)((data->y * reso->sensitivity +
				GRAVITY_EARTH_1000 / 2) / GRAVITY_EARTH_1000);
		obj->cali_sw[MSA311_AXIS_Z] =
			(s16)((data->z * reso->sensitivity +
				GRAVITY_EARTH_1000 / 2) / GRAVITY_EARTH_1000);

		if (atomic_read(&obj->trace) & ADX_TRC_CALI) {
			ACC_LOG(
			"cali_sw: %d %d %d\n",
				obj->cali_sw[MSA311_AXIS_X],
				obj->cali_sw[MSA311_AXIS_Y],
				obj->cali_sw[MSA311_AXIS_Z]);
		}
	}
	return err;
}

/*
 * MSA311 does not expose a classic self-test register like the ST parts.
 * Instead the vendor test is a plausibility check: while the device rests
 * flat, one axis must read close to +/-1g. This is what the factory tool
 * relies on for a "gsensor present && wired" verdict.
 */
static int msa311_self_test(struct i2c_client *client, char *buf, int bufsize)
{
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);
	int acc[MSA311_AXES_NUM] = {0};
	int i, maxval = 0, minval = 0, ret = 0;
	char *p = buf;

	if (buf == NULL || bufsize < 8)
		return -1;

	if (msa311_read_accel(client, acc) != 0)
		return -3;

	for (i = 0; i < MSA311_AXES_NUM; i++) {
		if (acc[i] > maxval)
			maxval = acc[i];
		if (acc[i] < minval)
			minval = acc[i];
	}

	/* |acc| of the dominant axis must be inside 0.5g .. 1.5g */
	if ((maxval < 5000 || maxval > 15000) &&
	    (-minval < 5000 || -minval > 15000)) {
		ret = -1;
		p += sprintf(p, "FAIL:%d,%d,%d\n", acc[MSA311_AXIS_X],
			acc[MSA311_AXIS_Y], acc[MSA311_AXIS_Z]);
	} else {
		p += sprintf(p, "PASS:%d,%d,%d\n", acc[MSA311_AXIS_X],
			acc[MSA311_AXIS_Y], acc[MSA311_AXIS_Z]);
	}

	if (atomic_read(&obj->selftest) == -1)
		ret = -1;

	return ret;
}

static int msa311_init(struct i2c_client *client, int reset_cali)
{
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);
	int res = 0;

	res = msa311_soft_reset(client);
	if (res < 0) {
		GSE_LOG("%s step 1 (soft reset)!\n", __func__);
		return res;
	}

	res = msa311_check_partid(client);
	if (res == MSA311_ERR_IDENTIFICATION) {
		/* do not abort: the vendor driver also kept going and let the
		 * upper layer decide (this is a bring-up driver)
		 */
		pr_err(MSA311_TAG
			"msa311_init: unexpected part id, keep going\n");
	} else if (res < 0) {
		GSE_LOG("%s step 2 (part id)!\n", __func__);
		return res;
	}

	res = msa311_set_range(client, MSA311_FS_2G);
	if (res < 0) {
		GSE_LOG("%s step 3 (range)!\n", __func__);
		return res;
	}

	res = msa311_set_data_resolution(obj);
	if (res < 0) {
		GSE_LOG("%s step 3b (resolution)!\n", __func__);
		return res;
	}

	res = msa311_enable_axes(client);
	if (res < 0) {
		GSE_LOG("%s step 4 (enable axis)!\n", __func__);
		return res;
	}

	res = msa311_set_odr(client, MSA311_ODR_125HZ);
	if (res < 0) {
		GSE_LOG("%s step 5 (odr)!\n", __func__);
		return res;
	}

	res = msa311_set_power_mode(client, enable_status);
	if (res < 0) {
		GSE_LOG("%s step 6 (power)!\n", __func__);
		return res;
	}

	if (reset_cali != 0) {
		res = msa311_reset_calibration(client);
		if (res < 0)
			return res;
	}

	return MSA311_SUCCESS;
}

/*--------------------sysfs attributes -------------------------*/
static ssize_t show_chipinfo_value(struct device_driver *ddri, char *buf)
{
	u8 partid = 0;

	if (NULL == obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	msa311_reg_read(obj_i2c_data->client, MSA311_REG_PARTID, &partid);

	return snprintf(buf, PAGE_SIZE,
		"msa311 partid:0x%02x i2c:%d addr:0x%02x direction:%d\n",
		partid, obj_i2c_data->hw->i2c_num,
		obj_i2c_data->client->addr, obj_i2c_data->hw->direction);
}

static ssize_t show_sensordata_value(struct device_driver *ddri, char *buf)
{
	char strbuf[MSA311_BUFSIZE] = {0};

	if (NULL == obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	if (msa311_read_sensor_data(obj_i2c_data->client, strbuf,
		MSA311_BUFSIZE) != 0)
		return -EINVAL;

	return snprintf(buf, PAGE_SIZE, "%s\n", strbuf);
}

static ssize_t show_rawdata_value(struct device_driver *ddri, char *buf)
{
	char strbuf[MSA311_BUFSIZE] = {0};

	if (NULL == obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	if (msa311_read_raw_data(obj_i2c_data->client, strbuf) != 0)
		return -EINVAL;

	return snprintf(buf, PAGE_SIZE, "%s\n", strbuf);
}

static ssize_t show_selftest_value(struct device_driver *ddri, char *buf)
{
	char strbuf[MSA311_BUFSIZE] = {0};
	int err;

	if (NULL == obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	err = msa311_self_test(obj_i2c_data->client, strbuf, MSA311_BUFSIZE);
	if (err < 0 && strbuf[0] == 0)
		return -EINVAL;

	return snprintf(buf, PAGE_SIZE, "%s", strbuf);
}

static ssize_t show_cali_value(struct device_driver *ddri, char *buf)
{
	struct msa311_i2c_data *obj;
	int err = 0, len = 0, res = 0;

	if (NULL == obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	obj = obj_i2c_data;

	mutex_lock(&msa311_op_mutex);

	{
		struct SENSOR_DATA sd;

		memset(&sd, 0, sizeof(sd));
		if (msa311_read_calibration(obj->client, &sd,
			sizeof(sd)) == 0)
			len += snprintf(buf+len, PAGE_SIZE-len,
				"[CALI] (%d, %d, %d)\n", sd.x, sd.y, sd.z);
	}

	{
		u8 off[MSA311_AXES_NUM] = {0};

		err = msa311_reg_read(obj->client, MSA311_REG_OFFSET_X, &off[0]);
		if (err)
			goto exit;
		err = msa311_reg_read(obj->client, MSA311_REG_OFFSET_Y, &off[1]);
		if (err)
			goto exit;
		err = msa311_reg_read(obj->client, MSA311_REG_OFFSET_Z, &off[2]);
		if (err)
			goto exit;

		obj->offset[0] = (s8)off[0];
		obj->offset[1] = (s8)off[1];
		obj->offset[2] = (s8)off[2];
	}

	len += snprintf(buf+len, PAGE_SIZE-len,
		"[HW ][%d] (%+3d, %+3d, %+3d) : (0x%02X, 0x%02X, 0x%02X)\n",
		msa311_offset_resolution.sensitivity,
		obj->offset[0], obj->offset[1], obj->offset[2],
		obj->offset[0], obj->offset[1], obj->offset[2]);
	len += snprintf(buf+len, PAGE_SIZE-len,
		"[SW ][%d] (%+3d, %+3d, %+3d)\n",
		obj->reso->sensitivity,
		obj->cali_sw[0], obj->cali_sw[1], obj->cali_sw[2]);
	len += snprintf(buf+len, PAGE_SIZE-len,
		"[GAIN][%d] (%+3d, %+3d, %+3d)\n",
		obj->reso->sensitivity,
		gsensor_gain.x, gsensor_gain.y, gsensor_gain.z);
	res = len;

exit:
	mutex_unlock(&msa311_op_mutex);
	return res;
}

static ssize_t store_cali_value(struct device_driver *ddri,
	const char *buf, size_t count)
{
	struct msa311_i2c_data *obj;
	int err, x, y, z;
	struct SENSOR_DATA sensor_data;

	if (!obj_i2c_data) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	obj = obj_i2c_data;

	if (sscanf(buf, "%d %d %d", &x, &y, &z) != 3)
		return -EINVAL;

	sensor_data.x = x;
	sensor_data.y = y;
	sensor_data.z = z;

	err = msa311_write_calibration(obj->client, &sensor_data,
		sizeof(sensor_data));
	if (err < 0)
		return -EINVAL;

	return count;
}

static ssize_t show_firlen_value(struct device_driver *ddri, char *buf)
{
	return snprintf(buf, PAGE_SIZE, "not support\n");
}

static ssize_t store_firlen_value(struct device_driver *ddri,
	const char *buf, size_t count)
{
	return -EINVAL;
}

static ssize_t show_trace_value(struct device_driver *ddri, char *buf)
{
	ssize_t res;

	if (obj_i2c_data == NULL) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	res = snprintf(buf, PAGE_SIZE, "0x%04X\n",
		atomic_read(&obj_i2c_data->trace));
	return res;
}

static ssize_t store_trace_value(struct device_driver *ddri,
	const char *buf, size_t count)
{
	struct msa311_i2c_data *obj;
	int trace;

	if (obj_i2c_data == NULL) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	obj = obj_i2c_data;

	if (kstrtoint(buf, 0, &trace) != 0)
		return -EINVAL;

	atomic_set(&obj->trace, trace);
	return count;
}

static ssize_t show_status_value(struct device_driver *ddri, char *buf)
{
	ssize_t len = 0;

	if (obj_i2c_data == NULL) {
		ACC_LOG("obj_i2c_data is null!\n");
		return -EINVAL;
	}

	if (obj_i2c_data->hw) {
		len += snprintf(buf+len, PAGE_SIZE-len,
			"CUST: i2c_num:%d addr:0x%02x direction:%d\n",
			obj_i2c_data->hw->i2c_num,
			obj_i2c_data->client->addr,
			obj_i2c_data->hw->direction);
	}

	len += snprintf(buf+len, PAGE_SIZE-len,
		"driver: power:%d suspend:%d enable:%d\n",
		sensor_power, sensor_suspend, enable_status);

	return len;
}

static DRIVER_ATTR(chipinfo, 0444, show_chipinfo_value, NULL);
static DRIVER_ATTR(sensordata, 0444, show_sensordata_value, NULL);
static DRIVER_ATTR(rawdata, 0444, show_rawdata_value, NULL);
static DRIVER_ATTR(selftest, 0444, show_selftest_value, NULL);
static DRIVER_ATTR(cali, 0644, show_cali_value, store_cali_value);
static DRIVER_ATTR(firlen, 0644, show_firlen_value, store_firlen_value);
static DRIVER_ATTR(trace, 0644, show_trace_value, store_trace_value);
static DRIVER_ATTR(status, 0444, show_status_value, NULL);

static struct driver_attribute *msa311_attr_list[] = {
	&driver_attr_chipinfo,
	&driver_attr_sensordata,
	&driver_attr_rawdata,
	&driver_attr_selftest,
	&driver_attr_cali,
	&driver_attr_firlen,
	&driver_attr_trace,
	&driver_attr_status,
};

static int msa311_create_attr(struct device_driver *driver)
{
	int idx, err = 0;
	int num = (int)(ARRAY_SIZE(msa311_attr_list));

	if (driver == NULL)
		return -EINVAL;

	for (idx = 0; idx < num; idx++) {
		err = driver_create_file(driver, msa311_attr_list[idx]);
		if (err) {
			ACC_LOG("driver_create_file (%s) = %d\n",
				msa311_attr_list[idx]->attr.name, err);
			break;
		}
	}
	return err;
}

static int msa311_delete_attr(struct device_driver *driver)
{
	int idx, err = 0;
	int num = (int)(ARRAY_SIZE(msa311_attr_list));

	if (!driver)
		return -EINVAL;

	for (idx = 0; idx < num; idx++)
		driver_remove_file(driver, msa311_attr_list[idx]);

	return err;
}

/*--------------------framework callbacks -------------------------*/
#ifdef CONFIG_PM_SLEEP
static int msa311_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);

	mutex_lock(&msa311_op_mutex);
	if (obj == NULL) {
		mutex_unlock(&msa311_op_mutex);
		ACC_LOG("null pointer!!\n");
		return -EINVAL;
	}

	msa311_set_power_mode(client, false);
	atomic_set(&obj->suspend, 1);
	mutex_unlock(&msa311_op_mutex);

	return 0;
}

static int msa311_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct msa311_i2c_data *obj = i2c_get_clientdata(client);
	int err;

	mutex_lock(&msa311_op_mutex);
	if (obj == NULL) {
		mutex_unlock(&msa311_op_mutex);
		ACC_LOG("null pointer!!\n");
		return -EINVAL;
	}

	err = msa311_init(client, 0);
	if (err) {
		mutex_unlock(&msa311_op_mutex);
		ACC_LOG("initialize client fail!!\n");
		return err;
	}
	atomic_set(&obj->suspend, 0);
	sensor_suspend = 0;
	mutex_unlock(&msa311_op_mutex);

	return 0;
}
#endif /*CONFIG_PM_SLEEP*/

static int msa311_i2c_detect(struct i2c_client *client,
	struct i2c_board_info *info)
{
	strcpy(info->type, MSA311_DEV_NAME);
	info->addr = MSA311_I2C_SLAVE_ADDR;
	return 0;
}

static int msa311_open_report_data(int open)
{
	/* the framework polls through acc_data_path.get_data */
	return 0;
}

static int msa311_enable_nodata(int en)
{
	int res = 0;
	bool power = false;

	if (en == 1)
		power = true;
	if (en == 0)
		power = false;

	enable_status = power;

	res = msa311_set_power_mode(obj_i2c_data->client, power);
	if (res != MSA311_SUCCESS) {
		ACC_LOG("MSA311_SetPowerMode fail!\n");
		return -1;
	}

	ACC_LOG("%s OK! power=%d\n", __func__, power);
	return 0;
}

static int msa311_batch(int flag, int64_t samplingPeriodNs,
	int64_t maxBatchReportLatencyNs)
{
	int value = 0;

	value = (int)samplingPeriodNs/1000/1000;
	ACC_LOG("%s(%d)\n", __func__, value);
	return 0;
}

static int msa311_flush(void)
{
	return acc_flush_report();
}

static int msa311_set_delay(u64 ns)
{
	int value = 0;
	u8 odr = MSA311_ODR_1HZ;
	int i, err;

	value = (int)ns/1000/1000;

	for (i = 0; i < ARRAY_SIZE(msa311_odr_map); i++) {
		if (value <= msa311_odr_map[i].max_ms) {
			odr = msa311_odr_map[i].odr;
			break;
		}
	}

	mutex_lock(&msa311_op_mutex);
	err = msa311_set_odr(obj_i2c_data->client, odr);
	mutex_unlock(&msa311_op_mutex);

	if (err != MSA311_SUCCESS)
		ACC_LOG("Set delay parameter error!\n");

	ACC_LOG("%s (%d ms -> odr idx %d)\n", __func__, value, odr);
	return 0;
}

static int msa311_get_data(int *x, int *y, int *z, int *status)
{
	int acc[MSA311_AXES_NUM] = {0};

	if (msa311_read_accel(obj_i2c_data->client, acc) != 0)
		return -1;

	*x = acc[MSA311_AXIS_X];
	*y = acc[MSA311_AXIS_Y];
	*z = acc[MSA311_AXIS_Z];
	*status = SENSOR_STATUS_ACCURACY_MEDIUM;

	return 0;
}

static int msa311_get_raw_data(int *x, int *y, int *z)
{
	s16 data[MSA311_AXES_NUM] = {0};

	if (msa311_read_data(obj_i2c_data->client, data) != 0)
		return -1;

	*x = data[MSA311_AXIS_X];
	*y = data[MSA311_AXIS_Y];
	*z = data[MSA311_AXIS_Z];

	return 0;
}

/*--------------------probe / remove ------------------------------*/
static int msa311_i2c_probe(struct i2c_client *client,
	const struct i2c_device_id *id)
{
	struct i2c_client *new_client;
	struct msa311_i2c_data *obj;
	int err = 0;
	int retry = 0;

	struct acc_control_path ctl = {0};
	struct acc_data_path data = {0};

	err = get_accel_dts_func(client->dev.of_node, hw);
	if (err < 0) {
		/* keep the vendor behaviour: no dts node is not fatal, the
		 * defaults below are used
		 */
		pr_err(MSA311_TAG "get cust_acc dts info fail, use default\n");
		hw->i2c_num = 1;
		hw->direction = 0;
		hw->power_id = -1;
		hw->power_vol = 0;
		hw->firlen = 0;
		hw->is_batch_supported = false;
	}

	/* same log line as the factory boot log, useful for diffing */
	pr_info(MSA311_PROBE_TAG
		"msa311_i2c_probe: i2c_number:%d, i2c_addr:0x%02x,"
		"obj->hw.direction=%d\n",
		hw->i2c_num, client->addr, hw->direction);

	if (client->addr == 0) {
		/* dtbo without a usable reg property */
		client->addr = hw->i2c_addr[0] ? hw->i2c_addr[0] :
			MSA311_I2C_SLAVE_ADDR;
		pr_info(MSA311_TAG "client addr forced to 0x%02x\n",
			client->addr);
	}

	obj = kzalloc(sizeof(*obj), GFP_KERNEL);
	if (!obj) {
		err = -ENOMEM;
		goto exit;
	}

	memset(obj, 0, sizeof(struct msa311_i2c_data));

	obj->hw = hw;

	err = hwmsen_get_convert(obj->hw->direction, &obj->cvt);
	if (err) {
		/* vendor wording, it shows up in the factory log as well */
		pr_err(MSA311_PROBE_TAG "msa311_i2c_probe:invalid direction: %d\n",
			obj->hw->direction);
		/* fall back to the identity mapping instead of failing the
		 * whole probe: a wrong orientation is better than no sensor
		 */
		memset(&obj->cvt, 0, sizeof(obj->cvt));
		obj->cvt.map[MSA311_AXIS_X] = MSA311_AXIS_X;
		obj->cvt.map[MSA311_AXIS_Y] = MSA311_AXIS_Y;
		obj->cvt.map[MSA311_AXIS_Z] = MSA311_AXIS_Z;
		obj->cvt.sign[MSA311_AXIS_X] = 1;
		obj->cvt.sign[MSA311_AXIS_Y] = 1;
		obj->cvt.sign[MSA311_AXIS_Z] = 1;
	}

	obj_i2c_data = obj;
	obj->client = client;
	new_client = obj->client;
	i2c_set_clientdata(new_client, obj);

	atomic_set(&obj->trace, 0);
	atomic_set(&obj->suspend, 0);
	atomic_set(&obj->selftest, 0);
	atomic_set(&obj->filter, 0);

#ifdef CONFIG_MSA311_LOWPASS
	if (obj->hw->firlen > C_MAX_FIR_LENGTH)
		atomic_set(&obj->firlen, C_MAX_FIR_LENGTH);
	else
		atomic_set(&obj->firlen, obj->hw->firlen);

	if (atomic_read(&obj->firlen) > 0)
		atomic_set(&obj->fir_en, 1);
#endif

	obj->reso = &msa311_data_resolution[MSA311_FS_2G];

	msa311_i2c_client = new_client;

	for (retry = 0; retry < 3; retry++) {
		err = msa311_init(new_client, 1);
		if (err == 0)
			break;
		ACC_LOG("msa311_device init client fail time: %d\n", retry);
	}
	if (err != 0)
		goto exit_init_failed;

	ctl.open_report_data = msa311_open_report_data;
	ctl.enable_nodata = msa311_enable_nodata;
	ctl.batch = msa311_batch;
	ctl.flush = msa311_flush;
	ctl.set_delay = msa311_set_delay;
	ctl.is_report_input_direct = false;
	ctl.is_support_batch = obj->hw->is_batch_supported;

	err = acc_register_control_path(&ctl);
	if (err) {
		ACC_LOG("register acc control path err\n");
		goto exit_kfree;
	}

	data.get_data = msa311_get_data;
	data.get_raw_data = msa311_get_raw_data;
	data.vender_div = 1000;
	err = acc_register_data_path(&data);
	if (err) {
		ACC_LOG("register acc data path err\n");
		goto exit_kfree;
	}

	err = msa311_create_attr(&(msa311_init_info.platform_diver_addr->driver));
	if (err) {
		ACC_LOG("create attribute err = %d\n", err);
		goto exit_create_attr_failed;
	}

	pr_info(MSA311_TAG "%s: OK\n", __func__);
	msa311_init_flag = 0;
	return 0;

exit_create_attr_failed:
	msa311_delete_attr(&(msa311_init_info.platform_diver_addr->driver));
exit_kfree:
	kfree(obj);
exit_init_failed:
exit:
	pr_err(MSA311_TAG "%s: err = %d\n", __func__, err);
	msa311_init_flag = -1;
	return err;
}

static int msa311_i2c_remove(struct i2c_client *client)
{
	int err = 0;

	err = msa311_delete_attr(
		&(msa311_init_info.platform_diver_addr->driver));
	if (err)
		ACC_LOG("msa311_delete_attr fail: %d\n", err);

	msa311_i2c_client = NULL;
	/* NOTE: unlike several MTK reference drivers we do not call
	 * i2c_unregister_device(client) here - the i2c core owns the
	 * client and unregisters it itself, doing it twice is a double free.
	 */
	kfree(i2c_get_clientdata(client));
	return 0;
}

static int msa311_remove(void)
{
	i2c_del_driver(&msa311_i2c_driver);
	return 0;
}

static int msa311_local_init(void)
{
	pr_info(MSA311_TAG "msa311_local_init\n");

	if (i2c_add_driver(&msa311_i2c_driver)) {
		GSE_LOG("add driver error\n");
		return -1;
	}

	if (msa311_init_flag == -1)
		return -1;

	return 0;
}

static int __init msa311_init_driver(void)
{
	pr_info(MSA311_TAG "msa311_init\n");
	acc_driver_add(&msa311_init_info);
	return 0;
}

static void __exit msa311_exit_driver(void)
{
	msa311_remove();
}

module_init(msa311_init_driver);
module_exit(msa311_exit_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MSA311 I2C accelerometer driver (sensors-1.0)");
MODULE_AUTHOR("ported for MT6771 k71v1_64_bsp");
