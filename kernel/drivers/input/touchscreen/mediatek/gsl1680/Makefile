# Silead GSL1680 (gsl1680) touchscreen driver for the MTK tpd framework.
# Reuses CONFIG_TOUCHSCREEN_MTK_GSLX680 so that the board .config stays as-is.

ccflags-y += -I$(srctree)/drivers/misc/mediatek/include/mt-plat/
ccflags-y += -I$(srctree)/drivers/input/touchscreen/mediatek
ccflags-y += -I$(srctree)/drivers/misc/mediatek/include/mt-plat/$(MTK_PLATFORM)/include

obj-$(CONFIG_TOUCHSCREEN_MTK_GSLX680) += gsl_ts_driver.o
obj-$(CONFIG_TOUCHSCREEN_MTK_GSLX680) += gsl_point_id.o
ccflags-y += -DGSL_CAL
ccflags-y += -DGSL_CAL_YOFF=44 -DGSL_CAL_YPX_N=399 -DGSL_CAL_YPX_D=438
# no x mirror (variant D)
ccflags-y += -DGSL_CAL_XOFF=13 -DGSL_CAL_XPY_N=959 -DGSL_CAL_XPY_D=1007
