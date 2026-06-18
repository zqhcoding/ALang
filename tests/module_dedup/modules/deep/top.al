#!al
# Top module in deep chain - imports middle, provides access to bottom state

import level1/middle

function Write(val) {
    middle.PushData(val)
}

function Read() {
    return middle.PopData()
}

function Size() {
    return middle.DataLen()
}
