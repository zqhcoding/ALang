# rebind_helper.al -- imported module function for the deep-recursion
# rebind regression: a pure-ALang module function called through the
# generic DoCall path (the shape that exercised the dangling caller-stack
# reference in CallCode).

function JoinPath(a, b) {
    if len(a) < 1 {
        return b
    }
    if a[len(a) - 1] == "/" {
        return a + b
    }
    return a + "/" + b
}
