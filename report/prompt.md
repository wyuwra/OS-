# Lab6 提示词记录

## A 线——框架与 RR 线（2412737-罗元伟）

本节负责：任务一 `alloc_proc`（`kern/process/proc.c`）、任务二 `interrupt_handler`（`kern/trap/trap.c`）、RR 调度类（`kern/schedule/default_sched.c`）。

工具：Claude Code（终端 Agent），模型 Claude Opus 5.5。

A 线实际发送给 AI 的是简短的自然语言指令。AI 先读实验手册、`docs/lab6-workflow.md`、骨架代码与评分测试，再实现，每一步完成后由本人审核。下面先按轮次原样记录实际发送的提示词，再给出事后整理的四段式规范化提示词。规范化提示词只用于整理思路和写报告，**不是当时实际发送的原话**。

---

### 第一部分：实际发送的提示词

#### 第 1 轮：确定 workflow 文件位置

```text
现在需要完成A的工作，开始之前你认为Workflow文件适合放在哪里，用于github同步
```

- 结果：建议放在 `lab6` 分支的 `docs/lab6-workflow.md`，与 `lab5` 分支做法一致；不放进 `code/`、`report/`。

#### 第 2 轮：调整分工

```text
ok，但是我现在发现A线是不是有点太少了
```

```text
可以，按这个方案改吧
```

- 结果：将任务一 `alloc_proc` 从 C 移给 A，将 Challenge 1 从 B 移给 A，A 负责联调。实际运行 `make` 发现链接报 `undefined reference to default_sched_class`，因此 M0 未勾选。

#### 第 3 轮：任务一

```text
现在完成lab6的功能部分的任务1并让我审核
```

- 修改：`alloc_proc` 中初始化 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority` 六个字段，初版 `lab6_priority = 0`（按当时 workflow 约定）。
- 验证：`proc.c` 编译通过；完整链接仍缺 `default_sched_class`（预期）。
- 审核结果：本人将 `lab6_priority` 初值改为 1（避免 Stride 除零），并同步修改 workflow 接口约定。

#### 第 4 轮：提交任务一，完成任务二

```text
commit本次内容并完成任务2
```

- 修改：`IRQ_S_TIMER` 分支改为 `clock_set_next_event()`、`ticks++`、`current != NULL` 时调用 `sched_class_proc_tick(current)`；删去 lab5 每 `TICK_NUM` 拍直接置 `need_resched` 的逻辑。
- 验证：在仓库外的临时副本中补最小 RR 桩，`make qemu` 运行 `priority`，5 个子进程 `acc` 接近、`sched result: 1 1 1 1 1`、全部退出。`make grade` 因缺 `stride_sched_class` 无法链接。

#### 第 5 轮：学号与注释

```text
1. 学号是2412737,做完你还需要给workflow进行tick
2. 我不太懂你为什么写了这么多注释
```

```text
你需要详细解释这些comments是什么意思，我只看这几行无法理解为什么要做这么多
```

- 结果：两处 `YOUR CODE` 替换为 `2412737`；workflow 勾选任务一、二。AI 逐行解释了每个字段和每一步的原因（已整理进 `report.md` 功能模块一）。

#### 第 6 轮：再次调整分工

```text
我现在考虑让B去完成challenge1,我去做RR
```

```text
ok，按建议调整。
调整后commit本次并完成RR的内容让我审核
```

- 结果：A 接手 RR，B 负责任务三与 Challenge 1；任务一、二的注释精简为一行一句后提交。
- RR 实现时读 `tools/test_lab6.c`，发现评分测试会清零 `run_queue` 后直接调用 `init` 并断言 `max_time_slice == MAX_TIME_SLICE`，因此 `RR_init` 在未设置时补默认值（任务二自测用的桩没有这一步，评分会失败）。
- 验证：完整 `make` 通过；注入评分测试输出 `[Test RR Scheduler] PASS`；`make qemu` 运行 `priority` 全部退出。
- 审核结果：本人调整了 RR 文件中的注释格式后通过。

#### 第 7 轮：提交 RR，梳理剩余工作

```text
1. 审核结束，你需要tick后commit这次的内容
2. 告诉我剩余内容哪些可以做
```

```text
现在完成报告以及其他可完成的任务并tick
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
