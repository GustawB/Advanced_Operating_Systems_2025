#include <linux/module.h>
#include <linux/interrupt.h>

#include "device_commands.h"
#include "common.h"

// Must be run with lock acquired;
static void feed_control(struct acceldev_ctx *ctx)
{
    int feed_left = acceldev_ior(ctx->adev, CMD_MANUAL_FREE);
    if (feed_left < 5) {
        device_fence(ctx, NULL, 1);
        down(&ctx->wait.sem);
    }
}

void device_nop(struct acceldev_ctx *ctx)
{
    mutex_lock(&ctx->adev->feed_lock);
    feed_control(ctx);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED, ACCELDEV_DEVICE_CMD_TYPE_NOP);
    acceldev_clear(ctx->adev, CMD_MANUAL_FEED + ARG_4);
    mutex_unlock(&ctx->adev->feed_lock);
}

void device_fence(struct acceldev_ctx *ctx,
    struct device_buffer *buf, int feed)
{
    if (!feed) {
        mutex_lock(&ctx->adev->feed_lock);
        feed_control(ctx);
    }
    spin_lock_bh(&ctx->adev->context_lock);
    int fence = ctx->adev->fence_count++;
    if (ctx->adev->fence_count < 0) {
        // Overflow.
        ctx->adev->fence_count = 1;
        ctx->adev->of_flag += 1;
        ctx->adev->of_flag %= 2;
    }
    if (buf) {
        buf->wait.of_flag = ctx->adev->of_flag;
        buf->wait.fence = fence;
    }
    else {
        ctx->device_of_flag = ctx->adev->of_flag;
        ctx->wait.fence = fence;
    }
        
    int curr_val = acceldev_ior(ctx->adev, ACCELDEV_CMD_FENCE_WAIT);
    if (curr_val == 0)
        acceldev_iow(ctx->adev, ACCELDEV_CMD_FENCE_WAIT, fence);
    spin_unlock_bh(&ctx->adev->context_lock);

    acceldev_iow(ctx->adev, CMD_MANUAL_FEED, ACCELDEV_DEVICE_CMD_TYPE_FENCE);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED + ARG_1, fence);
    acceldev_clear(ctx->adev, CMD_MANUAL_FEED + ARG_4);
    if (!feed) {
        mutex_unlock(&ctx->adev->feed_lock);
    }
}

void device_run(struct acceldev_ctx *ctx, unsigned long dma_addr,
    int offset, int n_commands)
{
    mutex_lock(&ctx->adev->feed_lock);
    feed_control(ctx);
    int header = ACCELDEV_DEVICE_CMD_RUN_HEADER(ctx->ctx_idx);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED, header);
    acceldev_iow_lower32(ctx->adev, CMD_MANUAL_FEED + ARG_1, dma_addr);
    acceldev_iow_upper32(ctx->adev, CMD_MANUAL_FEED + ARG_2, dma_addr);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED + ARG_3, offset);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED + ARG_4, n_commands);
    mutex_unlock(&ctx->adev->feed_lock);
}

void device_bind_slot(struct acceldev_ctx *ctx, int slot,
    unsigned long dma_addr)
{
    mutex_lock(&ctx->adev->feed_lock);
    feed_control(ctx);
    int header = ACCELDEV_DEVICE_CMD_BIND_SLOT_HEADER(ctx->ctx_idx);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED, header);
    acceldev_iow(ctx->adev, CMD_MANUAL_FEED + ARG_1, slot);
    acceldev_iow_lower32(ctx->adev, CMD_MANUAL_FEED + ARG_2, dma_addr);
    acceldev_iow_upper32(ctx->adev, CMD_MANUAL_FEED + ARG_3, dma_addr);
    acceldev_clear(ctx->adev, CMD_MANUAL_FEED + ARG_4);
    mutex_unlock(&ctx->adev->feed_lock);
}