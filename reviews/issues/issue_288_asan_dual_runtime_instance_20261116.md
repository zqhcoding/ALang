# Issue #288: [build/asan] macOS ASan 构建存在双 sanitizer 运行时实例：libhttp 以 @loader_path 引用打包副本、其余模块与主二进制经 @rpath 解析 CLT 原件——logging 类目（stdlib logging 顶层 import http）在不带预载时整类 abort，带包装预载（verify_interceptors=0）时 BUS "nested bug"

- **分类**: 构建/打包 × ASan 运行时生命周期（sanitizer interceptor 安装）× 套件判据盲区
- **风险**: **中**——macOS ASan 构建上 logging（16 项）/http（~50 项）/socket（2 项）三类目在无预载直跑时 100% abort（"Interceptors are not working"，进程内第二个运行时实例初始化自毁）；在 build.sh 包装预载环境（DYLD_INSERT_LIBRARIES + verify_interceptors=0）下 logging 类目仍 BUS（"nested bug in the same thread"）。即当前 HEAD 上 **没有任何运行环境能让 logging 类目在 ASan 构建通过**——这三类目的 ASan 内存安全验证能力实质丧失；同时所有现行门禁都测不到它（ASan 聚焦门禁 11-11 轮的 16 类目不含 logging/http/socket；release 全量门禁无 ASan）。
- **日期**: 2026-11-16（审计轮执行聚焦门禁时当场发现；机制本体 fab392bd 于 2026-11-03 落树，先于 11-11 审计窗口）
- **状态**: resolved（2026-11-20 单一化落树 `7f3c9a7a1`：运行时副本移至 bin/ +
  全镜像 @rpath 统一解析；logging 16/16、http+socket 75/75 四轮绿、打包
  自解压冷启动 exit 0、宿主 aui ASan 免变通直跑——三类目 ASan 验证能力恢复）

## 观测行为（实测，2026-11-16 本机 macOS arm64 ASan 构建，HEAD c381833c）

1. **无预载直跑**：`output/bin/al tests/logging/test_basic_config.al` → rc=134，
   `Interceptors are not working. This may be because AddressSanitizer is loaded too late
   (e.g. via dlopen)`，崩溃转储 abort 栈全部落在运行时自身初始化冷路径
   （`AsanInitInternal.cold.1 → InitializePlatformEarly → Die → Atexit`）——**第二个运行时
   实例在初始化时自毁**。开发方 2026-11-16 六轮门禁的 checkpoint 状态文件记录同一失败形态：
   logging 16 项 + http ~50 项 + socket 2 项全 FAIL（68 项），与实测一致。
2. **包装预载环境**（与 build.sh ASAN_ENV 等价：
   `DYLD_INSERT_LIBRARIES=$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib)
   ASAN_OPTIONS=verify_interceptors=0:detect_odr_violation=0`）：跳过 interceptor 自检后
   `AddressSanitizer: BUS on unknown address`（READ 高位野指针 + 空栈）→
   `nested bug in the same thread, aborting`。同一环境 2026-11-07 #276 验收时
   `tests/logging/test_asan_late_interceptor_native_dlopen.al` rc=0——包装环境下该形态在
   2026-11-07..11-16 窗口内从「被标志位抑制」退化为「BUS」。
3. **单一化判别（决定性实验）**：暂移打包副本 `output/lib/libclang_rt.asan_osx_dynamic.dylib`
   （fab392bd 的打包产物）+ 同上预载 → ASan 报错完全消失（BUS 不复现），测试推进到
   `stdlib/logging.al:16` 的 `import http` 因 libhttp 的 `@loader_path` 运行时依赖缺失而
   ImportError（预期，副本已移走）——**双实例即问题根源，VM 内存层面没有独立缺陷**。

## 根因（双机制叠加）

1. **运行时引用风格不一致（fab392bd，2026-11-03）**：为让打包产物在无 CLT 机器可加载，
   libhttp/libhv 的 sanitizer 运行时依赖改写为 `@loader_path/libclang_rt.asan_osx_dynamic.dylib`
   （build.sh 打包步注释「the packed layout must carry the runtime」），并经依赖捆绑步把 CLT
   的运行时副本复制进 `output/lib/`。其余原生模块（libos/libpty/…，otool 实测）与主二进制
   的依赖是 `@rpath/libclang_rt…`，经各自 rpath（`@executable_path` → CLT 目录）解析到
   **CLT 原件**。结果：任何加载 libhttp 的进程 = 主二进制启动时 CLT 实例 +
   libhttp 携带 `output/lib` 副本实例 = **两个 sanitizer 实例**。
2. **stdlib/logging.al 顶层 `import http`（d890d6d80 起）**：logging 源模块加载即连带
   libhttp.dylib → 双实例问题波及整个 logging 类目；http/socket 类目同理。
3. **同类受累场景（2026-11-16 追加）**：`tests/ut/cli`（self-extract 端到端打包件运行，
   冷启动 rc=34304 "Interceptors are not working"——打包布局把运行时放进
   `cache/sfxe2e-*/` 由模块 @loader_path 拉起，主程序启动时无运行时 → 晚装自毁；
   ut/cli 4 项失败同源）。

## 影响

- macOS ASan 构建上 logging/http/socket 三类目失去可运行的验证环境（无预载 abort、
  带包装 BUS）——这三类恰好是流式 I/O 与原生模块 UAF 的高发区（#271/#286/#287 均
  在其中），ASan 维度的守卫价值当前为零；
- 门禁盲区：ASan 聚焦门禁的常用类目集不含这三类；release 全量门禁不触发 ASan 问题；
  开发方 11-16 全量尝试的 68 项失败被按「环境性」归档并缩小绿门禁范围（pty,coroutine,
  socket 四轮），这几类目从此没有门禁覆盖。

## 复现命令

```bash
# ASan 构建（build.sh -A，本仓库构建状态保持规程）
# ① 无预载直跑——整类目 abort
output/bin/al tests/logging/test_basic_config.al          # rc=134, "Interceptors are not working"
# ② build.sh 包装等价环境——BUS "nested bug"
DYLD_INSERT_LIBRARIES=$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib) \
  ASAN_OPTIONS="verify_interceptors=0:detect_odr_violation=0" \
  output/bin/al tests/logging/test_basic_config.al        # rc=1, BUS → nested bug
# ③ 单一化判别——暂移打包副本 + 预载：ASan 面消失（仅余 libhttp @loader_path 缺副本的 ImportError）
mv output/lib/libclang_rt.asan_osx_dynamic.dylib /tmp/rt_stash.dylib
DYLD_INSERT_LIBRARIES=$(clang -print-file-name=libclang_rt.asan_osx_dynamic.dylib) \
  ASAN_OPTIONS="verify_interceptors=0:detect_odr_violation=0" \
  output/bin/al tests/logging/test_basic_config.al        # ASan 不再报错；ImportError: @loader_path 副本缺失
mv /tmp/rt_stash.dylib output/lib/libclang_rt.asan_osx_dynamic.dylib
# 依赖证据
otool -L output/bin/al | rg clang_rt          # @rpath → CLT 原件
otool -L output/lib/libhttp.dylib | rg clang_rt   # @loader_path → 打包副本（第二实例来源）
otool -L output/lib/libos.dylib | rg clang_rt     # @rpath → CLT 原件（对照：其余模块一致）
```

## 复现测试用例

- 现存守卫即复现：`tests/logging/test_asan_late_interceptor_native_dlopen.al`
  （#276 验收时 rc=0，现同一形态）——本单修复后该守卫与 logging 类目 16 项、http、
  socket 类目在「无预载直跑」与「build.sh 包装环境」双环境下必须全绿；
- 修复验收附加：`otool -L output/bin/al output/lib/*.dylib` 的运行时引用风格单一化
  核对（全部 @rpath 或全部 @loader_path 同一实例）。

## SPEC 引用

SPEC §26（构建与打包：ASan 产物布局）；docs/agents/tsan.md 的 macOS 预载纪律
（同族机制在 TSan 侧的既有约束）。

## 源码证据

- `build.sh` 打包步（Strategy 3，fab392bd）：libhttp/hv 的 sanitizer 运行时依赖
  `@loader_path` 化 + `cp -H` 副本入 `output/lib/`；
- 主二进制与其余模块：`-fsanitize=address` 驱动默认 rpath（CLT 目录）+ `@rpath`
  依赖（CMakeLists.txt ENABLE_ASAN 块，仅 add_compile/link_options，无实例统一逻辑）；
- `stdlib/logging.al:16` 顶层 `import http`（d890d6d80 起）——logging 类目到 libhttp
  的加载链。

## 修复方向（审计方已验证方向 ①，开发方裁量）

1. **引用风格单一化（首选）**：libhttp/libhv 恢复 `@rpath` 引用（与其余模块一致），
   打包副本仅随独立产物（standalone/打包布局）携带、不留在开发布局的
   `output/lib/`；或打包时同时把主二进制的运行时依赖重定向到同一打包副本
   （install_name_tool 变更 al 的 LC_*_DYLIB + rpath 序），保证「任意加载路径
   恰好一个实例」；
2. **build.sh 检测**：ASan 构建完成时自检 `otool -L` 运行时引用集合，发现双风格
   即 fail-fast（与依赖捆绑步的 stale-instrumented-object 守卫同风格）；
3. **判据补洞**：macOS ASan 门禁类目集补 logging/http/socket（修复前以
   verify_interceptors=0 + 预载 + 副本移除的单一实例环境过渡）。
