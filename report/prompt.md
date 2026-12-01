# Lab5 提示词记录

## A 线——特权级边界线：用户态系统调用与返回（2412737）

本节负责的文件为 `kern/trap/trapentry.S`、`kern/trap/trap.c`、`kern/syscall/syscall.c`。以下按四段式规范化提示词模板拆分为 5 个递增步骤，逐步指引 AI 完成上下文对齐、单文件实现与编译验收。

### 第 1 步：只读对齐上下文与边界（暂不修改代码）

```text
[PROMPT]
任务：只读分析 lab5 的 A 线任务范围、trapframe 布局、sscratch 换栈约定以及与 B/C 线的接口边界。
功能目标：在动手改代码前，先确认特权级切换与系统调用的上下文前提，避免 AI 越界修改或过度扩展无关知识。
修改范围：不修改任何源码文件。
操作要求：仅读取指定文件并针对下列问题作答；严格只答所问，不要展开完整流程。
验收方式：逐条回答清楚下列问题，并给出对应的源码位置依据。

[RELY]
依据当前工程中的真实定义：
- docs/lab5-workflow.md（A/B/C 三线分工与接口约定）
- kern/trap/trapentry.S（SAVE_ALL、__alltraps、__trapret）
- kern/trap/trap.c、kern/trap/trap.h（struct trapframe）
- kern/process/proc.c（init_main、user_main 状态确认）

[GUARANTEE]
本步不生成或修改代码，仅输出以下问题的核对结论：
1. struct trapframe 的 36 个槽如何分配，sp 与内核栈顶的关系是什么？
2. 用户态为什么会有内核栈顶，SAVE_ALL 的 csrrw s0, sscratch, x0 如何与 RESTORE_ALL 配合？
3. init_main、user_main、do_fork、do_* 分别属于哪条线，A 线是否采用 ebreak 路径？

[SPECIFICATION]
约束：
- 只根据当前仓库真实代码作答，未实现的函数如实说明尚未实现。
- 每条回答控制在核心因果关系内，不额外铺陈 B/C 线的实现细节。
```

### 第 2 步：实现 `trapentry.S` 的 `RESTORE_ALL` 双向返回与中文注释

```text
[PROMPT]
任务：在 code/kern/trap/trapentry.S 中完成 lab5 的 RESTORE_ALL 双向返回，并补充中文注释。
功能目标：使 __trapret 既能返回内核态，也能正确返回用户态，并在返回用户态前把内核栈顶写入 sscratch。
修改范围：仅修改 code/kern/trap/trapentry.S；将 A 线的 lab5 function1 YOUR CODE 替换为 lab5 function1 2412737；保留其他已有学号标记与 SAVE_ALL 原有逻辑。
操作要求：修改实际文件，用中文解释 sscratch 约定、36 槽布局与 SPP 分支方向。
验收方式：使用 riscv64-unknown-elf-gcc（含 -march=rv64imac_zicsr）汇编并 objdump 检查，确认 sstatus/sepc 偏移为 256/264、内核栈顶偏移为 288；若后续仅调整注释，需验证机器码完全一致。

[RELY]
依据当前工程中的真实定义：
- 相关宏定义：SSTATUS_SPP、REGBYTES
- 相关数据结构：struct trapframe（36 个槽，槽 2 为原 sp，槽 32~35 为 sstatus、sepc、stval、scause）
- 模块约束：SAVE_ALL 进入内核时已将 sscratch 清零，且此时 sp 始终指向内核栈上的 trapframe。

[GUARANTEE]
必须修改的宏：
.macro RESTORE_ALL

[SPECIFICATION]
函数：RESTORE_ALL

Pre-Condition（前置条件）：
- sp 指向位于内核栈顶的 trapframe。

Post-Condition（后置条件）：
- 通用寄存器、sstatus、sepc 被恢复；sscratch 按返回目标特权级保持正确约定。

Case 1（SPP=0，返回用户态）：
- bnez s0, _restore_context 不跳转，顺序执行 _save_kernel_sp，把 sp + 36*REGBYTES（内核栈顶）写入 sscratch。

Case 2（SPP=1，返回内核态）：
- bnez s0, _restore_context 跳转至 _restore_context，不修改 sscratch（保持 SAVE_ALL 清零后的 0）。
```

### 第 3 步：实现 `trap.c` 的 `exception_handler` 与中文注释

```text
[PROMPT]
任务：在 code/kern/trap/trap.c 中完成 exception_handler 对用户态系统调用与访存异常的处理，并为 trap() 相关部分补充中文注释。
功能目标：捕获用户态 ecall 并转交 syscall()；区分用户态与内核态访存异常的处理策略。
修改范围：仅修改 code/kern/trap/trap.c；将 A 线的 lab5 function1 YOUR CODE 替换为 lab5 function1 2412737；不修改 proc.c 等其他文件，也不实现 CAUSE_BREAKPOINT（ebreak）路径。
操作要求：修改实际文件；对 trap_dispatch 与 trap() 中和 A 线相关的状态检查（current->tf、in_kernel、PF_EXITING、need_resched）补充中文注释。
验收方式：确认 epc 前移位置在 syscall() 之前，编译 trap.c 无新增警告或错误。

[RELY]
依据当前工程中的真实定义：
- 相关宏定义：CAUSE_USER_ECALL、CAUSE_LOAD_ACCESS、CAUSE_STORE_ACCESS 等异常码、PF_EXITING
- 可调用的已有函数：syscall()、print_trapframe()、panic()
- 相关全局变量：current
- 模块约束：本实验由 C 线构造 trapframe 后直接跳 __trapret 启动用户进程，不走 ebreak 路径；panic() 会打印信息并关机，不会跳过继续执行。

[GUARANTEE]
必须修改的函数：
void exception_handler(struct trapframe *tf)

[SPECIFICATION]
函数：exception_handler

Case 1（CAUSE_USER_ECALL）：
- 必须先执行 tf->epc += 4，再调用 syscall()，保证 sys_fork 复制出的子进程 trapframe 不会在返回后重复执行 ecall。

Case 2（用户态访存异常）：
- 置 current->flags |= PF_EXITING 以终止当前用户进程，不触发内核 panic。

Case 3（内核态访存异常）：
- 调用 panic() 终止系统。
```

### 第 4 步：实现 `syscall.c` 的 `syscall()` 分发与 `sys_*` 处理函数

```text
[PROMPT]
任务：在 code/kern/syscall/syscall.c 中实现 syscall() 分发表与各 sys_* 系统调用入口函数。
功能目标：从 trapframe 中按 RISC-V 约定读取调用号和参数，完成用户指针合法性检查后转发至对应的 do_* 内核函数，并将返回值写回 a0。
修改范围：仅修改 code/kern/syscall/syscall.c；将 A 线的 lab5 function1 YOUR CODE 替换为 lab5 function1 2412737；不实现 do_* 系列函数，不修改 pmm.c、vmm.c、proc.c。
操作要求：修改实际文件；解释 static int (*syscalls[])(uint64_t arg[]) 的初始化方式以及各 sys_* 与 B/C 线 do_* 的分工。
验收方式：编译 syscall.c 无新增警告或错误；核对参数寄存器顺序与错误码返回路径。

[RELY]
依据当前工程中的真实定义：
- 相关宏定义：SYS_exit、SYS_fork、SYS_wait、SYS_exec、SYS_yield、SYS_kill、SYS_getpid、SYS_putc、SYS_pgdir、E_INVAL
- 可调用的已有函数：do_exit、do_fork、do_wait、do_execve、do_yield、do_kill、user_mem_check、cputchar、print_trapframe
- 相关全局变量：current
- 模块约束：a0 为调用号，a1~a5 为参数，返回值写回 tf->gpr.a0；pmm.c 尚未实现 print_pgdir() 时 sys_pgdir 暂返回 0。

[GUARANTEE]
必须实现或修改的函数：
void syscall(void)
static int sys_exit(uint64_t arg[])
static int sys_fork(uint64_t arg[])
static int sys_wait(uint64_t arg[])
static int sys_exec(uint64_t arg[])
static int sys_yield(uint64_t arg[])
static int sys_kill(uint64_t arg[])
static int sys_getpid(uint64_t arg[])
static int sys_putc(uint64_t arg[])
static int sys_pgdir(uint64_t arg[])

辅助函数要求：允许在 syscall.c 内新增 static 辅助函数用于检查用户态指针。

[SPECIFICATION]
函数：syscall

Pre-Condition（前置条件）：
- current 与 current->tf 非空。

Post-Condition（后置条件）：
- 合法调用号：通过函数指针数组 syscalls[] 分发调用，并将返回值写入 tf->gpr.a0。
- 非法调用号（负数、越界或表项为 NULL）：打印现场并返回 -E_INVAL，不触发 panic。

函数：sys_wait、sys_exec

Requirements（指针与状态约束）：
- sys_wait 的 store 指针必须经 user_mem_check 检查可写，因为内核需写入子进程退出码；不合法返回 -E_INVAL。
- sys_exec 的 name 与 binary 指针必须经 user_mem_check 检查可读；不合法返回 -E_INVAL。
- sys_yield 仅通过 do_yield 置位 need_resched，由 trap() 返回前调度；sys_kill 通过 do_kill 置位 PF_EXITING，目标进程在下次经 trap() 返回用户态（含时钟中断）时退出。
```

### 第 5 步：范围复核、编译验收与调试前置确认

```text
[PROMPT]
任务：对第 2~4 步的改动执行编译与边界复核，并确认当前阶段是否具备 QEMU/GDB 运行条件。
功能目标：确保 A 线三个文件独立编译通过且未越界改动 B/C 线代码，避免在依赖未就绪时强行运行或虚构调试结果。
修改范围：不新增功能代码；仅运行检查命令并如实报告结果。
操作要求：检查 git 状态、学号标记替换情况，并执行编译。
验收方式：提供实际命令输出，明确区分“已编译通过”与“因 B/C 线未实现而预期失败的链接阶段”。

[RELY]
依据当前工程中的真实定义：
- 编译命令：make clean && make
- 分工约束：B 线与 C 线的 do_exit、do_wait、do_execve、do_yield、do_kill 等尚未实现。

[GUARANTEE]
输出以下四项核对结果：
1. git diff / git status 确认仅改动 A 线负责的三个文件（如存在非本会话改动需如实指出）。
2. grep 确认 A 线三处 lab5 function1 2412737 标记已替换，B/C 线的 YOUR CODE 未被误改。
3. make clean && make 的真实编译与链接结果（三个目标文件编译通过，链接因 do_* 未定义失败属预期）。
4. 明确当前尚不能进行 QEMU / GDB 端到端测试（需等 B、C 完成并达到 M1 里程碑），仅可准备后续 GDB 观察命令与对照清单。
```

### 分支任务：双重 GDB 调试（实操中的提问与简答）

工具：Claude Code（Claude Opus 5.5）。这一部分是 B、C 两线合入后，我实际操作双重 GDB 时提出的问题，按时间顺序记录，回答只保留要点。

**1. 问：pull 队友的工作，并告诉我我的工作是否还有别的依赖。**

答：`lab5` 已快进到 `0aafbe2`，B、C 两线的代码都已合入，gdb 分支任务需要的 `obj/__user_exit.out` 能生成，用户程序也能进入 U 态。QEMU 4.1.1 是带调试符号编译的，可以做双重 GDB。新出现的阻碍是：B 线的 COW 代码用了 `fence.i`，本机 GCC 13.2 需要加 `-march=..._zicsr_zifencei` 才能编译通过。另外，B 线在 `exception_handler` 中加了 COW 分支，需要复核，`ecall` 分支没有受影响。

**2. 问：调试流程是什么？**

答：用三个终端。终端 1 运行 `make debug`；终端 2 运行 `make gdb`，执行 `add-symbol-file obj/__user_exit.out` 后在用户态 `syscall` 的 `ecall` 处设断点；终端 3 用 GDB 附加 QEMU，在 `trans_ecall`、`riscv_cpu_do_interrupt` 处设断点。`ecall` 观察完后删掉这些断点，再让 ucore 停在 `__trapret` 的 `sret`，改在 `trans_sret`、`helper_sret` 处设断点。（后面实测发现，这一版流程里的 `si` 和读取 `sstatus` 都行不通，见第 8 问。）

**3. 问：`make debug` 出错：`-s: Failed to find an available port: Address already in use`。**

答：WSL 中没有程序占用 1234。用 Windows 的 `netstat` 查到，是 `services.exe` 在监听 1234。本机 WSL 使用 `networkingMode=mirrored`，和 Windows 共用端口。可以改用别的端口启动 QEMU（`-gdb tcp::1235 -S`），`make gdb` 也连到同一个端口。

**4. 问：如果以后演示时遇到端口占用怎么办，每次都改吗？**

答：不用每次都改。在 `Makefile` 中把端口改成变量 `GDBPORT ?= 1234`，`debug` 和 `gdb` 两个目标都用它。临时换端口时写 `make debug GDBPORT=xxxx`，也可以在 `~/.zshrc` 里 `export GDBPORT=xxxx`，一劳永逸。

**5. 问：哪些端口被占用每次都不一样，如何释放、查看？**

答：本机的 TCP 动态端口范围被改成了 1024–15000，Hyper-V/WinNAT 每次开机都会从这个范围里随机保留几段 100 个的端口。查看已保留的范围：`netsh interface ipv4 show excludedportrange protocol=tcp`；最可靠的检查方法是直接试绑一下端口。解决办法有两种：方案 A，改用动态范围之外的端口（如 23456）；方案 B，用管理员权限把动态端口范围恢复为默认的 49152 起，然后重启。

**6. 问：用方案 A，帮我加进 zshrc。**

答：已在 `~/.zshrc` 中加入 `export GDBPORT=23456`。新开的终端里，`make debug` 和 `make gdb` 都会使用 23456。

**7. 问：`make debug` 卡死。**

答：没有卡死。QEMU 已经在监听端口，`-S` 让 CPU 上电即暂停，所以连 OpenSBI 的信息都不会打印。去终端 2 执行 `make gdb` 并 `c` 之后才会有输出。退出 QEMU 时，先按 `Ctrl+A`，松开后再按 `X`。

**8. 问：改进调试文档，我不知道“重点看这几件事”具体要在哪里看。**

答：用脚本把双重调试实际跑了一遍，把每件事落实到源码行、命令和实测值。例如，第 545 行看 `cause`，第 552/555 行看 `deleg = 0xb109`，第 566 行看 `scause`、`sepc`、`pc`、`mstatus`，执行 `n` 后看 `priv` 由 0 变为 1；`helper_sret` 中看 `sepc = 0x800104`、`prev_priv = 0`。同时纠正了旧流程中的错误：
- 在 `ecall`/`sret` 上 `si` 会跨过整个系统调用，因为 GDB 用 `pc + 4` 处的临时断点模拟单步。改为在目标地址上设断点后再 `c`。
- 终端 2 读不到 CSR（报 `remote failure reply '14'`）。改看 `trap()` 中的 `tf`，或者终端 3 中的 `env`。
- 内核调用 SBI 的 `ecall` 也会命中 QEMU 断点，因此断点要加条件 `priv == 0`。
- QEMU 4.1.1 的 `helper_sret` 把 `SPIE` 置 0，不是 1。

**9. 问：我已经按之前的步骤到了终端 3 看寄存器的地方，不想重新跑一遍，现在跟着新流程怎么做？**

答：先用 `p cs->exception_index`、`p ((RISCVCPU *)cs)->env.priv`、`p/x ((RISCVCPU *)cs)->env.pc` 确认停住的是用户态那次 `ecall`（8、0、`0x800100`）。如果不是，就 `delete`，换成条件断点，然后 `c`。之后按新流程用 `tbreak` 跳到第 545/555/566 行查看。看完 `delete`、`c`，再在终端 2 用 `b trap if tf->cause == 8` 抓下一次系统调用，核对 `tf`。

**10. 问：（终端 3 换成条件断点并 `c` 之后）现在没有 GDB 输入框。**

答：正常现象。`c` 之后，GDB 要等断点命中才会把提示符交还给你，想立刻拿回提示符就按 `Ctrl+C`。如果终端 2 已经停在 `0x800104`，说明这次 `ecall` 已经过去了，在终端 2 设 `b *0x800100` 抓下一次即可。

**11. 问：`p/x ctx->base.pc_next` 报 `No symbol "ctx" in current context`，正常吗？**

答：正常。`ctx` 是 `trans_ecall` 的参数，你现在停在 `riscv_cpu_do_interrupt`，这个函数里没有它。`trans_ecall` 的断点之前已被 `delete` 删掉，这一轮直接看执行阶段即可。

**12. 问：文档 4.2 节在 `trans_ecall` 执行观察命令后按 `c`，就无法输入后续指令了，后面的第二站该做什么？**

答：正常情况下，按 `c` 后会马上停在 `riscv_cpu_do_interrupt`。一直不停，说明这个断点已经不存在了。按 `Ctrl+C`，用 `info breakpoints` 查看，补上两个条件断点，再在终端 2 抓下一次系统调用。文档 4.2 节末尾也补上了这条说明。

**13. 问：VS Code 拆分终端我要竖着拆，默认永远横向。**

答：VS Code 没有单独设置拆分方向的选项。终端面板在底部时，拆分出的终端左右并排；把面板移到右侧（`workbench.panel.defaultLocation: "right"`）后，拆分出的终端上下排列。也可以把终端开在编辑器区域，自由拖放位置。

**14. 问：`make debug` 退不出去。**

答：当时终端 3 的 GDB 已经退出，QEMU 还在运行，直接结束 QEMU 进程即可。`Ctrl+A X` 无效的常见原因有：三个键同时按下；VS Code 拦截了 `Ctrl+A`；QEMU 正被终端 3 的 GDB 暂停，无法响应键盘。任何时候都可以用 `pkill -f qemu-system-riscv64` 结束 QEMU。

### 评分复验：`divzero`（实操中的提问与简答）

工具：Claude Code（Claude Opus 5.5）。这是 B 线加入 COW、三线代码都合入后，我用 GCC 13.2.0 复验 `make grade` 时的两次提问。

**1. 问：我们的 lab5 样例是否能全部通过？**

答：先把本地 `lab5` 快进到远端最新提交，再在 `code/` 下运行 `make grade`，得分 `123/130`，只有 `divzero` 失败：期望 `value is -1.`，实际输出 `value is 0.`。查看 `obj/user/divzero.asm`，`main` 中没有除法指令，只有 `addiw`、`sltiu` 和分支，说明 GCC 13.2.0 在 `-O2` 下把除零当作未定义行为，将 `1 / zero` 化简成条件选择。内核后续的进程回收和内存检查都正常，扣分与内核代码无关。用同样的参数单独编译 `divzero.c` 比较后发现，加上 `-fnon-call-exceptions` 会重新生成 `divw`。给出两个方案：方案一，在 `Makefile` 中只为用户程序加这个选项（推荐，不改课程提供的测试程序）；方案二，把 `zero` 改成 `volatile int`。

**2. 问：按方案一改，结果更新到报告。**

答：在 `code/Makefile` 的 `UCFLAGS` 中加入 `-fnon-call-exceptions` 并写明原因，确认评分脚本 `tools/inject.py` 对 `Makefile` 的注入不受影响。重新运行 `make grade`，13 个用例全部通过，得分 `130/130`。报告第五节新增修复后的评分截图和结果行，`divzero` 小节改写为原因与修复，环境适配表补上这一项；修复前的 `123/130` 截图作为对比保留。

## B 线——地址空间线（王雅枫，2412832）

### 1. 核对分工与前序代码

```text
[PROMPT]
对照 Lab5 练习和三人分工，确认 B 线在模块二、模块三各负责哪些函数，
以及哪些 Lab2、Lab4 的内存管理代码已经迁入。先做只读核对。

[RELY]
依据 docs/lab5.md、docs/lab5-workflow.md 和当前 lab5 分支。
沿 proc.c、pmm.c、vmm.c 检查页分配、页表映射、VMA 管理和进程启动接口。

[GUARANTEE]
列出函数签名、文件位置及当前状态，梳理实现顺序和与 A、C 两线的调用关系。

[SPECIFICATION]
分别梳理 do_execve() → load_icode() 和
do_fork() → copy_mm() → dup_mmap() → copy_range()。
核对 get_pte()、page_insert()、mm_map()、exit_mmap() 是否可在现有代码上复用。
```

### 2. 实现 `do_execve()`

```text
[PROMPT]
在 code/kern/process/proc.c 实现 do_execve()，让内核线程可以装入嵌入的
ELF，也让已有用户进程可以替换自己的程序映像。

[RELY]
current->mm 为 NULL 时，输入来自内核地址空间。用户 exec 的 name 和
binary 位于旧地址空间。user_mem_check() 核对 VMA 权限，get_pte() 可查
实际页映射。复用 lock_mm()、mm_count_dec()、exit_mmap()、put_pgdir()
和 mm_destroy()，后续装载交给 load_icode()。

[GUARANTEE]
实现 int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)。
成功后沿用当前 PCB 和 PID，安装新映像并更新进程名。无效输入和临时缓冲
分配失败应在旧映像拆除前返回错误。

[SPECIFICATION]
检查区间加法是否溢出，并核对用户输入覆盖的每一页具有 V、U、R 位。
先把进程名复制到内核缓冲区。替换用户映像时，将 ELF 字节也复制到内核
可访问的缓冲区，然后切回启动页表并刷新 TLB。旧 mm 引用归零时按顺序
回收映射、根页表和 mm。调用 load_icode() 后释放 ELF 临时缓冲。如果旧
映像已拆除且装载失败，进入 do_exit()。首次装载失败则将错误返回给调用者。
```

### 3. 实现 `load_icode()`

```text
[PROMPT]
实现 code/kern/process/proc.c 中的 load_icode()。完成 ELF 检查、用户程序
段和栈的映射，并为第一次进入用户态准备 trapframe。

[RELY]
使用 struct elfhdr、struct proghdr 和 ELF_PT_LOAD。沿用 mm_create()、
setup_pgdir()、mm_map()、pgdir_alloc_page() 和 page2kva()。
A 线通过 __trapret 恢复寄存器，C 线提供调用 do_execve() 时使用的 trapframe。

[GUARANTEE]
实现 static int load_icode(unsigned char *binary, size_t size)。
成功时入口落在可执行段，用户栈可读写且底部保护页未映射。新 mm、根页表
及用户态现场在全部装载成功后一起交付。失败时回收已分配的资源。

[SPECIFICATION]
校验 ELF 类型、架构及程序头边界，检查各段的文件偏移、文件长度、内存
长度和虚拟范围。按 ELF 标志设置 VMA 与 PTE 权限，拒绝段重叠或侵入用户
栈的布局。物理页先清零，再只复制文件覆盖的字节，保证 BSS 为零。
设置 tf->epc 为 ELF 入口，tf->gpr.sp 为 USTACKTOP，清 SPP、SIE，
置 SPIE。安装新页表后刷新 TLB，并用 fence.i 同步后续取指。用 hello 和 testbss 验证
用户态入口与跨页 BSS，模拟部分分配失败以核对回收。
```

### 4. 修正 `exit_range()` 的中间页表回收

```text
[PROMPT]
检查 ELF 装载、进程退出和分配失败时的页表回收，修正 exit_range()
判断中间页表目录是否可以释放的条件。

[RELY]
exit_mmap() 先解除所有 VMA 的叶映射，再按 VMA 调用 exit_range()。
多个 VMA 可能共用一个中间目录，各自使用不同的末级页表。

[GUARANTEE]
回收请求范围内的空末级页表。中间目录只有在整张表都没有有效子表时
才释放，其余 VMA 使用的子表继续有效。

[SPECIFICATION]
处理完本区间后扫描中间目录的全部表项，根据 PTE_V 判空。覆盖同一目录
下多个 VMA、跨末级页表的 BSS，以及只分配了部分中间表的失败路径。
```

### 5. 实现 `copy_range()`

```text
[PROMPT]
在 code/kern/mm/pmm.c 实现 copy_range()，把父进程某个用户区间的已映射页
复制到目标页表，为普通 fork 建立独立的物理页。

[RELY]
get_pte(pgdir, va, 0) 只查找页表项。pte2page()、page2kva() 可定位源页，
page_insert() 负责建立目标映射和维护页引用计数。可用 unmap_range()
与 exit_range() 回滚页和页表。

[GUARANTEE]
实现 int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)。
保留相同虚拟地址和访问权限。share 为 0 时父子页内容初始相同，之后各自
独立。share 为 1 时使用同一物理页，并由 page_insert() 累加引用。

[SPECIFICATION]
校验页对齐、用户区间和目标区间为空。跳过未映射地址，缺少末级页表时
可推进到下一个页表覆盖区间。普通复制为每个有效源 PTE 分配新页，
用内核直映地址复制一整页，再按原权限建立目标映射。若失败，释放本次
新分配的页及已建立的映射，连同失败地址处可能已创建的空页表一起清理。
验证父子页独立、空洞、权限、共享引用与失败回滚。
```

### 6. 实现 `dup_mmap()`

```text
[PROMPT]
在 code/kern/mm/vmm.c 实现 dup_mmap()，把 copy_range() 接到 VMA 层。

[RELY]
源 mmap_list 按虚拟地址排序。复用 vma_create()、insert_vma_struct()
和 copy_range()。调用者持有源 mm 的锁，目标 mm 已分配独立根页表，
拥有空 VMA 链表，尚未登记进程引用。

[GUARANTEE]
实现 int dup_mmap(struct mm_struct *to, struct mm_struct *from)。
子进程拥有独立的 VMA 节点，区间、权限与排序同父进程一致。未映射空洞
和栈保护页保留。复制失败后，目标 VMA 与映射恢复为空，可再次复制。

[SPECIFICATION]
从源链表尾部遍历，对每个 VMA 复制起止地址和标志，调用
copy_range(to->pgdir, from->pgdir, start, end, 0)，复制成功后插入新 VMA。
当前区间失败时释放其未登记的 VMA，撤销先前成功的映射和 VMA，并复位
map_count 与 mmap_cache。分别测试 VMA、物理页、页表分配失败和重试。
```

### 7. 实现 `copy_mm()` 并接好 `do_fork()` 的回收

```text
[PROMPT]
在 code/kern/process/proc.c 扩展 copy_mm()，实现内核线程、CLONE_VM
共享和普通 fork 独立复制三条路径。

[RELY]
alloc_proc() 已设置 proc->mm = NULL 和 proc->pgdir = boot_pgdir_pa。
新 mm 通过 mm_create() 和 setup_pgdir() 准备，VMA 及用户页交给
dup_mmap()。do_fork() 在准备好子进程后还会检查进程数上限。

[GUARANTEE]
实现 static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)。
共享时登记一次 mm 引用。独立复制时子进程拥有自己的根页表，PCB 中的
pgdir 保存其物理地址。失败时不留下子 mm 或共享引用。

[SPECIFICATION]
父进程没有用户 mm 时沿用启动页表。CLONE_VM 路径直接引用父 mm。
普通 fork 新建 mm 和根页表，锁住父 mm 后调用 dup_mmap()，及时解锁。
若复制失败，回收目标根页表和 mm。成功后登记引用和 PCB 字段，再由
调度路径切换地址空间。do_fork() 在复制成功后若因进程数上限放弃登记，
撤销这次引用，引用归零时销毁该地址空间。分别验证三条路径、
分配失败和登记失败。
```


## C 线——进程生命线（胡楚骅，2413276）

本节根据本次对话中可核对的提示词整理。反复出现的要求统一放在开头：以 WSL 小组仓库的 `lab5` 分支和手册为准，保留前序署名，把本人负责位置的 `YOUR CODE` 换成 `2413276`。A 的 trap 和系统调用、B 的 `copy_mm()`、`do_execve()`、`load_icode()` 按现有接口接入。执行结果以源码和实测日志为准。

### 1. 只读核对分工与沿用代码

对照手册逐项核对 C 线的 10 个函数。沿 `proc_init()` 创建 `initproc` 的路径讲解 `alloc_proc()`、`kernel_thread()` 和 `do_fork()`。用 Git 历史核对前两个函数是否从 Lab4 迁入，核对阶段先不改代码或编译。比较初始骨架 `5c23c85` 和迁移提交 `5987aba` 后，确认两者均可沿用，仅更新各自的 Lab5 学号注释。分支同步到 `051e2b1` 后，再核对 B 线接入和现有回滚。

### 2. 更新 `do_fork()`

```text
[PROMPT]
在 proc.c 的 do_fork() 中补齐父子链登记，沿用已经接好的地址空间复制。

[RELY]
alloc_proc() 初始化 PCB。do_fork() 已设置 parent，并在内核栈分配后
调用 B 的 copy_mm()。copy_thread() 已负责子进程的 a0、sp 与首次调度现场。
set_links() 完成全局链表、亲属链和进程计数。B 已补登记失败时的 mm 回滚。

[GUARANTEE]
成功时可按 PID 和父子链找到子进程，登记及计数各执行一次。
先完整登记再唤醒。失败时沿用原有错误码，释放已取得的资源。

[SPECIFICATION]
保留 get_pid() 和 hash_proc()，把 list_add()、nr_process++ 换成一次
set_links()。保持临界区、两次进程数检查、copy_mm()/copy_thread()
调用顺序、wakeup_proc() 和回滚路径。更新该处 Lab5 署名并检查 diff。
```

### 3. 实现 `do_exit()`

```text
[PROMPT]
实现 int do_exit(int error_code)，完成当前进程退出、唤醒父进程和转挂孩子。

[RELY]
do_fork() 已建立亲属链。参考 do_execve() 的 Sv39 切换和 mm 引用处理。
WT_CHILD 表示等待子进程，wakeup_proc() 会清除相应等待状态。
do_wait() 负责最后回收 PCB 和内核栈。

[GUARANTEE]
idleproc 和 initproc 不能退出。退出者记录退出码并成为 PROC_ZOMBIE，
孤儿转挂给 initproc。共享 mm 由最后一个持有者销毁。成功退出不返回。

[SPECIFICATION]
先切回 boot_pgdir_pa 并刷新 TLB，再解除 mm 引用。引用归零时调用
exit_mmap()、put_pgdir()、mm_destroy()。在关中断区间设置退出状态、
唤醒等待的父进程并转挂所有孩子。转挂只更新亲属关系，已有僵尸且
initproc 在等待时也要唤醒。最后 schedule()，保留 Lab5 署名。
```

### 4. 实现 `do_wait()`

```text
[PROMPT]
实现 int do_wait(int pid, int *code_store)，支持指定和任意子进程。

[RELY]
pid > 0 通过 find_proc() 和 parent 查指定孩子，pid == 0 沿 cptr/optr 查找。
do_exit() 留下 PROC_ZOMBIE 和 exit_code。复用 copy_to_user()、
unhash_proc()、remove_links()、put_kstack()、kfree()。

[GUARANTEE]
回收成功返回 0。pid < 0 或没有匹配孩子返回 -E_BAD_PROC。
写回失败返回 -E_INVAL，并保留僵尸供下一次等待。还有活着的匹配孩子时
睡眠，醒来重新检查。发现 PF_EXITING 时以 -E_KILLED 退出。

[SPECIFICATION]
在同一关中断区间查找并设置 PROC_SLEEPING、WT_CHILD。找到僵尸后先写
退出码，再撤销登记和释放内核栈、PCB。对照 exit、badarg 和 waitkill
核对退出码写回、非法指针和杀死等待者的路径。
```

### 5. 实现 `do_yield()`

```text
[PROMPT]
实现 int do_yield(void)，请求重新调度。

[RELY]
sys_yield() 已调用 do_yield()，trap() 在返回用户态前检查 need_resched。

[GUARANTEE]
返回 0，当前进程状态保持原样，need_resched 被置位。

[SPECIFICATION]
设置 current->need_resched = 1 并返回 0，保留 Lab5 署名并检查 diff。
```

### 6. 实现 `do_kill()`

```text
[PROMPT]
实现 int do_kill(int pid)，向目标发出退出请求并按等待状态唤醒。

[RELY]
find_proc() 查找 PID。WT_CHILD 含 WT_INTERRUPTED。do_wait() 和
trap() 都检查 PF_EXITING，实际退出走 do_exit(-E_KILLED)。

[GUARANTEE]
首次接受请求返回 0。找不到 PID 或目标为 idleproc、initproc 时返回
-E_INVAL。重复请求或目标已是僵尸时返回 -E_KILLED。

[SPECIFICATION]
在同一关中断临界区完成查找、检查、置 PF_EXITING、唤醒。只有
PROC_SLEEPING 且 wait_state 含 WT_INTERRUPTED 时才调用 wakeup_proc()。
对照 waitkill 核对等待者与自旋进程的两种退出方式，检查中断状态恢复。
```

### 7. 实现 `kernel_execve()`

```text
[PROMPT]
实现 kernel_execve(name, binary, size)，将 user_main() 接到用户 ELF 入口。

[RELY]
do_execve() 通过 current->tf 交付 ELF 入口、用户 sp 和 SPP=0 的现场。
A 的 forkrets() 经 __trapret 和 sret 返回 U 态。RESTORE_ALL 用帧地址
加帧大小推算 sscratch，要求最终帧紧贴内核栈顶。

[GUARANTEE]
成功后沿用当前 PCB 和 PID，按装载好的用户现场执行。失败时恢复原 tf
并传回错误码。成功交接结束后无需从已覆盖的 C 栈返回。

[SPECIFICATION]
先令 current->tf 指向临时帧，调用 do_execve(name, strlen(name), binary, size)。
成功后关 S 态中断，在一次不返回的汇编交接中复制到栈顶目标帧并跳 forkrets()。
考虑源和目标重叠，源在目标下方时从尾部复制。保留 Lab5 署名。
```

### 8. 实现 `user_main()`

```text
[PROMPT]
在启动宏之后、init_main() 之前实现 static int user_main(void *arg)。

[RELY]
Makefile 的 build-% 定义 TEST、TESTSTART、TESTSIZE，现有宏会向
kernel_execve() 传入程序名、ELF 地址和大小。

[GUARANTEE]
测试构建启动指定程序，默认构建启动 exit。装载失败时原样返回错误码，
由内核线程入口交给 do_exit()。

[SPECIFICATION]
用 #ifdef TEST 选择 KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE) 和
KERNEL_EXECVE(exit)，保留 Lab5 署名。
```

### 9. 实现初版 `init_main()`

```text
[PROMPT]
改写 init_main()，创建 user_main、回收所有子进程并收尾。

[RELY]
kernel_thread(user_main, NULL, 0) 返回子 PID 或负错误码。
do_wait(0, NULL) 成功回收一次返回 0，没有孩子返回 -E_BAD_PROC。
孤儿会被转挂给 initproc，initproc 不能退出。

[GUARANTEE]
回收首个用户线程和转挂的孩子，检查进程登记和内存后，使 initproc 睡眠，
交出 CPU 并保持存活。

[SPECIFICATION]
创建前记录 nr_free_pages() 和 kallocated()。循环 do_wait(0, NULL)，
遇到 -E_BAD_PROC 收尾。核对无孩子、nr_process 为 2、proc_list 只剩 initproc。
初版要求前后两项内存统计相等。通过后打印规定消息，置 PROC_SLEEPING
并 schedule()。保留 Lab5 署名。
```

### 10. 修正内存检查并做反向验证

```text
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
```
