#!al
# Test class methods that modify mutable collection attributes (list, dict, set, object)
# These test cases reproduce a segfault where calling mutation methods
# (append, pop, put, add, etc.) on class attributes from within class methods crashes.
# Bug: class method implicit-this access to mutable attributes for mutation
#      causes segfault in the VM.

# Helper: safe print without nested quotes in f-strings
function PrintResult(label, val) {
    <: "  "
    <: label
    <: " = "
    <: val
    <: "\n"
}

# === List mutation tests ===

function TestListAppend() {
    <: "Test class method calling list.append:\n"
    class Foo {
        items = []
        function Add(x) { items.append(x) }
        function Len() { return items.len }
    }
    f = Foo()
    f.Add("hello")
    PrintResult("len", f.Len())
    assert(f.Len() == 1)
    <: "  PASS: list.append in method\n"
}

function TestListMultipleAppend() {
    <: "\nTest class method calling list.append multiple times:\n"
    class Collector {
        data = []
        function Collect(x) { data.append(x) }
        function Size() { return data.len }
        function Get(i) { return data[i] }
    }
    c = Collector()
    c.Collect(10)
    c.Collect(20)
    c.Collect(30)
    PrintResult("size", c.Size())
    assert(c.Size() == 3)
    assert(c.Get(0) == 10)
    <: "  PASS: multiple list.append\n"
}

function TestListInsertAndRemove() {
    <: "\nTest class method calling list.insert and list.remove:\n"
    class Stack {
        items = []
        function Push(x) { items.append(x) }
        function InsertAt(idx, x) { items.insert(idx, x) }
        function RemoveVal(x) { items.remove(x) }
        function Len() { return items.len }
    }
    s = Stack()
    s.Push("a")
    s.Push("b")
    s.InsertAt(1, "c")
    PrintResult("len after insert", s.Len())
    s.RemoveVal("c")
    PrintResult("len after remove", s.Len())
    assert(s.Len() == 2)
    <: "  PASS: list.insert and list.remove\n"
}

function TestListPop() {
    <: "\nTest class method calling list.pop:\n"
    class Queue {
        items = []
        function Enqueue(x) { items.append(x) }
        function Dequeue() { return items.pop(0) }
        function Len() { return items.len }
    }
    q = Queue()
    q.Enqueue("first")
    q.Enqueue("second")
    val = q.Dequeue()
    PrintResult("dequeued", val)
    PrintResult("remaining", q.Len())
    assert(val == "first")
    assert(q.Len() == 1)
    <: "  PASS: list.pop in method\n"
}

function TestListClear() {
    <: "\nTest class method calling list.clear:\n"
    class Buffer {
        lines = []
        function AddLine(s) { lines.append(s) }
        function Flush() { lines.clear() }
        function Len() { return lines.len }
    }
    buf = Buffer()
    buf.AddLine("hello")
    buf.AddLine("world")
    PrintResult("len before flush", buf.Len())
    buf.Flush()
    PrintResult("len after flush", buf.Len())
    assert(buf.Len() == 0)
    <: "  PASS: list.clear in method\n"
}

function TestListReverse() {
    <: "\nTest class method calling list.reverse:\n"
    class Rev {
        data = []
        function Add(x) { data.append(x) }
        function Reverse() { data.reverse() }
        function Get(i) { return data[i] }
        function Len() { return data.len }
    }
    r = Rev()
    r.Add(1)
    r.Add(2)
    r.Add(3)
    r.Reverse()
    PrintResult("data[0]", r.Get(0))
    assert(r.Get(0) == 3)
    <: "  PASS: list.reverse in method\n"
}

function TestListSort() {
    <: "\nTest class method calling list.sort:\n"
    class Sorted {
        nums = []
        function Add(x) { nums.append(x) }
        function Sort() { nums.sort() }
        function Get(i) { return nums[i] }
        function Len() { return nums.len }
    }
    s = Sorted()
    s.Add(3)
    s.Add(1)
    s.Add(2)
    s.Sort()
    PrintResult("nums[0]", s.Get(0))
    assert(s.Get(0) == 1)
    <: "  PASS: list.sort in method\n"
}

# === Dict mutation tests ===

function TestDictPut() {
    <: "\nTest class method calling dict.put:\n"
    class Registry {
        entries = {}
        function Put(key, val) { entries.put(key, val) }
        function Get(key) { return entries.get(key) }
        function Has(key) { return entries.contains(key) }
        function Size() { return entries.len }
    }
    r = Registry()
    r.Put("name", "Alice")
    r.Put("age", 30)
    PrintResult("size", r.Size())
    PrintResult("name", r.Get("name"))
    PrintResult("has_age", r.Has("age"))
    assert(r.Size() == 2)
    <: "  PASS: dict.put/get in method\n"
}

function TestDictSubscriptStore() {
    <: "\nTest class method using dict subscript assignment:\n"
    class Config {
        opts = {}
        function Set(key, val) { opts[key] = val }
        function Get(key) { return opts[key] }
        function Len() { return opts.len }
    }
    c = Config()
    c.Set("mode", "debug")
    c.Set("level", 5)
    PrintResult("len", c.Len())
    PrintResult("mode", c.Get("mode"))
    assert(c.Len() == 2)
    <: "  PASS: dict subscript store in method\n"
}

function TestDictRemove() {
    <: "\nTest class method calling dict.remove:\n"
    class Cache {
        store = {}
        function Set(key, val) { store[key] = val }
        function Del(key) { store.remove(key) }
        function Len() { return store.len }
    }
    c = Cache()
    c.Set("k1", "v1")
    c.Set("k2", "v2")
    PrintResult("len", c.Len())
    c.Del("k1")
    PrintResult("len after del", c.Len())
    assert(c.Len() == 1)
    <: "  PASS: dict.remove in method\n"
}

function TestDictPop() {
    <: "\nTest class method calling dict.pop:\n"
    class Session {
        attrs = {}
        function Set(key, val) { attrs[key] = val }
        function Pop(key) { return attrs.pop(key) }
        function Len() { return attrs.len }
    }
    s = Session()
    s.Set("token", "abc")
    val = s.Pop("token")
    PrintResult("popped", val)
    PrintResult("remaining", s.Len())
    assert(val == "abc")
    assert(s.Len() == 0)
    <: "  PASS: dict.pop in method\n"
}

function TestDictClear() {
    <: "\nTest class method calling dict.clear:\n"
    class Store {
        data = {}
        function Put(key, val) { data[key] = val }
        function Clear() { data.clear() }
        function Len() { return data.len }
    }
    s = Store()
    s.Put("a", 1)
    s.Put("b", 2)
    PrintResult("len before clear", s.Len())
    s.Clear()
    PrintResult("len after clear", s.Len())
    assert(s.Len() == 0)
    <: "  PASS: dict.clear in method\n"
}

function TestDictMerge() {
    <: "\nTest class method calling dict.merge:\n"
    class MergeStore {
        data = {}
        function Put(key, val) { data[key] = val }
        function Merge(other) { data.merge(other) }
        function Len() { return data.len }
    }
    m = MergeStore()
    m.Put("a", 1)
    m.Merge({"b": 2, "c": 3})
    PrintResult("len after merge", m.Len())
    assert(m.Len() == 3)
    <: "  PASS: dict.merge in method\n"
}

# === Set mutation tests ===

function TestSetAdd() {
    <: "\nTest class method calling set.add:\n"
    class UniqueCollector {
        items = set()
        function Add(x) { items.add(x) }
        function Len() { return items.len }
        function Has(x) { return items.contains(x) }
    }
    u = UniqueCollector()
    u.Add(1)
    u.Add(2)
    u.Add(1)
    PrintResult("len", u.Len())
    PrintResult("has 2", u.Has(2))
    assert(u.Len() == 2)
    <: "  PASS: set.add in method\n"
}

function TestSetRemove() {
    <: "\nTest class method calling set.remove:\n"
    class TagSet {
        tags = set()
        function Add(tag) { tags.add(tag) }
        function Remove(tag) { tags.remove(tag) }
        function Len() { return tags.len }
    }
    t = TagSet()
    t.Add("red")
    t.Add("blue")
    PrintResult("len", t.Len())
    t.Remove("red")
    PrintResult("len after remove", t.Len())
    assert(t.Len() == 1)
    <: "  PASS: set.remove in method\n"
}

function TestSetPop() {
    <: "\nTest class method calling set.pop:\n"
    class RandomPicker {
        pool = set()
        function Add(x) { pool.add(x) }
        function Pick() { return pool.pop() }
        function Len() { return pool.len }
    }
    p = RandomPicker()
    p.Add(42)
    val = p.Pick()
    PrintResult("picked", val)
    PrintResult("remaining", p.Len())
    assert(val == 42)
    assert(p.Len() == 0)
    <: "  PASS: set.pop in method\n"
}

function TestSetClear() {
    <: "\nTest class method calling set.clear:\n"
    class ClearSet {
        members = set()
        function Add(x) { members.add(x) }
        function Clear() { members.clear() }
        function Len() { return members.len }
    }
    c = ClearSet()
    c.Add(1)
    c.Add(2)
    PrintResult("len before clear", c.Len())
    c.Clear()
    PrintResult("len after clear", c.Len())
    assert(c.Len() == 0)
    <: "  PASS: set.clear in method\n"
}

function TestSetUnion() {
    <: "\nTest class method calling set.union:\n"
    class SetUnion {
        data = set()
        function Add(x) { data.add(x) }
        function Union(other) { return data.union(other) }
        function Len() { return data.len }
    }
    s = SetUnion()
    s.Add(1)
    s.Add(2)
    result = s.Union({3, 4})
    PrintResult("union len", result.len)
    assert(result.len == 4)
    <: "  PASS: set.union in method\n"
}

# === Object (class instance) attribute tests ===

function TestObjectAttrMutation() {
    <: "\nTest class method modifying another object attribute:\n"
    class Inner {
        val = 0
        function Set(v) { val = v }
        function Get() { return val }
    }
    class Outer {
        inner = Inner()
        function SetInner(v) { inner.Set(v) }
        function GetInner() { return inner.Get() }
    }
    o = Outer()
    o.SetInner(99)
    PrintResult("inner.val", o.GetInner())
    assert(o.GetInner() == 99)
    <: "  PASS: object attr mutation via method\n"
}

function TestObjectAttrDirectSet() {
    <: "\nTest class method directly setting object sub-attribute:\n"
    class Point {
        x = 0
        y = 0
    }
    class Shape {
        pos = Point()
        function MoveTo(px, py) {
            pos.x = px
            pos.y = py
        }
        function GetX() { return pos.x }
        function GetY() { return pos.y }
    }
    s = Shape()
    s.MoveTo(5, 10)
    PrintResult("pos.x", s.GetX())
    PrintResult("pos.y", s.GetY())
    assert(s.GetX() == 5)
    assert(s.GetY() == 10)
    <: "  PASS: object sub-attr direct set\n"
}

function TestObjectWithListAttr() {
    <: "\nTest class with object attribute that has a list:\n"
    class Container {
        items = []
        function Add(x) { items.append(x) }
        function Len() { return items.len }
    }
    class Holder {
        box = Container()
        function AddItem(x) { box.Add(x) }
        function BoxLen() { return box.Len() }
    }
    h = Holder()
    h.AddItem("a")
    h.AddItem("b")
    PrintResult("box.len", h.BoxLen())
    assert(h.BoxLen() == 2)
    <: "  PASS: object with list attr\n"
}

function TestObjectWithDictAttr() {
    <: "\nTest class with object attribute that has a dict:\n"
    class Mapper {
        mapping = {}
        function Put(key, val) { mapping[key] = val }
        function Len() { return mapping.len }
    }
    class App {
        mapper = Mapper()
        function Register(key, val) { mapper.Put(key, val) }
        function MapLen() { return mapper.Len() }
    }
    a = App()
    a.Register("cmd", "run")
    PrintResult("mapper.len", a.MapLen())
    assert(a.MapLen() == 1)
    <: "  PASS: object with dict attr\n"
}

# === Mixed collection tests ===

function TestMixedListAndDict() {
    <: "\nTest class with both list and dict attributes:\n"
    class Mixed {
        items = []
        meta = {}
        function AddItem(x) { items.append(x) }
        function SetMeta(key, val) { meta[key] = val }
        function ItemsLen() { return items.len }
        function MetaLen() { return meta.len }
    }
    m = Mixed()
    m.AddItem("a")
    m.AddItem("b")
    m.SetMeta("count", 2)
    PrintResult("items.len", m.ItemsLen())
    PrintResult("meta.len", m.MetaLen())
    assert(m.ItemsLen() == 2)
    assert(m.MetaLen() == 1)
    <: "  PASS: mixed list and dict\n"
}

function TestMixedListDictSet() {
    <: "\nTest class with list, dict, and set attributes:\n"
    class AllThree {
        l = []
        d = {}
        s = set()
        function AddList(x) { l.append(x) }
        function AddDict(key, val) { d[key] = val }
        function AddSet(x) { s.add(x) }
        function ListLen() { return l.len }
        function DictLen() { return d.len }
        function SetLen() { return s.len }
    }
    a = AllThree()
    a.AddList(1)
    a.AddDict("k", "v")
    a.AddSet(42)
    PrintResult("list.len", a.ListLen())
    PrintResult("dict.len", a.DictLen())
    PrintResult("set.len", a.SetLen())
    assert(a.ListLen() == 1)
    assert(a.DictLen() == 1)
    assert(a.SetLen() == 1)
    <: "  PASS: mixed list, dict, set\n"
}

# === this. prefix tests ===

function TestThisExplicitListAppend() {
    <: "\nTest using 'this.' prefix for list.append:\n"
    class Bar {
        data = []
        function Push(x) { this.data.append(x) }
        function Len() { return this.data.len }
    }
    b = Bar()
    b.Push(42)
    PrintResult("len", b.Len())
    assert(b.Len() == 1)
    <: "  PASS: this.data.append\n"
}

function TestThisExplicitDictPut() {
    <: "\nTest using 'this.' prefix for dict.put:\n"
    class Map {
        entries = {}
        function Add(key, val) { this.entries.put(key, val) }
        function Len() { return this.entries.len }
    }
    m = Map()
    m.Add("x", 1)
    PrintResult("len", m.Len())
    assert(m.Len() == 1)
    <: "  PASS: this.entries.put\n"
}

function TestThisExplicitSetAdd() {
    <: "\nTest using 'this.' prefix for set.add:\n"
    class Unique {
        members = set()
        function Add(x) { this.members.add(x) }
        function Len() { return this.members.len }
    }
    u = Unique()
    u.Add(10)
    PrintResult("len", u.Len())
    assert(u.Len() == 1)
    <: "  PASS: this.members.add\n"
}

# === Two instances independence tests ===

function TestTwoInstancesList() {
    <: "\nTest two instances have independent list attributes:\n"
    class Box {
        items = []
        function Add(x) { items.append(x) }
        function Len() { return items.len }
    }
    b1 = Box()
    b2 = Box()
    b1.Add("a")
    b2.Add("x")
    b2.Add("y")
    PrintResult("b1.len", b1.Len())
    PrintResult("b2.len", b2.Len())
    assert(b1.Len() == 1)
    assert(b2.Len() == 2)
    <: "  PASS: two instances independent list\n"
}

function TestTwoInstancesDict() {
    <: "\nTest two instances have independent dict attributes:\n"
    class Config {
        opts = {}
        function Set(key, val) { opts[key] = val }
        function Len() { return opts.len }
    }
    c1 = Config()
    c2 = Config()
    c1.Set("a", 1)
    c2.Set("b", 2)
    c2.Set("c", 3)
    PrintResult("c1.len", c1.Len())
    PrintResult("c2.len", c2.Len())
    assert(c1.Len() == 1)
    assert(c2.Len() == 2)
    <: "  PASS: two instances independent dict\n"
}

<: "=== Class Mutable Attribute Mutation Tests ===\n"
TestListAppend()
TestListMultipleAppend()
TestListInsertAndRemove()
TestListPop()
TestListClear()
TestListReverse()
TestListSort()
TestDictPut()
TestDictSubscriptStore()
TestDictRemove()
TestDictPop()
TestDictClear()
TestDictMerge()
TestSetAdd()
TestSetRemove()
TestSetPop()
TestSetClear()
TestSetUnion()
TestObjectAttrMutation()
TestObjectAttrDirectSet()
TestObjectWithListAttr()
TestObjectWithDictAttr()
TestMixedListAndDict()
TestMixedListDictSet()
TestThisExplicitListAppend()
TestThisExplicitDictPut()
TestThisExplicitSetAdd()
TestTwoInstancesList()
TestTwoInstancesDict()
<: "\n=== All Tests Completed ===\n"
