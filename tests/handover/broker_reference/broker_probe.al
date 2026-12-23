import fs
import sys
try {
    fs.writeFile(sys.argv[1], "x")
    print("WROTE")
} catch e {
    print("DENIED")
}
