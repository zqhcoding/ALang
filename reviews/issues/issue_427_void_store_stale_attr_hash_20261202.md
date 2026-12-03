# Issue #427: [vm·高] void 赋值后声明属性读取穿到 attrs hash 陈旧快照（inline cache 不缓存 void 槽）

- **分类**: VM 解释器（属性存储/读取路径）
- **风险**: 高（正确性：跨事件读取到历史状态，且陈旧对象可继续参与读写）
- **日期**: 2026-12-02
- **状态**: open（2026-12-02，AUI MarkdownEditor 崩溃根因定位后立单；红态复现已提交至 tests/class/，套件在该测试转绿前保持红）

## 症状

对声明类属性先赋非 void 值、再赋 `void`，此后**任何首执行即 void 状态的读取站点**（方法内属性读）每次都返回赋 void **之前**的旧值，而非 void。旧值若为 dict/对象还能继续被读取方写入，形成"历史状态复活参与运算"。是否触发取决于哪些读取站点恰好首执行于 void 之后，因此上层应用表现为时序相关的间歇性状态错乱。

## 期望与实际

期望：`attr = void` 后读取返回 void（flat 槽是声明属性的权威存储）。
实际：返回 `attrs` hash 里 `LazyPopulateAttrs` 预填的赋 void 前快照。

复现（**红态提交**，退出码 1；fresh compile 下确定性 3/3）：

```
output/bin/al tests/class/test_class_void_store_stale_hash.al
RESULT stale raw={line: 0, col: 0}    exit=1   （期望 RESULT clean，exit=0）
```

复现文件：`tests/class/test_class_void_store_stale_hash.al`——按红状态提交的严格断言（stale 分支 `exit(1)`），VM 修复落地后自动转绿，作为永久回归守卫保留。

**调度/缓存模式图谱**（修复者的额外诊断数据）：

| 运行形态 | 结果 |
|---|---|
| fresh compile（直跑或套件默认轮首轮） | stale（复现，红） |
| 套件后续轮次（加载 `.alc` 缓存字节码，`AL_CO_MN=0` 单 worker / `AL_CO_MN=2` 并行） | clean（不复现） |

即缺陷只在 fresh compile 的读取路径成立；缓存加载路径的属性解析走了不同分支。修复时两路径都需核对（缓存路径现状恰好正确，但机制上不应依赖该差异）。

## 根因链（源码级）

1. **快照**：`keys()/dir()/len()` 等内建对对象调用 `LazyPopulateAttrs`（`ops/class_ops.cc:974`），把全部 flat 槽一次性拷入 name-keyed 的 `attrs` hash（仅当缺失时 Insert，内容 = 调用时刻的快照）。
2. **void 写不入 hash**：`attr = void` 的 store 只写 `flatAttrs` 槽为 `SlotVoid`，不更新/清除 `attrs` hash（读路径注释自认："avoids stale attrs when a prior StoreAttr IC wrote to flatAttrs without updating the attrs hash"，`ops/attr.cc:397` 附近）。
3. **读路径 void 落 hash**：
   - IC 命中路径（`ops/attr.cc:382` 附近）带接收者类守卫并直接返回 flat 槽——**void 也正确返回**；
   - IC miss 扫描路径（`ops/attr.cc:414` 附近）匹配到声明槽后 `if (flatVal.Type() != SlotInvalid && flatVal.Type() != SlotVoid)` 才缓存并返回——**`SlotVoid` 走 break 落到 hash 查找**，且 void 槽不写 IC，站点永不预热，**此后每次读取都命中 hash 里的陈旧快照**。
4. hash 查找命中第 1 步的快照 → 返回赋 void 前的值。

时序依赖的来源：哪些读取站点"首执行"发生在 void 写之后由上层事件顺序决定；首执行于非 void 期的站点已预热、读取正确——因此同一属性在不同站点的读取可能一活一陈（真实环境观察到同一行内 `_curRaw` 读陈旧、`_sourceText` 读活性的混合形态）。

## 真实世界影响

AUI MarkdownEditor（FA 宿主）：源码模式退出清空 `_curRaw`/`_sourceText`，后续事件派发经冷站点读回清空前的 `{line:0,col:0}`，End 键在其上写 col 后输入路径按 raw 态取 `node["text"]`，而光标块已是指向段落的新状态 → `KeyError: text` 崩溃（约 70% 复现，随宿主其它组件的行为时序漂移）。AUI 层（UT/自有 e2e）因事件序列不触发冷站点组合而无法复现。

## 相关已知问题

- issue #426 第 3 点（JIT LoadAttr class 翻转重定向）：同属属性槽读路径的接收者/布局判别家族，但那是 JIT 记录路径；本单为解释器主路径，独立成立。
- `tests/class/test_attr_imm_layout_fallback.al`（stale layout 回退守卫）：针对跨模块字节码缓存陈旧布局；本单为同进程 fresh compile，无缓存参与，机制不同。

## 修复方向

- 主修：IC miss 扫描路径对**已声明的**属性槽（symInternIds 命中）遇 `SlotVoid` 直接返回 void（声明属性的权威值在 flat 槽），不再落到 hash；hash 仅供动态属性与继承嵌套类/常量查找使用。
- 兜底（可选双保险）：`StoreAttr` 写 `SlotVoid` 时同步清除 `attrs` hash 中的同名条目（若有）。
- 附带核对：`.alc` 缓存加载路径为何不走该分歧（套件模式轮实测 clean）——确认其属性解析与 fresh 路径最终收敛到同一语义。
- 守卫：`tests/class/test_class_void_store_stale_hash.al` 即红态守卫，修复后自动转绿；另补一条"void 写后经热站点读取"的正向守卫（现 IC 命中路径已正确，防回归）。

## 环境上下文

- 触发命令：`output/bin/al tests/class/test_class_void_store_stale_hash.al`（默认模式，无 JIT 参与；`--jit=disable` 同样复现）。
- 发现路径：AUI 仓 MarkdownEditor 的 pty e2e（宿主 shell 场景）间歇崩溃，AUI 内插桩（实例编号/读写日志）定位到"无作者写入"签名后在 AUI 仓内以基类调用二分锁定触发面，再按本单机制写出独立最小复现。
