#ifndef BUFFER_MM_H
#define BUFFER_MM_H

#include "datatypes.h"

int create_buffer(struct acceldev_ctx *ctx,
                    struct acceldev_ioctl_create_buffer *meta);

#endif /* BUFFER_MM_H */