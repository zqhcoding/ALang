# 568 — [测试基建/中] Windows 上 OnShutdown 守卫确定性判负：探针模块以文本模式追加，\n 写成 \r\n

- **分类**: 测试基建（api_probe 探针模块的 shutdown 回调夹具）
- **风险**: 中（Windows 全量轮四轮全败的确定性误报；守卫行使的 OnShutdown 契约本身正常）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机，树 `4c0e6b3ef` 全量轮，TESTS_RC=1）

`tests/native_module/test_api_probe_shutdown_callback.al` 在四个模式轮全部判负：
`AssertionError: the last registered callback runs first, got: second`（守卫第 44 行）——
消息插值显示 `lines[0]` 渲染为 "second"，比较却失败，是行尾携带不可见的回车。

## 根因

探针模块的 shutdown 回调以 `std::fopen(path, "a")` 追加行（tests/native_module/api_probe_mod.cc
的 `ShutdownAppend`）。MSVC CRT 的文本模式把 `\n` 写成 `\r\n`；守卫以
`fs.readFile(target).rstrip("\n").split("\n")` 读回，行尾残留 `\r`，两条顺序断言都失败。
POSIX 上文本模式与二进制模式相同，缺陷本机不可见。

## 修复

追加打开模式改为 `"ab"`（二进制追加），与守卫的 `\n` 切分契约一致。守卫测试文件本身未改动。

## 复现命令

Windows 主机：`powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\run.ps1 -only native_module -fresh`。

## 验证

macOS 全量构建与 native_module 类目全绿（共享代码，本机覆盖）；Windows 以修复后验证轮为准
（随后补记）。
