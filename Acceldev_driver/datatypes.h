#ifndef DATATYPES_H
#define DATATYPES_H

#include <linux/cdev.h>

#include "acceldev.h"

#define ACCELDEV_DEVICE_LIMIT 2
#define ALIGNMENT 4 // 4 bytes

enum Tasklets {
    CMD_ERROR,
    DEVICE_FENCE,
    USER_FENCE,

    MAX_TASKLET
};

#define ARG_0 0
#define ARG_1 4
#define ARG_2 8
#define ARG_3 12
#define ARG_4 16

// Per-device structure
struct acceldev_device {
    struct pci_dev *pdev;
	struct cdev cdev;
	int idx;
	struct device *dev;
	void __iomem *bar;
	void *context_configs;
	dma_addr_t context_configs_dma;
	spinlock_t context_lock;
	struct list_head context_list_head;
	int occupied_ctxs[ACCELDEV_MAX_CONTEXTS];
	int fence_count;
	int of_flag;
	struct tasklet_struct *tasklets[MAX_TASKLET];
	struct mutex feed_lock;
};

// Uniform wrapper structure used by contexts and buffers to wait
// for the device interrupt. sem is used to wait; it is raised
// in the appropriate tasklet.
struct wait {
	int fence;
	int of_flag;
	struct semaphore sem;
};

// Per-context structure.
struct acceldev_ctx {
    struct acceldev_device *adev;
	int ctx_idx;
	int buffers[ACCELDEV_NUM_BUFFERS];
	struct list_head context_list_entry;
	struct list_head buffer_list_head;
	struct file* f;
	struct list_head user_wait_list_head;
	int last_handled_user_intr;
	int device_of_flag;
	struct wait wait;
};

// Used to schedule waiting for the user interrupt.
// 
struct user_wait {
	struct list_head user_wait_list_entry;
	struct wait wait;
};

// Holds data of the device pg. 
struct page_table {
	u32 *page_table_virt;
	dma_addr_t page_table_dma;
	unsigned long *pages;
	dma_addr_t *pages_dma;
	int pages_count;
};

// Per-buffer structure. It is used by both CODE and DATA buffers.
struct device_buffer {
	struct acceldev_ctx *ctx;
	struct page_table *pt;
	void *data;
	dma_addr_t data_dma;
	int fd;
	int size;
	int slot;
	struct list_head buffer_list_entry;
	enum acceldev_buffer_type type;
	struct file *file;
	struct wait wait;
};

#endif /* DATATYPES_H */