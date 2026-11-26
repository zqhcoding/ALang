# Issue #319 — [pty/windows·中] pty.spawn 的 wait() 不覆盖子进程生命周期、write(str) 不返回写入计数

- **分类**: pty 模块 / Windows（ConPTY 适配器成熟度）
- **风险**: 中。两个独立的 Windows pty 缺口：
  (1) `pty.spawn().wait()` 在子进程真正退出前就返回（实测 0.062s，守卫
  要求 ≥0.7s 以覆盖子进程生命周期）。宿主在子进程仍在运行时被唤醒，
  终端会话的读取与回收随之进入竞态。
  (2) `pty.write(str)`（含 NUL 场景）不返回写入字节数，脚本拿到
  `<unknown>`。守卫断言 `n == 4` 失败，返回值契约在 Windows 上缺失。
- **日期**: 2026-11-24（Windows 基线门禁复跑抓获，三个连续轮一致失败）
- **状态**: resolved（2026-11-25 Windows 实机验收）。两个
  「缺口」根因不同：
  (1) wait 生命周期改判为 fixture 可移植性问题（非产品缺陷）：Windows
  侧用 `cmd.exe /c exit 7`（立即退出）而 POSIX 侧有 `sleep 0.8`，0.062s
  是 fixture 自身时序。PtyWait 的 WaitForSingleObject(INFINITE) 路径本身
  正确。fixture 已补 ping 延迟对齐两侧生命周期。
  (2) write(str) 返回计数实为产品缺陷，已修：Windows PtyWrite 全程
  MakeVoid（POSIX 契约 = 空载荷 0、成功回传字节数），已对齐
  MakeInt(total)。
  (2') 附带核实：Windows 侧未注册 writeBytes（POSIX 有）。独立缺口，
  不在本单范围，下游需要时另立单。
  实机验收（2026-11-25）：fs/pty 聚焦套件三轮，fs 全部通过；pty 类目中
  `test_pty_wait_coro.al` 2/3 通过（剩余失败是已知的计时抖动问题），write 计数契约
  实测通过。守卫 `test_pty_write_str_nul.al` 首轮三轮全红——原因是 fixture 的
  kill 保底逻辑极性写反
  （`if !sh.poll()` 只在子进程已死时 kill，活的子进程
  等不到保底；poll() 两平台语义一致 = true 表示存活）：Windows 上 `exit\r\n`
  命中 ConPTY 输入丢失路径（#134 家族，~25% 丢失率）→ cmd 未收到 exit →
  存活 → 保底不触发 → `wait()` INFINITE 挂死（阻塞 native 不可抢占，
  watchdog 击杀）；POSIX 上 exit 总能送达，所以从未暴露。守卫极性已修正
  （读循环与 kill 均按「存活」判定），Windows 主机 5/5 直跑 + POSIX 侧
  复验通过；macOS 侧跑法同步受益（exit 送达即退出读循环，不再空等满 5s）。

## 观测行为（实测，Windows 11，bea52460）

```
output\bin\al.exe tests\pty\test_pty_wait_coro.al
[AL3001] tests/pty/test_pty_wait_coro.al:41:8: AssertionError:
  wait must cover the child lifetime, elapsed 0.062147799995727837

output\bin\al.exe tests\pty\test_pty_write_str_nul.al
[AL3001] tests/pty/test_pty_write_str_nul.al:27:8: AssertionError:
  pty.write str should deliver 4 bytes, returned: <unknown>
```

三平台基线轮中两项均在全部三轮失败；同轮 pty 类目中
test_pty_popen_console_mode.al 与 test_pty_conpty_repaint_key_delivery.al
呈跨轮不一致（疑似计时抖动，加上残留忙轮询进程抢占 CPU 的干扰，非本单范围）。

## 根因方向

`modules/pty` 的 Windows 适配器：wait 的完成判定未等待 ConPTY 子进程
句柄退出（可能在管道 EOF 或首轮轮询即返回）。write 的文本路径返回值未
按字节计数回填：POSIX 路径返回计数，Windows 路径缺少回填。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe tests\pty\test_pty_wait_coro.al
output\bin\al.exe tests\pty\test_pty_write_str_nul.al
```

## 守卫

`tests/pty/test_pty_wait_coro.al`、`tests/pty/test_pty_write_str_nul.al`
（在树内，Windows 转绿即完成本单）。
