#!al
# REPL special variables simulation (*1, *2, *3, *e)
# Tracks the last 3 results and the last error

class Specials {
    # Last 3 results (like Clojure/mino REPL's *1, *2, *3)
    r1 = ""
    r2 = ""
    r3 = ""
    # Last error (like *e)
    lastError = ""
    errorCount = 0

    function UpdateResults(result) {
        # Rotate results: r3 <- r2 <- r1 <- result
        this.r3 = this.r2
        this.r2 = this.r1
        this.r1 = result
    }

    function UpdateError(errorMsg) {
        # Capture an error message
        this.lastError = errorMsg
        this.errorCount += 1
    }

    function GetResult1() {
        # *1 - most recent result
        return this.r1
    }

    function GetResult2() {
        # *2 - second most recent result
        return this.r2
    }

    function GetResult3() {
        # *3 - third most recent result
        return this.r3
    }

    function GetLastError() {
        # *e - most recent error
        return this.lastError
    }

    function Show() {
        # Display current special values
        <: "REPL Special Variables:\n"
        <: %"  *1 = {this.r1}\n"
        <: %"  *2 = {this.r2}\n"
        <: %"  *3 = {this.r3}\n"
        if this.errorCount > 0 {
            <: %"  *e = {this.lastError}\n"
        } else {
            <: "  *e = (no errors)\n"
        }
    }

    function Clear() {
        # Reset all specials
        this.r1 = ""
        this.r2 = ""
        this.r3 = ""
        this.lastError = ""
        this.errorCount = 0
    }
}