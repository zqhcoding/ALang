# second.al -- session 2: a new subclass plus a class-qualified super-call
# into a module cached by session 1.
import mods/mid.Mid as Mid

class Sub(Mid) {
    function Chain() {
        return ["Sub"] + Mid.Chain()
    }
}

print("second: " + str(Sub().Chain()))
