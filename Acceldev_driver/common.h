#ifndef CONSTANTS_H
#define CONSTANTS_H

#include <asm-generic/iomap.h>

#include "datatypes.h"

static inline void acceldev_iow(struct acceldev_device *dev,
	uint32_t reg, uint32_t val)
{
	iowrite32(val, dev->bar + reg);
}

static inline uint32_t acceldev_ior(struct acceldev_device *dev, uint32_t reg)
{
	uint32_t res = ioread32(dev->bar + reg);
	return res;
}

static inline void acceldev_fill(struct acceldev_device *dev, uint32_t reg)
{
    iowrite32(0xFFFFFFFF, dev->bar + reg);
}

static inline void acceldev_clear(struct acceldev_device *dev, uint32_t reg)
{
    iowrite32(0x00000000, dev->bar + reg);
}

static inline void acceldev_iow_lower32(struct acceldev_device *dev,
	uint32_t reg, uint64_t addr)
{
	iowrite32(lower_32_bits(addr), dev->bar + reg);
}

static inline void acceldev_iow_upper32(struct acceldev_device *dev,
	uint32_t reg, uint64_t addr)
{
	iowrite32(upper_32_bits(addr), dev->bar + reg);
}

static inline int alloc_tasklet(struct acceldev_device *dev, int idx,
	void (*handler)(unsigned long data))
{
	struct tasklet_struct *tasklet;
	tasklet = kmalloc(sizeof(struct tasklet_struct), GFP_KERNEL);
	if (!tasklet)
		return -ENOMEM;
	dev->tasklets[idx] = tasklet;
	tasklet_init(tasklet, handler, (unsigned long)dev);
	return 0;
}

static inline void free_tasklet(struct acceldev_device *dev, int idx)
{
	tasklet_kill(dev->tasklets[idx]);
	kfree(dev->tasklets[idx]);
}

static inline void set_device_state(struct acceldev_device *dev,
	int state, int reverse)
{
	if (!reverse)
		acceldev_iow(dev, ACCELDEV_ENABLE, state);

	acceldev_iow(dev, ACCELDEV_INTR, state);
	acceldev_iow(dev, ACCELDEV_INTR_ENABLE, state);

	if (reverse)
		acceldev_iow(dev, ACCELDEV_ENABLE, state);
}

#endif /* CONSTANTS_H */