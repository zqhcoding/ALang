# Issue #276 — [构建/ASAN/中] 原生模块 dlopen 晚装 ASAN interceptor，首个 logging 调用路径 SIGABRT

> 编号注记：原立案时误用 #270（该号经台账归一已属 LSP didchange parse-pool 单），
> 2026-11-07 重编为 #276；内容与证据不变。

- **分类**: 构建/运行时集成（ASAN 动态运行时 × 原生模块 dlopen 时序）——缺陷
- **风险**: **中**：2026-11-07 22:14 的 macOS ASAN 构建上确定性复现（依赖该二进制），下游所有 import os+logging 组合的脚本启动即崩；常规（非 ASAN）构建不受影响
- **日期**: 2026-11-07
- **状态**: **resolved（同日 22:44 构建验证修复；本单作为记录与回归守卫挂载点）**

## 观测行为（下游取证）

自由-loop 下游 app 在 22:14 构建上的事实矩阵：

| 脚本形态 | 结果 |
|---|---|
| `<: "ok"`（无 import） | rc=0 正常 |
| import 链仅触及 `time`（tokenizer/markdown/msg_id/textutil） | rc=0 正常 |
| import os + time + logging（web_search 解析工具） | **rc=134 SIGABRT，零输出** |
| vscode 风格 headless host（os/fs/json/time/logging/http 大图）首个 logging 调用 | **rc=134 SIGABRT，零输出** |

崩溃签名（转储摘录）：

```
==<pid>==ERROR: Interceptors are not working. This may be because
AddressSanitizer is loaded too late (e.g. via dlopen). Please launch the executable with:
DYLD_INSERT_LIBRARIES=/Users/zqh/repo/alang/output/lib/libclang_rt.asan_osx_dynamic.dylib
"interceptors not installed" && 0
[CRASH] ========== TERMINATE ==========
[CRASH] why: SIGABRT
```

下游取证时二进制已被 22:44 构建覆盖，未能逐模块二分；但「import 面 + 首个
logging 调用即崩、纯 time 链不崩」的矩阵把触发面钉在**运行中段（import
之后的原生模块加载/首次拦截调用）才完成 ASAN interceptor 安装**这一时序上。

## 根因（时序推断，非逐行定位）

ASAN 的 interceptors（malloc/free/pthread 等）必须在任何被拦截调用发生前
安装。22:14 构建下，进程启动早期未加载的某原生模块（下游矩阵指向 logging
调用路径，即其依赖的原生库）以 dlopen 方式进入地址空间时才触发 ASAN 运行
时初始化——晚于堆上已有的分配，ASAN 自检 "interceptors not installed"
直接 abort。正确形态是构建期就把 ASAN 运行时作为 load 命令链入主二进制
（或启动时显式 preload），保证拦截器先于一切被拦截调用安装，而不是依赖
dlopen 时序。

## 复现/守卫

`tests/logging/test_asan_late_interceptor_native_dlopen.al`：import
os/time/fs/logging → basicConfig 文件 handler → 模块级与 logger 对象多级别
发射 → 回读断言。22:14 构建上该脚本在首个 logging 调用处 SIGABRT（rc=134，
零输出）；22:44 构建上 rc=0 全断言通过，作为回归守卫长期保留。

局限（如实记录）：二进制被覆盖前未能做逐模块二分，「logging 调用路径」是
下游矩阵的钉面而非行级根因；若 22:14 形态的构建再次出现，该守卫脚本首行
即崩（rc=134 零输出），与根因签名一致。

## 验证

- 守卫脚本 rc=0（22:44 构建）；下游此前 rc=134 的两个脚本
  （web_search 解析 UT、vscode host 握手 UT）同构建下全部转绿。

## 复现命令

```
# 22:14 形态构建上：
al tests/logging/test_asan_late_interceptor_native_dlopen.al   # → rc=134 SIGABRT
# 修复后（22:44+）：
al tests/logging/test_asan_late_interceptor_native_dlopen.al   # → rc=0 守卫通过
```
