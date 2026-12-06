# Issue #338: [CLI/扫描·中] --capability-scan 把 fs.open 只报 fs.read（写模式漏报）、把 http.staticFile 报成 net.connect

- **分类**: CLI 静态能力预扫描（`capability_scan.cc` 的 MapModuleCall 映射 × open 的 mode 授权）
- **风险**: 中（扫描清单是宿主授予 `--allow-*` 的依据，契约是"门控所需能力的超集"：`fs.open(path,"w")` 只报 `fs.read` 会让宿主仅授予读权限，运行时被门控拒绝（见票 333 的 mode 分类修复后，扫描与门控再次分叉）；`http.staticFile` 报 `net.connect` 既漏报 `fs.read`，又虚报了不存在的外连需求）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。`fs.open` 因运行时按 mode 分类而扫描不可见参数，保守同时报 `fs.read`+`fs.write`；`http.staticFile` 映射为 `fs.read`。回归：`tests/SPEC/20_governance/10_capability_scan/test_capability_scan_open_static.al`）

## 现象

```bash
$ al --capability-scan open_write.al
{"capabilities":[{"capability":"fs.read","source":"fs.open"}]}    # 缺 fs.write

$ al --capability-scan static.al
{"capabilities":[{"capability":"net.connect","source":"http.staticFile"}]}   # 错报，漏 fs.read
```

## 影响

- 依据扫描清单做授予的宿主（agent 沙箱前置检查）会欠授予（open 写模式被运行时拒绝）或错授予（staticFile 被当成外连需求）。
- 与门控判定（票 333/336 修复后）不一致，破坏"清单为超集"的契约。

## 根因方向

扫描基于 token，拿不到实参值：`open` 的 mode 与 `staticFile` 的本地语义都需要语义层知识。映射表按函数名单值归类，遇到"运行时才确定方向"的函数只能保守取并集。

## 修复方向（已落地）

- `fs.open`：报 `fs.read` + `fs.write` 两者（保守超集，注释说明按 mode 分类的原因）。
- `http.staticFile`：报 `fs.read`，不再落入 http 默认的 `net.connect`。
- 守卫固化三形状：open 双能力、staticFile 仅 fs.read（无 net.connect）、readFile 纯 fs.read。

## 复现

```bash
output/bin/al tests/SPEC/20_governance/10_capability_scan/test_capability_scan_open_static.al
```
