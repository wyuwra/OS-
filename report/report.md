# Lab5 实验报告：用户程序

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab5：用户程序 |
| **小组成员** | 2412832-王雅枫、2413276-胡楚骅、2412737-罗元伟 |
| **完成日期** | 2026-12-01 |
| **提交分支** | `lab5` |
| **代码位置** | `code/` |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2412737-罗元伟 | A 线（特权级边界线）：功能模块一，用户态系统调用（`RESTORE_ALL`、`exception_handler`、`syscall` 及各 `sys_*`）；分支任务：双重 GDB 调试 `ecall` / `sret` |
| 2412832-王雅枫 | B 线（地址空间线）：模块二的 `do_execve`、`load_icode`，模块三的 `copy_mm`、`dup_mmap`、`copy_range`，以及两道 Challenge |
| 2413276-胡楚骅 | C 线（进程生命线）：功能模块二中的 `alloc_proc`、`kernel_thread`、`init_main`、`user_main`、`kernel_execve`、`do_wait`；功能模块三中的 `do_fork`；功能模块四中的 `do_exit`、`do_yield`、`do_kill` |

每位成员撰写自己负责的内容，小组共同整理整体逻辑与总结。各成员的提示词汇总在 [prompt.md](./prompt.md)。

---

## 一、实验目的

本实验的主要目的是：

1. 理解第一个用户进程的创建过程：内核线程如何借助 trap 返回路径，第一次从 S 态进入 U 态。
2. 理解系统调用框架，掌握 `fork`、`exec`、`exit`、`wait` 等调用如何从用户库经 `ecall` 落到内核的 `do_*` 函数。
3. 掌握进程完整生命周期的管理：创建、复制、等待、退出、回收，以及进程树和状态位的维护。
4. 理解 ELF 程序段如何进入用户地址空间，以及普通 `fork()` 如何保留父进程的地址布局并复制物理页。
5. 练习用结构化的四段式提示词让 AI 完成内核代码，并通过实际运行核对 AI 的结果。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2413276-胡楚骅 | Codex（WSL 中使用 GPT 修改代码）；Antigravity（手册学习、提示词与报告整理） | GPT-6.2 Sol、Claude Sonnet 5.5 | C 线的实现与验证 |
| 2412737-罗元伟 | Claude Code（终端 Agent）；Antigravity（agy） | Claude Opus 5.5；Gemini 4 Neon | A 线的代码实现、双重 GDB 调试与报告整理 |
| 2412832-王雅枫 | Codex | GPT-6 系列 | B 线的代码实现、问题排查与提示词整理 |

**说明：**
- **AI 编程工具**：指具体使用的终端工具、编辑器插件、桌面应用或浏览器界面
- **底层模型**：指该工具使用的大语言模型及版本

C 线的验证环境如下：

| 项目 | 配置 |
|---|---|
| 系统 | Ubuntu（WSL2） |
| 交叉编译器 | RISC-V GCC 15.1.0 |
| 模拟器 | QEMU 7.0.0 |

B 线使用 Ubuntu 24.04 LTS（WSL2）、SiFive RISC-V GCC 8.3.0（2020.04.1）和 QEMU 4.1.1。

A 线使用 Ubuntu 24.04 LTS（WSL2）、`riscv64-unknown-elf-gcc` 13.2.0 和从源码编译、保留调试符号的 QEMU 4.1.1。双重 GDB 调试时，ucore 一侧用 `riscv64-unknown-elf-gdb`（GDB 15.1），QEMU 一侧用宿主机 x86-64 的 GDB 15.1。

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

三人按三条线并行推进。A 负责用户态与内核态的切换，B 负责用户进程的地址空间，C 负责进程的生命周期。

### 3.2 功能的逐步实现

A 线沿着一次系统调用的路径，从返回端往入口端分三步实现，最后用调试验证：

1. **先把 `RESTORE_ALL` 扩成双向返回**。所有进入 U 态的路径最后都要经过 `__trapret` 和 `sret`，包括 C 线 `kernel_execve` 第一次进入用户态。返回 U 态前，还要把内核栈顶写回 `sscratch`，这样下次陷入时 `SAVE_ALL` 才能换到内核栈。
2. **再让 `exception_handler` 识别 `CAUSE_USER_ECALL`**。先把 `epc` 前移 4，再进入 `syscall()`。这一步要在分发表之前确定，因为 `sys_fork` 会复制当前 `trapframe`，子进程也必须从 `ecall` 的下一条指令开始执行。
3. **最后写 `syscall()` 分发表和各个 `sys_*`**。它们只负责解包参数和检查用户指针，具体语义交给 B、C 两线的 `do_*`。这些函数完成前，A 线只要求三个文件单独编译通过，链接失败属于预期。
4. **三线联调通过后做双重 GDB 调试**。用 QEMU 源码级调试观察 `ecall` 和 `sret` 的模拟过程，核对前面实现所依赖的硬件行为：`sepc` 指向 `ecall` 本身，`SPP` 决定 `sret` 返回哪个特权级。

B 线先实现新的程序映像如何交给进程，再处理父进程的地址空间如何传给子进程。装载阶段先梳理 `do_execve()` 替换旧映像的时机，再用 `load_icode()` 建立程序段和用户栈。复制阶段从最底层的 `copy_range()` 做起，先确认单页内容、权限和失败回收，再接上按 VMA 遍历的 `dup_mmap()`，最后让 `copy_mm()` 根据创建方式选择共享或复制。

B 线按“装载 → 复制 → 写时复制”的顺序推进，最后用 Challenge 把 `fork` 的复制推迟到写入时：先让程序能装载进来，再让子进程能得到完整的地址空间，最后把逐页复制优化成共享加写时复制。

C 线按依赖顺序分四步完成：

1. **沿用并核对 Lab4 的 `alloc_proc`、`kernel_thread`**。后续所有创建操作都依赖它们，所以先确认新增的 PCB 字段已经清零，内核线程的启动约定没有变化。
2. **更新 `do_fork`**。普通用户 `fork()` 与内核线程共用这条创建路径，要先把父子链接上，进程树才完整，之后 `do_wait` 才能找到孩子。
3. **实现 `do_exit`、`do_wait`、`do_yield`、`do_kill`**。有了进程树，才能写退出、回收、让出和终止，这四个函数共用同一套状态位（`PROC_ZOMBIE`、`WT_CHILD`、`PF_EXITING`），需要成组设计。
4. **接通第一个用户程序：`user_main`、`kernel_execve`、`init_main`**。这一步最后做，因为它依赖 A 的 trap 返回、B 的 ELF 装载和上面所有的进程管理函数。完成后整条链路才能首次联调。

---

## 四、实验内容与实现

### 功能模块：A 线——特权级边界线

**负责人：** 2412737-罗元伟（前序代码提交 `5987aba`，A 线代码提交 `93ad6b0`）

#### 模块功能描述

**需要实现/修改的函数：**

```c
// kern/trap/trapentry.S
.macro RESTORE_ALL                         // 双向返回：按 SPP 决定是否把内核栈顶写回 sscratch

// kern/trap/trap.c
void exception_handler(struct trapframe *tf);   // 新增 CAUSE_USER_ECALL，区分用户态/内核态访存异常

// kern/syscall/syscall.c
void syscall(void);                              // 取调用号和参数，查分发表，把返回值写回 a0
static bool user_ptr_ok(const void *addr, size_t len, bool write);
static int sys_exit(uint64_t arg[]);    static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);    static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);   static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);  static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

**功能说明：**

A 线负责用户态和内核态之间的这道边界：用户程序如何进入内核，内核处理完以后又如何回到用户程序。

1. **进入内核：`SAVE_ALL` 与 `sscratch` 换栈。** 这里约定，CPU 在 U 态运行时 `sscratch` 保存本进程的内核栈顶，在 S 态运行时为 0。陷入后，第一条指令 `csrrw sp, sscratch, sp` 交换两者。交换后 `sp` 不为 0，说明来自用户态，此时已经换到内核栈；`sp` 为 0，说明来自内核态，就从 `sscratch` 取回原来的内核 `sp`。随后在栈上建立 36 个槽的 `trapframe`：槽 0–31 保存通用寄存器，槽 32–35 保存 `sstatus`、`sepc`、`stval`、`scause`。保存完后把 `sscratch` 清零，表示“现在在内核里”。
2. **识别系统调用：`exception_handler`。** `CAUSE_USER_ECALL` 分支先执行 `tf->epc += 4`，再调用 `syscall()`。硬件写入的 `sepc` 指向 `ecall` 本身，不前移的话，返回后会再执行一次 `ecall`。前移必须放在 `syscall()` 之前，因为 `sys_fork` 会把当前 `trapframe` 复制给子进程，子进程同样要从下一条指令开始执行。用户态的访存异常只给当前进程置 `PF_EXITING`，由 `trap()` 在返回用户态前统一调用 `do_exit(-E_KILLED)`；内核态的访存异常说明内核本身有错，直接 `panic`。后来 B 线做写时复制时，在 `CAUSE_STORE_PAGE_FAULT` 前插入了 COW 处理，处理失败时继续落入原有的分支，`ecall` 分支不受影响。
3. **分发：`syscall()` 与 `sys_*`。** 按用户库 `user/libs/syscall.c` 的约定，`a0` 存调用号，`a1`–`a5` 存参数。调用号先按有符号数检查范围，再检查分发表中是否登记了这一项，负数、越界和未登记的编号都返回 `-E_INVAL`，不让用户程序触发内核 `panic`。各个 `sys_*` 只负责解包参数和检查用户指针：`sys_wait` 的 `store` 必须可写，`sys_exec` 的 `name` 和 `binary` 必须可读，检查通过 `user_mem_check` 完成。`badarg` 用例正是传入 `0xC0000000` 这样的内核地址，来验证这项检查。
4. **返回用户态：`RESTORE_ALL` 与 `sret`。** 先从 `trapframe` 取出保存的 `sstatus`。如果 `SPP = 0`（要返回 U 态），就把 `sp + 36*REGBYTES`，也就是本进程的内核栈顶，写回 `sscratch`；如果 `SPP = 1`（要返回 S 态），`sscratch` 保持为 0。然后恢复 `sstatus`、`sepc` 和全部通用寄存器，最后恢复 `sp`，执行 `sret`。

与其他两线的接口：`sys_*` 调用 C 线的 `do_fork`、`do_wait`、`do_exit`、`do_yield`、`do_kill` 和 B 线的 `do_execve`。B 线 `load_icode` 设置的 `epc`、`sp`、`SPP = 0`，以及 C 线 `kernel_execve` 放到内核栈顶的 `trapframe`，都由 A 线的 `RESTORE_ALL` 和 `sret` 恢复，从而第一次进入 U 态。

#### 最终提示词

A 线按“只读对齐 → `RESTORE_ALL` → `exception_handler` → `syscall` → 编译复核”分 5 步编写四段式提示词，全文见 [prompt.md](./prompt.md) 的 A 线部分。其中第 3 步实现 `exception_handler` 的提示词如下：

````markdown
[PROMPT]
任务：在 code/kern/trap/trap.c 中完成 exception_handler 对用户态系统调用与访存异常的处理，并为 trap() 相关部分补充中文注释。
功能目标：捕获用户态 ecall 并转交 syscall()；区分用户态与内核态访存异常的处理策略。
修改范围：仅修改 code/kern/trap/trap.c；将 A 线的 lab5 function1 YOUR CODE 替换为 lab5 function1 2412737；不修改 proc.c 等其他文件，也不实现 CAUSE_BREAKPOINT（ebreak）路径。
验收方式：确认 epc 前移位置在 syscall() 之前，编译 trap.c 无新增警告或错误。

[RELY]
- 相关宏定义：CAUSE_USER_ECALL、CAUSE_LOAD_ACCESS、CAUSE_STORE_ACCESS 等异常码、PF_EXITING
- 可调用的已有函数：syscall()、print_trapframe()、panic()
- 模块约束：本实验由 C 线构造 trapframe 后直接跳 __trapret 启动用户进程，不走 ebreak 路径；panic() 会打印信息并关机。

[GUARANTEE]
必须修改的函数：void exception_handler(struct trapframe *tf)

[SPECIFICATION]
Case 1（CAUSE_USER_ECALL）：必须先执行 tf->epc += 4，再调用 syscall()，保证 sys_fork 复制出的子进程 trapframe 不会在返回后重复执行 ecall。
Case 2（用户态访存异常）：置 current->flags |= PF_EXITING 以终止当前用户进程，不触发内核 panic。
Case 3（内核态访存异常）：调用 panic() 终止系统。
````

#### 实现迭代过程

本模块经历了 2 次迭代，过程如下：

---

##### 第一次迭代：先只读对齐，再逐个文件实现

**遇到的问题：**

- 问题 1：手册提到启动第一个用户程序有两种做法，一种是人为触发 `ebreak` 异常，另一种是构造 `trapframe` 后直接跳到 `__trapret`。骨架里没有 `kernel_execve_ret`，如果直接让 AI 实现 `exception_handler`，它可能会顺手在 `CAUSE_BREAKPOINT` 里写一条系统调用路径，和 C 线的实现方式冲突。
- 问题 2：`pmm.h` 声明了 `print_pgdir()`，但 `pmm.c` 里没有实现。如果 `sys_pgdir` 直接调用它，链接会失败。
- 问题 3：A 线的三个文件写完时，B、C 两线的 `do_*` 还没有实现，完整链接必然失败，因此需要分清“自己的代码有错”和“依赖还没就绪”。

**问题解决策略：**

- 针对问题 1：第 1 步提示词只读不改，让 AI 先回答“A 线是否采用 `ebreak` 路径”。确认 C 线采用跳 `__trapret` 的方案后，在第 3 步的 `[RELY]` 和修改范围里明确写上“不走 `ebreak` 路径、不实现 `CAUSE_BREAKPOINT` 系统调用分支”。
- 针对问题 2：在第 4 步的 `[RELY]` 写明 `print_pgdir()` 未实现时 `sys_pgdir` 暂时返回 0，和原版 ucore 的行为一致。
- 针对问题 3：第 5 步的验收要求明确区分“三个目标文件编译通过”和“链接因 `do_*` 未定义而失败，属于预期”，并要求 AI 如实说明当时还不能做 QEMU/GDB 端到端测试。

**最终结果：**

- ✅ `trapentry.S`、`trap.c`、`syscall.c` 单独编译通过，没有越界修改 B、C 两线的代码
- ✅ `RESTORE_ALL` 中 `sstatus`、`sepc` 的偏移（256、264）和内核栈顶偏移（288）经 `objdump` 核对正确

---

##### 第二次迭代：三线联调与实机验证

**遇到的问题：**

- 问题 1：拉取 B、C 两线的提交后，用我的 GCC 13.2.0 编译报错 `unrecognized opcode 'fence.i', extension 'zifencei' required`。B 线在写时复制代码中加入了 `fence.i`，新版汇编器把它拆成独立的 `zifencei` 扩展，需要显式启用；B 线的 GCC 8.3.0 没有这个问题。
- 问题 2：需要确认 A 线依赖的硬件行为确实成立：`sepc` 指向 `ecall` 本身，`sret` 按 `SPP` 返回，返回 U 态时中断使能能恢复。

**问题解决策略：**

- 针对问题 1：在 `Makefile` 中先探测编译器是否接受 `-march=rv64imafdc_zicsr_zifencei`，接受才加上这个选项。这样新旧工具链都能构建，B 线的构建行为不变。
- 针对问题 2：用双重 GDB 逐步跟踪 QEMU 处理 `ecall` 和 `sret` 的源码，详见下文“分支任务”。实测 `helper_sret` 读到的 `sepc` 是 `0x800104`，即 `ecall` 地址加 4，说明 `exception_handler` 中的 `epc += 4` 生效了。

**最终结果：**

- ✅ `make qemu` 运行默认的 `exit` 用例，输出 `exit pass.` 和 `init check memory pass.`
- ✅ `make grade` 中与系统调用相关的 `hello`、`exit`、`yield`、`badarg`、`forktest`、`spin` 等用例全部通过（完整结果见第五节）
- ✅ 双重 GDB 实测的 `trapframe` 内容与 QEMU 内部的 `env` 完全一致

**关键改进点总结：**

1. 用“只读对齐”作为第 1 步，先确定跨线的约定（`ebreak` 还是跳 `__trapret`、`sscratch` 的含义），再让 AI 改代码，避免它按手册的另一种方案自作主张。
2. 在 `[SPECIFICATION]` 中写明“`epc += 4` 必须在 `syscall()` 之前”，并给出原因（`sys_fork` 会复制 `trapframe`），而不是只写“处理 `ecall`”。
3. 验收标准把“预期失败”写进提示词，AI 不会为了让链接通过而去补写其他线的 `do_*`。

---

### 功能模块：B 线——地址空间线

**负责人**　2412832-王雅枫（代码提交 `ac709da`、`051e2b1`）

#### 模块功能描述

| 所属模块 | 函数签名 | 在流程中的作用 |
| --- | --- | --- |
| 模块二 | `int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)` | 检查传入的程序名和 ELF 字节，处理旧地址空间，再启动装载。 |
| 模块二 | `static int load_icode(unsigned char *binary, size_t size)` | 建立新页表，映射 ELF 段和用户栈，为进入用户态准备 `trapframe`。 |
| 模块三 | `static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)` | 根据父进程的 `mm` 和 `CLONE_VM` 决定沿用启动页表、共享地址空间或创建独立地址空间。 |
| 模块三 | `int dup_mmap(struct mm_struct *to, struct mm_struct *from)` | 复制父进程各个 VMA 的边界和权限，并把每个区间交给 `copy_range()`。 |
| 模块三 | `int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)` | 在目标页表的相同虚拟地址处建立映射，按参数选择逐页复制或共享物理页。 |

**装载程序。** `do_execve()` 首先要判断参数在哪个地址空间里。内核线程第一次启动用户程序时，ELF 已在内核可访问的内存中。用户进程调用 `exec` 时，ELF 字节位于它自己的旧地址空间。因此在切换页表前要检查输入区间和实际页权限，并把要使用的字节复制到内核缓冲区。随后切回启动页表，解除当前进程对旧 `mm` 的引用。旧 `mm` 由最后一个持有者回收，新程序沿用当前进程的 PID。

`load_icode()` 读取 ELF 程序头，只装载 `PT_LOAD` 段。每个新物理页先清零，再复制文件覆盖的字节，这样一个页面同时含有文件数据和 BSS 时，BSS 也能保持为零。程序段按 ELF 标志配置读、写、执行权限，用户栈底部留一页保护页。装载完成后把 ELF 入口写入 `epc`，把 `USTACKTOP` 写入用户 `sp`，并清除 `SPP`。C 线的启动入口接过这份现场，由 A 线的异常返回代码恢复寄存器，执行 `sret` 进入 U 态。

**复制地址空间。** 普通 `fork()` 沿 `do_fork() → copy_mm() → dup_mmap() → copy_range()` 逐层处理。源 `mm` 在复制期间加锁。基础实现保留子进程 VMA 的地址范围和权限，将已映射的页复制到新物理页。Challenge 第 1 题在这条路径上把物理页的复制推迟到写入时。地址空洞和栈保护页继续保持未映射。遇到 `CLONE_VM` 时，共享的是同一个 `mm` 和根页表，此时只增加引用计数。父进程为内核线程且 `mm` 为空时，子进程沿用启动页表。

#### 最终提示词

我把两个模块的交付条件分别写进规格。装载阶段需要约定何时可以解除旧 `mm`、新 `trapframe` 应包含什么，以及装载中止后释放哪些资源。复制阶段需要区分三种创建方式，并分别说明物理页、VMA 和 `mm` 在失败时由谁回收。

提示词依次写明任务和修改范围、可复用的源码接口、成功后必须满足的状态，以及失败分支的处理顺序。以 `copy_mm()` 为例，`[RELY]` 给出 `alloc_proc()` 的初始状态和 `dup_mmap()` 的调用条件，`[SPECIFICATION]` 列出内核线程、`CLONE_VM` 和普通 `fork()` 的各自行为。各轮的完整提示词见 [prompt.md](./prompt.md) 中的 B 线。

#### 实现迭代过程

##### 第一次迭代：核对旧页表的回收范围

装载代码接上后，我重点检查了跨页表的 BSS 和中途分配失败时的清理。同一个中间页表目录下可能有多个 VMA 使用不同的末级页表。旧的 `exit_range()` 按本次遍历到的目录项推断整张中间目录是否为空，碰到范围外仍有效的子表时就可能错误释放。

我把回收条件改为先清理当前区间，再扫描整张中间目录。全部子表项都失效后才释放目录页。这条约束也用于后续的装载与复制回滚，避免回收一个区间时影响同一目录下的其他映射。

##### 第二次迭代：补齐复制成功后的失败路径

逐页复制的失败由 `copy_range()` 处理，包括当前映射失败时已经建出的空页表。若某个 VMA 复制失败，`dup_mmap()` 还要清理前面复制成功的区间，`copy_mm()` 再释放根页表和 `mm`。把这三层的责任分清后，可以沿着任一个分配失败点反推哪些资源已经交付、哪些需要撤销。

沿 `do_fork()` 的调用顺序检查时，还发现它会在 `copy_mm()` 成功后再次检查进程数量上限。此时子进程已经持有 `mm` 引用，所以在放弃登记时补了一次引用撤销。独立地址空间在引用归零时释放，共享路径则把父 `mm` 的引用数恢复到创建前的值。

---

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

#### 分支任务：双重 GDB 调试 `ecall` / `sret`

**负责人：** 2412737-罗元伟

##### 1. 调试环境与方法

本次调试用三个终端：

| 终端 | 运行 | 观察对象 |
|---|---|---|
| 终端 1 | QEMU 串口 | ucore 的输出 |
| 终端 2 | `make gdb`（`riscv64-unknown-elf-gdb`） | 被模拟的 RISC-V 软件：用户程序和 ucore 内核 |
| 终端 3 | 宿主机 x86-64 GDB | `qemu-system-riscv64` 进程本身，也就是“用软件实现的 CPU” |

QEMU 4.1.1 从源码编译，保留了调试符号，终端 3 因此能按源码行设置断点、打印 `CPURISCVState` 中的字段。手册的做法是先 `make debug`，再用 `sudo gdb -p` 附加到 QEMU。本机 `ptrace_scope = 1`，附加需要 `sudo`。重做截图时，我改为在终端 3 中用 `gdb --args qemu-system-riscv64 ... -gdb tcp::端口 -S` 由 GDB 直接启动 QEMU，并用 `-serial` 把串口接到终端 1。两种做法观察到的是同一个 QEMU 进程，区别只在于 GDB 是附加上去的还是作为父进程启动的。

`make debug` 默认用 1234 端口。本机 WSL 使用 mirrored 网络模式，这个端口被 Windows 上的进程占用。我把 `Makefile` 中的端口改为变量 `GDBPORT`（默认仍为 1234），本机统一改用 23456。

调试默认运行的 `exit` 用例。它的第一个系统调用来自 `cprintf`，即 `sys_putc`。核对的关键地址如下（通过 `objdump` 得到）：

| 地址 | 内容 |
|---|---|
| `0x800100` | 用户库 `syscall()` 中的 `ecall` |
| `0x800104` | `ecall` 的下一条指令 `sd a0,28(sp)`，也就是系统调用返回后的位置 |
| `0xffffffffc0200e9c` | `__alltraps`，即 `stvec` 的值 |
| `0xffffffffc0200f62` | `__trapret` 中的 `sret` |

##### 2. 在用户态 `ecall` 前停住

`make gdb` 只加载了内核的符号，看不到用户程序。用户程序是以二进制形式链接进内核镜像的，它自己的 ELF 文件还保留在 `obj/__user_exit.out`，用 `add-symbol-file` 加载后，就能在用户地址上设置断点。终端 3 先设好两个条件断点，再让终端 2 继续运行：

![终端 3：设置条件断点后由 GDB 启动 QEMU，首次命中 trans_ecall](./images/lab5-gdb-qemu-breakpoints.png)

断点要加条件，是因为内核自己调用 SBI（例如 `sbi_console_putchar`）用的也是 `ecall`，这同样会经过 `trans_ecall` 和 `riscv_cpu_do_interrupt`，并且 `exception_index` 同样是 8。条件 `pc_next < 0x80000000` 和 `priv == 0` 只放行用户态发起的那一次。

![终端 2：停在用户态 ecall 前，a0 = 30（SYS_putc），a1 = 'I'](./images/lab5-gdb-ecall-user.png)

停下来时，`a0 = 30` 是 `SYS_putc`，`a1 = 'I'` 是 `"I am the parent..."` 的第一个字符。在终端 2 中读取 `sepc` 等 CSR 会报 `remote failure reply '14'`，这是 QEMU 4.1.1 gdbstub 的限制。所以 CSR 的值改到终端 3 的 `env` 里看，或者等进入 `trap()` 后看 `trapframe`。

##### 3. QEMU 处理 `ecall` 的流程

QEMU 的 TCG 分两个阶段处理一条指令：先**翻译**成宿主机代码，再**执行**这段代码。

**翻译阶段：`trans_ecall`。** 调用链是 `tb_find → tb_gen_code → gen_intermediate_code → translator_loop → riscv_tr_translate_insn → decode_opc → decode_insn32(insn=115) → trans_ecall`。其中 115 即 `0x73`，是 `ecall` 的编码。`trans_ecall` 本身并不执行陷入，它调用 `generate_exception(ctx, RISCV_EXCP_U_ECALL)`，往翻译块里写入两件事：“把 `pc` 设为本条指令的地址”和“调用 `helper_raise_exception(8)`”；然后 `exit_tb` 结束这个翻译块。注释写的是 “always generates U-level ECALL, fixed in do_interrupt handler”：翻译时不管当前处于哪个特权级，一律记为 U_ECALL。

![终端 3：trans_ecall 的调用链，pc_next = 0x800100](./images/lab5-gdb-trans-ecall.png)

**执行阶段：`riscv_cpu_do_interrupt`。** 生成的代码运行时调用 `helper_raise_exception`，它进入 `riscv_raise_exception`，写入 `cs->exception_index = 8`，再由 `cpu_loop_exit_restore` 通过 `siglongjmp` 跳回 `cpu_exec` 的主循环，交给 `cpu_handle_exception`，最后调用 `cc->do_interrupt`，即 `riscv_cpu_do_interrupt`（`cpu_helper.c:503`）。这个函数做了四件事：

| 步骤 | 源码位置 | 实测值 | 含义 |
|---|---|---|---|
| ① 修正 cause | 第 545 行 `cause = ecall_cause_map[env->priv]` | `priv = 0`，`cause` 前后都是 8 | 按当前特权级查表；U 态得 8，S 态得 9 |
| ② 判断交给哪一级 | 第 552 行 `(deleg >> cause) & 1` | `medeleg = 0xb109`，第 8 位为 1、第 9 位为 0 | 用户 `ecall` 委托给 S 态，由 ucore 处理；内核的 SBI `ecall` 交给 M 态，由 OpenSBI 处理 |
| ③ 写 CSR，改 `mstatus` | 第 556–565 行 | `scause = 0x8`，`sepc = 0x800100`，`stval = 0`，`pc = stvec = 0xffffffffc0200e9c` | `SPIE ← SIE`，`SPP ← priv`，`SIE ← 0`；`sepc` 是 `ecall` 自身的地址 |
| ④ 切换特权级 | 第 566 行 `riscv_cpu_set_mode(env, PRV_S)` | `priv` 由 0 变为 1 | 进入 S 态 |

![终端 3：do_interrupt 中 cause 修正与委托判断](./images/lab5-gdb-do-interrupt-1.png)

![终端 3：do_interrupt 写入 scause、sepc、pc 后切到 S 态](./images/lab5-gdb-do-interrupt-2.png)

`mstatus`（S 态看到的 `sstatus` 是它的子集）在陷入前后的变化：

| 位 | 含义 | 陷入前 `0x8000000000046002` | 陷入后 `0x8000000000046020` |
|---|---|---|---|
| bit 1 `SIE` | S 态中断使能 | 1 | 0，关中断 |
| bit 5 `SPIE` | 陷入前的 `SIE` | 0 | 1，保存了原来的 `SIE` |
| bit 8 `SPP` | 陷入前的特权级 | 0 | 0，表示来自 U 态 |
| bit 18 `SUM` | S 态可访问用户页 | 1 | 1，由 ucore 设置 |

QEMU 处理完后，终端 2 停在 `trap()`。此时 `trapframe` 中的值是 `SAVE_ALL` 用 `csrr` 从 CSR 中读出保存的，和终端 3 看到的 `env` 完全一致：`status = 0x8000000000046020`，`epc = 0x800100`，`cause = 0x8`，`a0 = 0x1e`。

![终端 2：trap() 中 trapframe 的内容与 QEMU 内部状态一致](./images/lab5-gdb-trap-tf.png)

##### 4. QEMU 处理 `sret` 的流程

`sys_putc` 处理完后，控制流沿 `trap()` → `__trapret` → `RESTORE_ALL` → `sret` 返回。时钟中断返回 S 态时也会经过同一条 `sret`，而终端 2 读不到 `sstatus`，没法用 `SPP` 区分。`RESTORE_ALL` 的最后一步恢复 `sp`：返回 U 态时 `sp` 是用户栈地址（小于 `0x80000000`），返回 S 态时是内核栈地址。所以断点条件写成 `$sp < 0x80000000`。此时 `a0 = 0`，是 `sys_putc` 的返回值。在这里，按手册要求删掉了终端 3 中 `ecall` 相关的断点，换成 `sret` 相关的断点。

![终端 2：停在返回 U 态的 sret 前，sp 已恢复为用户栈](./images/lab5-gdb-sret-stop.png)

**翻译阶段：`trans_sret`。** `trans_sret`（`trans_privileged.inc.c:43`）先把 `pc` 设为当前指令地址，再生成 `gen_helper_sret(cpu_pc, cpu_env, cpu_pc)`，把 `helper_sret` 的返回值直接写进 `pc`，然后 `exit_tb`。翻译时 `pc_next = 0xffffffffc0200f62`，正是 `sret` 的地址。

![终端 3：trans_sret 翻译 sret 指令](./images/lab5-gdb-trans-sret.png)

**执行阶段：`helper_sret`（`op_helper.c:74`）。** 调用栈的上一层是 `code_gen_buffer`，也就是 TCG 生成的宿主机代码，说明此时已经进入执行阶段：

| 源码位置 | 实测值 | 含义 |
|---|---|---|
| 第 76 行 | `priv = 1` | `sret` 只能在 S 态及以上执行，否则抛非法指令异常 |
| 第 80 行 `retpc = env->sepc` | `sepc = 0x800104` | 返回地址；正是 `exception_handler` 中 `epc += 4` 的结果 |
| 第 85–86 行 | `TSR = 0` | `mstatus.TSR = 1` 时 S 态执行 `sret` 是非法的 |
| 第 91 行 `prev_priv = SPP` | `prev_priv = 0` | 从 `SPP` 取出要返回的特权级，即 U 态 |
| 第 92–97 行 | `mstatus` 由 `…46020` 变为 `…46002` | `SIE ← SPIE`（恢复为 1），`SPIE ← 0`，`SPP ← U` |
| 第 98 行 `riscv_cpu_set_mode` | `priv` 由 1 变为 0 | 回到 U 态 |
| 第 101 行 `return retpc` | `0x800104` | 由翻译阶段生成的代码写入 `pc` |

![终端 3：helper_sret 恢复特权级与中断使能，返回 0x800104](./images/lab5-gdb-helper-sret.png)

![终端 2：回到用户态 0x800104，a0 = 0](./images/lab5-gdb-back-to-user.png)

删除所有断点后继续运行，`exit` 用例正常结束：

![终端 1：调试结束后程序继续运行并通过](./images/lab5-gdb-serial.png)

##### 5. TCG Translation 与 Lab2 双重 GDB 调试的联系

QEMU 不是逐条解释执行客体指令的。TCG 以翻译块（TB）为单位，把一段 RISC-V 指令翻译成宿主机 x86-64 代码，放进 `code_gen_buffer` 缓存，以后再执行到这段代码时直接运行缓存中的结果。所以：

- `trans_*` 只在翻译时运行一次，`helper_*` 和 `riscv_cpu_do_interrupt` 每次执行都会运行。用脚本运行、不在客体中设置断点时，`helper_sret` 命中之前 `trans_sret` 没有命中，因为 `__trapret` 所在的翻译块在启动阶段就已经翻译并缓存了；而 `helper_sret` 每次都命中。重做截图时 `trans_sret` 命中了，原因是终端 2 在 `sret` 的地址上设置过断点。QEMU 的 gdbstub 插入或删除断点时，会调用 `breakpoint_invalidate()`（`exec.c:1051`），作废包含这个地址的翻译块，迫使它重新翻译。
- `ecall` 和 `sret` 会改变控制流和特权级，所以 `trans_ecall`、`trans_sret` 都调用 `exit_tb` 结束当前翻译块，不与后续的块链接（源码注释为 “no chaining”）。
- Lab2 的双重 GDB 调试跟踪的是 `get_physical_address` 的页表遍历，它发生在执行阶段访存的慢路径上，只有软件 TLB 未命中时才会进入。这和“翻译块命中缓存就不再进入 `trans_*`”是同一种思路：把昂贵的工作（翻译指令、遍历页表）的结果缓存起来，后面直接复用。两者也有交集：`riscv_cpu_set_mode` 中注释写着 “tlb_flush is unnecessary as mode is contained in mmu_idx”，QEMU 的软件 TLB 按 `mmu_idx` 分组，而 `mmu_idx` 包含特权级，所以 `ecall` 和 `sret` 切换特权级时不需要刷新 TLB。

##### 6. 调试中有趣的细节

1. **同一条 `ecall`，落到哪一层由委托位决定。** 用户程序的 `ecall` 和内核调用 SBI 的 `ecall` 在翻译阶段完全相同，都记为 U_ECALL。到了 `do_interrupt` 中才按特权级修正为 8 或 9，再按 `medeleg` 的对应位分别交给 ucore 或 OpenSBI。
2. **GDB 的单步跨过了整个系统调用。** 一开始我在 `ecall` 上执行 `si`，以为会停在 `__alltraps`，结果直接停在 `0x800104`，整个系统调用一次跑完了。在 `sret` 上执行 `si` 更离谱：程序停在了紧挨着 `sret` 的 `forkrets`，而那是之后 `fork` 出的子进程第一次运行时才会执行到的地方。原因是 RISC-V 版 GDB 用软件实现单步：在它预测的下一条指令（`pc + 4`）上放一个临时断点，而 `ecall` 和 `sret` 实际跳到了别处。所以最终流程改为在目的地址上设置断点，再执行 `c`。
3. **QEMU 4.1.1 中 `sret` 把 `SPIE` 置 0。** `helper_sret` 第 96 行写的是 `SPIE ← 0`，而特权级规范规定执行 `sret` 后 `SPIE` 置 1。这次实验中 `SPIE` 在下一次陷入时会被重新写入，所以不影响结果。
4. **`sepc` 不会自动加 4。** 实测 `do_interrupt` 写入的 `sepc` 是 `0x800100`，`helper_sret` 读到的是 `0x800104`，中间的差值完全来自内核 `exception_handler` 中的 `epc += 4`。硬件只负责记录“哪条指令陷入了”，跳过这条指令是软件的责任。
5. **防止时钟中断抢先进入 `trap()`。** 终端 3 的 GDB 让 QEMU 进程停下时，QEMU 并不知道自己被暂停了，虚拟时钟可能仍在随宿主机时间前进。恢复运行后，第一个进入 `trap()` 的有可能是时钟中断，而不是系统调用。所以终端 2 的断点写成 `b trap if tf->cause == 8`，只停在系统调用上。
6. **同一地址的指令可能被翻译多次。** 在一次运行中，`trans_ecall` 对同一个 `pc = 0x800100` 先后命中了两次，两次的翻译块缓冲区地址不同，说明前一个翻译块在执行前被作废并重新翻译了。之后我在 `tb_phys_invalidate` 上加断点复查，这个现象没有再出现，具体原因没有确认。

##### 7. 借助大模型解决的问题

我在调试中主要使用 Claude Code（Claude Opus 5.5），全部提问和回答的要点记录在 [prompt.md](./prompt.md) 的“分支任务”部分。几个关键的情景如下：

| 情景 | 我的思路 | 和大模型的交互 |
|---|---|---|
| `make debug` 报 `Failed to find an available port` | 以为是上一次的 QEMU 没有关掉 | 大模型先查了 WSL 内的监听端口，没有找到占用者，再用 Windows 的 `netstat` 找到 `services.exe` 占用着 1234。它进一步发现本机的 TCP 动态端口范围被改成了 1024–15000，WinNAT 每次开机都会从这个范围里随机保留端口段。在 mirrored 模式下，这些端口 WSL 里也绑不上，所以“每次被占的端口都不一样”。最后把端口做成 `GDBPORT` 变量，固定使用动态范围之外的 23456。 |
| `make debug` 没有任何输出，以为卡死了 | — | 大模型确认 QEMU 进程存在并且在监听端口，解释这是 `-S` 让 CPU 暂停、等待 GDB 连接的正常现象。 |
| 不知道“重点看这几件事”具体在哪里看 | 希望能对照源码行和变量看 | 我让大模型改进调试文档。它先用脚本跑了一遍双重调试，把每个观察点落实到“源码第几行、打什么命令、实测值是多少”。在这个过程中它也纠正了自己最初流程中的三处错误：在 `ecall`/`sret` 上用 `si`；在终端 2 里读 `sstatus`；以及误以为 `sret` 后 `SPIE ← 1`。 |
| 按旧流程走到一半，不想重跑 | 担心之前的断点会影响后面的步骤 | 大模型先让我用 `p cs->exception_index` 等命令确认停住的是哪一次陷入。发现那是无条件断点停到的其他陷入，就换成条件断点，再接着新流程往下做。 |
| `p/x ctx->base.pc_next` 报 `No symbol "ctx"` | 怀疑调试信息有问题 | 大模型解释 `ctx` 是 `trans_ecall` 的参数，当时停在 `riscv_cpu_do_interrupt`，那个函数里没有这个变量。 |
| 在 `trans_ecall` 处按 `c` 之后没有输入提示符 | — | 原因是之前执行 `delete` 时把 `do_interrupt` 的断点也删了，这次 `ecall` 已经执行过去。补上断点后抓下一次系统调用即可，按 `Ctrl+C` 可以随时拿回提示符。 |
| `Ctrl+A X` 退不出 QEMU | — | 当时终端 3 的 GDB 已退出，QEMU 仍在运行。大模型结束了 QEMU 进程，并说明了几种常见原因：按键顺序不对、VS Code 拦截了 `Ctrl+A`，或者 QEMU 被终端 3 暂停而无法响应键盘。 |

#### Challenge 第 1 题：写时复制

**负责人**　2412832-王雅枫

普通 `fork()` 仍为子进程建立独立的 `mm`、VMA 和根页表。复制时先让子页表引用同一批物理页，全部映射成功后，再清除父子可写用户页的 `PTE_W`，并用页表项的软件保留位 `PTE_COW` 标出原本允许写入的页。随后刷新 TLB，父进程下一次写入会重新检查权限。原本只读的代码和数据页可以共享，写保护保持有效。若子页表在准备阶段分配失败，清理子映射和引用即可，父页表的权限还没有被修改。

| 事件 | 页表状态与处理 |
| --- | --- |
| 普通 `fork()` 完成 | 父子用不同的 PTE 指向同一页，原可写页在两个 PTE 上都变为 `W=0, COW=1`。 |
| 已标记的页再次参与 `fork()` | 新子页表继承 COW 位，物理页引用计数增加。 |
| 某进程首次写入，物理页仍有多个引用 | 分配新页、复制 4 KiB，只更新写入者的 PTE 为 `W=1, COW=0`，并减少旧页引用。 |
| 某进程首次写入，物理页只剩一个引用 | 在原 PTE 上恢复写位并清除 COW 位，直接复用当前物理页。 |
| 写入只读页或空洞，或分配新页失败 | 保持原有映射，由用户访存异常路径结束当前进程。退出回收时，仅把引用归零的物理页交回 PMM。 |

用户写缺页通过 `cow_handle_store_fault()` 核对 VMA 写权限和 COW 位。处理成功后保留 `epc`，由 `sret` 回到原写指令重试。内核也可能写用户内存，例如 `waitpid()` 写回退出码，所以 `copy_to_user()` 会先检查并处理目标页，再写入数据。

用户态用例 [cow.c](../code/user/cow.c) 覆盖父进程写入、子进程写入、孙进程再次复制、`waitpid()` 写回隔离和最后一个引用上的写入。在 WSL 的 `code/` 目录可按下面的命令运行。

```bash
make build-cow
make qemu
```

运行时先看到 `kernel_execve: pid = 2, name = "cow".`，确认启动了 COW 用例。随后打印 `cow pass.`，说明父进程写入、子进程写入、再次 `fork()` 和内核写回退出码的隔离断言全部通过。最后打印 `all user-mode processes have quit.` 和 `init check memory pass.`，说明所有用户进程均已退出，退出后的空闲内存与运行前一致。

![COW 用例通过，退出后的内存回收检查通过](./images/lab5-cow.png)

用户态用例用变量的值检查隔离。为了观察复制的时机，还在临时 QEMU 副本中比较了页表项和物理页引用计数。父子刚完成 `fork()` 时，两个 PTE 指向同一物理页。写入分离后，两个 PTE 指向不同的物理页，原页内容保持原状。最后一个引用恢复写权限时，前后空闲页数相同。对只读页和未映射地址的写入申请会被拒绝，新页分配失败时原 PTE 和引用计数也保持有效。

加入 COW 后还用 `exit`、`forktest` 和 `badarg` 做了回归检查。对评分副本适配 QEMU 的结束方式和 Best-Fit 日志匹配后，13 个评分用例全部通过，结果为 `130/130`。

##### COW 的状态转换

下图把一个用户数据页（按物理页和引用计数）在 `fork()`、写入和退出时的状态变化画成状态机，对应上面的转换表：

```mermaid
stateDiagram-v2
    [*] --> 私有可写: 分配并映射, W=1, ref=1
    私有可写 --> 共享只读: fork(), W=0 且 COW=1, ref 增加
    共享只读 --> 共享只读: 再次 fork(), 继承 COW 位, ref 增加
    共享只读 --> 私有可写: 写入且 ref>1, 分配新页并复制, 旧页 ref 减少
    共享只读 --> 私有可写: 写入且 ref=1, 原地恢复 W, 清除 COW
    共享只读 --> 进程终止: 对只读页或空洞写入, 或新页分配失败
    私有可写 --> [*]: 进程退出, ref 减为 0 时交回 PMM
    共享只读 --> [*]: 进程退出, ref 减少, 为 0 时交回 PMM
```

##### Dirty COW 分析

手册要求参考 [dirtycow.ninja](https://dirtycow.ninja/)，说明 ucore 的 COW 能否出现同样的错误，以及对应的解决方案。下面的内容是对照源码（`vmm.c` 的 `cow_make_writable()`、`cow_handle_store_fault()`、`copy_to_user()`）做的分析。本次没有在 ucore 中复现这个漏洞，原因见后文第三点。

**1. Linux 上的 Dirty COW（CVE-2016-5195）是怎么发生的。** 攻击者把一个只读文件用 `MAP_PRIVATE` 映射进内存，再通过 `/proc/self/mem` 向这个映射写入。内核处理这次写入时，要把“写入”拆成几步：

1. 页表里没有可写的映射，触发缺页，内核做一次写时复制，得到进程私有的副本页；
2. 内核重新查找该地址对应的页，这次查找已经不再要求写权限，因为“COW 已经做完了”；
3. 向查到的页写入数据。

漏洞出在第 1 步和第 2 步之间：这两步之间没有任何东西把“已经拿到私有副本”这件事固定下来。另一个线程此时用 `madvise(MADV_DONTNEED)` 丢弃私有副本，第 2 步重新查找就退回到了页缓存里的原始文件页。因为查找时已不检查写权限，第 3 步就把数据写进了本该只读的原始文件页。

**2. Linux 的修复思路。** 补丁引入 `FOLL_COW` 标志，让“COW 已经完成”变成一个显式状态：重试查找时仍然要求页表项确实已经可写（或已经是被写过的私有副本），不再靠“去掉写要求”来绕过检查。核心是把“检查权限”和“使用结果”变成不可被打断的一个整体。

**3. 在 ucore 中，这几个必要条件各自是否成立。**

| Dirty COW 需要的条件 | ucore 中的情况 |
| --- | --- |
| 内核替用户代写数据的路径（相当于 `get_user_pages`） | 有：`copy_to_user()`，例如 `do_wait()` 通过它把退出码写回用户空间。 |
| 先 COW、再重新找页的两步结构 | 有：`copy_to_user()` 先对每个 COW 页调用 `cow_make_writable()`，再 `memcpy`。 |
| 另一个执行流能在两步之间丢弃私有副本 | 没有：ucore 没有 `madvise`、`munmap` 这类系统调用，不能在运行时撤销映射；当前是单核，陷入内核时硬件会关闭中断，内核代码只通过 `local_intr_restore()` 恢复进入前的状态，处理系统调用和缺页的过程不会被时钟中断抢占。 |
| 失败后退回到共享的原始页 | 没有：ucore 的用户页都是匿名页，没有“页缓存里的原始文件页”可退。 |

所以在当前 ucore 里，Dirty COW 的原始攻击链无法成立，这也是没有做复现的原因：要复现，需要先给 ucore 增加 `munmap` 或 `madvise` 一类的系统调用，让进程能在运行时丢弃映射，再加上抢占或多核。

**4. 当前实现是怎么避开同类错误的。**

- **整个序列放在同一个临界区里。** `cow_handle_store_fault()` 在 `lock_mm()` 之后才检查权限、读取页表项、判断引用计数、复制页，最后才 `unlock_mm()`。`copy_to_user()` 同样在持有 `mm_lock` 的情况下完成“检查每个页 → 必要时断开 COW → `memcpy`”。检查结果和使用结果之间没有放开锁的间隙。
- **每次使用前重新读取页表项。** `cow_make_writable()` 用最新的 `*ptep` 判断 `page_ref()`，而不是沿用更早取得的指针内容。
- **用引用计数决定是复制还是原地恢复。** 引用计数大于 1 才分配新页并复制；只有一个引用时才原地恢复写权限。这样不会出现共享页被一方直接写穿的情况。
- **失败时保持原映射。** 新页分配失败时返回错误，原页表项和引用计数不变，不会留下“半完成”的状态。

**5. 如果去掉保护，会出现什么错误。** 假设 `copy_to_user()` 不处理 COW、直接把退出码写进子进程的页，那个页此时仍与父进程共享，`waitpid()` 写回的数据会同时出现在两个进程里。`cow.c` 中“`waitpid()` 写回隔离”的断言就是为这种情况设计的，所以回归测试能发现这类错误。

**6. 这条分析对后续开发的提醒。** 一旦以后给 ucore 增加 `mmap`/`munmap`、抢占式调度或多核，“先检查权限、再使用结果”之间就可能被另一个执行流打断。到那时，检查与写入必须放在同一个持锁区间里，并且在最后一步写入前再确认页表项仍然满足要求。

#### Challenge 第 2 题：用户程序何时被预先加载

**负责人**　2412832-王雅枫

这里有两个时间点。在构建阶段，[Makefile](../code/Makefile) 先把用户程序编译成 ELF，再用 `--format=binary` 把这些 ELF 的字节嵌入内核。QEMU 将 `bin/ucore.img` 加载到客体物理内存时，嵌入的 ELF 随内核镜像一同进入内存。此时这些字节位于内核镜像中。

到第一个用户程序启动时，`user_main()` 才选取内嵌的 ELF，默认选 `exit`。它通过链接器生成的起始地址和大小符号，把这一段字节交给 `kernel_execve()`。`load_icode()` 然后按程序头创建用户页表、映射各个段并准备栈，程序才拥有自己的用户地址空间。

常见操作系统的 `exec` 会根据路径从文件系统取得可执行文件，将程序段映射到进程地址空间，文件页还可以按需调入。Lab5 把 ELF 直接嵌入内核，是为了在当前阶段先用固定的用户程序验证装载、系统调用和进程管理，省去依赖文件系统读取程序的步骤。

---

## 五、测试与验证

三位成员各自在自己的环境中验证，使用的编译器版本不同（GCC 8.3.0、13.2.0、15.1.0），因此下面按环境分别记录。较新的 GCC（13.2.0、15.1.0）会把 `divzero` 中的除零表达式优化掉，导致这一项扣分；在 `Makefile` 中为用户程序加上 `-fnon-call-exceptions` 后，A 线用 GCC 13.2.0 复验也得到 `130/130`，13 个用例全部通过。

### 测试结果

| 检查 | 实测结果 |
| --- | --- |
| `hello`、默认 `exit`、`yield`、`badarg`、`spin` | 通过，覆盖用户态启动、退出回收、让出 CPU、非法等待参数和终止自旋进程 |
| `waitkill` | 首次运行在 12 秒截止时只打印 `kill parent ok.`；延长运行窗口后约 12.2 秒通过，依次输出 `kill parent ok.`、`kill child1 ok.` 和内存检查通过消息 |
| `forktest`、`forktree`（内存检查修正后） | 分别覆盖 32 个孩子和 31 个树节点，全部回收，并打印 `init check memory pass.` |
| 完整 `make grade`（C 线，GCC 15.1.0） | 适配副本由 `116/130` 提升到 `123/130`，13 个用例中 12 个通过 |
| 完整 `make grade`（B 线，GCC 8.3.0，加入 COW 并修正评分脚本后） | `130/130`，13 个用例全部通过 |
| 完整 `make grade`（A 线复验，GCC 13.2.0，修复前） | `123/130`，只有 `divzero` 未通过 |
| 完整 `make grade`（A 线复验，GCC 13.2.0，用户程序加 `-fnon-call-exceptions` 后，仓库当前代码） | `130/130`，13 个用例全部通过 |
| 默认 `exit` 用例下的双重 GDB 调试 | 用户态 `ecall` → S 态 `trap()` → `sret` 回到 `0x800104` 的完整往返均与预期一致，详见第四节“分支任务” |

**测试截图：**

默认 `exit` 用例的 `make qemu` 输出：

![make qemu：exit 用例通过，内存检查通过](./images/lab5-qemu.png)

B 线环境（GCC 8.3.0）下的 `make grade`：

![make grade：130/130](./images/lab5-grade.png)

A 线环境（GCC 13.2.0）下复验的 `make grade`，修复前：

![make grade：123/130，仅 divzero 未通过](./images/lab5-grade-gcc13.png)

同一环境下，为用户程序加上 `-fnon-call-exceptions` 后重新评分：

![make grade：130/130，divzero 通过](./images/lab5-grade-gcc13-fixed.png)

双重 GDB 调试的截图见第四节“分支任务：双重 GDB 调试 `ecall` / `sret`”。

### `divzero` 扣分的原因与修复

`divzero` 用 C 表达式 `1 / zero` 测试除零，`zero` 是值为 0 的全局变量。RISC-V 的整数除法遇到除数为 0 时不会产生异常，而是返回全 1，也就是 `-1`，所以评分脚本期望输出 `value is -1.`。

三条线用三个版本的编译器构建同一份代码，`divzero` 的结果分成两种：B 线用 GCC 8.3.0 构建时通过；C 线用 GCC 15.1.0、A 线用 GCC 13.2.0 构建时都只在这一项扣 7 分，其余 12 个用例全部通过，串口实际输出 `value is 0.`。查看 GCC 13.2.0 生成的 `obj/user/divzero.asm`，`main` 中没有任何除法指令，只有下面这段比较和分支：

```asm
lw      a4,-1344(a4)    # a4 = zero
addiw   a5,a4,1         # a5 = zero + 1
sltiu   a5,a5,3         # (unsigned)(zero + 1) < 3 ?
sext.w  a1,a4           # 是：结果取 zero
bnez    a5,80055c
li      a1,0            # 否：结果取 0
```

C 标准规定除以 0 是未定义行为，新版 GCC 便假设除数不为 0，把整数 `1 / x` 化简成“`x` 为 `1` 或 `-1` 时结果是 `x`，否则是 `0`”。`zero` 等于 0 时落在“结果取 `zero`”这一支，于是打印 `0`，根本没有执行到 `div` 指令。这说明扣分来自测试程序的编译结果，而非内核代码：用例结束后用户进程仍被正常回收，也打印了 `init check memory pass.`。

修复方法是在 `code/Makefile` 中只为用户程序（`UCFLAGS`）加上 `-fnon-call-exceptions`。这个选项让 GCC 把可能陷入的指令（包括除法）当作可能抛出异常，从而不再做上述化简。加上后，`divzero.c` 的编译结果中重新出现了 `divw` 指令，串口输出 `value is -1.`，完整 `make grade` 为 `130/130`。之所以不改 `user/divzero.c`（例如把 `zero` 声明为 `volatile`），是为了不改动课程提供的测试程序；选项只作用于用户程序，内核的编译选项不变，GCC 8.3.0 同样支持这个选项，不影响旧版工具链。

### 环境适配说明

原样构建时遇到下面几个与 C 线代码无关的环境问题。为了运行 C 线用例，C 线只在临时副本中处理，均未提交：

| 现象 | 临时处理 |
|---|---|
| 已有的 `kmalloc.c` 指针类型转换在 GCC 15.1.0 下报错 | 沿用 Lab4 的 GCC 兼容选项 |
| OpenSBI 加载内核入口不匹配 | 用 `-kernel bin/ucore.img` 加载内核 |
| 开启 Sv39 后低地址取指失败 | 补一个跳到高地址后撤销的过渡映射 |
| QEMU 对非叶页表项的检查不通过 | 清除非叶页表项的 `PTE_U`，同步其自检 |
| 评分脚本的 QEMU 停止方式、Best-Fit 名称匹配不一致 | 在临时副本中适配 |

A 线用 GCC 13.2.0 复验时，遇到下面三个问题，处理已提交到仓库：

| 现象 | 处理 |
|---|---|
| `vmm.c` 中的 `fence.i` 报 `extension 'zifencei' required` | `Makefile` 先探测编译器是否接受 `-march=rv64imafdc_zicsr_zifencei`，接受才加上；旧版工具链探测失败时不加，行为不变 |
| `make debug` 的 1234 端口被 Windows 进程占用（WSL mirrored 网络） | `Makefile` 增加 `GDBPORT ?= 1234`，`debug`、`gdb` 两个目标都使用它，可用 `make debug GDBPORT=23456` 或环境变量覆盖 |
| `divzero` 输出 `value is 0.`，`make grade` 为 `123/130`（GCC 13.2.0 把 `1 / zero` 化简掉，不生成除法指令） | `Makefile` 中为用户程序的 `UCFLAGS` 加上 `-fnon-call-exceptions`，重新评分为 `130/130`，详见上文 |

---

## 六、实验总结与收获

### 对操作系统的理解

1. **重要知识点与 OS 原理的对应**

   | 本实验的知识点 | OS 原理中的对应 | 含义、关系与差异 |
   |---|---|---|
   | `ecall` / `sret` 与 `sstatus` 的 `SPP`、`SPIE`、`SIE` | 特权级、陷入与返回 | 原理讲“用户态通过陷入进入内核，内核用特权指令返回”；实验中这一过程完全由几个状态位保存和恢复：陷入时硬件记下来源特权级（`SPP`）和原中断使能（`SPIE`），并关中断；`sret` 按这两位恢复。ucore 第一次进入 U 态，就是人为构造 `SPP = 0` 的现场，再执行 `sret` |
   | `sscratch` 换栈与 `trapframe` | 用户栈与内核栈分离、现场保护 | 原理只说每个进程有内核栈；实验中由软件约定 `sscratch` 在 U 态保存内核栈顶、在 S 态为 0，一条 `csrrw` 既完成换栈，又判断出陷入来自哪个特权级 |
   | `medeleg` 异常委托 | 中断/异常的分级处理 | 原理一般只区分用户态和内核态；RISC-V 还有 M 态，同一条 `ecall` 由委托位决定交给 S 态的 ucore 还是 M 态的 OpenSBI，本实验中两种情况同时存在 |
   | 系统调用号、分发表与 `user_mem_check` | 系统调用接口与参数检查 | 原理强调内核不能信任用户传入的参数；实验中调用号要做越界检查，用户指针要核对是否落在有相应权限的 VMA 中，否则返回 `-E_INVAL`，而不是 `panic` |
   | `PROC_RUNNABLE`、`PROC_SLEEPING`、`PROC_ZOMBIE` | 进程的就绪、阻塞、终止状态 | 原理上的状态模型在实验里由具体的状态位实现；实验把“终止”拆成僵尸态，退出码保存到父进程回收为止，退出者因此可以先离开自己的内核栈 |
   | `do_exit` / `do_wait`、孤儿转挂 `initproc` | 进程终止与父子同步 | 原理只说父进程可以等待子进程；实验要求退出与回收严格配对，并保证不留下无人管理的进程 |
   | 关中断临界区（`local_intr_save`） | 临界区与互斥 | 单核下关中断即可保证“查找孩子”和“登记睡眠”不被打断，避免漏掉唤醒；多核需要锁，这是与原理的差别 |
   | `context` 与 `trapframe` | 进程上下文 | `context` 供 `switch_to()` 恢复内核调用路径，`trapframe` 供 `sret` 恢复被中断的用户现场，两者分工不同 |
   | `fork` 与首次 `exec` | 进程创建与映像替换 | 普通 `fork()` 保留父子的虚拟地址布局，写时复制保证各自修改互不影响。首次 `exec` 沿用当前进程的 PID，同一进程从新入口执行。 |
   | VMA 与 PTE | 虚拟区间管理和分页映射 | VMA 描述地址范围及允许的访问，PTE 记录某个虚拟页当前映射到哪个物理页。复制 VMA 保留地址空间的布局，复制有效 PTE 对应的页才保留进程已经拥有的数据。 |
   | `mm_count` 与页引用计数 | 共享资源的生命周期 | `mm_count` 记录持有同一地址空间的进程数，用户数据页的引用计数记录对应物理页被映射的次数。回收时要分别判断哪一个地址空间可以销毁、哪一页可以交回分配器。 |

2. **OS 原理中很重要、但本实验中没有对应上的知识点**
   - 按需调页：页面在被访问触发缺页异常时才调入内存，下个实验才涉及。
   - 多核调度与同步：本实验为单核，没有进程在不同 CPU 之间迁移，也不需要自旋锁。
   - 文件描述符的继承：`fork` 时子进程继承父进程打开的文件，本实验尚无文件系统。
   - 信号机制：真实系统在返回用户态前递送信号。本实验只在 `trap()` 返回前检查 `PF_EXITING` 和 `need_resched`，没有通用的信号递送和用户态信号处理函数。
   - 快速系统调用与 vDSO：真实系统会把 `getpid`、取时间这类调用放到用户态完成，避免陷入的开销。本实验的每个系统调用都要完整走一遍 `ecall`、`trap`、`sret`。

### AI 协作开发的经验

1. **先只读对齐约定与旧代码，再让 AI 写实现。** 动工前先用只读提示词确认跨线接口（例如走 `__trapret` 而非 `ebreak`、`sscratch` 约定）并写进 `[RELY]`，同时让 AI 提前核对旧代码隐患（如 `exit_range()` 误删共享中间页表），能大幅减少返工和越界修改。
2. **把失败后的回滚状态写进 `[SPECIFICATION]`。** 相比只要求“返回错误码”，明确写出失败时页表、VMA 和引用计数必须恢复的原状，AI 生成的多层资源清理逻辑更不容易漏释放。
3. **先插桩定位，再用反向验证和故障注入验收。** 遇到 `init_main` 内存检查报错时先保留断言、插桩查明 SLOB 空闲块原因再修正；验收时不仅看正常用例通过，还通过故意泄漏或制造分配失败点来确认检查与回收路径真正有效。
4. **流程以实测为准，环境适配与主代码隔离。** 调试步骤和环境报错都要实际跑通并定位根因（如双重 GDB 流程修正、端口占用排查），临时工具链/模拟器适配留在副本中，保证提交到仓库的代码干净。

---
