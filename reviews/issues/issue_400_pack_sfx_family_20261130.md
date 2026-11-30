# Issue #400: [pack·中] 打包家族（run/--capability-scan 劫持/缓存目录可控/前缀误删/exec 位/--pack 自毁）

- **分类**: CLI 打包与自解压
- **风险**: 中（嵌入程序可被宿主参数绕过；不可信缓存根可换栽字节码；同名前缀误删他应用；--pack 输出指向解释器即自毁）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P4 批次）

## 家族清单

1. `--capability-scan` 与 `run` 子命令在 SFX 分支**之前**派发：`myapp run /tmp/evil.al` 运行任意脚本、`myapp --capability-scan x` 扫描外部文件，嵌入程序被绕过（打包契约承诺除 --install/--uninstall/--version 外逐字转发）。
2. 解压根完全由 `AL_SFX_CACHE_DIR` 决定；Windows 属主校验直接返回 true；euid 校验在读取树之前——可写该根的攻击者在校验后换目录（TOCTOU）栽入字节码。
3. 过期缓存清理与卸载按 `name.compare(0, prefix.size(), prefix)==0` 裸前缀匹配：tag "foo" 误删 "foo-bar-<sha>" 目录。
4. ALPA 条目 exec 位写入侧从未设置（AlpaSource 无 attrs 字段）：打包的可执行 helper 提取后无 +x，应用派生即 Permission denied。
5. `al --pack s.al -o $(which al)`：先 truncate 输出再读解释器 → 解释器被清零且报 read failed（无同文件守卫）。

## 修复方向

SFX 形态先截获保留字再转发其余参数；缓存根拒绝不可信/校验后重新验证（或读前 lstat 全链）；前缀匹配改为段精确（`tag-sha` 全名或下一字符不在 tag 字符集）；补 exec 位写入；PackApp 加同文件守卫。守卫：五形态（hijack、不可信根、前缀冲突、exec 位端到端、自毁守卫）。
