# A recursive object lookup assigned inside a hot loop must remain available after the loop.
# Observed on the macOS arm64 release binary: the first size passes, but subsequent sizes
# leave the local result as void with just-in-time compilation enabled. Interpretation passes.
# Run: output/bin/al --bytecode-cache=disable tests/jit/test_jit_recursive_lookup_loop_result.al
# Control: add --jit=disable to the same command. Both modes must print all three successful sizes.

class SearchNode {
    id = ""
    children = []

    function Init(id) {
        this.id = id
        return this
    }

    function Find(target) {
        if id == target {
            return this
        }
        for child : children {
            found = child.Find(target)
            if found != void {
                return found
            }
        }
        return void
    }

    function Add(child) {
        assert(Find(child.id) == void, "duplicate child")
        children.append(child)
        return this
    }
}

class SearchTree {
    root = void

    function Init(root) {
        this.root = root
        return this
    }

    function Find(target) {
        return root.Find(target)
    }
}

function Make(count) {
    root = SearchNode().Init("root")
    for index : range(count) {
        root.Add(SearchNode().Init(%"item{index}"))
    }
    return SearchTree().Init(root)
}

function Measure(count) {
    tree = Make(count)
    target = %"item{count - 1}"
    found = void
    for iteration : range(1000) {
        found = tree.Find(target)
    }
    print(%"count={count} result={found == void ? 'missing' : found.id}\n")
    assert(found != void, %"lookup result disappeared after the loop for count={count}")
    assert(found.id == target, "lookup returned a different node")
}

for count : [32, 128, 512] {
    Measure(count)
}
