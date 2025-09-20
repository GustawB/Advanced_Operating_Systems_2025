#include <linux/module.h>

#include "acceldev_ioctl.h"
#include "device_commands.h"
#include "buffer_mm.h"

static int acceldev_create_buffer(struct acceldev_ctx *ctx, unsigned long ptr)
{
	int res;
	struct acceldev_ioctl_create_buffer p;

	if (copy_from_user(&p, (void __user *)ptr, sizeof p))
		return -EFAULT;

	res = create_buffer(ctx, &p);
	if (res < 0)
		return res;

	if (p.type == BUFFER_TYPE_DATA) {
		if (copy_to_user(p.result, &p.size, sizeof(uint32_t)))
			return -EFAULT;
	}

	spin_lock_bh(&ctx->adev->context_lock);
	ctx->f = get_file(ctx->f);
	spin_unlock_bh(&ctx->adev->context_lock);

	return res;
}

static int acceldev_wait(struct acceldev_ctx *ctx, unsigned long ptr)
{
	struct acceldev_ioctl_wait p;
	struct acceldev_device *dev;
	struct user_wait *uw;
	int32_t counter;
	int8_t status;

	if (copy_from_user(&p, (void __user *)ptr, sizeof p))
		return -EFAULT;

	dev = ctx->adev;
	uw = kzalloc(sizeof *uw, GFP_KERNEL);
	if (!uw)
		return -ENOMEM;

	spin_lock_bh(&dev->context_lock);
	counter = ((struct acceldev_context_on_device_config*)
					ctx->adev->context_configs)[ctx->ctx_idx].fence_counter;
	status = ((struct acceldev_context_on_device_config*)
				dev->context_configs)[ctx->ctx_idx].status;

	if (acceldev_context_on_device_config_is_error(status)) {
		spin_unlock_bh(&dev->context_lock);
		kfree(uw);
		return -EIO;
	}
	else if (p.fence_wait <= counter) {
		spin_unlock_bh(&dev->context_lock);
		kfree(uw);
		return 0;
	}
	else {
		int ret = 0;
		sema_init(&uw->wait.sem, 0);
		uw->wait.fence = p.fence_wait;
		uw->wait.of_flag = ctx->wait.of_flag;
		INIT_LIST_HEAD(&uw->user_wait_list_entry);
		list_add_tail(&uw->user_wait_list_entry, &ctx->user_wait_list_head);
		spin_unlock_bh(&dev->context_lock);

		down(&uw->wait.sem);

		spin_lock_bh(&dev->context_lock);
		list_del(&uw->user_wait_list_entry);
		status = ((struct acceldev_context_on_device_config*)
				dev->context_configs)[ctx->ctx_idx].status;
		if (acceldev_context_on_device_config_is_error(status))
			ret = -EINTR;
		kfree(uw);
		spin_unlock_bh(&dev->context_lock);
		return ret;
	}
}

static int acceldev_run(struct acceldev_ctx *ctx, unsigned long ptr)
{
	struct acceldev_ioctl_run p;
	struct list_head *node;
	struct device_buffer *res, *tmp;

	if (copy_from_user(&p, (void __user *)ptr, sizeof p))
		return -EFAULT;

	spin_lock_bh(&ctx->adev->context_lock);
	res = NULL;
	list_for_each(node, &ctx->buffer_list_head) {
		tmp = list_entry(node,
			struct device_buffer, buffer_list_entry);
		if (tmp->fd == p.cfd && tmp->slot == -1)
			res = tmp;
	}

	if (!res || p.addr % ALIGNMENT || p.size > res->size ||
		p.size % ALIGNMENT) {
		spin_unlock_bh(&ctx->adev->context_lock);
		return -EINVAL;
	}

	spin_unlock_bh(&ctx->adev->context_lock);
	device_run(ctx, res->pt->page_table_dma, p.addr, p.size);
	return 0;
}

long acceldev_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int res;
	struct acceldev_ctx *ctx = (struct acceldev_ctx*)file->private_data;
	
	spin_lock_bh(&ctx->adev->context_lock);
	if (acceldev_context_on_device_config_is_error(
            ((struct acceldev_context_on_device_config*)
			ctx->adev->context_configs)[ctx->ctx_idx].status)) {
		spin_unlock_bh(&ctx->adev->context_lock);
		return -EIO;
	}
	spin_unlock_bh(&ctx->adev->context_lock);

	switch (cmd) {
	case ACCELDEV_IOCTL_CREATE_BUFFER:
		res = acceldev_create_buffer(ctx, arg);
		break;
	case ACCELDEV_IOCTL_RUN:
		res = acceldev_run(ctx, arg);
		break;
	case ACCELDEV_IOCTL_WAIT:
		res = acceldev_wait(ctx, arg);
		break;
	default:
		res = -ENOTTY;
		break;
	}
    return res;
}
