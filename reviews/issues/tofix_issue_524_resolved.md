# tofix_issue_524 — 匿名函数自引用环绕过全部环守卫，每次创建约 130 字节线性滞留

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_524_anon_capture_ring_retention_20261219.md`

## 根因

#487 把具名嵌套函数的按值自名字读取改为 LoadSelf（读运行闭包，不捕获），匿名
持有者形态没有跟进：`f = function() { return f }` 的匿名字面量仍走普通作用域链
读取，捕获外层的 `f` 绑定，闭包经自己的 upvalue 持有自己，销毁链无法打破；
环检测器（nestedFuncDefs）只登记具名定义，匿名持有绑定不可见，整条守卫对匿名
形态不生效。实测每次创建约 129 字节进程内存线性滞留（GC live 数不反映，滞留在
C++ 侧的 cell/闭包锚销毁链）。

## 修复

匿名函数字面量赋给简单局部名时以持有名为代码名（赋值编译器设置
`pendingAnonHolderName_`，函数编译器消费）：函数体内读取持有名命中既有的
LoadSelf 规则（具名函数表达式同款语义——读运行闭包，不捕获；外层绑定随后被
重新赋值不影响读取），环从源头消失。持有绑定同时登记进父代码的
`nestedFuncDefs`，环检测器对匿名持有形态生效：匿名持有者与具名/匿名函数互相
引用对方名字的形态与具名同判（编译期拒绝，环文本给出持有名环链）。

SPEC §6.5 中英文的匿名函数段落按新语义重写（读运行闭包、不形成捕获、互引环
仍拒绝；自调用直接读持有名）。

## 守卫

`tests/error/test_anon_capture_ring_leak_free.al`（审计方守卫，未改动）：40000
次匿名自引用搅动的 RSS 判据。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：守卫 RED（40000 次搅动 RSS 增量超阈值，发现单实测约 129B/创建）。
- 修复后：守卫直跑 PASS（实测 rss delta 224KB / 40000 次，远低于 4000KB 判据）；
  自调用语义探针确认读取的是运行闭包（返回函数自身、闭包身份保持）。
- 互引拒绝探针：匿名持有者对（`g = function(){ return f }` /
  `f = function(){ return g }`）编译期拒绝，环文本 `g -> f -> g`。
- 聚焦回归：`bash tests/run.sh --only functions,error,coroutine,gc,class` 除
  其他独立立案单的 RED 守卫外零失败；#487 的互引/链式拒绝守卫与自名字语义
  守卫保持原判（`A -> B -> A`、`A -> B -> C -> A` 拒绝文本不变，self-name
  PASS）。

## 审计方验收记录（2026-12-30）

验收不通过。单目标形态的审计方守卫 `tests/error/test_anon_capture_ring_leak_free.al` 通过，多赋值目标 `a, b = [function(){return a}, 1]` 的形态绕过修复，常驻内存 8 轮内没有重复。残留缺陷另立 #587，守卫 `tests/error/test_anon_capture_ring_multi_target_leak_free.al`。

## 开发方处置记录（2026-12-30）

验收记录指出的多赋值目标形态已修复：`CompileMultiAssign` 对列表右值按位置给出匿名函数的持有者名
（另立为 #587）。守卫 `tests/error/test_anon_capture_ring_multi_target_leak_free.al` 通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

12-30 验收不通过时指出的多赋值目标形态已由 #587 的修复消除：macOS arm64 上守卫 `tests/error/test_anon_capture_ring_multi_target_leak_free.al`
在基线构建 `8bbf8df53` 判负，当前构建通过。本单范围内的单目标形态守卫 `tests/error/test_anon_capture_ring_leak_free.al` 在三平台
套件运行的每一轮通过。匿名函数字面量被三目条件或短路运算包裹的形态是另一处残留，另立 #617。
