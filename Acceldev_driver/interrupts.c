#include <linux/module.h>

#include "interrupts.h"
#include "datatypes.h"
#include "common.h"

static void eval_entry_state(struct acceldev_device *dev, struct wait *wait,
                                int *counter, int *diff_flags, int last_intr) {
    if ((wait->fence <= last_intr && wait->fence >= 0) ||
        (wait->fence > last_intr && wait->of_flag != dev->of_flag)) {
        wait->fence = -1;
        up(&wait->sem);
    }
    else {
        if (*counter < 0) {
            *counter = max(*counter, wait->fence);
        }
        else if (wait->fence > 0) {
            if (wait->of_flag == dev->of_flag && !*diff_flags) {
                *counter = min(*counter, wait->fence);
            }
            else {
                *diff_flags = 1;
                *counter = max(*counter, wait->fence);
            }
        }
    }  
}

void handle_cmd_error(unsigned long data)
{
    int8_t status;
    struct list_head *node, *snode;
    struct acceldev_ctx *entry;
    struct user_wait *uw;
    struct acceldev_device *dev = (struct acceldev_device *)data;

    spin_lock_bh(&dev->context_lock);
    acceldev_clear(dev, ACCELDEV_ENABLE);
    
    list_for_each(node, &dev->context_list_head) {
        entry = list_entry(node,struct acceldev_ctx, context_list_entry);
        status = ((struct acceldev_context_on_device_config*)
                    dev->context_configs)[entry->ctx_idx].status;
        if (acceldev_context_on_device_config_is_error(status)) {
            list_for_each(snode, &entry->user_wait_list_head) {
                uw = list_entry(snode, struct user_wait, user_wait_list_entry);
                up(&uw->wait.sem);
            }
        }
    }
    acceldev_fill(dev, ACCELDEV_ENABLE);
    spin_unlock_bh(&dev->context_lock);
}

void handle_device_fence(unsigned long data)
{
    int min_intr = -2;
    int diff_flags = 0;
    struct list_head *node, *buf_node;
    struct acceldev_ctx *entry;
    struct device_buffer *buf_entry;
    struct acceldev_device *dev = (struct acceldev_device *)data;

    spin_lock_bh(&dev->context_lock);
    acceldev_clear(dev, ACCELDEV_ENABLE);
    
    int last_intr = acceldev_ior(dev, ACCELDEV_CMD_FENCE_LAST);
    list_for_each(node, &dev->context_list_head) {
        entry = list_entry(node, struct acceldev_ctx, context_list_entry);
        list_for_each(buf_node, &entry->buffer_list_head) {
            buf_entry = list_entry(buf_node, 
                struct device_buffer, buffer_list_entry);
            eval_entry_state(dev, &buf_entry->wait,
                &min_intr, &diff_flags, last_intr);
        }
        eval_entry_state(dev, &entry->wait, &min_intr, &diff_flags, last_intr);
    }

    acceldev_iow(dev, ACCELDEV_CMD_FENCE_WAIT, 
                min_intr > 0 ? min_intr : 0x00000000);

    acceldev_fill(dev, ACCELDEV_ENABLE);
    spin_unlock_bh(&dev->context_lock);
}

void handle_user_fence(unsigned long data)
{
    uint32_t entry_fc;
    struct acceldev_ctx *entry;
    struct list_head *node, *snode;
    struct user_wait *uw;
    struct acceldev_device *dev = (struct acceldev_device *)data;

    spin_lock_bh(&dev->context_lock);
    acceldev_clear(dev, ACCELDEV_ENABLE);
    
    list_for_each(node, &dev->context_list_head) {
        entry = list_entry(node, struct acceldev_ctx, context_list_entry);
        entry_fc = ((struct acceldev_context_on_device_config*)
            dev->context_configs)[entry->ctx_idx].fence_counter;
        if (entry->last_handled_user_intr != entry_fc) {
            list_for_each(snode, &entry->user_wait_list_head) {
                uw = list_entry(snode,
                    struct user_wait, user_wait_list_entry);
                if ((uw->wait.fence <= entry_fc &&
                    uw->wait.of_flag == entry->wait.of_flag) ||
                    (uw->wait.fence > entry_fc &&
                    uw->wait.of_flag != entry->wait.of_flag))
                    up(&uw->wait.sem);

                if (entry->last_handled_user_intr > entry_fc) {
                    entry->wait.of_flag += 1;
                    entry->wait.of_flag %= 2;
                }
            }
            entry->last_handled_user_intr = entry_fc;
        }
    }
    acceldev_fill(dev, ACCELDEV_ENABLE);
    spin_unlock_bh(&dev->context_lock);
}

irqreturn_t acceldev_isr(int irq, void *opaque)
{
    struct acceldev_device *dev = opaque;
    int status = acceldev_ior(dev, ACCELDEV_INTR);
    if (!status) {
        return IRQ_NONE;
    }
    acceldev_iow(dev, ACCELDEV_INTR, status);
    if (status & ACCELDEV_INTR_CMD_ERROR ||
        status & ACCELDEV_INTR_MEM_ERROR ||
        status & ACCELDEV_INTR_SLOT_ERROR ||
        status & ACCELDEV_INTR_FEED_ERROR) {
		tasklet_schedule(dev->tasklets[CMD_ERROR]);
	}
    if (status & ACCELDEV_INTR_USER_FENCE_WAIT) {
		tasklet_schedule(dev->tasklets[USER_FENCE]);
	}
	if (status & ACCELDEV_INTR_FENCE_WAIT) {
		tasklet_schedule(dev->tasklets[DEVICE_FENCE]);
	}
    return IRQ_HANDLED;
}
