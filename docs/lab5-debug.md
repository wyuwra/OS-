# Lab5 分支任务：双重 gdb 调试 `ecall` / `sret`

> 环境：QEMU 4.1.1（`/home/lumine/tools/qemu-4.1.1`，带 `-g` 编译）、`riscv64-unknown-elf-gdb`、`lab5` 分支 `0aafbe2`。
> 下文“实测值”均于 2026-12-01 在本机用脚本跑出。代码重新编译后地址可能变化，先按第 0 步核对。

三个终端各自的角色：

| 终端 | 运行 | 观察对象 |
|---|---|---|
| 终端 1 | `make debug` | QEMU 本身，显示 ucore 的串口输出 |
| 终端 2 | `make gdb` | ucore：用户程序和内核（被模拟的 RISC-V 软件） |
| 终端 3 | `sudo gdb -p <qemu pid>` | QEMU 进程：x86 上的 C 代码，也就是“软件实现的 CPU” |

一个原则：**终端 3 停住时，整个模拟器都停了，终端 2 会表现为“卡住”。这是正常现象，先去终端 3 处理。**

---

## 第 0 步：准备

1. `code/Makefile` 需要有本地改动（尚未提交）：
   - `CFLAGS += -march=rv64imafdc_zicsr_zifencei -mabi=lp64d`：GCC 13 需要这行才能汇编 `fence.i`；
   - `GDBPORT ?= 1234`，`debug` 和 `gdb` 目标使用 `$(GDBPORT)`。`~/.zshrc` 中已设置 `export GDBPORT=23456`。
2. 编译：`cd code && make clean && make`。默认的 `user_main` 运行 `exit`。
3. 核对两个关键地址：
   ```bash
   riscv64-unknown-elf-objdump -d obj/__user_exit.out | grep -A1 ecall
   #   800100: 00000073  ecall          ← 用户态 ecall 地址（ECALL_ADDR）
   #   800104: 00a13e23  sd a0,28(sp)   ← ecall 的下一条，即 sret 的返回地址
   riscv64-unknown-elf-objdump -d bin/kernel | grep -w sret
   #   ffffffffc0200f62: 10200073  sret ← __trapret 中的 sret（SRET_ADDR）
   riscv64-unknown-elf-nm bin/kernel | grep -w __alltraps
   #   ffffffffc0200e9c T __alltraps    ← stvec 的值
   ```
4. 端口自检：`python3 -I -c "import socket;socket.socket().bind(('0.0.0.0',$GDBPORT))" && echo 可用`。

---

## 第 1 步：启动 QEMU（终端 1）

```bash
cd /mnt/e/wsl-share/OS/workspace/code
make debug
```
加了 `-S` 后 CPU 一上电就暂停，所以没有任何输出，这不是卡死。

## 第 2 步：附加 QEMU 并设条件断点（终端 3）

```bash
sudo gdb -q -p $(pgrep -f qemu-system-riscv64)
(gdb) handle SIGPIPE nostop noprint
(gdb) handle SIGUSR1 nostop noprint
(gdb) b trans_ecall if ctx->base.pc_next < 0x80000000
(gdb) b riscv_cpu_do_interrupt if cs->exception_index == 8 && ((RISCVCPU *)cs)->env.priv == 0
(gdb) c
```

**为什么要加条件**：内核自己调用 SBI（例如 `cprintf` 最终执行 `sbi_console_putchar`，地址 `0xffffffffc020054c`）用的也是 `ecall`。它同样会进入 `trans_ecall` 和 `riscv_cpu_do_interrupt`，而且 `exception_index` 也是 8。不加条件的话，断点会被内核的 ecall 反复触发。上面两个条件分别限定“用户地址”和“当前处于 U 态”（`priv == 0`）。

## 第 3 步：让 ucore 停在 `ecall` 前（终端 2）

```bash
cd /mnt/e/wsl-share/OS/workspace/code
make gdb
(gdb) add-symbol-file obj/__user_exit.out      # 提示时输入 y
(gdb) b *0x800100                              # ECALL_ADDR
(gdb) c
```
停下后：

| 命令 | 实测值 | 含义 |
|---|---|---|
| `x/3i $pc` | `=> 0x800100 <syscall+44>: ecall` | 停在 ecall 前 |
| `p $a0` | `30` | 调用号 `SYS_putc`（`libs/unistd.h:21`），`exit.c` 的第一次 `cprintf` |
| `p/c $a1` | `'I'` | 第一个参数，要输出的字符（`"I am the parent..."`） |
| `p/x $sp` | `0x7ffffe50` | 用户栈，低于 `USTACKTOP = 0x80000000` |

> 这里**读不到 CSR**：`p $sstatus` 和 `p $sepc` 都会报 `Could not fetch register "sepc"; remote failure reply '14'`，这是 QEMU 4.1.1 gdbstub 的限制。CSR 的值改到两处去看：终端 3 的 `env->...`，以及终端 2 中 `trap()` 收到的 `tf`。

## 第 4 步：跟踪 QEMU 处理 `ecall`

### 4.1 终端 2：设下一个停点后继续

```bash
(gdb) delete
(gdb) b trap if tf->cause == 8       # 只停系统调用，排除时钟中断
(gdb) c                              # 终端 2 会“卡住”，转到终端 3
```
**不要用 `si` 单步执行 ecall。** gdb 的 RISC-V 单步是软件实现的：它把下一条指令预测为 `pc+4`，在那里设一个临时断点。实测执行 `si` 后会直接停在 `0x800104`，整个系统调用一口气跑完，中间什么都看不到。条件 `cause == 8` 是为了防止 gdb 暂停期间积压的时钟中断（cause 为 `0x8000000000000005`）抢先进入 `trap`。

### 4.2 终端 3：第一站 `trans_ecall`（翻译阶段）

源码：`target/riscv/insn_trans/trans_privileged.inc.c:21`

| 命令 | 看什么 | 实测值 / 说明 |
|---|---|---|
| `bt` | 调用链 | `tb_find` → `tb_gen_code` → `gen_intermediate_code` → `translator_loop` → `riscv_tr_translate_insn` → `decode_opc` → `decode_insn32(insn=115)` → `trans_ecall`。115 = `0x73`，即 ecall 的机器码 |
| `p/x ctx->base.pc_next` | 正在翻译哪条指令 | `0x800100` |
| `list` | 函数体 | `generate_exception(ctx, RISCV_EXCP_U_ECALL)`：**不论当前处于哪个特权级，一律生成 U_ECALL（8）**，由 do_interrupt 再修正；`exit_tb`：结束这个翻译块 |

`generate_exception` 位于 `target/riscv/translate.c:87`。它并不当场执行陷入，只是往翻译块里写两件事：“把 `pc` 设为本条指令地址”和“调用 `helper_raise_exception(8)`”。这一步是**翻译**，还没有执行。

执行 `c`。正常情况下，终端 3 会**马上再停一次**，停在 `riscv_cpu_do_interrupt` 处，进入 4.3。如果一直显示 `Continuing.`、没有输入框，说明 `riscv_cpu_do_interrupt` 的断点不存在或已被删掉，这次 ecall 已经执行完了。处理方法：按 `Ctrl+C`，执行 `info breakpoints`，补上第 2 步的两个条件断点后执行 `c`；然后在终端 2 抓下一次系统调用（`b *0x800100` → `c` → `delete` → `b trap if tf->cause == 8` → `c`）。

### 4.3 终端 3：第二站 `riscv_cpu_do_interrupt`（执行阶段）

执行顺序：生成的代码运行 → `helper_raise_exception`（`op_helper.c:37`）→ `riscv_raise_exception`（`op_helper.c:28`）写入 `cs->exception_index = 8`，调用 `cpu_loop_exit_restore` 长跳转回 `cpu_exec` → `cpu_handle_exception`（`accel/tcg/cpu-exec.c:506`）→ `cc->do_interrupt` → 本函数（`target/riscv/cpu_helper.c:503`）。

| 命令 | 实测值 |
|---|---|
| `bt 3` | `riscv_cpu_do_interrupt` ← `cpu_handle_exception (cpu-exec.c:506)` ← `cpu_exec (cpu-exec.c:712)` |

刚停下时（第 507 行）局部变量 `env` 还没有赋值，所以用临时断点跳到关键行再看。下面四个停点分别对应 ecall 的四件事：

**① cause 修正**：
```bash
(gdb) tbreak cpu_helper.c:545
(gdb) c
(gdb) p env->priv        # 0，从 U 态发起
(gdb) p cause            # 8
(gdb) n
(gdb) p cause            # 8
```
第 545 行是 `cause = ecall_cause_map[env->priv]`，按当前特权级查表。U 态查到 8，所以值不变。如果是内核发起的 SBI ecall，`priv = 1`，cause 会变成 9（S_ECALL）。

**② 判断交给 S 态还是 M 态**：
```bash
(gdb) tbreak cpu_helper.c:555
(gdb) c
(gdb) p/x deleg          # 0xb109
(gdb) p/x env->mstatus   # 0x8000000000046002（陷入前）
```
第 552 行的条件是 `priv <= S && (deleg >> cause) & 1`。`medeleg = 0xb109` 的第 8 位为 1，所以用户 ecall 委托给 S 态，由 ucore 处理；第 9 位为 0，所以内核的 SBI ecall 交给 M 态，由 OpenSBI 处理。**同一条 `ecall`，落到哪一层由这一位决定。**

**③ 写 CSR 与改 `mstatus`**：
```bash
(gdb) tbreak cpu_helper.c:566
(gdb) c
(gdb) p/x env->mstatus   # 0x8000000000046020
(gdb) p/x env->scause    # 0x8
(gdb) p/x env->sepc      # 0x800100   = ecall 自身地址（不是 +4）
(gdb) p/x env->sbadaddr  # 0x0        即 stval，ecall 不带地址信息
(gdb) p/x env->pc        # 0xffffffffc0200e9c = stvec = __alltraps
(gdb) p env->priv        # 0          特权级还没切换
```
第 556–565 行依次执行：`SPIE ← SIE`、`SPP ← priv`、`SIE ← 0`，然后写 `scause`、`sepc`、`stval`，最后 `pc ← stvec`。

**④ 切换特权级**：
```bash
(gdb) n                  # 执行第 566 行 riscv_cpu_set_mode(env, PRV_S)
(gdb) p env->priv        # 1，进入 S 态
(gdb) c
```

`mstatus` 前后对比（S 态看到的 `sstatus` 是它的子集）：

| 位 | 含义 | 陷入前 `…46002` | 陷入后 `…46020` |
|---|---|---|---|
| bit 1 `SIE` | S 态中断使能 | 1 | **0**（关中断） |
| bit 5 `SPIE` | 陷入前的 SIE | 0 | **1**（保存了原来的 SIE） |
| bit 8 `SPP` | 陷入前的特权级 | 0 | 0（来自 U 态） |
| bit 13–14 `FS` | 浮点状态 | 3 | 3 |
| bit 18 `SUM` | S 态可访问用户页 | 1 | 1（ucore 设置，供 `copy_from_user` 等使用） |
| bit 63 `SD` | 有脏的扩展状态 | 1 | 1 |

### 4.4 终端 2：在内核里核对同一组值

此时终端 2 停在 `trap()`：

| 命令 | 实测值 | 对应终端 3 中的 |
|---|---|---|
| `p/x tf->status` | `0x8000000000046020` | `env->mstatus`（陷入后） |
| `p/x tf->epc` | `0x800100` | `env->sepc` |
| `p/x tf->cause` | `0x8` | `env->scause` |
| `p/x tf->tval` | `0x0` | `env->sbadaddr` |
| `p/x tf->gpr.a0` | `0x1e` | 调用号 30 |

这些值是 `__alltraps` 中 `SAVE_ALL` 通过 `csrr` 从 CSR 读出、存进 trapframe 的，和 QEMU 内部的 `env` 完全一致。截图建议把终端 2 和终端 3 并排放。

---

## 第 5 步：跟踪 `sret` 返回用户态

### 5.1 终端 2：停在返回 U 态的那条 `sret`

```bash
(gdb) delete
(gdb) b *0xffffffffc0200f62 if $sp < 0x80000000     # SRET_ADDR
(gdb) c
```
**为什么这样写条件**：时钟中断返回 S 态时也走这条 `sret`。CSR 读不到，所以没法判断 `SPP`。`RESTORE_ALL` 最后一步恢复 `sp`：返回 U 态时 `sp` 是用户栈（小于 `0x80000000`），返回 S 态时是内核栈（`0xffffffffc...`）。

| 命令 | 实测值 |
|---|---|
| `x/i $pc` | `=> 0xffffffffc0200f62 <__trapret+86>: sret` |
| `p/x $sp` | `0x7ffffe50`，和第 3 步看到的用户栈一致 |
| `p $a0` | `0`，`sys_putc` 的返回值已写回 `a0` |

### 5.2 终端 3：换断点

在终端 3 按 `Ctrl+C`，然后：
```bash
(gdb) delete
(gdb) b trans_sret
(gdb) b helper_sret if (env->mstatus & 0x100) == 0
(gdb) c
```
这里**删掉 ecall 的断点**，就是手册说的“移除原断点”。`helper_sret` 的条件 `SPP == 0` 只匹配返回 U 态的 sret。

### 5.3 终端 2：继续执行

```bash
(gdb) tbreak *0x800104
(gdb) c
```
这里同样**不要用 `si`**：gdb 会把 `sret` 的下一条预测为 `pc+4`，也就是 `forkrets`，用户程序会跑飞，直到某次 fork 走到 `forkrets` 才停下。

### 5.4 终端 3：`trans_sret`（可能命中，也可能不命中）

源码：`trans_privileged.inc.c:43`。`list` 可以看到它生成了 `gen_helper_sret(cpu_pc, cpu_env, cpu_pc)`：**把 helper 的返回值直接写进 `pc`**，然后 `exit_tb`。

> 如果这个断点没有命中，说明 `__trapret` 所在的翻译块早就翻译过并缓存了。TCG 只在第一次翻译时调用 `trans_*`，之后直接执行缓存的机器码。脚本实测时 `trans_sret` 就没有命中，`helper_sret` 每次都会命中。

### 5.5 终端 3：`helper_sret`（执行阶段）

源码：`target/riscv/op_helper.c:74`。

| 停点 / 命令 | 实测值 | 源码行与含义 |
|---|---|---|
| 刚停下：`p env->priv` | `1` | 第 76 行：必须在 S 态及以上，否则抛非法指令 |
| `p/x env->sepc` | `0x800104` | 第 80 行 `retpc = env->sepc`。**ucore 的 `exception_handler` 里 `epc += 4` 生效了** |
| `p/x env->mstatus` | `0x8000000000046020` | 第 85–86 行：`TSR = 1` 时 sret 非法 |
| `tbreak op_helper.c:98` → `c` → `p prev_priv` | `0` | 第 91 行：从 `SPP` 取出要返回的特权级（U） |
| `p/x mstatus` | `0x8000000000046002` | 第 92–97 行：`SIE ← SPIE`（1），`SPIE ← 0`，`SPP ← U` |
| `n`，`n` → `p env->priv` | `0` | 第 98 行 `riscv_cpu_set_mode(env, prev_priv)`，回到 U 态 |
| `tbreak op_helper.c:101` → `c` → `p/x retpc` | `0x800104` | 返回值由 `trans_sret` 生成的代码写进 `pc` |

最后执行 `delete`，再执行 `c`，让 QEMU 不再被打断。

### 5.6 终端 2：回到用户态

| 命令 | 实测值 |
|---|---|
| `x/i $pc` | `=> 0x800104 <syscall+48>: sd a0,28(sp)` |
| `p $a0` | `0` |

到这里，U → S → U 的一圈就闭合了。

---

## 第 6 步：可以写进报告的细节

1. **TCG 分两阶段**：`trans_*` 在“翻译期”只执行一次，生成宿主机代码；`helper_*` 和 `do_interrupt` 在“执行期”每次都会运行。证据：`trans_sret` 不一定命中，`helper_sret` 每次都命中。
2. **ecall 一律编码为 U_ECALL**：真正的 cause 在 `do_interrupt` 里按 `priv` 查表修正，再由 `medeleg` 的对应位决定交给 S 态还是 M 态。同一条指令，用户态执行时进 ucore，内核执行时进 OpenSBI。
3. **`sepc` 指向 ecall 本身**：硬件不会自动加 4，必须由内核在 `exception_handler` 中执行 `epc += 4`。实测 `helper_sret` 读到 `0x800104`，正好证明这一点。
4. **gdb 的“单步”是软件模拟的**：RISC-V gdb 用 `pc+4` 处的临时断点来实现 `si`，所以单步执行 `ecall` 会跨过整个系统调用，单步执行 `sret` 会跑到 `forkrets`。
5. **QEMU 4.1.1 的 SPIE 处理**：`helper_sret` 第 96 行把 `SPIE` 写成 0，而特权级规范要求执行 xRET 后 xPIE 置 1。写进报告前请对照规范原文核对。
6. **与 lab2 的关联**：`riscv_cpu_set_mode` 里有一句注释 `tlb_flush is unnecessary as mode is contained in mmu_idx`。QEMU 的软件 TLB 按 `mmu_idx`（包含特权级）分组，所以切换特权级不需要刷新 TLB。lab2 双重 gdb 跟踪的 `get_physical_address` 只在软件 TLB 未命中时才会进入，和“翻译块缓存命中就不进 `trans_*`”是同一种缓存思想。
7. **gdbstub 读不到 CSR**：QEMU 4.1.1 中读取 `sstatus`、`sepc` 返回错误 `'14'`，只能改看 trapframe，或在终端 3 中看 `env`。

## 截图清单（存入 `report/images/`）

| 文件名建议 | 内容 |
|---|---|
| `gdb-ecall-user.png` | 终端 2 停在 `0x800100 ecall`，显示 `a0=30` |
| `gdb-trans-ecall.png` | 终端 3 在 `trans_ecall` 处的 `bt` |
| `gdb-do-interrupt.png` | 终端 3 第 566 行处 `env->scause`、`sepc`、`pc`、`mstatus` 的值 |
| `gdb-trap-tf.png` | 终端 2 在 `trap()` 中 `p/x *tf` 的输出 |
| `gdb-helper-sret.png` | 终端 3 在 `helper_sret` 处的 `prev_priv`、`retpc`、`priv` |
| `gdb-back-to-user.png` | 终端 2 回到 `0x800104` |

## 常见问题

| 现象 | 处理 |
|---|---|
| `Failed to find an available port` | 换 `GDBPORT`，见第 0 步的端口自检 |
| `make debug` 没有输出 | 正常现象，`-S` 在等待 gdb 连接 |
| 终端 2 输入命令没反应 | 终端 3 正停在断点上，去终端 3 执行 `c` |
| `sudo gdb -p` 报 ptrace 权限错误 | 确认带了 `sudo`；或执行 `echo 0 \| sudo tee /proc/sys/kernel/yama/ptrace_scope` |
| 退出 QEMU | 在终端 1 中按 `Ctrl+A`，松开后再按 `X` |
