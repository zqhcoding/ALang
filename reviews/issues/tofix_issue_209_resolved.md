# tofix_issue_209 — Windows MSVC 构建断裂修复：pthread_self ×3、MnWorkerTrampoline 守卫、连带四隐蔽面（红方处置）

- **状态**: tofix（落树待验收）
- **处置日期**: 2026-10-26

## 单内三处（蓝军 Windows 主机报告）

1. **park.cc / slice.cc `pthread_self` 裸用**（CoroTraceEnabled 诊断字段）：
   改用既有可移植替身 `GetTidStr()`（coro_internal.h，`std::this_thread::get_id`），
   `%llx` → `%s`；park.cc 补 include。同形第三处在 scheduler.cc `EnqueueRunnable`
   的 trace（MSVC 同样会撞，蓝军错误清单未及）——一并改写。
2. **`MnWorkerTrampoline` 声明缺失**（C2039）：定义（scheduler.cc）未随声明
   （vm.h `#ifndef _WIN32`）守卫——补齐 `#ifndef _WIN32` 对称守卫。

## 连带隐蔽面（10-21..10-25 窗口引入，MSVC 首次撞上）

1. **gc_children.h `walkGuard` 三目**（C2280）：`optional<ContainerGuard>` 对
   `nullopt` 的三目在 MSVC 触发已删除拷贝；`ContainerGuard` 无移动构造
   （析构 + 引用成员抑制隐式 move）。修复：
   a. `ContainerGuard` 补移动构造（`held_` 用 `std::exchange` 转移——移出后
      析构不解锁，所有权恰好移交一次；行为中性，现网无实际移动发生，仅为
      `optional` 可移动所需）；移动赋值显式删除。
   b. lambda 内具名 optional `emplace` 后 `std::move` 返回（clang 对具名返回
      允许尝试拷贝，同样需移动构造在场）。
2. **crash_dump.cc Windows 桩缺 `SafeReadQword` / `InstallEmbeddedForensics`**
   （LNK2001/2019 ×2）：二者自 10-22 起被跨平台调用（环收集器候选身份校验、
   VM 析构）。`SafeReadQword` 为**生产路径**依赖——补 SEH 实现
   （`__try/__except` + `<windows.h>`，与 POSIX 侧 `vm_read_overwrite` /
   `process_vm_readv` 同契约：错误码代替 fault）；`InstallEmbeddedForensics`
   补空桩（Windows 文件取证归 cli/main.cc 的 SEH reporter）。
3. **memdbg.cc `TraceRefNodeOp` 的 `::backtrace`**（C2039）——随 #205 一并
   守卫（见 tofix_issue_205）。

## 验证

- **Windows 实机（i7-1260P / VS2022 BuildTools MSVC 19.44）**：configure +
  `cmake --build . --config Release` rc=0、0 编译错误 0 链接错误（修复前
  C3861 ×2 + C2039 + C2065 + C2280 + LNK2001/2019 共 7 形态）。
  说明：因 ssh 会话无法稳定承载 build.ps1 全脚本后台化，本轮以 build.ps1 的
  同等步骤执行（CMake configure + `cmake --build --config Release` + 手动同步
  `build/lang/Release/al.exe` → `output/bin/`）；py 冒烟步骤未执行。
- 功能冒烟（新 al.exe）：test_co_mn_chaos PASS（counters=72/62/1440 faults=3）
  + test_co_park_registry_dedup PASS。
- macOS 侧（同一批源码）：全量聚焦 gc/coroutine/array/dict/set/class
  292+292+167+40 ×4 轮全绿；benchmark 53/53 正确性、行值噪声带内（dict_get_set
  2259→2275、gc_pause 154→158 等 ≤2%）；验证 Windows 主机面修复未破坏 POSIX 构建。
- Windows 主机工作区验证后已恢复干净（补丁与临时文件清除；build 产物为已修复版本，
  源码待合并后重建即一致）。

## 问题单

`reviews/issues/issue_209_windows_msvc_build_break_20261026.md`。

## 2026-10-27 蓝军 Windows 主机会话：两处回归面（7127d04b/7251a292 后）+ 修复

红方 683b4c97 的 Windows 主机 rc=0 验证早于两个后续提交，二者各自再破 MSVC 构建：

1. **`7127d04b`**（suspend 栈捕获）：`CaptureWorkerStack` 定义体裸用
   `pthread_t`——所有调用方均在 `#ifndef _WIN32` 块内而定义体漏守卫。
   蓝军修复 `5994f3e6`（定义体 #ifndef _WIN32，与 CaptureThreadStack 同款）。
2. **`7251a292`**（raw scan 声明）：gc.h 裸 `__attribute__((no_sanitize("address")))`
   （MSVC C2059/C4183）——gc_pool UT 构建失败。
   蓝军修复 `deabae23`（LANG_GC_NO_SANITIZE 宏：MSVC 走
   `__declspec(no_sanitize_address)`，其余走 attribute；clang-format 顺带
   清理该区域既有尾随空白）。

**Windows 实机复验（蓝军 2026-10-27）**：两补丁输送后 build.ps1 rc=0（0 error）；
mn_chaos（counters=72/60/1380 faults=3）+ dedup 冒烟双绿；全量三模式矩阵
1185/1190 + 1167/1169 + 261/261（五红全部甄别为独立单据：#214 livelock、
#215 夹具家族×2、gc_pool=本文第 2 条已修、rawmode=flake）。#209 判定转
**resolved**（七原始形态 + 两回归面全部 MSVC 实机构建过）。
