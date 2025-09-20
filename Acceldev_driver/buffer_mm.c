#include <linux/module.h>
#include <linux/cdev.h>
#include <linux/mm.h>
#include <linux/dma-mapping.h>
#include <linux/pci.h>
#include <linux/file.h>
#include <linux/anon_inodes.h>

#include "buffer_mm.h"
#include "device_commands.h"

static vm_fault_t buf_fault(struct vm_fault *vmf)
{
	struct vm_area_struct *vma = vmf->vma;
	struct device_buffer *buf = vma->vm_private_data;

	if (vmf->pgoff >= buf->pt->pages_count)
		return VM_FAULT_SIGBUS;

	unsigned long page_addr = ((unsigned long *)buf->pt->pages)[vmf->pgoff];
	struct page *p = virt_to_page(page_addr);

	get_page(p);
	vmf->page = p;
	return 0;
}

static struct vm_operations_struct buf_vm_ops = {
	.fault = buf_fault,
};

static int buf_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct device_buffer *buf = file->private_data;
	buf->file = file;
	vma->vm_ops = &buf_vm_ops;
	vma->vm_private_data = buf;
	return 0;
}

static int buf_release (struct inode *inode, struct file *file)
{
	dma_addr_t bus_addr;
	void* addr;
	struct device_buffer *buf = (struct device_buffer*)file->private_data;
	struct acceldev_ctx *ctx = buf->ctx;
	struct acceldev_device *dev = ctx->adev;

	device_fence(buf->ctx, buf, 0);

	down(&buf->wait.sem);

	if (buf->type == BUFFER_TYPE_DATA)
		device_bind_slot(buf->ctx, buf->slot, 0x000000);

	spin_lock_bh(&dev->context_lock);
	if (buf->type == BUFFER_TYPE_DATA)
		ctx->buffers[buf->slot] = 0;
	list_del(&buf->buffer_list_entry);
		
	file->private_data = NULL;
	dma_free_coherent(&dev->pdev->dev, ACCELDEV_PAGE_SIZE,
		buf->pt->page_table_virt, buf->pt->page_table_dma);
	for (int i = 0; i < buf->pt->pages_count; ++i) {
		bus_addr = ((dma_addr_t*)buf->pt->pages_dma)[i];
		addr = (void*)buf->pt->pages[i];
		dma_free_coherent(&dev->pdev->dev, ACCELDEV_PAGE_SIZE, addr, bus_addr);
	}
	fput(buf->ctx->f); // for sync ctx close
	kfree(buf->pt->pages);
	kfree(buf->pt->pages_dma);
	kfree(buf->pt);
	kfree(buf);
	spin_unlock_bh(&dev->context_lock);
	return 0;
}

static const struct file_operations code_buf_ops = {
	.owner = THIS_MODULE,
	.mmap = buf_mmap,
	.release = buf_release,
};

static int create_page_table(int size, struct acceldev_ctx *ctx,
	struct device_buffer *db)
{
	int npages;
	struct page_table *pt = kzalloc(sizeof *pt, GFP_KERNEL);
	if (!pt)
		return -ENOMEM;

	pt->page_table_virt = dma_alloc_coherent(&ctx->adev->pdev->dev,
		ACCELDEV_PAGE_SIZE, &pt->page_table_dma, GFP_KERNEL);
	if (!pt->page_table_virt)
    	return -ENOMEM;

	npages = size >> ACCELDEV_PAGE_SHIFT;
	if (npages << ACCELDEV_PAGE_SHIFT != size)
		++npages; // Not aligned size.

	pt->pages = kmalloc(npages * sizeof (unsigned long), GFP_KERNEL);
	pt->pages_dma = kmalloc(npages * sizeof (dma_addr_t), GFP_KERNEL);
	pt->pages_count = npages;

	for (int i = 0; i < npages; ++i) {
		((unsigned long *)pt->pages)[i] = (unsigned long)dma_alloc_coherent
			(&ctx->adev->pdev->dev, ACCELDEV_PAGE_SIZE,
			&((dma_addr_t*)pt->pages_dma)[i], GFP_KERNEL);
		((u32 *)pt->page_table_virt)[i] = ((u32)(((dma_addr_t*)
			pt->pages_dma)[i] >> PAGE_SHIFT) << 4) | 1;
	}
	db->pt = pt;
	return 0;
}

int create_buffer(struct acceldev_ctx *ctx,
	struct acceldev_ioctl_create_buffer *meta)
{
	int ret = 0, i = -1, fd;
	struct device_buffer *buf;

	if (meta->size >= ACCELDEV_BUFFER_MAX_SIZE)
		return -EINVAL;

	if (meta->type == BUFFER_TYPE_DATA) {
		spin_lock_bh(&ctx->adev->context_lock);
		for (i = 0; i < ACCELDEV_NUM_BUFFERS; ++i) {
			if (!ctx->buffers[i]) {
				ctx->buffers[i] = 1;
				break;
			}
		}
		spin_unlock_bh(&ctx->adev->context_lock);

		if (i == ACCELDEV_NUM_BUFFERS)
			return -EINVAL;
	}

	buf = kzalloc(sizeof(*buf), GFP_KERNEL);
	if (!buf) {
		ret = -ENOMEM;
		goto fail_slot;
	}

	buf->ctx = ctx;
	buf->slot = (meta->type == BUFFER_TYPE_CODE) ? -1 : i;
	buf->type = meta->type;

	ret = create_page_table(meta->size, ctx, buf);
	if (ret)
		goto fail_buf;

	buf->size = meta->size;

	fd = anon_inode_getfd(meta->type == BUFFER_TYPE_CODE ? "code" : "data",
	                      &code_buf_ops, buf, O_RDWR);
	if (fd < 0) {
		ret = fd;
		goto fail_buf;
	}

	if (meta->type == BUFFER_TYPE_DATA) {
		device_bind_slot(ctx, buf->slot, buf->pt->page_table_dma);
		meta->size = buf->slot;
	}

	spin_lock_bh(&ctx->adev->context_lock);
	INIT_LIST_HEAD(&buf->buffer_list_entry);
	list_add_tail(&buf->buffer_list_entry, &ctx->buffer_list_head);
	sema_init(&buf->wait.sem, 0);
	spin_unlock_bh(&ctx->adev->context_lock);

	buf->fd = fd;
	buf->wait.fence = -1;

	return fd;

fail_buf:
	kfree(buf);
fail_slot:
	if (meta->type == BUFFER_TYPE_DATA && i >= 0) {
		spin_lock_bh(&ctx->adev->context_lock);
		ctx->buffers[i] = 0;
		spin_unlock_bh(&ctx->adev->context_lock);
	}
	return ret;
}
