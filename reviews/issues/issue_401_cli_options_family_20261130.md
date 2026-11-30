# Issue #401: [cli·低] CLI 选项家族（缺值吞 flag/多余位置参数静默丢弃/-- 泄进 argv）

- **分类**: CLI 选项解析
- **风险**: 低（授权参数绑错值不报错；平台间行为分歧；argv 内容与预期不符）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P4 批次）

## 现象

1. 带值选项缺值时无条件取下一个 argv：`--allow-fs --allow-fs-write /data s.al` 把 `--allow-fs` 绑成 `--allow-fs-write`、`/data` 变成代码串——授权丢失且无诊断。
2. macOS/Windows 手解析在首个位置参数后丢弃后续位置参数（`al a.al b.al` 只跑 a.al；Linux argp 报 usage）；`--code X a b` 静默丢 a。
3. `--` 出现在中段（`al s.al y -- x`）按字面量进入 sys.argv；紧邻边界（`al s.al -- x`）则剥离——平台间/位置间不一致。

## 修复方向

缺值时下一个 token 以 `-` 开头即报 usage；多余位置参数报错（对齐 argp）；`--` 语义统一（首个 `--` 剥离、后续保留进 argv）并三平台一致。守卫：三形态 × 平台矩阵。
