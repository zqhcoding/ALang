#259 — [VM/GC·高] fs.listDir × re.search 递归交错腐坏 slab/容器状态（单线程确定性）

## 分类

- 类别：运行时 VM/GC × native 容器/正则返回对象的生命周期（单线程、主协程）
- 风险：高。确定性 SIGSEGV/SIGBUS，下游 grep/glob 工具与递归遍历场景直接崩溃
- 日期：2026-11-04
- **状态**: resolved（2026-11-07 审计方验收通过：守卫 test_gc_listdir_search_interleave_churn.al 于 gc 聚焦三 GC 轮（默认/单worker/并行/stress/cycle）全绿）


## 发现途径

- 下游 freeloop 单元套件 `bash tests/run.sh -a` 稳定失败 4 个测试：
  `test_tools_basics.al`、`test_tools_grep_cap.al`、`test_tools_grep_window.al`、`test_grep_walker_limits.al`。
- 上游 RED 复现已于 2026-11-04 08:50 随提交 `770a61de` 进入仓库：
  `tests/gc/test_gc_listdir_search_interleave_churn.al`。但此前的 issue 记录里没有对应条目，本单补齐。
- 时间线证据表明与 logging 改动无关：freeloop 侧崩溃 dump 时间为 00:50/01:04，早于 logging API
  改动（10:43+）；RED 直跑复现时间为同日 03:39Z；崩溃栈不含 logging 帧。

## 观测行为（实测）

### 现象 A：ALang RED 直跑（当前首次触发点在 list 方法分派）

```bash
cd <alang checkout>
bash build.sh
timeout 120 output/bin/al tests/gc/test_gc_listdir_search_interleave_churn.al
```

预期：递归 walk 完成，120 个 fixture 文件全部匹配，打印 PASS，rc=0。
实测：rc=139（SIGSEGV），在 walk 中途崩溃。下面是决定性帧（stderr 摘录；按约定 dump 不提交进仓库）：

```
[CRASH] why: SIGSEGV
[ABORT] frame[3] VM::HandleListMethod(Object*, string const&, SlotArgsView const&)+0x88
[ABORT] frame[4] VM::InstCallMethodImm(long)+0xe20
[ABORT] frame[5] VM::InstLoadLocalCallMethodImm(long)+0x2c8
[ABORT] frame[6] VM::RunCoroSlice(HeapFrame*, int)+0x5018
[ABORT] frame[7] VM::RunCoroUntilDone(...)
[CRASH] fault addr: 0xfff200010655c780
[CRASH] gc rounds: (none collected yet)
[CRASH] slab ops (last 16): op=none bucket=0 node=0x0 reqSize=0  （16 条全零）
[CRASH] recent frees: (none recorded)
[CRASH] slab busts: none recorded
[CRASH] vm frame: coro=1 ... fn=Collect (code type=1 idx=2 pc=42) stack=2/32
             src=tests/gc/test_gc_listdir_search_interleave_churn.al
```

`fault addr 0xfff2...` 的形态像是把 Slot/标志位误读成了指针。首个失败点在 `Collect` 内的 list 方法分派，
而不是分配器本身。

### 现象 B：早期 RED 记录（首次触发点在分配器）

测试头记录过另一种首次触发点，是同一腐坏的另一个暴露位置：

```
FsListdir -> ApiMakeList -> GcNew<Object> -> SlabAllocator::Alloc
fault addr 例: 0x8710000000000000（poisoned freelist pointer）
gc rounds: (none collected yet)
```

### 现象 C：下游 freeloop teardown

下游 `bash tests/run.sh -a` 的 4 个 grep/tools 测试在同一腐坏上，于 teardown（进程退出时的资源清理）
阶段崩溃：

```
[CRASH] why: SIGSEGV
[ABORT] frame[3] SlabAllocator::Free(void*, unsigned long)+0x4fc
[ABORT] frame[4] GcCollector::FreeObject(GcHeader*)+0x848
[ABORT] frame[5] GcCollector::ReleaseAll()+0xc9c
[ABORT] frame[6] VM::~VM()+0x26ac
[CRASH] fault addr 例: 0x00010b7400100000
```

三种现象共享同一组信号：`gc rounds: none`（尚未发生任何回收）、无并发、无 logging 帧。区别只是
腐坏状态第一次被触碰的位置：list 方法分派、分配器、teardown free。

## 复现条件（隔离矩阵）

- 单线程：main coroutine only，无 M:N worker、无并发、无自定义 handler。
- 递归目录 walk：编译一个正则，每层 `for name : fs.listDir(path)`，每个文件执行一次 `rg.search(name)`。
- 约 50-60 次 listDir/search 交错后触发，3/3 确定性复现（release 构建即可，不要求 ASan，即
  AddressSanitizer 内存检查构建）。
- 隔离对照（全部存活）：
  - 同一 walk 去掉 `rg.search`：240+ 条目存活；
  - 300 次 `rg.search` 平铺循环：存活；
  - 120 次 `rg.search` 在递归函数内、但不与 listDir 交错：存活；
  - 只有 listDir 与 search 跨递归帧交错才崩。
- `gc rounds: none` + `recent frees: none` → 腐坏发生在任何 sweep 之前，可排除 sweep/collector
  轮次本身的问题。
- 复现不依赖 logging、ATUI、pty、文件系统特殊能力；fixture 为普通临时目录（4 层 × 30 文件 = 120 文件）。

## 复现步骤

1. 构建 release：`bash build.sh`。
2. 直跑 RED：
   ```bash
   timeout 120 output/bin/al tests/gc/test_gc_listdir_search_interleave_churn.al
   ```
   预期 rc=0 + `PASS`；实测 rc=139（或 SIGBUS 138），崩溃 dump 落 `AL_CRASH_DUMP_DIR`/系统临时目录。
3. 下游复现（可选，验证 teardown 阶段的形态）：在 freeloop checkout 执行
   ```bash
   bash tests/run.sh -a
   ```
   实测 4 个 grep/tools 测试失败；logging 用例 `test_logging_date_pattern.al` 通过，说明不是 logging 回归。
4. 清理：崩溃后若留下 `tmp_walk_search_churn/`，执行 `rm -rf tmp_walk_search_churn`；
   原始 dump 只用于摘录，不提交；需要时删除临时 dump。
5. 可选现场排查（debug/ASan 构建）：
   ```bash
   AL_MEM_DEBUG=1 AL_SLAB_VERIFY=2 AL_SLAB_TRAP=1 \
     timeout 300 output/bin/al tests/gc/test_gc_listdir_search_interleave_churn.al
   ```
   用于捕获首个非法写者和被腐坏的槽位；注意 TRAP 可能改变首次触发点。

## 复现用例

树内完整用例：`tests/gc/test_gc_listdir_search_interleave_churn.al`（RED 用例，修复前预期保持失败）。
核心触发形状（摘自该用例）：

```al
function Collect(rootPath, rg, out, cap) {
    if out.len >= cap { return }
    for name : fs.listDir(rootPath) {
        full = rootPath + "/" + name
        if fs.isDir(full) {
            Collect(full, rg, out, cap)
            continue
        }
        m = rg.search(name)          # 与上一层 listDir 的结果对象交错
        if m != void {
            out.append(full)
        }
    }
}
```

Fixture：临时根目录下 4 层，每层若干子目录，共 120 个文件；正则只编译一次；`out` 上限 120。
预期：`PASS: listDir/search interleave walk survived, 120 matches`，rc=0。
实测：在 `Collect` 的 list 方法分派处 SIGSEGV，或在下一次分配/teardown 时崩溃（见上）。

## 影响

- 下游 freeloop 4 个 grep/tools 用例稳定红；任何"递归遍历 + 正则搜索"的 ALang 应用（grep/glob/find、文件搜索预览）都可能命中。
- 单线程即可触发，说明不是 M:N 专属问题。对长驻进程，腐坏可能在后续任意 list 方法调用、分配或
  free 点暴露，定位成本高。
- `gc rounds: none` 意味着现有 GC 轮次完整性守卫（slab busts/verify）不会先捕获它；需要 refcount 和
  free-list（空闲块链表）方向的守卫。

## 根因方向

- 单线程、无 GC 轮次、无并发：优先查 refcount 级联释放与 slab 槽位复用，而不是并发写或 sweep。
- 三个首次触发点指向同一腐坏状态：
  - `HandleListMethod` 野指针（`0xfff2...` 形态）→ list 接收者或方法槽位被写坏，或已被当作其他 Slot 复用；
  - `SlabAllocator::Alloc` 读到被覆写的 freelist 指针 → 下一个空闲节点的链接被覆写；
  - teardown 阶段 `SlabAllocator::Free` 崩溃 → 释放链在 teardown 之前已经腐坏。
- 候选位点：
  - `fs.listDir` native 列表构造与所有权（`FsListdir -> ApiMakeList`）；
  - `re.search` 返回 match 对象的引用与所有权；
  - `for name : ...` 迭代器对容器/列表的持有与释放；
  - `InstLoadLocalCallMethodImm` / `HandleListMethod` 接收者槽位的生命周期。
- 建议手段：ASan + `AL_MEM_DEBUG=1` 定位首个非法写；`AL_SLAB_VERIFY=2`/`AL_SLAB_TRAP=1` 捕获腐坏槽位；
  在 list 方法分派前加接收者类型/槽位断言作为低开销守卫；对 `fs.listDir`/`re.search` 的 native 返回
  所有权做 A/B 二分（逐项对比两条路径定位）。
- 不要按 #141/#191/#257 的并发问题思路直接归并；本单的单线程确定性隔离矩阵是独立判据。

## 证据文件

- 原始 dump 不提交；决定性帧已内嵌本文。
- RED 用例：`tests/gc/test_gc_listdir_search_interleave_churn.al`。
- 下游失败用例：`tests/test_tools_basics.al`、`tests/test_tools_grep_cap.al`、
  `tests/test_tools_grep_window.al`、`tests/test_grep_walker_limits.al`（freeloop checkout）。
- 时间线：下游 dump 00:50/01:04（logging 改动 10:43+ 之前）；上游 RED 直跑 03:39Z（同日）。
