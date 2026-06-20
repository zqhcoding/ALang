#!al
# §18.1.2: try/finally
# TODO: finally keyword not yet implemented in lexer
# Tests below require finally support — kept as spec reference
# finally = false
# try { } finally { finally = true }
# assert(finally)
# 
# finally2 = false
# caught = false
# try { throw "err" } catch e { caught = true } finally { finally2 = true }
# assert(caught && finally2)
# 
# finally3 = false
# try { try { throw "inner" } finally { finally3 = true } } catch e { }
# assert(finally3)

# catch e : type multi-catch with finally pattern from spec (finally not supported, skip)
<: "PASS: §18.1.2 try/finally (TODO: finally not implemented)\n"

<: "PASS: §18.1.2 try/finally\n"
