# tofix_issue_568 — shutdown 探针追加改二进制模式（#568）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_568_shutdown_probe_text_mode_append_20261224.md`

## 根因

见发现单。探针模块的 shutdown 回调以文本模式 `fopen(path, "a")` 追加行，MSVC CRT 把 `\n`
写成 `\r\n`，守卫按 `\n` 切分后行尾残留回车，顺序断言在 Windows 上确定性失败。

## 修复内容

`tests/native_module/api_probe_mod.cc` 的 `ShutdownAppend` 改为二进制追加（`"ab"`），并加注
说明。守卫测试文件与子夹具未改动。

## 守卫

`tests/native_module/test_api_probe_shutdown_callback.al` 即守卫：修复前 Windows 四轮全败，
修复后应全绿。

## 验证记录（2026-12-24）

- macOS：全量构建 RC=0，native_module 类目全绿。
- Windows（`8bb8bb90c` 全量轮）：守卫四个模式轮全部通过。上游同期以守卫侧 CRLF 归一另修同一现象（读回时替换），与本单的夹具侧二进制追加互补，两处修复同时在树。
- 一次中间 Windows 验证轮被宿主侧中断未取得结果，以终态轮为准。

## 审计方验收记录（2026-12-30）

守卫 `tests/native_module/test_api_probe_shutdown_callback.al` 在默认、单 worker、强制并行、stress 四种调度模式下通过。
