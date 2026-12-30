# Issue #530: [vm/weak·中] 反射读取对非 weak 声明属性也无条件解包：同一属性四种读取两种答案（#501 修复的过解包面）

- 类别：弱引用/反射
- 风险：中（读写不对称：点号读回持有者、getattr/vars/原生读回目标；目标死亡后反射路径报 void 而持有者仍存活）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-19 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_530.md）

## 现象（实测，macOS arm64 release）

```al
class Box { w }
class Payload { tag }
p = Payload(0); p.tag = 7
b = Box(0)
b.w = weakref(p)
type(b.w)                  # weakref（点号读回持有者，正确）
type(getattr(b, "w"))      # Payload   —— 被解包成目标！
type(vars(b)["w"])         # Payload   —— 同上
p = void（+settle）
b.w.get() == void          # true（持有者存活、目标已死）
getattr(b, "w") == void    # true      —— 反射路径直接报 void
vars(b)["w"] == void       # true      —— 同上
```

同一属性四种读取两种答案；死亡判定也随读取路径分叉。用户自建 weakref 存入普通属性是完全合法的用法（非 `weak` 声明字段）。

## 复现测试用例

`tests/gc/test_gc_weak_attr_reflection_parity.al`（守卫已写入仓库，当前 RED：`getattr must answer like the dot read, got Payload`）。

## SPEC 引用

§15/§18.6（getattr/vars 契约：返回属性的真实值）；#501 修复声明"getattr、vars 与原生 GetAttr 读 weak 属性返回目标值"——"weak 属性"应限定为 weak 声明字段，实现按"槽内含 weakData 即解包"实现，面过宽。

## 源码证据

`lang/c/vm/core/intrinsics.cc:3989`（getattr 分支无条件 WeakAttrUnwrap）、`:3427`（vars 快照同）；`lang/c/vm/module_api.cc:1101/1116`（原生 GetAttr 平/哈希路径）；`lang/c/vm/core/ops/call.cc:2162/3720`（方法调用属性回退取 callable 也解包——`obj.cb()` 会把用户 weakref 解包成目标函数直接调用，而 `(obj.cb)()` 报 not-callable）。对照点号读全部有门控（`attr.cc` isWeakAttr 系列）。

## 影响

依赖 getattr/vars 的序列化、调试器、依赖追踪读到与点号不同的对象；方法回退调用把持有者当目标调用。

## 修复方向

反射读取与原生 GetAttr 的解包加与点号读相同的 isWeakAttr 门控（仅 weak 声明字段解包）；方法回退取 callable 同门控。
