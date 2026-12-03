# Issue #427: [vm·高] void 赋值后声明属性读取穿到 attrs hash 陈旧快照（inline cache 不缓存 void 槽）

- **分类**: VM 解释器（属性存储/读取路径）
- **风险**: 高（正确性：跨事件读取到历史状态，且陈旧对象可继续参与读写）
- **日期**: 2026-12-02
- **状态**: resolved（2026-12-03。修复落地，全部读取面统一为"声明属性的权威值在 flat 槽，void 是合法属性值"；守卫测试全轮转绿）

## 症状

对声明类属性先赋非 void 值、再赋 `void`，此后**任何首执行即 void 状态的读取站点**（方法内属性读）每次都返回赋 void **之前**的旧值，而非 void。旧值若为 dict/对象还能继续被读取方写入，形成"历史状态复活参与运算"。是否触发取决于哪些读取站点恰好首执行于 void 之后，因此上层应用表现为时序相关的间歇性状态错乱。

## 期望与实际

期望：`attr = void` 后读取返回 void（flat 槽是声明属性的权威存储）。
实际（修复前）：返回 `attrs` hash 里 `LazyPopulateAttrs` 预填的赋 void 前快照。

复现（红态提交，退出码 1；fresh compile 下确定性 3/3）：

```
output/bin/al tests/class/test_class_void_store_stale_hash.al
```

守卫文件：`tests/class/test_class_void_store_stale_hash.al`（修复后转绿，作为永久回归守卫保留）；家族守卫：`tests/class/test_class_void_store_read_surfaces.al`。

## 调度/缓存模式图谱（修复前）

| 运行形态 | 结果 |
|---|---|
| fresh compile（直跑或套件默认轮首轮） | stale（复现，红） |
| 套件后续轮次（加载 `.alc` 缓存字节码） | clean（不复现） |

**机制解释（修复时确认）**：fresh compile 的类体内 store 站点带编译期 `symIdxToFlatAttrIndex` 记录，`InstStoreAttr` 走编译期 flat 快路只写 flatAttrs（不填运行时 IC、不写 hash）；而 `.alc` 缓存代码不含该映射（未序列化），store 落到通用路径，顺带填充运行时 IC 并写 hash。缓存轮的读取命中被 store 意外预热的 IC，直接返回 flat 槽的 void——碰巧正确。fresh 轮 IC 从未预热，冷站点每次穿透到 hash 陈旧快照。即缓存路径正确纯属偶然，两条路径的读取语义本应收敛。

## 根因链（源码级，修复前）

1. **快照**：`dir()/vars()/len()` 等内建对对象调用 `LazyPopulateAttrs`（`ops/class_ops.cc`），把全部 flat 槽按"缺失才 Insert"一次性拷入 name-keyed 的 `attrs` hash。
2. **store 不入 hash**：声明属性的 `attr = void` store 只写 `flatAttrs` 槽为 `SlotVoid`，不更新也不清除 `attrs` hash。
3. **读路径 void 落 hash**：IC 命中路径带接收者类守卫直接返回 flat 槽（void 也正确）；IC miss 扫描路径匹配到声明槽后仅缓存并返回非 void 槽，`SlotVoid` 走 break 落到 hash 查找，且 void 槽不写 IC，站点永不预热，此后每次读取都命中 hash 里的陈旧快照。
4. hash 查找命中第 1 步的快照 → 返回赋 void 前的值。

时序依赖的来源：哪些读取站点"首执行"发生在 void 写之后由上层事件顺序决定；首执行于非 void 期的站点已预热、读取正确——同一属性在不同站点的读取可能一活一陈。

## 真实世界影响

AUI MarkdownEditor（FA 宿主）：源码模式退出清空 `_curRaw`/`_sourceText`，后续事件派发经冷站点读回清空前的 `{line:0,col:0}`，End 键在其上写 col 后输入路径按 raw 态取 `node["text"]`，而光标块已是指向段落的新状态 → `KeyError: text` 崩溃（约 70% 复现，随宿主其它组件的行为时序漂移）。AUI 层（UT/自有 e2e）因事件序列不触发冷站点组合而无法复现。发现路径：宿主 shell 场景的 pty e2e 间歇崩溃，宿主内插桩定位到"无作者写入"签名后以基类调用二分锁定触发面，再按本单机制写出独立最小复现。触发命令 `output/bin/al tests/class/test_class_void_store_stale_hash.al`（默认模式，无 JIT 参与；`--jit=disable` 同样复现）。

## 家族面（修复审计扩展出的同族隐患，均已修复）

同一"hash 里声明属性条目是快照、store 不失效"的根因，波及所有直接读 hash 的读取面：

| 读取面 | 修复前行为 | 修复后行为 |
|---|---|---|
| 解释器 `LoadAttr` IC miss 扫描 | void 穿透 hash 陈旧快照（本单） | 声明属性 void 直接返回 void，并预热运行时 IC |
| `getattr` / `hasattr`（`FindObjectAttr`/`HasObjectAttr`） | flat 扫描跳过 void 后落 hash → 陈旧值/陈旧 true | flat 槽权威：void 返回 void/true，delattr 后的 invalid 槽返回缺失 |
| `vars()` / `dir()` / `len()`（`LazyPopulateAttrs`） | 一次性快照，store 后值陈旧 | 刷新式镜像（Insert 覆盖既有条目），任何 store 后的枚举都是现值 |
| 原生 API `GetAttr`（`ApiGetAttr`） | hash 先查，陈旧快照遮蔽声明字段 | 声明字段（`FlatFieldOn`）先查，void 字段返回 void |
| 原生 API `SetAttr`（`ApiSetAttr`/`Borrow`） | 只写 hash，宿主对声明字段的写入对 ALang 读不可见 | 经 `SetObjectAttr` 走 flat 优先，与解释器 store 同一纪律（含环插入探针、弱属性包装） |
| 协程 `co obj.Method()` 的属性可调用回退（`spawn.cc`） | 只查 hash，方法槽陈旧 | 经 `FindObjectAttr` flat 优先解析 |
| delattr 后经预热 IC / 融合站点读取 | 返回裸 `SlotInvalid` 作为值（IC 与编译期快路、融合路径均无类型检查） | invalid 槽穿透到按名解析，按属性缺失处理（AttributeError/默认值） |
| `setattr` 内建对声明弱属性 | 直写裸值，弱包装丢失（强边代替弱边） | 与 store 指令同一弱包装纪律 |

## 语义决策（本次修复一并锁定）

void 是合法的属性值，声明属性自实例化起存在、直到被 `delattr` 删除：

- 声明属性值为 void：所有读取面（属性访问、`getattr`、`hasattr`、`vars`、`dir`、原生 API）一致返回 void / true。
- `delattr` 删除后：读取抛 `AttributeError`、`hasattr` false、`getattr` 三参形态返回 default；重新赋值恢复存在。
- 动态属性存 void：同样 void 是值（修复前 `hasattr` true 与 `getattr` 报错自相矛盾，已统一）。
- `SlotInvalid` 是唯一的"属性不存在"标记。

一个关键甄别点：继承嵌套类名会拷入派生类符号池并占一个 void 占位槽（`RunClassInit` 对未存储符号填 void）。读取时按"该名是否为类属性（`classAttrNames`）"甄别——是属性则 void 即值；不是属性（嵌套类占位）则穿透到 hash/继承链揭示基类嵌套类。该甄别覆盖四条 flat 读取路径（编译期快路、运行时 IC 命中、IC miss 扫描、融合 `LoadAttrImm`/`LoadLocalAttrImm`/`LoadAttrReturn`）。

## 修复面（文件级）

- `lang/c/vm/core/ops/attr.cc`：IC miss 扫描对声明属性 void 直接返回并预热 IC；编译期快路、IC 命中、融合 `InstLoadAttrImm` 对 invalid/非属性 void 穿透。
- `lang/c/vm/core/ops/call.cc`：`FindObjectAttr`/`HasObjectAttr` flat 优先、void 即值；融合 `InstLoadLocalAttrImm`/`InstLoadAttrReturn` 同一读取纪律；`SetObjectAttr` 补弱属性包装与 flat 路径的 GC 记账。
- `lang/c/vm/core/ops/class_ops.cc`：`LazyPopulateAttrs` 改为刷新式镜像。
- `lang/c/vm/module_api.cc`：`ApiGetAttr` 声明字段先查；`ApiSetAttr`/`ApiSetAttrBorrow` 经 `SetObjectAttr` 走 flat 优先。
- `lang/c/vm/core/coro/spawn.cc`：方法名回退解析经 `FindObjectAttr`。
- `lang/c/vm/vm.h`：新增 `VoidFlatSlotIsAttrValue` 甄别助手；`FlatFieldOn` 跳过 invalid 槽；属性反射助手移入 public 段（原生桥与协程 spawn 需要）。
- SPEC 同步：§7.4.2 属性存储规则、§15.2/§16.2 `getattr`/`hasattr` 行、§22 原生 API `GetAttr`/`SetAttr` 行；`tests/SPEC/7_class/4_attribute/2_modify/` 增加 void 用例。

## 验证

- `output/bin/al tests/class/test_class_void_store_stale_hash.al` → `RESULT clean`，退出码 0（fresh compile，先删 `tests/class/.alc`）。
- `output/bin/al tests/class/test_class_void_store_read_surfaces.al` → PASS，退出码 0。
- `bash tests/run.sh --only class,builtin,module --double --fresh` → 147/147 × 2 轮（fresh compile + cache load）全绿，无跨轮不一致。
- `bash tests/run.sh --only coroutine,gc,jit,void,native_module --fresh` → 362×3、202、75×3 全绿。
- SPEC 章节：`tests/SPEC/7_class`（34/34）、`tests/SPEC/15_builtin_functions`（28/28）直跑全绿。

## 相关已知问题

- issue #426 第 3 点（JIT LoadAttr class 翻转重定向）：同属属性槽读路径的接收者/布局判别家族，但那是 JIT 记录路径；本单为解释器主路径，独立成立。JIT 录制路径只跟踪 int/float 的 flat 读取（void 中止录制），与本单修复面无交集，未改动。
- `tests/class/test_attr_imm_layout_fallback.al`（stale layout 回退守卫）：跨模块字节码缓存陈旧布局；本单为同进程 fresh compile，机制不同。
