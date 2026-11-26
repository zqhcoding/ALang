# Issue #169 — [vm/中] EnableRaw 漏清 IEXTEN：line discipline 截获 ^V（VLNEXT），POSIX TUI 收不到 Ctrl+V

- **分类**: VM 内建 `setRawMode`（termios raw 模式）× 终端 line discipline 特殊字符
- **风险**: 中（功能性缺陷，非崩溃：POSIX 上所有 raw 模式 TUI 的 Ctrl+V 永远无法到达应用；
  附带 ^O/VDISCARD 同样被截获，并触发输出丢弃切换；单点修复，无内存安全问题）
- **日期**: 2026-10-10
- **状态**: resolved（2026-10-10 经蓝军验收通过：真 tty 守卫 ×2 轮转绿，vm.cc:1226 的 IEXTEN 掩码已核验。原记录 2026-10-10。修复内容：c_lflag 掩码补 IEXTEN；pty 守卫 `tests/pty/test_pty_rawmode_iexten_vlnext.al` 转绿，基线二进制 RED 复核一致，详见文末修复记录）
- **来源**: 下游 FreeAccess 会话移交（Ctrl+C 复制后 Ctrl+V 无法粘贴，鼠标菜单粘贴正常）

## 观测行为（实测）

下游 FreeAccess（TUI 文件管理器）中，键盘 Ctrl+V 无任何效果；同一剪贴板状态
下通过菜单栏点击"粘贴"（鼠标直调，不经键盘事件）正常粘贴。应用自身键位路由
排查无缺陷（OnKey ctrl+v 分支、keymap 绑定、分发顺序均正确）。

pty 探针（expect 驱动真实 tty，按序注入字节 `\x03` `\x16` `\x03` `\x16` `q`，
每次间隔 ≥1s），应用 dispatcher 日志（/tmp/freeaccess.log，进程 P5415）：

```
11:23:57 [dispatcher.al:146] key 'c' consumed by global keymap
11:23:57 [dispatcher.al:146] key 'c' consumed by global keymap
11:23:57 [dispatcher.al:146] key 'q' consumed by global keymap
```

两个 `\x16` 完全没有 dispatch 记录：既无 consumed 也无 dropped（ATUI 对每个
到达 dispatcher 的按键都留下日志），说明字节在 VM 输入层（readRaw）之前就已消失。而
`\x03`（Ctrl+C）逐字节到达（yank 生效，header 渲染出 `1 copy` badge）。

逐字节对照，与 VLNEXT 语义完全吻合：IEXTEN 开启时 ^V（0x16）被 line discipline
消费并置下 literal-next 状态，下一个字节被原样直传。探针序列 c, c, q 正是：
\x03 → 'c' 键；\x16 → 被截获；第二个 \x03 → 被直传为字面 0x03 → 词法层再产出
'c' 键；第二个 \x16 → 被截获；'q' → 被直传 → 'q' 键退出。三个按键、两次截获字节，
与日志一一对应。

## 根因方向

`lang/c/vm/vm.cc` `EnableRaw()`（POSIX 分支）：

```cpp
raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
raw.c_lflag &= ~(ICANON | ECHO | ISIG);      // <- 漏 IEXTEN
```

注释自称 "Clear the cfmakeraw input-translation flags"，但 `cfmakeraw` 会一并
清除 `IEXTEN`。漏掉它之后，line discipline 仍会解释 IEXTEN 组特殊字符：
VLNEXT（^V, 0x16）与 VDISCARD（^O, 0x0F）被内核消费、不交付给 readRaw
（VREPRINT/VWERASE 依赖 ICANON，已随 ICANON 清除而失效；ISIG 已清，
VSUSP/VDISCARD 中的挂起语义仅剩 VDISCARD 生效）。

修复方向：`c_lflag` 掩码补上 `IEXTEN`（单行）。Windows 分支无 VLNEXT 概念
（console mode 无对应机制），不受影响、无需改动。

## 影响

- POSIX 上所有 ALang TUI 形态应用收不到 Ctrl+V：粘贴语义整体失效，且应用层
  无法自救（字节在内核层消失，readRaw/readLine 任何读法都拿不到）。
- ^O（VDISCARD）同样被截获，且触发终端输出丢弃切换（TUI 画面异常的另一潜在来源）。
- 非崩溃、无数据损坏；鼠标/菜单等非键盘路径不受影响。

## 复现命令

```bash
# 场景一：下游 FreeAccess 实测（同级 checkout，POSIX + expect）
expect -c '
set stty_init "rows 30 cols 100"
spawn env AL_MODULE_PATH=<atui>/native/lib FA_START_DIR=<scratch dir> \
  output/bin/al <freeaccess>/main.al
sleep 3; send "\x03"; sleep 1; send "\x16"; sleep 2; send "q"; expect eof'
# 断言：应用日志中 'c' 有 dispatch 记录而 'v' 完全没有；粘贴产物不出现。

# 场景二：最小独立形态（修 tests/builtin 时随修复落成 pty 驱动用例）：
# 父进程 pty.spawn 起子 al（真 tty），子进程 setRawMode(true) 后 readRaw(2)；
# 父进程向 pty 写入 "\x16Z"。
#   预期：子进程读到 "\x16Z"（raw 模式逐字节交付）
#   实测：读到 "Z"（0x16 被 VLNEXT 吞掉，仅 'Z' 直传）
```

## 修复记录（2026-10-10）

`lang/c/vm/vm.cc` `EnableRaw()`：`c_lflag` 清除掩码补上 `IEXTEN`
（对齐 `cfmakeraw` 语义；VREPRINT/VWERASE 随 ICANON 已失效，ISIG 组
已单独清除，无遗漏）。Windows 分支无 VLNEXT 概念，不涉及。

守卫：`tests/pty/test_pty_rawmode_iexten_vlnext.al`（POSIX-only，
Windows 跳过）。pty.spawn 起真 tty 子进程，setRawMode(true) 后逐字节
readRaw，父进程写入 `\x16` + `Z`，断言 `GOT:22` 与 `GOT:90` 逐字节
交付。修复前基线二进制 RED（仅 `GOT:90`：0x16 被截获，literal-next 直传
后续字节），与工单场景二预测完全一致；修复后 GREEN。pty 类 20×2 轮
全绿（setRawMode reapply/off-on-cycle/ctrl-c 等既有 raw 模式守卫
无回归）。
