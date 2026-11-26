# Issue #88 — [设计评审] `open` 列于 §18.6 内建函数表却需先 import fs

- **分类**: 设计评审（内置函数归属边界），规格修订提案
- **风险**: 低
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 验收：所有者已定案并实现，守卫/探针转正）

## 复现测试用例

- 探针：未 import fs 时 `open("/path")` → 可捕获 RuntimeError（undefined symbol 形态）；SPEC §18.6 的 I/O 表明确列出 `open(path, mode)`，注记「fs.open 的别名（**需先 import fs**）」。

## 现象与业界对照

| 语言 | 文件打开入口 |
|---|---|
| Python | `open` 真内建，零导入 |
| Go | os.Open（模块函数，无内建别名，一致性好）|
| ALang | §18.6 表内的「内建」别名，但需要 import，两头都不靠 |

「内建函数无需导入」是 ALang 自身契约（§18.6/§7.5.7 内建占据最高解析优先级）；`open` 破例破坏该心智模型，且运行期错误（undefined symbol）发生在最常用的文件操作上，报错不指向「缺 import」。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.6 I/O 表 open 行（「需先 import fs」注记）与 §12.3.x fs 模块 open 行——同一函数两处记载、语义不同。

## 危害

低，但这是接口设计的自洽性缺口：内建表的一个成员不遵守内建规则。

## 修订提案（二选一）

a. **真内建**：`open` 从 fs 模块提升为 VM 内建（§18.6 表去除注记，与 Python 一致）；
b. **移出内建表**：§18.6 删除 open 行，仅保留 fs.open（对齐 Go 一致性），报错消息加引导「did you mean fs.open? (import fs first)」。
