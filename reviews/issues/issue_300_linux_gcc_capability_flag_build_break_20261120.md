# Issue #300: [可移植性/构建·高] capability 标志位绑定函数被划进 Win/macOS 平台分支：Linux gcc 构建断裂（master 阻塞）

- **分类**: 可移植性（构建断裂 × 平台宏切分）——Linux x86-64 gcc 全量断裂
- **风险**: **高**。`defb1138c`（2026-11-20，layered capability options）合入后
  Linux 构建必然失败（deepin/gcc 实机验证），master 在 Linux 无法产出二进制；
  macOS clang 走 `__APPLE__` 分支，Windows MSVC 走 `_WIN32` 分支，两个平台都不
  暴露这个问题。这是与 #74/#170/#209 同一类的平台宏切分断裂，而且正好发生在
  安全治理批次合入当日，Linux 验证从未跑过该批次。
- **日期**: 2026-11-20（审计轮 P0 远程验证抓获）
- **状态**: resolved（2026-11-24 审计方复核通过）。原状态记录：open（修复方案已附；审计方按 #170/#209 先例代为最小修复以解锁
  Linux 验证，验证记录见文末）

## 观测行为（实测，Linux x86-64 gcc，HEAD `4f6573c71`）

**断裂 1**（`defb1138c` 引入）：

```text
lang/cli/options.cc: In function 'error_t ParseOption(int, char*, argp_state*)':
lang/cli/options.cc:601:12: error: 'ApplyCapabilityFlag' was not declared in this scope
  601 |       if (!ApplyCapabilityFlag(arguments, entry.name, arg)) {
```

**断裂 2**（`10f0178c7` 引入的 `al run` 子命令，同一轮验证发现的第二处）：

```text
lang/cli/run_cmd.cc:154:3: error: 'waitpid' was not declared in this scope
  154 |   waitpid(pid, &status, 0);
```

根因 = `run_cmd.cc` 使用 POSIX `waitpid` 但未 include `<sys/wait.h>`
（macOS clang 经传递包含侥幸可见，gcc/Linux 直接未声明）。

`make` 增量构建在第 2 个错误处中止；`output/bin/al` 停留在 2026-11-14 的旧二进制。
两处修复都是一行级（断裂 1 = 函数移出平台分支；断裂 2 = 补条件 include），
审计方在同一批改动里代为修复，并经 Linux 主机实机验证。

## 根因

`lang/cli/options.cc` 的平台切分结构：

- 87 行 `#if defined(_WIN32) || defined(__APPLE__)` … 461 行 `#else` … 747 行 `#endif`；
- `ApplyCapabilityFlag`（165 行，`defb1138c` 引入的「两平台解析器共用单一
  绑定点」）定义在 `#if` 分支内；
- 461 行 `#else`（POSIX/Linux argp 分支）内的 `ParseOption`（545 行）在
  601 行同样调用 `ApplyCapabilityFlag`（argp 侧的 capability 键分派）。
  Linux 编译单元中不存在该符号，因此报未声明错误。

注释自称「both platform parsers delegate here, so the two option tables
cannot drift apart」，但函数本体恰好被圈进了三条平台路径中的一条。

## 修复方案（最小改动）

将 `ApplyCapabilityFlag`（及其注释块，约 160–236 行）整体移至 87 行
`#if` 之前（`struct arguments` 来自 options.h，该函数不依赖任何平台特性，
只做 strcmp 和 arguments 字段写入），使三条平台路径（Win/macOS 自研解析器、
Linux argp）共同可见。不改动任何逻辑与选项表。

## 影响面

- Linux 验证（Linux 主机：聚焦套件/TSan/ASan/mem_suite）全部被阻塞；
- 本周 capability/诊断/LSP/compiler 批次（11-16..11-20 约 55 提交）在
  Linux 上没有任何验证记录；
- macOS/Windows 不受影响。

## 复现命令

```bash
# Linux x86-64（deepin/gcc），检出 HEAD 4f6573c71：
bash build.sh -i   # options.cc:601 error: 'ApplyCapabilityFlag' was not declared
```

## 审计方代修验证记录（2026-11-20）

按 #170/#209 平台断裂先例，审计方应用最小修复（函数移出平台分支）后
Linux gcc 增量构建 rc=0、`output/bin/al` 冒烟正常；修复 diff 一行位置
移动、零逻辑变更。详见审计方审计报告 2026-11-20 轮。
