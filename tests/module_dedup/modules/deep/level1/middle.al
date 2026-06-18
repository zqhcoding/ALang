#!al
# Middle module in deep chain - imports bottom

import level2/bottom

function PushData(val) {
    bottom.Push(val)
}

function PopData() {
    return bottom.Pop()
}

function DataLen() {
    return bottom.Len()
}
