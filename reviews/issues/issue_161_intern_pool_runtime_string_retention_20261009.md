# Issue #161: [vm/GC/高] MakeDataString 把唯一的短运行时字符串永久留在 intern 池：fstr/str/repr 等 19 处调用点无界累积（成为不可回收的 GC 根）

- **分类**: VM 内存管理（字符串驻留池策略与运行时数据字符串来源没有区分）
- **风险**: **高**（内存无界增长：每产生一条唯一的短字符串就泄漏一条。长时间运行的宿主进程（REPL、server、事件循环）里，RSS（Resident Set Size，常驻内存占用）随运行时字符串的处理条数线性上升，GC 从不回收，进程退出前也不释放。受影响的是所有长度 ≤256 字节的运行时字符串。）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 审计方验收通过：.env 固定阈值的守卫用例连跑 2 轮全部通过，SPEC §22.5 与 baselines 同时勘误。2026-10-09 的原记录：MakeDataString 去掉 ≤256B 的 Intern 分支，运行时数据字符串全部改走 StoreUnique，即按来源分离定论，运行时数据字符串不再进入驻留池；编译期常量、标识符、InternDeep 路径继续用 Intern。守卫 `tests/gc/test_gc_ex_payload_string_retention.al` 转为通过：原先泄漏的那条路径 +47MB 降到 +32KB，GCSTATS str live 稳定 21；全量套件通过。SPEC §22.5 补充了驻留池的适用范围说明）

## 现象

在构建「唯一短运行时字符串」的 churn（反复创建并丢弃对象）循环里，进程占用的内存随迭代次数线性增长，任何 GC 轮次都释放不掉。作为对照，形状相同的 concat（`+`）路径完全干净。

| 用例（各 300k 次迭代，AL_GC_THRESHOLD=5000） | RSS 增量 | GCSTATS str live |
|---|---|---|
| `d = %"payload-{i}"`（构建即弃，不抛异常） | +46.9 MB | 逐轮单调上升（首个样本 ~5k，最后一个样本 300k+，每轮 +20k） |
| `throw %"payload-{i}"` + catch 200k | — | 2735 → 182615（10 轮单调上升，每轮 +20k） |
| 同上 600k（饱和检查） | — | 尾值 580k（~97% 全保留，没有饱和迹象） |
| `d = str(i * 1.5)`（str() float 路径） | — | 222k+ |
| `d = str(%"x{i}")`（两层嵌套） | — | ~2 条/迭代（334k → 557k，fstr 与 str 各驻留一条） |
| `d = fstr(i)`（直接用 fstr 内建） | — | 同样泄漏，这是最小复现 |
| 对照 `d = "ctrl-" + str(i)`（concat/StoreUnique） | +2.5 MB（slab 高水位，6 轮稳定） | str=3–4 |
| 对照 `d = str(i)`（str(int) 快路径/StoreUnique） | — | str=2 |

循环退出后的释放检查：f-string 300k 循环结束后，用「间隔大于 100ms 的合并窗口加函数调用 safepoint」驱动 6 个真实 GC 轮次，str live 停在 300009 一轮都不降。驻留是永久的，不是排队清空期间的临时保留。（此前一次循环后的复检曾误判为「后面没有 GC」：kMinGcIntervalMs=100ms 的请求合并加上紧循环内 barrier 不触发，让占位的 churn 循环一轮 GC 都没有跑；P6 探针改用显式 sleep 隔开轮次，才拿到能定论的时间线。）

## 泄漏的表现形式（用于区分的证据）

- 字符串路径分成两类：f-string（fstr 内建）泄漏；concat `+`（BinaryAdd → StoreUnique，
  vm.cc:10248）干净。两者的循环形状和量级都相同。
- str() 内部分叉：str(int) 快路径（vm.cc:11733，StoreUnique）干净；str(float)/
  str(str) 走 ToString + MakeDataString（vm.cc:11747）泄漏。
- 长度边界：驻留只对 ≤ kInternMaxLen=256 字节生效；超过 256 字节的结果走 StoreUnique，
  可以回收。但长 f-string 表达式里每个 ≤256 字节的分片子串（fstr(expr) 的结果、文本段）
  仍然逐条驻留，只要其中有随计数器变化的唯一片段就照常泄漏（p8 探针：模板大于 350 字节
  加 350 个片段，每轮 +11k live）。
- 与 throw 无关：最初是从异常路径的压力测试发现的（throw/catch churn 保留 97%），但
  只构建不抛异常的循环泄漏量级相同。异常路径只是把问题放大（ExceptionInfo
  消息/payload 渲染额外走 MakeDataString），不是根因。DecRefChildStrings 的
  GcType_ExceptionInfo 空 case 已排除（保留情况与异常对象的生命周期无关）。
- 与所在帧/作用域无关：模块级与函数内形状相同；循环退出后不释放（见上）。

## 复现测试用例

`tests/gc/test_gc_ex_payload_string_retention.al`（已提交进仓库；当前预期失败的回归守卫：`.env` 固定
`AL_GC_THRESHOLD=5000`；`.expected` 固定终态 rc=0、两条路径各自的 growth 打印和完成行。当前
行为：唯一 f-string 那条路径 RSS +46.9MB，断言命中后 exit 1，`--only gc` 下记为 FAIL；
对照 concat 路径稳定在 +2.5MB（6 轮实测方差小于 100KB）。修复后两条路径都应落回 16MB
阈值以下并通过。）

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

`VM::MakeDataString`（lang/c/vm/vm.h:3183）对长度 ≤256 字节（kInternMaxLen，vm.h:3191）
的运行时字符串一律调用 `stringPool_.Intern()`；`GcStringPool::Intern`（lang/c/vm/gc.h:1190）
做完 `GcRef + SetInterned` 后把字符串插入 `interned_` map。驻留下来的字符串是永远不会
过期的 GC 根：sweep 遇到 IsInterned 直接 keep-alive（gc.cc:400），`GcTraceAll` 会全量
trace，`Clear()` 只在 VM 销毁时才调用。vm.h:3177-3182 的注释写明了设计意图（「intern 池
从不 evict，大运行时字符串不得入池」），但是以 256 字节划线，把高频出现的唯一短字符串
全都送进了池里：f-string 插值渲染、ToString、repr、readLine 读入的行、JSON 字段值这些
运行时数据，和编译期常量、标识符共用同一套驻留策略。

泄漏点清单（`MakeDataString` 的全部 19 个调用方，lang/c/vm/vm.cc）：
fstr 内建 11787、str() 慢路径 11747、str/容器 ToString 3474/3827/4074/14404、
repr 13317、readLine 相关接口 12113/12138/12172/12199、readRaw/解析
12486/12730/12757/12920/12962/13034、字符串引号剥离 15916/16001、module_api.cc:294。
受影响的功能：插值、str()/repr()、stdin 逐行读取、按行解析、原生模块返回值。凡是
「每次调用产出不重复短字符串」的接口都是泄漏源。

真正让问题变严重的是：f-string 是本语言推荐的字符串构建方式（AGENTS.md 字符串构建约定 +
SPEC §16.8），而插值天然产生唯一的短值（`%"item-{id}"`、`%"{host}:{port}"`）。日志、
模板、请求处理这些常规写法，等于每输出一条消息就永久驻留一条字符串。

## 期望

运行时数据字符串不应该永久驻留。修复方向（可以任选或组合，需要开发方定论）：

1. 按来源分离（推荐）：MakeDataString 最初只是为了「跨 VM/原生边界的短字符串去重」。
   改为只有常量池和标识符路径保留 Intern，运行时数据路径全部走
   StoreUnique；fstr/str/repr/readLine 这些数据路径直接改 `stringPool_.StoreUnique`。
2. 让驻留池可回收：interned_ map 增加引用计数感知，refcount 回落到只有池自己持有
   （1）时，就把该字符串从池中摘掉并解除 GC 根（需要处理 map 摘除的时机与并发；
   `GcTraceAll`/sweep 的 keep-alive 语义要一起改）。
3. 配额/隔离：仍然驻留，但给池设上限（LRU/TTL/字节预算），超过上限就改用 StoreUnique。

选型注意：方向 1 会改变短字符串去重的性能特征（concat 热路径已经证明 StoreUnique 的
分配代价可以接受）；方向 2/3 改动 GC 根语义，需要同时评估 safepoint mark 路径与
DecRefChildStrings 的 `IsInterned` 短路（gc.cc:400/1006 等）。

## 对下游的影响

- 长时间运行的宿主（http.server、事件循环、REPL、pool 持续执行）里，所有常规的字符串产出
  （日志行、请求键、读入的行、插值消息）都会让 RSS 只升不降：每条约 60B，没有上限，GC
  报表还一直是健康的（这些 live 对象计入 root 集合，不会被当成泄漏对象）；
- 和 #143 的 live-floor 判据相互干扰：驻留字符串计入 live，把同一个池里真实泄漏的信号
  掩盖掉了；
- 大批量文本处理（逐行 readLine 读 200MB 日志）会在数据本身约 200MB 之外再把所有行内容
  驻留一遍，RSS 接近翻倍，而且处理结束后不会回落。
