#!al
# Dependency module mirroring the lamA agent/_config.al pattern:
# imports the native `path` module, uses `path` as a for-loop element name,
# then calls a path module method after the loop (lamA _config.al:259).
import path

function SlashConfig() {
    candidates = ["missing1.json", "missing2.json"]
    found = void
    for path : candidates {
        if found == void {
            found = path
        }
    }
    # Before the fix this resolved to the loop's last string value and raised
    # "error: unknown string method 'toSlash'" at runtime
    return path.toSlash("/home/u/.config/lama/lama.json")
}
