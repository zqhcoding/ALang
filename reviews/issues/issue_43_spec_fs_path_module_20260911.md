# Issue #43: SPEC fs/path 模块行为失实族：BOM/touch/expandUser/open mode/isLink/readLine 4KB 等

- **分类**：SPEC 一致性（原生模块 fs/path）
- **风险等级**：高（多项规范性描述与实现相反，其中包含待所有者裁决的条目）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；需要改实现的已改完，需要改 SPEC 的已更新，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC8/§E

## 现象（`modules/fs/`、`modules/path/` 自 2026-09-10 无变更，全部在基线 `78cdcb41` 成立）

### 崩溃相关（fs.walk 契约失守部分）
- `fs.walk` 异常表列 `PermissionError`，实现 stat 阶段 EACCES 映射为 `OSError`；迭代阶段直接崩溃或者截断。主体问题归 issue #29，本单只跟踪异常表的描述口径。

### SPEC 声称、实现未做（需所有者裁决：补实现或改文档）
- `fs.readFile` "自动剥离 BOM"（7106/7245 行区段 @78cdcb41）：实现不剥（实测 BOM 保留；`tests/lexer/test_utf8_bom.al` 还引用了这条声称）。
- `fs.touch` "存在则更新 mtime/atime"（7129/8005 行区段）：实现只有 `fopen(a)+fclose`，实测 mtime 不变。
- `fs.open` 非法 mode（如 `"q"`、`"xy"`）抛 ValueError（7170 行区段）：实现只校验首字符 ∈ {r,w,a,x}。实测 `"xy"` 对已存在的文件报 FileExistsError，对不存在的文件则静默创建，语义随文件是否存在而漂移。

### 实现与 SPEC 相反、实现侧有明确注释（需所有者裁决）
- `path.expandUser` HOME 未设置：SPEC 说"原样返回"（8768 行区段），实现抛 `OSError`。`path_adapter.cc` 的注释自述 "SPEC sec.12.3.7: no silent passthrough"，也就是实现注释与 SPEC 正文说法不一致。另外 expandUser 的异常表只列了 TypeError，漏了 OSError。

### 实现为准、文档失实（文档侧修正）
- `fs.stat.isLink`（7883 行区段）：文档说"stat 跟随符号链接所以通常 false；用 lstat 才能判链接"，实现却对原始路径做 `is_symlink`，符号链接返回 true（实测）。
- `f.readLine`"单行最长 4KB（超过则分多次返回）"（8276 行区段）：实现是动态增长的缓冲，行长没有上限（实测 6000 字符的行一次返回）。
- `fs.readBytes` 边界"用 `.decode()` 转 str，非法 UTF-8 时抛 ValueError"（7297 行区段）：默认的 replace 模式不抛。这一条归入 #38 同一批处理。
- `f.writeBytes`"强制接受 bytes"（8035/8113 行区段）：实现也接受 str（按 strlen 取长度；str 含 NUL 时会被截断，文档宜注明）。
- `os.chmod`/`fs.chmod` Windows 边界描述（7971–7975 行区段等三处）：文档说"仅支持设置只读位"，实现直接抛 OSError（不支持）。异常表一侧是正确的。
- `fs.mkDir` "创建权限默认 0755"（实际为 0777 & ~umask，宜写"受 umask 影响，通常 0755"）。
- §12.3.0 路径解析约定自相矛盾（5057 与 5064 行区段）：5057 说"所有接收路径参数的 fs/path 模块函数自动应用 ResolvePath（展开 ~、weakly_canonical、基于 cwd）"，三行之后又说"path 模块除 resolve 外均为纯词法操作，不访问文件系统"。实现支持后者：ResolvePath 只存在于 fs；`fs.realpath` 也绕过它、不展开 `~`（实测 `fs.realpath("~/x")` 返回 `$cwd/~/x`）。因此 5064 行"realpath 是唯一同时展开 ~ 的函数"同样不实。
- `path.sep`（8352 行区段）：文档说"POSIX `/`，Windows `\`"，实现始终返回 `"/"`（`path_module.cc` 的注释自述理由为 cross-platform consistency，path 函数的返回值统一用正斜杠）。8414/8427/8459 行区段"返回值（OS 原生分隔符）"的说法同样失实。
- path.join 异常表是坏表（8393 行区段，多出一个第三列）。
- `f.fileno` 示例注释"可用于 os.kill 等"（8335 行区段）：os.kill 接受的是 pid 而不是 fd，这条注释有误导性，误用会把信号发给无关进程。
- 失效引用："支持 §12.3.6.16 起的 FileObj 方法"（7163 行区段）：§12.3.6 之下没有带编号的子节。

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

1. 裁决类（BOM/touch/open mode/expandUser）：要么补实现以对齐 SPEC，要么修改 SPEC 如实描述，二者取其一。
2. 文档类：isLink、readLine 4KB、writeBytes str、chmod Windows、mkDir umask、ResolvePath 范围（改为"除 fs.realpath 外的 fs 函数"）、path.sep 始终为 `/`、坏表、fileno 注释、失效引用。
3. `fs.walk` 异常表与 #29 的修复方向联动（PermissionError 还是 OSError）。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；fs.walk 崩溃主体归 #29；§27.3 `.position` 缺行归 #49
