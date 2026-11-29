# Lab5 实验报告：用户程序

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab5：用户程序 |
| **小组成员** | 2412832-王雅枫、2413276-胡楚骅、2412737-罗元伟 |
| **完成日期** | 2026-11-29 |
| **提交分支** | `lab5` |
| **代码位置** | `code/` |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2412737-罗元伟 | A 线（特权级边界线）：功能模块一，用户态系统调用（`RESTORE_ALL`、`exception_handler`、`syscall` 及各 `sys_*`）；分支任务：双重 GDB 调试 `ecall` / `sret` |
| 待小组确认 | B 线（地址空间线）：`copy_range`、`dup_mmap`、`copy_mm`、`load_icode`、`do_execve`；Challenge |
| 2413276-胡楚骅 | C 线（进程生命线）：功能模块二中的 `alloc_proc`、`kernel_thread`、`init_main`、`user_main`、`kernel_execve`、`do_wait`；功能模块三中的 `do_fork`；功能模块四中的 `do_exit`、`do_yield`、`do_kill` |

> 注：A、B 两线的姓名对应与说明由各负责人核对后补全。本文件目前只完整填写了 C 线部分。

实验报告分工：每人撰写自己负责那条线的内容，整体逻辑线与总结部分由小组共同整理。各成员的提示词记录在 `report/prompt.md` 中。

---

## 一、实验目的

本实验的主要目的是：

1. 理解第一个用户进程的创建过程：内核线程如何借助 trap 返回路径，第一次从 S 态进入 U 态。
2. 理解系统调用框架，掌握 `fork`、`exec`、`exit`、`wait` 等调用如何从用户库经 `ecall` 落到内核的 `do_*` 函数。
3. 掌握进程完整生命周期的管理：创建、复制、等待、退出、回收，以及进程树和状态位的维护。
4. 练习用结构化的四段式提示词让 AI 完成内核代码，并通过实际运行核对 AI 的结果。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2413276-胡楚骅 | Codex（WSL 中使用 GPT 修改代码）；Antigravity（手册学习、提示词与报告整理） | GPT-6.2 Sol、Claude Sonnet 5.5 | C 线的实现与验证 |
| 2412737-罗元伟 | 待补充 | 待补充 | A 线 |
| 2412832-王雅枫 | 待补充 | 待补充 | B 线 |

**说明：**
- **AI 编程工具**：指具体使用的终端工具、编辑器插件、桌面应用或浏览器界面
- **底层模型**：指该工具使用的大语言模型及版本

C 线的验证环境如下：

| 项目 | 配置 |
|---|---|
| 系统 | Ubuntu（WSL2） |
| 交叉编译器 | RISC-V GCC 15.1.0 |
| 模拟器 | QEMU 7.0.0 |

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab4 的所有线程都运行在 S 态，共享内核地址空间。Lab5 要让系统能够运行并管理真正的用户进程，核心是打通一条完整的链路：

```text
用户程序 → ecall → trap 入口 → syscall 分发 → do_* 内核处理 → 调度 → sret 回到用户态
```

整个实验要回答三个问题：

1. 用户程序受限于 U 态，怎样安全地请求内核服务？答案是系统调用。
2. 系统启动后一直处于 S 态，怎样第一次进入 U 态？答案是在内核里伪造一份用户态的 `trapframe`，主动走一次异常返回路径。
3. 进程怎样从创建一直管理到消失？答案是由 `fork`、`wait`、`exit`、`kill` 等调用共同维护的一套进程状态机。

三人按三条线并行推进：A 负责用户态与内核态的边界，B 负责用户进程的内存，我负责进程的生命周期。

### 3.2 功能的逐步实现

C 线按依赖顺序分四步完成：

1. **沿用并核对 Lab4 的 `alloc_proc`、`kernel_thread`**。后续所有创建操作都依赖它们，所以先确认新增的 PCB 字段已经清零，内核线程的启动约定没有变化。
2. **更新 `do_fork`**。普通用户 `fork()` 与内核线程共用这条创建路径，要先把父子链接上，进程树才完整，之后 `do_wait` 才能找到孩子。
3. **实现 `do_exit`、`do_wait`、`do_yield`、`do_kill`**。有了进程树，才能写退出、回收、让出和终止，这四个函数共用同一套状态位（`PROC_ZOMBIE`、`WT_CHILD`、`PF_EXITING`），需要成组设计。
4. **接通第一个用户程序：`user_main`、`kernel_execve`、`init_main`**。这一步最后做，因为它依赖 A 的 trap 返回、B 的 ELF 装载和上面所有的进程管理函数。完成后整条链路才能首次联调。

---

## 四、实验内容与实现

### 功能模块：C 线——进程生命线

**负责人：** 2413276-胡楚骅（代码提交 `b27a7e7`）

#### 模块功能描述

**需要实现或修改的函数（`kern/process/proc.c`）：**

```c
static struct proc_struct *alloc_proc(void);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int init_main(void *arg);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
```

此外在 `kern/mm/kmalloc.c/h` 中增加了只读的空闲内存统计接口 `kmalloc_free_bytes()`，供 `init_main` 做内存检查。

**功能说明：**

这一组函数把系统从“只有内核线程”推进到“能运行并管理用户进程”，与 A、B 两线的关系如下：

- 与 A 的接口：A 的系统调用层把 `sys_fork`、`sys_wait`、`sys_exit`、`sys_yield`、`sys_kill` 转给我的 `do_*`；A 的 `forkrets()` 和 `RESTORE_ALL` 经 `sret` 把现场送回 U 态，要求最终的 `trapframe` 紧贴内核栈顶，以便推算 `sscratch`。
- 与 B 的接口：`do_fork` 通过 B 的 `copy_mm()` 获得独立地址空间；`kernel_execve` 通过 B 的 `do_execve()` 和 `load_icode()` 装载 ELF 并填写 `trapframe`。

各函数的实现思路：

1. **`alloc_proc` 与 `kernel_thread`**：沿用 Lab4 的实现。`alloc_proc()` 按结构体当前大小整体清零 PCB，因此新增的退出码、等待状态和亲属指针自动是初始值；`kernel_thread()` 构造 S 态首次运行现场，线程被调度后才从 `kernel_thread_entry` 调用目标函数。
2. **`do_fork`**：普通用户 `fork()` 与内核线程走同一条路径。我只把原来的 `list_add` 与 `nr_process++` 换成 `set_links()`，让全局链表、父子兄弟链和进程计数一次完成，并保持“先完整登记、再 `wakeup_proc`”。地址空间复制和失败回滚沿用 B 的实现，子进程的 `a0 = 0` 与首次运行现场由已有的 `copy_thread()` 负责。
3. **`do_exit`**：按顺序完成以下几步。
   1. 先切回内核页表并刷新 TLB，再减少当前 `mm` 的引用，最后一个持有者才销毁地址空间。
   2. 记录退出码并置为 `PROC_ZOMBIE`。
   3. 唤醒正在等待的父进程。
   4. 把自己的孩子转挂给 `initproc`；若已有僵尸且 `initproc` 正在等待，也要唤醒。
   5. 调用 `schedule()` 交出 CPU。
   `idleproc` 与 `initproc` 不允许退出。
4. **`do_wait`**：支持指定 PID 与任意子进程两种查找。在同一段关中断区间内查找孩子并登记睡眠（`PROC_SLEEPING` + `WT_CHILD`），避免漏掉退出通知；醒来后重新检查。找到僵尸后先把退出码写回用户空间，再摘除哈希表和父子链、释放内核栈与 PCB。写回失败时保留僵尸，留给下一次等待。
5. **`do_yield`**：只设置 `current->need_resched`，由 trap 返回用户态前的检查触发调度。
6. **`do_kill`**：在同一关中断区间内查找目标、设置 `PF_EXITING`；只有目标处于可中断睡眠时才唤醒。被杀的进程在 `do_wait` 醒来后或返回用户态前发现标志，自行进入 `do_exit(-E_KILLED)`。
7. **`user_main`、`kernel_execve`、`init_main`**：`user_main` 用已有宏选择默认的 `exit` 或测试指定的用户程序。`kernel_execve` 先让 `do_execve` 把入口、用户栈和 `SPP = 0` 的现场写进临时 `trapframe`，装载成功后在关中断的汇编交接中把现场复制到内核栈顶下方，再经 `forkrets()` 和 `sret` 进入 U 态。这样既保护了装载期间仍在使用的 C 调用栈，也满足 A 推算 `sscratch` 的约定。`init_main` 创建 `user_main` 后循环 `do_wait(0, NULL)`，回收首个用户进程和转挂来的孤儿，检查进程登记与内存后，让 `initproc` 睡眠，调度器回到 `idleproc`。

#### 最终提示词

C 线按步骤为上述函数写了提示词，全部记录在 [prompt.md](prompt.md) 的“C 线”部分。其中最后一次迭代用于修正 `init_main` 内存检查的提示词如下：

````markdown
[PROMPT]
修正 init_main() 的空闲内存检查，计入 SLOB 中实际空闲的空间。

[RELY]
PMM 的空闲页数不包含已经交给 SLOB 的页。slobfree 是环形链表，各真实
空闲块大小为 units * SLOB_UNIT。arena 是哨兵。kallocated() 目前固定返回 0。

[GUARANTEE]
比较 PMM 和 SLOB 合计的空闲字节。SLOB 完全空闲的保留页不会误报，
仍被对象或物理页占用的字节会使总量下降。检查失败时报告前后值。

[SPECIFICATION]
在 kmalloc.c/h 增加只读 kmalloc_free_bytes()，关中断遍历并跳过哨兵。
在 init_main() 统一比较 nr_free_pages() * PGSIZE + kmalloc_free_bytes()。
临时复跑 forktest、forktree，再分别故意保留 kmalloc(64) 和 alloc_page()
确认仍会报错。故障注入和环境适配均留在副本。
````

#### 实现迭代过程

C 线的函数在第一轮提示词下基本一次通过，真正需要迭代的是 `init_main()` 的内存检查，共两次：

---

##### 第一次迭代

**遇到的问题：**

- 现象：`hello`、`exit`、`yield` 等用例通过，但 `forktest`（32 个孩子）和 `forktree`（31 个节点）虽然全部执行并回收，却都在打印 `all user-mode processes have quit.` 之后触发断言。
- 原因：我在第一版提示词中要求直接比较运行前后的 `nr_free_pages()`。用临时插桩得到下面的差额，少掉的页并没有泄漏，而是 PMM 把页交给了 SLOB 分配器，释放出来的空间留在了 SLOB 的空闲链表里：

| 用例 | PMM 空闲页前后变化 | SLOB 空闲量变化 |
| --- | --- | --- |
| `forktest` | `31583 → 31580`，少 3 页 | 多 `12288` 字节 |
| `forktree` | `31583 → 31581`，少 2 页 | 多 `8192` 字节 |

**问题解决策略：**

- 保留断言，不为了让测试通过而放宽检查；先用插桩确认差额恰好等于 3 页和 2 页，证明没有泄漏。
- 修改提示词：在 `[RELY]` 中补充“PMM 空闲页数不包含已交给 SLOB 的页，`kallocated()` 固定返回 0”，在 `[SPECIFICATION]` 中要求新增只读的 `kmalloc_free_bytes()`，并改为比较 PMM 与 SLOB 合计的空闲字节。

---

##### 第二次迭代

**最终结果：**

修正后，该模块最终：

- ✅ 编译通过
- ✅ `forktest`、`forktree` 全部回收，并打印 `init check memory pass.`
- ✅ 反向验证有效：故意保留一次 `kmalloc(64)` 或 `alloc_page()` 时，检查会按预期报错

**关键改进点总结：**

1. 内存检查改为统计“PMM 空闲页 + SLOB 空闲块”的总空闲字节，不再被 SLOB 持有页造成的差额误导。
2. 增加反向验证。临时保留 `kmalloc(64)`，总量从 `129371584` 降为 `129371504` 字节，差额 80 字节（含 16 字节块头）；临时保留 `alloc_page()`，降为 `129367488` 字节，差额正好一页 4096 字节。两者都被检查发现，证明这项检查既不误报，也不漏报。
3. 故障注入与环境适配都只在临时副本中进行，没有提交到仓库。

---

### 练习与 Challenge

- 双重 GDB 调试 `ecall` / `sret`（分支任务）：负责人 2412737-罗元伟，待 A 线补充。
- Copy-on-Write（Challenge）以及“用户程序何时被预先加载”的问答：负责人待小组确认，待 B 线补充。

---

## 五、测试与验证

### 环境适配说明

原样构建时遇到下面几个与 C 线代码无关的环境问题，为了运行 C 线用例，我只在临时副本中处理，均未提交：

| 现象 | 临时处理 |
|---|---|
| 已有的 `kmalloc.c` 指针类型转换在 GCC 15.1.0 下报错 | 沿用 Lab4 的 GCC 兼容选项 |
| OpenSBI 加载内核入口不匹配 | 用 `-kernel bin/ucore.img` 加载内核 |
| 开启 Sv39 后低地址取指失败 | 补一个跳到高地址后撤销的过渡映射 |
| QEMU 对非叶页表项的检查不通过 | 清除非叶页表项的 `PTE_U`，同步其自检 |
| 评分脚本的 QEMU 停止方式、Best-Fit 名称匹配不一致 | 在临时副本中适配 |

### 测试结果

| 检查 | 实测结果 |
| --- | --- |
| `hello`、默认 `exit`、`yield`、`badarg`、`spin` | 通过，覆盖用户态启动、退出回收、让出 CPU、非法等待参数和终止自旋进程 |
| `waitkill` | 首次运行在 12 秒截止时只打印 `kill parent ok.`；延长运行窗口后约 12.2 秒通过，依次输出 `kill parent ok.`、`kill child1 ok.` 和内存检查通过消息 |
| `forktest`、`forktree`（内存检查修正后） | 分别覆盖 32 个孩子和 31 个树节点，全部回收，并打印 `init check memory pass.` |
| 完整 `make grade` | 适配副本由 `116/130` 提升到 `123/130`，13 个用例中 12 个通过 |

### 未通过项：`divzero`

`divzero` 用 C 表达式 `1 / zero` 测试除零。在本次构建的 `main` 反汇编中没有看到除法指令，串口实际输出 `value is 0.`，而评分脚本期望 `value is -1.`。这说明扣分来自测试程序本身的编译结果，而非进程管理代码：用例结束后用户进程仍被正常回收，也打印了内存检查通过消息。曾讨论过改用显式 `divw` 的测试方案，但没有写进仓库，这里保留实测分数。

**测试截图：**

（待补充：`make qemu`（C 线用例）和 `make grade` 的截图，保存到 `report/images/` 后用相对路径引用，格式为 `![说明](./images/文件名.png)`。）

---

## 六、实验总结与收获

### 对操作系统的理解

1. **重要知识点与 OS 原理的对应**

   | 本实验的知识点 | OS 原理中的对应 | 含义、关系与差异 |
   |---|---|---|
   | `PROC_RUNNABLE`、`PROC_SLEEPING`、`PROC_ZOMBIE` | 进程的就绪、阻塞、终止状态 | 原理上的状态模型在实验里由具体的状态位实现；实验把“终止”拆成僵尸态，退出码保存到父进程回收为止，退出者因此可以先离开自己的内核栈 |
   | `do_exit` / `do_wait`、孤儿转挂 `initproc` | 进程终止与父子同步 | 原理只说父进程可以等待子进程；实验要求退出与回收严格配对，并保证不留下无人管理的进程 |
   | 关中断临界区（`local_intr_save`） | 临界区与互斥 | 单核下关中断即可保证“查找孩子”和“登记睡眠”不被打断，避免漏掉唤醒；多核需要锁，这是与原理的差别 |
   | `context` 与 `trapframe` | 进程上下文 | `context` 供 `switch_to()` 恢复内核调用路径，`trapframe` 供 `sret` 恢复被中断的用户现场，两者分工不同 |
   | `fork` 与首次 `exec` | 进程创建与映像替换 | 普通 `fork()` 的父子用户栈虚拟地址相同、物理页各自独立；首次 `exec` 沿用当前进程的 PID，同一进程从新入口执行 |

2. **OS 原理中很重要、但本实验中没有对应上的知识点**
   - 写时复制（COW）：`fork` 时推迟复制物理页，写入时才分配，以减少复制开销。本实验的 `fork` 直接复制全部页，COW 只作为 Challenge。
   - 按需调页：页面在被访问触发缺页异常时才调入内存，下个实验才涉及。
   - 多核调度与同步：本实验为单核，没有进程在不同 CPU 之间迁移，也不需要自旋锁。
   - 文件描述符的继承：`fork` 时子进程继承父进程打开的文件，本实验尚无文件系统。

### AI 协作开发的经验

1. 四段式提示词的 `[RELY]` 越贴近真实源码（函数签名、状态位、已有接口），AI 越少越界修改，C 线大部分函数一轮就通过。
2. 测试失败时先保留断言、用插桩定位，再改提示词。`init_main` 内存检查的失败说明，让 AI 放宽检查只会掩盖问题，应该先查明差额的来源。
3. 要求 AI 做反向验证（故意制造泄漏看检查是否报错），比单纯看“测试通过”更可靠。
4. 环境问题和代码问题要分开记录。本次 GCC、QEMU 的适配都放在临时副本里，仓库中只保留属于本人负责范围的代码。

---
