#ifndef DEVICE_COMMANDS_H
#define DEVICE_COMMANDS_H

#include "datatypes.h"

void device_nop(struct acceldev_ctx *ctx);

void device_fence(struct acceldev_ctx *ctx,
    struct device_buffer *buf, int feed_control);

void device_run(struct acceldev_ctx *ctx,
    unsigned long dma_addr, int offset, int n_commands);
    
void device_bind_slot(struct acceldev_ctx *ctx,
    int slot, unsigned long dma_addr);

#endif /* DEVICE_COMMANDS_H */