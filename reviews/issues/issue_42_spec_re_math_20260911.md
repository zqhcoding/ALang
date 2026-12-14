# Issue #42: SPEC re 模块 `\w \d \s` Unicode 声明失实 + math 概括句与自身函数表矛盾

- 分类：SPEC 一致性（原生模块 re/math）
- 风险等级：中
- 日期：2026-09-11
- 状态：resolved（2026-09-12 专项完成；实现修复或 SPEC 刷新已完成，记录见 reviews/issues/summary.md）
- 发现来源：`reviews/spec_audit_20260911.md` §E

## 现象（基线 `78cdcb41` 验证）

### 1. re：`\w`/`\d` 未启用 UCP 模式，"按 Unicode 码点处理"声明对字符类不成立
SPEC §12.3.1（5133 行区段 @78cdcb41）："正则编译时启用 UTF 模式（`PCRE2_UTF`），模式与文本均按 **Unicode 码点**处理，`.`、`\w`、`\d` 等元字符作用于字符（码点）而非字节"。

实现：`modules/re/re_adapter.cc` 仅 `MapToPcre2Flags(userFlags) | PCRE2_UTF`，没有启用 `PCRE2_UCP`（`re_module.cc` 自注释 "RE_A 8 → (default, no PCRE2_UCP)"）。实测：
- `re.findAll("\\d", "1٢٣4")` → `[1, 4]`（`\d` 不匹配阿拉伯-印度数字 ٢）
- `re.findAll("\\w", "a日本b")` → `[a, b]`（`\w` 不匹配 CJK（中日韩）字符）

偏移量按码点计算属实（实测 `m.start()==2` 对多字节文本正确），但 `\d`/`\w`/`\s` 只匹配 ASCII，SPEC 的笼统声明对其错误。

### 2. math 概括句被同节函数表推翻
SPEC §12.3.4 开头（6166 行区段）："所有函数接受 `int|float` 参数…返回 `float`（除 `min`/`max` 当两参皆 `int` 时返 `int`）"。同节表格：`math.sign → int`、`math.gcd/lcm → int`、`math.clamp → num`、`math.sum/prod → num`、`is* → bool`。实现与详表一致（`math_adapter.cc` MathSign/MakeInt、MathClamp int 保持、MathSum int 路径），概括句失实。

（旁注：math"bool 不视作 int"的口径与实现一致，但与 §4.2 bool 行不一致，形成 SPEC 内部口径分裂；§4.2 侧归 #31。）

### 3. 杂项
- `re.compile` 总览表返回类型 `RegexObject|void`（5164 行区段）：实现编译失败抛 `RegexError`、成功必返对象，永不返 void；与详细规格（"(pattern, flags) -> RegexObject"+"编译失败抛 RegexError"）矛盾。
- 失效引用："见 §12.3.1.x Match 方法"——SPEC 中不存在这个编号小节。

## 复现

```bash
./output/bin/al -c 'import re
<: re.findAll("\\d", "1٢٣4")'   # [1, 4]（\d 未按 Unicode 码点匹配）
```

## 修复方案建议（供开发者合入）

1. §12.3.1 改为区分表述："`.` 与匹配偏移按码点；`\d`/`\w`/`\s` 默认仅 ASCII（未启用 PCRE2_UCP）"；如需 UCP 语义另立功能单。
2. §12.3.4 概括句改为"多数函数返回 float；min/max/clamp/sum/prod 保 int，sign/gcd/lcm 返 int，is* 返 bool"。
3. 总览表删去 `|void`；失效引用改为"见下文 Match 对象方法"。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`
