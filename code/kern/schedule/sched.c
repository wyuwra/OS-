#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

    sched_class = &default_sched_class;

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 请补充你在lab4中的代码
//LAB4 function3 2412737
// schedule - 选出下一个就绪进程并切换过去。
// lab4 版本直接遍历 proc_list 找 PROC_RUNNABLE；lab6 中就绪进程由调度类的运行队列管理，
// 因此保留 lab4 的“关中断 -> 清 need_resched -> 选 next -> runs++ -> proc_run”框架，
// 把“选 next”换成调度类接口：当前进程仍可运行则先 enqueue 回队列，
// 再由 pick_next 按具体算法（RR / Stride）选出下一个并 dequeue。
void
schedule(void)
{
    bool intr_flag;
    struct proc_struct *next;
    // 选择与切换期间关中断，避免运行队列、current 与现场切换被时钟中断打断。
    local_intr_save(intr_flag);
    {
        // 当前进程已响应本次调度请求。
        current->need_resched = 0;
        // 时间片用完或主动让出但仍可运行：放回运行队列（idleproc 由 sched_class_enqueue 过滤）。
        if (current->state == PROC_RUNNABLE)
        {
            sched_class_enqueue(current);
        }
        // 由调度类决定下一个进程，选中后从运行队列取出。
        if ((next = sched_class_pick_next()) != NULL)
        {
            sched_class_dequeue(next);
        }
        // 队列为空时退回 idleproc 保底。
        if (next == NULL)
        {
            next = idleproc;
        }
        // runs 统计进程被调度选中的次数。
        next->runs++;
        if (next != current)
        {
            proc_run(next);
        }
    }
    local_intr_restore(intr_flag);
}
