#!al
# Bottom module in deep chain - contains shared state

_data = []

function Push(val) {
    extern _data
    _data.append(val)
}

function Pop() {
    extern _data
    if _data.len == 0 { return void }
    return _data.pop()
}

function Len() {
    extern _data
    return _data.len
}

function GetAll() {
    extern _data
    return _data
}
