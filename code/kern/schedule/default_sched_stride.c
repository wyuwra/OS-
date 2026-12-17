#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>
#include <stdio.h>

//lab6 function3 2413276
#define BIG_STRIDE 0x7FFFFFFF

static int proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *p = le2proc(a, lab6_run_pool);
    struct proc_struct *q = le2proc(b, lab6_run_pool);
    // 先做无符号减法再转为有符号数；真实差值绝对值小于 2^31 时可正确比较回绕后的大小。
    int32_t diff = (int32_t)(p->lab6_stride - q->lab6_stride);
    if (diff < 0)
    {
        return -1;
    }
    if (diff > 0)
    {
        return 1;
    }
    return 0;
}

static void stride_init(struct run_queue *rq)
{
    // 初始化空运行队列和空斜堆。
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->lab6_run_pool = NULL;
    // 保留有效的最大时间片，未设置或无效时使用默认值。
    if (rq->max_time_slice <= 0)
    {
        rq->max_time_slice = MAX_TIME_SLICE;
    }
}

static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    // 检查进程尚未入队，避免重复插入破坏斜堆。
    assert(proc->rq == NULL);
    // 插入进程的内嵌节点，并保存新的斜堆根节点。
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &proc->lab6_run_pool,
                                         proc_stride_comp_f);
    // 时间片为零或超过上限时重置，否则保留剩余时间片。
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    // 检查队列归属和进程数，防止重复出队或计数下溢。
    assert(proc->rq == rq);
    assert(rq->proc_num > 0);
    // 删除指定节点并更新堆根，删除最后一个节点后堆根为 NULL。
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &proc->lab6_run_pool,
                                         proc_stride_comp_f);
    // 清除队列归属并更新进程数，允许进程再次入队。
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *stride_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
    {
        return NULL;
    }

    // 直接从斜堆根节点取得累计 stride 最小的进程。
    struct proc_struct *proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    // 优先级为零时按 1 计算步长，避免除零并保留原优先级。
    uint32_t priority = proc->lab6_priority;
    if (priority == 0)
    {
        priority = 1;
    }
    // 累加与优先级成反比的步长，允许无符号整数自然回绕。
    proc->lab6_stride += BIG_STRIDE / priority;
    // schedule() 随即将该进程出队并恢复堆序，无需在此调整斜堆。
    return proc;
}

static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // 每个节拍只在时间片有剩余时递减，避免减成负数。
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    // 递减后立即检查，时间片归零时在本节拍请求重新调度。
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
