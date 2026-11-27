# Issue #146: [stdlib/功能·低] 字符串缺无参空白 trim（strip/rstrip 仅做前后缀剥离）

- **分类**: 标准库字符串方法能力缺口
- **风险**: **低**（可自行实现，但属于 Python 式字符串模型下的高频常规操作，现语义
  易误用：`strip(x)` 是「剥前缀」而非「去空白」）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-12 审计方审计复核确认：实现 `17300502` 在树、SPEC §12.3/§9.6.11 同步、守卫 `tests/string/test_str_strip_trim_forms.al` 复跑绿。汇总记录中该行已先行刷新，本工单的状态行此次补同步）

## 现象

SPEC §12.3 字符串方法表中 `strip(prefix)` / `rstrip(suffix)` 是**前后缀剥离**：

```al
<: "hello.py".strip("hello.")   # "py"
```

无参调用报错：

```al
s = "  hello  "
<: s.strip()
# TypeError: str.strip() requires a string argument
```

即没有去除首尾空白（空格/制表符/换行等）的内置途径。处理外部输入（命令行参数、
配置项、文件行）时是高频操作，当前只能手写循环逐字符裁剪。

## 期望（二选一或并行）

1. `strip()` / `lstrip()` / `rstrip()` 允许无参调用，默认去除首尾 Unicode 空白
   （与 `str.trim` 类语义，Python 兼容形态，学习成本最低）。
2. 或新增独立的 `trim()` 方法族，现有 `strip(prefix)` 剥前缀语义保持不变。

注意与既有别名拒绝规则（`rStrip` 等错误别名报错）的命名一致性。

## 复现

```bash
output/bin/al /tmp/repro_strip.al
# TypeError: str.strip() requires a string argument
```
