/*
 *  exfat_xattr.c
 *
 *  Virtual xattr support for the Samsung exFAT driver (CONFIG_EXFAT_VIRTUAL_XATTR).
 *
 *  Ported from the Samsung exFAT 1.2.x "exfat-nofuse" virtual xattr code
 *  (fs/exfat/exfat_xattr.c + the CONFIG_EXFAT_VIRTUAL_XATTR hunks of
 *  fs/exfat/exfat_super.c of the 1.2.24 tree) onto the MTK 1.2.9 based
 *  fs/exfat driver.
 *
 *  Purpose: Android/SELinux cannot store a label on an exFAT inode, so the
 *  driver fakes up a read-only "security.selinux" attribute carrying a fixed
 *  default label. Setting any xattr is refused with -EOPNOTSUPP; removal is
 *  a no-op which allows the VFS/SELinux to "remove" the label.
 *
 *  This file is only built when CONFIG_EXFAT_VIRTUAL_XATTR is enabled.
 */

#include <linux/version.h>
#include <linux/fs.h>
#include <linux/dcache.h>
#include <linux/xattr.h>

#ifndef CONFIG_EXFAT_VIRTUAL_XATTR_SELINUX_LABEL
#define CONFIG_EXFAT_VIRTUAL_XATTR_SELINUX_LABEL	("undefined")
#endif

static const char default_xattr[] = CONFIG_EXFAT_VIRTUAL_XATTR_SELINUX_LABEL;

/* only "security.selinux" is virtualized, everything else is unsupported */
static int exfat_can_support(const char *name)
{
	if (!name || strcmp(name, "security.selinux"))
		return -1;
	return 0;
}

ssize_t exfat_virtual_xattr_get(const char *name, void *value, size_t size)
{
	size_t len;

	if (exfat_can_support(name))
		return -EOPNOTSUPP;

	len = strlen(default_xattr);

	if (value) {
		if (size < len)
			return -ERANGE;
		memcpy(value, default_xattr, len);
		((char *)value)[len] = '\0';
	}

	return len;
}

int exfat_virtual_xattr_set(const char *name, const void *value, size_t size,
		int flags)
{
	if (exfat_can_support(name))
		return -EOPNOTSUPP;

	/* the label is virtual: pretend the (identical) value was stored */
	return 0;
}

int exfat_virtual_xattr_remove(const char *name)
{
	if (exfat_can_support(name))
		return -EOPNOTSUPP;

	return 0;
}

ssize_t exfat_listxattr(struct dentry *dentry, char *list, size_t size)
{
	return 0;
}
EXPORT_SYMBOL(exfat_listxattr);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 9, 0)
static int exfat_xattr_get(const struct xattr_handler *handler,
		struct dentry *dentry, struct inode *inode,
		const char *name, void *buffer, size_t size)
{
	return exfat_virtual_xattr_get(name, buffer, size);
}

static int exfat_xattr_set(const struct xattr_handler *handler,
		struct dentry *dentry, struct inode *inode,
		const char *name, const void *value, size_t size,
		int flags)
{
	return exfat_virtual_xattr_set(name, value, size, flags);
}

static const struct xattr_handler exfat_xattr_handler = {
	.prefix = "",	/* match anything */
	.get	= exfat_xattr_get,
	.set	= exfat_xattr_set,
};

static const struct xattr_handler *exfat_xattr_handlers[] = {
	&exfat_xattr_handler,
	NULL
};

void setup_exfat_xattr_handler(struct super_block *sb)
{
	sb->s_xattr = exfat_xattr_handlers;
}

#else /* LINUX_VERSION_CODE < KERNEL_VERSION(4, 9, 0) */

int exfat_setxattr(struct dentry *dentry, const char *name, const void *value,
		size_t size, int flags)
{
	return exfat_virtual_xattr_set(name, value, size, flags);
}

ssize_t exfat_getxattr(struct dentry *dentry, const char *name, void *value,
		size_t size)
{
	return exfat_virtual_xattr_get(name, value, size);
}

int exfat_removexattr(struct dentry *dentry, const char *name)
{
	return exfat_virtual_xattr_remove(name);
}

void setup_exfat_xattr_handler(struct super_block *sb)
{
	/* inode_operations hooks are used on pre-4.9 kernels */
}

#endif /* LINUX_VERSION_CODE >= KERNEL_VERSION(4, 9, 0) */
