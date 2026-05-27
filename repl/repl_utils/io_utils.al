#!al
# I/O utility functions for the REPL
# Uses A-Lang's <: output operator and >:input for stdin reading

function read_line() {
    # Read a line from stdin
    # >:input auto-detects type: quoted input becomes string,
    # input with . becomes float, otherwise becomes int
    # For REPL input, we always want string, so user should type quoted input
    line = >:input
    return line
}

function write_line(s) {
    <: %"{s}\n"
}

function write_string(s) {
    <: s
}

function write_prompt(prompt) {
    <: prompt
}

function write_error(s) {
    <: %"Error: {s}\n"
}

function write_info(s) {
    <: %"  {s}\n"
}

function format_value(val) {
    return %"{val}"
}