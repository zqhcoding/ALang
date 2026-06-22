import fs
import os

class ImportUser {
    cache = {}
    loaded = false

    method GetHome() {
        if loaded { return cache }
        home = os.getEnv("HOME")
        cache = {"home": home}
        loaded = true
        return cache
    }

    method CheckExists(path) {
        return fs.exists(path)
    }
}

iu = ImportUser()
r = iu.GetHome()
assert(r["home"] != void, "os.getEnv should work in method")
assert(r["home"].len > 0, "HOME should have length")

e = iu.CheckExists("/tmp")
assert(e == true, "fs.exists should work in method")

<: "import fs/os in class method tests passed"
