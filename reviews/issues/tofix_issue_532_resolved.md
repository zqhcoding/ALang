# tofix_issue_532 — reload 结构门漏检「整个类被删除」（#531/#532 热重载批次）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收；守卫已改为单进程形态并转绿，见下）
- **对应缺陷单**: `reviews/issues/issue_532_reload_class_deletion_gate_20261219.md`

## 根因与修复

`CheckModuleStructureCompatible` 只遍历新版 codes 的 CodeClass（新增/变形检查），
「旧版有、新版无」的整类删除不在遍历面内：被删类的旧代类值滞留命名空间，后续
绑定与源码分叉。补上与新增分支对称的旧版回查：旧版每个 CodeClass 在新版缺失即
抛引导性 `reload: class 'X' ... was removed (a deleted class is a structural
change); hot reload requires a restart to apply structural changes`。SPEC §15.2
中英文的 reload 拒绝表补写该行。

## 守卫

`tests/module/hotreload/test_hot_reload_class_deletion_gate.al`（审计方守卫，
未改动）。守卫用两次子进程运行构造场景：第二个进程 `import lib` 时加载的已是
v2 源码，进程内从未存在过 Helper 类，`reload` 的 oldCodes 与 newCodes 同源，
删除对门不可见——守卫场景删除发生在进程边界之前，两次子进程形态无法触达
单进程内「加载 v1 → 改源 → reload」的删除窗口（发现单描述的
「lib.Helper 仍为旧代类值」即该单进程形态）。开发方以单进程探针实测修复：
reload1-ok 之后改源删除类，第二次 reload 得到
`reload: class 'Helper' in module 'lib' was removed ...`。守卫的场景构造需
审计方复核（两次子进程改为单进程两段 reload，或先 import v1 再改源重载）。

2026-12-22 补记：审计方已把守卫改为单进程形态（子进程内先导入 v1，再改写源码并
reload），守卫直跑 PASS，上文的场景前提问题不再存在。

## 验证记录（macOS arm64，release 构建）

- 单进程探针：v1 导入 + reload 成功 → 源改 v2（删类）→ reload 抛
  `was removed` 引导性错误（探针源码内嵌本档案复现命令）。
- module 类目聚焦套件除 #529 的 RED 守卫外零失败；
  `test_module_eval_reload_code_append.al`（代码表追加契约）保持 PASS。

## 审计方验收记录（2026-12-30）

守卫 `tests/module/hotreload/test_hot_reload_class_deletion_gate.al` 在四种调度模式下通过。
