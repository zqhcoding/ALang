# tofix_issue_209: Windows MSVC 构建断裂修复：pthread_self 直接调用 ×3、MnWorkerTrampoline 守卫、连带四处隐蔽问题（开发方处置）

- **状态**: tofix（已合入树中，待验收）
- **处置日期**: 2026-10-26

## 单内三处（审计方 Windows 主机报告）

1. park.cc / slice.cc 直接裸用 `pthread_self`（CoroTraceEnabled 诊断字段）：
   改用既有可移植替身 `GetTidStr()`（coro_internal.h，`std::this_thread::get_id`），
   `%llx` → `%s`；park.cc 补 include。同形第三处在 scheduler.cc `EnqueueRunnable`
   的 trace（MSVC 同样会撞，审计方错误清单未列出），一并改写。
2. `MnWorkerTrampoline` 声明缺失（C2039）：定义（scheduler.cc）没有随声明
   （vm.h `#ifndef _WIN32`）加守卫——补齐 `#ifndef _WIN32` 对称守卫。

## 连带四处隐蔽问题（10-21..10-25 窗口引入，MSVC 首次撞上）

1. gc_children.h `walkGuard` 的三目表达式（C2280）：`optional<ContainerGuard>` 对
   `nullopt` 的三目在 MSVC 下强制实例化已删除的拷贝构造；`ContainerGuard` 没有
   移动构造（析构函数和引用成员抑制了隐式 move）。修复：
   a. `ContainerGuard` 补移动构造（`held_` 用 `std::exchange` 转移：移出后
      析构不再解锁，所有权恰好移交一次。行为不变，现有代码里并没有实际的
      移动发生，补它只是为了满足 `optional` 对可移动性的要求）；移动赋值显式删除。
   b. lambda 内改用具名 optional，`emplace` 后用 `std::move` 返回
      （clang 对具名返回值会尝试拷贝，同样要求移动构造存在）。
2. crash_dump.cc 的 Windows 桩缺少 `SafeReadQword` / `InstallEmbeddedForensics`
   （LNK2001/2019 ×2）：二者自 10-22 起被跨平台调用（环收集器候选身份校验、
   VM 析构）。`SafeReadQword` 是生产路径依赖，补 SEH 实现
   （`__try/__except` + `<windows.h>`，与 POSIX 侧 `vm_read_overwrite` /
   `process_vm_readv` 同一契约：以错误码代替 fault）；`InstallEmbeddedForensics`
   补空桩（Windows 的崩溃现场文件转储由 cli/main.cc 的 SEH reporter 负责）。
3. memdbg.cc `TraceRefNodeOp` 的 `::backtrace`（C2039）：随 #205 一并
   加守卫（见 tofix_issue_205）。

## 验证

- Windows 实机（i7-1260P / VS2022 BuildTools MSVC 19.44）：configure 加
  `cmake --build . --config Release` rc=0，0 编译错误、0 链接错误（修复前为
  C3861 ×2 + C2039 + C2065 + C2280 + LNK2001/2019，共 7 种形态）。
  说明：ssh 会话无法稳定地把 build.ps1 全脚本放到后台执行，本轮按 build.ps1 的
  同等步骤执行（CMake configure + `cmake --build --config Release` + 手动同步
  `build/lang/Release/al.exe` → `output/bin/`）；py 冒烟步骤未执行。
- 功能冒烟（新 al.exe）：test_co_mn_chaos PASS（counters=72/62/1440 faults=3）
  加 test_co_park_registry_dedup PASS。
- macOS 侧（同一批源码）：全量聚焦 gc/coroutine/array/dict/set/class
  292+292+167+40 连跑 4 轮全绿；benchmark 53/53 正确性，行值噪声带内（dict_get_set
  2259→2275、gc_pause 154→158 等 ≤2%）。由此确认 Windows 主机侧的修复没有破坏 POSIX 构建。
- Windows 主机工作区验证后已恢复干净（补丁与临时文件清除；build 产物为已修复版本，
  源码合并后重建即一致）。

## 问题单

`reviews/issues/issue_209_windows_msvc_build_break_20261026.md`。

## 2026-10-27 审计方 Windows 主机会话：两处回归（7127d04b/7251a292 之后引入）+ 修复

开发方 683b4c97 的 Windows 主机 rc=0 验证早于两个后续提交，这两个提交各自再次
破坏 MSVC 构建：

1. `7127d04b`（suspend 栈捕获）：`CaptureWorkerStack` 的定义体直接使用了
   `pthread_t`。所有调用方都在 `#ifndef _WIN32` 块内，但定义体漏加守卫。
   审计方修复 `5994f3e6`（定义体加 #ifndef _WIN32，与 CaptureThreadStack 同一做法）。
2. `7251a292`（raw scan 声明）：gc.h 直接写裸的 `__attribute__((no_sanitize("address")))`
   （MSVC 报 C2059/C4183），gc_pool UT 构建失败。
   审计方修复 `deabae23`（引入 LANG_GC_NO_SANITIZE 宏：MSVC 走
   `__declspec(no_sanitize_address)`，其余编译器走 attribute；clang-format
   顺带清理了该区域既有的尾随空白）。

Windows 实机复验（审计方 2026-10-27）：应用两个补丁后 build.ps1 rc=0（0 error）；
mn_chaos（counters=72/60/1380 faults=3）和 dedup 冒烟双绿；全量三模式矩阵为
1185/1190 加 1167/1169 加 261/261。五个红项全部甄别为独立单据：#214 livelock（活锁）、
#215 夹具家族×2、gc_pool 即本文第 2 条（已修）、rawmode 是 flake（间歇性失败）。
#209 判定转 resolved：七种原始形态加两处回归问题，全部通过 MSVC 实机构建。
