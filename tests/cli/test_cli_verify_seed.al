#!al
# Guard: a host-injected seed fixes the sequence of math.random and of the
# random module in a new process, an explicit math.seed or random.seed still
# overrides it, and an ordinary run keeps drawing fresh random values.
import fs
import os
import path
import sys

bin = sys.executable
dir = path.dirName(sys.argv[0])
child = dir + "/verify_seed_child.al"
scratch = os.mkTmpDir()
nullDev = sys.platform == "windows" ? "nul" : "/dev/null"

function Run(flags, mode) {
    out = scratch + "/seed.txt"
    if fs.exists(out) {
        fs.removeFile(out)
    }
    rc = os.system("\"" + bin + "\" " + flags + " \"" + child + "\" \"" + out + "\" " + mode + " >" + nullDev + " 2>&1")
    assert(rc == 0, "seed probe failed; rc=" + str(rc))
    return fs.readFile(out)
}

# math values, then random module values.
function MathPart(text) {
    return text.split(",").slice(0, 3).join(",")
}

function RandomPart(text) {
    return text.split(",").slice(3, 6).join(",")
}

seeded7 = Run("--verify-seed=7", "plain")
assert(seeded7 == Run("--verify-seed=7", "plain"), "the same injected seed produced different sequences")
seeded8 = Run("--verify-seed=8", "plain")
assert(seeded7 != seeded8, "two injected seeds produced the same sequence")
assert(MathPart(seeded7) != MathPart(seeded8), "math.random ignored the injected seed")
assert(RandomPart(seeded7) != RandomPart(seeded8), "random.int ignored the injected seed")

# math.seed overrides the injected sequence of both generators.
reseeded7 = Run("--verify-seed=7", "math-reseed")
reseeded8 = Run("--verify-seed=8", "math-reseed")
assert(reseeded7 == reseeded8, "an explicit math.seed did not fix the sequence")
assert(reseeded7 != seeded7, "math.seed left the injected sequence in place")

# random.seed overrides the random module alone.
randomReseeded = Run("--verify-seed=8", "random-reseed")
assert(RandomPart(randomReseeded) == RandomPart(Run("--verify-seed=7", "random-reseed")),
       "an explicit random.seed did not fix the sequence")
assert(MathPart(randomReseeded) != MathPart(Run("--verify-seed=7", "random-reseed")),
       "random.seed changed the math generator")

# Without an injected seed every run draws fresh values.
plain1 = Run("", "plain")
plain2 = Run("", "plain")
assert(MathPart(plain1) != MathPart(plain2), "an ordinary run repeated its math.random sequence")
assert(RandomPart(plain1) != RandomPart(plain2), "an ordinary run repeated its random.int sequence")
fs.removeTree(scratch)
print("PASS cli verify seed")
