# Lab6 实验报告：进程调度

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab6：进程调度 |
| **小组成员** | 2412832-王雅枫、2413276-胡楚骅、2412737-罗元伟 |
| **完成日期** | 待全部完成后填写 |
| **提交分支** | `lab6` |
| **代码位置** | `code/` |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2412737-罗元伟 | A 线（框架与 RR 线）：功能模块一任务一 `alloc_proc`、任务二 `interrupt_handler`；功能模块二 RR 调度类；联调验证与报告合稿 |
| 【待填：B 线负责人】 | B 线（框架理解与 Challenge 1 线）：功能模块一任务三理解题；Challenge 1 |
| 【待填：C 线负责人】 | C 线（Stride 线）：功能模块三 Stride 调度类，`sched_init()` 中切换调度类 |

每位成员撰写自己负责的内容，A 负责合稿。各成员的提示词汇总在 [prompt.md](./prompt.md)。分工与接口约定见仓库 `docs/lab6-workflow.md`。

---

## 一、实验目的

本实验的主要目的是：

1. 理解 ucore 的调度框架：`schedule()` 只负责流程，“选哪个进程”交给可替换的调度类 `sched_class`。
2. 理解时钟中断如何驱动抢占：时钟节拍 → `proc_tick` 消耗时间片 → `need_resched` → 安全点调用 `schedule()`。
3. 实现 Round Robin 与 Stride 两种调度算法，并观察它们在 `priority` 测试中的不同表现。
4. 练习用四段式提示词让 AI 完成内核代码，并通过实际运行核对结果。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2412737-罗元伟 | Claude Code（终端 Agent） | Claude Opus 5.5 | A 线实现、自测与报告合稿 |
| 【待填】 | | | |
| 【待填】 | | | |

**说明：**
- **AI 编程工具**：指具体使用的终端工具、编辑器插件、桌面应用或浏览器界面
- **底层模型**：指该工具使用的大语言模型及版本

A 线使用 Ubuntu 24.04.4 LTS（WSL2）、`riscv64-unknown-elf-gcc` 13.2.0 和 QEMU 4.1.1。

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

lab5 已经能运行多个用户进程，但“轮到谁”是 `schedule()` 里写死的：遍历 `proc_list` 找下一个 `PROC_RUNNABLE`，抢占则由中断处理每 100 拍直接置一次 `need_resched`。调度策略和调度流程搅在一起，换算法就要改框架。

lab6 的主线是**把调度策略从调度流程中拆出来**：

- 就绪进程不再从全体进程中筛，而是放在运行队列 `run_queue` 里；
- “入队、出队、选下一个、处理时钟节拍”抽象成 `struct sched_class` 的五个函数指针；
- `schedule()`、`wakeup_proc()`、时钟中断只通过这组接口工作，RR 和 Stride 各自实现一套接口即可替换。

一个进程在框架中的完整循环：

```
alloc_proc()             新建 PCB，调度字段置初值（不在任何队列）
  → wakeup_proc()        置 RUNNABLE，enqueue 进入运行队列，分配时间片
  → schedule()           pick_next 选中 → dequeue → proc_run 切换
  → 时钟中断             interrupt_handler → sched_class_proc_tick → proc_tick 扣时间片
                         时间片为 0 时置 need_resched
  → trap() 返回用户态前  发现 need_resched → schedule()：当前进程 enqueue 回队尾，再选下一个
```

### 3.2 功能的逐步实现

1. **任务一 `alloc_proc`**：先保证每个新 PCB 的调度字段有确定初值。调度类的入队检查、链表和斜堆操作都依赖这些初值，它是后续一切的前提。
2. **任务二 `interrupt_handler`**：把时钟节拍接到调度框架上，否则任何调度类的时间片都不会被消耗，抢占不会发生。
3. **任务三 框架理解**：在写调度类前读懂 `sched_class`、`run_queue` 与 `schedule()` 的调用顺序。
4. **功能模块二 RR**：最简单的调度类，先用它跑通整个框架（M1）。
5. **功能模块三 Stride**：在已验证的框架上换成按优先级分配的算法，并切换为默认调度类（M2）。
6. **Challenge**：在同一框架下再实现其他算法做对比。

---

## 四、实验内容与实现

### 功能模块一：调度器框架准备（任务一、任务二）

**负责人：** 2412737-罗元伟（任务一提交 `b69d162`，任务二提交 `bb06338`）

#### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/process/proc.c
static struct proc_struct *alloc_proc(void);      // 任务一：初始化 6 个调度字段

// kern/trap/trap.c
void interrupt_handler(struct trapframe *tf);     // 任务二：IRQ_S_TIMER 分支把节拍交给调度类
```

**功能说明：**

**任务一：`alloc_proc` 初始化调度字段。** lab6 在 `struct proc_struct` 中新增了 6 个调度字段。在保留 lab4/lab5 初始化代码的基础上，补充：

| 字段 | 初值 | 原因 |
|---|---|---|
| `rq` | `NULL` | 新进程尚未就绪，不属于任何运行队列；由 `wakeup_proc()` 经 `enqueue` 入队时设置 |
| `run_link` | `list_init` 自环 | ucore 链表的空节点要求 `prev`、`next` 指向自己。前面的 `memset` 只把它们清成 `NULL`，`list_empty()` 会误判为“已在队列中”，RR 入队的防重复断言就会失败 |
| `time_slice` | `0` | 0 表示“未分配”，第一次 `enqueue` 时按约定补满为 `max_time_slice` |
| `lab6_run_pool` | `skew_heap_init` | Stride 的斜堆节点，左右子与父指针置空，表示不在任何堆中 |
| `lab6_stride` | `0` | 新进程的累计 stride 从 0 开始 |
| `lab6_priority` | `1` | Stride 的步长为 `BIG_STRIDE / priority`，为 0 会除零；没调用过 `lab6_set_priority()` 的进程（如 init）也必须能被安全调度。与 `lab6_set_priority()` 把 0 改成 1 的处理一致 |

`alloc_proc` 只做初始化，**不调用 `enqueue`**：此时内核栈、页表、上下文都还没准备好，提前入队可能让调度器选中一个无法运行的进程。

**任务二：`interrupt_handler` 的 `IRQ_S_TIMER` 分支。** 改后为：

```c
case IRQ_S_TIMER:
    clock_set_next_event();             // 设置下一次时钟中断
    ticks++;
    if (current != NULL) {
        sched_class_proc_tick(current); // 节拍交给当前调度类，由它决定是否置 need_resched
    }
    break;
```

- `clock_set_next_event()`：RISC-V 定时器是一次性的，每次中断都要预约下一次，否则时钟只响一次。
- `ticks++`：全局计数，`sys_gettime` 用它计算时间（`priority` 输出中的 `time` 即来自此）。
- `sched_class_proc_tick(current)`：时钟节拍交给调度类处理。**删去了 lab5“每 `TICK_NUM`（100）拍直接置 `need_resched`”的写法**：那等于在中断处理里写死了“时间片 1 秒”，会绕开调度类自己的时间片（`MAX_TIME_SLICE = 5` 拍），两套抢占规则同时生效。
- 中断里**只置标志、不调用 `schedule()`**：中断可能打断任意内核代码，直接切换不安全。用户进程在 `trap()` 末尾“即将返回用户态”时检查 `need_resched` 并切换；idleproc 一直在内核中运行，`sched_class_proc_tick` 对它直接置 `need_resched`，由 `cpu_idle()` 循环自行调用 `schedule()`。
- `current != NULL`：`current` 在 `proc_init()` 之后才有效。按 `kern_init` 的顺序时钟在其后开启，此判断是保险，也对应手册“在 `current` 有效时调用”。其他中断原因的处理保持不变。

#### 最终提示词

全部提示词（包括实际发送的原话与事后整理的四段式规范化提示词）见 [prompt.md](./prompt.md) 的 A 线部分。任务二的规范化提示词如下（事后整理，非当时原话）：

````markdown
[PROMPT]
任务：在 code/kern/trap/trap.c 标有 //lab6 function1-2 的位置更新 interrupt_handler 的 IRQ_S_TIMER 分支。
功能目标：时钟中断持续触发，每一拍交给当前调度类处理时间片。
修改范围：只改 IRQ_S_TIMER 分支；不删除其他中断原因的处理；不在中断中写死任何调度算法；不调用 schedule()。
验收方式：make 编译 trap.c 无新增警告；调度类就绪后 make qemu 运行 priority，多个 CPU 密集进程能交替运行。

[RELY]
- clock_set_next_event()：预约下一次时钟中断；ticks：全局时钟计数（kern/driver/clock.h）
- sched_class_proc_tick(struct proc_struct *proc)（kern/schedule/sched.c）：非 idleproc 调用 sched_class->proc_tick，idleproc 直接置 need_resched
- trap() 在从用户态陷入、返回前检查 need_resched 并调用 schedule()
- lab5 遗留代码：++ticks % TICK_NUM == 0 时直接置 current->need_resched = 1

[GUARANTEE]
void interrupt_handler(struct trapframe *tf);

[SPECIFICATION]
Case 1（IRQ_S_TIMER 且 current != NULL）：clock_set_next_event()；ticks++；sched_class_proc_tick(current)。
Case 2（current == NULL）：只设置下一次事件并计数，不访问 current。
Requirements：删除 lab5 每 TICK_NUM 拍直接置 need_resched 的逻辑，否则会绕开调度类。
````

#### 实现迭代过程

本模块经历了 3 次迭代。

---

##### 第一次迭代：按手册与接口约定实现

**遇到的问题：**

- 问题 1：`lab6_priority` 的初值。最初按 workflow 约定写成 0，由 Stride 在计算步长时把 0 视为 1。这样“不除零”的责任落在 C 线，任何一处遗漏都会让内核除零崩溃。
- 问题 2：调度类尚未实现，完整 `make` 在链接时报 `undefined reference to default_sched_class`，无法直接运行。

**问题解决策略：**

- 针对问题 1：审核时改为在 `alloc_proc` 中直接初始化为 1，并同步修改 workflow 中的接口约定（Stride 中的判 0 改为防御性处理）。
- 针对问题 2：区分“本模块代码有错”和“依赖未就绪”：先确认 `proc.c`、`trap.c` 单独编译无警告；再在临时副本中补一个最小 RR 桩运行 `priority`，确认时钟节拍确实能驱动抢占。桩代码不进仓库。

##### 第二次迭代：精简注释

**遇到的问题：** 第一版每个字段、每一步都配了 1～3 行注释，任务二 5 行代码配了 7 行注释，审核时难以看清代码本身。

**问题解决策略：** 每个字段或每一步只保留一行短注释，“为什么这样写”的解释移到本报告。

##### 第三次迭代：填写学号

将 `//lab6 function1-1` 与 `//lab6 function1-2` 中的 `YOUR CODE` 替换为 `2412737`，保留 `lab6` 标记。

**最终结果：**

- ✅ `proc.c`、`trap.c` 编译通过，无新增警告
- ✅ 结合 RR 后 `make qemu` 运行 `priority`，5 个子进程交替运行并全部正常退出（见第五节）

**关键改进点总结：**

1. 优先级初值从“0 + 调用方判断”改为“直接初始化为 1”，把除零风险消除在源头。
2. 验收标准区分“预期的链接失败”与真实错误，避免为让链接通过而越界去写其他线的代码。

---

### 功能模块二：Round Robin 调度算法

**负责人：** 2412737-罗元伟（提交 `31660da`）

#### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/schedule/default_sched.c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;
```

**功能说明：** 就绪进程按到达顺序排在 `rq->run_list` 中，队首先运行；时间片用完后进程回到队尾。

| 接口 | 实现 | 关键操作与边界情况 |
|---|---|---|
| `RR_init` | `list_init(&rq->run_list)`，`proc_num = 0` | `max_time_slice` 未设置（`<= 0`）时补为 `MAX_TIME_SLICE`。正常运行时 `sched_init()` 已先设好；但评分测试会把 `run_queue` 整块清零后直接调用 `init`，再断言 `max_time_slice == MAX_TIME_SLICE`。“未设置才补”不会覆盖框架设定的值 |
| `RR_enqueue` | `list_add_before(&rq->run_list, &proc->run_link)` 插到哨兵节点之前，即队尾 | 先 `assert(list_empty(&proc->run_link))` 防止重复入队；`time_slice` 为 0（新进程或刚用完）或大于上限时补满为 `max_time_slice`；设置 `proc->rq = rq`，`proc_num++` |
| `RR_dequeue` | `list_del_init(&proc->run_link)` | 先断言进程确在本队列中；用 `list_del_init` 而非 `list_del`，摘下后节点恢复自环，下次入队的 `list_empty` 检查才成立；`proc->rq = NULL`，`proc_num--` |
| `RR_pick_next` | 取 `list_next(&rq->run_list)`，用 `le2proc(le, run_link)` 转回进程 | 下一个节点就是哨兵本身时队列为空，返回 `NULL`，由 `schedule()` 退回 idleproc |
| `RR_proc_tick` | `time_slice > 0` 时减 1；为 0 时置 `need_resched = 1` | 时间片已为 0 时不再减成负数，仍置标志 |

`default_sched_class` 的 `name` 为 `"RR_scheduler"`（评分测试会比对这个字符串），并接入上述五个接口。idleproc 不会进入 RR 队列：`sched_class_enqueue()` 在框架层把它过滤掉，它的时钟节拍也由 `sched_class_proc_tick()` 单独处理。

`run_link`、`rq`、`proc_num` 三者在入队、出队时同步更新，保证“节点在链表中 ⇔ `rq` 指向本队列 ⇔ 计入 `proc_num`”。

#### 最终提示词

完整内容见 [prompt.md](./prompt.md)。RR 的规范化提示词（事后整理，非当时原话）：

````markdown
[PROMPT]
任务：在 code/kern/schedule/default_sched.c 标有 //lab6 function2 的位置实现 RR 调度类并定义 default_sched_class。
功能目标：就绪进程按 FIFO 顺序轮流运行，每次最多连续运行 max_time_slice 个时钟节拍。
修改范围：只改 default_sched.c；不修改 sched.c、proc.c 等框架代码。
验收方式：make 完整链接；注入评分测试后输出 [Test RR Scheduler] PASS；make qemu 运行 priority，所有子进程正常退出。

[RELY]
- struct run_queue { list_entry_t run_list; unsigned int proc_num; int max_time_slice; ... }（sched.h）
- struct proc_struct 中的 rq、run_link、time_slice、need_resched（proc.h）
- MAX_TIME_SLICE = 5（sched.h）
- list_init、list_add_before、list_del_init、list_next、list_empty、le2proc、assert
- alloc_proc 已将 run_link 初始化为自环、time_slice = 0、rq = NULL
- 评分测试：memset 清零 run_queue 后直接调用 init，断言 proc_num == 0 且 max_time_slice == MAX_TIME_SLICE；name 必须为 "RR_scheduler"

[GUARANTEE]
上面列出的 5 个 static 函数与 struct sched_class default_sched_class。

[SPECIFICATION]
RR_init：队列为空，proc_num = 0；max_time_slice <= 0 时设为 MAX_TIME_SLICE。
RR_enqueue：Pre：进程不在任何队列（run_link 自环）。Post：位于队尾，rq 指向本队列，proc_num 加 1；time_slice 为 0 或超过上限时设为 max_time_slice。
RR_dequeue：Pre：进程在本队列中。Post：run_link 恢复自环，rq = NULL，proc_num 减 1。
RR_pick_next：队列非空返回队首进程（不出队），为空返回 NULL。
RR_proc_tick：time_slice > 0 时减 1；为 0 时置 need_resched = 1。
````

#### 实现迭代过程

##### 第一次迭代：读评分测试后实现

**遇到的问题：** 任务二自测时写过一个最小 RR 桩，`RR_init` 中没有设置 `max_time_slice`。读 `tools/test_lab6.c` 发现评分测试清零 `run_queue` 后直接调用 `init` 并断言该值，这个桩在评分中会失败。

**问题解决策略：** 在 `RR_init` 中加入“`max_time_slice <= 0` 时补为 `MAX_TIME_SLICE`”；另外在出队时把 `proc->rq` 置回 `NULL`，与任务一中“`rq == NULL` 表示不在任何队列”的含义一致。

**最终结果：**

- ✅ 完整 `make` 链接通过，M0 中 `default_sched_class` 未定义的问题解决
- ✅ 注入评分测试后输出 `[Test RR Scheduler] PASS`
- ✅ `make qemu` 运行 `priority`，5 个子进程正常退出，`init check memory pass.`

#### lab5 与 lab6 实现不同的函数：`schedule()`

lab5 的 `schedule()`：

```c
last = (current == idleproc) ? &proc_list : &(current->list_link);
le = last;
do {                                   // 从当前进程之后遍历全体进程
    if ((le = list_next(le)) != &proc_list) {
        next = le2proc(le, list_link);
        if (next->state == PROC_RUNNABLE) break;
    }
} while (le != last);
if (next == NULL || next->state != PROC_RUNNABLE) next = idleproc;
```

lab6 的 `schedule()`：

```c
if (current->state == PROC_RUNNABLE)
    sched_class_enqueue(current);      // 仍可运行则放回运行队列
if ((next = sched_class_pick_next()) != NULL)
    sched_class_dequeue(next);         // 由调度类选择并取出
if (next == NULL) next = idleproc;
```

**为什么要改：**

1. **算法与流程解耦。** lab5 把“按 `proc_list` 顺序轮转”写死在 `schedule()` 里，换算法必须重写这个函数。lab6 中 `schedule()` 只保留“关中断 → 清标志 → 放回当前进程 → 选下一个 → 切换”的流程，选择策略全部交给 `sched_class`，RR 与 Stride 只需改 `sched_init()` 中的一行。
2. **只在就绪进程中选择。** lab5 每次都要遍历全部进程（包括睡眠、僵尸进程），代价为 O(进程总数)；lab6 只在运行队列中选，RR 取队首是 O(1)，Stride 取堆顶也是 O(1)，出入堆为 O(log n)。
3. **被抢占的进程要回到队列。** lab6 中正在运行的进程不在运行队列中，所以必须在选下一个之前把仍为 `RUNNABLE` 的 `current` 放回队尾，否则它被切走后就再也不会被选中。

**不修改的后果：** 如果保留 lab5 的 `schedule()`，`enqueue` / `pick_next` / `dequeue` 不会被调用：运行队列始终为空，`time_slice` 等字段不起作用，Stride 的优先级完全无效，`priority` 测试无法体现比例。同理，`wakeup_proc()` 在 lab6 中新增了 `sched_class_enqueue(proc)`，若不改，被唤醒或新建的进程永远进不了运行队列，只有 idleproc 能运行。

#### `make grade` 输出与 QEMU 中的调度现象

完整的 `make grade` 需要 C 线的 `stride_sched_class` 才能链接（评分会同时注入 RR 与 Stride 的单元测试），结果见第五节。RR 下运行 `priority` 的现象：

- 父进程 fork 出 5 个 CPU 密集子进程，分别设置优先级 1～5；
- 每个子进程约 5 拍（50 ms）被抢占一次，回到队尾，5 个进程轮流运行；
- 运行约 2 秒后，5 个子进程的累计计数 `acc` 在 76 万～85 万之间，非常接近，`sched result: 1 1 1 1 1`。

这说明 RR **不考虑优先级**，各进程分到的 CPU 时间基本相等，也说明时钟节拍确实通过 `proc_tick` 驱动了抢占：若没有抢占，第一个子进程会独占 CPU，其余进程的 `acc` 会接近 0。

#### RR 的优缺点与时间片大小的影响

**优点：**

- 公平：每个就绪进程在一轮中都能获得一个时间片，不会饿死；
- 响应时间有上界：n 个就绪进程、时间片为 q 时，任一进程最多等待 (n−1)·q 就能再次运行，适合交互式场景；
- 实现简单，入队、出队、选择都是 O(1)。

**缺点：**

- 不区分优先级和任务类型，重要任务无法多分 CPU；
- 对 I/O 密集型进程不利：它们常常用不完时间片就阻塞，醒来后要排到队尾，而 CPU 密集型进程每次都用满时间片；
- 平均周转时间通常比 SJF 差，尤其当各进程运行时间相近时，所有进程都要拖到接近最后才完成。

**时间片大小的影响：**

- 时间片**过小**：切换过于频繁，保存/恢复上下文、切换页表、刷新 TLB 和缓存失效的开销占比上升，有效吞吐量下降；
- 时间片**过大**：等待时间和响应时间变长，极端情况下（大于所有进程的运行时间）RR 退化为 FCFS；
- 一般取值应远大于一次上下文切换的开销，又能让大多数交互请求在一个时间片内完成。本实验中 `MAX_TIME_SLICE = 5`，时钟中断间隔 10 ms，即时间片 50 ms。

#### 拓展思考

**1. 让 AI 生成支持优先级的 RR，提示词如何修改？**

- `[RELY]` 中补充 `lab6_priority` 字段及 `lab6_set_priority()` 的语义（数值越大优先级越高，0 视为 1），以及“优先级是否允许运行时修改”。
- `[SPECIFICATION]` 中明确选择哪一种方案并写清规格，例如：
  - **多级队列**：按优先级分为 K 个队列，`pick_next` 总是从最高非空队列取队首；需要写明同级内仍为 RR，并要求某种防饿死机制（如等待超过阈值后提升优先级）；
  - **按优先级分配时间片**：`enqueue` 时设置 `time_slice = base × priority`（并给出上限），队列仍为单一 FIFO。
- 补充验收标准：`priority` 测试中 `acc` 应与优先级大致成比例，低优先级进程最终也能完成（不饿死）。

**2. 当前实现是否支持多核？**

不支持。全局只有一个 `run_queue` 和一个 `current`；对队列的互斥依赖 `local_intr_save` 关本核中断，这在单核上足以避免并发修改，但在多核上其他核仍可同时操作同一个队列。若要支持多核，提示词还需要补充：

- 每个 CPU 一个运行队列和自己的 `current`，或者全局队列加自旋锁，并说明加锁顺序与中断关闭的关系；
- `enqueue`/`dequeue` 需在持有 `rq` 锁时调用（`sched.h` 注释中的 `rq_lock` 要真正实现）；
- 负载均衡：`sched_class` 中预留的 `load_balance`、`get_proc` 接口如何在核间迁移进程，以及迁移时如何更新 `proc->rq`；
- 跨核唤醒：唤醒其他核上的进程时如何通知该核重新调度（核间中断）。

---

### 练习：任务三 理解调度器框架的实现

**负责人：** 【待填：B 线负责人】

【待 B 线填写：`sched_class` 各函数指针的作用与调用时机、`run_queue` 在 lab5 与 lab6 的差异、`sched_init`/`wakeup_proc`/`schedule` 的变化、调度器初始化流程、完整调度流程图、新增算法需改动的代码】

---

### 功能模块三：Stride Scheduling 调度算法

**负责人：** 2413276-胡楚骅（提交 `790d922`）

#### 模块功能描述

**需要实现或修改的函数：**

```c
// kern/schedule/default_sched_stride.c
#define BIG_STRIDE 0x7FFFFFFF
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class stride_sched_class;

// kern/schedule/sched.c
void sched_init(void);
```

**功能说明：** RR 每次选队首进程，Stride 每次选累计 `lab6_stride` 最小的进程。进程一旦被选中，就给它的累计值加上本次步长 `BIG_STRIDE / lab6_priority`。优先级越高，步长越小，同样被选中一次后，累计值增加得越少。两个调度类沿用相同的时间片规则，优先级影响的是进程被选中的频率，单次时间片的上限仍由 `rq->max_time_slice` 决定。

**如何用斜堆组织 PCB？**

这里沿用了 Lab5 中用 `list_link` 把 PCB 串进全局进程链表的做法。容易混淆的是，运行队列和 PCB 中各有一个叫 `lab6_run_pool` 的字段：

| 字段 | 含义 |
|---|---|
| `rq->lab6_run_pool` | 指向最小斜堆的根，空堆时为 `NULL` |
| `proc->lab6_run_pool` | 内嵌在 PCB 中的斜堆节点，通过父子指针连接其他节点 |
| `proc->lab6_stride` | 该进程的累计值，作为斜堆的比较依据 |
| `proc->lab6_priority` | 用来计算该进程每次被选中时的步长 |

入队时把 `&proc->lab6_run_pool` 交给斜堆。比较时，`proc_stride_comp_f()` 收到的是两个节点的地址，需要用 `le2proc` 找回各自所属的 PCB，再读取其中的累计值。这样每个进程只需维护一份调度信息，入队也不需要额外分配节点。

```c
struct proc_struct *p = le2proc(a, lab6_run_pool);
struct proc_struct *q = le2proc(b, lab6_run_pool);
int32_t diff = (int32_t)(p->lab6_stride - q->lab6_stride);
```

`lab6_stride` 是 `uint32_t`，累加后可能回绕。实现中先做无符号减法，再把差值转为 `int32_t` 判断正负。这里还要注意 `libs/skew_heap.h` 中的 `skew_heap_merge()` 用 `comp(a, b) == -1` 判断先后。假如差值为 `-3`，直接返回差值就会走错分支，因此比较函数将结果统一为 `-1`、`0` 或 `1`。

**五个调度接口：**

| 接口 | 实现 | 关键操作与边界情况 |
|---|---|---|
| `stride_init` | 初始化 `run_list`，将堆根置为 `NULL`，`proc_num` 清零 | 保留框架设置的时间片上限，仅在 `max_time_slice <= 0` 时补为 `MAX_TIME_SLICE` |
| `stride_enqueue` | 调用 `skew_heap_insert` 并保存新堆根，设置 `proc->rq = rq`，`proc_num++` | 先断言 `proc->rq == NULL`。剩余时间片为 0 或超过上限时补满，重新入队时保留累计值 |
| `stride_dequeue` | 调用 `skew_heap_remove` 并保存新堆根，清空 `proc->rq`，`proc_num--` | 先断言 `proc->rq == rq` 且 `rq->proc_num > 0`。最后一个节点出队后堆根为 `NULL` |
| `stride_pick_next` | 取堆根对应的 PCB，累加一次步长后返回该进程 | 空堆返回 `NULL`。优先级为 0 时用局部变量按 1 计算，避免除零，不修改 PCB 中的优先级 |
| `stride_proc_tick` | `time_slice > 0` 时减一，随后检查是否为 0，为 0 则置 `need_resched = 1` | 两次判断相互独立，从 1 减到 0 的当次时钟中断就能提出调度请求。这里不再累加步长 |

#### 最终提示词

比较函数和五个调度接口的四段式提示词见 [prompt.md](prompt.md) 的 C 线部分。下面以 `stride_pick_next()` 为例，说明提示词中如何约定调度类与框架各自负责的操作。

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

#### 实现迭代过程

##### 第一次迭代：对照 RR 实现斜堆入队和出队

**遇到的问题：** RR 用 `list_empty(&proc->run_link)` 判断进程是否已经入队。读 `tools/test_lab6.c` 时发现，Stride 测试把模拟 PCB 清零后只初始化了斜堆节点，`run_link` 没有形成自环。照搬 RR 的断言，第一次入队就会把这个进程误判为已在队列中。

**问题解决策略：** Stride 只用斜堆维护就绪进程，`run_list` 在初始化后保持为空。用 `proc->rq` 记录队列归属，入队前检查它为空，出队前检查它指向当前队列。插入和删除都可能改变堆根，因此两处都要把返回值写回 `rq->lab6_run_pool`。

##### 第二次迭代：核对步长更新时机，切换调度类

**遇到的问题：** 在 `stride_pick_next()` 中增加堆根的累计值后，它可能已经大于某个孩子的累计值。这时是否需要先把它删掉，再插回堆中？

**问题解决策略：** 回到 `schedule()` 查看选取进程之后的两步操作：

```c
if ((next = sched_class_pick_next()) != NULL)
{
    sched_class_dequeue(next);
}
```

这两步在同一个关中断区间内完成。增加堆根的累计值只会影响根与孩子的大小关系，左右子堆内部的顺序没有改变。紧接着 `stride_dequeue()` 删除这个根，`skew_heap_remove()` 合并左右子堆，就得到了新的最小斜堆。若在 `pick_next()` 中提前出队，框架就会对同一个进程再执行一次删除。

例如，两个就绪进程 A、B 的累计值分别为 0 和 100。选中 A 后，即使它的累计值已经超过 100，本轮仍由 A 运行，B 成为新的堆根。等 A 下次以可运行状态重新入队时，斜堆才会用更新后的累计值决定它与 B 的先后顺序。

**最终结果：** 将五个接口注册到 `stride_sched_class`，名称设为 `"stride_scheduler"`。完成 RR 基线测试后，在 `sched_init()` 中将 `sched_class` 指向 `&stride_sched_class`。原有的 `wakeup_proc()`、`schedule()` 和时钟中断处理沿用同一套接口。切换后运行 `priority`，五个子进程的 `sched result` 从 RR 下的 `1 1 1 1 1` 变为 `1 2 2 3 3`，`make grade` 得分为 60/60。

#### 提问 1：如何证明 STRIDE_MAX − STRIDE_MIN ≤ PASS_MAX？

这里先区分两个量。`stride` 是进程被选中多次后累加得到的值，`pass` 是每次被选中时增加的步长。证明的关键在于，每次调度只更新累计值最小的进程。

假设有 $n$ 个进程持续参与调度，进程集合和优先级固定，所有进程的初始累计值均为 0。用 $S_i(k)$ 表示完成 $k$ 次选择后进程 $i$ 的理论累计值，暂不考虑机器整数回绕。记进程 $i$ 的步长为 $P_i$，并定义

$$
S_{\max}(k)=\max_i S_i(k),\qquad
S_{\min}(k)=\min_i S_i(k),\qquad
P_{\max}=\max_i P_i.
$$

下面用数学归纳法证明，对任意 $k\geq 0$，都有 $S_{\max}(k)-S_{\min}(k)\leq P_{\max}$。

**初始情况。** 当 $k=0$ 时，所有进程的累计值相同，因此最大值与最小值之差为 $0\leq P_{\max}$。

**归纳假设。** 假设完成 $k$ 次选择后结论成立。令 $m=S_{\min}(k)$，则所有进程的累计值都落在同一个区间内，即

$$
m\leq S_i(k)\leq m+P_{\max}.
$$

**归纳推导。** 下一次调用 `stride_pick_next()` 时，堆根对应的进程 $j$ 满足 $S_j(k)=m$。即使有多个进程并列最小，选中其中任意一个都满足该条件。由于 $0\leq P_j\leq P_{\max}$，更新后有

$$
m\leq S_j(k+1)=m+P_j\leq m+P_{\max}.
$$

其余进程的累计值没有变化，因此更新后所有进程仍在区间 $[m,m+P_{\max}]$ 内。即使被选中的进程从最小值变成了最大值，新区间的两端也满足

$$
S_{\min}(k+1)\geq m,\qquad S_{\max}(k+1)\leq m+P_{\max}.
$$

两式相减可得

$$
\boxed{S_{\max}(k+1)-S_{\min}(k+1)\leq P_{\max}}.
$$

由数学归纳法，结论成立。

**适用范围。** 归纳过程中用到了其余进程的累计值保持不变这一条件。在实际内核中，`alloc_proc()` 会把新进程的 `lab6_stride` 初始化为 0。如果已有进程的累计值很大，新进程加入时可能落在上述区间之外。长期睡眠的进程重新入队时也可能出现类似情况。因此，对动态变化的就绪队列，需要另行检查差值上界是否仍然成立。

#### 提问 2：使用 32 位无符号整数时，BIG_STRIDE 应该取多少？

本实验取 `BIG_STRIDE = 0x7FFFFFFF`，即 $2^{31}-1$。要说明这个取值的依据，需要先看 `proc_stride_comp_f()` 中的比较操作。

```c
int32_t diff = (int32_t)(p->lab6_stride - q->lab6_stride);
```

**第一步，说明无符号减法保留了什么。** 设两个进程的理论累计值为 $A$ 和 $B$，真实差值为 $D=A-B$。由于 `lab6_stride` 的类型是 `uint32_t`，实际存储的值分别为 $a=A\bmod 2^{32}$、$b=B\bmod 2^{32}$。先做无符号减法，得到

$$
d=(a-b)\bmod 2^{32}=(A-B)\bmod 2^{32}=D\bmod 2^{32}.
$$

因此，哪怕两个累计值已经回绕过多次，减法结果仍然等于真实差值对 $2^{32}$ 取模的结果。

**第二步，说明何时能恢复真实差值。** 在本实验的 RISC-V GCC 环境下，将 $d$ 转为 `int32_t` 时，按 32 位补码解释相同的位模式。假设 $|D|<2^{31}$，分两种情况讨论。

- 当 $0\leq D<2^{31}$ 时，$d=D$，最高位为 0，转为有符号整数后仍为 $D$。
- 当 $-2^{31}<D<0$ 时，$d=2^{32}+D$，最高位为 1，转为有符号整数后得到 $d-2^{32}=D$。

两种情况下 `diff` 都恢复了真实差值，因此可以用它的正负判断两个进程的先后顺序。

**为什么不能允许差值恰好等于 $2^{31}$？** 取 $A=2^{31}$、$B=0$。此时两个方向的减法得到相同的 32 位结果。

| 减法方向 | 理论差值 | 无符号减法结果 | 转为 `int32_t` 后 |
|---|---:|---|---:|
| $A-B$ | $2^{31}$ | `0x80000000` | $-2^{31}$ |
| $B-A$ | $-2^{31}$ | `0x80000000` | $-2^{31}$ |

交换参数后比较函数仍然返回 `-1`，斜堆就无法判断哪个进程的累计值更小。因此，为了保证两个方向的比较都正确，必须严格满足 $|A-B|<2^{31}$。

**第三步，根据步长上界确定常量。** 记 $C$ 为 `BIG_STRIDE`，$w_i$ 为进程 $i$ 的有效优先级。`alloc_proc()` 将默认优先级设为 1，`stride_pick_next()` 遇到优先级为 0 时也会按 1 计算。因此 $w_i\geq 1$，单次步长满足

$$
P_i=\left\lfloor\frac{C}{w_i}\right\rfloor\leq C.
$$

结合提问 1 的结论，在上述调度模型下，任意两个进程的理论累计值满足

$$
|A-B|\leq S_{\max}-S_{\min}\leq P_{\max}\leq C.
$$

当有效优先级为 1 时，单次步长可以达到 $C$。为保证差值严格小于 $2^{31}$，同时尽量减小整数除法截断带来的相对误差，本实验选取满足该上界的最大整数

$$
\boxed{C=2^{31}-1=2147483647}.
$$

这就是 `default_sched_stride.c` 中 `#define BIG_STRIDE 0x7FFFFFFF` 的取值依据。

---

### Challenge 1：实现其他基本调度算法

**负责人：** 【待填：B 线负责人】

【待 B 线填写；若小组决定不做，删除本节并在此说明】

---

## 五、测试与验证

### RR 下运行 `priority`（A 线自测，2026-12-14）

`make build-priority` 后 `make qemu` 的输出（节选）：

```
sched class: RR_scheduler
++ setup timer interrupts
kernel_execve: pid = 2, name = "priority".
set priority to 6
main: fork ok,now need to wait pids.
set priority to 1
set priority to 2
set priority to 3
set priority to 4
set priority to 5
child pid 7, acc 760000, time 2010
child pid 3, acc 780000, time 2010
child pid 4, acc 840000, time 2020
child pid 5, acc 852000, time 2020
child pid 6, acc 816000, time 2020
main: pid 3, acc 780000, time 2030
main: pid 4, acc 840000, time 2030
main: pid 5, acc 852000, time 2030
main: pid 6, acc 816000, time 2030
main: pid 7, acc 760000, time 2030
main: wait pids over
sched result: 1 1 1 1 1
all user-mode processes have quit.
init check memory pass.
```

【待补截图：`./images/lab6-qemu-rr.png`】

评分用的 RR 单元测试：在临时副本中运行 `tools/inject.py` 注入测试后启动，输出 `[Test RR Scheduler] PASS`。

### Stride 下运行 `priority`

【待 C 线完成后补充输出与截图 `./images/lab6-qemu-stride.png`】

### `make grade`

【待 Stride 完成后补充完整输出与截图 `./images/lab6-grade.png`】

评分脚本 `tools/grade.sh` 的检查项：RR 与 Stride 单元测试各 10 分；`priority` 运行输出中关键行（`set priority to 1~5`、`all user-mode processes have quit.`、`init check memory pass.` 等）30 分，只检查这些行是否出现，不检查 `sched result` 的比例；内存与时钟初始化输出 10 分。

---

## 六、实验总结与收获

### 对操作系统的理解

1. **调度机制与调度策略分离** ↔ OS 原理中的“机制与策略分离”。`schedule()`、`proc_run()`、时钟中断是机制，`sched_class` 是可替换的策略。原理课讲的是设计思想，本实验用函数指针表把它落到了代码上，和 Linux 的 `sched_class` 是同一思路。
2. **时钟中断驱动的抢占式调度** ↔ 原理中的“抢占式调度、时间片”。实验中可以看到抢占分两步：中断里只置 `need_resched`，真正的切换延迟到 `trap()` 返回用户态这一安全点。原理课通常把“时间片到 → 切换”当作一步，实际内核需要区分“决定要切换”和“在安全位置切换”。
3. **就绪队列** ↔ 原理中进程状态模型的“就绪态”。lab6 中只有就绪且未运行的进程在运行队列里，正在运行的进程被移出、被抢占后再放回，这与原理中“运行 ↔ 就绪”的状态转换一一对应。
4. **RR 与时间片** ↔ 原理中的轮转调度，时间片权衡响应时间与切换开销。

【待 B、C 补充：Stride / 比例份额调度、调度框架相关的知识点】

**OS 原理中重要但本实验未对应的知识点：** 多核调度与负载均衡、多级反馈队列（MLFQ）、实时调度（EDF、RMS）、优先级反转与优先级继承。

### AI 协作开发的经验

1. **先读评分测试再写代码。** RR 第一版桩没有在 `init` 中设置 `max_time_slice`，读 `test_lab6.c` 才发现评分测试会先清零再调用 `init`。把测试的前置条件写进提示词，能避免“功能正确但评分失败”。
2. **人工审核能发现接口设计问题。** 优先级初值由 0 改为 1 是审核时做出的决定，从源头消除了除零风险；AI 按约定实现时不会主动质疑约定本身。
3. **注释要服务于读代码的人。** AI 倾向于写大段注释，审核时反而难读；把“为什么”写进报告、代码里只留一句，两边都更清楚。
4. **区分预期失败与真实错误。** 依赖其他成员的代码未就绪时，用临时桩在仓库外的副本中验证自己的部分，桩代码不提交。
