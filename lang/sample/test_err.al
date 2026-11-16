#!al

# test_err.al - error-path import demo: imports mod_err and triggers a
# runtime NameError (a declaration-only variable read before assignment).
# Expected: uncaught `variable 'y' used before initialization.` and exit 1.

import mod_err

function main() {
    mod_err.CauseError()
}

main()
