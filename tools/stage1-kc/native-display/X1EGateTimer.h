// Runs a function inside a work loop's gate at a given time, as IOTimerEventSource does. That one lets the kernel run it late to batch wakeups: at the
// display's 8.3 ms by 1 ms, and by up to 2 ms while nobody touches the machine.
// Kernel-high rather than high: the calls of a group wait for each other, and some of the high ones spin until a firmware answers.
#pragma once

#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/thread_call.h>

class X1EGateTimer {
public:
    typedef void (*Action)(OSObject *owner);

    static X1EGateTimer *create(IOWorkLoop *loop, OSObject *owner, Action action)
    {
        X1EGateTimer *timer = loop ? IOMallocType(X1EGateTimer) : nullptr;
        if (!timer) return nullptr;
        loop->retain();
        timer->loop_ = loop;
        timer->owner_ = owner;
        timer->action_ = action;
        timer->call_ = thread_call_allocate_with_options(fired, timer, THREAD_CALL_PRIORITY_KERNEL_HIGH, THREAD_CALL_OPTIONS_ONCE);
        if (timer->call_) return timer;
        loop->release();
        IOFreeType(timer, X1EGateTimer);
        return nullptr;
    }

    // A call that waits for the gate still needs the timer and its loop. They stay then.
    static void destroy(X1EGateTimer *&timer)
    {
        if (!timer) return;
        timer->cancelTimeout();
        if (!thread_call_isactive(timer->call_) && thread_call_free(timer->call_)) {
            timer->loop_->release();
            IOFreeType(timer, X1EGateTimer);
        }
        timer = nullptr;
    }

    // Replaces the time set before.
    void wakeAtTime(uint64_t due)
    {
        const uintptr_t turn = __atomic_add_fetch(&turn_, 1u, __ATOMIC_ACQ_REL);
        thread_call_enter_delayed_with_leeway(call_, reinterpret_cast<thread_call_param_t>(turn), due, 0, THREAD_CALL_DELAY_SYS_CRITICAL);
    }

    void cancelTimeout()
    {
        __atomic_add_fetch(&turn_, 1u, __ATOMIC_ACQ_REL);
        thread_call_cancel(call_);
    }

private:
    static void fired(thread_call_param_t self, thread_call_param_t turn)
    {
        auto *timer = static_cast<X1EGateTimer *>(self);
        timer->loop_->runAction(gated, timer->owner_, timer, turn);
    }
    static IOReturn gated(OSObject *owner, void *self, void *turn, void *, void *)
    {
        auto *timer = static_cast<X1EGateTimer *>(self);
        if (__atomic_load_n(&timer->turn_, __ATOMIC_ACQUIRE) == reinterpret_cast<uintptr_t>(turn)) timer->action_(owner);
        return kIOReturnSuccess;
    }

    IOWorkLoop *loop_;
    OSObject *owner_;
    Action action_;
    thread_call_t call_;
    uintptr_t turn_;
};
