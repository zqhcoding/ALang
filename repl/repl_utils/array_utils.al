#!al
# Array utility functions for the REPL
# A-Lang supports arrays with 0-based indexing, .len, for-in iteration

function array_length(arr) {
    return arr.len
}

function array_is_empty(arr) {
    return arr.len == 0
}

function array_contains(arr, value) {
    # Check if array contains a value
    for element : arr {
        if element == value {
            return true
        }
    }
    return false
}

function array_find(arr, value) {
    # Find the index of a value in array, -1 if not found
    idx = 0
    for element : arr {
        if element == value {
            return idx
        }
        idx += 1
    }
    return -1
}

function array_get(arr, idx) {
    # Get element at index, returns "" if out of bounds
    if idx < 0 {
        return ""
    }
    if idx >= arr.len {
        return ""
    }
    return arr[idx]
}

function array_slice(arr, start, end) {
    # Slice array from start to end (exclusive)
    # Since A-Lang has no array slice, we build a new array manually
    result = []
    idx = start
    while idx < end {
        if idx < arr.len {
            # We need to append to result array
            # Since A-Lang has no push, we use concatenation workaround
            result = result + [arr[idx]]
        }
        idx += 1
    }
    return result
}

function array_append(arr, value) {
    # Append a single value to an array
    # Since A-Lang has no push/append, use array concatenation
    return arr + [value]
}

function array_extend(arr, values) {
    # Append multiple values to an array
    return arr + values
}

function array_last(arr) {
    # Get the last element of an array
    if arr.len == 0 {
        return ""
    }
    return arr[arr.len - 1]
}

function array_join_string(arr, separator) {
    # Join array elements as strings with separator
    result = ""
    idx = 0
    for element : arr {
        if idx > 0 {
            result = result + separator
        }
        result = result + f"{element}"
        idx += 1
    }
    return result
}

function array_take_last(arr, n) {
    # Take the last n elements from an array
    if n >= arr.len {
        return arr
    }
    start = arr.len - n
    return array_slice(arr, start, arr.len)
}

function array_reverse(arr) {
    # Reverse an array
    result = []
    idx = arr.len - 1
    while idx >= 0 {
        result = result + [arr[idx]]
        idx -= 1
    }
    return result
}