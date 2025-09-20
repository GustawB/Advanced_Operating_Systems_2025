# Acceldev device driver

## 1. Code structure
- acceldev_main: code responsible for initialization and destruction of the driver, devices data, and contexts data.
- acceldev_ioctl: code used for handling ioctl calls from the user.
- buffer_mm: code responsible for initialization and destruction of the code and data buffers.
- device_commands: functions for invoking device-specific commands.
- interrupts: interrupt handling routine and functions used by tasklets.
- datatypes.h: datatypes and constants used by the driver.
- common.h: utility functions.

## 2. Driver design
Code for initializing and destroying device-related structures is pretty standard. With contexts and buffers, the only interesting part is requesting a device fence, in order to wait for all previous tasks using the specific context/buffer to finish. Memory allocation for buffers works by allocationg each "page" for the device separately. Then, I closely follow task hint by handling page faults in my custom handler.

When it comes to locking, I opted for one spin_lock per device. At first, I was using more locks for accessing different variables, but it introduced more complexity, and was hard to debug. I use spin_lock instead of mutex to synchronize between code running on different CPUs and tasklets, which can't perform blocking calls. As an example, tasklet runs on the CPU A, and tries to read the list of buffers waiting to be closed, while some buffer is being added to it on the CPU B. I also use one mutex per device; it is used to synchronize device command scheduling, and possibly waiting in case of reaching the feed limit.
Finally, I have a spinlock for slots for devices but it has limited usage (used only for, well, managing slots for devices).

The most interesting part is interrupt handling. I had a lot of issues regarding missing some interrupts. Most of them were caused by using functions such as spin_lock_irqsave, which temporarily disable interrupts on the CPU. Because of that, I reduced the size of my interrupt handling routine to minimum, and used tasklets instead. As a result, I don't explicity (which doesn't mean that some kernel functions don't) block hardware interrupts at any point of my implementation. However,
because I use my per-device spinlock for synchronizing tasklets, I perform calls such as spin_lock_bh, which disable software interrupts. This, hovewer, is helpful, because only one tasklet of the given type can be scheduled, so sometimes one tasklet just performs a work of multiple interrupts. Finally, I disable the command execution on the device during the tasklet execution, because I had some problems with preemption and scheduling new tasklets. This way, I'm sure that I don't miss any interrupt.

Last but not least, I have some heuristics related to fence counters. When running the vm with more than one CPU, there were many cases when 2 fences happened, but only one was registered and so
releasing only those processes that were waiting for the specific fence caused deadlocks. So because of that, I release processes that wait for the lower/equal fence.
While releasing something too early could result in use-after-free, releasing later has no negative impact (other than higher latency), as all tasks running on the specific buffer/context manage to finish their run.
Hovewer, because of that, I needed to handle the overflow of the counter. I do this by keeping a flag, representing the "oddity" of the overflow. Then, when looking for the
next fence to wait for, I use it for finding the lowest new fence possible (see eval_entry_state() in interrupts.c)