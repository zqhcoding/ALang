# Issue #384: [cache·高] 缓存失效面家族（依赖变更不失效/移动 checkout 锚定旧路径/删除源执行陈旧码/stdlib 静默失败/非原子写/--code 污染 cwd/未引号 shell/恶意 payload 无界分配）

- **分类**: 字节码缓存（正确性与健壮性）
- **风险**: 高（三类"执行与源码不符"形态：陈旧类默认值、旧路径锚定、已删源码照跑）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-02，提交 `f3fae1ce`）

## 家族清单

1. 跨模块继承把基类字面量属性默认值与继承名集合烤进子类 .alc；校验只查子类自身源码 → 改 base.al 后缓存命中输出旧默认值（缓存命中 ≠ 重新编译）。
2. 缓存头记录绝对 sourcePath，命中后整个运行以旧路径为锚（模块搜索入口目录、导入相对解析、回栈路径全错）：`mv proj proj2` 后导入失败/新缓存写进被复刻的旧目录。
3. 源码删除仅剩 .alc 时回退加载且 skipSourceValidation：被删模块字节码静默执行（对 bundle 形态是有意的，对源码项目无护栏）。
4. build.sh 预编译 stdlib 用 `|| true` 吞掉失败；cmake 裸构建完全跳过该步 → 过期 output/lib/*.alc 对新二进制执行陈旧 stdlib 逻辑（指纹不符时报错误导）。
5. 写缓存直接截断写目标路径（无 temp+rename/无写后校验，头无校验和）：并发双进程同入口互相撕裂；磁盘满返回 true。
6. `--code`/stdin 运行把 `.alc` 建在进程 cwd（cacheBase="."），缓存键随 cwd 漂移。
7. `ClearCache` 拼 `rm -f <dir>/*.alc` 未引号：空格路径按词分裂、glob 相对 cwd 展开（可删无关文件）。
8. 校验和通过但恶意/手改 payload 的长度字段无界分配（bytes/agg/module 计数、4GB 字符串），manifest 加载无 try/catch。

## 修复方向

依赖指纹（含导入图内容摘要）入校验；缓存头路径失效即重编译；删除源回退改为仅 bundle/安装形态允许（默认报错）；stdlib 预编译失败 fail loudly；temp+rename 原子写 + 头校验和；--code 禁缓存或锚定临时目录；ClearCache 用 filesystem API；反序列化全程设界。守卫：八形态各一（现 tests/cache 无依赖变更/移动 checkout/删除源用例）。

## 修复记录（2026-12-02）

1. **依赖指纹（项 1）**：缓存头新增依赖名（kCacheVersion 按 Owner 规则保持 1，格式失效靠编译器源指纹） + 内容指纹段（Save 经 ModuleLoader 以源文件目录为锚解析每个依赖并哈希；不可解析存零哈希、校验跳过不误伤）；IsValid 逐依赖比对，变更即失效。A/B：base.al 改值后旧码跑烤入旧默认值（lv=42 当 base=99），新码重编译取新值。跨模块继承夹具（`import base.Base as Base` 类限定别名形态）。
2. **路径锚失效（项 2）**：IsValid 增锚检查——sourceFile 的 canonical 路径 ≠ header.sourcePath → 失效重编译（移动 checkout 不再锚旧树）。探针：整目录复制后 imports 正常解析。
3. **删除源回退（项 3）**：保留 by-design——`--from-cache` 显式形态本就是"仅缓存执行"契约（bundle/安装形态依赖它），无源码护栏缺口未另行处理（票据保留记录）。
4. **stdlib 静默失败（项 4）**：build.sh 预编译 `|| true` → fail loudly（编译失败或缺 .alc 即 exit 1）；全量重建验证通过。
5. **非原子写（项 5）**：Save 改 temp 文件 + rename；写后 `!out` 检查（磁盘满不再假成功）；陈旧 .tmp 先清理。
6. **--code 缓存（项 6）**：SetBytecodeCacheEnabled(args.bytecodeCache && !usingCodeString)——code-string 运行无入口目录，禁用模块缓存（守卫 tests/cli/test_code_run_no_cwd_cache.al 断言 cwd 无 .alc）。
7. **ClearCache（项 7）**：shell `rm -f <dir>/*.alc` 改 std::filesystem 目录迭代（未引号路径/相对 cwd 展开风险闭合）；签名改 bool。
8. **payload 无界分配（项 8）**：上游已闭合——Load 全部计数（depCount/poolSize/codeCount/diagCount/ReadString/TypeAnnotation）均以 RemainingBytes 设界，读码确证。

守卫：`tests/cache/test_cache_dependency_change.al(+.expected/depfix_base.al/depfix_child.al)`（缓存单轮回归网；判别证据为上述 A/B 探针）、`tests/cli/test_code_run_no_cwd_cache.al`。焦点回归 cache/cli/module/basic/functions/coroutine 全绿；全量重建 exit 0。
