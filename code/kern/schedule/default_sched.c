#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2412737
// RR：就绪进程按到达顺序排在 rq->run_list 中，队首先运行，时间片用完回到队尾。

// --- 建立空运行队列
static void
RR_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    // sched_init() 会先设好上限；未设置（如评分测试清零后直接调用）时补上默认值
    if (rq->max_time_slice <= 0)
    {
        rq->max_time_slice = MAX_TIME_SLICE;
    }
}

// --- 加入队尾
static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&proc->run_link)); // 防止重复入队
    list_add_before(&rq->run_list, &proc->run_link);
    // 补满无效的时间片
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

// --- 从队列中移除
static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&proc->run_link) && proc->rq == rq); // 必须在本队列中
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

// --- 返回队首进程
static struct proc_struct *
RR_pick_next(struct run_queue *rq)
{
    list_entry_t *le = list_next(&rq->run_list);
    if (le == &rq->run_list)
    {
        return NULL;
    }
    return le2proc(le, run_link);
}

// --- 每个时钟节拍消耗一个时间片，用完时请求重新调度
static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

// ---接口表
struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
