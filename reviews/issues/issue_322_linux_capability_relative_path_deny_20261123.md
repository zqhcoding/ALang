# Issue #322: [capability/Linux·高] 相对路径的 fs 门检查在 libstdc++ 下全部误拒：weakly_canonical 不解析 cwd，`--allow-fs` 路径 grant 全断（Linux 主机实机验证抓获）

- **分类**: 运行时（capability fs 路径检查 × 标准库平台差异），可用性缺陷
- **风险**: **高**。Linux 实机上任何**相对路径**的 fs 写/读在门控运行下一律
  CapabilityError（fail-closed，无安全危害，但全部门控 fs 场景不可用）；
  SPEC 门控配方表（agent 沙箱、只读执行）在 Linux 全部失效。macOS
  （libc++）不受影响：libc++ 的 `weakly_canonical` 对相对输入解析 cwd，
  libstdc++ 保持相对形态，两侧标准库行为分歧。
- **日期**: 2026-11-23（开发方 Linux 主机实机验证 SPEC 抓获）
- **状态**: **resolved（同会话修复）**（原立单号 #314 与同日开发者会话单撞号，2026-11-24 迁移为 #322；#314 归属类体成员访问初始化器泄漏单）

## 观测行为（Linux 主机实机，gcc 12.3 / libstdc++，release）

```bash
output/bin/al --permission '--allow-fs=/home/<user>/repo/alang' probe.al
# probe.al（cwd = repo 根）：fs.writeFile("probe.txt", "x")
#   → CapabilityError: capability 'fs.write' denied for 'probe.txt'（应允许）
# 同 grant + 绝对路径写 /home/<user>/repo/alang/probe.txt → 允许（对照）
# --allow-fs-write=（裸全域）→ 允许（对照）
```

C++ 底层探针（gcc 12 / libstdc++）：

```text
weakly_canonical("rel_probe.txt")  → "rel_probe.txt"   （不补 cwd）
weakly_canonical("sub/rel.txt")    → "sub/rel.txt"     （不补 cwd）
weakly_canonical("./rel2.txt")     → "/tmp/rel2.txt"   （显式 ./ 才解析）
weakly_canonical("/tmp/abs.txt")   → "/tmp/abs.txt"
```

（libc++ 同输入全部解析为绝对路径，macOS 验证因此从未暴露此问题。）

## 根因

`lang/c/vm/capability.cc` 的 `CanonicalizePath` 直接把输入交给
`weakly_canonical`；libstdc++ 对无 `./` 前缀的相对路径返回**相对形态**
（ec=Success 不走回退分支），结果与存储的绝对 allow/deny 目录前缀比对
永不匹配。修复：相对输入先显式拼 cwd 再 canonical 化（两标准库行为归一，
`std::filesystem::current_path` 失败时保持原输入走回退）。

## 影响范围

- 门控运行的 fs 相对路径写/读（capability.cc 全部 CanonicalizePath 消费：
  allow/deny 前缀比对、audit 记录）；
- SPEC `20_governance/3_capability_gates/test_capability_gates.al`（allow-fs
  臂，Linux 主机 首红信号）；net/env 门不受影响（域名/变量名不走路径 canonical 化）。

## 复现

```bash
# Linux（libstdc++，任意 gcc 版本）：
printf 'import fs\n<: fs.writeFile("probe.txt", "x")\n' > /tmp/probe.al
output/bin/al --permission '--allow-fs=<cwd>' /tmp/probe.al   # CapabilityError（缺陷）
output/bin/al --permission '--allow-fs=<cwd>' /tmp/probe.al   # 修复后 WROTE
```

## 复现测试用例

SPEC `20_governance/3_capability_gates/test_capability_gates.al`（allow-fs
臂即复现，无需新增守卫用例文件；Linux 主机 聚焦验证通过即为关单判据）。
