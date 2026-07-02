import cross_file_parent_lib.Parent

function TestInheritAttrDefault() {
    class Child(Parent) {
        function greet() { return "hello" }
    }

    c = Child()
    assert(c.x == 42, "cross-file inherited attr default")
    assert(c.getX() == 42, "cross-file inherited method")
    assert(c.greet() == "hello", "own method")
    <: "PASS: cross-file inherited attr default\n"
}

function TestInheritMethodOverride() {
    class Child(Parent) {
        function getX() { return 99 }
    }

    c = Child()
    assert(c.getX() == 99, "cross-file method override")
    assert(c.x == 42, "attr still from parent")
    <: "PASS: cross-file method override\n"
}

function TestInheritMultiLevel() {
    class Middle(Parent) {
        function middle() { return "mid" }
    }
    class GrandChild(Middle) {
        function grand() { return "grand" }
    }

    gc = GrandChild()
    assert(gc.x == 42, "multi-level cross-file attr")
    assert(gc.getX() == 42, "multi-level cross-file method")
    assert(gc.middle() == "mid", "multi-level own method")
    assert(gc.grand() == "grand", "grandchild own method")
    <: "PASS: multi-level cross-file inheritance\n"
}

function TestChildOwnAttrs() {
    class Child(Parent) {
        y = 7
    }

    c = Child()
    assert(c.x == 42, "cross-file parent attr")
    assert(c.y == 7, "child own attr")
    <: "PASS: child own attrs with cross-file parent\n"
}

function TestParentInstance() {
    p = Parent()
    assert(p.x == 42, "parent instance from import")
    assert(p.getX() == 42, "parent method from import")
    <: "PASS: parent class works independently\n"
}

TestInheritAttrDefault()
TestInheritMethodOverride()
TestInheritMultiLevel()
TestChildOwnAttrs()
TestParentInstance()
<: "\nAll cross-file inheritance tests done\n"
