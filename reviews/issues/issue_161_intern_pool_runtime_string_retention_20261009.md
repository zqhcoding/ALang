# Issue #161 — [vm/GC/高] 唯一短运行时字符串经 MakeDataString 永久驻留 intern 池：fstr/str/repr 等 19 站点无界累积（不可回收 GC 根）

- **分类**: VM 内存管理（字符串驻留池策略 × 运行时数据字符串来源混淆）
- **风险**: **高**（无界内存增长：每条唯一短字符串泄漏一条；长驻进程/宿主（REPL、server、事件循环）以运行时字符串吞吐为速率线性涨 RSS，GC 永不回收、退出前不释放；可达面 = 所有 ≤256 字节运行时字符串）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（.env 钉阈值守卫 ×2 轮绿 + SPEC §22.5 + baselines 勘误）；原记录 2026-10-09：MakeDataString 去除 ≤256B Intern 分支，全量 StoreUnique——来源分离定案，运行时数据字符串不再进入驻留池；编译期常量/标识符/InternDeep 路径保持 Intern 不变。守卫 `tests/gc/test_gc_ex_payload_string_retention.al` 转绿：泄漏腿 +47MB → +32KB，GCSTATS str live 稳定 21；全量套件通过。SPEC §22.5 补驻留池适用范围说明）

## 现象

构建「唯一短运行时字符串」的 churn 循环中，进程驻留随迭代次数线性增长且任何 GC
轮次都放不掉；对照同形 concat（`+`）路径完全干净。

| 用例（各 300k 次迭代，AL_GC_THRESHOLD=5000） | RSS 增量 | GCSTATS str live |
|---|---|---|
| `d = %"payload-{i}"`（构建即弃，无 throw） | **+46.9 MB** | 随轮单调升（首个样本 ~5k → 尾样本 300k+，逐轮 +20k） |
| `throw %"payload-{i}"` + catch 200k | — | 2735 → 182615（10 轮单调，每轮 +20k） |
| 同上 600k（饱和检查） | — | 尾值 580k（~97% 全保留，无饱和迹象） |
| `d = str(i * 1.5)`（str() float 路径） | — | 222k+ |
| `d = str(%"x{i}")`（双层） | — | ~2 条/迭代（334k → 557k，fstr 与 str 各驻留一条） |
| `d = fstr(i)`（裸 fstr 内建） | — | 同泄漏（最小孤证） |
| **对照** `d = "ctrl-" + str(i)`（concat/StoreUnique） | **+2.5 MB**（slab 高水位，6 轮稳定） | str=3–4 |
| **对照** `d = str(i)`（str(int) 快路径/StoreUnique） | — | str=2 |

循环退出后的释放检查：f-string 300k 循环结束后，用「>100ms 合并窗口间隔 + 函数调用
safepoint」驱动 6 个真实 GC 轮次——str live 恒为 300009 一轮不降，**驻留是永久的**，
不是窗口期保留。（先前的 postchurn 复检曾误判「无后续 GC」：kMinGcIntervalMs=100ms
请求合并 + 紧循环内 barrier 不触发，使 dummy churn 循环零轮次；P6 探针以显式 sleep
隔轮后取到决定性时间线。）

## 泄漏形状（判别证据）

- **字符串路径二分**：f-string（fstr 内建）泄漏；concat `+`（BinaryAdd → StoreUnique，
  vm.cc:10248）干净——同一循环形状、同一量级。
- **str() 内部分叉**：str(int) 快路径（vm.cc:11733，StoreUnique）干净；str(float)/
  str(str) 走 ToString + MakeDataString（vm.cc:11747）泄漏。
- **长度边界**：驻留只对 ≤ kInternMaxLen=256 字节生效；>256 字节结果走 StoreUnique
  可回收——但长 f-string 表达式里**每个 ≤256 的分片子串**（fstr(expr) 结果、文本段）
  仍逐条驻留，含唯一计数器渲染的段即照常泄漏（p8 探针：>350 字节模板 + 350 段，每轮
  +11k live）。
- **throw 无关**：最初从异常路径压力测试发现（throw/catch churn 97% 保留），但
  build-and-discard 无 throw 循环同泄漏同量级——异常路径只是放大器（ExceptionInfo
  消息/payload 渲染额外走 MakeDataString），不是根因。DecRefChildStrings 的
  GcType_ExceptionInfo 空 case 被排除（保留与异常对象生命周期无关）。
- **跨帧/作用域无关**：模块级与函数内同形；循环退出后不释放（见上）。

## 复现测试用例

`tests/gc/test_gc_ex_payload_string_retention.al`（已落盘，RED 守卫：`.env` 钉
`AL_GC_THRESHOLD=5000`；`.expected` 钉终态 rc=0 + 两腿 growth 打印 + 完成行。当前
行为：唯一 f-string 腿 RSS +46.9MB → 断言命中 exit 1，`--only gc` 下 FAIL 记账；
对照 concat 腿稳定 +2.5MB（6 轮实测方差 <100KB），修复后应双双落回 <16MB 阈值内
转绿）。

## 复现

```bash
# 最小孤证：裸 fstr churn（唯一短字符串每迭代驻留一条）
cat > /tmp/fstr_min.al <<'EOF'
for i : range(200000) {
  d = fstr(i)
}
print("done")
EOF
AL_GC_THRESHOLD=5000 AL_GC_STATS=1 output/bin/al /tmp/fstr_min.al 2>&1 \
  | grep GCSTATS | tail -1   # str live 高位驻留

# GCSTATS 时间线（单调爬升逐轮可见）
AL_GC_THRESHOLD=5000 AL_GC_STATS=1 output/bin/al tests/gc/test_gc_ex_payload_string_retention.al
# leakGrowthKb=46944 → AssertionError, rc=1（RED）
```

## 根因

`VM::MakeDataString`（lang/c/vm/vm.h:3183）对 **≤256 字节（kInternMaxLen，vm.h:3191）**
的运行时字符串一律 `stringPool_.Intern()`；`GcStringPool::Intern`（lang/c/vm/gc.h:1190）
`GcRef + SetInterned` 后插入 `interned_` map——驻留字符串是**永不过期的 GC 根**
（sweep 一遍对 IsInterned 直接 keep-alive，gc.cc:400；`GcTraceAll` 全量 trace，
`Clear()` 仅在 VM 销毁时调用）。vm.h:3177-3182 的注释自证设计意图（「intern 池从不
evict，大运行时字符串不得入池」），但 256 字节的分界把**高频唯一短字符串**全数送进
了池：f-string 插值渲染、ToString、repr、readLine 输入行、JSON 字段值等运行时数据
与编译期常量/标识符共用同一驻留策略。

泄漏站点清单（`MakeDataString` 全部 19 个调用方，lang/c/vm/vm.cc）：
fstr 内建 11787、str() 慢路径 11747、str/容器 ToString 3474/3827/4074/14404、
repr 13317、readLine 家族 12113/12138/12172/12199、readRaw/解析 12486/12730/12757/
12920/12962/13034、字符串引号剥离 15916/16001、module_api.cc:294。受影响语义面：
插值、str()/repr()、stdin 逐行读取、按行解析、原生模块返回值——凡是「每次调用产出
不重复短字符串」的接口都是泄漏源。

**关键放大器**：f-string 是语言的推荐字符串构建方式（AGENTS.md 字符串构建约定 +
SPEC §16.8），而插值天然产出唯一短值（`%"item-{id}"`、`%"{host}:{port}"`）；日志、
模板、请求处理的常规写法即以每条消息一条的速率永久驻留。

## 期望

运行时数据字符串不应永久驻留。修复方向（任一或组合，需红方定案）：

1. **来源分离**（推荐）：MakeDataString 只服务「跨 VM/原生边界的短字符串去重」这一
   初始动机——改为**仅常量池/标识符路径**保留 Intern，运行时数据路径全量走
   StoreUnique；fstr/str/repr/readLine 等数据站点直接改 `stringPool_.StoreUnique`。
2. **驻留池可回收化**：interned_ map 增加引用计数感知——refcount 回落到仅池自持
   （1）时从池中摘除并解除 GC 根（需要处理 map 摘除时机与并发；`GcTraceAll`/
   sweep 的 keep-alive 语义同步修改）。
3. **配额/隔离**：保留驻留但给池设上限（LRU/TTL/字节预算），超限回落 StoreUnique。

选型注意：方向 1 改变短字符串去重性能特征（concat 热路径已证明 StoreUnique 的
分配代价可接受）；方向 2/3 动 GC 根语义，需同步评估 safepoint mark 路径与
DecRefChildStrings 的 `IsInterned` 短路（gc.cc:400/1006 等）。

## 下游影响

- 长驻宿主（http.server、事件循环、REPL、pool 持续执行）中一切常规字符串产出
  （日志行、请求键、读入行、插值消息）都是永久 RSS 棘轮：~60B/条、无上限、GC
  报表永远健康（live 对象计入 root 集合，不表现为泄漏对象）；
- 与 #143 的 live-floor 判据相互作用：驻留串计入 live，掩盖同池真实泄漏信号；
- 大批量文本处理（逐行 readLine 200MB 日志）在数据本身 ~200MB 之上额外驻留全部
  行内容，RSS 近乎翻倍且处理结束后不回落。
