# Issue #319 — [pty/windows·中] pty.spawn 的 wait() 不覆盖子进程生命周期、write(str) 不返回写入计数

- **分类**: pty 模块 / Windows（ConPTY 适配器成熟度）
- **风险**: **中**——两个独立的 Windows pty 缺口：
  (1) `pty.spawn().wait()` 在子进程真正退出前就返回（实测 0.062s，守卫
  要求 ≥0.7s 覆盖子进程生命周期）——宿主在子进程仍在运行时被唤醒，
  终端会话读取/回收随之竞态；
  (2) `pty.write(str)`（含 NUL 场景）不返回写入字节数，脚本拿到
  `<unknown>`——守卫断言 `n == 4` 失败，返回值契约在 Windows 上缺失。
- **日期**: 2026-11-24（Windows 基线门禁复跑抓获，三个连续轮一致失败）
- **状态**: **fixed（2026-11-24 红方拆解定性，待 Windows 实机验收）**——两个
  「缺口」一根因不同：
  (1) wait 生命周期**改判 fixture 可移植性问题**（非产品缺陷）：Windows
  臂用 `cmd.exe /c exit 7`（立即退出）而 POSIX 臂有 `sleep 0.8`，0.062s
  是 fixture 自身时序；PtyWait 的 WaitForSingleObject(INFINITE) 路径本身
  正确。fixture 已补 ping 延迟对齐两臂生命周期。
  (2) write(str) 返回计数**实为产品缺陷已修**：Windows PtyWrite 全程
  MakeVoid（POSIX 契约 = 空载荷 0、成功回传字节数），已对齐
  MakeInt(total)。
  (2') 附带核实：Windows 臂未注册 writeBytes（POSIX 有）——独立缺口，
  不在本单范围，下游需要时另立单。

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
呈跨轮不一致（疑似计时抖动 + 残留忙旋进程抢占 CPU 的干扰，非本单范围）。

## 根因方向

`modules/pty` 的 Windows 适配器：wait 的完成判定未等待 ConPTY 子进程
句柄退出（可能在管道 EOF/首轮轮询即返回）；write 的文本路径返回值未
按字节计数回填（POSIX 路径返回计数，Windows 路径缺回填）。

## 复现命令

```powershell
# Windows 主机，<checkout> 为仓库根：
cd <checkout>
output\bin\al.exe tests\pty\test_pty_wait_coro.al
output\bin\al.exe tests\pty\test_pty_write_str_nul.al
```

## 守卫

`tests/pty/test_pty_wait_coro.al`、`tests/pty/test_pty_write_str_nul.al`
（在树内，Windows 转绿即闭环）。
