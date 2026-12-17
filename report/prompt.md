# Lab6 提示词记录

## A 线——框架与 RR 线（2412737-罗元伟）

本节负责：任务一 `alloc_proc`（`kern/process/proc.c`）、任务二 `interrupt_handler`（`kern/trap/trap.c`）、RR 调度类（`kern/schedule/default_sched.c`）。

工具：Claude Code（终端 Agent），模型 Claude Opus 5.5。

A 线实际发送给 AI 的多是一两句自然语言指令：AI 先读实验手册、`docs/lab6-workflow.md`、骨架代码与评分测试，再实现，每一步完成后由本人审核。下面按轮次记录：引用行是当时的原话，代码块是在原话上补全任务范围、约束与验收要求的润色表述；最后是事后整理的四段式规范化提示词，只用于整理思路和写报告。

---

### 第一部分：按轮次的提示词

#### 第 1 轮：任务一

```text
docs/lab6-workflow.md 的开工前先对齐的接口
只做任务一：在 kern/process/proc.c 的 //lab6 function1-1 按约定初始化 rq、run_link、
time_slice、lab6_run_pool、lab6_stride、lab6_priority 六个字段
不改动 lab4/lab5 已有的初始化和其他函数，初值以 workflow 为准
编译通过后停下，说明每个字段初值的依据，我审核后再继续。
```

- 修改：`alloc_proc` 中初始化 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority` 六个字段，初版 `lab6_priority = 0`（按当时 workflow 约定）。
- 验证：`proc.c` 编译通过；完整链接仍缺 `default_sched_class`（预期）。
- 审核结果：本人将 `lab6_priority` 初值改为 1（避免 Stride 除零），并同步修改 workflow 接口约定。

#### 第 2 轮：提交任务一，完成任务二

```text
任务一审核通过。先 commit 这次改动（含我的修改）
任务二：
只改 kern/trap/trap.c 的 //lab6 function1-2：设置下一次时钟事件、ticks 计数、
current 有效时调用 sched_class_proc_tick(current)，并删掉 lab5 每 TICK_NUM 拍直接置
need_resched 的逻辑；中断里不要写死调度算法，也不要调 schedule()。
复制一份到仓库外补最 RR 测试的make qemu 的 priority 自测；只commit trap.c 的改动。
```

- 修改：`IRQ_S_TIMER` 分支改为 `clock_set_next_event()`、`ticks++`、`current != NULL` 时调用 `sched_class_proc_tick(current)`；删去 lab5 每 `TICK_NUM` 拍直接置 `need_resched` 的逻辑。
- 验证：在仓库外的临时副本中补最小 RR 桩，`make qemu` 运行 `priority`，5 个子进程 `acc` 接近、`sched result: 1 1 1 1 1`、全部退出。`make grade` 因缺 `stride_sched_class` 无法链接。

#### 第 3 轮：提交 RR，梳理剩余工作

```text
1. RR 审核通过，按 docs/lab6-workflow.md tick，然后 commit。
2. 先别写新代码：列出剩余内容，说明哪些现在就能做
```

```text
先按照tmp/下面我给的总结文档报告
需要些把 A 线的任务一、任务二和RR ，包括实现逻辑、执行顺序和原理，注意结合我给的文档，结果只写实际跑出来的编译与qemu输出。
其余能推进的任务一并做完，完成后更新workflow
```

- 结果：提交 RR，勾选 workflow；按 `实验报告模板.md` 搭建 `report.md`，完成 A 线章节；整理本文件。

---

### 第二部分：四段式规范化提示词（事后整理）

#### 任务一：`alloc_proc`

```text
[PROMPT]
任务：在 code/kern/process/proc.c 标有 //lab6 function1-1 的位置更新 alloc_proc，初始化 lab6 新增的调度字段。
功能目标：新建进程进入调度框架前，调度相关字段有确定、合法的初始状态。
修改范围：只在 alloc_proc 中追加初始化；不删改 lab4/lab5 已有字段的初始化；不修改其他函数。
验收方式：make 编译 proc.c 无新增警告；调度类就绪后 make qemu 运行 priority 正常。

[RELY]
- struct proc_struct 新增字段（proc.h）：struct run_queue *rq; list_entry_t run_link; int time_slice;
  skew_heap_entry_t lab6_run_pool; uint32_t lab6_stride; uint32_t lab6_priority;
- list_init(list_entry_t *)：空节点 prev、next 指向自身；skew_heap_init(skew_heap_entry_t *)：左右子与父指针置空
- alloc_proc 已对整个 PCB 执行 memset 清零
- 调度类 enqueue 用 list_empty(&run_link) 判断是否重复入队；enqueue 时 time_slice 为 0 则补满
- Stride 步长为 BIG_STRIDE / lab6_priority；lab6_set_priority() 会把 0 改成 1

[GUARANTEE]
static struct proc_struct *alloc_proc(void);
不新增辅助函数。

[SPECIFICATION]
Pre-Condition：kmalloc 成功返回 PCB 并已清零。
Post-Condition：rq == NULL；run_link 为自环空节点；time_slice == 0；lab6_run_pool 不在任何堆中；
lab6_stride == 0；lab6_priority == 1。
Case 1（kmalloc 失败）：直接返回 NULL，不访问字段（保留原逻辑）。
Requirements：
- 不得调用 enqueue 或把进程放入运行队列；
- run_link 不能依赖 memset 的清零结果，必须 list_init；
- lab6_priority 不得为 0，避免 Stride 除零。
```

#### 任务二：`interrupt_handler`

```text
[PROMPT]
任务：在 code/kern/trap/trap.c 标有 //lab6 function1-2 的位置更新 interrupt_handler 的 IRQ_S_TIMER 分支。
功能目标：时钟中断持续触发，每一拍交给当前调度类处理时间片。
修改范围：只改 IRQ_S_TIMER 分支；不删除其他中断原因的处理；不在中断中写死任何调度算法；不调用 schedule()。
验收方式：make 编译 trap.c 无新增警告；调度类就绪后 make qemu 运行 priority，多个 CPU 密集进程能交替运行。

[RELY]
- clock_set_next_event()：预约下一次时钟中断；ticks：全局时钟计数（kern/driver/clock.h）
- sched_class_proc_tick(struct proc_struct *proc)（kern/schedule/sched.c）：非 idleproc 调用
  sched_class->proc_tick，idleproc 直接置 need_resched
- trap() 在从用户态陷入、返回前检查 need_resched 并调用 schedule()；idleproc 由 cpu_idle() 循环检查
- lab5 遗留代码：++ticks % TICK_NUM == 0 时直接置 current->need_resched = 1

[GUARANTEE]
void interrupt_handler(struct trapframe *tf);

[SPECIFICATION]
Case 1（IRQ_S_TIMER 且 current != NULL）：clock_set_next_event()；ticks++；sched_class_proc_tick(current)。
Case 2（IRQ_S_TIMER 且 current == NULL）：只设置下一次事件并计数，不访问 current。
Requirements：删除 lab5 每 TICK_NUM 拍直接置 need_resched 的逻辑，否则会绕开调度类的时间片。
```

#### 功能模块二：RR 调度类

```text
[PROMPT]
任务：在 code/kern/schedule/default_sched.c 标有 //lab6 function2 的位置实现 RR 调度类并定义 default_sched_class。
功能目标：就绪进程按 FIFO 顺序轮流运行，每次最多连续运行 max_time_slice 个时钟节拍。
修改范围：只改 default_sched.c；不修改 sched.c、proc.c 等框架代码。
验收方式：make 完整链接；注入评分测试后输出 [Test RR Scheduler] PASS；make qemu 运行 priority，所有子进程正常退出。

[RELY]
- struct run_queue { list_entry_t run_list; unsigned int proc_num; int max_time_slice; skew_heap_entry_t *lab6_run_pool; }
- struct proc_struct 中的 rq、run_link、time_slice、need_resched
- MAX_TIME_SLICE = 5（sched.h）
- list_init、list_add_before、list_del_init、list_next、list_empty、le2proc、assert
- alloc_proc 已将 run_link 初始化为自环、time_slice = 0、rq = NULL
- sched_class_enqueue() 已在框架层过滤 idleproc
- 评分测试（tools/test_lab6.c）：memset 清零 run_queue 后直接调用 init，断言 proc_num == 0
  且 max_time_slice == MAX_TIME_SLICE；name 必须为 "RR_scheduler"

[GUARANTEE]
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;

[SPECIFICATION]
RR_init：
- Post：run_list 为空，proc_num == 0；max_time_slice <= 0 时设为 MAX_TIME_SLICE，否则保持不变。
RR_enqueue：
- Pre：进程不在任何队列（run_link 自环），用断言检查。
- Post：进程位于队尾，rq 指向本队列，proc_num 加 1。
- Case：time_slice 为 0 或大于 max_time_slice 时设为 max_time_slice。
RR_dequeue：
- Pre：进程在本队列中（run_link 非空且 rq == 本队列），用断言检查。
- Post：run_link 恢复自环（list_del_init），rq = NULL，proc_num 减 1。
RR_pick_next：
- 队列非空返回队首进程，不出队；队列为空返回 NULL。
RR_proc_tick：
- time_slice > 0 时减 1；为 0 时置 need_resched = 1。
Requirements：run_link、rq、proc_num 必须同步更新；注释简短。
```

## C 线——Stride 调度算法（2413276-胡楚骅）

以下引用摘自本次对话。六个函数的提示词根据讨论和提交 `790d922` 整理，未逐字复现另一对话的内容。

### 1. 阅读调度框架

> 现在请先检查仓库和分工状态，然后带我阅读调度框架与 RR 源码。
> 本轮不要直接实现 Stride，等我确认后再进行下一阶段。

先在 WSL 的 OS- 仓库核对 lab6 分支、实验手册和 docs/lab6-workflow.md。结合 sched.h、sched.c、default_sched.c、proc.c 和 trap.c，沿着时钟中断、sched_class_proc_tick、need_resched、schedule 和 proc_run 的调用顺序讲解。说明 RR 的五个接口分别由谁调用，哪些行为可以沿用到 Stride。

读到 default_sched_stride.c 和 skew_heap.h 时，重点追问了两个问题。

> 也就是我们这里使用的斜堆节点属于是一个PCB的一部分，我们比较的时候是用的这个PCB的其余部分进行比较，而使用PCB当中的这个斜堆节点来进行PCB之间的互相连接？这个思路我们之前是不是用过

> 我还是有点没被点透为什么先进行无符号整数的减法再转为有符号整数就能表示大小，直观上理解就是无符号整数的差值就是相对位置，为什么这个转化为有符号整数就能通过正负表示先后呢

### 2. 拆分实现任务

> 先实现这几个函数吧，先给我四段式提示词，我交给另外的对话单独执行

> 唉，每个函数使用单独的提示词，BIG就直接实现就行

将 `BIG_STRIDE` 定义为 `0x7FFFFFFF`。下面每次只修改 `code/kern/schedule/default_sched_stride.c` 中指定的函数及对应注释。保留 lab6 function3，将本人负责位置的 YOUR CODE 替换为 2413276。保留其他已有修改，不改评分脚本。完成后查看 diff，运行 git diff --check，说明实际执行的检查，暂不提交或推送。

#### 2.1 比较斜堆节点

```text
[PROMPT]
实现 static int proc_stride_comp_f(void *a, void *b)。

[RELY]
a 和 b 指向 PCB 内嵌的斜堆节点。lab6_stride 是 uint32_t。
两个累计值的真实差距小于 2^31。skew_heap_merge 用 comp(a, b) == -1 判断先后。

[GUARANTEE]
a 对应的进程应先运行时返回 -1，相等返回 0，否则返回 1。
跨越 32 位回绕点时仍能正确比较，不修改 PCB 或斜堆。

[SPECIFICATION]
用 le2proc 和 lab6_run_pool 分别取得 p、q。
先计算无符号差 p->lab6_stride - q->lab6_stride，再将结果转为 int32_t。
按差值的符号返回 -1、0 或 1，不能直接返回差值。
```

#### 2.2 初始化运行队列

```text
[PROMPT]
实现 static void stride_init(struct run_queue *rq)。

[RELY]
sched_init 会配置 max_time_slice，测试也可能传入清零的运行队列。

[GUARANTEE]
初始化后队列为空，时间片上限有效，调用者传入的有效上限保持不变。

[SPECIFICATION]
用 list_init 初始化 rq->run_list，将 proc_num 置 0、lab6_run_pool 置 NULL。
仅当 max_time_slice <= 0 时将其设为 MAX_TIME_SLICE。
```

> 两个函数都写了，你检查一下实现的怎么样

#### 2.3 入队

```text
[PROMPT]
实现 static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc)。

[RELY]
未入队的进程满足 proc->rq == NULL。测试构造的 PCB 可能没有初始化 run_link。
skew_heap_insert 会初始化待插入节点并返回新的堆根。

[GUARANTEE]
进程只入堆一次，队列归属和计数同步更新。保留有效的剩余时间片、累计 stride 和优先级。

[SPECIFICATION]
断言 proc->rq == NULL，不依赖 run_link 判断重复入队。
用 proc_stride_comp_f 将 &proc->lab6_run_pool 插入斜堆，保存返回的根到 rq->lab6_run_pool。
time_slice 为 0 或超过 max_time_slice 时补满。设置 proc->rq = rq，proc_num 加一。
```

#### 2.4 出队

```text
[PROMPT]
实现 static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc)。

[RELY]
skew_heap_remove 接收堆根、待删除节点和比较函数，返回删除后的堆根。

[GUARANTEE]
指定进程脱离队列，计数只减一次。删除最后一个节点后堆根为 NULL。

[SPECIFICATION]
断言 proc->rq == rq 且 rq->proc_num > 0。
用 skew_heap_remove 和 proc_stride_comp_f 删除 &proc->lab6_run_pool，保存返回的堆根。
清空 proc->rq，递减 rq->proc_num。不要释放 PCB 或内核栈。
```

> 之前两个函数都实现完毕了，你检查一下

#### 2.5 选择下一个进程

```text
[PROMPT]
实现 static struct proc_struct *stride_pick_next(struct run_queue *rq)。

[RELY]
最小斜堆的根对应累计 stride 最小的进程。schedule 选中进程后会立即调用 dequeue。

[GUARANTEE]
空队列返回 NULL。非空时只为选中的进程累计一次步长，不改变队列归属、节点连接或计数。

[SPECIFICATION]
用 le2proc 从堆根取得 PCB。将 lab6_priority 读入局部变量，值为 0 时按 1 计算，
不回写优先级。执行 proc->lab6_stride += BIG_STRIDE / priority，允许无符号回绕。
返回该进程，不在此处出队。
```

> 已经实现了，你看看实现，然后下一个应该实现什么函数？

#### 2.6 处理时钟滴答

```text
[PROMPT]
实现 static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)。

[RELY]
时钟中断通过调度框架调用 proc_tick，trap 返回路径检查 need_resched。

[GUARANTEE]
时间片不会下溢。从 1 减到 0 的同一次调用就提出调度请求，已有请求不会被清除。

[SPECIFICATION]
用两个独立的 if。time_slice > 0 时减一，随后若 time_slice == 0 就设置 need_resched = 1。
这里不更新 stride，不直接调用 schedule。
```

> 实现了你看一下，然后下一个实现什么呢

### 3. 注册调度类与验证

> 这个因为不是实现函数就直接实现？

在 stride_sched_class 中填写名称 stride_scheduler，绑定 init、enqueue、dequeue、pick_next 和 proc_tick 五个接口。

> OK你先帮我进行实验验证吧，实验报告和数学证明暂缓

先跑 RR 的 priority 基线，再在 sched.c 的 sched_init 中切换到 stride_sched_class，复跑 priority 和 make grade。核对 priority 的 acc 和 sched result，区分评分脚本检查的内容与实际运行比例。

验证期间的两次重试如下。

- GCC 将 kmalloc.c 的 int-conversion 诊断视为错误。在临时副本中通过命令行添加 `-Wno-error=int-conversion` 后重试，保留原源码和 Makefile。
- 首次评分提示 `no $qemu_out`。检查发现 QEMU 无法在沙箱内监听 GDB 端口 1234，获得授权后在允许监听的环境中重跑，保留原评分脚本。

> 这个什么实际比例偏差分析是啥东西，为什么要做这个

> 你可以进行一下分析

在临时副本中观察各进程首次被选中时的优先级，分别调整优先级生效时机和测试时长，对比实际分配比例。验证用的插桩不提交。
