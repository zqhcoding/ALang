# tofix Issue #69: dict/set 键/元素合法性统一检查（拒绝容器键）

- **修复**: 2026-09-18（提交 `2599f701`）
- **对应 issue**: `issue_69_dict_set_list_key_accept_20260917.md`
- **状态**: **resolved**（2026-09-19 蓝军第二轮验收通过；首轮阻塞项 conv_int_str 性能回归与微漂移经 21a100d8 消除，A/B 复验通过）

## 根因与修复

SPEC §18.6 明文 dict/set 不支持的键/元素类型（如嵌套 list）抛 TypeError、
§10.1 键合法清单为封闭式（不含容器），实现却在所有入口放行并以对象身份
作 hash——内容相等查找 miss、变异键搁浅条目。三个缺口：

1. `dict()`/`set()` 构造（字面量同路）：键类型白名单含 `SlotObject`
   泛指——list/dict/set 实例（均为 SlotObject）被整体放行；
2. `InstStoreSubscript` dict 分支：键零校验；
3. `dict.put()/insert()`、`set.add()`：零校验。

修复：新增统一谓词 `IsLegalContainerKey`（允许 int/float/bool/str/bytes/
type 对象/异常/非容器类实例——前五者与 type 的 hash 均为内容基；容器
实例（listData/dictData/setData 非空）与 tensor 等其余类型拒绝），应用于
全部入口。**不改动源码调用面之外的第三分发路径会导致漏网**——实际共修
五处：两 intrinsic 构造、StoreSubscript dict 分支、HandleDictMethod put、
HandleSetMethod add，外加 `InstCallMethod`/`InstCallBuiltinMethod` 中 set.add
的两条指针比较快路径与融合 BUILTIN_ADD 指令（先期只改 HandleSetMethod
时探针实测 `s.add([3])` 仍经快路径放行，印证必须全路径覆盖）。

bytes/type 键从「构造拒绝、下标放行」的两态统一为放行（hash/相等均为
内容基，无搁浅问题，与 issue 修复建议一致）。

## 验证记录（红方）

- 守卫 `tests/dict/test_dict_list_key_reject.al` 转正（dict() 构造、set()
  构造、dict 字面量、下标写四形态全部 TypeError）。
- 探针（六路径全拒）：`d[[1,2]]=v`、`{[1,2]:3}`、`dict([1],2)`、
  `set([1])`、`s.add([3])`、`d.put([9],1)`；合法键不回归：int/float/bool/
  str/bytes/type 对象/类实例七类键实测可写可读。
- `test_dict_methods_battery.al`、`test_set_ops_battery.al`、
  `test_dict_methods.al`、tests/dict、tests/set、tests/builtin 全绿。
