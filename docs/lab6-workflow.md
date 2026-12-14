# lab6 三人协作 Workflow

> 日期：2026-12-01，2026-12-14 更新分工。依据：实验手册 Lab6 全文与 `lab5` 分支已完成代码。`origin/lab6` 骨架已发布，前序依赖代码已在提交 `315592f` 中补齐；下文的行号以骨架为准逐项核对。
> 前序实验（lab2~lab5）遗留代码与 Makefile 工具链兼容改动不计入分工，由 Claude 在骨架到位后统一补齐并测试，三条线从 lab6 新增功能开始。
> 用法：每人只更新自己名下的清单，同步时看勾选即可。`[x]` 表示已编译通过并自测。

## 分工总览

| 角色 | 主线 | 一句话职责 | 负责人 |
|---|---|---|---|
| A | 框架与 RR 线 | 功能模块一任务一 `alloc_proc`、任务二 `interrupt_handler`，功能模块二 RR 调度类，联调验证与报告合稿 | |
| B | 框架理解与 Challenge 1 线 | 功能模块一任务三理解题；实现 FIFO、SJF 等调度类，设计测试并定量比较 | |
| C | Stride 线 | 按优先级分配 CPU：`default_sched_stride.c` 中的 Stride 调度类 | |

## 开工前先对齐的接口

三人先约定下面几项，再各自写代码。这是三条线之间唯一的窄接口。

- [x] PCB 调度字段初值（A 写，所有调度类依赖）：`rq = NULL`、`list_init(&run_link)`、`time_slice = 0`、`skew_heap_init(&lab6_run_pool)`、`lab6_stride = 0`、`lab6_priority = 1`；`alloc_proc` 不得把进程放入运行队列
- [ ] 时间片约定（A 的 RR、C 的 Stride、B 的 Challenge 1 调度类必须一致）：`enqueue` 时若 `time_slice == 0` 或 `> rq->max_time_slice`，重置为 `rq->max_time_slice`；`proc_tick` 中 `time_slice > 0` 则减 1，减到 0 置 `need_resched = 1`
- [ ] 队列状态一致性（A、B、C）：入队时设置 `proc->rq = rq` 并 `proc_num++`，出队时 `list_del_init` 或 `skew_heap_remove` 后 `proc_num--`；Stride 同样维护 `run_list`，便于与 RR 对照
- [x] 时钟节拍入口唯一（A）：`IRQ_S_TIMER` 只负责设置下一次时钟事件、`ticks++`、在 `current` 有效时调用 `sched_class_proc_tick(current)`；**删掉 lab5 遗留的“每 `TICK_NUM` 次直接置 `need_resched`”逻辑**（lab5 `trap.c` 约 L137~L140），否则会绕开调度类
- [x] 真正的切换点（A）：保留 lab5 `trap()` 中“从用户态陷入时，返回前检查 `PF_EXITING` 与 `need_resched` 并调用 `schedule()`”的代码；调度类只置标志，不直接调用 `schedule()`
- [ ] 优先级为 0 的处理（C）：`alloc_proc` 已把默认优先级设为 1，骨架 `lab6_set_priority` 也会把 0 改成 1；Stride 计算步长前仍可防御性地把 0 视为 1
- [ ] `BIG_STRIDE` 与比较函数（C）：`stride` 为 `uint32_t`，比较用 `(int32_t)(a->lab6_stride - b->lab6_stride)`，`BIG_STRIDE` 取 `0x7FFFFFFF`（即 `2^31 - 1`）；数值依据写进报告的“提问 2”
- [ ] 默认调度类（A 核对、C 修改）：骨架到手后先读 `tools/grade.sh` 与 `sched_init()`，确认 `make grade` 期望 RR 还是 Stride；开发期先用 RR 跑通，Stride 完成后在 `sched_init()` 切到 `stride_sched_class`
- [ ] 文件归属：`proc.c`、`trap.c`、`default_sched.c` 只由 A 修改；Challenge 1 新增文件只由 B 修改；`default_sched_stride.c` 与 `sched_init()` 的切换只由 C 修改，减少合并冲突

## A：框架与 RR 线

涉及文件：`kern/process/proc.c`（仅 `alloc_proc`）、`kern/trap/trap.c`、`kern/schedule/default_sched.c`、`kern/schedule/sched.c`（阅读）、`kern/init/init.c`（阅读）、`tools/grade.sh`（阅读）


### lab6 功能

- [x] 任务一 `alloc_proc`（`//lab6 function1-1`）：按上面的接口约定初始化 6 个调度字段，不删改前序初始化
- [x] 任务二 `interrupt_handler`（`//lab6 function1-2`）：设置下一次时钟事件、`ticks++`、`current` 有效时调用 `sched_class_proc_tick(current)`，不写死任何调度算法，不删其他中断原因的处理
  - 2026-12-14 自测：正式分支编译通过；临时补最小 RR 后 `make qemu` 运行 `priority`，5 个子进程 `acc` 接近、`sched result: 1 1 1 1 1`、全部正常退出。`make grade` 需 RR 的 `default_sched_class` 与 C 的 `stride_sched_class` 后才能跑

### RR 调度类（`//lab6 function2`）

- [x] `RR_init`：初始化 `run_list`，`proc_num = 0`
- [x] `RR_enqueue`：加入队尾（`list_add_before`），按约定重置时间片，设置 `rq`，`proc_num++`，防止重复入队
- [x] `RR_dequeue`：断言进程在本队列中，`list_del_init`，`proc_num--`
- [x] `RR_pick_next`：返回队首进程，空队列返回 `NULL`
- [x] `RR_proc_tick`：消耗时间片，耗尽时置 `need_resched`
- [x] 定义 `default_sched_class`，接入五个接口
  - 2026-12-14 自测：注入评分测试输出 `[Test RR Scheduler] PASS`；`make qemu` 运行 `priority`，5 个子进程 `acc` 接近、`sched result: 1 1 1 1 1`、全部正常退出。`RR_init` 在 `max_time_slice` 未设置时补为 `MAX_TIME_SLICE`（评分测试清零 `run_queue` 后直接调用 `init` 并断言该值）

### 联调验证

- [x] 读 `tools/grade.sh` 与 `sched_init()`，确认 `make grade` 期望的调度类，结论同步给 B、C
  - 结论：评分注入 RR 与 Stride 两个单元测试（各 10 分，都必须能链接），再跑 `priority`，只检查关键输出行是否出现，不检查 `sched result` 比例；默认调度类不影响分数，但手册示例输出为 Stride。RR 测试会清零 `run_queue` 后调用 `init` 并断言 `max_time_slice == MAX_TIME_SLICE`
- [ ] 主持 M1、M2 验证，记录失败现象并分派到对应负责人
- [ ] 截图：`make qemu`（RR 与 Stride 各一张）、`make grade`、`priority` 输出

### 报告

- [x] 完整 `prompt`（任务一、任务二、RR）
- [x] 任务一、任务二的实现思路，以及不改会出现的问题
- [x] 比较一个在 lab5 与 lab6 中实现不同的函数（建议 `schedule()` 或 `wakeup_proc()`），说明改动原因与不改的后果
- [x] RR 各接口的实现、关键链表操作与边界情况处理
- [ ] `make grade` 输出与 QEMU 中观察到的调度现象（RR 下的截图）
  - 2026-12-14：QEMU 现象与 RR 输出已写入报告；缺 RR 截图（需本人截图）与 `make grade`（待 Stride）
- [x] RR 优缺点，时间片大小对性能的影响
- [x] 拓展思考：支持优先级的 RR 提示词如何改；当前实现是否支持多核，若不支持提示词还要补什么
- [ ] 合稿：统一三条线的章节格式、图片路径与术语
  - 2026-12-14：已按模板搭好 `report/report.md` 骨架，B、C 章节以【待填】标出；`report/prompt.md` 已建立 A 线部分，B、C 在其后追加

## B：框架理解与 Challenge 1 线

涉及文件：`kern/schedule/sched.[ch]`、`kern/init/init.c`、`kern/trap/trap.c`、`kern/process/proc.c`（任务三阅读）；Challenge 1 新增的调度类（如 `kern/schedule/fifo_sched.c`、`sjf_sched.c`）与测试程序（`user/` 下），`kern/schedule/sched.c`（仅测试时临时切换调度类，不提交）

### 报告：任务三理解题

- [ ] `struct sched_class` 每个函数指针的作用、调用时机，为什么用函数指针
- [ ] `lab5` 与 `lab6` 的 `struct run_queue` 差异，为什么同时需要链表和斜堆
- [ ] `sched_init()`、`wakeup_proc()`、`schedule()` 在 lab6 中的变化及如何与算法解耦
- [ ] 从 `kern_init` 到调度器初始化完成的流程，`default_sched_class` 如何接入框架
- [ ] 完整的调度流程图：时钟中断、`proc_tick`、`need_resched`、`trap()` 返回路径、`schedule()` 中 `enqueue`/`pick_next`/`dequeue` 的顺序、`proc_run`
- [ ] 新增调度算法（如 Stride）需要改哪些代码，框架为什么便于切换

### 选做：Challenge 1

- [ ] 在框架下实现 FIFO、SJF 等调度类（参照 A 完成的 RR），RR 跑通后再开始；新文件与 RR 相同遵守接口约定
- [ ] 设计测试程序，定量比较周转时间、等待时间等指标

### 报告

- [ ] 完整 `prompt`（任务三、Challenge 1，含失败尝试）
- [ ] 各算法的实现、测试方法、数据表与对比结论，说明各算法适用范围

## C：Stride 线

涉及文件：`kern/schedule/default_sched_stride.c`、`kern/schedule/sched.c`（仅 `sched_init` 中切换调度类一处）


### lab6 功能

- [ ] `proc_stride_comp_f`：按溢出安全的方式比较 stride
- [ ] `stride_init`：初始化 `run_list`，`lab6_run_pool = NULL`，`proc_num = 0`
- [ ] `stride_enqueue`：`skew_heap_insert` 插入斜堆，重置时间片，设置 `rq`，`proc_num++`
  - 注意：评分的 Stride 测试只对模拟进程调用了 `skew_heap_init`，没有 `list_init(&run_link)`（`run_link` 为全 0）。若在此用 `list_empty(&run_link)` 断言防重复入队会失败；可改为检查 `proc->rq`，或不在 Stride 中维护 `run_list`
- [ ] `stride_dequeue`：`skew_heap_remove`，`proc_num--`
- [ ] `stride_pick_next`：取堆顶，空返回 `NULL`，按 `BIG_STRIDE / priority` 累加 stride（priority 为 0 时按 1，防御性处理）
- [ ] `stride_proc_tick`：与 RR 相同的时间片逻辑
- [ ] 定义 `stride_sched_class`，在 `sched_init()` 中切换
- [ ] 运行 `priority` 测试，确认各进程 `acc` 大致符合优先级比例（手册示例输出 `sched result: 1 1 2 2 3`）

### 报告

- [ ] 完整 `prompt`
- [ ] 提示词如何描述 Stride 规则、斜堆、溢出处理与框架接口，AI 结果是否满足
- [ ] 说明为何足够多时间片后，各进程获得的时间片数与优先级成正比
- [ ] 手册“提问 1”：证明 `STRIDE_MAX - STRIDE_MIN <= PASS_MAX`
- [ ] 手册“提问 2”：32 位无符号 stride 下 `BIG_STRIDE` 的取值及理由
- [ ] 可选：Challenge 2 CFS（不计成绩）

## 联调里程碑

按顺序推进，每个里程碑三人都要在场验证。

- [ ] M0：前序代码已由 Claude 补齐并通过编译（lab6 函数未实现前无法完整运行），三人拉取后各自确认 `make` 通过
  - 2026-12-14 现状：前序代码已补齐（`315592f`），各文件编译通过；链接报 `undefined reference to default_sched_class`，需等 A 定义 RR 调度类后才能完整 `make`；RR 已于 2026-12-14 完成，现可完整 `make`，待 B、C 拉取后各自确认
- [ ] M1：`alloc_proc` 与 `interrupt_handler` 更新完成，RR 接入，`make qemu` 能看到进程交替运行，`make grade` 在 RR 下通过（A 的 `alloc_proc`、`interrupt_handler`、`RR_*` 与 C 联调）
- [ ] M2：Stride 接入并切换调度类，`priority` 输出符合优先级比例，`make grade` 全部通过
- [ ] M3：三条线的报告章节与截图齐全
- [ ] M4：可选 Challenge 1（B）、Challenge 2（C）

## 提交与报告

- [x] 骨架分支：`origin/lab6` 已发布，前序代码已补齐（`315592f`）
- [ ] 提交时保留 `lab6` 与 `YOUR CODE` 注释，把 `YOUR CODE` 替换为学号
- [ ] `report/report.md`：按 `ExperimentReporttemplate.md` 组织，覆盖手册要求的 7 项（整体逻辑、各功能核心函数、spec 与 prompt、AI 生成的 bug 及解决、知识点对应、未对应的知识点）；三人分别写自己那条线，A 负责合稿
- [ ] `report/prompt.md`：汇总每个人的全部提示词，包括失败尝试
- [ ] `report/images/`：`make qemu`（RR 与 Stride 各一张）、`make grade`、`priority` 输出截图，报告用相对路径引用
- [ ] 提交前检查：`class/`、`tmp/` 与个人文件均未被加入仓库；仓库内仅放 `docs/lab6-workflow.md`，与 `lab5` 分支的做法一致
