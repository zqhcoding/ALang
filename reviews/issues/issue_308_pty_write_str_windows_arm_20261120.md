# Issue #308: [pty/Windows·中] pty.write str 载荷（含 NUL）Windows 臂返回 `<unknown>`：#283 双平台修复在 Windows 上的实机断言失败

- **分类**: 原生模块 pty（Windows 臂 × str 分期修复 #283），实机断言失败
- **风险**: **中**。`pty.write` str 路径在 Windows 上返回非字节计数值
  （`<unknown>`），含 NUL 的 str 载荷按 #283 修复本应长度保全写入。Windows
  宿主（TUI/协议载荷）的 pty.write 返回值契约被破坏；NUL 后载荷是否截断
  亦未验证（返回值异常使断言先行失败）。
- **日期**: 2026-11-20（审计方 Windows 实机验证，#283 修复 11-13 晚于 11-07 上一次
  Windows 主机验证，Windows 臂从未实机跑过）
- **状态**: resolved（2026-11-25 并入 #319：Windows 实机 write 计数契约通过）

## 观测行为（实测，Windows 实机（Win11/MSVC release，HEAD `4f6573c71`）

```text
tests/pty/test_pty_write_str_nul.al:27: AssertionError: pty.write str should
deliver 4 bytes, returned: <unknown>
```

- Windows 主机聚焦套件三轮全红（稳定失败集成员）；
- macOS 同守卫 rc=0（#283 POSIX 臂完好）；
- `<unknown>` = pty.write 返回槽的渲染形态：Windows pty 写路径（ConPTY
  写支路）返回了错误占位/void/Invalid 槽而非字节计数。

## 根因方向

`modules/pty/pty_adapter.cc` PtyWrite 的 Windows 支路：#283 为 str 分期翻
转了 `LangSlot.strLen` 消费（malloc+memcpy 长度保全），Windows 臂的写入
计数返回（或错误分支）未同步，返回槽不是 int 字节计数。连带需验证：
写入本身是否长度保全（NUL 后字节是否达 slave）。

## 修复方向

Windows PtyWrite str 臂对齐 POSIX 语义：返回写入字节数（int）；失败抛
类型化错误而非异常槽返回；守卫（既有 `test_pty_write_str_nul.al`）在 Windows
臂通过即为验收门槛。

## 复现命令

```powershell
# Windows 主机：output\bin\al tests\pty\test_pty_write_str_nul.al   # rc=1
# macOS：output/bin/al tests/pty/test_pty_write_str_nul.al  # rc=0
```

## 复现测试用例

`tests/pty/test_pty_write_str_nul.al`（#283 提交入库的守卫本体，无改动）。

## SPEC 引用

SPEC §12.3.11（pty write 语义）、§20.6（strLen 分期契约，#283 同步行）。

## 源码证据

`modules/pty/pty_adapter.cc` PtyWrite Windows 支路（返回槽形态待开发方行级
定位）。
