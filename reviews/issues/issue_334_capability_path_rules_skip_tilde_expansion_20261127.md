# Issue #334: [CLI/门控·高] 门控路径规则不做 ~ 展开：授权可放大、拒绝清单可被 ~/ 拼写绕过

- **分类**: CLI 能力门控（`CanonicalizePath` 路径模型 × fs `ResolvePath` 语义分叉）
- **风险**: 高（`--permission` 门控下，fs 写路径会展开 `~`/`~user`，而门控的路径判定不展开：授予 cwd 即等价授权了经 `~/...` 到达 home 的写入（**授权放大**）；`--deny-fs=<home>` 对 `~/x` 拼写完全失效（**拒绝清单绕过**）。fs 与 os 的 chDir/chmod 也经该判定，语义需要统一）
- **日期**: 2026-11-27
- **状态**: fixed（2026-11-27。`CanonicalizePath` 在 weakly_canonical 之前按 fs 模块同款规则展开 `~`/`~user`（HOME/USERPROFILE/getpwnam_r），操作路径与存储的规则路径两侧统一。回归：`tests/SPEC/20_governance/3_capability_gates/test_capability_fs_tilde.al`）

## 现象

fs 模块的所有路径入参先经 `ResolvePath`：`~/x` 用 `getenv("HOME")`（Windows `USERPROFILE`）、`~user/x` 用 `getpwnam_r` 展开后才落盘。门控的 `CanonicalizePath` 只做 weakly_canonical，`~` 被当作字面目录名参与 cwd 拼接：

```bash
# 仅授予脚本目录的运行中：
output/bin/al --permission --allow-fs-write=<script-dir> child.al
# child.al: fs.writeFile("~/escape.txt", ...) —— 判定路径 <script-dir>/~/escape.txt 在授予内，
# 实际写入 $HOME/escape.txt，越过了授予边界

# 拒绝清单失效：
output/bin/al --permission --allow-fs-write=/ --deny-fs=$HOME child.al
# child.al: fs.writeFile("~/escape.txt", ...) —— 判定路径不含 $HOME，deny 不命中，写入成功
```

## 影响

- 授权放大：任何覆盖 cwd 的 `--allow-fs*` 授予，经 `~/` 拼写即可触达 home（cwd 常是 home 的子目录，放大面取决于布局）。
- 拒绝清单绕过：`--deny-fs=<home>`（含 revoke 语义的非门控运行，revoke 列表激活时同样走该判定）对 tilde 拼写完全不生效。
- 同一分叉还影响规则侧：`--allow-fs=~/dir` 形式的规则永远不会命中。

## 根因方向

门控与被守卫操作各自做路径归一化，两侧对 `~` 的处理不对称。凡是"判定用一条路径模型、执行用另一条"的组合都会产生这类错位（参见 fs.open 按 mode 分类、udpSendTo 参数下标两票，同族缺陷）。

## 修复方向（已落地）

`CanonicalizePath` 在 weakly_canonical 之前调用 `ExpandTildePrefix`：`~` → HOME（Windows 回退 USERPROFILE）、`~user` → getpwnam_r 的 pw_dir；无法解析（HOME 未设、用户不存在）保持字面拼写，两侧行为一致。规则路径与操作路径走同一展开，判定与落盘重新对齐。

## 复现

```bash
# 修复前：第 1/2 段断言失败（越界写入成功）
# 修复后：授予不放大、deny 优先、正确授予下的 tilde 写入照常落盘
output/bin/al tests/SPEC/20_governance/3_capability_gates/test_capability_fs_tilde.al
```
