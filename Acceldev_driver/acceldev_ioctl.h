#ifndef ACCELDEV_IOCTL_H
#define ACCELDEV_IOCTL_H

#include "datatypes.h"

long acceldev_ioctl(struct file *file, unsigned int cmd, unsigned long arg);

#endif /* ACCELDEV_IOCTL_H */