#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include <linux/interrupt.h>

void handle_cmd_error(unsigned long data);
void handle_device_fence(unsigned long data);
void handle_user_fence(unsigned long data);
irqreturn_t acceldev_isr(int irq, void *opaque);

#endif /* INTERRUPTS_H */