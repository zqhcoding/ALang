# tofix_issue_288 — macOS ASan 双运行时实例（已闭环）

- **状态**: resolved（2026-11-20 单一化落树并验收）
- **登记日期**: 2026-11-16
- **关联**: `issue_288_asan_dual_runtime_instance_20261116.md`；修复
  `7f3c9a7a1`

## 定案

打包步（fab392bd）把 sanitizer 运行时副本放进 lib/，并只对 libhttp/libhv
做 `@loader_path` 改写；主二进制与其余模块的 `@rpath` 依赖经各自 rpath
（`@executable_path` → CLT 目录）解析到 CLT 原件。结果任何 import http 的进程
同时加载两份运行时：CLT 原件一份，lib/ 副本一份。第二个实例初始化时自毁
（"Interceptors are
not working"）；带包装预载时出现的 ODR/BUS 退化是同一根源。

## 修复内容（build.sh）

- `libclang_rt.*` 副本目的地 lib/ → **bin/**（可执行文件旁）；
- `@loader_path` 改写循环**跳过** sanitizer 运行时（保留 `@rpath`）；
- al 调用路径去除库预载（运行时已是主二进制启动期依赖）；预载仅保留给
  外部宿主（python check_api）。

## 机制

布局内每个镜像（二进制 + 全部模块）的 LC_RPATH 均以 `@executable_path`
开头，`@rpath/libclang_rt.*` 统一解析到 bin/ 同一副本：单实例由构造保证，
运行时在进程启动期即驻留（先于任何 dlopen）。无 CLT 机器上打包产物依旧
自足（副本随 bin/ 分发）。dev 布局与自解压打包布局共用 collect_to_dir，
一并生效。

## 验收（macOS arm64 ASan 构建）

- logging 类目 16/16 三轮绿（此前 100% abort）；http+socket 75/75 四轮绿
  （含 stress 轮）——票据所述「三类目 ASan 验证能力实质丧失」解除；
- pty+coroutine 焦点回归 209/209 四轮绿（无回归）；
- 打包自解压：`--pack` 引 http+logging 的应用冷启动 exit 0（票据 rc=34304
  面消除）；
- 宿主 aui 快照 ASan 直跑（无预载、无符号链接变通）2/2 干净；
- release 构建烟测无扰动（无 sanitizer 产物，AL_RUN_ENV 为空）。

## 遗留

无。宿主侧 ASan 复现的环境性前置（#299 的排查路径）随本单解除。
