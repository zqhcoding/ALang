# Issue #333: [CLI/门控·高] fs.open 被归类为只读能力：门控运行仅持 fs.read 即可经写模式句柄写入任意可读路径

- **分类**: CLI 能力门控（GateNativeCallStr 的 fs 函数分类 × open 的 mode 语义）
- **风险**: 高（`--permission` 门控运行下，仅授予 `--allow-fs-read` 的脚本可用 `fs.open(path, "w")` 打开句柄后经 `fh.write` 写入任何可读路径，完整绕过 `fs.write` 门控；`--max-fs-bytes` 配额同样被句柄写入绕过）
- **日期**: 2026-11-27
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_333_resolved.md`）。原状态记录：tofix（2026-11-27，待审计方验收。`GateNativeCallStr` 对 `fs.open` 按 mode 分类：含 `w`/`a`/`x`/`+` 强制 `fs.write` 检查，含 `r`/`+` 追加 `fs.read` 检查；SPEC §16.7 open 节与 §20.3 能力表同步。回归：`tests/SPEC/20_governance/3_capability_gates/test_capability_fs_open_write.al`）

## 现象

`GateNativeCallStr` 的 `kReadFns` 数组包含 `"open"`，`open` 一律按 `CheckFsPath(path, false)`（fs.read）检查。而 `fs.open` 支持 fopen 风格全部写模式（`w`/`wb`/`a`/`ab`/`x`/`r+`/`w+`/`a+`/`x+`）：仅持 fs.read 授权的门控运行中：

```bash
output/bin/al --permission --allow-fs-read=/tmp child.al
# child.al: fs.open("/victim/path", "w") + fh.write(...) —— 无 fs.write 授权，写入成功
```

句柄写入不走门控：`FsFileWrite`/`FsFileWriteBytes` 经 `RegisterObjectMethod` 注册为对象方法，其 `Slot::NativeFunc` 不携带 `NativeFuncExt`（无 `capModule`/`capFunc`），`GateNativeCallStr` 对 `ext == nullptr` 直接放行；`--max-fs-bytes` 配额检查（按 `capFunc` 匹配 `writeFile/writeBytes/appendFile`）同样覆盖不到句柄方法。

## 影响

- 门控模式（`--permission`/`--agent`）下 fs.write 授权形同虚设：只读授权即可创建/截断/追加任意可读路径（含经符号链接到达的路径——门控检查本身用 `CanonicalizePath` 做 deny-wins 前缀匹配，符号链接逃逸在检查侧是防住的，缺口在 open 的分类）。
- `--max-fs-bytes` 配额可经句柄写入绕过（残留项，见下）。

## 根因方向

`open` 的能力分类只看函数名，没有看 mode 参数。open 是写句柄的授权点（等价于 POSIX 层面拿到 fd），必须在打开时按 mode 分方向检查。

## 修复方向（已落地）

`GateNativeCallStr` 的 fs 分支对 `fn == "open"` 特判：`mode` 含 `w`/`a`/`x`/`+` → 强制 `CheckFsPath(path, true)`（fs.write）；含 `r`/`+` → 追加 `CheckFsPath(path, false)`（fs.read）；从 `kReadFns` 移出。

## 残留项（记录，非本票范围）

- 文件句柄的 `fh.write`/`fh.writeBytes`/`fh.truncate` 不计入 `--max-fs-bytes` 配额（对象方法无能力元数据）。配额是尽力而为的量级控制，open 时的授权已是安全边界；如需精确配额，需要给对象方法补充 `NativeFuncExt` 元数据并在句柄方法派发路径上累计写入字节。
- `os.chDir`/`os.chmod` 已按 fs.write 门控；`fs.walk` 等读族覆盖完整（14 读 + 12 写全在册）。

## 复现

```bash
# 修复前：仅持 fs.read 授权的 child 以 open(path,"w") 写入成功（无 CapabilityError）
# 修复后：同一 child 抛 CapabilityError（fs.write）
output/bin/al tests/SPEC/20_governance/3_capability_gates/test_capability_fs_open_write.al
```
