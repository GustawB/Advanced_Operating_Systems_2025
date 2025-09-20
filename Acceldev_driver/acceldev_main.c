#include <linux/module.h>
#include <linux/pci.h>

#include "device_commands.h"
#include "acceldev_ioctl.h"
#include "interrupts.h"
#include "buffer_mm.h"
#include "common.h"

MODULE_LICENSE("GPL");
struct acceldev_device *acceldev_devices[ACCELDEV_DEVICE_LIMIT];
DEFINE_SPINLOCK(acceldev_devices_lock);
static dev_t acceldev_devno;
struct class acceldev_class = {
    .name = ACCELDEV_NAME,
};

static int acceldev_open(struct inode *inode, struct file *file)
{
	int new_ctx;
	struct acceldev_ctx *ctx;
    struct acceldev_device *adev = container_of(inode->i_cdev,
		struct acceldev_device, cdev);
	
    spin_lock_bh(&adev->context_lock);
	for (new_ctx = 0; new_ctx < ACCELDEV_MAX_CONTEXTS; ++new_ctx) {
		if (!adev->occupied_ctxs[new_ctx])
			break;
	}
    if (new_ctx >= ACCELDEV_MAX_CONTEXTS) {
        spin_unlock_bh(&adev->context_lock);
        return -ENOSPC;
    }
	adev->occupied_ctxs[new_ctx] = 1;
    spin_unlock_bh(&adev->context_lock);
    
    ctx = kzalloc(sizeof *ctx, GFP_KERNEL);
	if (!ctx) {
		spin_lock_bh(&adev->context_lock);
		adev->occupied_ctxs[new_ctx] = 0;
		spin_unlock_bh(&adev->context_lock);
		return -ENOMEM;
	}

    ctx->adev = adev;
	ctx->ctx_idx = new_ctx;
	ctx->last_handled_user_intr = 0;
    file->private_data = ctx;

	INIT_LIST_HEAD(&ctx->context_list_entry);
	INIT_LIST_HEAD(&ctx->buffer_list_head);
	INIT_LIST_HEAD(&ctx->user_wait_list_head);
	sema_init(&ctx->wait.sem, 0);

	spin_lock_bh(&adev->context_lock);
	list_add_tail(&ctx->context_list_entry, &adev->context_list_head);
	spin_unlock_bh(&adev->context_lock);

	ctx->wait.fence = -1;
	ctx->f = file;
	ctx->wait.of_flag = 0;

    return nonseekable_open(inode, file);
}

static int acceldev_release(struct inode *inode, struct file *file)
{
	void *config_entry;
    struct acceldev_ctx *ctx = file->private_data;
	struct acceldev_device *dev = ctx->adev;

	device_fence(ctx, NULL, 0);

	down(&ctx->wait.sem);

	spin_lock_bh(&dev->context_lock);
	dev->occupied_ctxs[ctx->ctx_idx] = 0;
	list_del(&ctx->context_list_entry);
	config_entry = &(((struct acceldev_context_on_device_config*)
							dev->context_configs)[ctx->ctx_idx]);
	memset(config_entry, 0, sizeof (struct acceldev_context_on_device_config));
	kfree(ctx);
	spin_unlock_bh(&dev->context_lock);
	return 0;
}

static const struct file_operations acceldev_file_ops = {
	.owner = THIS_MODULE,
    .open = acceldev_open,
    .unlocked_ioctl = acceldev_ioctl,
    .compat_ioctl = acceldev_ioctl,
    .release = acceldev_release,
};

static int acceldev_probe(struct pci_dev *pdev,
	const struct pci_device_id *pci_id) 
{
    int err, i;

    struct acceldev_device *dev = kzalloc(sizeof *dev, GFP_KERNEL);
	if (!dev) {
		err = -ENOMEM;
		goto out_alloc;
	}

	if (alloc_tasklet(dev, CMD_ERROR, handle_cmd_error) ||
		alloc_tasklet(dev, DEVICE_FENCE, handle_device_fence) ||
		alloc_tasklet(dev, USER_FENCE, handle_user_fence)) {
		err = -ENOMEM;
		goto out_tasklets;
	}

    pci_set_drvdata(pdev, dev);
	dev->pdev = pdev;

	spin_lock_bh(&acceldev_devices_lock);
    for (i = 0; i < ACCELDEV_DEVICE_LIMIT; i++)
		if (!acceldev_devices[i])
			break;
    if (i == ACCELDEV_DEVICE_LIMIT) {
		err = -ENOSPC;
		spin_unlock_bh(&acceldev_devices_lock);
		goto out_slot;
	}
	acceldev_devices[i] = dev;
	dev->idx = i;
	spin_unlock_bh(&acceldev_devices_lock);

	if ((err = pci_enable_device(pdev)))
		goto out_enable;

    if ((err = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(64))))
		goto out_mask;
    pci_set_master(pdev);

	dev->context_configs = dma_alloc_coherent(&dev->pdev->dev,
							ACCELDEV_MAX_CONTEXTS *
							sizeof(struct acceldev_context_on_device_config),
							&dev->context_configs_dma, GFP_KERNEL);
	if (!dev->context_configs) {
		err = -ENOMEM;
		goto out_mask;
	}

    if ((err = pci_request_regions(pdev, ACCELDEV_NAME)))
		goto out_regions;

	if (!(dev->bar = pci_iomap(pdev, 0, 0))) {
		err = -ENOMEM;
		goto out_bar;
	}

	if ((err = request_irq(pdev->irq, acceldev_isr,
		IRQF_SHARED, ACCELDEV_NAME, dev)))
		goto out_irq;

	memset(dev->context_configs, 0, ACCELDEV_MAX_CONTEXTS *
			sizeof(struct acceldev_context_on_device_config));

	acceldev_iow_lower32(dev, ACCELDEV_CONTEXTS_CONFIGS,
						dev->context_configs_dma);
	acceldev_iow_upper32(dev, ACCELDEV_CONTEXTS_CONFIGS + ARG_1,
						dev->context_configs_dma);
	acceldev_iow(dev, ACCELDEV_CONTEXTS_CONFIGS,
				lower_32_bits(dev->context_configs_dma));
	acceldev_iow(dev, ACCELDEV_CONTEXTS_CONFIGS + sizeof(int),
				upper_32_bits(dev->context_configs_dma));
	set_device_state(dev, 0xFFFFFFFF, 1);
	acceldev_fill(dev, ACCELDEV_CMD_FENCE_LAST);
	acceldev_clear(dev, ACCELDEV_CMD_FENCE_WAIT);

    cdev_init(&dev->cdev, &acceldev_file_ops);
    if ((err = cdev_add(&dev->cdev, acceldev_devno + dev->idx, 1)))
		goto out_cdev;

    dev->dev = device_create(&acceldev_class,
			&dev->pdev->dev, acceldev_devno + dev->idx, dev,
			"acceldev%d", dev->idx);

    if (IS_ERR(dev->dev))
		dev->dev = 0;

	spin_lock_init(&dev->context_lock);
	dev->fence_count = 1;
	dev->of_flag = 0;
	INIT_LIST_HEAD(&dev->context_list_head);
	mutex_init(&dev->feed_lock);

	return 0;

out_cdev:
	set_device_state(dev, 0x00000000, 0);
	acceldev_clear(dev, ACCELDEV_CONTEXTS_CONFIGS);
	acceldev_clear(dev, ACCELDEV_CONTEXTS_CONFIGS + sizeof(int));
out_irq:
	pci_iounmap(pdev, dev->bar);
out_bar:
	pci_release_regions(pdev);
out_regions:
out_mask:
	pci_disable_device(pdev);
out_enable:
	spin_lock_bh(&acceldev_devices_lock);
	acceldev_devices[dev->idx] = 0;
	spin_unlock_bh(&acceldev_devices_lock);
out_slot:
	kfree(dev);
out_tasklets:
	for (int k = 0; k < MAX_TASKLET; ++k) {
		if (dev->tasklets[k])
			free_tasklet(dev, k);
	}
out_alloc:
	return err;
}

static void acceldev_remove(struct pci_dev *pdev) 
{
	struct acceldev_device *dev = pci_get_drvdata(pdev);
	if (dev->dev)
		device_destroy(&acceldev_class, acceldev_devno + dev->idx);
		
	cdev_del(&dev->cdev);
	acceldev_clear(dev, ACCELDEV_INTR);

	dma_free_coherent(&dev->pdev->dev, ACCELDEV_MAX_CONTEXTS *
						sizeof(struct acceldev_context_on_device_config),
						dev->context_configs, dev->context_configs_dma);

	free_irq(pdev->irq, dev);
	pci_iounmap(pdev, dev->bar);
	pci_release_regions(pdev);
	pci_disable_device(pdev);
	spin_lock_bh(&acceldev_devices_lock);
	acceldev_devices[dev->idx] = 0;
	spin_unlock_bh(&acceldev_devices_lock);

	for (int i = 0; i < MAX_TASKLET; ++i) {
		free_tasklet(dev, i);
	}

	kfree(dev);
}

static int acceldev_suspend(struct pci_dev *pdev, pm_message_t state)
{
	struct acceldev_device *dev = pci_get_drvdata(pdev);
	set_device_state(dev, 0x00000000, 0);
    return 0;
}

static int acceldev_resume(struct pci_dev *pdev)
{
	struct acceldev_device *dev = pci_get_drvdata(pdev);
	set_device_state(dev, 0xFFFFFFFF, 1);
    return 0;
}

static struct pci_device_id acceldev_pciids[] = {
	{ PCI_DEVICE(ACCELDEV_VENDOR_ID, ACCELDEV_DEVICE_ID) },
	{ 0 }
};

static struct pci_driver acceldev_pci_driver = {
    .name = ACCELDEV_NAME,
    .id_table = acceldev_pciids,
	.probe = acceldev_probe,
	.remove = acceldev_remove,
	.suspend = acceldev_suspend,
	.resume = acceldev_resume,
};

static int acceldev_init(void)
{
    int err;
    if ((err = alloc_chrdev_region(&acceldev_devno, 0,
		ACCELDEV_DEVICE_LIMIT, ACCELDEV_NAME)))
        goto err_chrdev;
    if ((err = class_register(&acceldev_class)))
		goto err_class;
	if ((err = pci_register_driver(&acceldev_pci_driver)))
		goto err_pci;
    return 0;

err_pci:
	class_unregister(&acceldev_class);
err_class:
	unregister_chrdev_region(acceldev_devno, ACCELDEV_DEVICE_LIMIT);
err_chrdev:
	return err;
}

static void acceldev_exit(void)
{
    pci_unregister_driver(&acceldev_pci_driver);
	class_unregister(&acceldev_class);
	unregister_chrdev_region(acceldev_devno, ACCELDEV_MAX_CONTEXTS);
}

module_init(acceldev_init);
module_exit(acceldev_exit);