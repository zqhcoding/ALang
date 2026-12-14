# Issue #401: [cli·低] CLI 选项家族（缺值吞 flag/多余位置参数静默丢弃/-- 泄进 argv）

- **分类**: CLI 选项解析
- **风险**: 低（授权参数绑错值不报错；平台间行为分歧；argv 内容与预期不符）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，守卫与 CLI 聚焦回归通过）。

## 现象

1. 带值选项缺值时无条件取下一个 argv：`--allow-fs --allow-fs-write /data s.al` 把 `--allow-fs` 绑成 `--allow-fs-write`、`/data` 变成代码串——授权丢失且无诊断。
2. macOS/Windows 手解析在首个位置参数后丢弃后续位置参数（`al a.al b.al` 只跑 a.al；Linux argp 报 usage）；`--code X a b` 静默丢 a。
3. `--` 出现在中段（`al s.al y -- x`）按字面量进入 sys.argv；紧邻边界（`al s.al -- x`）则剥离——平台间/位置间不一致。

## 修复方向

缺值时下一个 token 以 `-` 开头即报 usage；多余位置参数报错（对齐 argp）；`--` 语义统一（首个 `--` 剥离、后续保留进 argv）并三平台一致。守卫：三形态 × 平台矩阵。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。三形态复核后两处修复、一处按规范定论，代码提交见本节末尾。

1. 缺值吞 flag：边界扫描器在绑定选项值前先检验下一个 token。形如 flag 的 token（`-` 开头且非负数）时，无裸值形态的选项（`--code`、`-o`、预算类）报 `option '<名>' requires a value` 并 exit 1；域授权类能力旗标（`--allow-fs`/`--allow-net` 及全部 allow/deny 列表旗标）改绑裸值（= 整域授权），并把 token 归一为 `--flag=` 形式使手写解析器与 argp 语义一致。原现象 `--allow-fs --allow-fs-write /data s.al` 现在绑定 allow-fs=全域 + allow-fs-write=/data + 脚本 s.al，授权不再丢失；`--code --silent` 一类无裸值形态的绑定被拒绝。`--max-heap -1` 的负数值仍合法。
2. `--code` 入口边界：`--code X` 与 `--code=X` 的代码串即入口程序，其后所有 token 一律是脚本参数（原实现把代码串后第一个位置参数留在解释器区被静默丢弃——`al --code X a b` 的 argv 只有 b）。脚本文件模式的位置参数转发与规范一致（`al s.al b.al` 的 argv 含 b.al），argp 的第二位置参数 usage 错误在共享边界扫描下不可达，跨平台一致。
3. `--` 语义：复核为规范已有结论行为——紧邻脚本参数起点的分隔符被 CLI 消费、中段分隔符原样保留（SPEC"命令行参数"章明文记录，两平台共享同一套边界扫描与收集代码，实测一致），不改实现，守卫锁定两形态。

附注：SPEC 门控矩阵的 udp 目的地用例此前"通过"依赖形态 1 的误绑（deny 规则被 --allow-net 吞掉后才偶然满足断言）；修复后 deny 规则真实生效，子夹具的绑定主机与探测目的地分离（绑 0.0.0.0、deny 127.0.0.1），用例意图（deny 胜出且不影响绑定步）得以真实验证。

验证：守卫 `tests/cli/test_cli_options_family.al`（九臂：裸值组合、非裸缺值拒绝、短选项、负数值、位置参数转发、--code 入口、两种分隔符形态）三轮绿；聚焦回归 cli+safety+SPEC 28/28 ×2 + 27/27 全绿。Linux argp 路径经共享扫描器获得同一行为，待远端 Linux 验证批次确认。
