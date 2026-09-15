# Issue #43: SPEC fs/path 模块行为失实族：BOM/touch/expandUser/open mode/isLink/readLine 4KB 等

- **分类**：SPEC 一致性（原生模块 fs/path）
- **风险等级**：高（多项规范性描述与实现相反；含待所有者裁决项）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC8/§E

## 现象（`modules/fs/`、`modules/path/` 自 2026-09-10 无变更，全部在基线 `78cdcb41` 成立）

### 崩溃相关（fs.walk 契约失守部分）
- `fs.walk` 异常表列 `PermissionError`，实现 stat 阶段 EACCES 映射为 `OSError`；迭代阶段直接崩溃/截断——主体归 **issue #29**，本单跟踪异常表口径。

### SPEC 声称、实现未做（需所有者裁决：补实现或改文档）
- `fs.readFile` "自动剥离 BOM"（7106/7245 行区段 @78cdcb41）：实现不剥（实测 BOM 保留；`tests/lexer/test_utf8_bom.al` 还引用了这条声称）。
- `fs.touch` "存在则更新 mtime/atime"（7129/8005 行区段）：实现仅 `fopen(a)+fclose`，实测 mtime 不变。
- `fs.open` 非法 mode（如 `"q"`、`"xy"`）抛 ValueError（7170 行区段）：实现只校验首字符 ∈ {r,w,a,x}；实测 `"xy"` 对已存在文件 → FileExistsError、对不存在文件 → 静默创建，语义随文件存在与否漂移。

### 实现与 SPEC 相反、实现侧有明确注释（需所有者裁决）
- `path.expandUser` HOME 未设置：SPEC"原样返回"（8768 行区段）vs 实现抛 `OSError`（`path_adapter.cc` 注释自述 "SPEC sec.12.3.7: no silent passthrough"——**实现注释与 SPEC 正文各执一词**）；且 expandUser 异常表仅列 TypeError，漏 OSError。

### 实现为准、文档失实（文档侧修正）
- `fs.stat.isLink`（7883 行区段）："stat 跟随符号链接所以通常 false；用 lstat 才能判链接"——实现对**原始路径**做 `is_symlink`，符号链接返回 true（实测）。
- `f.readLine`"单行最长 4KB（超过则分多次返回）"（8276 行区段）：实现动态增长缓冲，行长无上限（实测 6000 字符行一次返回）。
- `fs.readBytes` 边界"用 `.decode()` 转 str，非法 UTF-8 时抛 ValueError"（7297 行区段）：默认 replace 模式不抛——归 #38 同批。
- `f.writeBytes`"强制接受 bytes"（8035/8113 行区段）：实现也接受 str（按 strlen 取长；str 含 NUL 时截断，宜注明）。
- `os.chmod`/`fs.chmod` Windows 边界描述（7971–7975 行区段等三处）："仅支持设置只读位"——实现直接抛 OSError（不支持），异常表侧正确。
- `fs.mkDir` "创建权限默认 0755"（实际 = 0777 & ~umask，宜写"受 umask 影响，通常 0755"）。
- §12.3.0 路径解析约定自相矛盾（5057 vs 5064 行区段）："**所有**接收路径参数的 fs/**path** 模块函数自动应用 ResolvePath（展开 ~、weakly_canonical、基于 cwd）" vs 三行后"path 模块除 resolve 外均为纯词法操作，不访问文件系统"。实现支持后者：ResolvePath 仅存在于 fs；`fs.realpath` 也绕过它、不展开 `~`（实测 `fs.realpath("~/x")` → `$cwd/~/x`）——5064 行"realpath 是唯一同时展开 ~ 的函数"同样为假。
- `path.sep`（8352 行区段）："POSIX `/`，Windows `\`"——实现恒 `"/"`（`path_module.cc` 注释自证 cross-platform consistency；path 函数返回值统一正斜杠）。8414/8427/8459 行区段"返回值（OS 原生分隔符）"声称同样失实。
- path.join 异常表坏表（8393 行区段，多余第三列）。
- `f.fileno` 示例注释"可用于 os.kill 等"（8335 行区段）——os.kill 收 pid 非 fd，误导（误用会杀到无关进程）。
- 失效引用："支持 §12.3.6.16 起的 FileObj 方法"（7163 行区段）——§12.3.6 下无编号子节。

## 复现

```bash
printf '\xEF\xBB\xBFhello' > /tmp/bom.txt
./output/bin/al -c 'import fs
s = fs.readFile("/tmp/bom.txt")
<: s.len'                                        # 6（BOM 未剥离，SPEC 称自动剥离）
./output/bin/al -c 'import path
<: path.sep'                                     # / （Windows 上 SPEC 称 \）
```

## 修复方案建议（供开发者合入）

1. 裁决类（BOM/touch/open mode/expandUser）：补实现对齐 SPEC，或改 SPEC 如实描述——二者取一。
2. 文档类：isLink、readLine 4KB、writeBytes str、chmod Windows、mkDir umask、ResolvePath 范围（改为"除 fs.realpath 外的 fs 函数"）、path.sep 恒 `/`、坏表、fileno 注释、失效引用。
3. `fs.walk` 异常表与 #29 的修复方向联动（PermissionError vs OSError）。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；fs.walk 崩溃主体归 #29；§27.3 `.position` 缺行归 #49
