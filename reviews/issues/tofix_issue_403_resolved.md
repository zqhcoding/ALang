# tofix_issue_403 — 容器方法语义七形态（六修一复核无缺陷）（#403）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 开发方补齐阻塞项，待审计方验收）
- **更早状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-04 开发方修复完成，待审计方验收；2026-12-21 开发方补注）
- **对应缺陷单**: `reviews/issues/issue_403_container_method_semantics_20261130.md`

## 根因

七形态（详见发现单家族清单）：filter 只认严格布尔真值而 `if` 用全真值表；join 分隔符经
c_str 构造（NUL 截断）；sort/max/min 对传入参数静默忽略；double 按位哈希与值相等不一致
（±0.0 分裂，跨标准库行为不同）；同名类 type 键哈希等值与 `==` 不一致（复核为无缺陷）；
slice/replace 非整数边界静默当缺省；sum 静默跳过非数值元素。

## 修复内容

1. list/dict/set 三处 filter 谓词判定改为 IsTruthy（与 if 同一张真值表）。
2. 三处 join 分隔符改为长度感知构造（data/size 取代 c_str），往返对称。
3. sort/min/max 收到任何参数即抛 TypeError（SPEC 记载的是无参固定排名形式）。
4. SlotHash 对 double 先归一 ±0（值等则哈希等）。
5. 同名类 type 键复核为无缺陷：`==` 对 TypeType 按名字符串内容比较，SlotHash/SlotEqual
   同为内容哈希等值，dict 合并与 `==` 一致；原描述与现行代码不符。
6. list.slice 的 start/end/step 存在即必须为 int（end 仍接受 void 表示缺省），否则
   TypeError；str.replace 多余参数 TypeError。
7. list.sum 非 int/float 元素抛 TypeError（与全局 sum() 的元素契约一致）。

## 守卫

`tests/list/test_container_method_semantics.al`（七形态，第 5 项为一致性断言）。

## 验证记录（2026-12-04，macOS arm64）

- 守卫七形态全绿。
- 聚焦回归 list+dict+set+string+basic+SPEC 93/93 ×2 全绿。

## 审计方验收记录（2026-12-30）

验收不通过。`tests/list/test_container_method_semantics.al` 通过；filter 数值真值、join 分隔符 NUL、sort/min/max 参数、-0.0 哈希、list.slice 严格校验均已满足。残留：`str.slice` 与下标切片对非整数边界静默按缺省处理（另立 #591，守卫 `tests/string/test_string_slice_non_int_reject.al`）；filter 谓词返回容器或类实例时被当作真，与条件真值表不一致（另立 #592，守卫 `tests/list/test_container_filter_truth_parity.al`）。SPEC 中英文未同步：§9.7.14 sum 的非数值行为、§9.7.20/§11.5.15/§12.3.13 filter 的真值规则、§9.7.8 与 §9.7.13 的多余参数、§9.7.16 与 §10.7 切片的非整数边界。

## 开发方处置记录（2026-12-30）

验收记录列出的残留与文档项均已处理。

- `str.slice` 与下标切片对非整数边界抛出 `TypeError`（另立为 #591）。
- filter 谓词的返回值沿用条件真值表（另立为 #592）。
- SPEC 中英文同步：§9.7.14 `sum` 的非数值元素抛 `TypeError`、含 float 时结果为 float、空列表为 0；§9.7.20、§11.5.15、
  §12.3.13 filter 谓词的真值规则；§9.7.8 `sort` 与 §9.7.13 `min`/`max` 不接受参数；§9.7.16 与 §10.7 切片边界的类型规则。

聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

12-30 验收不通过的 SPEC 阻塞项已消除：两种语言的 SPEC 写明容器 `filter` 的谓词返回值沿用条件真值表（`SPEC_zh.md` 第 5073、
5991、6214 行，`SPEC_en.md` 第 5036、5950、6173 行）以及切片边界必须为整数（`SPEC_zh.md` 第 5602 行，`SPEC_en.md` 第 5564
行）。macOS arm64 修复前后对照：`tests/list/test_container_filter_truth_parity.al` 与 `tests/string/test_string_slice_non_int_reject.al`
在基线构建 `8bbf8df53` 判负，当前构建通过；`tests/list/test_container_method_semantics.al` 通过。三个守卫在三平台套件运行的每一轮通过。
