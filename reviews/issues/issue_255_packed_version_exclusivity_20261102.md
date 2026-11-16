# Issue #255 — [cli/参数面] 打包程序 `--version` 与其他终结动作组合时静默以 `--version` 获胜

- **类目**：cli / 参数解析（SPEC §17.5 契约与实现不一致）
- **风险**：低（误用即显式打印版本，无破坏性行为；但违反 SPEC 声明的互斥契约）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：tests/ut/cli/test_self_extract.cc 随套件 UT 段绿；状态行 2026-11-16 审计对齐）
- **复验**：2026-11-02 由双语 SPEC 等价性审计的实机验证环节发现并当场探测确认。

## 现象（实测）

SPEC §17.5（双语一致）声明：`--install` / `--uninstall` / `--version` 三个终结动作
**互斥**，且不能与其他任何参数同时给出。实现只强制了两类排斥：

- `--install` ↔ `--uninstall` 互斥（`options.cc:455-458`）；
- 终结动作 ↔ 其他参数互斥（`options.cc:459-462`）。

而 `--version` 与另一终结动作**成对出现时静默按 `--version` 处理**：

```bash
./app --version --install    # 打印 "<tag> <version>" 并退出 0（未报错、未安装）
./app --version --uninstall  # 同上
```

e2e 覆盖了 `--install --uninstall` 互斥与 `--version extra` 拒绝
（`tests/ut/cli/test_self_extract.cc:622-630`），未覆盖 `--version`+动作 的组合对。

## 影响

契约层面：用户依赖"三者互斥"编写脚本时，`--version --install` 不报错而静默降级
为版本打印，安装意图被无声丢弃。无数据破坏。

## 根因方向

`lang/cli/options.cc` `GetOptionsSfx`：`--version` 的识别优先于成对终结动作
校验，命中即短路返回，未检查其余保留动作是否同时在场。

## 修复方向

二选一：(a) `GetOptionsSfx` 补成对拒绝（`--version` 与 `--install`/`--uninstall`
同现时报错），并补 e2e 断言；(b) 若认为"version 优先"是合理语义，则修订 SPEC
§17.5 双语措辞（"三者互斥" → "install/uninstall 互斥；version 优先"）。倾向 (a)，
与现有 `--install --uninstall` 拒绝行为对称。
