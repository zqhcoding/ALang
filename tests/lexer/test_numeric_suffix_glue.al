#!al
# Guard: the glued numeric literal-type suffix (`5:int`) matches full words
# only, and only for the scalar conversions that compile. The old prefix
# matching claimed identifier continuations: "5:strconv" produced a string
# constant, "{1:intValue}" re-lexed the dict as a code block, a ternary's
# "c ? 1 :intVar" hijacked the colon, and a slice's "arr[1:intIdx]" failed
# far away. Container suffixes ("5:list") produced garbage constants that
# exploded at runtime; they now fall through to the annotation parse with a
# positioned error. Call arguments reject the suffix exactly like the spaced
# annotation form, so this guard converts through locals.

# --- assignment suffix forms (kept semantics) ---
s5 = 5:str
assert(s5 == "5" && type(s5).name == "str", %"5:str must convert to string '5', saw {str(s5)}")
b5 = 5:bool
assert(b5 == false && type(b5).name == "bool", %"5:bool must produce false, saw {str(b5)}")
f5 = 5:float
assert(f5 == 5.0 && type(f5).name == "float", %"5:float must produce 5.0, saw {str(f5)}")
i5 = 5:int
assert(i5 == 5 && type(i5).name == "int", %"5:int must stay an int, saw {str(i5)}")

# --- identifier continuations must not be swallowed (full-word matching) ---
intValue = 111
intOther = 222
dict1 = {1:intValue, 2:intOther}
assert(str(dict1) == "{1: 111, 2: 222}", %"dict with glued identifier keys must lex as a dict, saw {str(dict1)}")

arr = [10, 20, 30]
intIdx = 1
sl = arr[intIdx:intIdx+2]
assert(str(sl) == "[20, 30]", %"slice with a glued identifier bound must slice, saw {str(sl)}")

c = 1
intVar = 7
t = c ? 1 :intVar
assert(t == 1, %"ternary with a glued identifier arm must parse as a ternary, saw {str(t)}")

# --- suffix forms convert inside containers (through locals) ---
pair = [s5, f5]
assert(pair[0] == "5" && type(pair[0]).name == "str", %"suffix str conversion must survive container nesting, saw {type(pair[0]).name}")
assert(pair[1] == 5.0 && type(pair[1]).name == "float", %"suffix float conversion must survive container nesting, saw {type(pair[1]).name}")

print("numeric suffix glue guard complete")
