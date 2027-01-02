# tofix_issue_534 — 删源仅存 .alc 时跨模块继承属性布局丢失（#534）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **此前状态记录**: tofix（2026-12-30 审计方验收不通过，维持 tofix）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_534_alc_only_inherited_layout_corrupt_20261219.md`

## 根因（取证更正）

发现单 2026-12-20 的取证把差异定位在"两条加载分支的镜像行为差"，本轮取证更正如下。
加载布局与镜像行为两态完全一致，真正的缺失在编译期：

编译器解析 `import` 时，模块解析为裸 `.alc` 文件（源文件已删除）的分支走
"无源 .alc 模块"路径：只登记最小 ModuleInfo（`isAlc` 标记），不登记该模块的
类代码。随后编译子类时，跨模块基类解析在 `sharedModuleData_->codes` 里找不到
基类，跨模块继承的属性合并（继承属性名、默认值常量、`InheritAttrInit` 标记）
被静默跳过。子类类代码的 symbols/constants 落空，缓存照常保存了这个未合并
布局。

实测链路（macOS arm64，release 构建，三文件 scratch 工程）：

- 热运行（三个源文件都在）：编译器把 `main`/`child`/`base` 全部编译，child 的
  类代码在内存中 symbols=1（level）consts=1（42），运行 `LV=42` 正常。
- 删除 `base.al` 后再跑：`main.alc` 因依赖指纹失效触发重编译，编译器解析
  `import base` 只能拿到 `base.alc`，走无源分支，child 的类代码 symbols=0
  consts=0；实例创建按子类符号表分配 flatAttrs，`this.level` 越界，
  `[AL3001] AttributeError: class 'Child' has no attribute 'level'`。
- 缓存文件取证：`child.alc` 里 Child 类代码的符号数为 0（保存侧即为空），
  `base.alc` 里 Base 类代码 symbols=2 consts=2 完好。
- 热运行与删源运行走同一条运行时加载路径；发现单记录的 `import 绑定
  LoadAttr 读到 <invalid>` 是 ToString 不渲染 class 槽的显示问题
  （`loadhit receiver cls=base attrId=137 raw=0xfff5... type=3` 证实绑定
  拿到的是真实类槽），与根因无关。

## 修复

`lang/c/compiler/module_import.cc` 的无源 `.alc` 分支：加载该缓存并登记与
带源缓存路径相同的信息——varNames、classNames、classInits、模块代码
（供 PreLoadModules 运行时免重编译）与闭包指纹（导入方组装传递指纹用）。
文件不是可读模块缓存时回退到原有最小登记。修复后子类编译能找到跨模块基类，
合并照常执行，子类缓存保存的是已合并布局。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 三文件 scratch 工程：热运行、删源运行、删源后重复运行均输出 `LV=42`。
- 守卫 `tests/cache/test_cache_alc_only_inherited_layout.al` 由 RED 转绿。
- 聚焦回归（cache,module,class,basic,functions,error,coroutine 七类目，
  `--fresh`）：7 轮全部 0 失败。

## 审计方验收记录（2026-12-30）

验收不通过。守卫 `tests/cache/test_cache_alc_only_inherited_layout.al` 直跑通过，三种形态探针正确。阻塞项是文档：发现单明确要求的“删源后仅存 .alc”的行为语义没有写入 SPEC §21.7（中英文），修复单也没有 SPEC 记录。补写 SPEC 后重新送验，并把发现单引用的章节号从 §26 更正为 §21.7。

## 开发方处置记录（2026-12-30）

SPEC §21.7.6 中英文新增第 5 条，写明仅存 `.alc` 的模块的行为：运行时直接从缓存加载并执行；编译器解析 `import` 时读取该缓存
登记模块的类信息，因此在本模块里继承该模块的类，得到的属性布局、继承方法与属性初始化器与源文件存在时一致。

## 审计方验收记录（2027-01-02）

12-30 验收不通过的 SPEC 阻塞项已消除：§21.7 第 5 条在两种语言的 SPEC 中写明无源 `.alc` 模块的加载规则。守卫
`tests/cache/test_cache_alc_only_inherited_layout.al` 在三平台套件运行的每一轮通过。
