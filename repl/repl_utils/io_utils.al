#!al
# I/O utility functions for the REPL
# Uses A-Lang's <: output operator and >:input for stdin reading

function ReadLine() {
    # Read a line from stdin
    # >:input auto-detects type: quoted input becomes string,
    # input with . becomes float, otherwise becomes int
    # For REPL input, we always want string, so user should type quoted input
    line = >:input
    return line
}

function WriteLine(s) {
    <: %"{s}\n"
}

function WriteString(s) {
    <: s
}

function WritePrompt(prompt) {
    <: prompt
}

function WriteError(s) {
    <: %"Error: {s}\n"
}

function WriteInfo(s) {
    <: %"  {s}\n"
}

function FormatValue(val) {
    return %"{val}"
}