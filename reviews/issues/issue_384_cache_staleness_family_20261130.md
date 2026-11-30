# Issue #384: [cache·高] 缓存失效面家族（依赖变更不失效/移动 checkout 锚定旧路径/删除源执行陈旧码/stdlib 静默失败/非原子写/--code 污染 cwd/未引号 shell/恶意 payload 无界分配）

- **分类**: 字节码缓存（正确性与健壮性）
- **风险**: 高（三类"执行与源码不符"形态：陈旧类默认值、旧路径锚定、已删源码照跑）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P1 批次）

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
