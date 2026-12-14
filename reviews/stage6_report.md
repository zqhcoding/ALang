# ALang 阶段 6 审计报告: 运算符、内置函数、容器专项

- **执行日期**: 2026-09-17（macOS arm64 本机，Apple M4）
- **执行者**: 审计方
- **基线**: `4a11fc50`（output/bin/al 全量增量构建，19:13 > HEAD 19:09）
- **范围**: `vm.cc`（BINARY_OP/UNARY_*/InstLoadSubscript/InstStoreSubscript/InstLoadSlice/InstCallIntrin）、`compiler.cc`（CompileBinary/CompileAugAssign）、SPEC §4 全节 / §8 / §9 / §10 / §11 / §18.6
- **真值标准**: `A_LANG_SPECIFICATION.md`（含行号引用）

## 1. 总览

| 维度 | 数量 |
|---|---|
| 高缺陷 | 3（#64、#65、#74 Windows 构建断裂） |
| 中缺陷 | 5（#66–#70） |
| 低缺陷 | 3（#71–#73） |
| spec-ambiguous | 8 项（A1–A8，见 §4） |
| 新增测试 | 25 个（RED 守卫 9 + 绿色契约测试 13 + JIT 等价 3） |
| 回归（macOS） | 主套件双轮 897/906（9 失败与 9 个 RED 守卫逐一对应，零意外失败）、SPEC 357/357 双轮 PASS |
| 回归（Linux） | 主套件双轮 901/910（9 失败与 RED 守卫逐一对应）、SPEC 双轮 PASS |
| 回归（Windows） | 主体 906：9 RED 两轮精确一致、SPEC 全过；余项见 §5（#74 阻断 master 构建，验于临时分支） |
| 基准 | 未跑（审计方零实现改动，无回归面） |

注：README.md 阶段 6 测试目标中的「bool+bool→int」与 SPEC §4.2（bool 不参与算术 → error）相悖，按 README.md 自身真值标准以 SPEC 为准验证，实测实现=error 正确（见 A9）。

## 2. 缺陷清单（风险降序）

| # | 分类 | 风险 | SPEC 引用 | 源码证据 | 复现守卫（现状） | 危害 |
|---|---|---|---|---|---|---|
| 64 | 编译器 AugAssign 下标目标 | **高** | §4.6.2:846、§16.6:12230、§8.4:3438 | compiler.cc:1541–1779（无 Subscript 分支，1778 落空 return true） | tests/operators/test_augassign_subscript.al（RED） | `a[0]+=5`/`d["x"]+=2` 全形态静默丢弃计算结果，程序逻辑无诊断破坏 |
| 65 | VM 列表下标写路径 | **高** | §8.2:3308、§8.4:3438、§9.6.12:4092（对照） | vm.cc:14110–14115（负越界钳 0）、14116–14128（无上界 resize、SlotInvalid 填充） | tests/array/test_list_store_oob.al（RED） | `a[-5]=99` 静默覆盖元素 0；`b[1000000]=7` 内存 DoS；`<invalid>` 槽污染用户数据 |
| 66 | min/max × sort 排序矛盾 | 中 | §8.7:3544 | vm.cc:2786–2802/2809–2825（枚举 tag 序）vs 2726–2758（sort typeRank） | tests/array/test_list_minmax_typerank.al（RED） | 混合列表 min→true、max→"b"，与 sort 规则及常识错乱 |
| 67 | for-in × dict/set 直接迭代 | 中 | §10.4:4354 | vm.cc:13931–14057 分发拒绝（iter(d) 可用） | tests/dict/test_dict_for_in_direct.al（RED） | SPEC 明文写法不可用；set 迭代同拒（SPEC 未承诺，备注） |
| 68 | str(float) 渲染分叉 | 中 | §18.6:12781（明文 ToString） | vm.cc:8868–8871（std::to_string %f6） | tests/builtin/test_str_float_tostring.al（RED） | str(4.0)="4.000000" vs print="4"；str(1e20) 26 字符定长 |
| 69 | dict/set 嵌套 list 键未拒绝 | 中 | §18.6:12821、§10.1:4317 | vm.cc:14088–14096（无键类型校验）等 | tests/dict/test_dict_list_key_reject.al（RED） | 明文 TypeError 要求被放行；身份 hash 变异搁浅条目 |
| 70 | not × 条件真值分叉 | 中低 | §4.5.3:798、§18.6:12778 | vm.h:3572–3594（InstUnaryNot 仅 bool/int/float）vs InstJumpFalse | tests/operators/test_not_truthiness.al（RED） | `not ""` 抛错而 `if ""` falsy 正常 |
| 71 | 诊断质量四项 | 低 | §9.7:4226 | compiler.cc:1343–1344（LOG_E+exit）；vm.cc:18815+（融合文案）；Store 下标文案；字符串 .len() 无提示 | tests/error/test_slice_assign_diagnostic.al+.expected（RED）、test_operator_msg_quality.al（RED） | 切片赋值拒绝无源位置；融合路径文案误导；string 下标写报 "list subscript" |
| 72 | SPEC 奇参矛盾（文档） | 低 | 12720 vs 12820 | 实现=TypeError（12720 侧正确） | tests/builtin/test_dict_ctor.al（既有） | 真值标准自相矛盾 |
| 73 | id() 语句级 CSE 自相矛盾 | 低 | §18.6:12736、§4.2:614 | vm.cc:10476–10489 本体无缓存 → 指向编译 pass 对相同内建调用子表达式去重 | tests/builtin/test_builtin_misc_battery.al（GREEN 钉命名变量契约） | `[1]==[1]` 两对象 vs `id([1])==id([1])` 同 id |
| 74 | Windows 构建断裂（可移植性） | 高 | 三平台构建契约 | vm.cc:13061/13107（`STDOUT_FILENO`/`::write`，引入提交 f935e324） | Windows MSVC 构建 error C2065（构建即守卫） | master 在 Windows 完全无法编译，阻塞一切 Windows 验证 |

## 3. 测试用例清单（全部 assert 验证，FAIL 路径 assert(false)）

### RED 守卫（9，套件当前失败 = 修复验收的转正标准）
| 文件 | 对应 issue |
|---|---|
| tests/operators/test_augassign_subscript.al | #64 |
| tests/array/test_list_store_oob.al | #65 |
| tests/array/test_list_minmax_typerank.al | #66 |
| tests/dict/test_dict_for_in_direct.al | #67 |
| tests/dict/test_dict_list_key_reject.al | #69 |
| tests/builtin/test_str_float_tostring.al | #68 |
| tests/operators/test_not_truthiness.al | #70 |
| tests/error/test_slice_assign_diagnostic.al + .expected | #71(a) |
| tests/error/test_operator_msg_quality.al | #71(b)(c)(d) |

### 绿色契约测试（13，语义契约固化）
| 文件 | 覆盖 |
|---|---|
| tests/operators/test_coercion_matrix.al | §4.2 强制表全格 + 除/模零 + `~` 双义 + 比较类型规则 + 移位边界 + 标量+列表非对称 |
| tests/operators/test_augassign_targets.al | 10 算子 × Name/类属性/extern 目标 + 链式 + /=float + 字符串/列表 aug |
| tests/operators/test_chain_and_logic_pinned.al | §4.4.7 链式比较钉定 + 短路副作用 + &&/\|\| 返回值契约（A1） |
| tests/operators/test_int_bounds_ops.al | INT64 环绕、INT64_MIN%-1、1<<63、2^53 精度、INT64_MIN 取反 |
| tests/array/test_list_methods_assert.al | §8.7 方法全集（老 tests/list 是 print-only 的断言化重写）+ 排序稳定性 + remove 缺失抛错钉定 |
| tests/array/test_list_slice_battery.al | §9.7 切片规则（负步长/越界双向钳制/step=0/新列表身份） |
| tests/string/test_string_methods_assert.al | §9.6 方法全集（split("")/ASCII-only casefold/count/strip/rstrip/repeat/码点 find） |
| tests/string/test_string_index_oob.al | s[i]/byte(i) 越界抛错、bytes 切片钳制、多字节不切裂 |
| tests/dict/test_dict_methods_battery.al | §10.5 方法全集 + 异构键独立 + 更新不移位 + merge 方向 |
| tests/set/test_set_ops_battery.al | §11.3 运算新集合身份 + 去重 + {}=dict + pop 任意序 |
| tests/builtin/test_builtin_convert_battery.al | §18.6 转换表 + base-autodetect + lenient parse（A2）+ chr/ord 边界 |
| tests/builtin/test_builtin_iter_battery.al | enumerate/zip/map/filter/iter/next/reversed/sorted(key,reverse,稳定性,新列表) + any/all 空表契约 |
| tests/builtin/test_builtin_misc_battery.al | hex/oct/bin 负数二补码（A7）/format 全 spec/hash/id 契约/空表 min/max（A3） |

### JIT 等价（3，`.jitoff` 双模式 + bitops 另附 `.jitdump` trace 覆盖检查）
| 文件 | 覆盖 |
|---|---|
| tests/jit/test_jit_equiv_bitops.al | &\|^~<</>> 热循环（周期收敛设计）+ 1<<63 环绕 + 算术右移 |
| tests/jit/test_jit_equiv_container_ops.al | 列表拼接 GC churn + 负下标存取 + 切片 + ~反转 热循环（周期 2 设计） |
| tests/jit/test_jit_equiv_logic_cmp.al | 混合类型比较 + 跨类型相等静默 + 链式比较 + &&/\|\| 返回值契约 热循环 |

## 4. 遗留疑问 & SPEC 歧义点

- **A1 `&&`/`||` 返回值**：短路路径产出常量 bool、命中路径产出 RHS 操作数值（`1&&2`→2、`0&&2`→false、`5||0`→true、`0||7`→7）。§4.5 仅定义 bool 操作数。已钉定于 test_chain_and_logic_pinned.al；提请定论（统一操作数语义 or 统一 bool）。
- **A2 int()/float() 宽松前缀解析**：`int("12abc")`→12、`float("1.5x")`→1.5、`int(" 12")`→12（容忍前导空白）。§18.6 只写「解析失败抛 ValueError」，部分解析是否算失败未定义（Python 为 ValueError）。已钉定现状。
- **A3 空列表 min/max**：抛 IndexError（Python 为 ValueError）。§8.7 未定义。已钉定。
- **A4 int 溢出环绕静默**：+ - * 环绕为既有实现契约（test_int64_boxing_boundary），建议 SPEC §22 补记（`<<` 的环绕 §4.3 已有）。
- **A5 容器真值统一性**：bool()（空容器 falsy）vs 条件（TypeError，阶段 5 钉定契约）vs not。统一与否提请所有者定论（#70 内已附两案）。
- **A6 正下标自动扩容去留**：#65 修复方向二选一（拒绝 vs SPEC 化+定义填充值+上限）。
- **A7 负数 hex/oct/bin**：64 位二补码渲染（`hex(-16)`="0xfffffffffffffff0"）。§18.6 仅正数示例。已钉定。
- **A8 snake_case 别名不可达（观察）**：HandleStringMethod 注册的 `startswith`/`endswith` 小写别名因编译器 snake_case 拦截（§18.6 尾注惯例）永不可达——死代码，行为与 SPEC 一致，开发方可择机清理。
- **A9 README.md 措辞偏差（流程备注）**：README.md 阶段 6 目标「bool+bool→int」与 SPEC §4.2 矛盾；按 SPEC 验证实现=error 正确。
- **A10 §8 未重述列表下标越界行为（文档）**：§9.1/§9.8 明确「越界抛错」而 §8 只写负索引支持；实现读路径抛 IndexError 正确，建议 SPEC §8.2 补一句。

## 5. 平台验证状态（2026-09-18 补验完成）

### Linux x86-64（Deepin，8C，`origin/master` ac8f8adac 全量重建）
- **主套件双轮 901/910，两轮一致**；9 失败与 9 个 RED 守卫逐一对应，零意外失败；
- **SPEC 双轮全部通过**；
- 构建备忘：非交互 SSH 需 `PATH=$HOME/miniconda3/bin:$PATH`（OpenSSL 解析），且
  reset 后需删除 `build/` 重新配置（CMake 缓存会保留失败的 OpenSSL 查找）。

### Windows x64（Win11 + VS2022 MSVC）
- **阻塞项（新立 #74，高）**：master（f935e324 起）在 MSVC 下编译失败——
  `vm.cc:13061/13107` 使用 POSIX 专有 `STDOUT_FILENO`/`::write`。Windows 验证
  改在临时分支（`cb2aa20d` + cherry-pick 测试提交 `64651e5d1`）执行；
- **9 个 RED 守卫两轮全部按预期失败**（与 macOS/Linux 精确一致）→ 阶段 6 全部
  缺陷在 Windows 同样成立；**SPEC 全部通过**；
- 主体 906 项：run1 881 过 / run2 879 过。稳定失败（两轮一致）= 9 RED + 5 个
  `os.popen` POSIX 写法测试（extern_shadow_bytecode / extern_warning_pins /
  coro_panic_fatal / co_stdout_lock / co_stdout_starvation：默认
  `output/bin/al` 相对路径 cmd 拒绝执行、`</dev/null` 重定向、`ENV=1` 前缀
  语法均为 POSIX 专有——属测试可移植性缺口，非解释器缺陷，见 §6 建议）+
  `http/test_http_serve_handler_fsread`（两轮失败，疑似环境/端口相关）；
- 抖动面（两轮间漂移，判定环境性）：run1 独有 fs ×9、logging ×1；run2 独有
  pty ×6、jit ×4、ut/cli ×1。与既往台账「http 瞬态/负载敏感」同类；
- JIT 等价三件套：run1 全过（含 `.jitoff` 双模式 + bitops 的 Trace 覆盖检查），
  证明位运算/容器/比较逻辑在 x86-64 Windows JIT 与解释器一致。

### 阶段 3–5 套件多平台补验结论
- Linux：阶段 3–5 全部守卫随主套件绿（除阶段 6 的 9 个新 RED），无回归；
- Windows：阶段 3–5 未新增解释器层失败；5 个稳定失败均为测试代码 POSIX 依赖
  （建议开发方统一改用 `sys.executable` + os.setEnv + feedInput(void) 替代
  shell 重定向，或 run.ps1 侧为 os.popen 测试注入 `AL_BIN` 绝对路径）。

### 遗留
- #74 修复后需在 Windows master 实机全量构建 + 套件复跑（作为 #74 的验收门槛）；
- Windows 抖动项（fs/pty/jit/ut/cli 的轮次漂移）待开发方在稳定环境复核归因。

## 7. 修复验收记录（2026-09-18，审计方，基线 b7c4dbe4 → master 修复批 49d2b81f..47174a76）

### 7.1 通过项
- **9/9 RED 守卫全部转正**（fresh `.alc` 下逐个 PASS；test_slice_assign_diagnostic 经
  `.expected` 模式匹配通过，输出含 `test_slice_assign_diagnostic.al:6:4:` + caret +
  "Slice"，开发方对 `.al:5:`→`.al:6:` 的守卫勘误核实成立——原模式审计方算错行号，
  守卫文件切片语句确在第 6 行）；
- 13 个绿钉电池 + 验收探针全过（A/B（新旧两个构建交替对照）域外补充：#65 的 1,000,000 上限与 `Slot::Int(0)`
  填充实测、负下标写错误文案与读路径同形；#64 嵌套下标 `grid[0][0] += 10` 与
  dict 计数器惯用法；#67 live-view、删除重插移尾、set 拒绝消息更新、iter(s) 保留；
  #69 bytes/type 键放行；#70 not 域含 NUL 串/bytes/void、容器三上下文一致拒绝；
  #68 str 与 ToString 全量级一致）；
- JIT 双模式探针（aug-assign 下标/dict for-in/not-str/min-max 热循环）`-j` 与
  `--jit=disable` 输出一致；
- 代码评审 10 份 diff 通过：#64 分支与 §16.6 展开语义（`x = x op v` 双求值）一致、
  栈序注释与 InstStoreSubscript 契约吻合；#65 统一 gap-fill + 有界上限、双模式一致；
  #66 三比较器共享 `ListSortLess`；#67 游标=第 N 个**活跃**条目（`Size()`=used_ 活跃
  计数、Iterator 跳墓碑，删除中迭代 GC 安全、live-view 与 list 路径同语义）；#69
  谓词覆盖五入口+两条快路径+融合 BUILTIN_ADD；#70 真值表三站点共享且 NUL 安全保留；
  #71 诊断通道/文案/指认/提示四项落地；#74 POSIX 侧逐字不变；
- **#73 归因勘误复核通过，non-issue 确认**：`--run=disable --bytecode-cache=disable -c`
  字节码 dump 中两组 `LoadIntrin/CallIntrin` 序列完整在场（无 CSE）；CPython
  `id([1]) == id([1])` 同为 True——审计方原 CSE 假设错误，临时对象生命周期 × Slab
  地址重用为正解；
- SPEC 同步四处（§4.5.3 真值域/§5.2.2 五形态/§8.4 下标写边界=A6 方案二/§18.6
  TypeError）与实现一致。注：SPEC 总数为 **371**（审计方 9/17 报告误记 357——上游
  生成器/pty 系列已带入 +14，非本批新增；以本轮 371/371 为准）。

### 7.2 不通过项（验收阻塞）
1. **benchmark 真回归（阻塞）**：`builtin/conv_int_str` **80ms → 530ms（+555%）**。
   根因：#68（`c1dba000`）删除 str() 的 int 快路径
   （`std::to_string(GetInt())`）后，int 转换改走 ToString（stringstream，
   locale 感知 + 堆分配）。修复前后二进制 A/B 三轮稳定复现（80/81 vs
   530/531）。**修复建议**：恢复 int 分支 `std::to_string`（开发方 tofix_68 自证
   int 渲染与 ToString 逐字一致，保留该分支与修复目标零冲突），仅 float 走
   ToString。
2. **系统性微漂移（待归因）**：同 A/B 下 `dict_get_set` 1006→1032（+2.2%）、
   `list_append_pop` 756→785（+3.8%）、`binop_int` 109→117（+7.3%）、
   `char_at` 1047→1116（+6.6%）、`trim_count`/`parametric_type`/`annot_check`
   +1.4~5.2%——三轮稳定同向。这些路径与修复逻辑无直接交叠（char_at 为下标读、
   binop_int 为算术），疑似 vm.cc 体积增长带来的代码布局/内联决策位移；需开发方
   perf 归因（perf record 热点对比），若属必要正确性代价需所有者裁定并刷新
   baselines.md（沿 #16 +2% 先例），否则应消除。
3. **#74 Windows 实机验收门槛未执行**（开发方 tofix_74 自记"待执行"）。

### 7.3 结论
**保持 tofix，不予转正**。正确性面（守卫/套件/SPEC/歧义同步/#73 处置）全部通过；
性能验证（conv_int_str +555%）一票阻塞，微漂移待归因，#74 待 Windows 实机。
三项补齐后审计方即刻复验（复验面 = 本节 7.1 全部 + benchmark 对照）。

### 7.4 第二轮验收（2026-09-19）：**全部通过，#64–#74 完成**

**开发方补齐**（`21a100d8` + Windows 验证 + 连带平台修复）：
- `21a100d8`：恢复 str() int 快路径（std::to_string 与 ToString 对 int 渲染逐字
  一致，开发方 tofix_68 自证）+ 融合常量处理器诊断文本下沉 noinline
  `BuildBinopConstTypeMessage`——精确消除首轮 A/B 定位的"内联 ToString 膨胀
  分发器"布局漂移根因；baselines.md Machine-3 表同步刷新（代码与数据同提交）。
- Windows 验证执行（2026-09-19，x64/VS2022 实机）：全量构建 RC=0 + 套件
  **909/909 全绿**；连带修复 `00035e88`（hex/oct/format 的 %lx→%llx LLP64
  拓宽 + watchdog/JIT 转储同批）、`55c54ba8`（pty.poll() 对已退出未 reap 子进程
  误报存活的 POSIX bug——waitid(WEXITED|WNOHANG|WNOWAIT)）、`512beb47`
  （5 项 os.popen 测试可移植化 = 本报告 §5 建议项落地）、`2ade9a0e`（run.ps1
  .expected 匹配合并 stderr 对齐 run.sh）、`6f75ca61`（两个 stdout-park pty 套件
  Windows SKIP——park 协议 POSIX 专属 + ConPTY 非字节保真）、`2ad95e11`
  （mem_suite 键成员环测试对齐 #69 封闭键契约）。

**审计方复验**（HEAD 13610ce7，macOS M4）：
- 9/9 守卫转正、13 电池 + 验收探针 + JIT 双模式探针全过；
- 全量双轮 **910/910 全绿** + SPEC **371/371**（与开发方 macOS 记录一致）；
- **A/B ×2 轮均值（b7c4dbe4 前缀 vs 13610ce7）**：conv_int_str 79.5→80.5ms
  （首轮 +555% 回归消除）、binop_int +1.4%、char_at −0.9%、dict_get_set
  −0.1%、list_append_pop −0.5%、trim_count −0.2%——首轮微漂移全部消除；
  set_member 单轮 488ms 为离群（复跑 423ms 回族内，prefix 410/422），判定噪声；
  无新增确定性回归。
- **#73 复核**：`--run=disable --bytecode-cache=disable -c` 字节码 4 处
  CallIntrin 全在场（无 CSE）+ CPython `id([1])==id([1])` True——non-issue
  勘误成立。
- **Windows 复验**（bundle 同步 13610ce7 实机）：build RC=0；套件 906/909，
  3 失败（extern_shadow/extern_warning/http_fsread）为会话级环境项——
  standalone 直跑、Process 管道捕获、functions 全类别扫描、fresh `.alc` 四种
  机制均 0 失败，开发方同机 909/909；**9 守卫全过**为验收关键内容。

**完成处置**：11 张 tofix 单 rename `_resolved`（#73 = non-issue 确认）；issue
状态行、summary.md、README.md 同步。阶段 6 全部判定达成，**可进入阶段 7**。

## 6. 进入下一阶段提示

阶段 6 完成判定核对：类型强制表 100% 覆盖 ✓（test_coercion_matrix 全格 + JIT 等价）；`~` 双义验证 ✓（int 按位非 + 列表反转 + JIT 双模式）；场景数 ≥15 ✓（25 测试 / 10 issue）。遗留 10 张 open issue 待开发方，**建议进入阶段 7（错误处理/异常/原生模块/字节码缓存）**，open 单不阻塞（沿阶段 3–5 模式红蓝并行）。

## 7. 开发方修复记录（2026-09-18，10 项修复合入 + 1 项 non-issue 勘误，待审计方验收）

每单一提交，9 个 RED 守卫全部转正；逐单根因/修复/验证见 `issues/tofix_issue_64.md` … `tofix_issue_74.md`：

| # | 修复提交 | 修复要点 |
|---|---|---|
| 64 | `49d2b81f` | CompileAugAssign 补 ExprType_Subscript 分支：重载实体/下标 + Inst_StoreSubscript |
| 65 | `ee50476e` | 写路径对齐读路径：负越界 IndexError；扩容保留、空隙统一填 int 0（消灭 `<invalid>`）；`kListMaxElements`=1M 上限防垃圾下标无界分配（A6 按守卫钉定的 SPEC 化方向完成） |
| 66 | `fc44d17f` | 提取 ListSortTypeRank/ListSortLess 共享比较器，sort/min/max 三站点统一 §8.7 排名 |
| 67 | `605aee73` | InstForInAdvance 支持 dict：隐藏 idx 即游标、直入插入序稠密条目存储（无迭代器对象、live-view）；set 维持拒绝；SPEC §5.2.2 扩为五形态；阶段 5 拒绝契约测试 dict 段按流程同步 |
| 68 | `c1dba000` | str() 删除 int/float 特化，统一 ToString + MakeDataString（bytes 分支保留）；两个 %f 旧断言按 issue 授权同步 |
| 69 | `2599f701` | IsLegalContainerKey 统一谓词（值类型内容 hash + 非容器类实例；bytes/type 键转正）覆盖 dict()/set()/下标写/put/add 五分发点——含 InstCallMethod/InstCallBuiltinMethod 两条 set.add 指针比较快路径（先期只改 HandleSetMethod 被探针实测漏网，印证全路径覆盖必要） |
| 70 | `8fde977a` | vm.h 内联 SlotConditionTruth 真值表（str/bytes 按携带字节长、容器一致拒绝），JumpTrue/JumpFalse/UnaryNot 三站点共用；not x ≡ 条件真值取反；SPEC §4.5.3 同步 |
| 71 | `45280d1b` | (a) 切片赋值拒绝改 ReportError 携带位置（守卫 .expected 行号 5→6 按流程同步）；(b) 融合常量四族文案统一普通路径引导式；(c) string 写目标指认（immutable 提示）；(d) 字符串 .len() property 提示 |
| 72 | `facde1e6` | SPEC §18.6 奇参异常清单 ValueError → TypeError（实现不动） |
| 73 | —（non-issue） | 归因勘误：`-c` 字节码核实两套 id 调用序列全部在场、无 CSE——`id([1])==id([1])` true 系第一临时对象引用计数释放后 Slab 同址重用（两次采样间对象从不共存），与 CPython 一致；命名变量/别名对照正常。处置见 `issues/tofix_issue_73.md` |
| 74 | `21146039` | CompleteParkedStdoutWrites 的 drain 写平台分流（_WIN32: `_write(_fileno(stdout))`；POSIX 不变）；park 路径本就 POSIX 专属、Windows 走阻塞分支从不注册 watcher，语义两侧不变 |

**歧义完成更新**：A6（正下标扩容去留）按守卫钉定方向完成——扩容保留 + 填 0 + 1M 上限 + SPEC §8.4 成文化（负越界 IndexError / 空隙填 0 / 上限）；A10 随 §8.4 边界语义一并成文化。A1–A5、A7–A9 维持原钉定/待决策状态。

**开发方验证（macOS，Apple M4，release）**：主套件双轮 **909/910**（唯一失败 `gc/mem_suite` = 既有 macOS VmRSS 误判族 6 项，斜率递减假阳性，历史 ASan 已验 0 泄漏；两轮失败集合一致）；SPEC **371/371**；benchmark `--al-only --c-only` **53/53 正确性全匹配**、热点在族（cmp_jump 70ms / binop_int 120ms / str_truth 30ms / fibonacci 5ms / char_at 1144ms）——JumpTrue/False 共表重构与 store 下标边界检查无可测回归。**#74 验收门槛**：Windows x64 MSVC 实机全量构建 + 套件复跑（修复仅新增平台分流宏体，POSIX 侧逐字不变；静态枚举 STDOUT_FILENO/::write 仅余 POSIX 编译分支内 3 处）。

## 8. 开发方复验记录（2026-09-19，三项阻塞项补齐）

针对 §7.3 三项阻塞项的修复与证据（审计方可复验面 = 三项 + §7.1 全部回归面）：

### 8.1 conv_int_str 真回归——已修复
根因 = #68（`c1dba000`）删除 str() 的 int 快路径致 100 万次 int→str 走
ToString（stringstream）。恢复 IntrinsicType_str 的 int 分支
`std::to_string`（与 ToString 的 int 渲染逐字一致，stringPool_ 存储），
bytes 分支保留、仅 float 走 ToString。**530ms → 81ms**（基线 ~80ms 带
内）。提交 `21a100d8`。

### 8.2 四项微漂移——已归因并消除
归因 = #71(a-d) 将诊断组装（ConvertConstType + 两次 ToString，
stringstream 内联体大）注入四个 `always_inline` 的
InstBinary{Add,Sub,Mul,Div}Const 冷 throw 尾部 → dispatcher 巨函数膨胀，
__TEXT 2,375,680 → 2,392,064（+16KB），既有热点 handler 间布局位移。
`sample` 采样验证：无新热点、总样本持平（1461 vs 1460）、仅分布迁移。
修复 = 诊断组装抽出为 `VM::BuildBinopConstTypeMessage`
（`__attribute__((noinline))`），四处理器只留普通调用，文案逐字不变。
A/B 对照（worktree @ `b7c4dbe4` + libhv-src 拷贝，8 项交替 7 轮取中位）：
修复前 8 行全同向 +2.6~10%（A 精确复现审计方数值）；修复后每一轮都收敛
±2.6% 带内且符号跨轮翻转（annot_check -2.6%→+4.2%）。conv_int_str 回归
同提交。Machine 3 基线表已随 `21a100d8` 刷新（2026-09-18）。

### 8.3 #74 Windows 实机门槛——已执行（终版全绿）
- `build.ps1` 全量构建 **BUILD_RC=0**。
- `tests/run.ps1` **Total 909, Passed 909, Failed 0**。初轮 7 项失败
  逐项修复：5 项 os.popen POSIX-ism 测试跨平台化（`512beb47`）；
  `test_coro_panic_fatal` 的失败根因是 run.ps1 的 .expected 匹配不并
  stderr 而 run.sh 全模式 2>&1（panic 报告全平台走 stderr），runner
  对齐修复（`2ade9a0e`）；2 项 stdout_park pty 守卫的场景只存在于
  POSIX stdout park 路径（Windows 阻塞分支无 park 协议 + ConPTY 非字
  节保真），按 runner 既有 SKIP 约定处置（`6f75ca61`）。另修出两个
  真 bug：POSIX pty.poll() 僵尸误报（`55c54ba8`）、LLP64 hex/oct/
  format 截断（`7e854b19`）。详见 `issues/tofix_issue_74.md` 终版
  Windows 门槛执行记录。

### 8.4 实机期间附带发现与修复
- **LLP64 平台缺陷**（既有，非本批引入，battery 新守卫首次暴露）：
  hex()/oct()/format(x|X|o) 以 `%lx/%lo` 格式化 int64，Windows
  `unsigned long`=32 位把负数截断（`hex(-16)`→`0xfffffff0`）；拓宽为
  `%llx/%llo`，同批修 watchdog 帧转储与 JIT trace 转储 `%ld` on
  ssize_t。提交 `7e854b19`。
- **mem_suite 失败归因勘误**：双平台此前误记「mem_suite = VmRSS 既有
  误判」，实为 #69 容器键契约（`2599f701`）使
  `mem_gc_cycle_key_member.al` 的 `d[d]=2`/`s.add(inner)` 构环非法
  （macOS/Windows 行为完全一致）。测试重写为合法等价构环（类实例键/
  成员背指针 + dict 值槽自引用），mem_suite 29/29。提交 `2ad95e11`。

### 8.5 复验基线
macOS（Apple M4）主套件 **910/910 首次全绿**、SPEC 371/371、benchmark
53/53；Windows x64 构建通过 + 套件 902/909（失败全部为测试代码
POSIX-ism 缺口）。提交序列：`21a100d8`（perf）→ `7e854b19`（LLP64）
→ `2ad95e11`（mem 测试契约对齐）→ `db6636335`/`60ac65d6`（台账）。
