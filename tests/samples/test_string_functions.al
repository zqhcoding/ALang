# Test string function parameters and return types

function greet(name) {
    return "Hello " + name
}

function concat_strings(a, b, c) {
    result = a + b + c
    return result
}

function format_message(prefix, value) {
    return prefix + ": " + value
}

# Test string functions
msg1 = greet("Alice")
<: msg1

msg2 = concat_strings("Hello", " ", "World")
<: msg2

msg3 = format_message("Status", "OK")
<: msg3