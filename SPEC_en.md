# ALang Language Specification

## Overview

ALang is a bytecode-interpreted language: source code is compiled into bytecode and then executed by a virtual machine, and JIT (just-in-time) compilation runs on top of that. Both functional and object-oriented programming are supported.

### Core Design

Blocks are delimited by braces `{ }`. Whitespace only separates tokens, indentation has no syntactic meaning, and statements are not terminated by semicolons. The type system is optional: a program may run with no type annotations at all, or carry annotations such as `a : int = 5`, in which case the compiler performs type inference and compile-time type validation. Parameterized types such as `list[str]` are supported as well. The language provides three ways to organize code: functions (`function`), classes (`class`, which support multiple inheritance), and modules (`import`).

### Key Features

- Built-in data structures: lists `[1, 2, 3]`, dicts `{"a": 1}`, and sets `{1, 2, 3}`; strings support slicing `s[1:5:2]` and method chaining
- Exception handling: `try` / `catch e` / `finally` / `throw`; handlers can match by exception type, and one statement may have several catch blocks
- Standard library: re (regular expressions), socket (TCP/UDP/DNS), http, math, array (arrays/matrices), fs (filesystem), path (path handling), time, os, json
- Control flow: `if` / `else` conditionals, `while` loops, `for x : arr` forward iteration and `for x : ~arr` reverse iteration; loops support `break` / `continue`, and conditions are written without parentheses

### Syntax at a Glance
```
# Square brackets [ ] -> list literals and subscript access
# Parentheses ( ) -> expression grouping, calls, class initializers, module initializers
# Braces { } -> code blocks, dict/set literals, formatted-string interpolation
#
# <: output | >: x input (target is the variable name that follows) | %"text {x}" formatted string
```

### Identifier Naming Rules

An identifier is the general name for variable, function, class, and module names. Identifiers must follow the rules below.

Basic rules:

- The first character must be a letter (`a-z`, `A-Z`), an underscore `_`, or a Unicode letter (a UTF-8 multi-byte sequence)
- The remaining characters may be letters, digits (`0-9`), underscores, or Unicode letters
- Expressed as a regular expression, the ASCII part is `[a-zA-Z_][a-zA-Z0-9_]*`; a Unicode letter (including multi-byte sequences) counts as one identifier character
- Identifiers are case-sensitive: `foo` and `Foo` are two distinct identifiers
- Unicode letters may appear in identifiers. A non-ASCII character is accepted when it belongs to the Unicode XID_Start or XID_Continue character class (Unicode 16.0). The UTF-8 byte sequence itself must be valid: the lexer applies the strict RFC 3629 checks and rejects overlong encodings, surrogate code points, code points outside the Unicode range, and truncated sequences. All keywords are ASCII, so a legal Unicode identifier never collides with a keyword (`ifπ` is a single identifier). Identifiers are not normalized to NFC or NFD, so a composed form and its decomposed form (for example `é` U+00E9 vs `e`+U+0301) are two different identifiers. Invisible format characters such as zero-width spaces and bidirectional controls, as well as symbols and emoji, are not identifier characters and the lexer rejects them
- There is no explicit length limit: the lexer buffers lines dynamically and places no bound on line length; a 5000-character identifier line has been verified to work (see `tests/lexer/test_long_string_line.al`)

Reserved words: none of the keywords listed in the keyword table may be used as an identifier. The keywords `true`, `false`, and `not` are matched before identifiers in the lexer, so they cannot be used as identifiers either.

Module and directory names follow the ASCII identifier rules and may contain only letters, digits, and underscores; Unicode identifiers do not apply to module or directory names, and `-`, `.`, and other special characters are not allowed. For example, `utils` and `math_v2` are valid, while `my-utils` and `math.v2` are not.

Private member convention: an identifier that starts with `_` is a private member, and the double-underscore `__` form counts as one too (for example `_balance`, `_helper`, `__internal`). A module-level private name such as `_var` or `_func()` is accessible only inside the module that defines it. A class-level private member such as `_attr` or `_method()` is accessible only inside the class's methods, written either as `_attr` or as `this._attr`. Accessing a `_`-prefixed member from outside (for example `module._var` or `obj._attr`) is a compile-time error, or a runtime error when the access happens on a dynamic path. These identifiers still follow the ordinary identifier rules; they only carry an access restriction.

---

## Document Structure

| Part | Chapters |
|---|---|
| Part 1 · Language Core | 1 Comments · 2 Literals · 3 Variables and Types · 4 Operators and Expressions · 5 Control Flow · 6 Functions · 7 Classes · 8 Exceptions and Errors |
| Part 2 · Program Organization | 9 Lists · 10 Strings · 11 Dicts · 12 Sets · 13 Modules and Packages · 14 Coroutines and Concurrency |
| Part 3 · Standard Library | 15 Built-in Functions · 16 Standard Library Modules |
| Part 4 · Tooling and Runtime | 17 Memory and Leak Governance · 18 CLI and Execution Modes · 19 Environment Variables · 20 Execution Governance · 21 Language Internals and Runtime Architecture · 22 Native Module Development · 26 Language Server (als) |
| Part 5 · Reference and Appendix | 23 Syntax Reference · 24 Naming Conventions · 25 Appendix: Complete Example Programs · 27 Version Information · 28 Discriminant and Dispatch Idioms |

---

**Part 1 · Language Core**

---

## 1. Comments

ALang supports several comment styles: `//` and `#` start single-line comments, `/*...*/` starts a block comment, and `'''...'''` / `"""..."""` start triple-quoted block comments. One file may mix the styles, but keeping a single style is recommended.

### 1.1 Single-Line Comments

A single-line comment can be written two ways, starting with `//` or with `#`.

#### 1.1.1 # Comments

A line that starts with `#` is a single-line comment.

```al
# this is a single-line comment
x = 10  # end-of-line comment

a = 90  # end-of-line comment
    + 10
```

Example:
```al
# Comment before code
val = 100  # inline comment
# Multiple comments
# Comment line 1
# Comment line 2
```

#### 1.1.2 // Comments

A line that starts with `//` is a single-line comment.

```al
// this is a single-line comment
x = 10  // end-of-line comment

a = 90  // end-of-line comment
    + 10
```

Example:
```al
// Single line // comment
a = 5  // inline comment after code
// Multiple // comments
// Comment line 1
// Comment line 2
```

### 1.2 Block Comments

A `/*...*/` block comment and a `'''...'''` / `"""..."""` triple-quoted block comment can each be written on one line or across several, and they serve a similar purpose.

#### 1.2.1 `/*...*/` Block Comments

Block comments follow the C style and can be single-line or multi-line:

```al
/* single-line block comment */
x = 5 /* inline comment */ + 3

/*
  multi-line
  block comment
*/
y = 10
```

Syntax rules:
- A comment starts with `/*` and ends with `*/`
- Everything between `/*` and `*/`, including the newlines, is ignored by the lexer and produces no tokens
- A block comment may appear in the middle of an expression, for example `x = 5 /* comment */ + 3`
- `/*` does not nest, so the comment ends at the first `*/`

#### 1.2.2 `'''...'''` / `"""..."""` Triple-Quoted Block Comments

A triple-quoted block comment skips or comments out a large block of code, on one line or across several:

```al
'''SKIP
function SkippedCode() {
  return 42
}
'''

"""skip
for i : arr {
  process(i)
}
"""
```

Syntax rules:
- The content is wrapped in three consecutive single quotes `'''` or three consecutive double quotes `"""`
- The opening and closing quotes must match (`'''` with `'''`, `"""` with `"""`)
- The content is entirely ignored by the lexer and produces no tokens, under the same rule as `/* */`
- This form is useful for temporarily disabling a large block of code, or as an ordinary multi-line comment
- Triple quotes do not conflict with the empty string literal `''`: a block comment begins only when three identical quotes appear in a row

### 1.3 Documentation Comments

A documentation comment is a run of consecutive `#` single-line comments written directly above a declaration. To the interpreter it is an ordinary comment and it changes no semantics. Tooling recognizes it as the documentation of that declaration and shows it in the hover and completion results of the als language server.

```al
# Compute the sum of two numbers.
# Parameters:
#   a - left operand
#   b - right operand
# Returns: a + b
function add(a, b) {
    return a + b
}

# Maximum retry count
const kMaxRetry = 3
```

Recognition rules:
- There must be no blank line between the comment run and the declaration; a blank line turns the run into a standalone comment that attaches to nothing
- The run attaches to the first declaration that follows it (function, class, graph, `const` or variable declaration, class member)
- Each line contributes its text verbatim, after the leading `#` and one optional whitespace character are stripped from it
- Documentation comments never reach the compiled artifact and never affect runtime behavior; they exist only in tooling metadata

---

## 2. Literals

### 2.1 Integer Literals

Integer literals cover positive integers and zero. A negative integer is written with the unary minus operator in front of a positive one.

```al
pos_int = 42
zero = 0
large_int = 999999
neg_int = -17  # via the unary minus operator
```

Integers can also be written in hexadecimal (`0x` / `0X`), octal (`0o` / `0O`), or binary (`0b` / `0B`). Every prefix is followed by at least one digit of that base, and a leading-zero form such as `010` is not a valid literal, as the validation rules below explain:

```al
hex1 = 0xFF          # 255
hex2 = 0x0A          # 10
hex3 = 0Xff          # uppercase X, lowercase digits all fine
hex4 = 0xDEADBEEF    # 3735928559

oct1 = 0o17          # 15
oct2 = 0O755         # 493 (POSIX permission bits)
oct3 = 0o0           # 0

bin1 = 0b1010        # 10
bin2 = 0B11111111    # 255
```

> Integer range: the `int` type uses NaN-boxing, and a value carries one of two representations, an inline Int47 or a heap box. A value inside `[-2^47, 2^47-1]` is stored inline in the 8-byte Slot. A value outside that range but still inside the full int64 range `[-2^63, 2^63-1]` is automatically switched to a heap box (`kTagInt64Box`), so arithmetic stays exact and never truncates. int64 arithmetic wraps in two's complement, for example `INT64_MAX + 1 == INT64_MIN`. See §21.3.
>
> Literal validation:
> - A literal whose value is beyond int64 range (above `9223372036854775807`, including forms beyond uint64) is a compile error and reports `integer literal out of range for int64`. The one exception: the literal `9223372036854775808` (or the same magnitude written as `0x8000000000000000`) directly under unary minus denotes `INT64_MIN`, since the folded value is exactly representable
> - A decimal literal with a leading zero, such as `0123` or `09`, is a compile error and reports `leading zeros are not allowed`. Octal, binary, and hexadecimal are written with the `0o`/`0b`/`0x` prefixes, so the language has no leading-zero decimal form
> - A base prefix must be followed by at least one digit of that base, so `0x`, `0o`, and `0b` on their own are errors. The report is `invalid numeric literal '0o': expected octal digits after the prefix`, and hexadecimal and binary are reported the same way
> - Digits followed directly by identifier characters (`123abc`, `1e`, `1excel`), or an invalid character after a base prefix (`0x1G`, `0o18`, `0b129`, `0b12x`), produce `invalid numeric literal`. The input is never split into a "truncated number plus a bare name statement"
> - The `int()` conversion of a string is a separate matter: it parses strictly, accepting only a single literal, with no implicit octal and with the `0o` prefix read as octal (see §15.2), and its rules are not the literal rules of this section

### 2.2 Float Literals

Float literals cover the usual decimal form and scientific notation. An exponent starts with `e` or `E`, may carry a sign, and needs at least one digit. Writing an exponent makes the literal a float, and the decimal point can then be omitted.

```al
float1 = 3.14
float2 = 0.001
large_float = 12345.6789
neg_float = -2.718  # via the unary minus operator
sci1 = 1e18         # 1 × 10^18, scientific notation, float type
sci2 = 1.5e-3       # 0.0015
sci3 = 2E+3         # 2000.0
sci4 = 5e0          # 5.0
```

> Literal validation:
> - The exponent must be written out in full. Digits followed directly by letters, such as `1e` or `1excel`, produce `invalid numeric literal` and are never split into a "truncated number plus a bare name statement"
> - The trailing-dot form `5.` is rejected as well and reports `invalid float literal '5.'`
> - Digit separators such as `1_000` are not supported and report `invalid character '_' in numeric literal`
> - A literal whose magnitude exceeds the double range, such as `1e999`, is a compile error and reports `float literal ... out of double range`

### 2.3 String Literals

Strings are written with double or single quotes.

```al
str1 = "hello"
str2 = 'world'
empty = ""
spaced = "  hello world  "
multi_word = "the quick brown fox"
```

Strings support escape sequences such as `\n`, `\t`, and `\u`; the full escape table is in §10.3, and multi-line strings are covered in §10.5.

### 2.4 Formatted Strings

A formatted string embeds variables and expressions in the text. It uses the `%"..."` syntax, or the equivalent `f"..."` prefix, and each embedded expression sits inside `{}`.

Basic variable interpolation:
```al
x = 10
str = %"x = {x}"  # result: "x = 10"
```

Multiple variables:
```al
a = 1
b = 2
c = 3
str = %"a={a}, b={b}, c={c}"  # result: "a=1, b=2, c=3"
```

Expression interpolation:
```al
x = 5
y = 10
str = %"x + y = {x + y}"  # result: "x + y = 15"
str2 = %"x * y = {x * y}"  # result: "x * y = 50"
```

Complex expressions:
```al
a = 10
b = 5
str = %"(a + b) * 2 = {(a + b) * 2}"  # result: "(a + b) * 2 = 30"
```

List element interpolation:
```al
arr = [1, 2, 3]
str = %"arr[0] = {arr[0]}"  # result: "arr[0] = 1"
str2 = %"arr[1] + arr[2] = {arr[1] + arr[2]}"  # result: "arr[1] + arr[2] = 5"
```

Function-call interpolation:
```al
function Double(n) {
  return n * 2
}
x = 10
str = %"Double({x}) = {Double(x)}"  # result: "Double(10) = 20"
```

Adjacent interpolations:
```al
a = 1
b = 2
str = %"{a}{b}"  # result: "12"
```

Escaped braces:
```al
str = %"literal {{ brace }}"  # result: "literal { brace }"
str2 = %"{{x = {42}}}"       # result: "{x = 42}"
```

Multi-line formatted strings:
```al
str = %"hello
world"  # result contains a newline
```

The `f"..."` and `f'...'` prefixes stand for `%"..."` and `%'...'` in that order, and both quote styles work. Any subexpression can be embedded, including the ternary operator `? :` (see §4.9).

### 2.5 Boolean Literals

Boolean values are written as the literals `true` and `false`. Neither of the two is a keyword (see §23.1).

```al
t = true
f = false
```

### 2.6 List Literals

Lists are written with square brackets `[ ]`.

Basic lists:
```al
int_arr = [1, 2, 3, 4, 5]
float_arr = [1.1, 2.2, 3.3]
mixed_arr = [1, 2.5, "text", true]
```

Empty list:
```al
empty = []
```

Single-element list:
```al
single = [42]  # single-element list
```

Variable elements:
```al
a = 10
b = 20
var_arr = [a, b, a + b]
```

Expression elements:
```al
expr_arr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
```

Nested lists:
```al
nested = [[1, 2], [3, 4]]
```

Three similar-looking forms need to be told apart:
- `[expr]` is a single-element list
- `(expr)` only groups an expression, which changes operator precedence
- `arr[index]` is subscript access

---

## 3. Variables and Types

### 3.1 Variable Definition

Variable names follow the general identifier rules (see "Identifier Naming Rules" in the Overview). The recommended style is camelCase, for example `userName` or `itemCount`; the snake_case form `user_name` also works.

Variables are defined with `=`.

```al
x = 10
a = 1
b = 2
c = 3
```

### 3.2 Variable Assignment

Variables can be reassigned.

```al
val = 100
val = 200  # reassignment
result = 5 * 10 + 3  # expression assignment
```

#### 3.2.1 Multiple Assignment (Destructuring)

The elements of one list can be assigned to several variables in a single statement:

```al
# destructuring a function's return value
a, b = MakePair(10, 20)          # a=10, b=20

# destructuring an existing list
c = [1, 2, 3, 4, 5]
x, y = c                          # x=1, y=2

# the left side may have fewer targets than list elements
m, n = [10, 20, 30, 40]          # m=10, n=20 (extras ignored)

# with type annotations
p : int, q : float = Pair()      # per-target type annotations

# subscript/attribute targets
arr[0], obj.attr = val
```

A target on the left may be an identifier, a subscript expression `arr[i]`, or an attribute access `obj.attr`. The right side must be something that can be indexed, that is a list, a string, or a call that returns a list, and elements are taken by index with 0 as the first position. A right side that is not a list raises `TypeError`.

An annotated target follows the same rules as a plain assignment, and the annotation constrains every element assignment. When the right side is a list literal, the compiler checks each element against the annotation at compile time, and a mismatch is a compile error whose caret points at the offending element. When the element types cannot be inferred statically, for example because the right side is a call returning a list, that compile-time check is skipped, exactly as in a plain assignment, and nothing is re-checked at runtime.

### 3.3 Type Annotations

The following annotation syntaxes are supported:

#### 3.3.1 Value-Suffix Annotation

```al
x = 5 : int       # value-suffix type annotation
y = 3.14 : float  # float type annotation
s = "hello" : str # string type annotation
```

#### 3.3.2 Type-Prefix Annotation

```al
x : int = 5       # type-prefix annotation
y : float = 3.14  # type-prefix annotation
s : str = "hello" # type-prefix annotation
```

#### 3.3.3 Declaration Without Initializer

```al
a : int           # type declaration only, no initializer
a = 10            # must be assigned before use, otherwise a runtime error
```

#### 3.3.4 Function Parameter Type Annotations

```al
function Foo(a : int, b : float) {
  return a + b
}
```

> An annotation on a parameter is a real constraint, not documentation:
>
> 1. **The annotation name must be known**: an annotation name is either one of the builtins (`int`/`float`/`bool`/`str`/`bytes`/`list`/`set`/`dict`/`tensor`/`void`, where `string` is an alias) or a PascalCase class name. Anything else is rejected at compile time with a guiding error message, for example `'strng'`
> 2. **Class names as annotations**: a PascalCase identifier that is not a builtin annotation names a user class. At runtime the argument's class is matched along its MRO, and a parent class also satisfies the annotation
> 3. **Runtime validation**: when a call enters the function, every PROVIDED argument is checked against its annotation; arguments filled from a default value and parameters without an annotation are skipped. A mismatch throws a catchable `TypeError: parameter '<name>' expects '<type>', got '<type>'`, and the position reported is the call site. Nothing is promoted numerically: a parameter annotated `float` rejects an int argument, which agrees with the strict two-way rules for variable annotations
> 4. **Compile-time literal check**: when a call passes keyword arguments and can be resolved statically, a literal argument that contradicts the annotation is a compile error. Arguments that are not literals are handled by the runtime check above

#### 3.3.5 Function Return Type Annotations

```al
function Bar() : int {
  return 42
}

function Process() : str {
  return "result"
}

function Empty() : void {
  # function without a return value
}
```

When the return annotation is not void, the type that is actually returned is checked at runtime, and a mismatch raises `TypeError`, for example `function Bar() : int` returning a string. The check matches the parameter-annotation strictness: numeric/bool/string/bytes compare by slot tag, and `list`/`set`/`dict` annotations match the actual container object (a class instance does not satisfy a container annotation, same as parameters). The `: void` annotation does not check the return value today; it is only a marker.

The same list of legal annotation names applies to variable annotations and to return annotations:

- The canonical spelling is lowercase: `int`, `float`, `bool`, `str`, `bytes`, `list`, `set`, `dict`, `tensor`, `void`
- `string` is a legal alias of `str`, and the two are identical
- In the current version a class name cannot be used as a variable annotation or a return annotation. Writing a class name, or any name outside the list above, in a variable annotation, in a declaration without an initializer, or in a return annotation is a compile error, and the guiding error lists the legal names. Parameter annotations are the exception: they accept a PascalCase class name and match it against the argument's class through the MRO at runtime (see §3.3.4)
- A capitalized variant such as `Int`/`Float`/`Bool`/`String`/`Void`/`Tensor` is illegal and produces the guiding error `'X' is incorrect, use '<canonical>'`, which names the spelling to use instead (see §24 Naming Conventions)

> A suffix type annotation is not allowed on a call argument, so `foo(5 : int)` is invalid. Convert with the built-in functions instead: `foo(int(x))`, `foo(float(x))`, `foo(str(x))`.

### 3.4 Variable Scope

Global variables:
```al
global_var = 999  # global variable
```

Local variables:
```al
function Inner() {
  local_var = 111  # local variable
  return local_var
}
```

Nested scopes:
```al
outer_var = "outer"

function Level1() {
  level1_var = "level1"
  
  function Level2() {
    level2_var = "level2"
    <: %"level2: {outer_var}"  # outer variables are readable
  }
  
  Level2()
}
```

Blocks introduce block scope:

A scope ends where a function ends, and a block (an `if`/`while`/`for` body, or a bare `{}` block) introduces a block scope inside its function. Two rules apply:

1. **New names bind in the innermost block**: when an assignment target does not exist in any enclosing scope, the binding is created in the innermost block and dies when that block ends (reading or writing the name afterwards is a compile error with a "created inside a block and died at block exit" message). A block-scoped binding captured by a closure stays alive as long as the closure does.
2. **Existing names are assigned through**: when an assignment target already exists in some enclosing scope, the assignment writes that binding directly and does not shadow it. The conditional-initialization pattern keeps working: declare with a bare name in the enclosing scope first (see §3.4.1), then assign inside the branches.

A named function definition (`function H() { ... }`) follows the same binding contract as an assignment to its name: when the name does not exist the binding is created in the current block (it dies at block exit and is re-created per iteration inside a loop body), and when it exists the definition rebinds it. A closure compiled before the definition in a loop body forward-captures the binding and reads the current iteration's value, frozen at the iteration boundary - the same capture semantics an assignment target has.

Crossing a function boundary still needs `extern` (see §6.7): a block-level assignment only passes through within the same function. `const` keeps its "must create a new binding" semantics; a `const` inside a block shadows the outer variable.

for-in element names always create a **fresh binding per iteration** (aligned with JavaScript `let` for-of, Swift, Kotlin, and Go 1.22): each iteration is an independent binding, closures created in the loop body capture the current iteration's binding (including later writes in the same iteration), and the previous binding freezes when the next iteration starts. After the loop, the element name dies with the block (reading it after the loop is a compile error; an `extern` element name still writes through to the outer binding, see §5.2.2). A `while` counter variable is a plain local and keeps the shared-slot semantics.

#### 3.4.1 Pre-declaration

A single identifier on its own line is a declaration statement:

```al
h
```

After the declaration and before the first assignment, reading this name is a compile error; an assignment lifts that state. The declaration itself emits no instructions.

New and existing bindings:

- When the name has no binding in any visible scope, the declaration creates one. The binding is created in the innermost block and dies when that block ends; at function or module top level it stays alive. Example of the compile error after the declaration:

  ```al
  h
  if ready {
      h = compute()
  }
  print(h)             # compile error: h may be unassigned after an if without else
  ```

- When the name already has a binding (including builtin function names, `const` names, and names imported by `import`), the statement does nothing: it neither clears the bound value nor creates a shadow.
- When the binding has expired with its block, the declaration creates it again.

An assignment lifts the "may be unassigned" state when **every path that reaches the read has assigned the name**:

```al
result
if ok {
    result = "yes"
} else {
    result = "no"
}
print(result)        # both branches assigned, the read is legal
```

Branches that end in `return`, `throw`, `break`, or `continue` do not take part in that check (control never reaches past them from such a branch). An assignment inside a loop body lifts the state only for the current iteration; the state comes back after the loop, because the body may run zero times. Closures created after the in-body assignment can read the name. for-in elements and `catch` variables are always already assigned and never take part in the check. A compound assignment (`h += 1`) or an assignment whose right side reads the name itself (`h = h || 3`) cannot be the first assignment, because the right side reads it first; when the value must be tested first, write `h = void` before it.

Division of labor between the three spellings:

- A bare name on its own line: the recommended form. It has no effect on an existing binding (clears nothing, shadows nothing).
- `x : T` (a type-only declaration): use when a type annotation is needed.
- `x = void`: use when the value must be tested against void. It clears an existing value and, at module level, shadows a builtin of the same name, so prefer a bare name for a plain pre-declaration.

In interactive environments (REPL/eval), a lone name still displays its value and is not treated as a declaration.

### 3.5 const Read-Only Bindings

Writing `const` before a variable declaration creates a read-only binding: after that declaration, every write to the name is a compile error. The supported forms are `const x = value`, `const x : T = value`, and `const a, b = list`. A const declaration requires an initializer: the declare-only form `const x : T` is a compile error (every later write is a compile error, so the name could never receive a value); drop the `const` when the assignment must come later. Class attributes and the remaining forms, for example `const function`, are not supported yet and are silently ignored.

```al
const PI = 3.14
const MAX : int = 100

PI = 3        # ✗ compile error: cannot assign to constant 'PI'
MAX += 1      # ✗ compile error: cannot assign to constant 'MAX'
```

The write paths that are rejected are: reassignment and compound assignment in the same scope, a for-in loop element that reuses a const slot (§5.2.2), and a nested function writing an outer const through `extern` (§6.7). A const declaration always creates a new binding, so putting `const` on a name that already exists is a compile error. `const` is enforced at compile time, and reading a const variable costs nothing at runtime.

---

### 3.6 The void Type

`void` is a special type that stands for "there is no value" or "nothing was found". Writing the Python/JS style `None`, `null`, or `undefined` is a common mistake, and the compiler answers it with the guiding error `ALang uses 'void' for the absence of a value`.

```al
x = void           # void literal
<: void             # prints "void"

# void comparisons
void == void        # true
void != void        # false
void != 0           # true
void == 0           # false

# void is falsy in conditions
if void { }         # does not execute
not void            # true

# a void type annotation means "unconstrained"
function Foo() : void { }  # may return any type
d.get("missing") == void   # true
```

### 3.7 Parameterized Type Annotations

An annotation can be parameterized, for example `list[T]`, `list[*]`, and `dict[K,V]`:

```al
a : list[str] = ["hello", "world"]
b : list[*] = [1, "hello", true]     # * is the wildcard (accepts any type)
c : list[bool, str, int] = [true, "hi", 42]
d : list[dict] = [{"k": 1}]          # nested types

e : dict = {"k": 1}                  # without parameters only the base type is checked

function Foo() : list[str] { return ["a", "b"] }
```

What a parameterized annotation goes on to validate:

- `list[T]` / `set[T]`: the element types are checked. The elements of a list or set literal are inferred one by one and then matched against the annotation. When the element types differ, the whole container infers as a wildcard, and a wildcard matches only a `[*]` annotation, so `[1, "a"]` cannot be assigned to `list[int]` but can be assigned to `list[*]`. An empty literal matches any parameterized annotation
- `dict[K, V]`: both the key type and the value type are checked, under the same rules as list/set. The empty dict `{}` matches any parameterized annotation
- When several parameters are written, for example `list[bool, str, int]`, they line up with the elements by position and each element is checked against its own parameter
- When the container type itself does not match, for example a list value against a dict annotation, the result is always a compile error

### 3.8 Compile-Time Type Inference and Validation

At compile time the compiler checks each annotation against the expression written with it:

```al
x : int = 5          # OK
# x : int = "hello"  # COMPILE ERROR: expected 'int' but inferred 'str'
# x : list[str] = [1, 2, 3]  # COMPILE ERROR: expected 'list[str]' but inferred 'list[int, int, int]'
x : list[*] = [1, "hello"]   # OK (the wildcard accepts any type)
x : void = 5         # OK (void annotations are unconstrained)
```

The inference rules are:
- A literal infers as its own type: `5` → int, `3.14` → float, `true` → bool, `"hi"` → str, `b"ab"` → bytes
- An f-string `%"..."`, and a `+` expression with str on either side, infers as str. The lexer expands an f-string into a `"text" + fstr(expr)` concatenation
- Lists and sets are inferred element by element: every element of `[1, 2, 3]` is int, while `[1, "a"]` gives int and then str. Such a result matches only a `[*]` parameter or an annotation that is compatible element by element, and a form with several parameters has to cover every element
- A dict such as `{"k": 1}` infers as `dict`, with `[keyType, valType]` inferred column by column: a column keeps its type when all of its entries agree and infers as a wildcard when they are mixed
- A set such as `{1, 2, 3}` is inferred element by element, exactly like a list

A few more rules apply to the validation:

- Annotation validation promotes no numeric type and is strict in both directions, so `x : float = 5` and `x : int = 5.5` are both compile errors. Write the literal you want (`5.0`) or convert explicitly (`int(x)`/`float(x)`)
- Once an annotation is declared, later assignments still obey it, and reassignment gets no exemption. An annotated initialization, an assignment after a bare declaration, and a plain reassignment all go through the same check. Adding a suffix annotation to a variable that already has one (`a = "s" : int`) re-annotates it: the value is checked against the old annotation first, so an existing constraint cannot be loosened this way unless the old annotation was void or unconstrained, and only after that check passes is the value checked against the new annotation and the constraint switched
- The legal annotation names and their spelling are given in §3.3.5: the canonical spelling is lowercase and `string` is an alias. A variant spelling or an unknown name is a compile error, and the names written as parameters of a parameterized annotation follow the same rule, so `list[foo]` and `list[Int]` both fail
- A wildcard inference matches only a `[*]` annotation, as described in the validation scope of §3.7

## 4. Operators and Expressions

### 4.1 Arithmetic Operators

#### 4.1.1 Addition (+)

```al
int_add = 10 + 20           # integer addition: 30
float_add = 3.14 + 2.86     # float addition: 6.0
mixed_add = 10 + 3.5        # mixed addition: 13.5
chain_add = 1 + 2 + 3 + 4   # chained addition: 10
```

#### 4.1.2 Subtraction (-)

```al
int_sub = 20 - 10           # integer subtraction: 10
float_sub = 3.14 - 1.14     # float subtraction: 2.0
neg_sub = 5 - 10            # result: -5
chain_sub = 100 - 20 - 10   # chained subtraction: 70
```

#### 4.1.3 Multiplication (*)

```al
int_mul = 10 * 5            # integer multiplication: 50
float_mul = 2.5 * 4.0       # float multiplication: 10.0
zero_mul = 100 * 0          # multiplication by zero: 0
chain_mul = 2 * 3 * 4       # chained multiplication: 24
```

#### 4.1.4 Division (/)

```al
int_div = 20 / 5            # integer division: 4.0
float_div = 3.14 / 1.57     # float division: 2.0
rem_div = 10 / 3            # true division (float): 3.333...
chain_div = 100 / 10 / 2    # chained division: 5.0
```

`/` is always true division (`int / int` yields a float). For an exact integer quotient use `math.div(a, b)` (see the math module section): it truncates toward zero, satisfies `a == b * div(a, b) + a % b`, and stays exact for large magnitudes - `int(a / b)` round-trips through a float and can be off by one above 2^53.

#### 4.1.5 Modulo (%)

```al
mod1 = 10 % 3               # result: 1
mod2 = 10 % 20              # result: 10
mod3 = 20 % 5               # result: 0
mod4 = 100 % 7              # result: 2
```

### 4.2 Mixed Arithmetic and Type Coercion Rules

```al
mix1 = 10 + 5 - 3           # result: 12
mix2 = 100 / 5 * 2          # result: 40.0
complex = 10 + 5 * 2 - 8 / 4  # precedence: 10 + 10 - 2 = 18
```

Type coercion rules: the operand types of a binary arithmetic operation (`+`, `-`, `*`, `/`, `%`) determine the result type:

| Left | Right | Result | Notes |
|----------|----------|----------|------|
| int | int | int (`/` excepted → float) | int/int with `/` returns float, no truncation |
| int | float | float | int is promoted to float |
| float | int | float | int is promoted to float |
| float | float | float | — |
| str | str | str (`+` only) | string concatenation |
| str | int/float/bool | error | no implicit concatenation; convert explicitly with `str(x)` or `fstr()` |
| int/float | str | error | same as above |
| bool | bool | error | bool does not participate in arithmetic; convert with `int(b)` |
| other | any | error | objects, sets, dicts etc. cannot participate in arithmetic, with lists as an exception (see below) |

Special behavior:
- `int + int` → int (every arithmetic operation except `/`)
- `int / int` → float (e.g. `10 / 2` = `5.0`, not `5`)
- Division by zero → ZeroDivisionError (`division by zero`), for both int and float
- String concatenation only supports `+`; `-`/`*`/`/` are not supported on strings
- List concatenation: `[1,2] + [3,4]` → `[1,2,3,4]` (`+` only, returns a new list)
- List append: `[1,2] + 3` → `[1, 2, 3]` (`+` only; list + scalar appends one element, returns a new list)

Comparison type rules:

| Left | Right | Behavior |
|----|----|------|
| int | int | numeric comparison |
| int | float | promoted to float |
| float | int | promoted to float |
| float | float | numeric comparison |
| str | str | `strcmp` lexicographic comparison |
| bool | bool | boolean comparison (false < true) |
| same type (objects etc.) | same type | pointer equality (`==`/`!=`); ordering comparisons return false |
| different types | different types | `==` → false, `!=` → true, ordering → false |
| void | any | `void == void` → true; against a non-void value: `void == X` → false, `void != X` → true; ordering → false |

Operator precedence:
- Highest: unary operators (`-`, `not`, `!`, `~`)
- High: multiplication/division (`*`, `/`, `%`)
- Upper-middle: addition/subtraction (`+`, `-`)
- Middle: shifts (`<<`, `>>`)
- Lower-middle: comparison operators
- Low: bitwise AND (`&`)
- Lower: bitwise XOR (`^`)
- Even lower: bitwise OR (`|`)
- Second-lowest: logical AND (`&&`)
- Low: logical OR (`||`)
- Lowest: ternary conditional (`? :`, right-associative, §4.9)

Note: `&&` and `||` are two separate precedence levels; `&&` binds tighter than `||`. For example `true || false && false` evaluates as `true || (false && false)`, yielding `true`. The ternary conditional sits below every binary operator: the condition subexpression of `a ? b : c` is parsed as a full expression (e.g. `1 || false ? "x" : "y"` parses as `(1 || false) ? "x" : "y"`), and both branches are full expressions, so nested ternaries are right-associative.

> `and`/`or` are not ALang operators: writing `a and b` produces a compile error that points to the right operator, `'and' is not an operator; use '&&'` (and `or` likewise points to `||`). The unary `not` is a keyword operator; this asymmetry is intentional.

Equality of class instances: when both operands of `==` or `!=` are class instances, two references to the same instance are equal and no method runs. When the left operand's class defines an `__equals(other)` method, `==` calls it with the right operand as the argument and the method's answer is the result; `!=` negates it. When the left operand's class defines no `__equals`, the comparison is by identity and the right operand's method is never called. `__equals` must return a `bool`; any other answer (including the `void` left behind by a yield) raises `TypeError`, and an exception thrown by the method propagates unchanged. `==` between containers keeps its rules, and dict and set keys still distinguish instances by identity.

### 4.3 Bitwise Operators

#### 4.3.1 Bitwise AND (&)

```al
band1 = 5 & 3               # 0101 & 0011 = 0001 -> 1
band2 = 12 & 10              # 1100 & 1010 = 1000 -> 8
band3 = 255 & 15             # 1111 1111 & 0000 1111 = 15
band4 = 0xFF & 0x0F          # 255 & 15 = 15
```

#### 4.3.2 Bitwise OR (|)

```al
bor1 = 5 | 3                # 0101 | 0011 = 0111 -> 7
bor2 = 12 | 10               # 1100 | 1010 = 1110 -> 14
bor3 = 0 | 255               # 255
bor4 = 128 | 64 | 32         # 224
```

#### 4.3.3 Bitwise XOR (^)

```al
bxor1 = 5 ^ 3               # 0101 ^ 0011 = 0110 -> 6
bxor2 = 12 ^ 10              # 1100 ^ 1010 = 0110 -> 6
bxor3 = 255 ^ 255            # 0
bxor4 = 0xFF ^ 0x0F          # 240
```

#### 4.3.4 Left Shift (<<)

```al
shl1 = 1 << 1               # 1 * 2^1 = 2
shl2 = 1 << 8               # 1 * 2^8 = 256
shl3 = 3 << 2               # 3 * 2^2 = 12
shl4 = 1024 << 1            # 2048
```

#### 4.3.5 Right Shift (>>)

```al
shr1 = 16 >> 2              # 16 / 2^2 = 4
shr2 = 1024 >> 5            # 1024 / 32 = 32
shr3 = 7 >> 1               # 7 / 2^1 = 3
shr4 = 100 >> 3             # 100 / 8 = 12
```

Shift count limits: the shift count must be in `[0, 63]`, and an out-of-range count raises `ValueError` (`shift count out of range`, e.g. `1 << 64`, `1 >> -1`). `>>` is an arithmetic right shift with sign extension, so a negative number keeps its sign; `<<` wraps in 64-bit two's complement (e.g. `1 << 63 == INT64_MIN`).

#### 4.3.6 Bitwise NOT (~)

`~` performs bitwise negation (two's complement) on integers:

```al
bnot1 = ~0                  # -1
bnot2 = ~1                  # -2
bnot3 = ~(-1)               # 0
bnot4 = ~255                # -256
```

Note: applied to a list, `~` reverses it (`~arr` returns the reversed list); applied to an integer, it is bitwise NOT.

#### 4.3.7 Mixed Bitwise Operations

```al
mix1 = (5 & 3) | (2 ^ 1)   # 1 | 3 = 3
mix2 = (1 << 3) & 15        # 8 & 15 = 8
mix3 = ~0xFF & 0xFF         # -256 & 255 = 0
mix4 = 1 | 2 | 4 | 8        # 15 (bitmask composition)
```

### 4.4 Comparison Operators

#### 4.4.1 Equal (==)

```al
eq1 = 10 == 10              # true
eq2 = 10 == 20              # false
eq3 = 3.14 == 3.14          # true
eq4 = "hello" == "hello"    # true
eq5 = "hello" == "world"    # false
```

#### 4.4.2 Not Equal (!=)

```al
neq1 = 10 != 20             # true
neq2 = 10 != 10             # false
neq3 = 3.14 != 2.71         # true
neq4 = "hello" != "world"   # true
```

#### 4.4.3 Less Than (<)

```al
lt1 = 5 < 10                # true
lt2 = 10 < 5                # false
lt3 = 10 < 10               # false
lt4 = 1.5 < 2.5             # true
```

#### 4.4.4 Greater Than (>)

```al
gt1 = 10 > 5                # true
gt2 = 5 > 10                # false
gt3 = 10 > 10               # false
gt4 = 2.5 > 1.5             # true
```

#### 4.4.5 Less Than or Equal (<=)

```al
le1 = 5 <= 10               # true
le2 = 10 <= 10              # true
le3 = 15 <= 10              # false
```

#### 4.4.6 Greater Than or Equal (>=)

```al
ge1 = 10 >= 5               # true
ge2 = 10 >= 10              # true
ge3 = 5 >= 10               # false
```

#### 4.4.7 Combined Comparisons

Combine multiple comparisons with logical operators:

```al
x = 5
if 0 < x && x < 10 {
  <: "x is between 0 and 10"
}

y = 15
in_range = y >= 10 && y <= 20  # true
```

Chained comparisons are a compile error. The chained form `0 < x < 10` does not evaluate as `(0 < x) && (x < 10)` but as `(0 < x) < 10`: the bool on the left is compared for ordering against the int on the right, which gives an unreliable result. The compiler rejects the chained form outright and asks for `&&`; the explicitly parenthesized form `(0 < x) < 10` (a bool result used as an ordering operand) is rejected the same way. Range checks must use `&&`.

### 4.5 Logical Operators

#### 4.5.1 Logical AND (&&)

```al
and1 = true && true         # true
and2 = true && false        # false
and3 = false && true        # false
and4 = false && false       # false
and5 = 5 > 3 && 10 > 5      # true
```

#### 4.5.2 Logical OR (||)

```al
or1 = true || true          # true
or2 = true || false         # true
or3 = false || true         # true
or4 = false || false        # false
or5 = 5 > 10 || 10 > 5      # true
```

#### 4.5.3 Logical NOT (not / !)

Both the `not` keyword and the `!` symbol are logical NOT, fully equivalent:

The operand's truthiness matches condition contexts (§4.5.4 `if`/`while`/`&&`/`||`): the empty string is falsy and a non-empty string is truthy (the same holds for bytes); a container can be used neither as a condition nor as a `not` operand, which raises `TypeError`.

```al
not1 = not true             # false
not2 = not false            # true
not3 = not (5 > 10)         # true
not4 = not (10 > 5)         # false
not5 = not not true         # true
not6 = not not false        # false

# ! equivalents
bang1 = !true               # false
bang2 = !false              # true
bang3 = !(5 > 10)           # true
bang4 = !!true              # true
```

#### 4.5.4 Short-Circuit Evaluation

```al
# && short-circuits: when the first expression is false, the second is not evaluated
result1 = false && true     # false (right side not evaluated)

# || short-circuits: when the first expression is true, the second is not evaluated
result2 = true || false     # true (right side not evaluated)
```

#### 4.5.5 Complex Logical Expressions

```al
complex1 = true && false || true      # true
complex2 = false || true && true      # true
complex3 = (true && false) || true    # true
complex4 = true && (false || true)    # true
complex5 = not (true && false)        # true
complex6 = not false && not false     # true
```

### 4.6 Assignment Operators

#### 4.6.1 Simple Assignment (=)

```al
x = 10
y = 3.14
str = "hello"
```

#### 4.6.2 Compound Assignment Operators

Addition assignment (+=):
```al
x = 10
x += 5      # x = 15
y = 3.14
y += 0.86   # y = 4.0
z = 10
z += 5 * 2  # z = 20 (expression assignment)
```

Subtraction assignment (-=):
```al
a = 20
a -= 5      # a = 15
b = 10.5
b -= 2.5    # b = 8.0
```

Multiplication assignment (*=):
```al
m = 5
m *= 4      # m = 20
n = 2.5
n *= 2.0    # n = 5.0
```

Division assignment (/=):
```al
d = 20
d /= 4      # d = 5.0
e = 15.0
e /= 3.0    # e = 5.0
```

Modulo assignment (%=):
```al
r = 17
r %= 5      # r = 2
s = 10
s %= 20     # s = 10
```

Bitwise AND assignment (&=):
```al
b = 5       # 0101
b &= 3      # b = 1 (0101 & 0011 = 0001)
```

Bitwise OR assignment (|=):
```al
c = 5       # 0101
c |= 3      # c = 7 (0101 | 0011 = 0111)
```

Bitwise XOR assignment (^=):
```al
d = 5       # 0101
d ^= 3      # d = 6 (0101 ^ 0011 = 0110)
```

Left shift assignment (<<=):
```al
e = 1
e <<= 4     # e = 16 (1 * 2^4)
```

Right shift assignment (>>=):
```al
f = 256
f >>= 3     # f = 32 (256 / 2^3)
```

> Target validity: compound assignment targets follow the same whitelist as plain assignment and have only three forms: variable names (§4.6.1), attributes (`obj.attr`, §7), and subscripts (`arr[i]`, §10.2/§11.2). A target that cannot store a value, such as a literal (`1 += 2`) or a call result (`f() += 1`), is a compile error (`invalid augmented-assignment target`, with line and column position) and is never silently dropped.

#### 4.6.3 Chained Compound Assignment

```al
val = 100
val += 10   # 110
val -= 5    # 105
val *= 2    # 210
val /= 10   # 21.0
```

#### 4.6.4 Increment/Decrement Style Guidance

Prefer compound assignment over the spelled-out `i = i + 1` / `i = i - 1`:

```al
i += 1   # equivalent to i = i + 1
i -= 1   # equivalent to i = i - 1
```

> Note: ALang does not support the `++` / `--` operators (no such tokens exist at the lexical level); using them is an error.

For a counting loop with a known trip count, prefer `for i : range(...)` (see §5.2.3), so that no manual increment is needed at all:

```al
# hand-written while + increment
i = 0
while i < n {
  process(i)
  i += 1
}

# preferred: for + range
for i : range(n) {
  process(i)
}
```

### 4.7 Unary Operators

#### 4.7.1 Unary Minus (-)

```al
x = 10
y = -x          # y = -10
neg5 = -5
z = -neg5       # z = 5 (double negation)
sum = 10 + 20
a = -sum        # a = -30
```

Note: `(expr)` is expression grouping (distinct from the single-element list `[expr]`), so unary operators apply directly to parenthesized expressions:

```al
# correct (expression grouping):
result = -(10 + 20)  # result = -30

# complex expressions:
result2 = -((10 + 20) * 2)  # result2 = -60
```

### 4.8 I/O Operators

#### 4.8.1 Output Operator (<:)

`<:` writes to standard output.

```al
<: "hello world\n"     # prints a string
<: 100                  # prints an integer
<: "\n"                 # prints a newline
<: 5 + 10               # prints an expression result
<: "\n"
```

Multiple values:
```al
<: "value1: "
<: 10
<: ", value2: "
<: 20
<: "\n"
```

Printing variables:
```al
x = 42
<: "x = "
<: x
<: "\n"
```

> Common mistake: writing shell/browser-style `echo` or `console.log`; ALang answers with `use 'print(x)' or '<: x' for output`. For statement-level output use `print(...)` (arguments are space-separated and no newline is added); `<:` is for streaming output and exact concatenation.

Printing lists:
```al
arr = [1, 2, 3, 4, 5]
<: "list = "
<: arr
<: "\n"
```

Printing in a loop:
```al
i = 0
while i < 5 {
  <: "iteration "
  <: i
  <: "\n"
  i = i + 1
}
```

Printing in a conditional:
```al
x = 10
if x > 5 {
  <: "x is greater than 5\n"
} else {
  <: "x is not greater than 5\n"
}
```

Formatted-string output:
```al
val = 123
<: %"direct output: {val}\n"
```
Note: `print()` is a built-in function equivalent to `<:`; both write to standard output.
`input()` is a built-in function (expression form) that returns the line read as a str, always; the `>:` operator (statement form) reads into the variable name that follows it, as described in the next section.

#### 4.8.2 Input Operator (>:)

`>:` is an input statement: the target variable name immediately follows `>:`, and one line of standard input is stored into it.

> Parsing rule: when the target variable carries a basic type annotation (`x : int`, `x : float`, `x : str`, `x : bool` declarations or annotated assignments), the line parses as that type and a mismatching line raises `ValueError`. A numeric target requires the whole line to be one literal of that type (surrounding whitespace allowed); a str target takes the whole line verbatim, quotes included. Without a basic-type annotation the line parses by content: quoted text parses as str, text containing `.` parses as float, otherwise int.

```al
name = ""
>: name                 # reads a line of text into name

age = 0
>: age                  # input "25" -> int 25; input "3.5" -> float 3.5

height : float = 0.0
>: height               # input "3" -> float 3.0 (the annotation wins)
```

EOF raises `EOFError`; a numeric parse failure raises `ValueError`. A blank line counts as end of input for an unannotated target and as an empty line for an annotated one (a str target stores the empty string; numeric and bool targets raise `ValueError`). The target variable needs no prior type declaration.

Note: the form `x = >:input` is unavailable, because the read target of `>:` is the variable name after it rather than an expression value; the assignment target is silently dropped and `x` is never assigned.

Using the input() built-in (expression form):
```al
name = input()          # expression form, returns a str
<: type(name).name      # prints str
```

Input validation pattern:
```al
num = int(input())      # input() returns a str; convert explicitly when a number is needed
if num > 0 {
  <: "valid\n"
} else {
  <: "invalid\n"
}
```

Differences between `input()` and `>: x`:

| Behavior | `input()` (expression) | `>: x` (statement) |
|------|--------------------|----------------|
| Type | always str; the content is not parsed | with a basic type annotation: that type; otherwise inferred from line content (quoted → str, contains `.` → float, otherwise int) |
| EOF | returns void | raises `EOFError` |
| Parse failure | not applicable; `input()` does not parse the content | raises `ValueError` |

Note: in coroutine contexts (see §14), `>:input` uses a non-blocking check (see §14.3) and automatically yields the coroutine when no input is available; in the main coroutine (top-level code) it stays blocking. Before using `>:input` in a coroutine, pre-feed input with `feedInput()` or provide input from another coroutine.

### 4.9 Ternary Conditional Operator (?:)

`condition ? expr1 : expr2` yields the value of expr1 when the condition is true, otherwise the value of expr2. It is a ternary operator and can appear anywhere a value is expected:

```al
path = "/home/user/notes.txt"
slash = path.rfind("/")
dir = slash >= 0 ? path[0:slash] : "."
base = slash >= 0 ? path[slash + 1:len(path)] : path

function max2(x, y) { return x > y ? x : y }
tag = n % 2 == 0 ? "even" : "odd"
d = {"mode": 1 > 0 ? "fast" : "slow"}
```

Evaluation semantics are lazy: the short-circuit mechanism is the same as for `&&`/`||`, only the selected branch is evaluated, and the other branch never executes, side effects included:

```al
calls = 0
function bump(tag) {
  extern calls
  calls = calls + 1
  return tag
}
v = false ? bump("t") : bump("f")   # only bump("f") runs; calls == 1
```

Precedence and associativity: the ternary sits below `||` (the condition subexpression parses as a full expression) and above assignment; it is right-associative, so `a ? b : c ? d : e` is equivalent to `a ? b : (c ? d : e)`. A ternary nested inside a branch needs no parentheses; use `( )` when you need to change how the expression groups against `||` or the comparison operators:

```al
r = true ? "T" : false ? "F1" : "F2"   # r == "T" (right-associative)
m = 1 || false ? "x" : "y"             # (1 || false) ? "x" : "y" -> "x"
nested = (1 > 0 ? 10 : 20) + 1         # 11
```

Notes:
- Truthiness of the condition matches condition contexts (§4.5.4).
- Branches share `:` with subscript/slice syntax: in `arr[a ? b : c]` the ternary consumes the `:` first (the whole ternary is the subscript expression); if you need a ternary at a slice boundary with ternaries in its branches, disambiguate with parentheses.
- It compiles to conditional jumps (`JumpFalse` + `Jump`); only the selected branch enters the execution trace, using the same short-circuit instruction family as `&&`/`||`.

---

### 4.10 Operator Precedence

| Precedence | Operators | Description |
|--------|--------|------|
| Highest | `-`, `not`, `!`, `~` | unary operators |
| High | `*`, `/`, `%` | multiply, divide, modulo |
| Upper-middle | `+`, `-` | add, subtract |
| Middle | `<<`, `>>` | shifts |
| Lower-middle | `==`, `!=`, `<`, `>`, `<=`, `>=` | comparison |
| Low | `&` | bitwise AND |
| Lower | `^` | bitwise XOR |
| Even lower | `\|` | bitwise OR |
| Second-lowest | `&&` | logical AND |
| Low | `\|\|` | logical OR |
| Lowest | `? :` | ternary conditional (right-associative, §4.9) |

Examples:
```al
# 10 + 5 * 2 = 10 + 10 = 20 (multiplication binds first)
result = 10 + 5 * 2

# bitwise operators
mask = 1 << 3 | 1 << 1     # 8 | 2 = 10

# combining comparisons with logical operators
if 0 < x && x < 10 {
  <: "x in range"
}
```

---

### 4.11 Symbol Quick Reference

#### 4.11.1 Arithmetic Operators

| Symbol | Purpose | Example |
|------|------|------|
| `+` | addition, string concatenation | `1 + 2`, `"a" + "b"` |
| `-` | subtraction (binary), negation (unary) | `5 - 3`, `-x` |
| `*` | multiplication | `3 * 4` |
| `/` | division (always yields float) | `10 / 3` -> `3.333...` |
| `%` | modulo (int and float) | `10 % 3` -> `1` |

#### 4.11.2 Comparison Operators

| Symbol | Purpose | Example |
|------|------|------|
| `==` | equality | `a == b` |
| `!=` | inequality | `a != b` |
| `<` | less than | `a < b` |
| `>` | greater than | `a > b` |
| `<=` | less than or equal | `a <= b` |
| `>=` | greater than or equal | `a >= b` |

#### 4.11.3 Bitwise Operators

| Symbol | Purpose | Example |
|------|------|------|
| `&` | bitwise AND | `a & b` |
| `\|` | bitwise OR | `a \| b` |
| `^` | bitwise XOR | `a ^ b` |
| `~` | bitwise NOT (unary); reverses a list | `~x`, `~arr` |
| `<<` | left shift | `a << b` |
| `>>` | right shift (arithmetic) | `a >> b` |

#### 4.11.4 Logical Operators

| Symbol | Purpose | Example |
|------|------|------|
| `&&` | logical AND (short-circuit) | `a && b` |
| `\|\|` | logical OR (short-circuit) | `a \|\| b` |
| `not` / `!` | logical NOT (keyword / symbol unary operator) | `not a` / `!a` |
| `? :` | ternary conditional (lazy, right-associative, §4.9) | `a ? b : c` |

#### 4.11.5 Assignment Operators

| Symbol | Purpose | Example | Equivalent to |
|------|------|------|--------|
| `=` | assignment | `x = 10` | — |
| `+=` | addition assignment | `x += 5` | `x = x + 5` |
| `-=` | subtraction assignment | `x -= 5` | `x = x - 5` |
| `*=` | multiplication assignment | `x *= 5` | `x = x * 5` |
| `/=` | division assignment | `x /= 5` | `x = x / 5` |
| `%=` | modulo assignment | `x %= 5` | `x = x % 5` |
| `&=` | bitwise AND assignment | `x &= 5` | `x = x & 5` |
| `\|=` | bitwise OR assignment | `x \|= 5` | `x = x \| 5` |
| `^=` | bitwise XOR assignment | `x ^= 5` | `x = x ^ 5` |
| `<<=` | left shift assignment | `x <<= 2` | `x = x << 2` |
| `>>=` | right shift assignment | `x >>= 2` | `x = x >> 2` |

#### 4.11.6 I/O Operators

| Symbol | Purpose | Example |
|------|------|------|
| `<:` | output operator (stdout) | `<: "hello"` |
| `>: x` | input operator (stdin) | `x : int` + `>: x` |

#### 4.11.7 Separators

| Symbol | Purpose | Example |
|------|------|------|
| `,` | argument/element/expression separator (optional) | `foo(1, 2)`, `[1, 2, 3]` |
| `;` | optional parameter separator inside a module initializer | `import m(name="a"; level=3)` |
| `.` | attribute/method access | `obj.attr`, `str.method()` |
| `:` | for-in loop separator | `for x : arr { }` |
| `:` | type annotation | `a : int`, `x = 5 : int` |
| `:` | slice syntax separator | `arr[1:5:2]` |
| `:` | dict key-value separator | `{"key": "value"}` |
| `:` | function return type annotation | `function foo() : int` |

Note: a `;` at the end of a statement is a compile error; the message is `"semicolons are not used as separators for statements or expressions. use whitespace and newlines instead — remove ';'"`. Semicolons are only legal as optional argument separators inside module initializer parentheses (§13.2), equivalent to `,`.

Newlines inside brackets are pure layout: inside the paired expression brackets `()` and `[]`, and inside the `{}` literals (dict/set), newlines and indentation carry no syntax. The code may continue on the next line right after `{`, after `,`, and after the key-value `:` (the lexer keeps its indent-block machinery off while any bracket is open). Note that a line-ending `:` only starts an indent block (as in a `function f():` indent-block body) at statement level with no bracket open; inside brackets it is an ordinary key-value or annotation separator.

#### 4.11.8 Comment Symbols

| Symbol | Purpose | Example |
|------|------|------|
| `#` | single-line comment | `# comment text` |
| `//` | single-line comment | `// comment text` |
| `#!al` | shebang marker (a first-line `#!...` is skipped as a comment with no special meaning, see §18.6) | `#!al` |

#### 4.11.9 Formatted-String Prefix Symbols

| Symbol | Purpose | Example |
|------|------|------|
| `%"` | formatted string prefix (double quotes) | `%"value = {x}"` |
| `f"` | formatted string prefix (double quotes) | `f"value = {x}"` |
| `%'` | formatted string prefix (single quotes) | `%'value = {x}` |
| `f'` | formatted string prefix (single quotes) | `f'value = {x}` |

#### 4.11.10 Other Symbols

| Symbol | Purpose | Example |
|------|------|------|
| `\` | string escape lead character | `"\n"`, `"\t"`, `"\""`, `"\\"` |
| `?` | ternary conditional operator (see §4.9) | `cond ? a : b` |
| `!` | logical NOT (unary); also part of `!=` | `!a`, `a != b` |
| `_` | valid identifier character | `my_var`, `_count` |

---

## 5. Control Flow

### 5.1 Conditional Statements

#### 5.1.1 Single if Statement

```al
x = 10
if x > 5 {
  <: "x is greater than 5"
}
```

Skipped when the condition is false:
```al
y = 3
if y > 5 {
  <: "should not execute"
}
<: "skipped false condition"
```

Expression conditions:
```al
if 5 + 5 == 10 {
  <: "expression condition works"
}
```

#### 5.1.2 if-else Statement

```al
a = 10
if a > 5 {
  <: "true branch taken"
} else {
  <: "false branch"
}

b = 3
if b > 5 {
  <: "true branch"
} else {
  <: "else branch taken"
}
```

Complex conditions:
```al
c = 50
if c > 10 && c < 100 {
  <: "complex true condition"
} else {
  <: "else branch"
}
```

#### 5.1.3 if-else-if Chains

```al
grade = 85

if grade >= 90 {
  <: "Grade: A"
} elif grade >= 80 {
  <: "Grade: B"
} elif grade >= 70 {
  <: "Grade: C"
} else {
  <: "Grade: F"
}
```

`elif` and `else if` are fully equivalent and may be mixed:

```al
if x > 0 {
  <: "positive"
} else if x == 0 {
  <: "zero"
} elif x < 0 {
  <: "negative"
}
```

> Note: `elif` cannot stand alone — it must follow an `if` or another `elif`. An `elif` with no preceding `if` is a compile error.

Multi-branch matching:
```al
val = 50

if val == 100 {
  <: "branch 100"
} else if val == 50 {
  <: "branch 50 taken"
} else if val == 25 {
  <: "branch 25"
} else {
  <: "default branch"
}
```

#### 5.1.4 Nested if

```al
x = 10
y = 5

if x > 5 {
  if y > 3 {
    <: "nested if"
  }
}
```

Three levels of nesting:
```al
level1 = true
level2 = true
level3 = true

if level1 {
  if level2 {
    if level3 {
      <: "three level nesting"
    }
  }
}
```

#### 5.1.5 Empty Blocks in if

Use the `pass` statement:

```al
x = 10
if x > 5 {
  pass  # empty block
}

y = 5
if y > 10 {
  <: "should not execute"
} else {
  pass  # empty else block
}
```

### 5.2 Loop Statements

#### 5.2.1 while Loops

Basic counting loop:
```al
i = 0
while i < 5 {
  <: %"i = {i}"
  i = i + 1
}
<: %"final i = {i}"
```

Skipped when the condition is false:
```al
count = 0
x = 100
while x < 10 {
  count = count + 1
  x = x - 1
}
<: %"count = {count}"  # count = 0
```

Accumulator pattern:
```al
sum = 0
n = 1
while n <= 10 {
  sum = sum + n
  n = n + 1
}
<: %"sum of 1..10 = {sum}"  # sum = 55
```

Product accumulator:
```al
product = 1
m = 1
while m <= 5 {
  product = product * m
  m = m + 1
}
<: %"product of 1..5 = {product}"  # product = 120
```

Nested while:
```al
outer = 0
while outer < 3 {
  inner = 0
  while inner < 2 {
    <: %"outer={outer}, inner={inner}"
    inner = inner + 1
  }
  outer = outer + 1
}
```

Complex conditions:
```al
x = 10
y = 0
while x > 0 && y < 5 {
  <: %"x={x}, y={y}"
  x = x - 2
  y = y + 1
}
```

Using not in the condition:
```al
z = 10
while not (z == 0) {
  z = z - 2
}
<: %"final z = {z}"
```

#### 5.2.2 for-in Loops

Basic iteration:
```al
arr = [1, 2, 3, 4, 5]

for x : arr {
  <: %"x = {x}"
}
```

Iterating an inline list:
> Common mistake: the Python/JS-style `for x in arr`. The ALang separator is `:`, and writing `in` gives the error message `'in' is not the for-in separator; use ':'`.

```al
for x : [1, 2, 3, 4, 5] {
  <: %"x = {x}"
}
```

Evaluate-once semantics for the iterator expression:

The iterator expression `expr` in `for x : expr` is evaluated exactly once before the loop starts, and the same result object is reused for the whole loop. The loop body never re-evaluates it:

```al
count = 0
function Make() {
  extern count           # writing a module-level variable requires extern (see §6.7), otherwise a same-name local is created
  count = count + 1      # side effect: count the calls
  return [1, 2, 3]
}
s = 0
for x : Make() {         # Make() is called exactly once, not once per round
  s = s + x
}
<: count                 # 1
```

Notes:
- When the iterator is a plain variable name (`for x : arr`), the variable is read directly — behavior unchanged.
- If the loop body mutates the list being iterated through an alias, `.len` is re-read each round, so mutations remain visible.
- The `~` in `for x : ~expr` is pure compile-time sugar: the compiler strips `~` and iterates the original object with descending indices, building no reversed copy; the operand `expr` is likewise evaluated once. (`~arr` used as an ordinary expression returns a new reversed list — see below.)
- The loop element binding dies with the loop block: reading the element name after the loop is a compile error (the binding has expired); an existing binding with the same name keeps its pre-loop value (see §3.4). Closures defined in the loop body capture the current iteration's element binding (including later writes in the same iteration), so calling them later observes the final value of the iteration that created the closure.
- The element name shadows an existing same-name binding: if a local variable or parameter with the same name already exists in the function, the element shadows it during the loop (the loop body reads and writes the element binding), and after the loop the outer binding keeps its original value. The element never writes into the outer slot; an `extern` element name goes through the outer binding (see the next rule).
- Element binding interacts with `extern` (§6.7): if the element name is already declared `extern` and no same-name local exists, each round writes the element into that outer binding (relayed through a hidden slot), and the loop body's reads/writes resolve to the outer variable; after the loop the outer variable holds the last value. Without `extern`, the element name creates a fresh binding per iteration and the "read-then-write" compile error does not apply (the element's binding is a new one, not an assignment to the outer binding).
- If the element name collides with an imported module namespace (e.g. `for path : arr` after `import path`), the loop body shadows the module name. For a module-level import the shadowing is restored after the loop — afterwards the name resolves back to the module namespace (module methods such as `path.toSlash(...)` work again). For an in-function import the element shadowing also ends when the loop ends (the name resolves back to the module namespace after the loop). Closures in a module-level loop read the live global view (they observe the last iterated value when called); closures in an in-function loop capture the current iteration's binding.
- If the element name collides with a language built-in (e.g. a module-level `for id : arr` where `id` is a built-in), a module-level loop shadows the built-in from there on: in-loop reads, post-loop reads and calls resolve to the element binding, and the shadow stays for the rest of the module code — the same rule as a module-level assignment shadow (§7.5.8). The iterator expression is still evaluated against the pre-loop binding: `for sorted : sorted(xs)` calls the built-in `sorted` to build the iterator, and only inside the loop body does `sorted` refer to the element. A function-scope element binding is a function local and does not touch the module-level built-in.

Accumulation:
```al
arr = [10, 20, 30, 40, 50]
sum = 0
for n : arr {
  sum = sum + n
}
<: %"sum = {sum}"  # sum = 150
```

Reverse iteration `~arr`:

The `~arr` syntax iterates a list in reverse (the compiler generates the reverse-traversal bytecode):

```al
arr = [1, 2, 3, 4, 5]

for x : ~arr {
  <: %"x = {x}"
}
# output: 5, 4, 3, 2, 1
```

Reverse accumulation:
```al
arr = [10, 20, 30]
sum = 0
for n : ~arr {
  sum = sum + n
}
<: sum  # 60 (traversal order 30->20->10)
```

The `~` operator returns a reversed copy of the original list (the original is unchanged), so it works anywhere a list is expected:

```al
arr = [1, 2, 3]
reversed = ~arr      # [3, 2, 1] (new list)
<: arr[0]            # 1 (original unchanged)
```

Nested for loops:
```al
arr1 = [1, 2]
arr2 = [10, 20]

for a : arr1 {
  for b : arr2 {
    <: %"a={a}, b={b}, a*b={a*b}"
  }
}
```

Iterables (full for-in support):

The result of `expr` in `for x : expr` must be one of the following five forms, otherwise `TypeError` is raised (`for-in requires a list, string, bytes, dict, or iterator`):

| Form | Elements | Cursor semantics |
|---|---|---|
| List | list elements (index order) | `.len` re-read each round; mutations by the loop body are visible |
| String | UTF-8 codepoint characters (same as `str[i]` subscripting) | codepoint order |
| Bytes | bytes (same as `bytes[i]` subscripting) | byte order |
| Dict | keys (insertion order, same as `keys()`, SPEC §11.4) | entry count read live; inserts/deletes by the body visible in later rounds |
| iterator | produced by an iterator (see below) | cursor lives inside the iterator object |

Iterators and lazy evaluation:

Some functions return lazy iterators — elements are produced on demand each for-in round instead of being materialized up front: `map(fn, list)` / `filter(fn, list)` (pipeline composition, SPEC §15.2), `re.findIter(pattern, text)` (match by match, SPEC §16.2), and sequences exposed by native modules through the iterator protocol. Note that `range(...)` is not a lazy iterator — it materializes into an integer list immediately (see §5.2.3, §15.2).

Iterator semantics:
- Single-pass, forward-only: elements can be consumed once; iterating after exhaustion yields an empty sequence and never restarts.
- Lazy: an element is computed only when for-in advances; if the iterator is abandoned early (`break`, exception propagation, early `return`, or garbage collection of the iterator), the remaining elements are never computed.
- Direct for-in consumption: `for m : re.findIter(...) { ... }` is legal and recommended.
- `break` / `continue` behave as with list iteration: `break` exits the whole loop and abandons the iterator; `continue` advances to the next element.

```al
# lazy pipeline: filter returns an iterator, no intermediate list materialized (range itself materializes into a list)
s = 0
for x : filter(function(n) { return n % 2 == 0 }, range(10)) {
  s = s + x        # accumulate the even numbers in 0..9
}
<: s                # 20
```

Native modules may expose lazy sequences through the same iterator protocol (elements produced one by one, single-pass consumption, no further computation after early abandonment); when the iterator object is garbage collected, its native resources are guaranteed released by the runtime.

#### 5.2.3 Numeric Range Loops (for i : range(...))

`for x : range(...)` iterates an integer sequence, replacing the hand-written "init + condition + increment" `while` counting loop. The loop variable comes from the range sequence; the body needs no manual increment:

```al
# range(n): 0, 1, ..., n-1
for i : range(5) {
  <: i
}

# range(s, e): s, s+1, ..., e-1
for i : range(2, 6) {
  <: i
}

# range(s, e, step): custom step (negative step iterates in reverse)
for i : range(0, 10, 2) {
  <: i
}
for i : range(5, 0, -1) {
  <: i
}
```

Side-by-side comparison:

```al
# classic while form
i = 0
while i < n {
  process(i)
  i += 1
}

# preferred for + range form
for i : range(n) {
  process(i)
}
```

> `range(n)` / `range(s, e)` / `range(s, e, step)` produce an integer list (see §15.2 built-in functions), so the sequence can also be stored first and iterated afterwards: `nums = range(0, 5)`.

### 5.3 Loop Control Statements

#### 5.3.1 break Statement

break in a while loop:
```al
i = 0
while i < 10 {
  if i == 5 {
    <: "breaking at i=5"
    break
  }
  <: %"i = {i}"
  i = i + 1
}
<: "after break"
```

break in a for loop:
```al
arr = [1, 2, 3, 4, 5, 6, 7]
for x : arr {
  if x == 4 {
    <: "breaking at x=4"
    break
  }
  <: %"x = {x}"
}
```

#### 5.3.2 continue Statement

continue in a while loop:
```al
i = 0
count = 0
while i < 5 {
  i = i + 1
  if i == 3 {
    <: "skipping i=3"
    continue
  }
  count = count + 1
  <: %"processed i = {i}"
}
<: %"count = {count}"  # count = 4
```

continue in a for loop:
```al
arr = [1, 2, 3, 4, 5]
sum = 0
for x : arr {
  if x == 3 {
    <: "skipping x=3"
    continue
  }
  sum = sum + x
}
<: %"sum = {sum}"  # sum = 12
```

#### 5.3.3 pass Statement

The `pass` statement is a no-op, used for empty blocks or as a placeholder.

```al
x = 10
if x > 5 {
  pass  # empty block
}

function Placeholder() {
  pass  # placeholder function
}
```

### 5.4 return Statements

#### 5.4.1 Single Return Value

```al
function GetValue() {
  return 42
}

v = GetValue()  # v = 42
```

#### 5.4.2 Early Return

```al
function CheckPositive(n) {
  if n < 0 {
    return false
  }
  return true
}

result1 = CheckPositive(5)   # true
result2 = CheckPositive(-3)  # false
```

#### 5.4.3 Multiple Return Paths

```al
function Classify(n) {
  if n < 0 {
    return "negative"
  } else if n == 0 {
    return "zero"
  } else if n < 10 {
    return "small"
  } else {
    return "large"
  }
}

c1 = Classify(-5)   # "negative"
c2 = Classify(0)    # "zero"
c3 = Classify(5)    # "small"
c4 = Classify(100)  # "large"
```

#### 5.4.4 Returning Expressions

```al
function Compute(a, b, c) {
  return a + b * c
}

result = Compute(10, 5, 3)  # 25
```

#### 5.4.5 Returning from a Loop

```al
function FindFirst(arr, target) {
  for x : arr {
    if x == target {
      return x
    }
  }
  return -1  # not found
}

arr = [10, 20, 30, 40, 50]
result1 = FindFirst(arr, 30)  # 30
result2 = FindFirst(arr, 25)  # -1
```

#### 5.4.6 Empty Return

```al
function VoidFunc(x) {
  <: %"value: {x}"
  return  # no return value
}

function NoReturn(x) {
  <: %"processing {x}"
  # no return statement
}
```

#### 5.4.7 Multiple Return Values

A `return` followed by comma-separated expressions is equivalent to returning a list of them:

```al
function MakePair(a, b) {
  return a, b           # equivalent to return [a, b]
}

function MakeTriple(a, b, c) {
  return a, b, c        # equivalent to return [a, b, c]
}

result = MakePair(10, 20)        # result = [10, 20]
assert(result[0] == 10)
assert(result[1] == 20)

result = MakeTriple(1, 2, 3)     # result = [1, 2, 3]
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)
```

Multiple return values pair best with `3.2.1 Multiple Assignment (Destructuring)`:

```al
function MakePair(a, b) {
  return a, b
}
x, y = MakePair(10, 20)  # x=10, y=20
```

#### 5.4.8 Returning Different Types

```al
function ReturnInt() {
  return 100
}

function ReturnFloat() {
  return 3.14159
}

function ReturnStr() {
  return "hello"
}

function ReturnBool() {
  return true
}
```

---

## 6. Functions

### 6.1 Function Definition

Naming rules: function names follow the general identifier rules (see "Identifier Naming Rules" in the Overview). The PascalCase style is recommended (`ComputeSum`, `ProcessData`), and the snake_case style (`calculate_average`) also works.

Several definition keywords are supported: `function`, `func`, `def`, `method`. The `static` and `inline` modifiers are not accepted: using them is a compile error whose message asks for their removal (§23.2).

#### 6.1.1 Functions Without Parameters

```al
function Greet() {
  <: "Hello from greet!"
}

Greet()
```

#### 6.1.2 Single-Parameter Functions

```al
function Square(x) {
  return x * x
}

sq = Square(5)  # 25
sq2 = Square(10)  # 100
```

#### 6.1.3 Multi-Parameter Functions

```al
function Add3(a, b, c) {
  return a + b + c
}

sum = Add3(1, 2, 3)  # 6
sum2 = Add3(10, 20, 30)  # 60
```

```al
function Five(a, b, c, d, e) {
  return a + b + c + d + e
}

total = Five(1, 2, 3, 4, 5)  # 15
```

### 6.2 Function Parameters

#### 6.2.1 Default Parameter Values

Default parameters let a function give a parameter a fallback value with the `name = value` syntax at definition time, and that argument may then be omitted at call time.

```al
function GreetName(name = "World") {
  <: %"Hello, {name}!"
}

GreetName("Alice")  # Hello, Alice!
GreetName()         # Hello, World!
```

Supported default value types:

Defaults must be compile-time constants: scalar literals, container literals whose elements must also be compile-time constants, or `void`. Arbitrary expressions are not supported.

| Type | Example |
|------|------|
| int | `count = 0`, `step = 1`, `size = 0xFF` |
| float | `rate = 1.5`, `eps = 0.000001` |
| bool | `verbose = true`, `enabled = false` |
| str | `name = "World"`, `prefix = ""` |
| list literal | `extra = [1, 2]`, `rows = []`, `grid = [[1, 2], [3, 4]]` |
| dict literal | `acc = {}`, `host = {"a": 1, "b": [2]}` |
| set literal | `tags = {"x"}`, `ids = {}` (empty braces parse as a dict; to get an empty set, assign a sentinel value inside the function body) |
| void | `v = void` |

Semantics of container defaults (a fresh value for every call): when the argument is omitted, the container-literal default is rebuilt on every call. Each call receives its own new container, and mutations made in the function body do not accumulate across calls. This is the same mechanism as "attribute initializers evaluated per instance", and it avoids the trap of several calls sharing one mutable default. Passing the argument explicitly still overrides the default. Dict keys and set elements must be hashable scalar literals (int/float/bool/str).

Limitations: defaults must be compile-time constants (see the table above). Negative literals are not supported (for example `step = -1`, where the `-` is parsed as an operator in this position), and neither are expressions of any kind (function calls, variable references, containers with non-literal elements, etc.); all of these are rejected at compile time with the `invalid function parameters` error as guidance. Scientific-notation literals (for example `eps = 1e-6`) are legal defaults now that the lexer supports exponents, since each one is a single float token. To get a negative default, check a sentinel value in the function body and then assign the real value. One caveat: omitting a parameter that has no default raises `missing required argument` before the body runs, so an in-body `if param == void` check never sees that omission; the trick only works when the call site explicitly passes `void` (for example `K(void)`), and an `= void` default makes an omitted argument and an explicit `void` indistinguishable inside the body (both read as `void`).

Multiple default parameters:
```al
function Power(base = 2, exponent = 3) {
  result = 1
  i = 0
  while i < exponent {
    result = result * base
    i = i + 1
  }
  return result
}

p1 = Power()      # 8 (2^3)
p2 = Power(3)     # 27 (3^3)
p3 = Power(2, 5)  # 32 (2^5)
```

Mixing required and default parameters:

The recommended form puts required parameters before defaulted ones. The parser does not enforce the order, but positional calls fill arguments from left to right, so omitting a middle parameter shifts the remaining arguments forward.

```al
function FormatMsg(prefix, msg = "default message", suffix = "!") {
  return prefix + msg + suffix
}

m1 = FormatMsg(">>")                    # ">>default message!"
m2 = FormatMsg(">>", "custom")          # ">>custom!"
m3 = FormatMsg(">>", "custom", "!!!")   # ">>custom!!!"
```

Omitting a required parameter, that is a parameter without a default, is a runtime error:

```al
FormatMsg()                   # error: missing required argument 'prefix'
```

Combined with keyword arguments:

Keyword arguments can skip over a defaulted parameter in the middle and pass a value to a later parameter directly:

```al
function Greet(name = "World", greeting = "Hello") {
  return greeting + ", " + name + "!"
}

g1 = Greet()                       # "Hello, World!"
g2 = Greet(name = "Alice")         # "Hello, Alice!"
g3 = Greet(greeting = "Hi")        # "Hi, World!"
g4 = Greet("Bob", greeting = "Hey")  # "Hey, Bob!"
```

Default parameters in methods:

Class method definitions support default parameters as well:

```al
class Counter {
  count = 0
  function Inc(step = 1) {
    this.count = this.count + step
  }
  function GetCount() {
    return this.count
  }
}

c = Counter()
c.Inc()        # count = 1
c.Inc(5)       # count = 6
```

Default parameters in methods can also be combined with keyword arguments.

Default parameters in dynamically dispatched functions:

Functions that are called indirectly through a variable (dynamic dispatch) support default parameters too:

```al
function Add(a, b = 10) {
  return a + b
}

f = Add
assert(f(a = 5) == 15)   # uses the default b=10
assert(f(5, 20) == 25)    # overrides the default
```

Limitations:
- Defaults must be compile-time literals (int, float, bool, str, fstr); variable references and expressions are not supported
- Parameter order is not enforced: `function F(a = 1, b)` is legal and produces no syntax error; but a positional call that omits a required parameter raises `missing required argument` at call time (for example `F()` is missing `b`)
- Omitting a parameter without a default raises `missing required argument` at runtime
- Omitting a parameter with a default gives it the default value

#### 6.2.2 Parameter Type Inference

```al
function ProcessInt(n) {
  return n * 10
}

function ProcessFloat(f) {
  return f + 0.5
}

function ProcessStr(s) {
  return s + "!"
}

ProcessInt(5)     # 50
ProcessFloat(2.5) # 3.0
ProcessStr("hi")  # "hi!"
```

#### 6.2.3 Parameter Mutation

Modifying a parameter inside a function does not affect the original value (scalars are passed by value).

```al
function ModifyParam(x) {
  x = x + 10  # local modification
  return x
}

original = 5
result = ModifyParam(original)

<: original  # 5 (unchanged)
<: result    # 15
```

Containers are passed by reference: a list, dict, set, bytes or object parameter carries a reference to the same underlying object, so in-place mutations made inside the function (`append`, `insert`, subscript writes, attribute writes, and so on) are visible to the caller. Reassigning the parameter as a whole (pointing the name at a new object) still only changes the binding inside the function. Scalars (int/float/bool/str) are passed by value.

```al
function AppendTo(xs) {
  xs.append(4)      # in-place mutation -- reference semantics
  return xs
}

nums = [1, 2, 3]
AppendTo(nums)
<: nums             # [1, 2, 3, 4] (visible to the caller)
```

#### 6.2.4 Lists as Parameters

```al
function SumList(arr) {
  total = 0
  for x : arr {
    total = total + x
  }
  return total
}

nums = [1, 2, 3, 4, 5]
s = SumList(nums)  # 15
```

### 6.3 Function Calls

#### 6.3.1 Basic Calls

```al
function Add(a, b) {
  return a + b
}

result = Add(3, 7)
```

#### 6.3.2 Functions in Expressions

```al
function Double(x) {
  return x * 2
}

result1 = Double(5) + 10         # 20
result2 = Double(5) * Double(3)  # 60  (10 * 6)
result3 = 100 - Double(20)       # 60
```

#### 6.3.3 Chained Calls

```al
function F1(x) {
  return x + 1
}

function F2(x) {
  return F1(x) * 2
}

function F3(x) {
  return F2(F1(x))
}

r1 = F1(10)  # 11
r2 = F2(10)  # 22
r3 = F3(10)  # 24
```

#### 6.3.4 Nested Calls

```al
function Add(a, b) {
  return a + b
}

function TripleAdd(x) {
  return Add(x, Add(x, x))
}

tri = TripleAdd(10)  # 30
```

#### 6.3.5 Keyword Arguments

Calls support the `name=value` syntax (keyword arguments), which passes values by parameter name and does not depend on positional order.

All-keyword calls:
```al
function Foo(a, b, c) {
  return a + b + c
}

r1 = Foo(a=1, b=2, c=3)  # 6
r2 = Foo(c=3, a=1, b=2)  # 6 (order-independent)
r3 = Foo(b=2, c=3, a=1)  # 6
```

Keyword arguments may be arranged freely, and they do not have to match the parameter order in the function definition.

Mixing positional arguments with keyword arguments:
```al
function Foo(a, b, c) {
  return a * b - c
}

r = Foo(2, b=5, c=3)  # 2*5-3=7
```

Positional arguments must come before keyword arguments, otherwise the compiler reports an error:
```al
Foo(b=2, 5)  # error: positional argument cannot follow keyword argument
```

Combined with default values:
```al
function Greet(name = "World", greeting = "Hello") {
  return greeting + ", " + name + "!"
}

g1 = Greet()                  # "Hello, World!"
g2 = Greet(name="Alice")      # "Hello, Alice!"
g3 = Greet(greeting="Hi")     # "Hi, World!"
g4 = Greet("Bob", greeting="Hey")  # "Hey, Bob!"
```

Keyword arguments can skip over a defaulted parameter in the middle and pass a value to a later parameter directly.

Limitations:
- Keyword arguments must come after all positional arguments
- The same parameter name must not appear twice; the call is rejected at compile time (the diagnostic prints with a `warning:` prefix, but the process exits with an error and nothing runs)
- An unknown parameter name is an error (the function has no parameter with that name)
- Keyword arguments are not available for built-in functions (`print`, `readLine`, `range`, etc.)
- The `*args`/`kwargs` expansion syntax is not supported

Implementation details:
- Known functions (called directly by name): the compiler reorders the keyword arguments to match the parameter order at compile time and emits a `CallDirect` instruction, so there is no runtime overhead
- Dynamic functions (called through variables, closure upvalues, method dispatch, etc.): the compiler emits `DoCallKw` or `CallMethodKw`, and the arguments are matched by name at runtime
- The compiler fills missing parameters with their defaults, and reports the missing required argument error when a parameter has no default

Native module functions:

Native module functions (`module.func(...)`) do not support keyword arguments by default. If the module's `LangFunctionReg` row provides parameter names, keyword calls work under the same rules as ALang functions:

- Arguments are reordered by name and do not have to follow the declaration order; they may be mixed with positional arguments as long as the positional ones come first
- A parameter that is not provided is passed as `void` in its slot, and the native function detects the absence through `LANG_SLOT_VOID`
- An unknown name, a duplicate binding (a positional argument and a keyword argument hitting the same parameter), or too many positional arguments all fail at runtime
- Using a keyword argument on a native function that has no registered parameter names reports `native functions do not support keyword arguments`
- A native function called with keyword arguments may yield its coroutine through a park (the coroutine table's `Park`, for example for network I/O). After the coroutine resumes, the instruction is dispatched again and behaves like a positional call

### 6.4 Recursive Functions

```al
function Countdown(n) {
  <: %"countdown: {n}"
  if n <= 0 {
    <: "done!"
    return
  }
  Countdown(n - 1)
}

Countdown(5)
```

Fibonacci recursion:
```al
function Fibonacci(n) {
  if n <= 1 {
    return n
  }
  return Fibonacci(n - 1) + Fibonacci(n - 2)
}

fib = Fibonacci(10)  # 55
```

### 6.5 Nested Functions

Nested functions may be defined inside other functions, and they can access the outer function's parameters and local variables.

Basic nested function:
```al
function Outer(x) {
  function Inner(y) {
    return y * 2
  }
  return Inner(x) + 10
}

r = Outer(5)  # 20
```

> Syntax restriction: a function literal used directly as a call argument must be anonymous. `fns.append(function(m) { return m })` is legal, while a named `function _(m) {...}` written inside an argument list produces an "unterminated call" compile error. Define a named nested function first and reference it afterwards.

Reading its own name inside the body: when a named nested function reads its own name in value position inside its own body, the read resolves to the running function itself, not to the enclosing variable that holds the function. Reassigning that variable afterwards does not affect the read inside the body. The rule keeps the own-name read from forming a capture, so the closure never holds itself through a captured variable and no unbreakable reference cycle is created:

```al
function MakeSelfFn() {
  function R(n) {
    if n > 0 { return R }   # R is the running function itself
    return 0
  }
  return R
}

f = MakeSelfFn()(1)   # f is the R closure itself
```

Recursive self-calls are unaffected: a plain self-call goes through the compiler's direct-call path and never touches the enclosing binding; a self-call with keyword arguments also resolves to the running closure.

When a function defined at module scope reads its own name in value position inside its own body, the read resolves to the module binding of that name - the same value another function reads of it - and forms no capture. The read behaves the same on every call path: a direct call issued from inside another function, a keyword-argument call, and a native callback all resolve identically.

Two nested functions that reference each other's names (including a deeper nesting chain that closes back, or a function reading or writing its own name through `extern`) form a reference cycle where the closures hold each other. Implicit captures are always strong and the cycle is unreclaimable under the default rc mode, so the compiler rejects it outright and names the functions on the ring:

```al
function Bad() {
  function A(n) {
    return B(n)      # compile error: A and B capture each other
  }
  function B(n) {
    return A(n)
  }
  return A
}
```

Alternatives: define the functions at module scope (top-level functions reference each other without capture), or pass one function to the other as a parameter. To keep the mutual-call shape, capture a `weakref()` handle as the stand-in for the weakly referenced side (see §15.5): one function calls the other's name directly (one-directional strong capture) and the other calls back through the handle, breaking the ring with a weak edge. A self-recursive function (A calling A) forms no capture cycle and is not affected.

When an anonymous function is assigned to an outer variable and reads that name in its body, it reads the running function itself (the same rule as the named nested function's own-name read above) and forms no capture: a later reassignment of the outer variable does not affect the read. Anonymous logic that needs to self-call reads the holder name directly. An anonymous holder and a named function referencing each other's names still form a mutual capture ring, which the compiler rejects the same way.

When a nested function reads the own name of a function whose body contains it (a function defined inside the body of `F` reads `F`, or a deeper descendant does), the read resolves to the running closure of `F` as well, not to the enclosing variable that holds the function. Such a read captures no binding of `F`: a closure defined directly inside the body of `F` binds the closure of `F` that is running when the closure is created, and a deeper descendant receives that value through the closures of the functions in between. The closure of `F` does not hold itself through this read, so no reference cycle is formed.

Accessing and modifying outer variables (requires `extern`):

Under the scoping rules (see §3.4, §6.7), assigning to a name inside a nested function creates a local variable by default; modifying an outer variable requires declaring it with `extern` first:

```al
function MakeCounter() {
  count = 0

  function Increment() {
    extern count           # declare that we modify the outer count (otherwise a local count is created)
    count = count + 1
    return count
  }

  Increment()
  Increment()
  Increment()
  return count  # 3
}
```

Read-only access to outer variables (no `extern` needed):

Reading an outer variable needs no `extern`. The compiler searches outward along the scope chain automatically:

```al
function MakeAdder(delta) {
  function Add(x) {
    return x + delta       # reads the outer delta
  }
  return Add(10)           # 20
}
```

Nested functions accessing outer module imports:
```al
import math                # imported outside the function

function UseModule() {
  function Compute(x) {
    return math.pow(x, 2)  # accesses the outer math module
  }

  return Compute(5)        # 25.0
}
```

Memoization pattern:
```al
function FibWithMemo() {
  memo = [0, 1, 0, 0, 0, 0, 0, 0, 0, 0]

  function FibMemo(n) {
    if memo[n] != 0 || n <= 1 {
      return memo[n]
    }
    memo[n] = FibMemo(n - 1) + FibMemo(n - 2)  # reads and writes the outer memo
    return memo[n]
  }

  return FibMemo(9)  # 34
}
```

### 6.6 Function Keyword Aliases

Several definition keywords are supported:

| Keyword | Description |
|--------|------|
| `function` | standard function definition |
| `func` | shorthand |
| `def` | function-definition alias (same as `function`) |
| `method` | method definition |

```al
function Standard() {
  return 1
}

func Shorthand() {
  return 2
}

def AliasDef() {
  return 3
}

method MethodStyle() {
  return 4
}
```

### 6.7 The extern Keyword

`extern` declares, inside a nested function, that a variable comes from an outer scope (the parent function or the global scope). Writing an outer variable, whether a parent-function local or a module-level global, requires `extern`; otherwise the compiler creates a new local variable. If an outer variable with the same name was already read in this scope before the assignment, the assignment is a compile error (see "read-then-write is a compile error" below). Reading an outer variable needs no `extern`, because the compiler resolves it automatically through upvalues or the global mechanism.

```al
function Outer() {
  x = 10

  function Inner() {
    extern x          # declare x as coming from the outer scope
    x = x + 1         # ✓ modifies Outer's x
  }

  Inner()
  return x            # 11
}
```

Writing without extern creates a local (same-name shadowing):
```al
function Outer() {
  msg = "outer"

  function Inner() {
    msg = "inner"     # ⚠ creates a NEW local msg; Outer's msg is untouched
    <: msg            # "inner" (local)
  }

  Inner()
  <: msg              # "outer" (the outer one was not modified)
}
```

Read-then-write is a compile error (important):

Whether an assignment creates a local depends only on whether `extern` was declared, not on how the name appeared earlier in the same function. However, reading an outer variable and then assigning the same name without `extern` is rejected at compile time. That assignment would create a new local variable, and the reads and writes that follow would silently diverge from the outer value that was just read on the line above. This is the classic root cause of lost updates when a callback closure accumulates state across calls. The compile error suggests declaring `extern` so that the write goes to the outer variable:

```al
counter = 0

function Bump() {
    v = counter      # the read resolves to the global counter (value 0)
    counter = v + 1  # ✗ compile error: the outer counter was just read;
                     #    this assignment needs `extern counter` to write it back
}
```

There are two fixes: declare `extern counter` before the write, or rename the local variable. A bare assignment that never reads the outer name first still creates a new local and is unaffected.

A compound assignment (`+=`, `-=`, etc.) whose target name resolves to an outer scope (a parent-function local or a module global) is always a compile error, because a compound assignment is a read followed by a write by nature. If the target name already has a local slot with the same name, it never resolves outward and is unaffected. Multiple assignment, annotated declarations, and `for-in` element bindings follow the same rule: if the target name was read in this scope and there is no local with that name, creating a new local is a compile error. A for-in element name declared `extern` writes each element into the outer binding (see §5.2.2). `catch` variables and function parameters are not bound through the assignment path, so they never trigger this error.

> Known defect (current version): combining `extern` with multiple-assignment targets does not work. `extern a; a, b = [1, 2]` writes to local slots and the outer `a` is never updated; if the outer name was never assigned, later reads raise `NameError`. To write outer variables, split the statement into single-variable assignments.

Multiple variables:
```al
function Outer() {
  a = 1
  b = 2

  function Inner() {
    extern a, b        # comma-separated outer variables
    a = a + b
  }
}
```

Targeting the global scope:
```al
globalVar = 100

function Outer() {
  function Inner() {
    extern globalVar   # reference the global variable
    globalVar = globalVar + 1
  }

  Inner()
}
```

Declaring an unknown name with extern creates a module-level global: if the `extern`-declared name resolves neither to a parent-function local nor to a module-level global, the compiler treats it as a module-level global, and the first assignment creates that global (accompanied by a compile-time warning, see below). The resolution order is: parent-function local first, then module global, and if neither exists, a new module global is created.

```al
function Make() {
  extern fresh_name    # fresh_name exists in neither scope
  fresh_name = 7       # creates the module-level global fresh_name
}
Make()
<: fresh_name           # 7 -- the module-level global is visible
```

A warning is emitted when a global is created: the path where extern declares a name that resolves nowhere triggers a compile-time warning (§8.2.1), because the name may be a typo and a normal outer write should resolve to a variable that already exists. The warning does not change behavior (the global is still created). If the name is later declared anywhere at module level, whether by assignment, function, class, or import binding, the warning is suppressed; under single-pass compilation, declaring the name after the extern is treated as legal. Setting `AL_WARN_SUPPRESS=1` silences the warning.

How it works: `extern` is a compile-time directive and only takes effect during compilation. The compiler routes a marked name to the nearest outer scope through the `StoreUpvalue` or `StoreGlobal` instruction. An assignment without `extern` resolves to the current function's local slot (`StoreLocal`/`StoreLocalFast`); when an outer variable with the same name has already been read, that assignment is rejected at compile time to prevent a silent fork, while a write-before-read assignment still creates a new local. Reads always resolve automatically. There is no `extern` overhead at runtime.

#### 6.7.1 What extern Actually Covers

The effect of `extern` is the same in every outer scope:

| Scenario | Variable location | Read (no extern) | Write (no extern) | Write (with extern) |
|------|---------|-----------------|-----------------|-----------------|
| Parent-function local | immediate outer function | ✓ automatic upvalue | ⚠ creates a local that shadows the outer name (compile error if the outer was already read, see §6.7) | ✓ modifies the outer variable |
| Module-level global | module top level | ✓ automatic global | ⚠ creates a local that shadows the global (compile error if the outer was already read, see §6.7) | ✓ modifies the global |

Reads always resolve automatically:

Whether the variable lives in a parent function or at module top level, reading needs no `extern`:

```al
function Outer() {
  outerMsg = "hello"
  globalMsg = "world"

  function Inner() {
    <: outerMsg        # ✓ automatically reads the parent-function variable
    <: globalMsg       # ✓ automatically reads the global variable
  }
}
```

Writes require extern (otherwise a new local is created):

```al
function Outer() {
  x = 10

  function Inner() {
    extern x           # declare that we modify the outer x
    x = 88             # ✓ sets Outer.x = 88
    <: x               # 88
  }

  Inner()
  <: x                 # 88 (modified through the extern write)
}
```

`extern` must be declared before the write, and it cannot be mixed with a local variable of the same name. If the name was already assigned before the `extern` declaration, which created a local, `extern` does not rebind it to the outer variable; subsequent writes still go to the local, and the outer variable stays untouched. This pattern triggers a compile-time warning (§8.2.1; `AL_WARN_SUPPRESS=1` silences it). A read of the outer name before `extern` is not a local assignment, so it does not trigger the warning and rebinding works normally:

```al
function Buggy() {
  x = 10

  function Inner() {
    x = 99             # creates local x = 99
    extern x           # ⚠ the local x already exists; extern will not rebind
    x = 88             # writes the local x; the outer x is unchanged
  }

  Inner()
  <: x                 # 10 (not 88)
}
```

Module-level globals work the same way:

```al
shared = 0

function Modify() {
  shared = 1          # ⚠ creates local shared = 1; the global is untouched
}

function ExternModify() {
  extern shared
  shared = 1          # ✓ sets the global shared = 1
}

Modify()
<: shared             # 0 (global unmodified)

ExternModify()
<: shared             # 1 (global modified)
```

Read/write patterns in closures:

Since reads resolve automatically and writes need `extern`, every write to shared mutable state from a closure must be explicitly marked `extern`:

```al
function MakeCounter() {
  i = 0
  return function _() {
    extern i            # required: otherwise each call creates a new local i
    i = i + 1           # write needs extern; reads are automatic
    return i
  }
}

counter = MakeCounter()
<: counter()            # 1
<: counter()            # 2
<: counter()            # 3
```

Recommendation: always declare `extern` explicitly when writing to an outer scope (parent function or module level). For read-only access, no `extern` is needed.

---

## 7. Classes

### 7.1 Class Definition

Naming rules: class names follow the general identifier rules (see "Identifier Naming Rules" in the Overview). PascalCase is recommended (`HttpClient`, `Point2D`); snake_case (`vector_3d`) also works.

Two class definition keywords are supported: `class` and `cls`.

#### 7.1.1 Basic Class Definition

```al
class Point {
  x = 0
  y = 0
}

p = Point()
<: p.x  # 0
<: p.y  # 0
```

#### 7.1.2 Class Attributes

Attributes with defaults:
```al
class Counter {
  count = 10
}

c = Counter()
<: c.count  # 10
```

Attributes without defaults:
```al
class Required {
  name       # no default; must be provided at initialization
  value = 0  # has a default
}

r = Required(name="test")
<: r.name   # "test"
<: r.value  # 0
```

Weak attributes (`weak` slots):
```al
class Holder {
  weak target   # weak slot: no initializer, starts void
  n = 0
}

h = Holder()
t = Target()
h.target = t      # heap values (objects/strings/bytes) are stored through a weak holder
<: h.target.tag   # reads unwrap back to the referent itself
t = void          # the last strong reference dies, the target is reclaimed at once
<: h.target == void  # true: a weak slot never keeps the value alive; reads yield void
```

- `weak` can only decorate a bare attribute declaration in a class body (no initializer); the slot starts as void. Writing `weak x = 1`, or using `weak` in a method or ordinary statement position, is a compile error reported at that position
- Store semantics: heap values (objects/strings/bytes) are wrapped into a weak holder; scalars without a heap lifetime (int/float/bool) are stored as-is and read back unchanged; storing `void` clears the slot
- Read semantics: a live target unwraps to the target itself, and a reclaimed target reads void. A weak slot never extends the lifetime of the value it holds
- The modifier follows the attribute through inheritance, whether the base class is in the same module or in another module; slots in derived classes keep the weak semantics (see §21.5 for the weak-reference protocol)

#### 7.1.3 Class Property Accessors (property)

Inside a class body, `property` declares the read and assignment behavior of a named attribute. The ordinary read and write syntax then runs user code:

```al
class Temperature {
    property celsius {
        get { return celsius }
        set(v) {
            if v < -273.15 {
                throw "value below absolute zero"
            }
            celsius = v
        }
    }
    property label { get { return "T" } }   # getter only
    property quota { set(q) { quota = q } } # setter only
}

t = Temperature()
t.celsius = 25.0        # runs the setter
<: t.celsius            # runs the getter
```

Rules:

1. **Backing slot and construction**: the property name is a declared attribute and occupies an instance slot (the slot model of §7.1.2 is unchanged). Without an initializer the backing slot defaults to void; with an initializer (`property x = 3 { ... }`) the initializer is the default value. The default value is written to the backing slot directly at construction and does not pass through the setter. A value passed at construction through a named or a positional argument passes through the setter, exactly like an assignment after construction. No setter runs for an attribute that was not passed. When the property has a getter only, a construction argument is written to the backing slot directly.

```al
class Scaled {
    property v = 3 {
        get { return v }
        set(nv) { v = nv * 2 }
    }
}
<: Scaled().v        # 3: the default value is written to the backing slot directly
<: Scaled(v=4).v     # 8: the construction argument passes through the setter
<: Scaled(5).v       # 10: a positional argument passes through the setter as well
```

2. **Read and write dispatch**: reading `obj.attr` runs the hidden method `__get_attr`; writing `obj.attr = v` runs `__set_attr` (`this` is bound to the receiver). The write path covers `this.attr = v`, a bare `attr = v` inside a method, compound assignment `obj.attr += 1`, the `setattr` built-in, and the native protocol `Set`. The read path covers dot reads and the `getattr` form.
3. **Missing sides**: an attribute with a getter only cannot be written. The assignment raises `AttributeError` (read-only) and never falls back to a dynamic attribute. An attribute with a setter only cannot be read: reading it raises `AttributeError` (write-only). `delattr` on an accessor name raises an error.
4. **Bypass inside the accessor body**: inside the accessor methods, a bare read or write of the attribute of the same name reaches the backing slot directly (rewritten at compile time) and does not trigger the accessor itself. Every other method of the class and all code outside the class goes through the accessor.
5. **Inheritance**: accessors are merged together with attributes and the method table (like virtual methods). A derived class can override one as a whole by declaring the property again. When a derived class overrides both sides with one side, the missing-side rule follows the new declaration.
6. **Precedence**: declared method > accessor > callable attribute value (§7.5.9). A declared method with the same name as an accessor is a compile error.
7. **Exclusions and reserved names**: `weak` and an accessor are mutually exclusive and rejected at compile time (in either declaration order). The `__get_*` and `__set_*` prefixes are reserved: user methods with these names are rejected at compile time. Declaring two properties with the same name in one class body is a compile error.

#### 7.1.4 Instance Independence

```al
class Box {
  width = 0
  height = 0
}

b1 = Box()
b2 = Box()

b1.width = 10
b2.width = 20

<: b1.width  # 10
<: b2.width  # 20
```

### 7.2 Object Creation (Initializers)

Objects are created with parentheses `()`, supporting several initialization styles.

How construction works: constructing an ALang object involves exactly two parts:

1. Attribute initializers: initializers written for first-level attributes in the class body provide defaults (subclasses also inherit the parent's attribute initializers, see §7.9.1)
2. The initializer call: `ClassName(args)` binds arguments by name (§7.2.2) or by declaration order (§7.2.3), overriding defaults

No method is invoked automatically during construction; ALang has no constructor method. Defining a method with the same name as the class is a compile error. `function __init__` / `function constructor` are compile errors too: the compiler rejects them with a guiding message, because that Python habit would compile into ordinary methods that never run. A `function Init(...)` is just an ordinary method and is never called automatically (see also §13.1.12).

#### 7.2.1 Empty Initializer

```al
class Point {
  x = 0
  y = 0
}

p = Point()  # use the defaults
<: p.x  # 0
<: p.y  # 0
```

#### 7.2.2 Named Initializer

The `(attr=val)` syntax initializes attributes by name.

```al
class Contact {
  email = "default"
  phone = "000"
}

c = Contact(email="test@test.com")
<: c.email  # "test@test.com"
<: c.phone  # "000" (default kept)
```

Multiple named arguments:
```al
c2 = Contact(email="new@test.com", phone="123")
<: c2.email  # "new@test.com"
<: c2.phone  # "123"
```

Inherited attributes can be initialized by name: a subclass's initializer call may name attributes inherited from the parent (override precedence in §7.9.1):

```al
class BaseContact {
  email = "default"
}

class WorkContact(BaseContact) {
  company = "acme"
}

w = WorkContact(email="w@acme.com", company="acme2")
<: w.email     # "w@acme.com" (inherited attribute)
<: w.company   # "acme2"
```

> Note: a named initializer silently ignores undeclared attribute names (no error is raised and no new attribute is created); accessing that name afterwards raises `AttributeError`. The compiler does not catch typos such as `Contact(emial=...)`, so check attribute names carefully.

#### 7.2.3 Positional Initializer

The `(val1, val2)` syntax initializes attributes one by one in declaration order (positional initialization).

```al
class Point {
  x = 0
  y = 0
}

p = Point(5, 3)
<: p.x  # 5
<: p.y  # 3
```

Partial positional initialization:
```al
class Contact {
  email = "default"
  phone = "000"
}

c = Contact("partial@test.com")
<: c.email  # "partial@test.com"
<: c.phone  # "000" (default kept)
```

Positional binding with inherited attributes: positional arguments bind in the order "inherited attributes first (in parent declaration order), own attributes after":

```al
class BasePoint {
  x = 0
  y = 0
}

class Point3D(BasePoint) {
  z = 0
}

p = Point3D(1, 2, 3)   # 1->x, 2->y (inherited), 3->z (own)
<: p.x  # 1
<: p.y  # 2
<: p.z  # 3

q = Point3D(9)          # partial positional: binds only x
<: q.y  # 0 (inherited default)
```

### 7.3 Class Aliases

Assigning a class to a variable creates an alias. Constructing an object through the alias follows exactly the same initialization flow as constructing through the original class.

```al
class Point {
  x = 0
  y = 0
}

alias = Point  # class alias
p = alias(5, 3)
<: p.x  # 5
<: p.y  # 3
```

Named initialization through an alias:
```al
class Contact {
  email = "default"
  phone = "000"
}

alias = Contact
c = alias(email="alias@test.com")
<: c.email  # "alias@test.com"
<: c.phone  # "000"
```

Partial positional initialization through an alias:
```al
alias = Contact
c = alias("seq@test.com")
<: c.email  # "seq@test.com"
<: c.phone  # "000"
```

### 7.4 Attribute Access

#### 7.4.1 Reading Attributes

```al
class Person {
  name = "unknown"
  age = 0
}

p = Person()
p.name = "Alice"
p.age = 25

<: p.name  # "Alice"
<: p.age   # 25
```

#### 7.4.2 Modifying Attributes

```al
class Counter {
  count = 0
}

c = Counter()
c.count = 100
<: c.count  # 100
```

#### 7.4.3 Nested Attributes

```al
class Inner {
  value = 0
}

class Outer {
  inner = Inner()
  count = 0
}

o = Outer()
o.inner.value = 100
<: o.inner.value  # 100
```

### 7.5 Class Methods

#### 7.5.1 Method Definition

A function defined inside a class is a method. A method may not share the class's name (compile error): object construction never goes through a method (see §7.2).

```al
class Calculator {
  result = 0

  function Add(x) {
    result = result + x
  }

  function Get() {
    return result
  }
}

calc = Calculator()
calc.Add(10)
calc.Add(20)
<: calc.Get()  # 30
```

#### 7.5.2 Methods with Return Values

```al
class Math {
  function Square(x) {
    return x * x
  }

  function Cube(x) {
    return x * x * x
  }
}

m = Math()
<: m.Square(5)  # 25
<: m.Cube(3)    # 27
```

#### 7.5.3 this / self Keywords

`this` or `self` references the current object instance.

```al
class Counter {
  count = 0

  function Increment() {
    this.count = this.count + 1
  }

  function Get() {
    return this.count
  }
}

c = Counter()
c.Increment()
c.Increment()
c.Increment()
<: c.Get()  # 3
```

The self keyword alias:

`self` is a lexical alias of `this`; the two are fully equivalent inside methods. The following example references the current object with `self`:

```al
class Value {
  val = 100

  function Double() {
    self.val = self.val * 2     # self instead of this
  }

  function Show() {
    return self.val             # using self
  }
}

v = Value()
v.Double()
<: v.Show()  # 200
```

#### 7.5.4 Methods with Parameters

```al
class Adder {
  base = 0

  function SetBase(b) {
    base = b
  }

  function AddToBase(n) {
    return base + n
  }
}

adder = Adder()
adder.SetBase(100)
<: adder.AddToBase(50)  # 150
```

#### 7.5.5 Methods Calling Other Methods

Inside a method, the `this.`/`self.` prefix is optional when calling other member methods or reading member variables. Both forms below are equivalent:

```al
class Processor {
  data = ""

  function Set(data) {
    this.data = data         # explicit this (prefix selects the class member)
  }

  function Transform() {
    return Prefix(data)      # implicit this (recommended; use the prefix only on name conflicts)
  }

  function Prefix(s) {
    return ">> " + s
  }
}

p = Processor()
p.Set("test")
<: p.Transform()  # ">> test"
```

#### 7.5.6 Nested Classes

A class may define nested classes inside its body. Nested classes can be instantiated directly in class methods.

```al
class Factory {
  class Product {
    id = 0
    name = ""
  }

  function CreateProducts() {
    p1 = Product()  # instantiate the nested class directly
    p2 = Product()
    p1.id = 1
    p2.id = 2
    return [p1, p2]
  }
}

f = Factory()
products = f.CreateProducts()
<: products[0].id  # 1
<: products[1].id  # 2
```

Multi-level nesting:
```al
class Level1 {
  l1 = 1

  class Level2 {
    l2 = 2

    class Level3 {
      l3 = 3
    }

    l3_obj = Level3()
  }

  l2_obj = Level2()
}

l1 = Level1()
<: l1.l2_obj.l3_obj.l3  # 3
```

Nested-class methods constructing the outer class:

Methods of a nested class may instantiate their outer class (including higher levels) under exactly the same initialization rules as at module level (§7.2.2, §7.2.3). When the outer class contains nested classes, named initialization binds correctly in declaration order (nested-class slots come after attributes):

```al
class Outer {
  x = 0
  y = 0

  class Helper {
    function Make(v) {
      return Outer(v, 2)  # construct the outer class from a nested-class method
    }
  }

  function GetHelper() {
    return Helper()  # instantiate the nested class from an outer method
  }
}

o = Outer().GetHelper().Make(1)
<: o.x  # 1
<: o.y  # 2

d = Outer(y=6)  # classes containing nested classes support named initialization too
<: d.y  # 6
```

Limitation: a "sibling" nested class defined later at the same level is not yet compiled, so an earlier nested class's methods cannot instantiate it; the compiler reports `class 'X' is still being compiled and cannot be instantiated yet`.

#### 7.5.7 Name Resolution Priority Inside Methods

Inside a class method, a bare name (a call like `method()` or a read like `attr`) resolves level by level with the following priority:

| Priority | Category | Description | Example |
|--------|------|------|------|
| 1 | **Built-in functions** | language built-ins: `type()`, `assert()`, `range()`, etc. | `type(42).name` returns `"int"` |
| 2 | **Class instantiation** | a class name known in the current scope constructs an object | `User()` creates a `User` instance |
| 3 | **Local functions/closures** | nested functions or closures defined inside the method | `function Helper() {}` |
| 4 | **Method table (implicit this)** | methods of the current class or its parents (including recursive self-calls) | `Add(x)` is equivalent to `this.Add(x)` |
| 5 | **Global functions** | functions defined at module level | `topLevelFunc()` |
| 6 | **Upvalue/scope-chain functions** | functions captured from enclosing function scopes | functions defined in outer functions |
| 7 | **Undefined** | none of the above — runtime error | `nonexistent()` → error |

> Note: priority #2 means that on seeing a `Name()` call the compiler first checks whether `Name` is a known class, and if so emits `Inst_NewObject`. Even when a function or method of the same name exists, the compiler still emits the NewObject instruction, and the call raises `TypeError: expected class slot for NewObject, got: function` at runtime. A class name is therefore strictly higher priority than a function or method, and the call never falls back to a function call.

> Note: recursive self-calls of non-class functions (e.g. `fibonacci(n-1)`) fall under the "global functions" priority; the compiler automatically generates a `CallDirect` fast path for such calls, avoiding the `LoadGlobal` + `DoCall` slot indirection.

Both `this.` and `self.` are optional when calling other methods or accessing attributes inside methods. `self` is a lexical alias of `this`; they are fully equivalent.

Comprehensive example:

```al
# global function (priority 5)
function Lookup() { return "global" }

# outer function (priority 6)
function Wrapper() {
    function Upval() { return "upvalue" }

    class Demo {
        data = "Demo"

        # class method (priority 4)
        function Lookup() { return "method" }
        function Upval() { return "method" }

        function Run() {
            # priority 1: built-in > method
            <: type(42)          # "int" (not "method")

            # priority 2: class instantiation > local function > method
            # if a Nested class of the same name exists, Nested() constructs
            # an object (the compiler emits NewObject) even when same-name
            # methods/local functions exist

            # priority 3: local function > method
            function Helper() { return "local" }
            <: Helper()          # "local" (local beats the class method)

            # priority 4: implicit this method call (recursive self-calls included)
            <: Lookup()          # "method" (implicit this.Lookup() beats the global Lookup)
            # Sum(n) { return Sum(n-1) + n }  method recursion

            # priority 5: global functions
            # if the method Lookup did not exist, the global Lookup() runs
            # recursive self-calls (fibonacci(n-1)) belong here and get the CallDirect optimization

            # priority 6: upvalue functions
            # Upval() -> "method" (methods beat functions captured from outer scopes)

            # priority 7: undefined -> runtime error
            # nonexistent() -> error
        }
    }
}
```

Relation to attribute access:

Class attributes (`data`) support the implicit `this.` prefix as well. Inside a method, reading or writing an attribute works in all three ways below:

```al
class Example {
  value = 0

  function SetV1(x) { this.value = x }    # explicit this.
  function SetV2(x) { value = x }          # implicit this. (attribute write)
  function GetV1() { return this.value }   # explicit this.
  function GetV2() { return value }        # implicit this. (attribute read)
}
```

#### 7.5.8 Intrinsic Shadowing and Method Name Collisions

Language built-ins (intrinsics, see §15.2) sit at the front of the global symbol pool and hold the highest resolution priority (§7.5.7 priority #1). The consequences are as follows:

- Class methods do not override built-ins: even if a method is named like a built-in (e.g. `format`), a bare call of that name inside a method resolves to the built-in, not the method table. Only an explicit `this.`/`self.` prefix calls the class method.
- Module-level assignments, `import` bindings, and module-level `for-in` element bindings do override built-ins: assigning to a built-in's name at module scope (e.g. `format = "x"`), importing a binding with a built-in's name, or a module-level `for x : [...]` whose element is named like a built-in (e.g. `for id : arr` with `id` a built-in name) makes that name point to the custom binding from the binding point on, so it no longer resolves to the built-in. The loop element keeps the last iterated value after the loop, like any loop variable.

```al
# example 1: class method named like the built-in format
class Demo {
  function format(x) {
    return "class-format:" + str(x)
  }

  function Bare() {
    return format("arg")       # resolves to the global format(x, spec) built-in -> ToString("arg") = "arg"
  }

  function Explicit() {
    return this.format("arg")  # explicit this. -> calls the class method -> "class-format:arg"
  }
}

d = Demo()
<: d.Bare()      # "arg" (built-in wins)
<: d.Explicit()  # "class-format:arg" (this. calls the class method)
```

```al
# example 2: module-level assignment overrides the built-in
format = "user-string"      # module-level assignment points format to a string module-wide
function GetFmt() {
  extern format
  return format             # "user-string", no longer the built-in
}
```

> Note: the standard library's `logging` module relies on exactly this rule: `_Handler.handle()` must call `this.format(record)` to reach its custom formatting. A bare `format(record)` would resolve to the §15.2 `format(x, spec)` built-in and store the `ToString()` of the whole `record` dict into `record["formatted"]`, which was the root cause of a past regression. Whenever a class method shares a name with a built-in, call it with the `this.`/`self.` prefix inside methods.

Attribute precedence for bare member reads and calls: the first row of the priority table (built-ins highest) only governs the resolution of a bare method-call name; when the callee name collides with a built-in, the call resolves to the built-in. Member reads and calls with a bare receiver (`obj.attr` where `obj` is a bare name), and bare attribute writes, are unaffected: if the enclosing class has an attribute or method of that name and no local binding in the current scope shadows it, the bare receiver always resolves to the instance member (equivalent to `this.attr`), so the attribute wins. This keeps the member reachable when an attribute name collides with a built-in (e.g. an attribute `input` versus the built-in `input(prompt)`).

The `builtin.<name>(...)` call form: after an attribute shadows a built-in, use the `builtin.` prefix to call the same-named built-in from within that class's methods: `builtin.input("prompt")`, `builtin.str(42)`, `builtin.len(s)`, etc. This form always resolves to the §15.2 built-in, equivalent to the bare call at module top level when the built-in is not shadowed. It works only while `builtin` is not a user-bound name (not assigned, imported, or declared as a class or alias). `builtin` supports only the call form (`builtin.name(args)`); it is not a namespace object you can refer to, and a bare `builtin.str` raises `NameError`. Built-ins do not accept keyword arguments (except `sorted`, see §15.2).

#### 7.5.9 Callable Values Held in Attributes

The method-call syntax `obj.attrFn(args)` / `this.attrFn(args)` directly invokes the callable stored in the attribute (a function value or closure) when no same-name method exists in the class. The call does not inject a receiver: arguments map one-to-one onto parameters, and defaults, keyword arguments, and closure upvalues behave exactly like a direct call. Both declared attributes (declared first, assigned later) and dynamic attributes (added at runtime) qualify.

Dispatch order (identical for positional and keyword calls):

1. Declared methods (including inherited): when the class method table contains the name, the method is called with `this` bound to the receiver
2. Callable attribute: when no method matches and the attribute holds a function value or closure, it is called directly without a receiver
3. Error: when neither is found the call raises `AttributeError`; an attribute that exists but is not callable (e.g. int/void) also raises `AttributeError`

```al
class Logger {
    _sink = void                 # declared attribute, assigned a closure later

    function Attach(fn) {
        this._sink = fn
        return void
    }

    function Emit(msg) {
        this._sink(msg)          # calls the closure in the attribute; msg maps one-to-one
        return void
    }
}

lines = []
lg = Logger()
lg.Attach(function(m) { lines.append(m) })
lg.Emit("hello")
<: lines        # ["hello"]
```

```al
class Host {
    function Run() {
        return this.op(a=1, b=2)     # keyword arguments go through the attribute call too
    }
}
h = Host()
h.op = function(a, b) { return a * 100 + b }
<: h.Run()                            # 102
```

> Note: there is no need to copy the attribute into a local variable before calling it: `this._sink(line)` and `fn = this._sink; fn(line)` are fully equivalent.

> Note: attribute calls do not inject `this`. If a bound-method form is genuinely needed (a callable whose first parameter is named `this`), the runtime passes `vars[0] = receiver`; ordinary closures/function values always map parameters starting at `vars[0]`.


### 7.6 Objects in Lists

```al
class Item {
  id = 0
  name = ""
}

items = [Item(), Item(), Item()]

items[0].id = 1
items[1].id = 2
items[2].id = 3

<: items[0].id  # 1
<: items[1].id  # 2
```

### 7.7 Objects as Function Arguments

```al
class Data {
  value = 0
}

function ProcessData(d) {
  return d.value * 10
}

data = Data()
data.value = 5
<: ProcessData(data)  # 50
```

### 7.8 Returning Objects from Functions

```al
class Result {
  status = ""
  code = 0
}

function MakeResult(s, c) {
  r = Result()
  r.status = s
  r.code = c
  return r
}

res = MakeResult("success", 200)
<: res.status  # "success"
<: res.code    # 200
```

### 7.9 Class Inheritance

Single inheritance, multiple inheritance, and method overriding are supported.

#### 7.9.1 Single Inheritance

```al
class Parent {
  base_val = 100

  function BaseMethod() {
    return this.base_val
  }
}

class Child(Parent) {
  extra_val = 50

  function Combined() {
    return this.base_val + this.extra_val
  }
}

c = Child()
<: c.base_val    # 100 (inherited from Parent)
<: c.extra_val   # 50 (Child's own)
<: c.BaseMethod()  # 100 (inherited method)
```

Attribute-initializer inheritance rules: when a subclass inherits attributes, their initializers come along regardless of the initializer's written form. Scalar literals (`100`, `"s"`, `false`), `void`, and list/dict/set literals (`[]`, `{}`, `[1, 2]`) all follow the same rule: when the subclass is instantiated, every inherited attribute without an explicitly provided value takes the parent-declared initializer as its default.

```al
class Container {
  items = []           # list-literal initializer
  mapping = {}         # dict-literal initializer
  payload = void       # void initializer
  base_val = 100       # scalar-literal initializer
}

class ChildContainer(Container) {}
c = ChildContainer()
<: len(c.items)        # 0
<: len(c.mapping)      # 0
<: c.payload == void   # true
<: c.base_val          # 100
```

Override precedence: when one attribute is declared in several places, the effective initializer is used, with priority from high to low:

1. Initializer call arguments: `Child(attr=value)` or positional arguments (§7.2.2/§7.2.3), applied last, highest priority
2. Subclass-body initializer: the same-name attribute re-declared in the subclass body (§7.9.5)
3. Parent-body initializer: the nearest declaration along the inheritance chain (§7.9.3 MRO)

Overridden initializers do not execute: each attribute is assigned exactly once at instantiation, using the effective initializer; a parent initializer overridden by the subclass is never evaluated only to be discarded.

An inherited attribute with no initializer at all (a bare attribute) must be provided explicitly in the initializer call, otherwise a compile error (see §7.2).

Cross-module inheritance (the parent defined in an imported module, see §13.1.12) follows the same initializer-inheritance rules; container/`void`/scalar initializers behave exactly as with same-module inheritance. A parent initializer that references code local to the parent module (a module-level call, constructing a class of the parent module) carries across modules and is evaluated with the parent module's semantics when the subclass is instantiated.

#### 7.9.2 Multiple Inheritance

```al
class A {
  a_val = 1
  function MethodA() { return this.a_val }
  function Common() { return "A" }
}

class B {
  b_val = 2
  function MethodB() { return this.b_val }
  function Common() { return "B" }
}

class C(A, B) {
  c_val = 3
  function Combined() {
    return this.a_val + this.b_val + this.c_val
  }
}

c = C()
<: c.a_val       # 1 (inherited from A)
<: c.b_val       # 2 (inherited from B)
<: c.c_val       # 3 (C's own)
<: c.Common()    # "A" (MRO: A before B)
<: c.Combined()  # 6
```

#### 7.9.3 MRO (Method Resolution Order)

Resolution uses depth-first search (DFS), walking the parent chain left to right:
- A same-name method on the left parent wins
- In `class C(A, B)`, if both A and B define `common()`, then `c.common()` runs A's version
- Diamond inheritance automatically avoids visiting an ancestor class twice

#### 7.9.4 Calling Parent Methods

Call a specific parent's method using the explicit parent name:

```al
class X {
  x_val = 10
  function GetX() { return this.x_val }
}

class Y {
  y_val = 20
  function GetY() { return this.y_val }
}

class Z(X, Y) {
  function CallParentX() {
    return X.GetX()  # calls X's method; this is passed implicitly
  }
  function CallParentY() {
    return Y.GetY()  # calls Y's method; this is passed implicitly
  }
}

z = Z()
<: z.CallParentX()  # 10
<: z.CallParentY()  # 20
```

Note: during a parent-method call, `this` still points at the current object, so `this.attr` inside the parent method reads the current instance's (possibly overridden) value.

#### 7.9.5 Attribute and Method Overriding

```al
class Base {
  base_val = 100

  function BaseMethod() { return this.base_val + 10 }
  function Compute() { return this.base_val * 2 }
}

class Derived(Base) {
  base_val = 200  # overrides the parent attribute

  function BaseMethod() { return this.base_val + 20 }  # overrides the parent method

  function CallExplicitParent() {
    return Base.BaseMethod()  # explicit parent call
  }
}

d = Derived()
<: d.base_val              # 200 (overridden value)
<: d.BaseMethod()         # 220 (Derived's override)
<: d.Compute()             # 400 (MRO finds Base.Compute)
<: d.CallExplicitParent()  # 210 (Base.BaseMethod reads this.base_val = 200)
```

#### 7.9.6 Nested Classes and Inheritance

Subclasses inherit the nested classes defined in their parents, and inherited methods can access the parent's nested classes.

```al
class BaseWithNested {
  base_val = 10

  class NestedInBase {
    nested_val = 20
  }

  function GetNested() {
    return NestedInBase()
  }
}

class DerivedFromBase(BaseWithNested) {
  derived_val = 30

  function Combined() {
    n = this.GetNested()  # inherited method, returns a parent nested-class instance
    return this.base_val + this.derived_val + n.nested_val
  }
}

d = DerivedFromBase()
<: d.GetNested().nested_val  # 20 (the parent's nested class)
<: d.Combined()               # 60 (10 + 30 + 20)
```

### 7.10 Private Attributes and Methods

Class attributes and methods starting with `_` (including `_` and `__`) are class-private, accessible only inside class methods:

```al
class Account {
  _balance = 0
  __id = 0

  function Deposit(amount) {
    # internal access: private attributes usable directly (no this prefix)
    _balance = _balance + amount
  }

  function SetId(val) {
    # internal access: or through this
    this.__id = val
  }

  function Get() {
    return _balance       # direct access to the private attribute
  }

  function GetId() {
    return this.__id      # private attribute via this
  }
}

acc = Account()
acc.Deposit(100)
acc.SetId(42)
<: acc.Get()              # 100 (indirect access via a public method)
<: acc.GetId()           # 42

# acc._balance            # error: cannot access the private member '_balance' from outside
# acc._balance = 50       # error: cannot assign the private member '_balance' from outside
# acc.__id                # error: cannot access the private member '__id' from outside
```

Rules:
- Class-level private: attributes and methods starting with `_` (including `__`) are accessible only inside class methods
- Inside a class method, `_attr` is accessible directly (no `this` prefix) or as `this._attr`
- Same-class instances: inside a method of a class, the private members of another instance of the same class are reachable (e.g. `other._balance`, for reading, assignment and method calls). "The same class" means the receiver's class chain contains the class the running method belongs to: a base-class method may reach the private members of a subclass instance, while a subclass method reaching a base-class instance is a runtime error that raises `AttributeError`
- Compile-time rule: a receiver spelled `this`/`self` (or the implicit bare name) is accepted. A receiver with no static type information (an unannotated variable, a call result, ...) is accepted too and the runtime check decides. A parameter annotated with a class that provably is neither the current class nor derived from it is a compile error
- `obj._attr` and `obj._method()` from outside every class (module top-level code, a function that belongs to no class) are compile errors; through reflection (`hasattr`, `getattr`, `dir`, ...) private members stay hidden from outside the class
- `_`-prefixed identifiers still follow the naming rules; they only carry access restrictions
- `__equals` is a conventional method name: once a class defines `__equals(other)`, `==` between its instances compares through it, see §4.2

### 7.11 Native Classes

A native class comes in two forms.

**A VM built-in native class** is registered by the VM at startup and is used like an ordinary class: instances are created with the `ClassName(args)` constructor syntax, their attributes can be read and assigned, and an instance can be assigned to a variable.

The currently built-in native class:

| Class | Attributes | Description |
|---|---|---|
| `Exception` | `message` | exception object, throwable via `throw Exception("msg")` |

```al
# construct a native class instance with the constructor syntax
e = Exception("error message")

# attribute access
<: e.message              # "error message"

# type check
<: type(e).name           # "Exception" (the concrete class name, including the root Exception; see §8.3.1)

# as a function argument
throw Exception("fail")
```

Limitations:
- Built-in native classes can only be defined and registered inside the VM; neither user code nor a native module can define a new built-in native class
- Ordinary classes inheriting a built-in native class are unsupported: the compiler rejects them at compile time with a guiding error (e.g. `class 'MyErr' cannot inherit native class 'Exception' (not supported yet)`), without a segfault or a runtime exception
- Built-in native class constructors accept positional and named arguments (e.g. `Exception(message="kw")`); unprovided attributes take their default or void

**An ordinary class with bound native code** is declared in ALang source. After the class is defined, a native module binds native methods or a native constructor to it (see §22.12). Instances are created with `ClassName(args)`, `type(x).name` is the declared class name, bound methods are inherited, and an ALang method of a derived class with the same name overrides a binding.

---

## 8. Exceptions and Errors

Errors in a running program are handled uniformly as catchable exception values: the language layer provides `try`/`catch`/`finally` and `throw`, runtime errors are classified by cause into built-in exception classes, and error output and exit codes follow one uniform format.

Error handling uses the `try`/`catch`/`finally`/`throw` keywords.

### 8.1 Exception Handling

#### 8.1.1 try/catch

Basic syntax (the catch variable is not parenthesized):

```al
# basic try/catch
try {
  risky_operation()
} catch e {
  <: e
}

# bare catch (no variable)
try {
  throw "error"
} catch {
  <: "caught"
}

# type-specific catch
try {
  throw "string error"
} catch e : str {
  <: "caught string"
} catch e : int {
  <: "caught int"
} catch e {
  <: "fallback"
}

# throwing arbitrary values
throw "message"
throw 404
throw %"invalid value: {x}"

# using the Exception native class
throw Exception("custom error")
throw Exception(%"invalid value: {x}")

# catching runtime errors (type mismatch, division by zero, etc.)
try {
  x = 10 / 0
} catch e {
  <: e
}
```

#### 8.1.2 try/finally

```al
# the finally block runs whether or not an exception occurred
try {
  x = risky()
} finally {
  <: "cleanup"
}

# try/catch/finally combination
try {
  throw "error"
} catch e {
  <: "handled"
} finally {
  <: "always runs"
}
```

#### 8.1.3 Rethrow with throw

A bare `throw` inside a catch block rethrows the current exception:

```al
try {
  try {
    throw "deep"
  } catch e {
    throw  # rethrow the current exception
  }
} catch e {
  <: "caught outer"
}
```

#### 8.1.4 The exception Type

All runtime errors (division by zero, type mismatch, undefined variables, etc.) can be caught. They throw the exception class assigned to them in the §8.3 taxonomy instead of calling `exit(EXIT_FAILURE)`.

With no matching catch handler, the error is printed (with the `^~~~` span marker) and the process exits.

##### The exception type (the exception object after catching RuntimeError)

When catching a `RuntimeError`, `catch e` binds `e` as an exception carrying full error metadata (`type(e).name` returns `"RuntimeError"`, see the §8.3 taxonomy):

```al
try {
  x = 10 / 0
} catch e {
  <: type(e).name            # "RuntimeError"

  # attribute access
  <: e.message               # error message string, e.g. "division by zero"
  <: e.filename              # source file name
  <: e.lineno                # line number (int)
  <: e.colStart              # column start (int)
  <: e.colLen                # column length (int)
  <: e.className             # exception class name (str), e.g. "RuntimeError"

  # default <: output format
  <: e                       # <filename:lineno:colno>: <ClassName>: <message>
}

# values thrown by the user keep their original type
try {
  throw "hello"
} catch e {
  <: type(e).name            # "str" (unchanged — what you throw is what you catch)
  <: e                       # "hello" (printed as the bare value)
}
```

##### The Exception native class

The native class `Exception` is built in; exception objects can be created directly through its constructor:

```al
e = Exception("something went wrong")
<: e                      # <filename:lineno:colno>: something went wrong
<: e.message              # "something went wrong"
<: type(e).name           # "Exception"
```

`Exception` objects can be thrown with `throw` and, once caught, expose their `.message`:

```al
try {
  throw Exception("custom error")
} catch e {
  <: e.message            # "custom error"
  <: type(e).name          # "Exception"
}
```

Every built-in exception class in the §8.3 hierarchy can also be constructed, and the constructor works the same way as the root class's: `RuntimeError`, `TimeoutError`, `ValueError`, `TypeError`, `FileNotFoundError`, `DnsError`, etc. For a constructed object, `type(e).name` and `e.className` give that subclass's name; a type-filtered catch (§8.1.5) matches through the MRO against the same hierarchy table, so the constructible types and the catchable types stay in sync. With no argument, `e.message` defaults to the class name:

```al
try {
  throw TimeoutError("deadline exceeded")
} catch e : TimeoutError {
  <: e.message             # "deadline exceeded"
}
e0 = ValueError()          # e0.message == "ValueError"
```

Behavior notes:
- `type(e).name`/`e.className` return the concrete exception class name: a constructed `Exception("msg")` returns `"Exception"`, a caught division-by-zero returns `"ZeroDivisionError"`, a general runtime error returns `"RuntimeError"`
- User-thrown values keep their original type (e.g. `throw "hello"` stays a `str`)
- `<: e` format: `<filename:lineno:colno>: <message>`, including source position
- exception values work as dict keys, compared by object pointer
- Exception objects are managed automatically by the GC

> Common mistake: the JS/Python-style `catch (e)`. ALang catch variables carry no parentheses, and writing them produces the guidance error `catch variables are written without parentheses: 'catch e {'`.

#### 8.1.5 Type-Filtered catch Semantics

The `catch e : Type` syntax supports type-filtered catching; multiple catch blocks match in declaration order and the first type match wins. `Type` may be:

- A value type name: `str`, `int`, `float`, `bool`, `list`, `dict`, `set`, `bytes`, `void`, `function`, `class`, `module`, `tensor`, `type`, `exception`, `coro`, `graph`, etc. (examples in §15.1)
- An exception class name: `Exception`, `Error`, `TypeError`, `ValueError`, `OSError`, `FileNotFoundError`, `PermissionError`, `TimeoutError`, `ConnectionError`, `DnsError`, `ProcessError`, `JSONDecodeError`, `RegexError`, `ArithmeticError`, `ZeroDivisionError`, `OverflowError`, `DomainError`, `ParseError`, `SystemExit`, `StopIteration`, `AssertionError`, `RuntimeError` (full hierarchy in §8.3)

Matching rules:

1. Multiple `catch` blocks match in declaration order; the first type match wins
2. A type match means `type(e)` is the declared class or one of its subclasses (walking up the MRO chain)
3. Unmatched exceptions propagate to the enclosing `try`
4. `catch e` (no type filter) catches everything, including non-Exception values like a user's `throw "string"`
5. A bare `throw` rethrows the current exception, preserving its type
6. The `finally` block always runs. A `return` inside `finally` overrides the in-flight return value and swallows the in-flight exception: if the try/catch already has an unhandled exception or the try returned normally, the finally return replaces it and the in-flight exception is swallowed. This is the documented default behavior (regression case `tests/exception/test_finally_edge_cases.al` case 5)

Examples:

```al
import fs

# case 1: layered catching of exception subclasses
try {
  content = fs.readFile("/nonexistent")
} catch e : FileNotFoundError {
  <: "file not found: " + e.path     # e.path is an extended attribute of OSError subclasses
} catch e : PermissionError {
  <: "permission denied"
} catch e : OSError {
  # catch-all for other OSError (IsADirectoryError/NotADirectoryError, etc.)
  <: "IO error: " + e.message + " (errno=" + str(e.errno) + ")"
}

# case 2: value-type filtering
try {
  throw "string error"
} catch e : str {
  <: "caught string: " + e           # "caught string: string error"
} catch e : int {
  <: "caught int"
}

# case 3: catch order matters
try {
  riskyOperation()
} catch e : FileNotFoundError {
  handleMissing(e)
} catch e : OSError {
  # must come after FileNotFoundError, which is an OSError subclass
  handleOtherIO(e)
} catch e : Error {
  # catch-all for module errors (non-VM errors)
  handleModuleError(e)
} catch e {
  # catch-all (including user-thrown strings/ints)
  handleAny(e)
}

# case 4: rethrow preserves the type
try {
  try {
    throw FileNotFoundError.internalThrow("/tmp/x")  # hypothetical internal throw
  } catch e : OSError {
    <: "outer logs first: " + e.message
    throw  # rethrow; the type is still FileNotFoundError
  }
} catch e : FileNotFoundError {
  <: "outer caught FileNotFoundError"
}
```

Note: every built-in exception class in the §8.3 hierarchy (`FileNotFoundError`, `TimeoutError`, `TypeError`, ...) can be constructed directly by user code: `throw TimeoutError("deadline exceeded")` is legal (see §8.1.4). Users may also throw arbitrary values with `throw Exception("msg")`, `throw "string"`, `throw 42`. Any exception class name can be used as a catch filter.

#### 8.1.6 String Representation of Exception Objects

The `<: e` output depends on the exception type:

| Exception type | Output format |
|---|---|
| A concrete-class exception instance (typed exceptions like `Error` subclasses, `ZeroDivisionError`, `NameError`) | `<filename:lineno:colno>: <ClassName>: <message>` |
| A root `Exception` instance | `<filename:lineno:colno>: <message>` (position prefix, no class segment) |
| User-thrown raw values (strings, ints, etc.) | `<string form of the value>` (bare value, no position prefix) |

An uncaught exception propagating to the top level is printed by the VM in typed form (`<filename:lineno:colno>: <ClassName>: <message>`, with the `^~~~` span marker) before exit; see §8.2.3 for exit codes.

The method form `e.toString()` shares the same stringification path as `str(e)`/`<: e`: VM-internal exceptions (bare exception slots) and user `Exception` instances both produce the full table form (with the position prefix), so calling `e.toString()` on any exception inside a catch handler is safe.

#### 8.1.7 The Call Stack of a Caught Exception

A caught exception carries its own ALang call stack. The stack is recorded when the exception first reaches a handler search, before any frame is popped, so the `e` bound by `catch e` already holds the complete chain from the throw point.

`e.stack` returns the frame list, innermost frame first. Each frame is a dict with three keys:

| Key | Type | Description |
|---|---|---|
| `codeName` | `str` | the frame's function name; module-level frames render as `"<main>"` |
| `filename` | `str` | the frame's source file path |
| `lineno` | `int` | the line the frame is executing |

At most 32 frames are recorded; anything beyond is not kept, and the `e.traceback()` rendering notes the dropped remainder at the end.

`e.traceback()` returns the call stack as a string in the same format as the call-chain part of the uncaught-exception report (`  at <function> (<file>:<line>)`, innermost first). An empty string means no chain was recorded. The builtin `traceback(e)` returns the same string as `e.traceback()`.

Recording rules:

- Errors raised by the VM (division by zero, type mismatches, ...) and errors raised by native modules both record the call stack.
- An exception instance thrown with `throw Exception(...)` records the call stack as it propagates out of the throw point; the frames are the throw site's.
- A bare `throw` rethrow keeps the stack recorded the first time; the rethrow site's frames are not appended.
- When a coroutine or generator body ends with an uncaught exception, the fault is re-raised at the observation point (`.result`, `.wait()`, `next()`); `e.stack` then records the frames of the failed body, not the observation site.
- A raw thrown value (`throw "str"`) passes through unchanged per §8.1.4 and carries no attributes. The coroutine that caught it keeps a call chain for the raw-value exception it caught most recently; inside that coroutine, `traceback(e)` returns the chain when `e` equals that exception's value, and an empty string otherwise. The chain is kept until the coroutine catches the next raw-value exception, so a call at any later point works: an error boundary can record the exception value first and log it later. Strings, objects, and containers compare by object identity (the same literal text is one object); `int`, `float`, and `bool` compare by value. The chain lives on the coroutine, so it still resolves after the coroutine is scheduled onto a different thread.
- An exception raised inside a compiled JIT trace records the same frames as the interpreter: the trace exits and the throw happens on the interpreter path.

`AL_STACKTRACE=0` (§8.2.1) only turns off the call-chain part of the uncaught report; it does not affect `e.stack` or `traceback(e)`.

`dir(e)` returns the exception's available attribute names (the base attributes of §8.3.3, `stack`, plus the typed extension attribute names the exception carries); `hasattr(e, name)` and `getattr(e, name[, default])` read the same surface.

### 8.2 Error Message Format

### 8.2.1 Error Output Format

Compile-time errors (lex/parse/compile) and runtime errors share one format:

```
<filename>:<line>:<col+1>: <message>
    <source line>
    ^~~~   (caret + (colLen-1) tildes marking the error position and span)
```

Example:
```
test.al:3:5: AssertionError: assertion failed, got false
    assert(x > 10)
    ^~~~~~~~~~~~~~~~~
```

- Typed output of runtime exceptions: an uncaught runtime exception is reported by the VM top level as `<TypeName>: <message>` (`TypeName` is the exception class name, see §8.3.5; the root `Exception` class and user-thrown plain values omit the type prefix). The exception object itself (`.message`/`str(e)`) carries no prefix
- Compile-time diagnostics (lex/parse/compile errors) are printed by `ReportError` as plain text (no type prefix)
- Output stream: error messages go to **stderr** by default, keeping program data (stdout) separate; this matches mainstream runtimes (Python/Node.js/Go/Deno/javac all print diagnostics to stderr). `--stdout-diagnostics` is a transitional compatibility flag that redirects diagnostics to stdout so existing pipelines keep working; stderr is unbuffered and the VM writes program output raw, so with `2>&1` the merged-stream order is the actual output order
- Source position: the `filename:line:col` triple, col starting at 1 (internally 0-based + 1 for display)
- Span marker: `^` points at the start column; `~~~` covers `colLen - 1` characters (single-character errors have only `^`)
- Error-code prefix: the first line of each diagnostic starts with a stage code prefix: `[AL1001]` (lex/parse), `[AL2001]` (compile semantics), `[AL3001]` (runtime). The prefix sits before `filename`, so the `filename:line:col: <class>: <message>` shape is unchanged; the `als --check` JSON carries the same code (without brackets) in its `code` field
- Call stack trace: after an uncaught exception's error report, the full ALang call chain is appended (one `  at <function> (<file>:<line>)` line per frame, innermost first; the module-level frame shows as `<main>`; capped at 32 frames, with a truncation counter beyond that). The trace is on by default; setting `AL_STACKTRACE=0` (or `off`/`false`) falls back to the single-frame report that shows only the throw point (§19.7)
- Cached modules: modules loaded from `.alc` show `<cached>` as the filename, without source line or span

Warnings (non-fatal diagnostics) share the same layout, with an extra `warning:` prefix on the first line; compilation continues and the exit code is unaffected:

```
<filename>:<line>:<col+1>: warning: <message>
    <source line>
    ^~~~
```

- Setting the environment variable `AL_WARN_SUPPRESS` to a non-empty value other than `"0"` silences all compile-time warnings (runtime errors are unaffected)

### 8.2.2 Error Categories

| Category | Stage | Catchable |
|------|----------|--------|
| Lexical errors | Lexer | no (compilation exits) |
| Syntax errors | Parser | no |
| Compile errors | Compiler | no |
| Runtime exceptions (typed, see §8.3) | VM execution | ✓ caught by `try/catch` |
| Warnings (`warning:` prefix, see §8.2.1; silenced by `AL_WARN_SUPPRESS=1`) | Compiler etc. | — (no exit, exit code unaffected) |

### 8.2.3 Exit Codes

- Success: exit code 0
- Uncaught runtime error: exit code `EXIT_FAILURE` (1)
- The `exit(code)` built-in exits with the given code
- `assert` failure: `EXIT_FAILURE`

### 8.2.4 Catching Runtime Errors

Runtime errors (division by zero, type mismatch, undefined variables, etc.) can be caught with `try/catch`:

```al
try {
    x = 10 / 0
} catch e {
    <: e.message     # "division by zero"
    <: e.filename    # source file path
    <: e.lineno      # line number
    <: e.colStart    # column start
    <: e.colLen      # column length
}
```

`Exception` native class instances expose `.message`, `.filename`, `.lineno`, `.colStart`, and `.colLen` (see §8.3.3).

---

### 8.3 Built-in Exception Catalog

### 8.3.1 The Exception Taxonomy

The ALang exception system takes `Exception` as the top-level base class (the root of all exceptions) and groups errors by their cause: name resolution failures, type mismatches, invalid values, lookup failures, missing attributes, arithmetic errors, and module loading failures each form their own class, so that `catch e : SpecificType` can filter meaningfully. The full hierarchy:

```
Exception                       # top-level base class (root of all exceptions)
├── ArithmeticError             # arithmetic errors
│   ├── ZeroDivisionError      # division/modulo by zero
│   ├── OverflowError           # numeric overflow
│   ├── DomainError             # math domain errors (e.g. sqrt(-1))
│   └── FloatingPointError      # [reserved] floating-point errors
├── NameError                   # name resolution failure (undefined symbol, use-before-init)
├── LookupError                 # common parent of lookup failures
│   ├── IndexError              # sequence index out of range, empty-container pop/first/last
│   └── KeyError                # mapping key not found
├── AttributeError              # attribute/method lookup failure (incl. snake_case rejection)
├── RuntimeError                # other runtime errors (coroutine stalls, VM internal invariants)
│   ├── NotImplementedError    # [reserved] a reserved language feature was reached
│   ├── RecursionError          # [reserved] managed recursion depth exceeded
│   ├── CancelledError          # coroutine cancel injection (c.cancel() / coScope fail-fast; see §14.2.3)
│   └── ChannelClosedError      # send/recv after channel close (see §14.12)
├── MemoryError                 # [reserved] GC heap allocation failure
├── KeyboardInterrupt           # [reserved] SIGINT / Ctrl+C interruption
├── ImportError                 # module resolution/loading failure (native or bytecode module)
├── EOFError                    # read-API EOF (typed-slot reads after feedInput(void) closes the stream; see §8.3.5.14)
├── SystemExit                  # sys.exit() / exit() (replaces std::exit)
├── StopIteration               # iterator exhausted (next() past the end)
└── Error                       # standard error intermediate root (native module function errors)
    ├── AssertionError         # assert failure
    ├── CapabilityError        # capability-gate denial (execution governance; see §20)
    ├── BudgetExceededError    # resource budget exhausted (execution governance; see §20)
    ├── TypeError              # argument type or count mismatch
    ├── ValueError             # invalid argument value (e.g. mode="q", negative size)
    │   └── UnicodeError      # [reserved] UTF-8 codec specialization
    ├── OSError                # OS/IO errors (uniformly covering fs/socket/http/pty/os modules)
    │   ├── FileNotFoundError  # path not found (ENOENT)
    │   ├── PermissionError      # permission denied (EACCES)
    │   ├── FileExistsError      # file already exists (EEXIST)
    │   ├── IsADirectoryError     # expected a file but the path is a directory (EISDIR)
    │   ├── NotADirectoryError    # expected a directory but the path is a file (ENOTDIR)
    │   ├── TimeoutError          # operation/wait timeout (coroutine .wait timeouts and socket/http module timeouts)
    │   ├── ConnectionError       # network connection error
    │   │   ├── ConnectionRefusedError  # connection refused (ECONNREFUSED)
    │   │   ├── VerifyError             # TLS certificate verification failure (http)
    │   │   ├── ConnectionResetError    # connection reset (ECONNRESET)
    │   │   └── BrokenPipeError           # broken pipe (EPIPE)
    │   ├── DnsError              # DNS resolution failure
    │   └── ProcessError         # child-process execution error
    └── ParseError
        ├── JSONDecodeError      # JSON parse error
        ├── RegexError           # regex compile/match error
        └── SyntaxError          # [reserved] for when compile errors become exceptions
```

Reserved classes (FloatingPointError/RecursionError/MemoryError/KeyboardInterrupt/SyntaxError/UnicodeError) are defined and participate in inheritance-chain matching, so `catch e : <reserved>` is legal syntax. Apart from `MemoryError` (`std::bad_alloc` is converted to this class at the VM boundary and rendered as a fatal error, not catchable via try/catch, see §8.3.5.14), the language surface currently has no throw sites for them; they are reserved for future semantics (compile errors becoming exceptions, SIGINT conversion, float error specialization, etc.). `EOFError` has moved from reserved to active: after the read-API EOF rework, the typed-slot read `>:x` raises it when the input stream closes (`feedInput(void)` or redirected-file EOF; see §15.2 built-in I/O functions). `UnicodeError` is a `ValueError` subclass, `SyntaxError` is a `ParseError` subclass, `FloatingPointError` is an `ArithmeticError` subclass, and `RecursionError` is a `RuntimeError` subclass, and all of them keep existing catch behavior compatible. `NotImplementedError` shares the reserved naming but already has one wired runtime throw site (slice assignment; compile time rejects it first).

Inheritance relations: every exception subclass's `type().name` returns its own class name (e.g. `ZeroDivisionError`, `RuntimeError`); the `Exception` base class returns `"Exception"`. `catch e : Type` matches along the inheritance chain: catching `LookupError` also catches `IndexError` and `KeyError`; catching `ArithmeticError` also catches `ZeroDivisionError`, `OverflowError`, and `DomainError`; catching `Exception` catches everything (including `SystemExit`/`StopIteration`).

### 8.3.2 Exception Construction Rules

Every exception class in the catalog can be constructed and thrown directly by user code. `Exception`, the runtime errors classified by cause (`RuntimeError`/`NameError`/`IndexError`/`KeyError`/`AttributeError`/`TypeError`/`ValueError`), `ImportError`, the arithmetic family (`ArithmeticError`/`ZeroDivisionError`/`OverflowError`/`DomainError`), `SystemExit`, `StopIteration`, `Error` and all its subclasses (the `OSError` hierarchy, `TimeoutError`, `JSONDecodeError`, `RegexError`, etc.), and the reserved classes are all registered as constructible native classes:

```al
try {
  throw TypeError("bad input")     # legal: construct and throw any catalog exception class
} catch e : TypeError {
  <: e.message                     # "bad input"
}
```

- Arbitrary values: `throw "string"`, `throw 42`, `throw %"..."` keep their original type
- These classes are still normally thrown by the VM/module runtime (see the §8.3.5 trigger table); user construction just opens the same construction channel and does not change the inheritance matching rules
- The `std::bad_alloc` conversion path of `MemoryError` is not catchable via try/catch (see §8.3.5.14), but an explicitly constructed `throw MemoryError("...")` object is catchable

Any exception class name can be used as a catch filter (`catch e : FileNotFoundError`). See §8.1.5 for the type-filtered catch semantics.

### 8.3.3 Exception Attributes

All exceptions inherit from `Exception` and carry these base attributes:

| Attribute | Type | Description |
|------|------|------|
| `.message` | `str` | error message (always present) |
| `.filename` | `str` | source file path of the throw site |
| `.lineno` | `int` | line number |
| `.colStart` | `int` | column start offset |
| `.colLen` | `int` | column length |
| `.stack` | `list[dict]` | the ALang call chain recorded when the exception was caught, one dict per frame with `codeName`, `filename`, `lineno` (see §8.1.7); an empty list when none was recorded |

Extended attributes per subclass:

| Class | Attribute | Type | Description |
|---|---|---|---|
| `OSError` | `.errno` | `int` | POSIX errno integer (e.g. ENOENT=2, EACCES=13) |
| `OSError` | `.strerror` | `str` | [reserved] system error message (e.g. "No such file or directory"); the current implementation does not provide it |
| `OSError` | `.path` | `str` | the associated path (filesystem errors) |
| `ValueError` (fs text decoding) | `.position` | `int` | byte offset of the invalid UTF-8 (delivered when fs text reads fail strict validation, see §16.7) |
| `TimeoutError` | `.timeoutSec` | `float` | configured timeout seconds |
| `ConnectionError` | `.peerHost` | `str` | remote host name or IP |
| `ConnectionError` | `.peerPort` | `int` | remote port |
| `ProcessError` | `.exitCode` | `int` | child exit code (0 on success) |
| `ProcessError` | `.cmd` | `str` | the command string that triggered the error |
| `ProcessError` | `.signal` | `int` | [reserved] signal number when the child dies from a signal; the current implementation does not provide it (only `.exitCode`/`.cmd`) |
| `JSONDecodeError` | `.position` | `int` | parse failure position (codepoint index; `.line`/`.col` also count codepoints) |
| `JSONDecodeError` | `.line` | `int` | line number (starting at 1) |
| `JSONDecodeError` | `.col` | `int` | column number (starting at 1) |
| `JSONDecodeError` | `.doc` | `str` | the original JSON text |
| `RegexError` | `.position` | `int` | error position within the pattern (codepoint index; `-1` for runtime substitution errors) |
| `RegexError` | `.pattern` | `str` | the failing regex pattern |
| `RegexError` | `.errorCode` | `int` | regex-engine error code |
| `SystemExit` | `.code` | `int` | exit code |

### 8.3.4 throw Syntax

`throw` can throw any value:

```al
throw "error message"           # throw a string
throw 42                        # throw an integer
throw %"invalid value: {x}"     # throw a formatted string
throw Exception("file error")   # throw an Exception native class instance
throw                           # bare throw: rethrow the current exception inside a catch, preserving the type
```

User-thrown values keep their original type and are bound to the `catch` variable. `Exception` instances carry `.message` etc.; values of other types have no such attributes.

### 8.3.5 Trigger Scenarios per Exception Class

#### 8.3.5.1 RuntimeError (other runtime errors)

Runtime errors that fit no more specific class throw `RuntimeError`, which is catchable via `try/catch`. Common messages (non-exhaustive):

Coroutines:
- `unhandled exception in coroutine: <msg>` — an uncaught exception inside a coroutine (prefixed with a source marker; the original exception class name is preserved)
- `coroutine stalled on I/O - no event loop available` — all coroutines blocked with no event loop

VM internal invariants (correct programs never reach these):
- `stack too small for binary <op>` / `stack is empty for <inst>` / `not enough slots for <inst>` — the operand stack shape was corrupted
- `internal VM error: <details>` — internal consistency check failed
- `invalid iterator in for-in loop` and other handle/table validation failures

> Historical note: early versions folded undefined symbols, out-of-range subscripts, missing keys, missing attributes, and operand type mismatches all into `RuntimeError`; the current version splits them by cause into separate classes: `NameError` (under `Exception`), `IndexError`/`KeyError` (under `LookupError`), `AttributeError`, and `TypeError` (under `Error`) (see §8.3.5.10-§8.3.5.13 and the §8.3.1 hierarchy). These new classes no longer route through `RuntimeError`: an existing `catch e : RuntimeError` will not catch them, so migrate to the specific new names or use `catch e : Exception`.

#### 8.3.5.2 SystemExit

Thrown by `sys.exit(code)` or `exit(code)`. When uncaught, it terminates the process with exit code `code`. It can be caught so the program can clean up first:

```al
import sys

function Cleanup() {
  # release resources
  closeHandles()
}

try {
  doWork()
  sys.exit(0)
} catch e : SystemExit {
  Cleanup()
  throw  # rethrow to propagate the exit code
}
```

> Conditional behavior under execution governance (§20): in gated mode
> (`--permission`) `exit()` is the host's way to terminate the run, and the
> thrown `SystemExit` **bypasses all catch blocks** (finally blocks still run);
> the uncaught path is unchanged and the exit-code `code` contract is
> preserved. Ungated runs catch it as shown above.

#### 8.3.5.3 StopIteration

Thrown by `next(it)` when the iterator is exhausted. The `for x : iterable` loop catches it internally to terminate.

#### 8.3.5.4 AssertionError

Thrown by `assert(cond, msg=void)` when `cond` is falsy. With no `msg`, the default message `"assertion failed, got <value>"` is used.

#### 8.3.5.5 TypeError

Thrown on argument or operand type mismatches. All native module functions and built-ins throw it on type errors; binary/unary operand type incompatibility (e.g. `1 - "x"`) and conditions whose type cannot be converted (`if 42 {}`) also throw `TypeError`. Examples:

```al
fs.readFile(42)            # TypeError (path must be str)
fs.open("/tmp/x", "q")     # ValueError (invalid mode, not TypeError)
math.sqrt("hello")        # TypeError (the argument must be a num)
r = 1 - "x"               # TypeError (incompatible binary operand types)
```

#### 8.3.5.6 ValueError

Invalid argument value with a correct type. Examples:

```al
fs.open("/tmp/x", "q")       # ValueError (invalid mode)
math.sqrt(-1)                # DomainError (an ArithmeticError subclass)
array.arange(0, 10, 0)       # ValueError (step cannot be 0)
range(0, 10, 0)              # ValueError (step cannot be 0)
int("abc")                   # ValueError (cannot convert to int)
```

#### 8.3.5.7 The ArithmeticError Hierarchy

`ArithmeticError` inherits directly from `Exception`, covering arithmetic errors. Division/modulo by zero raises `ZeroDivisionError` in VM binary operations; the other subclasses are triggered by the `math` module.

| Subclass | Trigger |
|---|---|
| `ZeroDivisionError` | int/float division or modulo by zero (thrown directly by the VM binary ops `InstBinaryDiv`/`InstBinaryMod`) |
| `OverflowError` | `math.pow` overflow, numeric conversion overflow |
| `DomainError` | math domain errors (`math.sqrt(-1)`, `math.log(-1)`, `math.asin(2)`, etc.) |
| `FloatingPointError` | [reserved] float error specialization |

Inheritance: `Exception -> ArithmeticError -> ZeroDivisionError`. `type(e).name` returns the subclass's own name (e.g. `"ZeroDivisionError"`).

#### 8.3.5.8 The OSError Hierarchy

`OSError` uniformly covers filesystem, network, OS, and child-process errors. All subclasses carry `.errno` as a POSIX errno integer.

| Subclass | errno | Trigger |
|---|---|---|
| `FileNotFoundError` | ENOENT | path not found |
| `PermissionError` | EACCES | permission denied |
| `FileExistsError` | EEXIST | file already exists on `fs.open(path, "x")` |
| `IsADirectoryError` | EISDIR | expected a file but the path is a directory (e.g. `fs.removeFile(dir)`) |
| `NotADirectoryError` | ENOTDIR | expected a directory but the path is a file (e.g. `fs.listDir(file)`) |
| `TimeoutError` | ETIMEDOUT | operation timeout (timeout parameters of fs/socket/http/pty) |
| `ConnectionRefusedError` | ECONNREFUSED | remote refused the connection |
| `VerifyError` | — | TLS certificate verification failure (http module; carries `.peerHost`/`.peerPort`) |
| `ConnectionResetError` | ECONNRESET | connection reset by the peer |
| `BrokenPipeError` | EPIPE | writing to a closed pipe/connection |
| `DnsError` | — | DNS resolution failure (no errno) |
| `ProcessError` | — | child process exited non-zero (`.exitCode` carries the code) |

#### 8.3.5.9 The ParseError Hierarchy

| Subclass | Trigger |
|---|---|
| `JSONDecodeError` | `json.parse(text)` parse failure |
| `RegexError` | `re.compile(pattern)` compile failure |

#### 8.3.5.10 NameError (name resolution failure)

| Message | Trigger |
|---|---|
| `not defined symbol: '<name>'.` | reference to an undefined identifier (runtime symbol load failure; the message ends with a period) |
| `undefined module symbol '<name>'` | reference to a symbol missing from a module namespace |
| `variable '<name>' used before initialization.` | a declaration-only variable (`a : int`) used before assignment |
| `free variable '<name>'` | closure free-variable resolution failure |

#### 8.3.5.11 LookupError / IndexError / KeyError (lookup failures)

| Message | Class | Trigger |
|---|---|---|
| `list index out of bounds: <i>` | `IndexError` | list subscript out of range |
| `list.pop() index out of bounds: <i>` | `IndexError` | `.pop(i)` index out of range |
| `list.pop() on empty list` / `list.first()/.last() on empty list` | `IndexError` | positional access on an empty list |
| `min()/max() argument is an empty sequence` | `ValueError` | `min()`, `max()`, `.min()`, or `.max()` on an empty list |
| `set.pop() on empty set` | `IndexError` | pop on an empty set |
| `string index out of bounds: <i>` / `bytes index out of bounds: <i>` | `IndexError` | string/bytes subscript out of range |
| `str.char()/.byte() index out of bounds: <i>` | `IndexError` | char/byte access out of range |
| `dict key not found: <k>` | `KeyError` | dict key missing with no default |
| `dict.pop() key not found: <k>` | `KeyError` | `.pop(key)` with a missing key |

#### 8.3.5.12 AttributeError (attribute/method lookup failure)

| Message | Trigger |
|---|---|
| `class '<class>' has no attribute '<name>'` | the object has no such attribute (the message names the receiver's class) |
| `class '<name>' has no method '<method>'` | the class has no such method |
| `unknown string/list/dict/set/bytes method '<name>'` | the built-in type has no such method |
| `'<snake_case>' is incorrect, use '<camelCase>'` | a snake_case method name was rejected |
| `'<name>' is a property, not a method` | calling an attribute with parentheses |
| `cannot access private member '<name>'` | accessing a `_`-prefixed private member |
| `type descriptor has no attribute '<name>'` | the `type()` descriptor has no such attribute |

#### 8.3.5.13 ImportError (module resolution/loading failure)

| Message | Trigger |
|---|---|
| `module '<name>' not found` | runtime module resolution failure |
| `failed to load pre-compiled .alc module '<name>'` | bytecode module load failure |
| `native module '<name>' <lib> missing LangModuleInit entry point` | the native library lacks the module entry point |
| `native module '<name>' init failed with code: <n>` | native module initialization failed |
| `module '<name>' resolved to native library '<lib>' but was imported as bytecode module` | cache/library form mismatch (suggests rebuilding the .alc) |

#### 8.3.5.14 Reserved Classes

The classes below are defined and participate in inheritance-chain matching. Apart from `NotImplementedError` (a VM runtime throw site is wired: slice assignment, but compile time rejects it first, so the language surface cannot reach it yet) and `MemoryError` (the `std::bad_alloc` conversion is wired: the failure is rendered as a fatal error and cannot be caught), the language surface currently has no throw sites for them; they are reserved for future semantics:

| Class | Inherits from | Reserved trigger |
|---|---|---|
| `NotImplementedError` | `RuntimeError` | a reserved language feature was reached (the slice-assignment VM throw site is wired) |
| `RecursionError` | `RuntimeError` | managed recursion depth exceeded; recursion overflow currently throws `RuntimeError` (the VM depth counter exists, see §19.7), and the class name is reserved for a future specialization |
| `FloatingPointError` | `ArithmeticError` | float error specialization (arithmetic errors currently map to `OverflowError`/`DomainError`) |
| `MemoryError` | `Exception` | wired: GC heap allocation failure (`std::bad_alloc` converts to this class at the VM boundary; rendered as a fatal error, uncatchable via try/catch) |
| `KeyboardInterrupt` | `Exception` | SIGINT / Ctrl+C conversion (in raw mode Ctrl+C is still handled as input) |
| `EOFError` | `Exception` | wired: the typed-slot read `>:x` raises it when the input stream closes (`feedInput(void)` or redirected-file EOF) |
| `SyntaxError` | `ParseError` | for when compile errors become exceptions (compile errors currently go through diagnostics) |
| `UnicodeError` | `ValueError` | UTF-8 codec error specialization (currently throws `ValueError`) |

#### 8.3.5.15 CapabilityError / BudgetExceededError (Execution Governance)

Two exception classes introduced by the execution governance (§20), both under `Error` and catchable via `try/catch`:

| Class | Inherits from | Trigger | Extension attributes |
|---|---|---|---|
| `CapabilityError` | `Error` | the capability gate denied a side-effecting operation (fs/net/env/spawn/eval/native.load/signal/terminal; see §20.3–§20.6) | `.capability` (the capability name, e.g. `"fs.write"`), `.resource` (the path/host/variable/module) |
| `BudgetExceededError` | `Error` | a soft wall-clock budget ran out (`--timeout-ms`, see §20.7) | `.kind` (the budget kind, currently `"time"`) |

Agent hosts can catch these by class and degrade gracefully (clean up and exit) instead of letting the process die as an uncaught error.

### 8.3.6 catch Type-Filter Syntax

See §8.1.5 for the full type-filtered catch semantics. Key points:

- `catch e : Type` catches only exceptions where `type(e)` is `Type` or a subclass
- Multiple catch blocks match in declaration order
- `catch e` (no type) catches everything
- Bare `throw` rethrows the current exception

### 8.3.7 The Exception Native Class

`Exception` is the only user-constructible built-in native exception class, thrown via `throw Exception("msg")`:

```al
try {
    throw Exception("custom error")
} catch e {
    assert(type(e).name == "Exception")
    assert(e.message == "custom error")
    assert(e.filename != "")     # source file path
    assert(e.lineno > 0)         # line number
}
```

The `Exception("msg")` constructor takes one string argument as the message. Instance attributes:

| Attribute | Type | Description |
|------|------|------|
| `.message` | str | error message |
| `.filename` | str | source file path |
| `.lineno` | int | line number |
| `.colStart` | int | column start |
| `.colLen` | int | column length |

### 8.3.8 No Matching catch Handler

When no `try/catch` catches an exception, the VM prints the error (with the `^~~~` span marker) and exits. See §8.2 for the error message format.

An uncaught `SystemExit` prints no span marker; the process simply exits with the code.

---

**Part 2 · Program Organization**

---

## 9. Lists

A list is an ordered, mutable container that supports reading and writing by subscript, slicing, and method chaining, and it is the most-used data structure in ALang.

Square brackets `[ ]` define lists and subscript access. Parentheses `( )` are used for expression grouping and function calls.

### 9.1 List Creation

#### 9.1.1 Basic Lists

```al
int_arr = [1, 2, 3, 4, 5]
<: int_arr.len  # 5
```

#### 9.1.2 Empty List

```al
empty = []
<: empty.len  # 0
```

#### 9.1.3 Single-Element List

```al
single = [42]
<: single.len  # 1
```

Note: `[42]` is a single-element list, and `(42)` is expression grouping (the value 42).

#### 9.1.4 Variable Elements

```al
a = 10
b = 20
var_arr = [a, b, a + b]
<: var_arr[2]  # 30
```

#### 9.1.5 Expression Elements

```al
expr_arr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
<: expr_arr[0]  # 2
<: expr_arr[1]  # 4
```

#### 9.1.6 Large Lists

```al
large = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
<: large.len  # 20
```

#### 9.1.7 Mixed-Type Lists

```al
mixed = [1, 2.5, "text", true, [1, 2]]
```

#### 9.1.8 Nested Lists

```al
nested = [[1, 2], [3, 4]]
<: nested[0][0]  # 1
<: nested[1][1]  # 4
```

### 9.2 List Access

#### 9.2.1 Subscript Access (0-based)

Indices are 0-based, and negative indices are supported: `-1` refers to the last element.

```al
arr = [10, 20, 30, 40, 50]
<: arr[0]   # 10
<: arr[2]   # 30
<: arr[4]   # 50
<: arr[-1]  # 50
<: arr[-2]  # 40
```

#### 9.2.2 The .len Property

```al
arr = [1, 2, 3, 4, 5]
<: arr.len  # 5
```

#### 9.2.3 Index Traversal

```al
arr = [1, 2, 3, 4, 5]
i = 0
while i < arr.len {
  <: arr[i]
  i = i + 1
}
```

#### 9.2.4 Reverse Traversal

```al
arr = [1, 2, 3, 4, 5]
i = arr.len - 1
while i >= 0 {
  <: arr[i]
  i = i - 1
}
```

#### 9.2.5 Comparing List Elements

```al
arr = [5, 10, 15]
if arr[0] < arr[1] && arr[1] < arr[2] {
  <: "ordered"
}
```

### 9.3 List Iteration

#### 9.3.1 for-in Iteration

```al
arr = [10, 20, 30, 40, 50]
for x : arr {
  <: %"x = {x}"
}
```

#### 9.3.2 Accumulating a Sum

```al
nums = [1, 2, 3, 4, 5]
sum = 0
for n : nums {
  sum = sum + n
}
<: sum  # 15
```

#### 9.3.3 Finding an Element

```al
arr = [5, 10, 15, 20, 25]
target = 15
found = false

for x : arr {
  if x == target {
    found = true
    <: %"found {target}"
  }
}
```

#### 9.3.4 Nested Iteration

```al
matrix = [[1, 2], [3, 4]]
total = 0

for row : matrix {
  for val : row {
    total = total + val
  }
}
<: total  # 10
```

#### 9.3.5 Iteration with break

```al
arr = [1, 2, 3, 4, 5]
sum = 0

for x : arr {
  if x == 3 {
    break
  }
  sum = sum + x
}
<: sum  # 3 (1+2)
```

#### 9.3.6 Iteration with skip

```al
arr = [1, 2, 3, 4, 5]
count = 0

for x : arr {
  if x == 3 {
    continue
  }
  count = count + 1
}
<: count  # 4
```

### 9.4 List Assignment

```al
arr = [1, 2, 3, 4, 5]
arr[0] = 10
arr[2] = 30
<: arr[0]  # 10
<: arr[2]  # 30
```

Subscript writes follow the same boundary rules as subscript reads:

- A negative-index write behaves the same as the corresponding read (`arr[-1] = x` writes the last element). An out-of-range negative-index write raises `IndexError` and is never silently clamped to element 0
- A positive index beyond the current length grows the list automatically, padding the gap with `0` (int). Both storage modes behave the same way, so `<invalid>` or void slots never appear in user data
- A grown list is capped at 1,000,000 elements. Subscript writes beyond that raise `IndexError`, so an invalid index cannot trigger an unbounded allocation

### 9.5 Lists in Expressions

```al
arr1 = [1, 2, 3]
arr2 = [10, 20, 30]

val = arr1[0] + arr2[0]
<: val  # 11
```

### 9.6 Returning Lists from Functions

```al
function MakeList(n) {
  arr = [n, n * 2, n * 3]
  return arr
}

result = MakeList(5)
<: result[2]  # 15
```

### 9.7 List Methods

#### 9.7.1 append / push

Appends an element at the end of the list and returns the list itself, so calls can be chained.

```al
arr = [1, 2, 3]
arr.append(4)
arr.push(5)
<: arr.len  # 5
```

#### 9.7.2 pop

Removes and returns the last element, or the element at a given index. Raises `IndexError` if the list is empty or the index is out of range.

```al
arr = [10, 20, 30]
<: arr.pop()    # 30
<: arr.pop(0)   # 10
```

#### 9.7.3 insert

Inserts an element at the given position and returns the list itself. A negative index wraps around from the end of the list; if it is still negative after wrapping, or if it exceeds `len`, the index is clamped to the boundary (`insert(-99, x)` inserts at the head, `insert(99, x)` appends at the tail).

```al
arr = [10, 30]
arr.insert(1, 20)
<: arr[1]  # 20
```

#### 9.7.4 remove

Removes the first matching element and returns the list itself. If the element is missing, raises `ValueError` (`list.remove() element not found`).

```al
arr = [1, 2, 3, 2]
arr.remove(2)
<: arr.len  # 3
```

#### 9.7.5 contains

Checks whether the list contains the given element.

```al
arr = [10, 20, 30]
<: arr.contains(20)  # true
<: arr.contains(99)  # false
```

#### 9.7.6 index

Returns the position of the first occurrence of an element, or -1 if it is absent.

```al
arr = [10, 20, 30, 20]
<: arr.index(20)  # 1
<: arr.index(99)  # -1
```

#### 9.7.7 count

Counts how many times the given element occurs.

```al
arr = [1, 2, 3, 2, 2]
<: arr.count(2)  # 3
```

#### 9.7.8 sort

Sorts the list in place using a stable sort and returns the list itself. The ordering is int < float < string < bool. Other types (lists, dicts, objects) sort after bool and are compared by object address. Sorting mixed types never raises an error, but the relative order of objects of the same type is unspecified, so do not rely on it.

`sort` takes no arguments; any argument raises `TypeError`. The ordering is the builtin ranking above.

```al
arr = [3, 1, 4, 1, 5]
arr.sort()
<: arr[0]  # 1
<: arr[4]  # 5
```

#### 9.7.9 reverse

Reverses in place and returns the list itself.

```al
arr = [1, 2, 3]
arr.reverse()
<: arr[0]  # 3
```

#### 9.7.10 clear

Clears the list and returns the list itself.

```al
arr = [1, 2, 3]
arr.clear()
<: arr.empty()  # true
```

#### 9.7.11 first / last

Returns the first element or the last element. Raises `IndexError` if the list is empty.

```al
arr = [10, 20, 30]
<: arr.first()  # 10
<: arr.last()   # 30
```

#### 9.7.12 empty

Checks whether the list is empty.

```al
arr = []
<: arr.empty()  # true
```

#### 9.7.13 min / max

Returns the minimum value or the maximum value, using the same comparison rules as `sort`. Raises `IndexError` if the list is empty.

`min` and `max` take no arguments; any argument raises `TypeError`.

```al
arr = [3, 1, 4, 1, 5, 9]
<: arr.min()  # 1
<: arr.max()  # 9
```

#### 9.7.14 sum

Returns the sum of the numeric elements.

The sum of an all-numeric list is returned as an int, or a float when any element is a float; an empty list returns 0. Any non-numeric element raises `TypeError`.

```al
arr1 = [1, 2, 3, 4, 5]
<: arr1.sum()  # 15

arr2 = [1.5, 2.5]
<: arr2.sum()  # 4
```

#### 9.7.15 join

Joins the elements of the list into a single string, placing the separator between them.

```al
arr = ["hello", "world"]
<: arr.join(" ")   # "hello world"
<: arr.join(",")   # "hello,world"
```

#### 9.7.16 slice

Slicing provided as a method, returning a new list. Supports the start, end, and step parameters.

start, end and step must be ints or omitted; any other type raises `TypeError`.

```al
arr = [0, 1, 2, 3, 4, 5]
<: arr.slice(1, 4).len  # 3
<: arr.slice(0, 6, 2)[0]  # 0
```

#### 9.7.17 flatten

Flattens a nested list by one level, returning a new list.

```al
arr = [[1, 2], [3, 4], [5]]
<: arr.flatten().len  # 5
```

#### 9.7.18 unique

Removes duplicate elements, preserves the order of first occurrences, and returns a new list. Equality follows the scalar `==` of §4.2: numeric comparison promotes across int and float, so `1` and `1.0` merge and the first-seen spelling survives, while cross-tag comparisons stay independent (`2` and `"2"` do not merge) and object elements compare by instance identity, except instances of a class that defines `__equals`, which compare through that method (§4.2). A list holding such an instance is deduplicated by comparing each element with the ones kept so far, keeping the first element of every equal group; other lists use a hash set. `contains()`, `index()`, `count()` and `remove()` compare elements with the same rules as `==`. Elements must be hashable value types; containers raise `TypeError` (same as `set.add`). Note that `set` membership keeps its type-distinct semantics (§10.1/§11.1) - `unique` deliberately follows `==` instead.

```al
arr = [1, 2, 2, 3, 3, 4]
<: arr.unique().len  # 4
<: [1, 1.0, 2, "2"].unique()  # [1, 2, "2"] (1 and 1.0 merge, 2 and "2" stay distinct)
```

#### 9.7.19 map

Applies a function to every element and returns a new list. Closures are supported.

```al
function Double(x) {
  return x * 2
}
arr = [1, 2, 3, 4, 5]
result = arr.map(Double)
<: result[0]  # 2
<: result[4]  # 10
```

Using a closure:

```al
function MakeMultiplier(factor) {
  function Multiply(x) {
    return x * factor
  }
  return Multiply
}
double = MakeMultiplier(2)
arr = [1, 2, 3]
<: arr.map(double)[0]  # 2
```

#### 9.7.20 filter

Keeps the elements for which the function returns true and returns a new list.

The predicate's return value follows the condition truth table (§4.5.3): a container or a class instance is not usable as a boolean, and a predicate returning one raises `TypeError`.

```al
function IsEven(x) {
  return x % 2 == 0
}
arr = [1, 2, 3, 4, 5, 6]
result = arr.filter(IsEven)
<: result.len  # 3
<: result[0]   # 2
```

#### 9.7.21 reduce

Combines the elements of the list step by step into a single value using a function of two parameters.

```al
function Add(a, b) {
  return a + b
}
arr = [1, 2, 3, 4, 5]
<: arr.reduce(Add)       # 15

<: arr.reduce(Add, 10)   # 25 (with an initial value: 10 + 1 + 2 + 3 + 4 + 5)
```

#### 9.7.22 Chaining

map and filter can be chained:

```al
function IsPositive(x) {
  return x > 0
}
function Double(x) {
  return x * 2
}
arr = [-1, 2, -3, 4, 5]
result = arr.filter(IsPositive).map(Double)
<: result[0]  # 4
<: result[2]  # 10
```

---

## 10. Strings

Strings are stored as UTF-8, indexed and iterated by codepoint (not by byte), and their slicing and method semantics follow the same rules as lists.

### 10.1 String Definition

```al
str1 = "hello"
str2 = "world"
empty = ""
spaced = "  hello world  "
multi_word = "the quick brown fox"
```

UTF-8 encoding and codepoint semantics: strings are stored internally as UTF-8. Every string operation (`len`, subscripts, slices, `find`, methods) works at the codepoint (Unicode character) level. Each multi-byte UTF-8 character counts as one character; `s[i]` returns a complete character, never a single byte.

| Operation | Behavior |
|------|------|
| `s.len` | the codepoint count (characters), not bytes |
| `s.byteLen` | the byte count (total UTF-8 length) |
| `s[i]` | the complete character (codepoint index); out of range raises |
| `s.char(i)` | the complete character (method form of `s[i]`); out of range raises |
| `s.byte(i)` | the `i`-th byte (`int`, 0-255); out of range raises |
| `s.bytes()` | a `bytes` object (the raw byte sequence) |
| `s[start:end:step]` | slice indices count codepoints; step < 0 walks backwards by character; out-of-range bounds truncate |
| `s.slice(start, end, step)` | same as above, codepoint indices |
| `s.find(sub)` | the match position (codepoint index) |
| `s.rfind(sub)` | the last match position (codepoint index) |
| `s.reverse()` | reverses by character |
| `s.split("")` | splits by character |
| `s.upper()` / `s.lower()` | converts ASCII letters only; non-ASCII characters pass through unchanged |

> Character-level semantics: `s.len` counts characters, `s[i]` returns a complete character, and slices index by codepoint, so a slice never ends in the middle of a character. For byte-level access use `s.byteLen` / `s.byte(i)` / `s.bytes()`; for binary data use the `bytes` type and `b"..."` literals. Design document: `design/SpecChange_String_processing_from_byte_based_to_character_based_Unicode_mode.md`.

> Codepoint semantics for raw bytes (invalid UTF-8): strings store raw bytes and may carry bytes that do not form valid UTF-8 (typically from `readRaw` reading raw stdin bytes). Such strings interpret codepoints under the ValidSeqLenAt rule, consistent with the `bytes.decode(replace)` policy:
>
> 1. If a maximally valid UTF-8 sequence starts at position `i` (including rejection of overlong encodings, surrogates, and out-of-range `U+10FFFF`), that sequence counts as 1 codepoint;
> 2. Every other byte (isolated continuation bytes `0x80-0xBF`, invalid lead bytes `0xF8-0xFF`, truncated or malformed sequence leads) counts as 1 invalid codepoint. No byte is ever skipped or lost;
> 3. `ord()` on an invalid codepoint returns U+FFFD (65533) and never reads past the string boundary;
> 4. `len` / `s[i]` / slicing / iteration all step under the same rule and agree with each other;
> 5. Concatenation and equality compare raw bytes, so accumulating `readRaw` byte by byte rebuilds the stream losslessly; complete sequences decode normally once accumulation finishes (see `tests/io/test_readraw_cjk_roundtrip.al`).
>
> For byte-exact access use `s.byte(i)` / `s.byteLen` / `s.bytes()`; they are unaffected by the codepoint interpretation.

> Empty string, NUL, and EOF are three distinct concepts; do not conflate them:
> - `""`: a valid string value with 0 bytes and 0 codepoints. As a `feedInput` argument it is an empty data item; the reader does not see it, and it is not EOF.
> - `"\0"` / `chr(0)`: NUL data, one byte with value 0 (U+0000 is a valid codepoint). ALang strings carry an explicit length (there is no C-style NUL terminator), so `""` and `"\0"` are not equivalent; `ord(chr(0)) == 0`, `readRaw` can return NUL bytes verbatim, and length and comparison follow the actual content.
> - EOF is not a string value; it is an input-stream state: read primitives (`readRaw`/`readLine`/`input`) return `void` for EOF; the producer side closes the stream with `feedInput(void)` (setting the state and waking waiters). The typed-slot read `>:x` raises `EOFError` on EOF (explicit failure).
> - Application code must not use NUL or the empty string as in-band signals inside data streams (at the VM level both are plain data).

### 10.2 String Concatenation

#### 10.2.1 Basic Concatenation

```al
str1 = "hello"
str2 = "world"
result = str1 + str2
<: result  # "helloworld"
```

#### 10.2.2 Concatenation with Spaces

```al
a = "hello"
b = " "
c = "world"
result = a + b + c
<: result  # "hello world"
```

#### 10.2.3 Multi-String Concatenation

```al
result = "a" + "b" + "c" + "d" + "e"
<: result  # "abcde"
```

#### 10.2.4 Concatenating the Empty String

```al
empty = ""
non_empty = "text"
result1 = empty + non_empty  # "text"
result2 = non_empty + empty  # "text"
```

#### 10.2.5 Concatenation in a Loop

```al
result = ""
arr = ["a", "b", "c"]
for x : arr {
  result = result + x
}
<: result  # "abc"
```

#### 10.2.6 Numbers and Strings

`+` on mixed-type operands raises TypeError (§4.2 coercion rules: mixed types are not concatenated implicitly):

```al
num = 10
str = "value: "
result = str + num  # TypeError: 'str' and 'int' cannot be added
```

To convert a number to a string, use an explicit conversion or f-string interpolation:

```al
num = 10
result = str + str(num)   # "value: 10" (explicit conversion)
result = %"value: {num}"  # "value: 10" (f-string, recommended)
```

### 10.3 String Escapes

| Escape | Description |
|----------|------|
| `\n` | newline |
| `\t` | tab |
| `\\` | backslash |
| `\"` | double quote |
| `\'` | single quote |
| `\xNN` | hex escape (exactly two digits): yields codepoint U+00NN (encoded as UTF-8 when `NN >= 0x80`); full escape table in §23.3.4 |
| `\uXXXX` | Unicode escape (exactly 4 hex digits): yields the codepoint encoded as UTF-8, see §10.3.7 |
| `\UXXXXXXXX` | Unicode escape (exactly 8 hex digits, codepoint <= U+10FFFF), see §10.3.7 |
| `\0` ... `\377` | octal escape (1-3 octal digits, value <= 0o377), see §10.3.8 |
| `\e` | ESC character (U+001B) |

#### 10.3.1 Newline

```al
str = "hello\nworld"
<: str
# output:
# hello
# world
```

#### 10.3.2 Tab

```al
str = "col1\tcol2\tcol3"
<: str
# output: col1    col2    col3
```

#### 10.3.3 Backslash

```al
str = "path\\to\\file"
<: str  # "path\to\file"
```

#### 10.3.4 Quotes

Inside a double-quoted string, `"` must be escaped as `\"`; inside a single-quoted string, `'` must be escaped as `\'`. If an unescaped quote of the same kind appears, the string ends at that point.

```al
str = "she said \"hello\""
<: str  # "she said "hello""

str2 = 'it\'s fine'
<: str2  # "it's fine"
```

Note: `''` is the empty string literal (two consecutive single quotes), not a comment.

#### 10.3.5 Mixed Escapes

```al
str = "line1\nline2\t\"quoted\"\nline3\\path"
<: str
```

#### 10.3.6 Escapes in Formatted Strings

```al
name = "test"
result = %"value={name}\nnext line"
<: result
# output:
# value=test
# next line
```

#### 10.3.7 Unicode Escapes (`\u` / `\U`)

`\uXXXX` (exactly 4 hex digits) and `\UXXXXXXXX` (exactly 8 hex digits) yield the codepoint, encoded into the string as UTF-8:

```al
s = "\u4f60\u597d"      # "你好"
emoji = "\U0001F600"    # U+1F600 (4-byte UTF-8)
assert(s.len == 2)
assert(emoji.len == 1)
```

Surrogate rules (string literals must remain valid UTF-8):
- A high+low surrogate pair like `\uD83D\uDE00` automatically merges into a single supplementary codepoint (`"\uD83D\uDE00" == chr(0x1F600)`);
- A lone surrogate (e.g. `"\ud800"`) is a compile error (`invalid \u escape (lone surrogate)`);
- A `\U` codepoint above U+10FFFF is a compile error;
- Zero digits or non-hex characters are a compile error (`incomplete/invalid \u escape`).

`\u` / `\U` are illegal in `b"..."` byte-string literals (byte strings are raw data with no codepoint interpretation).

#### 10.3.8 Octal Escapes and `\e`

`\0` ... `\377` (1-3 octal digits; a non-octal character terminates early; the value caps at 0o377):

```al
assert("\101" == "A")
assert("\012" == "\n")
assert("\0" == chr(0))    # NUL is a valid codepoint; `"" != "\0"`
assert("\200" == chr(128))
```

- In strings, values >= 0x80 are treated as the UTF-8 encoding of codepoint U+00NN (consistent with `\xNN`); a value above 0o377 is a compile error (`octal escape value out of range`);
- In `b"..."` byte strings they are raw bytes (`b"\377" == b"\xff"`);
- `\e` produces the ESC character (U+001B), common in terminal control sequences (e.g. `"\e[31mred\e[0m"`).

### 10.4 String Comparison

```al
str1 = "hello"
str2 = "hello"

if str1 == str2 {
  <: "strings equal"
}
```

### 10.5 Multi-Line Strings

Multi-line strings come in two forms, each wrappable in `'...'` or `"..."`:

Form 1: `\n` escapes

```al
multiline = "line1\nline2\nline3"
<: multiline
```

Form 2: literal newlines in the source (no `\n` needed)

```al
a =
'hello,
world'

b = "第一行
第二行"

<: a
<: b
```

Both quote styles support literal newlines in the source to build multi-line strings; the newline counts as string content in the length.

A backslash at the end of a line inside string content is not an escape introducer - it is content. The backslash and the line break that follows both stay in the value verbatim (the escape table only covers a backslash followed by an escape character).
The two forms are equivalent:
```al
x = "line1\nline2\nline3"
y =
"line1
line2
line3"
<: x == y   # true
```

Notes:
- The `'''` / `"""` triple quotes are block comments (see §1.2.2 / §23.3.7), not multi-line strings.

### 10.6 String Methods

Strings support the following method calls (`str.method(args)`) and property accesses (`str.attr`):

#### 10.6.1 Length

```al
s = "hello"
<: s.len  # 5 (5 codepoints)
```

`s.len` returns the string's codepoint count (characters). For strings containing multi-byte UTF-8 characters such as Chinese, the codepoint count is smaller than the byte count:

```al
s = "你好"
<: s.len      # 2 (2 codepoints, one for each character)
<: s.byteLen  # 6 (6 UTF-8 bytes total, 3 per character)
```

`s.byteLen` returns the byte count of the UTF-8 encoding. For pure-ASCII strings, `s.len == s.byteLen`.

#### 10.6.2 Case Conversion

```al
s = "Hello World"
<: s.upper()  # "HELLO WORLD"
<: s.lower()  # "hello world"
```

Note: `upper()` and `lower()` convert ASCII letters (A-Z, a-z) only. Non-ASCII characters (Chinese, accented letters, etc.) pass through unchanged: they are neither converted nor corrupted.

#### 10.6.3 Trimming Whitespace

```al
s = "  hello  "
<: s.trim()   # "hello"
<: s.strip()  # "hello" (a no-arg strip equals trim)
```

- `trim()` — removes whitespace from both ends (spaces, tabs, newlines, etc.).
- `strip()` / `lstrip()` / `rstrip()` without arguments — both ends / left / right respectively; the whitespace set matches `trim()`.
- `strip(prefix)` / `lstrip(prefix)` — removes the prefix when the string starts with it, and otherwise returns the string unchanged (see §10.6.11).
- `rstrip(suffix)` — removes the suffix when the string ends with it, and otherwise returns the string unchanged (see §10.6.11).

#### 10.6.4 Finding

```al
s = "hello world"
<: s.find("world")   # 6
<: s.find("xyz")     # -1
<: s.rfind("hello")  # 0
<: s.contains("world")  # true
```

- `find(sub[, startPos])` — left-to-right search returning the codepoint index, or -1 when absent; `startPos` is the optional starting codepoint index
- `rfind(sub)` — right-to-left search returning the codepoint index, or -1 when absent
- `contains(sub)` — whether the substring occurs, returns bool

The search methods return codepoint indices. For strings with multi-byte characters the result is directly usable as an `s[i]` / slice index:

```al
s = "你好world"
<: s.find("world")  # 2 (codepoint index; each CJK character is one codepoint)
<: s[2]             # "w"
```

#### 10.6.5 Prefix/Suffix Checks

```al
s = "hello world"
<: s.startsWith("hello")  # true
<: s.endsWith("world")    # true
```

#### 10.6.6 Replace

```al
s = "hello world"
<: s.replace("world", "earth")  # "hello earth"
<: "aaa".replace("a", "b")      # "bbb"
```

Replaces all matching substrings. When the search string is empty, the original string is returned unchanged and no text is inserted between its characters.

#### 10.6.7 Split

```al
result = "a,b,c".split(",")
<: result[0]  # "a"
<: result[1]  # "b"
<: result.len # 3
```

An empty delimiter splits by UTF-8 character (not by byte), keeping multi-byte characters intact:

```al
chars = "你好".split("")
<: chars[0]  # "你"
<: chars[1]  # "好"
<: chars.len # 2 (not 6)
```

#### 10.6.8 Repeat

```al
<: "ab".repeat(3)  # "ababab"
```

> The Python-style string repetition `"ab" * 3` is a common mistake; ALang raises an error whose message points at `strings repeat via s.repeat(n)`.


`n <= 0` returns the empty string.

#### 10.6.9 Reverse

```al
<: "hello".reverse()  # "olleh"
<: "你好".reverse()   # "好你" (reversed by character, UTF-8 encoding kept intact)
```

`reverse()` reverses by character (codepoint), not by byte. Multi-byte characters stay intact.

#### 10.6.10 Count

```al
<: "hello".count("l")    # 2
<: "abcabc".count("abc") # 2
```

Counting is non-overlapping.

#### 10.6.11 Prefix/Suffix Removal

```al
<: "hello.py".strip("hello.")  # "py"
<: "hello.py".rstrip(".py")    # "hello"
```

- `strip([prefix])` — with no argument it trims whitespace from both ends (same as `trim()`); with an argument it removes the prefix when it matches, and otherwise leaves the string unchanged
- `lstrip([prefix])` — with no argument it trims the left end; with an argument it removes the prefix when it matches, and otherwise leaves the string unchanged
- `rstrip([suffix])` — with no argument it trims the right end; with an argument it removes the suffix when it matches, and otherwise leaves the string unchanged

#### 10.6.12 String Subscript Access

```al
s = "hello"
<: s[0]    # "h"
<: s[4]    # "o"
<: s[-1]   # "o"
<: s[-2]   # "l"
```

Negative indices are supported: `-1` is the last character (codepoint), and `-2` is the second to last.

`s[i]` returns a complete UTF-8 character (codepoint index). Multi-byte indexing is independent of byte counts:

```al
s = "你好"
<: s.len     # 2
<: s[0]      # "你" (a complete character)
<: s[1]      # "好" (a complete character)
<: s[-1]     # "好"
```

For pure-ASCII strings each codepoint is exactly 1 byte and `s[i]` matches the byte index.

#### 10.6.13 char / byte / bytes (Character and Byte Access)

`s.char(i)` returns the complete UTF-8 character at a codepoint index, equivalent to `s[i]`:

```al
s = "你好"
<: s.char(0)   # "你"
<: s.char(1)   # "好"
<: s.char(-1)  # "好"
```

`s.byte(i)` provides byte-level access, returning the `i`-th byte (`int`, 0-255):

```al
s = "你好"
<: s.byteLen     # 6
<: s.byte(0)     # 228 (the UTF-8 lead byte 0xE4 of the first character)
<: s.bytes()     # a bytes object, 6 bytes
```

`s.bytes()` returns a `bytes` object with `s.bytes().decode("utf-8") == s` (UTF-8 round-trip holds):

```al
s = "你好"
<: s.bytes().decode("utf-8")   # "你好"
```

Relation between `s[i]` and `s.char(i)`:

| Aspect | `s[i]` | `s.char(i)` |
|------|--------|-------------|
| Index base | codepoint | codepoint |
| Returns | the complete UTF-8 character | the complete UTF-8 character |
| On ASCII | a single character | a single character |
| On multi-byte | the complete character | the complete character |
| Out of range | runtime error | runtime error |

Byte-level operations (`byteLen`/`byte(i)`/`bytes()`) are for code that needs the raw encoded bytes; the `bytes` type and `b"..."` literals are covered in §10.8.

### 10.7 String/List Slicing

The `[start:end:step]` syntax slices strings and lists:

The slice start, end and step must be ints or omitted; any other type raises `TypeError`. Out-of-range bounds clamp to the ends without an error.

```al
s = "hello world"
<: s[:]       # "hello world"
<: s[:5]      # "hello"
<: s[6:]      # "world"
<: s[1:4]     # "ell"
<: s[-5:]     # "world"
<: s[:-5]     # "hello "
```

Step parameter:

```al
s = "abcdefghij"
<: s[::2]     # "acegi"
<: s[::-1]    # "jihgfedcba"
<: s[1:7:2]   # "bdf"
```

List slicing:

```al
arr = [0, 1, 2, 3, 4, 5]
<: arr[1:4]   # [1, 2, 3]
<: arr[::2]   # [0, 2, 4]
<: arr[::-1]  # [5, 4, 3, 2, 1, 0]
```

Rules:
- `start` defaults to 0 (step > 0) or the end (step < 0)
- `end` defaults to the length (step > 0) or -1 (step < 0)
- `step` defaults to 1
- Negative indices are supported: `-1` is the last element
- Out-of-range indices are truncated automatically, without raising an error
- A negative `step` walks backwards
- A `step` of 0 raises ValueError: `slice step cannot be zero`
- String slice indices count codepoints: `start`/`end`/`step` are codepoint indices; multi-byte characters are never split, and reverse slices walk by character (not byte)

The `.slice()` method (the function-form equivalent of slicing): strings and lists also offer `.slice(start[, end[, step]])`, which does the same thing as the subscript syntax and can also be chained; the dict `.slice(keys_list)` takes a list of keys (see §11.5.13):

```al
s = "hello world"
<: s.slice(1, 4)      # "ell" (equivalent to s[1:4])
<: s.slice(0, 5, 2)   # "hlo" (every other character)
# s.slice(0, 5, 0)    # error: step cannot be 0
arr = [0, 1, 2, 3, 4]
<: arr.slice(1, 4)    # [1, 2, 3]
<: arr.slice(0, 5, 2) # [0, 2, 4]
```
- Slices also accept expressions for `start`, `end`, `step`
- Method syntax: `arr.slice(start, end, step)` / `str.slice(start, end, step)`

Codepoint semantics of string slicing: slice indices count codepoints; a multi-byte UTF-8 character always participates as a whole and never yields partial bytes:

```al
s = "你好世界"
<: s[0:2]     # "你好" (the first 2 codepoints)
<: s[1:]      # "好世界" (from the 2nd codepoint to the end)
<: s.slice(0, 2)  # "你好" (equivalent)
<: s[::-1]    # "界世好你" (reversed by character, UTF-8 bytes intact)
```

With step < 0 the slice walks backwards by character, and every multi-byte character stays intact.

Slice assignment (not yet supported):

```al
# arr[1:3] = [99, 100]  # unsupported
```

### 10.8 The `bytes` Type

`bytes` is an immutable sequence of bytes, used for binary data such as file contents, network payloads, and subprocess output.

#### 10.8.1 Creation

```al
b1 = bytes("你好")        # string -> bytes (UTF-8), 6 bytes
b2 = b"\xE8\xA6\x81"     # bytes literal (\xNN hex escapes)
b3 = b"hello"            # ASCII bytes literal
b4 = "你好".bytes()       # string method -> bytes
```

#### 10.8.2 Operations

```al
b = bytes("你好")
<: b.len          # 6 (byte count)
<: b[0]           # 228 (int, byte 0 = 0xE4)
<: b[0:3]         # a bytes object (the first 3 bytes)
<: b.hex()        # "e4bda0" (lowercase hex)
<: b.decode()     # "你好" (UTF-8 decode, replace mode by default)
<: str(b)         # "你好" (equivalent to b.decode())
```

| Operation | Description |
|------|------|
| `b.len` | byte count |
| `b[i]` | byte i (`int`, 0-255); out of range raises |
| `b[a:b:step]` | byte slice, returns `bytes`; out-of-range bounds truncate |
| `b1 + b2` | byte concatenation, returns a new `bytes` (bytes + str is not allowed) |
| `b.decode()` / `b.decode("utf-8")` | UTF-8 decode to a string, invalid bytes replaced with U+FFFD |
| `b.decode("utf-8", "strict")` | strict mode; invalid bytes raise `ValueError` |
| `b.decode(enc, "ignore")` | the mode is accepted in the signature, but the current implementation behaves like replace (invalid bytes become U+FFFD and none are dropped); do not rely on it skipping bytes |
| `b.hex()` | hex string (lowercase) |
| `bytes(x)` | string → bytes (UTF-8); bytes → bytes (as-is) |
| `str(b)` | same as `b.decode()` |

> Byte indices return `int` (not a string). The string subscript `s[i]` returns a character; byte access needs `s.byte(i)` or `s.bytes()`.

### 10.9 Character Iteration

By default, string iteration yields one character (codepoint) at a time:

```al
s = "你好"
for ch : s {
    <: ch          # "你", "好"
}
```

Equivalent forms:

```al
for i : range(s.len) {
    <: s[i]        # a complete character
}
chars = s.split("")   # a list of characters
```

### 10.10 Byte-Level API

| API | Description |
|-----|------|
| `s.byteLen` | byte count (total UTF-8 length) |
| `s.byte(i)` | byte i (`int`, 0-255); out of range raises |
| `s.bytes()` | a `bytes` object (same as `bytes(s)`) |
| `bytes(s)` | string → bytes (UTF-8) |

For pure-ASCII strings, `s.len == s.byteLen` and `s.byte(i)` equals `ord(s[i])`.
---

## 11. Dicts

A dict maps keys to values and preserves insertion order; keys may be any non-container value, and keys of different types are independent.

### 11.1 Dict Creation

Dicts are created with the `{"key": value}` syntax:

```al
# Empty dict
d1 = {}

# Dict with entries
d2 = {"a": 1, "b": 2, "c": 3}

# Using dict() intrinsic
d3 = dict("x", 10, "y", 20)
```

Dict keys keep their original type. Integers, floats, booleans, strings, `bytes`, class objects, and type objects all work as keys. Keys of different types are independent, so int 1 and string "1" are two different keys. A container type (list/dict/set) cannot be a key; using one raises `TypeError`. Duplicate constant keys inside one dict literal are a compile error (int/float/bool/str literal keys compare by value, so `0b1` and `1` collide). Non-constant keys (variables, expressions) get no static check and still keep the last-wins runtime semantics.

Dicts preserve insertion order: entries are kept in the order they were first inserted. Iteration (`for k : d`, `keys()`/`values()`/`items()`) and `json.stringify` output both follow that order. Assigning to an existing key updates only the value and does not change the entry's position. A deleted key that is re-inserted goes to the end.

```al
# Heterogeneous keys (int and string are distinct)
d4 = {1: "one", 2: "two"}
<: d4[1]      # "one"
<: d4["1"]    # key not found (string "1" != int 1)
```

### 11.2 Dict Access

Read with `d[key]`, store with `d[key] = value`:

```al
d = {"a": 1, "b": 2}
<: d["a"]     # 1

key = "b"
<: d[key]     # 2

d["c"] = 3    # add a new entry
d["a"] = 100  # overwrite an existing one
```

### 11.3 The Dict `.len`

`d.len` returns the entry count:

```al
d = {"a": 1, "b": 2, "c": 3}
<: d.len      # 3
```

### 11.4 Dict Iteration

Iterate with `d.keys()`, `d.values()`, `d.items()`. Dicts preserve insertion order: `keys()`/`values()`/`items()` and `for k : d` all yield entries in first-insertion order:

```al
d = {"a": 1, "b": 2, "c": 3}

# Iterate keys
for k : d.keys() {
  <: k
}

# Iterate values
for v : d.values() {
  <: v
}

# Iterate key-value pairs
for pair : d.items() {
  <: pair[0]   # key
  <: pair[1]   # value
}
```

### 11.5 Dict Methods

#### 11.5.1 put / insert

Adds or updates a key-value pair, returning the dict itself (chainable):

```al
d = {"a": 1}
d.put("b", 2).put("c", 3)
<: d.len      # 3

d.insert("d", 4)  # alias for put
```

#### 11.5.2 pop

Removes and returns the value for a key. Supports a default parameter:

```al
d = {"a": 1, "b": 2}
x = d.pop("a")
<: x          # 1
<: d.len      # 1

y = d.pop("z", 99)  # key not found, return the default
<: y          # 99
```

#### 11.5.3 remove

Removes the entry for a key and returns the dict itself. A missing key is simply skipped and no error is raised, unlike list.remove, which throws when the element is absent:

```al
d = {"a": 1, "b": 2}
d.remove("a")
<: d.contains("a")  # false
```

#### 11.5.4 clear

Clears all entries, returning the dict itself:

```al
d = {"a": 1, "b": 2}
d.clear()
<: d.empty()  # true
```

#### 11.5.5 merge

Merges another dict into this one (in place), returning the dict itself:

```al
d = {"a": 1}
d.merge({"b": 2, "a": 10})
<: d["a"]     # 10  (overwritten)
<: d["b"]     # 2
```

#### 11.5.6 contains / has

Checks whether a key exists, returning a bool:

```al
d = {"a": 1, "b": 2}
<: d.contains("a")  # true
<: d.contains("z")  # false
<: d.has("b")       # true
```

#### 11.5.7 get

Returns the value for a key; a missing key yields the default or void:

```al
d = {"a": 1, "b": 2}
<: d.get("a")       # 1
<: d.get("z")       # void
<: d.get("z", 99)   # 99
```

#### 11.5.8 keys

Returns a list of all keys (insertion order):

```al
d = {"a": 1, "b": 2, "c": 3}
k = d.keys()
<: k.len      # 3
```

#### 11.5.9 values

Returns a list of all values:

```al
d = {"a": 1, "b": 2, "c": 3}
v = d.values()
<: v.len      # 3
```

#### 11.5.10 items

Returns a list of key-value pairs (each pair is a `[key, value]` list):

```al
d = {"a": 1, "b": 2}
i = d.items()
<: i.len      # 2
<: i[0][0]    # "a" (key)
<: i[0][1]    # 1 (value)
```

#### 11.5.11 empty

Checks whether the dict is empty, returning a bool:

```al
<: {}.empty()       # true
<: {"a":1}.empty()  # false
```

#### 11.5.12 copy

Returns a shallow copy:

```al
d = {"a": 1, "b": 2}
d2 = d.copy()
d2["c"] = 3
<: d.len      # 2  (original unchanged)
```

#### 11.5.13 slice

`d.slice(keys_list)` returns a new dict that contains only the keys listed in keys_list; a listed key that the dict does not have is skipped and raises no error:

```al
d = {"a": 1, "b": 2, "c": 3, "d": 4}
d2 = d.slice(["a", "c"])
<: d2.len     # 2
<: d2["a"]    # 1
<: d2["c"]    # 3
d3 = d.slice(["a", "zz"])   # contains only "a"; "zz" does not exist and is skipped
```

#### 11.5.14 map

`d.map(func)` calls `func(key, value)` per entry, returning a new dict:

```al
function DoubleVal(k, v) {
  return v * 2
}
d = {"a": 1, "b": 2, "c": 3}
r = d.map(DoubleVal)
<: r["a"]     # 2
<: r["b"]     # 4
```

#### 11.5.15 filter

`d.filter(func)` calls `func(key, value)` per entry, keeping the entries that return true:

The predicate's return value follows the condition truth table (§4.5.3): a container or a class instance is not usable as a boolean, and a predicate returning one raises `TypeError`.

```al
function IsEven(k, v) {
  return v % 2 == 0
}
d = {"a": 1, "b": 2, "c": 3, "d": 4}
r = d.filter(IsEven)
<: r.len      # 2
<: r["b"]     # 2
```

#### 11.5.16 reduce

`d.reduce(func[, initial])` accumulates with `func(accumulator, key, value)`:

```al
function SumAll(acc, k, v) {
  return acc + v
}
d = {"a": 1, "b": 2, "c": 3}
<: d.reduce(SumAll, 0)   # 6
<: d.reduce(SumAll, 10)  # 16
```

#### 11.5.17 join

`d.join(sep)` joins all keys into a string with the separator:

```al
d = {"a": 1, "b": 2, "c": 3}
<: d.join(",")  # "a,b,c" (insertion order)
```

#### 11.5.18 toString

`d.toString()` returns the string representation of the dict:

```al
d = {"a": 1}
<: d.toString()  # "{a: 1}"
```

---

## 12. Sets

A set is an unordered container whose members are unique. It supports union, intersection, and difference operations. The `{}` literal produces an empty dict, so an empty set has to be created with `set()`.

### 12.1 Set Creation

Sets are created with the `{elem1, elem2, ...}` syntax; the elements are separated by commas and there is no colon:

```al
# Set with integer elements
s1 = {1, 2, 3}

# Empty set via set() intrinsic ({} is an empty dict, not an empty set)
s2 = set()

# Using set() intrinsic with args
s3 = set(10, 20, 30)
```

Duplicate elements are removed automatically when a set is built, and every element keeps its original type. Integers, floats, booleans, strings, `bytes`, class objects, and type objects can all be members. Members of different types are independent of each other (int 1 and string "1" are two different members). Using a container type as a member raises `TypeError`.

```al
# Deduplication (same type)
s4 = {1, 2, 2, 3, 3, 3}
# s4 has 3 members: 1, 2, 3 (deduplicated within the same type)

# Int and string "1" are distinct members
s5 = {1, "1"}  # s5 has 2 members (int 1 != string "1")
```

Note: `{}` is an empty dict, not an empty set. Use `set()` to create an empty set.

Sets cannot be traversed with for-in: `for x : s` raises `TypeError`, because for-in only supports list/str/bytes/dict/iterator. To walk a set, call `s.toList()` first.

Distinguishing dicts from sets: `{expr : expr}` is a dict and `{expr, expr}` is a set. The parser tells them apart by whether a `:` follows the first element.

### 12.2 The Set `.len`

`s.len` returns the number of members in the set:

```al
s = {1, 2, 3}
<: s.len     # 3
```

### 12.3 Set Methods

#### 12.3.1 add

Adds an element and returns the set itself, so the calls can be chained:

```al
s = {1, 2}
s.add(3).add(4)
<: s.len     # 4
```

#### 12.3.2 remove

Removes the given element and returns the set itself. If the element is not present, the call is silently skipped and no error is raised:

```al
s = {1, 2, 3}
s.remove(2)
<: s.contains(2)  # false
```

#### 12.3.3 pop

Removes one element and returns it; which element comes back is not specified. On an empty set the call raises `IndexError`:

```al
s = {1, 2, 3}
x = s.pop()
<: s.len     # 2
```

#### 12.3.4 clear

Removes all elements and returns the set itself:

```al
s = {1, 2, 3}
s.clear()
<: s.empty() # true
```

#### 12.3.5 contains / has

Checks whether an element is in the set and returns a bool:

```al
s = {1, 2, 3}
<: s.contains(1)  # true
<: s.contains(99) # false
<: s.has(2)       # true
```

#### 12.3.6 empty

Checks whether the set is empty and returns a bool:

```al
<: set().empty()  # true
<: {1}.empty()    # false
```

#### 12.3.7 copy

Returns a shallow copy of the set:

```al
s = {1, 2, 3}
s2 = s.copy()
s2.add(4)
<: s.len    # 3 (original unchanged)
```

#### 12.3.8 union

Returns the union of two sets as a new set:

```al
s1 = {1, 2}
s2 = {2, 3}
s3 = s1.union(s2)
<: s3.len   # 3 (elements: 1, 2, 3)
```

#### 12.3.9 intersection

Returns the intersection of two sets as a new set:

```al
s1 = {1, 2, 3}
s2 = {2, 3, 4}
s3 = s1.intersection(s2)
<: s3.len   # 2 (elements: 2, 3)
```

#### 12.3.10 difference

Returns the difference of two sets as a new set:

```al
s1 = {1, 2, 3}
s2 = {2, 3, 4}
s3 = s1.difference(s2)
<: s3.len   # 1 (elements: 1)
```

#### 12.3.11 toList

Returns a list containing all elements:

```al
s = {1, 2, 3}
l = s.toList()
<: l.len    # 3
```

#### 12.3.12 map

`s.map(func)` calls `func(elem)` once for every element and collects the results into a new set:

```al
function AddPrefix(x) {
  return %"item_{x}"
}
s = {1, 2, 3}
r = s.map(AddPrefix)
<: r.contains("item_1")  # true
```

#### 12.3.13 filter

`s.filter(func)` keeps the elements for which func returns true and returns them as a new set:

The predicate's return value follows the condition truth table (§4.5.3): a container or a class instance is not usable as a boolean, and a predicate returning one raises `TypeError`.

```al
function StartsWith1(x) {
  return x[0] == "1"
}
s = {"1", "2", "10", "3"}
r = s.filter(StartsWith1)
<: r.contains("1")   # true
<: r.contains("10")  # true
```

#### 12.3.14 join

`s.join(sep)` joins all elements into a single string, placing the separator between them:

```al
s = {1, 2, 3}
<: s.join(",")  # "1,2,3" (order depends on hashing)
```

#### 12.3.15 toString

`s.toString()` returns the string representation of the set:

```al
s = {1, 2, 3}
<: s.toString()  # "{1, 2, 3}" (order depends on hashing)
```

### 12.4 Trackable Containers (observeWrite / observeRead)

Lists, dicts, and sets can register observers. Once an observer is registered, every write to or read of an element of that container calls the observer function synchronously.

```al
d = {"count": 0}
d.observeWrite(function(c, op, key, value, oldValue) {
    print(op + " " + str(key) + " = " + str(value) + " (was " + str(oldValue) + ")")
})
d["count"] = 1   # prints set count = 1 (was 0)
```

#### Registering and Removing

| Method | Description |
| --- | --- |
| `container.observeWrite(fn)` | Registers the write observer. The arguments of `fn` are the container, the operation name, the key, the value, and the replaced value |
| `container.observeRead(fn)` | Registers the read observer. The arguments of `fn` are the container and the key |
| `container.observeWrite(void)` | Removes the write observer |
| `container.observeRead(void)` | Removes the read observer |

A container holds at most one write observer and one read observer. Registering again replaces the previously registered function. A callback may declare fewer parameters than the event carries; the trailing arguments are not delivered to such a callback.

#### Write Events

The arguments of a write observer are `(container, op, key, value, oldValue)`. `container` is the container written to, `op` is the operation name, `value` is the written value, and `oldValue` is the value this write replaced.

A dict write does not depend on the syntactic form: subscript assignment, dot assignment, `put`, `merge`, and a native module interface write all report `add` when the key is new (`oldValue` is void) or `set` when the key already exists (`oldValue` is the previous value). A write that stores the same value again still raises `set`, with `oldValue` equal to `value`.

| Operation | `op` | `key` | `value` | `oldValue` |
| --- | --- | --- | --- | --- |
| Dict writes: subscript assignment `d[k] = v`, dot assignment `d.k = v`, `put`, a single key-value pair of `merge`, native `Set` | `set` when the key exists, `add` when it does not | the key | the new value | the replaced value; void for a new key |
| List subscript assignment `l[i] = v` | `set` | the index | the new value | the previous element; void for a gap fill past the end |
| `append` on a list; `push` behaves the same | `append` | the index of the new element | the new element | void |
| `insert` on a list | `insert` | the index argument as passed | the new element | void |
| `add` on a set | `add` | the new element | the new element | void |
| `pop`, `remove` | `pop`, `remove` | the index, key, or value of the removed element | the removed element | void |
| `sort`, `reverse` on a list | `sort`, `reverse` | void | void | void |
| `clear` | `clear` | void | void | void |
| A native module interface writes an element into a container passed by the caller | the same as the corresponding operation above | | | |

An operation that removes several elements raises one event, with void as `key`, `value`, and `oldValue`. `merge` raises one event for each key-value pair it writes.

Two additional rules:

- `oldValue` holds a reference to the replaced object. The callback can use it like any value while it runs; the reference is released when the callback returns.
- When a compiled JIT trace performs a dict subscript read or write on an observed container, the trace exits to the interpreter and the write events fire as usual.

#### Read Events

Every element read raises one read event. The arguments of a read observer are `(container, key)`, where `key` is the index or key of that element.

| Operation | Events |
| --- | --- |
| Subscript read `c[i]`, `c[k]`; dot read on a dict `c.k` | one event, `key` is the index or key |
| `get`, `contains`, `has` on a dict; `contains`, `has` on a set | one event, `key` is the key looked up. The event is also raised when the key does not exist |
| `contains`, `index` on a list | reads element by element from index 0 up to the matching element |
| `count` on a list | one event per element |
| `first`, `last` on a list | one event, `key` is the index of that element |
| `keys`, `values`, `items` on a dict | one event per key |
| `for-in` iteration | one event per element; for a dict, `key` is the key |
| `map`, `filter`, `reduce`, `flatten`, `unique`, `join`, `toString` on a list; `toString` on a dict | one event per element |
| `slice` method and the slice syntax `c[a:b:step]` on a list | one event per element of the result, `key` is the source index |
| `len` and the `len` attribute; the `empty` method on containers; `bool(container)` | one event with the string `"#len"` as `key`, expressing that the result depends on the container length |
| `min`, `max`, `sum` (builtin functions and the list method forms), `any`, `all` | one event per element actually read. `any` and `all` read in evaluation order and stop after a short-circuit; the events stop with them |
| `sorted`, and list concatenation `c + [x]` and `c1 + c2`; `~c` (reversed list copy) | one event per element actually read; concatenation reads every element of both sides |
| `copy`, `map`, `filter`, `reduce`, `join` on a dict; `copy`, `map`, `filter`, `join` on a set | one event per key or member actually read |
| `slice(keys)` on a dict | one event per requested key, also for keys that do not exist |
| `merge(other)` on a dict | one event per entry of the source dict `other`; the target raises the write events |
| `union`, `intersection`, `difference` on a set | one event per member of both sides; `toList` raises one event per member |
| `iter`, `next`, `reversed`, `enumerate`, `zip`, builtin `map`, builtin `filter` | creating an iterator raises no event; each time the iterator produces an element of the source container, the source raises one event with that element's index or key. `zip` raises for both source containers separately |
| `repr`, `str`, `list(c)` (the container wrapped as a single element, not expanded, `key` is `0`) | one event per element actually rendered or wrapped. `repr` renders recursively and child containers with registered observers raise per level; `str` raises for the outermost container only; `list(c)` raises one event for the container. `print` and f-string interpolation render through a non-member path and raise no event |
| `json.dumps` | one event per element or entry actually encoded |
| native module API reads of a container: the length (`Len`), one element by index or key (`Get`), iteration (`Iter` advanced by `Next`), and one entry by key (`Get` on a plain object) | `Len` behaves like `len`: one `#len` event. `Get` raises one event for an in-range index or an existing key, with that index or key as `key`. `Iter` raises no event when created; each pair `Next` produces raises one event, with the element's index or key as `key` (the read flag picks hand-out or consume semantics). `Get` raises one event when it reads a dict entry, with the key as `key`. A child container that is read or handed out receives the observers. An out-of-range index or a missing key raises no event |
| `flatten` on a list | one event per element of the outer list; element reads of nested child lists raise no child events |

#### Child Containers

- Reading a child container out of a container that has a registered observer gives the child the same observers.
- Writing a container into a container that has a registered observer gives the written container the same observers.
- When `pop` / `remove` / `clear` hand a child container out of a container, the observers the child inherited from that container detach with the hand-out (mainstream detach semantics: a detached subtree stops reporting to the old watcher); observers the child registered itself (function objects distinct from the parent's) stay in effect.
- When a child container raises an event, the `container` argument is the child container itself.
- The observers a child container received do not depend on the parent. After the parent's observer is removed, the child's observers stay in effect.
- When `pop` / `remove` / `clear` hand a child container out of a container, the observers the child inherited from that container detach with the hand-out: a detached subtree stops reporting to the old watcher. `clear` hands out every child at once and detaches each one the same way. Observers the child registered itself (function objects distinct from the inherited ones) stay in effect.
- An operation that produces a new container, such as a slice, gives the new container no observers.

#### Callback Rules

- A callback runs synchronously inside the operation that raised the event. For a write raised through a native module interface, the callback runs inside that native call, so a callback must not block.
- While a callback runs, an event that the callback raises again for the same container raises `RuntimeError`. The operation that raised this event has already taken effect; the error is raised when the event is raised.
- Diagnostic rendering of the container inside its own observeRead callback (`str(c)` / `repr(c)` style whole-content rendering) raises no read events and no re-entrancy error: rendering cannot deliver events recursively, and callbacks build error text by rendering the container. The render proceeds silently over the current content and the callback's own exception propagates unchanged. The re-entrancy `RuntimeError` contract for programmatic reads (subscript, `get`, `len`) is unchanged.
- A callback may read and write other containers, and observers registered on those containers fire as usual.

```al
d = {"n": 0}
d.observeWrite(function(c, op, key, value) {
    d["n"] = 5        # raises the write event of the same container again: RuntimeError
})
d["n"] = 1
```

---

## 13. Modules and Packages


### 13.1 Module Imports

Module top-level code cannot use `return` (compile error: `'return' is not allowed at module top level; wrap the code in a function and call it instead`). To end a stretch of top-level logic early, wrap it in a function and call it.

#### 13.1.1 Basic Import

```al
import module_name

<: module_name.variable
<: module_name.function(1, 2)
```

#### 13.1.2 Directory-Path Imports

Modules can be imported from directory structures, with `/` as the path separator.

Basic path import:
```al
import utils/math        # imports utils/math.al
<: math.pi
<: math.add(1, 2)
```

Multi-level path import:
```al
import services/v2/api   # imports services/v2/api.al
<: api.BASE_URL
<: api.get("/endpoint")
```

Deep path import (3+ levels):
```al
import deep/level1/level2/level3  # imports deep/level1/level2/level3.al
<: level3.value
```

Parent-directory import (`..`):
```al
import ../math           # imports math.al from the parent directory
import ../../utils       # imports utils.al from two levels up
```

Naming rules:
- Directory and module names follow the identifier rules: letters, digits, underscores
- `-`, `.`, and other special characters are not allowed as directory or module names
- Examples: `utils`, `math_v2` are valid; `my-utils`, `math.v2` are not

Namespaces:
- The imported namespace name is the last path segment
- `import utils/math` → namespace `math`
- `import services/v2/api` → namespace `api`

Namespace conflicts:
When two modules imported from different paths produce the same namespace name, no error is raised. The later import silently rebinds the name (afterwards `math.pi` resolves to the later module). To use two same-named modules simultaneously, distinguish them with `as` aliases:
```al
import utils/math as umath
import lib/math as lmath

<: umath.pi  # utils/math's pi
<: lmath.pi  # lib/math's pi
```

Relative imports:
When a module imports another module in the same directory, the path can be omitted:
```al
# inside utils/math.al
import string      # looks for utils/string.al first
```

#### 13.1.3 Path + Symbol Imports

Import a specific symbol from a path module:
```al
import utils/math.PI           # imports the PI variable from utils/math.al
import utils/math.add as addf  # imports the add function aliased as addf

<: PI             # PI used directly
<: addf(1, 2)     # the function called directly
```

Symbol aliases bind the value directly: a symbol import's alias binds the symbol value itself, without going through a namespace:
```al
import utils/math.add as my_add
<: my_add(5, 3)   # called directly, returns 8
```

#### 13.1.4 Importing Multiple Modules

```al
import module_a
import module_b

<: module_a.value
<: module_b.value
```

#### 13.1.5 Import Aliases

The `as` keyword gives an imported module an alias.

```al
import module_test_a as mta

<: mta.PI
<: mta.Add(2, 3)
```

Multiple import aliases:
```al
import module_test_a as a
import module_test_b as b

<: a.PI
<: b.E
```

Avoiding name conflicts:
```al
import module_test_a as mod1
import module_test_b as mod2

<: mod1.PI
<: mod2.E
```

#### 13.1.6 Importing a Specific Symbol

```al
import module_name.symbol_name
```

#### 13.1.7 Symbol Import with Alias

```al
import module_name.symbol_name as alias
```

#### 13.1.8 Importing Inside Functions

```al
function UseImport() {
  import module_test_a
  return module_test_a.Add(1, 2)
}

result = UseImport()  # 3
```

#### 13.1.9 Module Variable Assignment

Imported module variables can be assigned through the namespace (cross-module writes):

```al
import module_test_a

# reading a module variable (long supported)
<: module_test_a.PI       # 3.14159

# cross-module assignment
module_test_a.PI = 2.718
<: module_test_a.PI       # 2.718
```

#### 13.1.10 Private Member Access

Module variables and functions whose names start with `_` are module-private (`__` counts too, since anything starting with `_` is private), accessible only inside the defining module:

```al
# private_module.al
_secret = "internal data"
__internalId = 7
function _helper() { return _secret }
function __deepCheck() { return __internalId }
function PublicApi() { return _helper() }  # in-module access, allowed

# main.al
import private_module
<: private_module.PublicApi()    # allowed: public member (note PascalCase)
# private_module._secret         # error: cannot access private member '_secret' of module 'private_module'
# private_module._helper()       # error: cannot access private member '_helper' of module 'private_module'
# private_module.__internalId    # error: cannot access private member '__internalId' of module 'private_module'
# private_module.__deepCheck()   # error: cannot access private member '__deepCheck' of module 'private_module'
```

Rules:
- Module-level private: variables and functions starting with `_` (including `__`) are accessible only inside the defining module
- Class-level private: attributes and methods starting with `_` (including `__`) are accessible only inside class methods (via `this._attr` or the bare `_attr`)
- Accessing a `_`-prefixed member from outside is a compile-time error (and a runtime error on dynamic paths)
- `_`-prefixed identifiers still follow the identifier rules; they only carry access restrictions
- In-module direct access to `_var` (without the module prefix) is unrestricted

#### 13.1.11 Module Identity and File-Path Dedup

Each physical file (`.al`) corresponds to exactly one module instance at runtime. The same file imported under different path names shares one namespace object:

```al
# scenario: main.al imports by full path while a submodule imports by simple name
# modules/shared.al contains a counter
# modules/consumer.al: import shared  (resolves shared.al from the modules/ directory)

# main.al
import modules/shared
import modules/consumer

shared.IncrementCounter()      # counter = 1
consumer.DoIncrement()         # counter = 2 (consumer sees the same shared)
assert(shared.GetCounter() == 2)  # passes
```

Dedup applies to plain imports only. An import with initializer arguments (`import m(args)`) creates an independent module instance every time: the module body re-executes, the overrides apply only to that instance, and different instances are invisible to each other. Plain imports (no arguments) dedup and share among themselves. For global singleton semantics, keep every import site argument-free.

Circular imports are a compile error: if `a` imports `b` and `b` imports `a`, compilation fails with the full import chain printed (`circular import detected: Import chain: a -> b -> a`). Keep module dependencies one-directional.

Initializer parameter names are not validated: `import m(UNKNOWN=1)` does not error. Parameters matching no module variable are silently ignored, and the module initializes with its defaults.

#### 13.1.12 Cross-Module Class Instantiation

Classes defined in other modules can be instantiated directly through the module namespace:

```al
# defmod.al
class Box {
  value = 0           # declared field (default 0)
}

# main.al
import defmod

b = defmod.Box(42)    # positional initialization: value = 42
<: b.value            # 42

# named-argument initialization also works
b2 = defmod.Box(value=99)
<: b2.value           # 99
```

Class initializer rules: a class's initializable fields come from the fields declared in the class body (attributes with defaults). `Box(42)` assigns 42 positionally to the first declared field; `Box(value=99)` assigns by name. A `function Init(...)` defined in the class is just an ordinary method and is never auto-invoked as a constructor.

Importing the class symbol and using it directly also works:

```al
import defmod.Box
b = Box(99)
<: b.value  # 99
```

Aliased import:

```al
import defmod as dm
b = dm.Box(7)
<: b.value  # 7
```

Assigning the class to a variable, then calling through the variable:

```al
import defmod
local = defmod.Box
b = local(5)
<: b.value  # 5
```

Dedup rules:
- Each `.al` module's canonical module id derives from the physical file's path relative to the entry directory (`..` segments encode as `__alc_parent_dir__`, see §21.7.2), independent of the name written at import time
- Both the compiler and the runtime dedup on the canonicalized file path (`weakly_canonical`)
- Plain imports of the same physical file share one bytecode image and one namespace; initializer-bearing imports do not participate in dedup and create an independent instance each time (see §13.1.11)
- Writes through any namespace are visible through all namespaces of the shared instance
- Imports in a dependency chain dedup too: in the diamond dependency A->B->C, A->D->C, module C is instantiated only once
- Modules in deeply nested directories (e.g. `deep/level1/level2/bottom`) follow the same dedup rules

Notes:
- Same-named modules in different physical files are entirely distinct instances
- Dedup uses the canonicalized actual file path as its key, not the import-time string name

#### 13.1.13 Module Search Paths

Module search paths are built in the following order (`module_loader.cc:45-110`):

1. Entry script directory: the parent directory of the entry script, that is, the directory of the main `.al` file passed on the command line. It has the highest priority among the configured import paths and is set via `SetEntryDirectory`
2. The `AL_MODULE_PATH` environment variable: when set, its directories are inserted as an extra list of search directories (see §19.1). Multiple paths are separated by `:` on POSIX and by `;` on Windows. Empty entries are skipped. The directories are searched in the listed order and the first match wins
3. Binary-relative path `<binDir>/../lib/`: the `lib/` subdirectory one level above the interpreter binary. Locating the binary differs by platform: Linux uses `/proc/self/exe`, macOS uses `_NSGetExecutablePath`, Windows uses `GetModuleFileNameA`
4. System path `/usr/lib/alang`: system-level installation path

> Note: the importing file's own directory is searched before all configured paths. `import name` inside `sub/main.al` hits `sub/name.al` first, even when a same-name file exists in the entry directory. The entry directory only ranks first within the 4-path sequence above.

Search procedure (`FindModuleFile`, `module_loader.cc:217-238`):
- Step 1, `.al` source files: search for `<name>.al` in the current file's directory and the 4 paths above
- Step 2, `.alc` bytecode caches: search the same paths for `<name>.alc` and `<dir>/.alc/<name>.alc`
- Step 3, native modules (`.so`/`.dylib`/`.dll`): try both `lib<name>.<ext>` and `<name>.<ext>` namings

Search notes:
- Path imports (e.g. `import utils/math`) search relative to the importing file first; on a miss they fall back to `importPaths_` (entry directory, stdlib paths, etc.) like any other import. There is no special case for path imports
- Simple-name imports (`import foo`) search in the order above
- Search paths are independent of the interpreter process's current working directory (`cwd`)
- Bytecode cache files (`.alc`) are stored under the entry-directory rule too, in the `.alc/` subdirectory of the entry script's directory
- Native modules load via `dlopen` (Linux/macOS) or `LoadLibraryA` (Windows) with the entry symbol `LangModuleInit` (see §21.7)

```al
# example: entry script /home/user/project/main.al with `import helper`
# search order:
#   1. /home/user/project/helper.al (entry directory)
#   2. helper.al in each $AL_MODULE_PATH directory (when set; colon-separated
#      on POSIX, semicolon on Windows, first match wins)
#   3. <binary_dir>/../lib/helper.al (stdlib path, usually output/lib/)
#   4. /usr/lib/alang/helper.al (system path)
```

### 13.2 Module Initializers

Imports may pass initializer arguments that override module variable defaults.

Initializer rules:
- Only module imports accept initializers
- Symbol imports do not accept initializers (this is an error)
- Path module imports can use initializers

```al
import utils/math(level=3)        # OK: module import with an initializer
import utils/math.PI(level=3)     # Error: symbol imports do not support initializers
```

#### 13.2.1 Import Without Initializer

```al
import module_test_a
<: module_test_a.PI       # the module default
<: module_test_a.VERSION  # the module default
```

#### 13.2.2 Import With Initializer

```al
import module_test_a(PI=2.718)
<: module_test_a.PI       # 2.718 (user-provided)
<: module_test_a.VERSION  # the module default
```

#### 13.2.3 Multi-Parameter Initializers

```al
import module_test_a(PI=3.0, VERSION="2.0")
<: module_test_a.PI       # 3.0
<: module_test_a.VERSION  # "2.0"
```

Arguments inside the initializer parentheses may use `;` instead of `,` (equivalent):

```al
import module_test_a(PI=3.0; VERSION="2.0")   # equivalent to comma separation
```

Module definition example (module_test_a.al):
```al
PI = 3.14159
VERSION = "1.0"

function Add(a, b) {
  return a + b
}

function Multiply(a, b) {
  return a * b
}
```

## 14. Coroutines and Concurrency

Lightweight coroutines support concurrent execution and asynchronous I/O. Coroutines use cooperative scheduling and are created with the `co` keyword.

### 14.1 Coroutine Creation

The `co Func(args)` syntax creates and starts a coroutine (common mistake: Go-style `go f()` and JS-style `async`/`await`; ALang answers with `use 'co f()' to spawn a coroutine`):

```al
function Add(a, b) {
  return a + b
}

c = co Add(3, 4)   # creates a coroutine running Add(3, 4) asynchronously
```

`co` takes a function-call expression, immediately starts that function on an independent execution stack, and returns a coroutine handle.

No-argument coroutines:
```al
function Fortytwo() {
  return 42
}

c = co Fortytwo()
```

Multi-argument coroutines:
```al
function Sum3(a, b, c) {
  return a + b + c
}

c = co Sum3(1, 2, 3)
```

Anonymous functions and `co { }` blocks:

`co` accepts any call expression that evaluates to a function; closure variables and inline anonymous functions both work:

```al
f = function(v) { return v * 2 }
c1 = co f(21)                      # a closure variable
c2 = co (function() { return 7 })()  # an inline anonymous function
```

A bare anonymous function literal is also legal: `co function() { body }` starts the literal immediately with zero arguments (equivalent to `co (function() { body })()`; the alias keywords `func`/`def`/`method` of `function` work the same way).

Keyword arguments: a `co` call supports keyword arguments when the callee is a module-level function (`co Sum3(1, c=3, b=2)`), statically resolved at compile time under the same de-kwargs contract as ordinary calls (name matching, duplicate/unknown names, and default filling all match §6.3); other callee shapes (method calls, built-in wrappers, statically unresolvable targets) are a compile error with guidance (keyword arguments in a co call require a module-level function).

The callee name must resolve at the call site to the module-level function binding itself: if the name is shadowed by a local/parameter, shadowed by an enclosing-scope binding (closure capture), or the module-level function slot was rebound before this call (assignment/import/for-in binding, etc.), the statically validated target and the runtime-started target diverge; such a call is always rejected at compile time with same-family guidance (the message names the specific divergence: local or parameter binding / enclosing scope binding / reassigned at module level). Positional-argument form is unaffected (the runtime slot is the callee; no static divergence). Also: when spawning, `co` performs arity checking at the spawn point under the ordinary call contract: missing arguments fill from declared defaults, and without a default the `co` expression throws `missing required argument` (§6.3) instead of deferring to a `variable used before initialization` at the callee's first parameter read.

`co { body }` (a coroutine block) starts the statement block as a zero-argument anonymous function: the block runs as a coroutine, captures enclosing locals through closures, its `return` value is obtained via the handle's `.result`/`wait`, and `yield` inside keeps cooperative-scheduling semantics. Syntactic sugar for `co (function() { body })()`:

```al
x = 5
h = co {
  print("in coroutine, x=" + str(x))
  return x * 2
}
r = h.result   # 10
```

### 14.2 Coroutine Handles

`co` returns a coroutine handle with the following members:

#### 14.2.1 .result (blocking wait)

`.result` blocks until the coroutine finishes and returns its return value. While waiting, the scheduler cooperatively runs other ready coroutines.

```al
c1 = co Add(3, 4)
result = c1.result     # blocks; result = 7

# multiple coroutines concurrently
function Task1() { return 1 }
function Task2() { return 2 }
c1 = co Task1()
c2 = co Task2()
r1 = c1.result         # waits for c1 (c2 runs meanwhile)
r2 = c2.result         # c2 is usually done already; returns immediately
```

Faulted coroutines rethrow idempotently from `.result`: an uncaught exception inside a coroutine propagates to the `.result` waiter as a catchable `RuntimeError` (message like `unhandled exception in coroutine: <original error>`). The rethrow is idempotent: every `.result` access on a faulted coroutine (first or not) rethrows the same catchable error; the original exception value is never handed back as a return value:

```al
function Boom() { throw "kaboom" }
c = co Boom()
try {
  r1 = c.result
} catch e { }          # 1st: catchable
try {
  r2 = c.result
} catch e { }          # 2nd: equally catchable (idempotent rethrow)
```

#### 14.2.2 .done (completion check)

`.done` returns a bool indicating whether the coroutine has finished.

```al
function LongTask() {
  i = 0
  while i < 1000 { i = i + 1 }   # placeholder long task
  return i
}
c = co LongTask()
<: c.done     # false (probably not finished yet)
result = c.result
<: c.done     # true (guaranteed once .result returned)
```

#### 14.2.3 .cancel() (cooperative cancellation)

`c.cancel()` requests cancellation, returning `bool`: a running/waiting coroutine → `true` (sets the cancel flag); already finished → `false`. `CancelledError` (a `RuntimeError` subclass, message `"coroutine cancelled"`) is injected at the coroutine's next dispatch point; the injection point is on the path visible to the exception-handler search, so a `catch` inside the coroutine body can catch it; uncaught, the coroutine faults and propagates to observers under the §14.2.1 idempotent-rethrow contract. Cancellation latency is <= 1 time slice (production scheduling uses a 2ms wall-clock budget with no instruction cap, see §14.3).

If the cancellation lands while the coroutine is parked OUTSIDE every `try` region (a preemptive scheduler parking between iteration statements, so the resume point is inside no `try`), the injection is deferred to the body's next bare `yield` - the body's cancellation point, where the `try` active there catches it; when the body never yields again, the cancellation is injected at the following dispatch point under the original contract. Both shapes deliver the cancellation within two dispatch points.

> Note: the "catchable inside the coroutine body" guarantee requires the target coroutine to have installed a `try` frame. When a coroutine is cancelled immediately after creation, before its first dispatch, the first slice does not inject at the entry: the injection is deferred until the body has installed its first `try` frame, so a `try` at the top of the body catches the cancellation, and the plain statements before that `try` run normally. A body without any `try` receives the injection once the deferral window ends and faults; the `CancelledError` reaches the observer. Whether or not the body yields, a cancellation is delivered within two dispatch points.

Cancelling I/O-parked coroutines: when a coroutine blocked in a wait (`time.sleep`, `ch.recv()`, network waits, etc.) is cancelled, `CancelledError` is injected at the parking operation's re-dispatch point (before re-parking); the wait aborts immediately and the waiter entry registered by the park is removed (e.g. a stale channel recv waiter), leaving channels and similar resources usable:

```al
function Sleeper() {
  try {
    time.sleep(10)
    return "finished"
  } catch e {
    return "cancelled-in-coroutine"
  }
}
c = co Sleeper()
assert(c.cancel() == true)
assert(c.wait(5000) == "cancelled-in-coroutine")
assert(c.cancel() == false)   # already finished; a repeat cancel returns false
```

`coScope`'s fail-fast and timeout cancellation (14.13.3) build on the same mechanism (requesting cancellation of child coroutines).

#### 14.2.4 .wait([timeoutMs]) (bounded wait)

`c.wait()` equals a blocking `.result` read (the completion value; faulted coroutines rethrow idempotently). `c.wait(timeoutMs)` is a bounded wait: if not done within `timeoutMs` milliseconds it throws a catchable `TimeoutError` (a `RuntimeError` subclass) while the coroutine itself keeps running; later `.wait()`/`.result` still observe the result normally.

```al
import time

function Slow() {
  time.sleep(0.05)
  return 42
}

c = co Slow()
assert(c.wait(5000) == 42)

c2 = co Slow()
try {
  c2.wait(1)
} catch e {
  assert(type(e).name == "TimeoutError")
}
assert(c2.wait(5000) == 42)
```

#### 14.2.5 waitAll(list[, timeoutMs])

Waits for all coroutines in the list and returns the results in argument order. Any faulted coroutine rethrows that fault idempotently (the `.result` contract); with `timeoutMs` expiring before all complete, throws `TimeoutError` without cancelling any target; an empty list returns an empty list. All list elements must be coroutine handles.

#### 14.2.6 waitAny(list[, timeoutMs])

Returns the index (int) of the first-completed coroutine in the list; on ties the earliest-registered wins; with `timeoutMs` expiring before any completes, throws `TimeoutError`; an empty list throws `ValueError`; all elements must be coroutine handles.

> Faulted coroutines: a fault (uncaught exception) also counts as "completed": `waitAny` returns the faulted coroutine's index but does not consume the fault (no rethrow); the caller must observe it explicitly via `.result` on that handle (idempotent rethrow), otherwise the fault stays unobserved and the process exits with code 1 (see §14.6).

#### 14.2.7 .state (state query)

`.state` returns a string describing the coroutine's current state:

| Value | State | Description |
|--------|----------|------|
| `"ready"` | CORO_READY | ready, waiting to be scheduled (includes coroutines re-queued after exhausting their time slice) |
| `"running"` | CORO_RUNNING | currently executing |
| `"suspended"` | CORO_SUSPENDED | parked by an explicit `yield`, awaiting the next schedule (slice expiry does not enter this state) |
| `"waiting"` | CORO_WAITING | waiting on I/O or a synchronization operation (e.g. `waitGroup.wait()`, stdin input) |
| `"done"` | CORO_DONE | finished |

```al
function Fn() { return 42 }
c = co Fn()
s = c.state            # "ready" or "running"
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")
```

Faulted coroutines report "done": an uncaught exception inside a coroutine introduces no extra state value; a faulted coroutine reports `"done"` (`.done == true`) just like a normally completed one. The caller cannot distinguish them without triggering `.result`; the exception value travels through `.result` (see the §14.2.1 idempotent-rethrow contract and the §14.6 unobserved-fault semantics).

### 14.3 Scheduling

Coroutines use cooperative round-robin scheduling:

- Each coroutine's continuous run is bounded by a time slice: a 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) with no instruction-count cap; on expiry the coroutine yields (an instruction-count budget survives only for `AL_CO_SCHED_STRESS` stress mode, see §19.7)
- When the slice expires the coroutine yields control back to the scheduler; the SysMon service thread started with the VM (see §19.3.1) additionally sends a directed preemption signal to slices surviving past `AL_CO_PREEMPT_MS` (default 2ms), and the slice force-ends at the next tick checkpoint (every 64 instructions / JIT back-edge). Windows has no signal preemption (POSIX `SIGURG` only): timed-out slices end at the next cooperative yield point, coarsening the scheduling granularity accordingly (see §19.3.1 platform differences)
- The scheduler runs coroutines round-robin in ready-queue order
- Deadline protection for nested callbacks: the scheduler keeps a 2ms wall-clock budget per slice (`kCoroSliceTimeBudgetMs`). When native code re-enters the VM's nested execution loop (e.g. the comparator of `sorted(arr, cmp)` or the callbacks of `map`/`filter`) and exceeds the budget, the nested loop marks the deadline blown and the coroutine yields at the very start of its next slice (a 0-instruction slice), so other coroutines still get scheduled between callbacks of the same batch. The protection never interrupts the callback itself: a forced interruption would hand a fabricated Void result to the native caller (same reasoning as the "no async I/O inside callbacks" contract), so during one long callback (e.g. a single `sorted` over a huge list) the starvation window equals that callback's own duration, an inherent boundary of cooperative scheduling. The deadline flags (`sliceDeadlineHit_`/`coroDeadlineBlown_`) are consumed only by the slice-loop condition and never enter the instruction dispatch path; `coroYieldRequested_` doubles as the "the native call already yielded; re-dispatch this instruction on resume" protocol (which `InstCallMethodImm` relies on to erase the inserted stack slot), and pre-setting the flag would corrupt the operand stack of normally completing native calls.
- I/O operations (e.g. `time.sleep`, `socket.tcpRecv`, `http.get`) yield the coroutine proactively and resume when the I/O completes
- In the single-executor form (`AL_CO_MN=0`) every coroutine rotates on the main thread under the same rules: a spawned coroutine gets slices while the main coroutine blocks (`wait`, `.result`, an I/O wait) and also whenever one of the main coroutine's 2ms slices expires, so a spinning main coroutine that never blocks still hands control to ready children
- Exit rule (the same in both forms): after the main coroutine finishes, the coroutines that are still runnable (ready ones, and ones parked at their own bare `yield`) keep running round-robin until none is runnable. Coroutines blocked on an I/O wait stay parked and end with the process; suspended generators stay suspended. A child that was cancelled before it ran runs too and receives its cancellation; when nobody observes it, it is handled as an unobserved fault under §14.6. The environment variable `AL_CO_EXIT_DRAIN=0` makes the single-executor form drop the ready coroutines as soon as the main coroutine ends (see §19.7)
```al
  # verifying cooperative time-slice scheduling
function Loop(n) {
  i = 0
  while i < n {
    i = i + 1
  }
  return i
}

c1 = co Loop(500)
c2 = co Loop(500)
# the two coroutines interleave (switching on the time-slice budget)
r1 = c1.result
r2 = c2.result
```

### 14.4 Nested Coroutines

Coroutines can create new coroutines (nested `co`): `Outer` itself starts as a coroutine and spawns `Inner` during its execution. Reading the outer coroutine's `.result` runs the inner coroutine to completion first.

```al
function Inner(n) {
  return n * 2
}

function Outer(n) {
  c = co Inner(n + 1)        # create a new coroutine inside a coroutine
  return c.result + Inner(n)  # block on the inner coroutine, then call the ordinary Inner
}

c = co Outer(10)             # the outer Outer also starts as a coroutine (the key to nesting)
result = c.result            # 42 (Inner(11)=22 + Inner(10)=20)
```

### 14.5 Closures and Shared State

Coroutines can access outer-scope and module-level variables:

```al
# closure
function MakeTask(factor) {
  function Multiply(x) {
    return x * factor
  }
  return Multiply
}

f = MakeTask(10)
c = co f(5)
<: c.result  # 50
```

Note: when returning a function reference, the name must match its definition (PascalCase); `return multiply` (lowercase) is a "not defined symbol" compile error.

```al
# shared module-level variables (reads need no extern; writes need extern, see §6.7)
counter = 0

function ReadCounter(n) {
  i = 0
  total = 0
  while i < n {
    total = total + counter   # reads the module-level variable (auto-resolved, no extern)
    i = i + 1
  }
  return total
}

function Increment(n) {
  extern counter              # writing a shared variable requires extern, otherwise a same-name local is created (see §6.7)
  i = 0
  while i < n {
    counter = counter + 1     # write to the shared variable
    i = i + 1
  }
}

c1 = co Increment(100)
c1.result                   # wait for c1 before starting c2 (strictly sequential)
c2 = co Increment(200)
c2.result
<: counter  # 300
```

Concurrent writes to shared variables:

If both coroutines start before either is awaited (e.g. `c1 = co Increment(100)` immediately followed by `c2 = co Increment(200)`), the read-modify-write compound `counter = counter + 1` is not atomic (note: the write presumes `extern counter`; without it, §6.7 creates a local and the global is never written at all). Scheduling slices on a 2ms wall-clock budget (production mode, see §14.3), so a switch can land between `load counter` and `store counter` and lose increments. With two `Increment` coroutines running concurrently, the final `counter` may be less than 300 (non-deterministic). For exact accumulation:

- accumulate sequentially in a single coroutine; or
- funnel increments through one aggregator coroutine via a channel/shared queue; or
- `yield` inside the loop so the two coroutines strictly alternate (still not atomic, but easier to reason about)

The general rule for mutable state shared across coroutines (language-level promise boundary):

The non-atomicity above is only the mildest consequence of unsynchronized concurrency. The language does not promise that concurrent read/write access to the same mutable state from different coroutines is safe. This includes shared object attributes, closure-captured locals (two coroutines sharing one variable slot through the capture alias, such as `co` bodies launched inside a `for` body sharing the loop binding, see the capture semantics in section 6.7), and shared container contents. With unsynchronized concurrent read/write, the reader may observe torn or stale values, and worse, may corrupt the runtime's bookkeeping (reference counts) and crash. When mutable state must be shared across coroutines, use user-side synchronization: `channel` (message passing, recommended), `atomic`, or `mutex`. Read-only sharing (all coroutines read only while no writer exists) is not affected.

### 14.6 Exception Propagation

Exceptions thrown inside a coroutine propagate to the caller waiting on `.result`:

```al
function Risky() {
  x = 10 / 0  # division-by-zero exception
}

c = co Risky()
try {
  c.result
} catch e {
  <: "caught coroutine exception"
}
```

An unobserved fault defers to process exit: if an exception surfaces at a scheduling point before anyone waits on `.result` (e.g. the main coroutine is sleeping/yielding/waiting on I/O while the faulting coroutine fails), the VM reports the error immediately at the surfacing point (positioned at the in-coroutine throw site) but the process keeps running. An unobserved fault does not interrupt other coroutines; instead the process exits with code 1 at exit, carrying the original error report again. "Fire-and-forget + centralized handling" code must hold the handle and read `.result` to observe the fault; creating a coroutine without observing its result does not interrupt the current execution but the process ultimately exits as failed. Only `panic()` (below) terminates immediately.

#### 14.6.1 panic() and recover()

`panic(v)` is a built-in that throws the value `v` carrying a panic flag, with unwinding semantics different from an ordinary `throw`:

- Bypasses every `catch`: during panic unwinding no `catch` clause inside the coroutine executes (type-filtered catches included)
- `finally` still runs: `finally` blocks execute layer by layer along the unwinding path
- `recover()`: a built-in allowed only inside `finally` blocks (checked at compile time). Called there it consumes the in-flight panic and returns its payload `v`; after consumption the flow resumes normally (executing the code after `try/finally`). With no in-flight panic, `recover()` returns `void`. A `recover()` outside `finally` (including a bare reference) is a compile error, because panic consumption must not silently swallow an in-flight panic from an undefined position
- An unrecovered panic unwinds to the top level and terminates the process with a fatal error (same as an unhandled error)

```al
function P() {
  try {
    panic("explode")
  } catch e {
    assert(false)          # panic bypasses catch; this branch never runs
  } finally {
    r = recover()          # consumes the in-flight panic, returns "explode"
    assert(r == "explode")
  }
  return "survived"        # normal flow resumes
}
assert(P() == "survived")

z = recover()              # no in-flight panic -> void
```

### 14.7 Dual-Mode Semantics of Blocking I/O (Integrated with the socket/http/fs/os/time/pty Modules)

The standard library's blocking functions (network, files, processes, sleep, etc.) share a dual-mode semantic: the same function's blocking behavior is decided by the caller's execution context, not by its arguments or name.

| Calling context | Behavior |
|---|---|
| Main coroutine (top-level code) | Cooperative blocking: the main coroutine suspends while the event loop keeps running (timers, network I/O, other coroutines all proceed); this coroutine resumes automatically when the I/O completes or times out. Effectively synchronous blocking, but the rest of the program never freezes |
| Inside a `co` coroutine | Suspend and yield: the calling coroutine suspends and the scheduler runs other coroutines; it resumes automatically when the I/O completes |

Both contexts share one underlying path (the coroutine table's `Park` parks the caller's frame + an event-loop completion callback `Wake` resumes it), so semantic consistency is guaranteed by the runtime: any blocking call that works inside a `co` also completes correctly in the main coroutine, and vice versa.

Mode annotation. Each module's function-overview table marks every function in a "mode" column (the annotation convention is defined in §16.1):

| Annotation | Meaning |
|---|---|
| `dual-mode` | as the table above: cooperative blocking in the main coroutine / suspend-and-yield inside `co`, resuming on completion |
| `sync` | executes synchronously to completion in any context without yielding or running the event loop (on the parallel runtime it blocks only its worker) |

Dual-mode function list: `fs.readFile`/`readBytes`/`writeFile`/`copyFile`, `os.system`/`popen`/`popenBytes`/`sleep`, `socket.dnsResolve`/`tcpConnect`/`tcpRecv`/`udpRecvFrom`, `http.get`/`post`/`put`/`delete`/`patch`/`head`/`options` (streaming chunkCb included), `pty.read`/`readBytes`/`wait`, `time.sleep`.

Example: the same `http.get` in both forms:

```al
import http

# form 1: called directly in the main coroutine (cooperative blocking, equivalent to synchronous)
r = http.get("http://example.com")

# form 2: called inside co (suspend and yield; other coroutines keep running)
c = co http.get("http://example.com")   # returns the coroutine handle immediately
# ... the main coroutine can do other work ...
result = c.result                        # block for the result when needed
```

Server handle example (`http.server` constructs synchronously + dual-mode `Server.serve()`):

```al
s = http.server("127.0.0.1", 8080, handler)  # synchronous: binds and returns the handle
c = co { s.serve() }                          # background service; the main coroutine continues
# or call it directly in the main coroutine: blocks until stop()/process exit (a one-line static server)
#   al 'import http http.server("127.0.0.1", 8080, handler).serve()'
```

The detailed network APIs are in 16.3 (socket) and 16.4 (http); the full blocking/sync function list is in §16.1's mode-annotation convention.

### 14.8 Coroutine States

A coroutine passes through the following states in its lifetime (queryable via `.state`, see 14.2.7):
| State | `.state` value | Description |
|------|-----------------|------|
| `CORO_READY` | `"ready"` | ready, awaiting scheduling (includes coroutines re-queued after slice expiry) |
| `CORO_RUNNING` | `"running"` | currently executing |
| `CORO_SUSPENDED` | `"suspended"` | parked by a `yield` (slice expiry does not enter this state) |
| `CORO_WAITING` | `"waiting"` | waiting on I/O or synchronization (e.g. `tcpRecv`, `waitGroup.wait()`, stdin input) |
| `CORO_DONE` | `"done"` | finished |

### 14.9 yield (Explicit Yield)

`yield` is a statement (not an expression): the current coroutine immediately gives up the rest of its time slice and hands control back to the scheduler. Once other ready coroutines have had their chance, the current coroutine resumes in a later round.

```al
function Worker(id, n) {
  i = 0
  while i < n {
    if i % 10 == 0 { yield }   # yield every 10 iterations
    i = i + 1
  }
  return id * 1000 + i
}

# two coroutines interleave because of the yields
c1 = co Worker(1, 50)
c2 = co Worker(2, 50)
r1 = c1.result   # 1050
r2 = c2.result   # 2050
```

Rules:
- `yield` is a statement and returns no value. The parser accepts `x = yield` syntactically but creates no binding; later uses of `x` raise `NameError`. Do not write that
- After yielding, the coroutine enters the `suspended` state (`.state` returns `"suspended"`) and resumes in a later round
- `yield` in the main coroutine (top-level code) gives up the slice and resumes immediately, usually with no visible effect
- Typical use: computation-heavy loops that would otherwise starve other coroutines

#### 14.9.1 Generator Functions (`yield expr` with a value)

When `yield` is followed on the same line by an expression (`yield expr`), that expression is a produced value and the enclosing function becomes a generator function (the two semantics differ: bare `yield` is always the cooperative coroutine yield above, mutually exclusive with generators):

- Calling a generator function does not run the body: it returns a generator object (`type` name `"generator"`); the body stays suspended at its start awaiting stepwise driving.
- `g.next()` / `next(g)`: drives the body to the next `yield expr` and returns that value; after the body `return`s (or falls off the end), further `next()` raises `StopIteration` (an `Exception` subclass) with the return value folded into the message (`"generator exhausted; return value: X"`).
- `g.iter()` / `iter(g)`: returns the iterable view (`g.iter()` returns the generator itself).
- for-in consumption: both `for v : genObj` and `for v : iter(genObj)` drive the generator step by step; `StopIteration` ends the loop.
- Iterator combinators: `map`/`filter`/`zip`/`enumerate` accept generators via `iter(gen)` (same as other iterator sources).
- `co` exclusion: `co genFn()` is rejected at compile time (a generator is driven stepwise by its caller, not scheduled) with a `TypeError`.
- Argument binding: call-time arguments bind before the first `next()`; `this` binding also applies to method generators (`this` is available inside the generator returned by `obj.genMethod()`).
- Exception propagation: an uncaught exception in the body throws out of the `next()`/iteration site and terminates the generator (subsequent `next()` throws the same exception).
- Blocking bodies are legal: the generator body may perform blocking I/O (e.g. `time.sleep`); `next()` runs the event loop until the next yield point.

```al
function CountTo(n) {
  for i : range(n) {
    yield i            # value yield: the generator's production point
  }
  return "done"
}

g = CountTo(3)
assert(g.next() == 0)
assert(g.next() == 1)

sum = 0
for v : CountTo(4) {  # for-in consumes the generator directly
  sum = sum + v
}
assert(sum == 6)

try {
  g.next()            # exhausted (g above only produced 0 and 1)
} catch e : StopIteration {
  # exhausted; the return value is folded into the exception message
}
```

### 14.10 waitGroup (Coroutine Synchronization)

`waitGroup` provides multi-coroutine synchronization: an internal counter is raised by `add`, lowered by `done`, and `wait` blocks until the counter reaches zero. Created with `waitGroup()`.

```al
function Worker(n, wg) {
  i = 0
  while i < n {
    if i % 20 == 0 { yield }
    i = i + 1
  }
  wg.done()        # decrement the counter when finished
}

wg = waitGroup()   # create a WaitGroup (counter=0)
wg.add(1)          # increment the counter
co Worker(100, wg)
wg.wait()          # blocks until the counter reaches 0
<: "all done"
```

Methods:

| Method | Description |
|------|------|
| `wg.add(n)` | adds n to the counter (n an integer); a negative delta that brings the counter to 0 wakes all waiters; throws `ValueError` when the counter would go below 0 |
| `wg.done()` | decrements the counter by 1; reaching 0 wakes all waiters |
| `wg.wait([timeoutMs])` | blocks the current coroutine until the counter reaches 0; returns immediately when already 0. With `timeoutMs`, expiring before zero → throws `TimeoutError` (timer wake; neither the waiters nor the counter are affected); `wait(0)` is a non-blocking probe (throws when not yet zero); non-int → `TypeError`, negative → `ValueError` |

Rules:
- More `done()` calls than `add()` calls (a negative counter) is a runtime error; a negative `add()` delta pushing below 0 errors too (the crossing-to-zero release path is unaffected)
- Multiple coroutines may wait on the same `waitGroup`
- `add()` may continue after some coroutines started, enabling dynamic work addition
- A negative `add()` delta crossing the counter from positive to 0 (or below) wakes all waiters just like `done()`

### 14.11 Coroutine Limitations

Known limitations of the current coroutine implementation:

| Limitation | Description |
|------|------|
| Shared-variable writes are not atomic | `counter = counter + 1` is a read-modify-write compound; concurrent coroutines may lose increments (see §14.5) |
| Cooperative scheduling | no preemption: coroutines switch only on an explicit `yield`, blocking I/O, or slice-budget exhaustion (a 2ms wall-clock budget, no instruction cap per slice, see §14.3) |
| No signal preemption on Windows | directed preemption (§19.3.1) is POSIX-only; on Windows a timed-out slice ends at the next cooperative yield point, so one slice can occupy up to its full time-slice budget and the granularity is coarser than POSIX. Result/exception/cancel/timeout contracts are unaffected (§14.14) |
| Cancellation is cooperative injection | `c.cancel()` injects `CancelledError` at the next dispatch point (latency <= 1 slice, see 14.2.3); a pure-compute coroutine that never yields only notices the cancellation at its next dispatch point |
| No `send`/`recv` | the handle supports only `.result`/`.done`/`.state`/`.wait`/`.cancel`, with no message passing |
| finally-with-return | the edge case of `return` inside `try/finally` with an active exception is not implemented |
| JIT trace time slices | JIT-traced loops do not consume the slice budget by default; a traced hot loop runs to natural completion within a single dispatched instruction. The back-edge tick mechanism (global counter + yielding side exit) is implemented and verified on ARM64/x86_64 SysV/Win64 hardware, on by default (`AL_JIT_TICK=0` disables); when enabled, traced hot loops are scheduled normally |
| `FILE*` operations are synchronous | file object methods from `fs.open()` (`.read()`/`.write()` etc.) are synchronous and do not yield (a glibc `FILE*` thread-affinity limitation) |

---

### 14.12 channel and channelSelect

`channel(cap=0)` creates a channel (inter-coroutine message passing). `cap=0` is unbuffered (send and receive must rendezvous); `cap > 0` is a FIFO buffered channel. The channel value's type name is `channel`.

| Method/property | Description |
|--------|------|
| `ch.send(v)` | send: with a waiting receiver → direct handoff; buffer not full → enqueue; otherwise park the current coroutine. send after close throws `ChannelClosedError` |
| `ch.recv()` | receive: buffered/waiting sender → take the value; empty and open → park; closed and drained → throws `ChannelClosedError`. FIFO holds across parked senders: a parked sender's value is delivered before anything sent after it (when a receive frees a buffer slot, the oldest parked sender's value moves to the buffer tail in FIFO order and is never starved by later senders) |
| `ch.tryRecv()` | non-blocking receive returning `[value, ok]`; ok=false means closed and drained; never parks |
| `ch.close()` | close: wakes all waiters (parked receivers drain the buffer then get `ChannelClosedError`; parked senders get `ChannelClosedError`); repeated close is idempotent |
| `ch.len` | buffered element count (read-only property) |
| `ch.closed` | whether closed (read-only property) |

`channelSelect(cases[, timeoutMs])`: multi-way readiness selection. `cases` is a list whose items are `[ch, "recv"]` or `[ch, "send", value]`; returns `[index, value]` (the ready case's index and value; the value of a send case is void); timeout returns `[-1, void]`. Readiness scans in registration order; with no ready case, waiters register on each case's channel and the coroutine parks (rendezvous participation: the completing side hands off directly and wakes the select, with no polling). With a timeout, one timer is armed for the true remaining time; without one, no timer is armed; a fully-asleep state (no timers, no I/O, no runnable coroutine) is the §14.3 all-asleep deadlock, reported by the quiescent-pump watchdog. Rendezvous completion is irrevocable: a handoff that entered a select entry necessarily commits. The outbound completion (a send case taken by a receiver) wins over an inbound handoff (preserving the observable "send case commits first" under the polling model), with the rest in registration order; uncommitted inbound values join the channel's delivery-ordered orphan queue - `recv`, `tryRecv` and `channelSelect` drain that queue before the buffer, and `ch.len` counts it (a value delivered to a receiver that is cancelled before it resumes never lands behind a later send). No value is lost. select does not rendezvous with its own cases (a same-channel recv+send pair needs a third party or buffer space).

```al
ch = channel(2)
function Producer(ch, n) {
  for i : range(n) {
    ch.send(i)
  }
  ch.close()
}
p = co Producer(ch, 5)
for x : range(5) {
  v = ch.recv()
}
p.wait(5000)
assert(ch.closed)
```

### 14.13 mutex, atomic, and coScope

`mutex()` / `atomic(v=0)` / `coScope()` provide critical sections, atomic operations, and structured concurrency (naming follows `waitGroup`'s lowercase style). All are object values with `type().name` of `"mutex"`/`"atomic"`/`"coScope"`/`"waitGroup"` (the same naming contract as §14.12's `"channel"` and §14.9.1's `"generator"`).

### 14.13.1 mutex()

A non-reentrant mutex with FIFO ownership transfer: `unlock()` hands ownership directly to the head waiter (whose re-dispatch merely verifies ownership).

| Method | Description |
|--------|------|
| `m.lock()` | lock; already locked → parks the current coroutine until acquired (a blocking call from the main coroutine → RuntimeError) |
| `m.unlock()` | unlock; a non-holder call → RuntimeError |
| `m.tryLock()` | returns a bool immediately, never parks |

Frame-unwind release contract: `lock()` registers its holding on the acquiring frame; only when that frame is discarded by exception unwinding (a caught RuntimeError crossing the critical section) is the registered mutex automatically released during unwinding (FIFO transfer to the head waiter, or freed when no waiter); a dead holder cannot wedge the lock permanently. A normal return does not release: a lock acquired inside a helper frame may legitimately outlive that frame (the caller runs the critical section and `unlock()`s); releasing on return would strip the critical section of its protection.

### 14.13.2 atomic(v=0)

An int-only atomic cell. Within one VM it is a plain field; under M:N it maps to `std::atomic<int64_t>` (acquire/release semantics reserved for documentation).

| Method | Description |
|--------|------|
| `a.get()` / `a.set(v)` | atomic read/write |
| `a.add(n)` | atomic add, returning the old value (fetch-add) |
| `a.swap(v)` | atomic swap, returning the old value |
| `a.cas(old, new)` | compare-and-swap, returning a bool |

### 14.13.3 coScope()

A structured-concurrency scope: `run(fn)` starts a child coroutine (fn takes no extra arguments; capture state via closures) and registers it; `wait([timeoutMs])` joins all children and returns the result list in run order. Fail-fast: any child fault cancels the rest (via the same mechanism as `c.cancel()`, see 14.2.3) and rethrows the first fault idempotently at `wait`; a timeout cancels all and throws `TimeoutError`.

### 14.13.4 coroutines()

`coroutines()` returns the coroutine handles currently tracked by the scheduler (excluding the main coroutine and completed ones), for introspection with `.state`/`.done`. It includes ready/suspended coroutines and parked coroutines (WAITING on channel/mutex/waitGroup/select/sleep/native I/O/result waits); leaked coroutines (permanently parked on a primitive with no waker) become observable this way. A currently executing coroutine may be briefly absent from the snapshot (snapshot semantics, not an atomic enumeration). In parallel mode, coroutines in the scheduler queues are merged in as well.

### 14.14 The Parallel Runtime (Execution Forms and Promotion Semantics)

`AL_CO_MN` selects the execution form (three forms side by side, see the environment-variable table): single (`0`, one executor), lazy (`1`/unset, the default), eager (`2`, full pool at startup). `AL_CO_MAXPROCS` caps the pool (total executors, main thread included; unset/0 = hardware core count).

Lazy promotion semantics (the default form): the runtime starts with a single executor; the first coroutine creation (the `co` instruction family and `coScope.run(fn)`, the only two coroutine-creation entry points in the language, both funneling into one runtime function) promotes the executor count to the cap N at a quiescent point. The soundness argument: before promotion only the main thread executes ALang, so any creation entry point necessarily runs inside a main-thread slice, so the promotion point is provably quiescent to the scheduler; `totalWorkers_` growth publishes under the scheduler mutex, serialized atomically with the barrier-quorum arithmetic; GC rounds suspended at the promotion moment merely wait for the new workers to reach their loop tops, needing no special handling. Promotion is one-way (no demotion after parallelism); with `AL_CO_MAXPROCS=1` promotion is a no-op.

Parallel-semantics boundaries (the eager form applies from startup; the lazy form from promotion; both run the same parallel-runtime code): coroutines execute across N threads: the main thread acts as coordinator (event loop, I/O completion callbacks, fill-in execution) while N-1 workers run coroutine slices on a shared GC heap. The semantic contract:

- Scheduling transparency: the coroutine result/exception/cancel/timeout contracts (14.2, 14.6) are unchanged in parallel mode; faults rethrow idempotently via `.result`, and an unobserved fault does not terminate the process until observed (still handled as an unhandled error at process exit).
- Synchronization primitives are thread-safe: channel/mutex/atomic/waitGroup/coScope are internally serialized; `atomic` maps to true atomic operations. Cross-coroutine data races remain the user's responsibility (§14.5): concurrent read/write of runtime containers (list/dict/set/object attributes) is undefined behavior.
- Module-level variables: extern read/write visibility synchronizes through module-namespace attributes (the main coroutine refreshes at slice boundaries and wait points); read-modify-write compounds are still not atomic (§14.5); arbitrate with mutex/atomic.
- GC: in parallel mode, collection runs at safepoints (all executing threads at coroutine boundaries) with a pause bounded by one slice; native threads' reference-count releases merge lazily during sweep.
- v1 limitations: native module calls serialize coarsely across workers (shared per-call API fields); stdin reads (`input()`/`readLine()`/`>:`) in a non-main coroutine park and wait (the coroutine suspends until stdin is ready, no busy-waiting); generator bodies doing blocking I/O can only be driven from the main coroutine;
  concurrent read/write of coroutine-object attribute containers is undefined (see above).

---

**Part 3 · Standard Library**

---

## 15. Built-in Functions

Built-ins are global capabilities callable without any import: type queries and conversions, container and iteration helpers, I/O, dynamic evaluation, and graph computation.

### 15.1 The type() Built-in

`type(x)` returns a type descriptor (`SlotTypeType`) for runtime type checks:

```al
t = type(42)
<: t.name          # "int"

<: type("hello").name  # "str"
<: type(b"hi").name    # "bytes"
<: type([1,2,3]).name  # "list"
<: type({1,2,3}).name  # "set"
<: type({"a":1}).name  # "dict"
<: type(true).name     # "bool"

# a user class instance returns its class name (same as exceptions, see §8.3.1)
class Point {
  x = 10
}
p = Point()
<: type(p).name      # "Point"
<: type(Point).name  # "class" (the class object itself)

# type comparison
if type(x) == type(42) {
  <: "x is an int"
}
```

### 15.2 Built-in Functions

Built-ins (intrinsics) are available globally without `import`. All built-ins throw `TypeError` on type/argument errors; specific failures (e.g. an `assert` failure) throw the corresponding exception subclass. There is no built-in file-open alias: always `import fs` and use `fs.open(...)` (a bare `open(...)` raises a guiding `NameError`).

##### Function Overview

| Category | Function | Signature | Description |
| --- | --- | --- | --- |
| Conversion | `bool(x)` | `(any) -> bool` | to bool; 0/0.0/empty string/empty bytes/void/empty container → `false`, everything else `true` |
| Conversion | `int(x)` | `(any) -> int` | to int; float truncates, bool→0/1, str parses strictly: it accepts only a single integer literal; the `0x`/`0b`/`0o` prefixes select the base and anything else is decimal (`"0755"`→755, no implicit octal); trailing garbage/invalid digits/unknown prefix forms raise `ValueError` (leading/trailing whitespace tolerated); values outside `[-2^63, 2^63-1]` (any base) raise `ValueError` uniformly (strtol ERANGE semantics, no wrapping) |
| Conversion | `float(x)` | `(any) -> float` | to float; int/bool convert directly, str parses strictly: a single float literal (decimal/scientific, including `inf`/`nan`, whitespace tolerated); trailing garbage/incomplete forms raise `ValueError`; **numeric boundaries**: underflow (e.g. `"1e-400"`) parses to `0.0` and subnormals (e.g. `"1e-323"`) parse normally per IEEE 754 (strtod semantics), while overflow (e.g. `"1e309"`) raises `ValueError` (matching §2.2's rejection of out-of-range source literals) |
| Conversion | `str(x)` | `(any) -> str` | to str (the built-in `ToString()`; bytes decode as UTF-8 with invalid bytes replaced by U+FFFD) |
| Conversion | `bytes(x)` | `(str\|bytes) -> bytes` | str encodes to bytes as UTF-8; bytes return as-is |
| Conversion | `void()` | `() -> void` | returns void (for explicit empty assignment and unconstrained annotations) |
| Conversion | `fstr(...)` | `(...any) -> str` | concatenates every argument's `ToString()` (no `{...}` interpolation; use `%"..."` literals for that) |
| Conversion | `tensor(list)` | `(list) -> tensor` | builds a tensor from a list (RUN_TENSOR builds only, see §15.4) |
| Conversion | `tensor(a)` | `(ndarray) -> tensor` | builds a tensor from an ndarray (the `array` module's ndarray, see §16.6; RUN_TENSOR builds only, see §15.4) |
| Collection construction | `list(...)` | `(...any) -> list` | builds a list from the arguments |
| Collection construction | `dict(k, v, ...)` | `(any, any...) -> dict` | builds a dict from key-value pairs (an odd argument count raises `TypeError`) |
| Collection construction | `set(...)` | `(...any) -> set` | builds a set from the arguments (auto-dedup) |
| Weak reference | `weakref(x)` | `(obj\|str\|bytes\|coro\|iter\|fn) -> weakref` | weak reference (holds no refcount unit, see §15.5); the target must be an object/string/bytes/coroutine/iterator/function (graphs and class values included), otherwise `TypeError` |
| Weak reference | `WeakKeyDict()` / `WeakValueDict()` / `WeakDict()` / `WeakSet()` | `() -> container` | weak containers (keys / values / both / members held weakly, see §15.5); take no arguments |
| Types and attributes | `type(x)` | `(any) -> TypeDesc` | type descriptor; `.name` gives the type name |
| Types and attributes | `isinstance(x, t)` | `(any, TypeDesc) -> bool` | whether `x` is an instance of `t` or a subclass |
| Types and attributes | `hasattr(obj, name)` | `(any, str) -> bool` | whether the object has the attribute |
| Types and attributes | `getattr(obj, name, default)` | `(any, str[, any]) -> any` | reads an attribute; the two-arg form raises `AttributeError` when absent, the three-arg form returns `default`; external `_`-private access raises `AttributeError` (the default form returns `default`, so nothing leaks) |
| Types and attributes | `setattr(obj, name, val)` | `(any, str, any) -> void` | sets an attribute; external writes to `_`-private members raise `AttributeError` |
| Types and attributes | `delattr(obj, name)` | `(any, str) -> void` | deletes an attribute; external deletes of `_`-private members raise `AttributeError` |
| Types and attributes | `callable(x)` | `(any) -> bool` | whether callable (function/class) |
| Types and attributes | `dir(obj)` | `(any) -> list[str]` | lists all attribute names; external enumeration excludes `_`-private names; exception objects list the attribute names of §8.3.3 plus the typed extension attributes they carry |
| Types and attributes | `vars(obj)` | `(any) -> dict` | the object's attribute dict; external enumeration excludes `_`-private names |
| Types and attributes | `traceback(e)` | `(any) -> str` | the caught exception's call chain as a string, in the uncaught-report format (see §8.1.7); an exception value renders its recorded chain, a raw thrown value renders the chain recorded when its exception was caught, and an empty string when none applies |
| Numeric | `abs(x)` | `(int\|float) -> int\|float` | absolute value (type preserved) |
| Numeric | `min(*args)` / `min(arr)` | `(...num) -> num` or `(list) -> num` | minimum (variadic or a single list; int+int→int, mixed→float) |
| Numeric | `max(*args)` / `max(arr)` | `(...num) -> num` or `(list) -> num` | maximum (same parameter forms and type rules as `min`) |
| Numeric | `sum(arr, start)` | `(list[, num=0]) -> num` | sum (accumulates from `start`) |
| Numeric | `hash(x)` | `(any) -> int` | hash value (used internally by dict/set) |
| Numeric | `id(x)` | `(any) -> int` | object identity (address or pointer) |
| Numeric | `hex(n)` | `(int) -> str` | hex string (e.g. `"0xff"`) |
| Numeric | `oct(n)` | `(int) -> str` | octal string (e.g. `"0o17"`) |
| Numeric | `bin(n)` | `(int) -> str` | binary string (e.g. `"0b1010"`) |
| Iteration | `len(x)` | `(any) -> int` | length (str codepoints, bytes count, container elements; equivalent to the `.len` property) |
| Iteration | `range(n)` / `range(s, e[, step])` | `(int[, int[, int]]) -> list` | integer list (half-open; step=0 raises `ValueError`) |
| Iteration | `iter(x)` | `(any) -> iterator` | gets an iterator |
| Iteration | `next(it)` | `(iterator) -> any` | next element; exhaustion raises `StopIteration` |
| Iteration | `enumerate(arr, start)` | `(list[, int=0]) -> iterator` | yields `[index, element]` pairs |
| Iteration | `zip(*arrs)` | `(...list) -> iterator` | combines lists positionally, yielding tuples (lists) |
| Iteration | `map(fn, *arrs)` | `(function, ...list) -> iterator` | applies `fn` to corresponding elements, yielding results (coexists with the `arr.map` method) |
| Iteration | `filter(fn, arr)` | `(function, list) -> iterator` | yields elements for which `fn` is true |
| Iteration | `sorted(arr, key, reverse)` | `(list[, function[, bool=false]]) -> list` | returns a new sorted list (original untouched) |
| Iteration | `reversed(arr)` | `(list) -> iterator` | reverse iterator (not in-place; unlike `arr.reverse()`) |
| Iteration | `any(x)` | `(any) -> bool` | `list`: true if any element is truthy (empty list → `false`); non-list values return their truthiness |
| Iteration | `all(x)` | `(any) -> bool` | `list`: true if all elements are truthy (empty list → `true`); non-list values return their truthiness |
| I/O | `print(...)` | `(...any) -> void` | variadic output to stdout (space-separated, no trailing newline) |
| I/O | `println(...)` | `(...any) -> void` | like `print` with a trailing newline |
| I/O | `eprint(...)` | `(...any) -> void` | variadic output to stderr |
| I/O | `readLine(prompt)` | `([str]) -> str\|void` | reads a line (optional prompt); a line ends at a line terminator only, never at a write boundary: bytes arriving in chunks from a pipe, pseudo-terminal or console are joined, and an unterminated fragment waits for the rest of its line instead of standing as a line of its own; on the Windows console navigation keys such as the arrows are not line text (their sequences are readable through `readRaw`); the result **does not include the line terminator** (`\n` and `\r\n` are both stripped; a fragment still unterminated when the stream ends returns as-is); EOF returns void |
| I/O | `input(prompt)` | `([str]) -> str\|void` | reads a line and returns its text, always as a str; the content is not parsed; an empty line returns the empty string (distinct from EOF's void); EOF returns void |
| I/O | `readRaw(n)` | `(int) -> str\|void` | reads n bytes from stdin; EOF returns void. Each call returns exactly the bytes already available; a single-byte read never returns an empty string and never loses consumed bytes; the result may carry raw bytes (semantics in §10.1's raw-byte rules) |
| I/O | `setRawMode(b)` | `(bool) -> void` | enables/disables terminal raw mode; enabling clears the line-discipline input translation bits (the cfmakeraw input set: ICRNL/INLCR/IGNCR/IXON etc.) and `ICANON`/`ECHO`/`ISIG`, so key bytes arrive verbatim (Enter=CR `0x0d` is not rewritten to LF); a no-op on non-tty stdin |
| I/O | `feedInput(s)` | `(str\|void) -> void` | pre-feeds the input queue; a call holding more than one character is one complete input record: a line reader takes it as the end of a line even without a terminator, and a feed holding several terminators returns its lines in turn; a single-character call is a keystroke fragment that joins the line the following input continues; `void` **closes the input stream** (EOF: `readRaw`/`readLine`/`input` return void, the typed slot `>:x` raises `EOFError`); `""` is an empty data item (invisible to the reader, not EOF) |
| I/O | `format(x, spec)` | `(any, str) -> str` | formats a value per the format specifier (e.g. `format(3.14, ".2f")` → `"3.14"`) |
| Control flow | `exit(code)` | `(int=0) -> void` | throws `SystemExit` to terminate (catchable, allowing cleanup then rethrow) |
| Control flow | `registerExitHandler(fn)` | `(function) -> void` | registers a process-exit hook (runs on all three exit paths in reverse registration order, i.e. LIFO) |
| Control flow | `assert(cond, msg)` | `(any[, str]) -> void` | assertion (truthy check: falsy values fail, a real bool is not required); failure throws `AssertionError` (default message `assertion failed, got <value>`) |
| Control flow | `eval(code, globals, locals)` | `(str[, dict[, dict]]) -> any` | evaluates an expression dynamically (globals/locals are isolated sandboxes and do not touch the calling scope; compile failures throw a catchable `RuntimeError`, see the eval details below); a code string containing a NUL byte throws `ValueError` and no part of it runs |
| Control flow | `exec(code, globals, locals)` | `(str[, dict[, dict]]) -> void` | executes code dynamically (same sandbox semantics as `eval`; a code string containing a NUL byte throws `ValueError`) |
| Control flow | `reload(name)` | `(str) -> module` | recompiles and re-executes an imported module and returns its namespace; the structure check and the failure rollback are described under "Module Hot Reload" in this section |
| Control flow | `waitGroup()` | `() -> waitGroup` | creates a WaitGroup primitive (see §14.10) |
| Characters | `chr(n)` | `(int) -> str` | Unicode codepoint → UTF-8 string (0-0x10FFFF; out of range and the UTF-16 surrogate range 0xD800-0xDFFF raise `ValueError` - surrogates have no UTF-8 encoding) |
| Characters | `ord(s)` | `(str) -> int` | first character → Unicode codepoint |
| String form | `repr(x)` | `(any) -> str` | unambiguous representation (quotes strings, etc.); floats match `str` and use the shortest round-tripping form |

---

##### Conversion Functions

| Function | Signature | Behavior |
|---|---|---|
| `bool(x)` | `(any) -> bool` | 0/0.0/empty string/empty bytes/void/empty container → `false`; everything else `true` |
| `int(x)` | `(any) -> int` | float truncates; bool→0/1; str strict parse (integer literal: `0x`/`0b`/`0o` prefixes select the base, otherwise decimal: `"0755"`→755 with no implicit octal; leading/trailing whitespace tolerated); trailing garbage, invalid digits, unknown prefix forms (e.g. `"12abc"`, `"0z1"`, `"0x"`) raise `ValueError`; values outside `[-2^63, 2^63-1]` (any base) raise `ValueError` uniformly (no wrapping) |
| `float(x)` | `(any) -> float` | int→float; bool→0.0/1.0; str strict parse (a single float literal including `inf`/`nan`, whitespace tolerated; trailing garbage raises `ValueError`); underflow (`"1e-400"`) → `0.0`, subnormals parse normally (strtod semantics), overflow (`"1e309"`) raises `ValueError` |
| `str(x)` | `(any) -> str` | built-in `ToString()`; bytes → UTF-8 decode (invalid bytes replaced by U+FFFD) |
| `bytes(x)` | `(str\|bytes) -> bytes` | str→UTF-8 encoding; bytes return as-is |
| `void()` | `() -> void` | returns void (explicit empty assignment, unconstrained annotations) |
| `fstr(...)` | `(...any) -> str` | concatenates all arguments' `ToString()` (no `{...}` interpolation; use `%"..."` literals per §2.4) |
| `tensor(list)` | `(list) -> tensor` | builds a tensor from a list (RUN_TENSOR builds only, see §15.4) |
| `tensor(a)` | `(ndarray) -> tensor` | builds a tensor from an ndarray (`a` from the `array` module, see §16.6; RUN_TENSOR builds only, see §15.4) |

array ↔ list conversion (`array` is the `array` module's ndarray; full API in §16.6):

| Function/Method | Signature | Description |
|---|---|---|
| `array.ndarray(list)` | `(list) -> ndarray` | list → array (needs `import array`; elements become `float64`) |
| `a.toList()` | `() -> list` | array → list (nested list with `float` elements) |

Exceptions: `TypeError` (argument type/count mismatch); `ValueError` (`int`/`float` string parse failure)

Examples:
```al
<: bool(0)           # false
<: bool([])          # false (empty container)
<: bool("x")         # true
<: int(3.7)          # 3 (truncation)
<: int("0x1F")       # 31 (hex)
<: int("017")        # 17 (decimal; implicit octal removed — use the 0o prefix for octal)
<: float("2.5")      # 2.5
<: str(42)           # "42"
<: bytes("hi")       # b"hi"
<: bytes(b"x")       # b"x" (as-is)
```

##### Collection Constructors

| Function | Signature | Description |
|---|---|---|
| `list(...)` | `(...any) -> list` | builds a list from the arguments |
| `dict(k, v, ...)` | `(any, any...) -> dict` | builds a dict from key-value pairs (the count must be even) |
| `set(...)` | `(...any) -> set` | builds a set from the arguments (auto-dedup) |

Exceptions:
- odd `dict` argument count: `TypeError`
- unsupported key/element types for `dict`/`set` (e.g. a nested list): `TypeError`

##### Type and Attribute Functions

| Function | Signature | Description |
| --- | --- | --- |
| `type(x)` | `(any) -> TypeDesc` | type descriptor; `.name` returns the type name |
| `isinstance(x, t)` | `(any, TypeDesc) -> bool` | whether `type(x)` is `t` or a subclass |
| `hasattr(obj, name)` | `(any, str) -> bool` | whether the object has the attribute |
| `getattr(obj, name, default)` | `(any, str[, any]) -> any` | reads an attribute; the two-arg form raises `AttributeError` when absent, the three-arg form returns `default` |
| `setattr(obj, name, val)` | `(any, str, any) -> void` | sets an attribute (external writes to `_`-private members raise `AttributeError`) |
| `delattr(obj, name)` | `(any, str) -> void` | deletes an attribute (external deletes of `_`-private members raise `AttributeError`) |
| `callable(x)` | `(any) -> bool` | whether callable (function/class) |
| `dir(obj)` | `(any) -> list[str]` | lists attribute names (external enumeration strips `_`-private names); exception objects list the attribute names of §8.3.3 plus the typed extension attributes they carry |
| `vars(obj)` | `(any) -> dict` | the attribute dict (external enumeration strips `_`-private names) |
| `traceback(e)` | `(any) -> str` | the caught exception's call chain as a string (see §8.1.7); an empty string when none was recorded |

Examples:
```al
<: type(42).name             # "int"
<: isinstance(42, int)       # true (assuming int is a type)
<: isinstance("x", str)     # true
<: hasattr(obj, "name")     # true if obj.name exists
v = getattr(obj, "name", "default")
setattr(obj, "age", 30)
<: callable(SomeFunc)       # true
```

##### Numeric Functions

| Function | Signature | Description |
| --- | --- | --- |
| `abs(x)` | `(int\|float) -> int\|float` | absolute value; type preserved |
| `min(*args)` / `min(arr)` | `(...num) -> num` or `(list) -> num` | variadic or a single list; int+int→int, mixed→float |
| `max(*args)` / `max(arr)` | `(...num) -> num` or `(list) -> num` | same as `min` |
| `sum(arr, start)` | `(list[, num=0]) -> num` | sum |
| `hash(x)` | `(any) -> int` | hash (used internally by dict/set) |
| `id(x)` | `(any) -> int` | object identity (address or pointer) |
| `hex(n)` | `(int) -> str` | hexadecimal (`"0xff"`) |
| `oct(n)` | `(int) -> str` | octal (`"0o17"`) |
| `bin(n)` | `(int) -> str` | binary (`"0b1010"`) |

Behavior:
- `min`/`max` accept variadic and `min(arr)` forms
- `abs` preserves the input type

##### Iteration Functions

| Function | Signature | Description |
| --- | --- | --- |
| `len(x)` | `(any) -> int` | length (str codepoints, bytes count, container elements) |
| `range(n)` / `range(s, e[, step])` | `(int[, int[, int]]) -> list` | integer list |
| `iter(x)` | `(any) -> iterator` | gets an iterator |
| `next(it)` | `(iterator) -> any` | next element; exhaustion raises `StopIteration` |
| `enumerate(arr, start)` | `(list[, int=0]) -> iterator` | yields `[i, v]` |
| `zip(*arrs)` | `(...list) -> iterator` | yields multi-list tuples (lists) |
| `map(fn, *arrs)` | `(function, ...list) -> iterator` | the global map (coexists with the `arr.map` method) |
| `filter(fn, arr)` | `(function, list) -> iterator` | the global filter |
| `sorted(arr, key, reverse)` | `(list[, function[, bool=false]]) -> list` | returns a new sorted list (original untouched) |
| `reversed(arr)` | `(list) -> iterator` | reverse iterator (unlike the in-place `arr.reverse()`) |
| `any(x)` | `(any) -> bool` | `list`: true if any element is truthy (empty list → `false`); non-list values return their truthiness; an argument count other than 1 raises `TypeError` |
| `all(x)` | `(any) -> bool` | `list`: true if all elements are truthy (empty list → `true`); non-list values return their truthiness; an argument count other than 1 raises `TypeError` |

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `StopIteration` | `next` exhausted the iterator |
| `ValueError` | `range` step=0 |

Examples:
```al
<: len("hello")              # 5 (codepoints)
<: len([1,2,3])              # 3
<: range(5)                  # [0, 1, 2, 3, 4]
<: range(0, 10, 2)           # [0, 2, 4, 6, 8]

for pair : enumerate(["a", "b", "c"]) {
  <: pair[0] + ": " + pair[1]  # "0: a", "1: b", "2: c"
}

for items : zip([1, 2], ["a", "b"]) {
  <: items  # [1, "a"], [2, "b"]
}

squared = list(map(function(x) { return x*x }, [1,2,3]))
<: squared  # [1, 4, 9]

evens = list(filter(function(x) { return x % 2 == 0 }, [1,2,3,4]))
<: evens  # [2, 4]

<: sorted([3, 1, 2])         # [1, 2, 3] (a new list)
<: sorted([3, 1, 2], reverse=true)  # [3, 2, 1]
```

##### I/O Functions

| Function | Signature | Description |
| --- | --- | --- |
| `print(...)` | `(...any) -> void` | variadic output to stdout; space-separated, no trailing newline |
| `println(...)` | `(...any) -> void` | print + newline |
| `eprint(...)` | `(...any) -> void` | output to stderr |
| `readLine(prompt)` | `([str]) -> str\|void` | optional prompt; **does not include the line terminator** (`\n` and `\r\n` are both stripped); EOF returns void |
| `input(prompt)` | `([str]) -> str\|void` | returns the text of the line read, always as a str; the content is not parsed; an empty line returns the empty string; EOF returns void; optional prompt |
| `readRaw(n)` | `(int) -> str\|void` | reads n bytes; EOF returns void; a single-byte read never returns an empty string nor loses bytes, and the result may carry raw bytes (§10.1) |
| `setRawMode(b)` | `(bool) -> void` | enables/disables terminal raw mode; enabling clears the line-discipline input translation bits (the cfmakeraw input set: ICRNL/INLCR/IGNCR/IXON etc.) and `ICANON`/`ECHO`/`ISIG`, so key bytes arrive verbatim (Enter=CR `0x0d` not rewritten to LF); a no-op on non-tty stdin |
| `feedInput(s)` | `(str\|void) -> void` | pre-feeds the queue; `void` closes the input stream (EOF); `""` is an invisible empty data item |
| `format(x, spec)` | `(any, str) -> str` | formats (e.g. `format(3.14, ".2f")` → `"3.14"`) |

Behavior:
- `print` is variadic, space-separated; keyword arguments unsupported
- `input` returns a str and does not parse the content; EOF returns void
- `readLine` supports a prompt (prints it, then reads)

Examples:
```al
print("hello", "world")       # "hello world"
println("line")                # "line\n"
eprint("error msg")           # to stderr

name = input("Enter name: ")  # returns str
age = int(input("Enter age: "))    # convert explicitly when a number is needed

<: format(3.14159, ".2f")    # "3.14"
```

> `open` is not a built-in: calling it directly raises `NameError` (`open() is not a builtin; import fs and use fs.open(...)`). All file operations go through `fs.open(...)` (see §16.7).

##### Control-Flow Functions

| Function | Signature | Description |
| --- | --- | --- |
| `exit(code)` | `(int=0) -> void` | **throws `SystemExit`** (rather than `std::exit`); uncaught, it terminates the process |
| `registerExitHandler(fn)` | `(function) -> void` | registers a process-exit hook: all three exit paths (normal main-module return, `exit()`/`sys.exit()`, uncaught exceptions) run registered hooks first; each hook is capped at 2s wall-clock in gated mode (cut off and reported on stderr, see §20); registration itself is denied by the gate (`--allow-exit-handler` grants it) |
| `assert(cond, msg)` | `(any[, str]) -> void` | truthy check: accepts any value (a real bool not required); falsy values fail; failure throws `AssertionError` (default message `assertion failed, got <value>`, with the source `^~~~` span, catchable via `try/catch`) |
| `eval(code, globals, locals)` | `(str[, dict[, dict]]) -> any` | dynamic evaluation; `globals`/`locals` are isolated sandboxes and never touch the calling scope; **a compile failure throws a catchable `RuntimeError`** (message prefix `eval: syntax error:`, positioned at the call site; the compiler also prints a caret diagnostic), runtime errors throw as normal exceptions |
| `exec(code, globals, locals)` | `(str[, dict[, dict]]) -> void` | dynamic execution; same sandbox semantics and compile-failure behavior as `eval` |
| `reload(name)` | `(str) -> module` | recompiles and re-executes an imported module; `name` is the module name or the source file path (see "Module Hot Reload" below); returns the module namespace, and keeps the previous revision when the reload fails |
| `waitGroup()` | `() -> waitGroup` | the WaitGroup primitive (see §14.10) |

Exceptions:

| Exception | Trigger |
|---|---|
| `SystemExit` | an `exit` call |
| `AssertionError` | `assert` failure (`cond` falsy) |
| `TypeError` | argument type mismatch (including a non-function argument to `registerExitHandler`) |

Note: `eval`/`exec` compile failures throw a catchable `RuntimeError` (`exec`'s prefix is `exec: syntax error:`; the compiler prints the caret diagnostic first but does not exit wholesale); their runtime errors likewise throw as normal exceptions (e.g. evaluating `1/0` throws `ZeroDivisionError`). Syntax slips in dynamic code therefore never silently degrade to a void return.

Behavior:
- `exit` throws `SystemExit`, allowing try/finally cleanup
- `assert` accepts any value (a `SlotBool` is not required)
- `assert` failure throws `AssertionError`
- `registerExitHandler(fn)`: `fn` must be a function, otherwise `TypeError`

Examples:
```al
assert(x > 0)                  # truthy check
assert(x > 0, "x must be positive")

try {
  doWork()
  exit(0)
} catch e : SystemExit {
  cleanup()
  throw  # propagate the exit code
}
```

##### Module Hot Reload (reload)

`reload(name)` recompiles and re-executes a module that has already been imported. `name` is the module name used by the `import` statement, or the module's `.al` source file path.

The argument resolves in two forms, both under the import lock:

1. The exact module name is tried first. A module name is the canonical name the `import` statement uses: a path relative to the entry directory, `/` as the separator, `..` segments encoded as `__alc_parent_dir__` (see §13.1, §21.7.2).
2. When the name does not match and the argument looks like a path (it contains `/` or ends with `.al`), it is treated as a source file path: absolute paths canonicalize directly; relative paths resolve against the process working directory, the same rule the `fs` module uses; the canonicalized path is matched against the recorded source files of the loaded modules. A path without the `.al` suffix is tried as-is and then with the suffix appended.
3. An argument with literal `..` segments written the way an import statement writes them (such as `../ext/plug`) resolves as an entry-relative module name - the same module `import ../ext/plug` names.
4. A bare module name that no loaded module carries resolves the way an import of that spelling would: the entry file's directory first, then the module search path (§13.1.13). When the source file it finds belongs to a loaded module, that module is reloaded. Modules imported from outside the entry tree are therefore reloadable by the spelling their import statement used: `import plug` through `AL_MODULE_PATH` reloads with `reload("plug")`, and a source module under a `--code` entry reloads by its bare name. Native modules have no `.al` source, so this step finds nothing and they keep raising `is not loaded`.

The path form spares the caller the module-name encoding rules, for example passing a source-change path reported by `fs.waitChange` straight to `reload`:

```al
p = fs.waitChange(watchId)
if str(p).endsWith(".al") {
    reload(p)
}
```

The overall flow matches Python's `importlib.reload`: the module is recompiled, its body runs again against the existing module namespace, and the namespace object stays the same. The two differ in how assignments to existing names behave: a Python module body overwrites the existing value, while ALang keeps the existing value.

A reload proceeds in the following order. When one of the first two steps fails, nothing that already exists is changed:

1. The module is recompiled from its source file.
2. Every class is compared between the old and the new revision. A change in the names or the order of attributes, in the set of methods, in the set of accessors, in the set of `weak` attributes, or in the list of base classes counts as a structural change.
3. The new revision's code is installed, and the module body runs again against the existing module namespace.

While the body runs again:

- Definitions of functions, classes, and graphs take effect: the corresponding names in the namespace refer to the definitions of the new revision.
- An assignment to a name that already exists in the namespace leaves the namespace at the previous value. The assignment takes effect only within the current run of the module body: later reads in the body see the new value, and the value is not written back to the namespace.
- An assignment to a name that does not exist in the namespace makes the namespace create the name and store the value.
- A name that the module body does not assign reads the existing value from the namespace. A change to the object such a name refers to is kept, for example appending an element to an existing list.
- Side effects that do not go through a name run again, for example output, file writes, and function calls.

A body-level `registerExitHandler` registration is revoked per generation: a reload revokes the previous module body's exit-handler registrations before re-running the body, so the re-executed registration replaces rather than accumulates - after any number of reloads, each live registration runs exactly once at exit. When the re-run fails and rolls back, the failed execution's registrations are revoked too. Exit handlers registered outside a module body (user code, function bodies) are unaffected by reloads.

```al
# module lib.al, whose body has already run once at the first import
loads = 0          # the namespace already holds loads, so it keeps the previous value
fresh = []         # the namespace has no fresh, so it creates the name
```

`reload` returns the module namespace object. It is the same object that the `import` binding holds.

After a reload:

- A function called through the module namespace uses the new code, for example `m.f()`.
- A module that bound the function value directly at import time (`import m.f`) still holds the function object of the previous revision.
- An instance created before the reload belongs to the class of the previous revision and keeps using the methods of the previous revision.
- Functions that are executing, and closures that hold an old function object, keep running the old code.

When the module body throws during the re-execution, the exception propagates to the call site of `reload`. The namespace is restored to its contents from before the reload, the previous revision stays in effect, and the module can still be imported.

The following conditions raise `RuntimeError` without changing anything:

| Condition | Text contained in the message |
| --- | --- |
| The module has not been imported, `name` is the entry script, or `name` is a native module | `module '<name>' is not loaded` |
| A path-form argument matches no loaded module's source file | `no loaded module matches source path` |
| The module has no source file and exists only in pre-compiled form | `no source file recorded` |
| The module was imported through an `import` with initializer arguments | `has no live namespace` |
| The module body is executing, including a reload of the module from inside its own body | `cannot reload itself` or `is still initializing` |
| The source file has a syntax error | `reload: syntax error` |
| The source file fails to compile | `reload: compile error` |
| The structure of a class changed | `changed structurally` |
| A whole class present in the old version is missing from the new one | `was removed` (a deleted class is a structural change and requires a restart too) |

One restriction: the paths `fs.waitChange` returns include the directory itself (macOS directory-form events) and non-module files; the caller filters by the `.al` suffix, and passing a non-matching path to `reload` raises `RuntimeError` for the caller to catch.

`reload` uses the same capability gate as `eval` and `exec`: gated mode requires `--allow-eval`, and under `--no-eval` a call raises `CapabilityError`.

Limitation: the code table only grows. Each reload appends a new copy of the code, and old code is not reclaimed before the process exits. A long-running process that reloads repeatedly uses more memory with each reload.

##### Exit Hooks (registerExitHandler)

`registerExitHandler(fn)` registers a process-exit hook that runs in reverse registration order (LIFO) on three exit paths:

1. Normal return from the main module (`Run()` ending normally)
2. `exit(code)` / `sys.exit(code)` thrown with `SystemExit` uncaught
3. An uncaught exception escaping the main module (equivalent to exit code 1, e.g. `EXIT_FAILURE`)

Semantics:

- Each hook runs in an independent child coroutine, so it may await coroutines/network etc. internally (isolated from the main coroutine). The hook window runs after the scheduler has been torn down: coroutines spawned inside the window are driven inline by the main executor (no M:N promotion), and `wait` on them returns normally.
- Hooks may read main-module globals (running on a mirror of the globals); by documented/tested convention hooks must not write globals.
- Hook return values and thrown exceptions are discarded (a thrown error prints `exit handler '<name>' raised: <err>` to stderr, and later hooks still run).
- Registering multiple hooks, or registering the same function repeatedly, runs each registration in order.

```al
function FlushLogs() { log.flush() }
function CloseHandles() { db.close() }
registerExitHandler(FlushLogs)
registerExitHandler(CloseHandles)   # runs CloseHandles first, then FlushLogs
```

##### Character Functions

| Function | Signature | Description |
|---|---|---|
| `chr(n)` | `(int) -> str` | Unicode codepoint → UTF-8 string (0-0x10FFFF; out of range and the surrogate range raise `ValueError`) |
| `ord(s)` | `(str) -> int` | first character → Unicode codepoint; returns U+FFFD (65533) when the leading bytes cannot start a complete valid UTF-8 sequence |

Examples:
```al
<: chr(65)          # "A"
<: chr(0x4E2D)      # a CJK character
<: ord("A")         # 65
<: ord("中")         # 20013
```

> ord and raw bytes: `readRaw` results may carry invalid UTF-8 bytes (see §10.1's raw-byte rules). On such strings `ord()` returns U+FFFD (65533) and never reads out of bounds; to recover byte values use `s.byte(0)`.

##### String-Representation Functions

| Function | Signature | Description |
|---|---|---|
| `repr(x)` | `(any) -> str` | unambiguous representation (quotes strings, etc.) |

Examples:
```al
<: repr("hello")    # "\"hello\"" (with quotes)
<: repr(42)          # "42"
<: repr([1, 2, 3])   # "[1, 2, 3]"
```

String escaping rules (a `repr` string result must be a re-parseable literal):
- `"` / `\` / `\n` / `\t` / `\r` escape conventionally;
- printable codepoints (U+0020-U+007E and U+00A0 upward, including CJK and emoji) pass through as-is;
- C0 control characters and DEL (U+007F) escape as `\xNN`; C1 controls (U+0080-U+009F) escape as `\uXXXX`;
- invalid UTF-8 bytes escape byte by byte as `\xNN` (`repr` output is always valid UTF-8 and re-parseable);
- embedded NUL does not truncate (`repr(chr(0) + "a")` is `"\"\\x00a\""`).

---

Note: the `len(x)` function and the `.len` property are the same thing. Strings, lists, dicts, and sets support both the `len(x)` function form and the `x.len` property form (`arr.len`, `str.len`, `d.len`, `s.len`).

snake_case rejection: all built-in method names are camelCase (e.g. `.toString()`, `.startsWith()`, `.rfind()`). The VM explicitly rejects snake_case spellings at dispatch with a guiding error. For example `arr.to_string()` errors with `'to_string' is incorrect, use 'toString'`; `str.startswith("x")` errors with `'startswith' is incorrect, use 'startsWith'`; `s.to_list()` errors with `'to_list' is incorrect, use 'toList'`. When adding a built-in method, add the matching snake_case rejection check too.

The features below are built-ins not covered by their own chapters earlier.

### 15.3 Other Built-in Features

The ~ operator (list reversal):
```al
arr = [1, 2, 3]
result = ~arr        # [3, 2, 1] (equivalent to arr.reverse(), but returns a new list)
```

### 15.4 Graph Computation

Neural-network graph computation is supported; the `graph` keyword defines a computation graph.

The tensor graph runtime is opt-in: only builds configured with `ENABLE_RUN_TENSOR=on` (`build.sh -r`)
include it. On a default build, calling a graph or the `tensor()` built-in raises a clean runtime error
("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)").

#### 15.4.1 Graph Definition

A basic graph:
```al
graph simple_net(x) {
  y = x * 2
  return y
}
```

Multi-parameter graph:
```al
graph multi_param_net(a, b, c) {
  result = a + b + c
  return result
}
```

Returning the input:
```al
graph identity(x) {
  return x
}
```

#### 15.4.2 Tensor Operations

`ops.*` performs tensor operations.

Basic operations:
```al
graph net(x, y) {
  z = ops.add(x, y)
  return z
}
```

Chained operations:
```al
graph deep_net(x) {
  a = ops.relu(x)
  b = ops.matmul(a, x)
  c = ops.gelu(b)
  return c
}
```

#### 15.4.3 Supported Operations (41)

| Operation | Description |
|------|------|
| `ops.add` / `ops.sub` / `ops.mul` / `ops.div` | element-wise arithmetic |
| `ops.matmul` / `ops.batch_matmul` | matrix multiplication (batched included) |
| `ops.neg` / `ops.square` | negation / square |
| `ops.relu` / `ops.gelu` / `ops.silu` / `ops.sigmoid` | activations |
| `ops.norm` / `ops.rmsnorm` / `ops.add_rmsnorm` | normalization (fused forms included) |
| `ops.softmax` | Softmax |
| `ops.cast` | type cast |
| `ops.concat` / `ops.split_with_size` | concat / split |
| `ops.reshape` / `ops.reshape_ext` / `ops.expand_dims` / `ops.tile` / `ops.transpose` | shape operations |
| `ops.gather` | element gathering |
| `ops.reduce_mean` / `ops.cumsum_ext` | reduction / cumulative sum |
| `ops.rsqrt` | reciprocal square root |
| `ops.not_equal` | inequality comparison |
| `ops.shape` / `ops.strided_slice` | shape query / strided slicing |
| `ops.apply_rotary_pos_emb` | rotary position embedding |
| `ops.reshape_and_cache` / `ops.update_state` / `ops.load` / `ops.depend` | KV cache and state management |
| `ops.flash_attention_score` / `ops.paged_attention` | attention computation |
| `ops.make_tuple` / `ops.tuple_getitem` | tuple operations |
| `ops.return` | graph return value |

#### 15.4.4 Nested Graphs

> Unsupported (rejected at compile time): defining a graph inside a graph, and calling one graph from inside another, both fail with a guiding compile error (the graph executor's nested context is not wired; older versions crashed on this shape). Until nested graphs are supported, define the subgraph as a top-level standalone `graph`.

```al
# unavailable in the current version (rejected at compile time):
# graph outer(x) {
#   graph inner(y) {
#     return y * 2
#   }
#   return inner(x)
# }

# alternative: lift the inner graph to the top level
graph inner(y) {
  return y * 2
}
graph outer(x) {
  return inner(x)
}
```

### 15.5 Weak References

Weak references let a program observe a value without keeping it alive. ALang provides three forms: the `weakref()` builtin, four weak container types, and class-body `weak` attributes (see §7.1.2). All three share one registry protocol (see §21.5): when the target's last strong reference is released, every weak side is cleared synchronously, and all weak reads yield void from then on. Interned strings are immortal, so their weak sides never expire.

weakref(x): builds a weak reference to an object/string/bytes/coroutine handle/iterator/function (graphs and class values included); `wr.get()` returns the target itself (with ordinary reference semantics) while it lives, and void once it is gone. A function value's lifetime is decided by refcounting and the weak reference does not extend it; functions defined by module-level statements are retained until process exit by the module namespace, so their weak references never expire. After an object is resurrected by its finalizer (see §17.1.2), weak references taken before the death stay cleared; new weak references created after the resurrection work normally.

```al
wr = weakref(obj)
o = wr.get()      # alive: equivalent to obj
obj = void        # last strong reference dies
o = wr.get()      # void
```

Weak containers: dict/set variants with weakly-held storage; reads and writes behave like the ordinary dict/set. Entries whose weak side died are pruned lazily on access and `len()`, and `iter()` walks a snapshot of the live entries.

| Constructor | Weak side | Strong side |
| --- | --- | --- |
| `WeakKeyDict()` | keys | values |
| `WeakValueDict()` | values | keys |
| `WeakDict()` | keys and values | none |
| `WeakSet()` | members | none |

```al
d = WeakValueDict()
d["cache"] = big     # the value is held weakly
big = void           # the key "cache" is still strongly held by the container
# once the value dies the entry expires with it: pruned on len() and access
```

Weak-side constraint: keys of `WeakKeyDict` and `WeakDict` must be registry-attachable values (objects, strings, bytes, coroutine handles, iterators, functions; weak sides are matched by object identity, and a scalar raises `TypeError`); values of `WeakValueDict` and members of `WeakSet` accept the same kinds as weak sides, and every other scalar is treated as permanently strong. Weak containers never keep their weak-side values alive, which fits caches/observer tables whose lifetimes follow strong references held elsewhere; a value's lifetime is still decided by the strong references outside the container.

## 16. Standard Library Modules

The standard library has two kinds of modules. A native module is a `.so` dynamic library written in C/C++, loaded through `dlopen` at runtime and installed together with the interpreter. A built-in source module is ALang source code shipped with the library (see 16.21). Both kinds are imported with `import` and called in the form `module.function()`, and each kind has its own namespace. Unlike both kinds of modules, built-in functions need no import to be usable.

The native modules are re, socket, http, math, array, fs, path, time, os, json, pty, sys, debug, signal, codec, digest, uuid, and random. The source modules are logging and repl (the interactive REPL environment, started by running `al` with no script argument from the install tree `bin/../lib/repl/`, see 18.1).

### 16.1 Module Conventions

The conventions below apply to every native module in this chapter unless an interface spec states otherwise.

Exception taxonomy

Every function in a native module throws the matching exception subclass when it fails, instead of quietly returning `void`/`false`/`""`/an empty list/`-1`. The full exception hierarchy is in §8.3, and each interface spec states which exceptions a function can throw and what triggers them.

Type-filtered catch syntax

Users can write `catch e : ExceptionType` to catch only exceptions of that type (semantics in §8.1.5). A common pattern:

```al
import fs

try {
  content = fs.readFile("/etc/shadow")
} catch e : FileNotFoundError {
  # only FileNotFoundError (an OSError subclass)
  <: "file not found: " + e.path
} catch e : PermissionError {
  # only PermissionError (an OSError subclass)
  <: "permission denied: " + e.message
} catch e : OSError {
  # catch-all for other OSError (FileNotFoundError/PermissionError already handled above)
  <: "other IO error: " + e.message
}
```

Return-value convention exceptions

The following functions do not follow the "errors always throw" rule:
- Boolean checks (`fs.exists`, `fs.isDir`, `fs.isFile`, `fs.isLink`, `path.isAbsolute`, `pty.poll`): return `bool`, never throw
- Explicit queries (`os.getEnv(name, default)`): return `default` (normally `void`) when the variable is missing, never throw
- Functions that report a closed peer (`socket.tcpRecv` returns the empty string `""` when the peer closes)

Path resolution convention

fs functions taking path arguments (except `fs.realpath`) automatically apply the following resolution (via the internal `ResolvePath`):

1. Expand `~` and `~user` to `$HOME` (POSIX) or `$USERPROFILE` (Windows)
2. Lexically normalize `.` and `..` segments
3. Resolve symlinks for existing path components (`weakly_canonical`); missing components are only lexically normalized
4. Resolve relative paths against `os.getCwd()` into absolute ones

> Note: `ResolvePath` exists only in the fs module. `fs.realpath` does not use that resolution: it does not expand `~` (`fs.realpath("~/x")` returns `"$cwd/~/x"`, so call `path.expandUser` first), but it does resolve symlinks and relative paths. Every function in the `path` module works purely on the text of a path and never touches the filesystem. The exception is `path.resolve`: because it needs the current working directory (`os.getCwd()`), `path.resolve` is not purely textual.

Coroutine awareness

Blocking I/O functions behave according to the calling context:
- In a `co` coroutine context: yields automatically and resumes when the I/O completes (never blocking the event loop)
- Called from the main context (not `co`): blocks synchronously and returns as soon as the I/O completes

Mode-annotation convention (used uniformly by the "mode" column of each module's function-overview table below; semantics in §14.7):

| Annotation | Main coroutine (top-level code) | Inside a `co` coroutine |
|---|---|---|
| `dual-mode` | cooperatively blocks to completion (or throws on timeout) while the event loop keeps running | suspends and yields, resuming automatically on completion; other coroutines schedule normally |
| `sync` | blocks synchronously to completion (**no suspension, the event loop does not run, and other coroutines are not scheduled meanwhile**) | blocks synchronously to completion, **never yielding** (blocks its execution thread; on the parallel runtime only that worker) |

Blocking function list (`dual-mode`):
- `fs.readFile`, `fs.readBytes`, `fs.writeFile`, `fs.copyFile`
- `os.system`, `os.popen`, `os.popenBytes`, `os.sleep`
- `socket.dnsResolve`, `socket.tcpConnect`, `socket.tcpRecv`, `socket.udpRecvFrom`
- `http.get`/`post`/`put`/`delete`/`patch`/`head`/`options` (including `http.post`'s streaming chunkCb)
- `pty.read`, `pty.readBytes`
- `time.sleep`

Synchronous operations (never yield, `sync`): `fs.writeBytes`/`appendFile`/`removeFile`/`removeTree`/`copyTree`/`rename`/`mkDir`/`removeDir`/`listDir`/`scanDir`/`walk`/`exists`/`isDir`/`isFile`/`isLink`/`size`/`stat`/`realpath`/`chmod`/`touch`/`open`, `socket.tcpListen`/`tcpSend`/`tcpClose`/`udpBind`/`udpSendTo`/`udpClose`, `http.staticFile` (and the SSE stream handle methods `stream.write`/`stream.end`), `pty.spawn`/`write`/`poll`/`pid`/`kill`/`close`/`setSize`/`getSize`, `os.getEnv`/`setEnv`/`unsetEnv`/`getCwd`/`chDir`/`tmpDir`/`mkTmpDir`/`mkTmpFile`/`uname`/`pid`/`ppid`/`getTermSize`/`isatty`/`consoleOwned`/`uid`/`gid`/`hostname`/`chmod`/`kill`, `time.time*`/`now`/`strftime`/`localTime`/`gmTime`/`clock`/`monotonic*`.

Type-checking convention

All module functions strictly type-check:

- A wrong argument type always throws `TypeError`. The one known exception is the timeout parameters of the `http` module (`timeout`/`connectTimeout`): a non-numeric value simply uses the default, with no error thrown
- Argument count mismatches always throw `TypeError`
- A numeric parameter promotes `int` to `float` automatically, but `bool` is not counted as `int` (a bool argument cannot fill an int-typed parameter)
- Path arguments must be `str`; `bytes` is not accepted
- Numeric overflow is unchecked (e.g. a port argument beyond int32 is silently truncated; no `OverflowError`)

Cross-platform consistency

All native modules behave identically on Linux/macOS/Windows; platform differences are called out explicitly in the interface specs (e.g. `os.uid()` is POSIX-only and raises `OSError` on Windows).

Interface spec format

Each interface's detailed spec follows this structure:

- Signature: `(param1: type, param2: type = default) -> ReturnType`
- Parameters table: name, type, required, default, purpose
- Return value: type and meaning
- Exceptions table: exception type, trigger, extra attributes
- Edge cases: handling of special inputs
- Examples: annotated `.al` code samples


Builtin native module: `gc` (§17.3) bypasses filesystem probing:
`import gc` binds the VM-internal implementation directly (it is visible in
`sys.modules`; loading works the same way as for ordinary native modules).

### 16.2 The re Module (Regular Expressions)

The `re` module provides regular expressions. Compilation enables UTF mode, and patterns and text are processed as Unicode codepoints: `.` matches one codepoint, and all offsets (`m.start`/`m.end`/`m.span`) are codepoint indices, not byte offsets. Character classes such as `\d`/`\w`/`\s` match ASCII characters only by default: `\d` does not match Arabic-Indic digits and `\w` does not match CJK letters. To match Unicode digits or letters, you must write the corresponding character ranges explicitly in the pattern.

Import:
```al
import re
```

##### Flag Constants

| Constant | Alias | Value | Description |
|---|---|---|---|
| `re.I` | `re.IGNORECASE` | 1 | case-insensitive |
| `re.M` | `re.MULTILINE` | 2 | `^`/`$` match line boundaries |
| `re.S` | `re.DOTALL` | 4 | `.` matches newlines |
| `re.A` | `re.ASCII` | 8 | ASCII mode (no-op; ASCII is the default) |
| `re.X` | `re.VERBOSE` | 16 | whitespace and `#` comments allowed in the pattern |

Flags combine by addition: `re.I + re.M + re.S` (or bitwise OR `re.I | re.M | re.S`).

##### Module-Level Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `re.match(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | anchored at the string start; returns a Match on success and `void` when nothing matches |
| `re.fullMatch(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | matches the entire string; returns a Match on success and `void` when nothing matches |
| `re.search(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | finds the first match anywhere; returns a Match on success and `void` when nothing matches |
| `re.findAll(pattern, text[, flags])` | `(str, str[, int]) -> list` | all matches: `list[str]` with no capture groups, `list[list[str]]` with them |
| `re.findIter(pattern, text[, flags])` | `(str, str[, int]) -> iterator` | a Match iterator yielding one Match per step; ends immediately when nothing matches |
| `re.sub(pattern, repl, text[, flags])` | `(str, str, str[, int]) -> str` | global substitution (repl supports `$1` backreferences); returns the replaced str, or the original text when nothing matched |
| `re.subn(pattern, repl, text[, flags])` | `(str, str, str[, int]) -> [str, int]` | like `sub` but returns `[replaced string, replacement count]` |
| `re.split(pattern, text[, flags])` | `(str, str[, int]) -> list` | splits text by the pattern into `list[str]`; capture groups appear in the result |
| `re.compile(pattern[, flags])` | `(str[, int]) -> RegexObject` | pre-compiles the pattern into a RegexObject (flags preserved) for repeated matching; compile failure throws `RegexError` |
| `re.escape(string)` | `(str) -> str` | escapes special characters so the string is safe to use as a literal pattern |
| `re.purge()` | `() -> void` | clears the regex compile cache (frees memory) |

Length semantics: `pattern` and `text` reach the regex engine as (pointer, byte-length) pairs, so an embedded U+0000 participates in matching instead of truncating the input; the outputs (match text, `findAll`/`split` fragments, `sub` results) are length-carried the same way and round-trip NUL-carrying input intact.

---

##### `re.match(pattern, text[, flags])` / `re.fullMatch` / `re.search`

Signatures:
- `re.match(pattern: str, text: str, flags: int = 0) -> Match | void` — anchored at the string start
- `re.fullMatch(pattern: str, text: str, flags: int = 0) -> Match | void` — matches the whole string
- `re.search(pattern: str, text: str, flags: int = 0) -> Match | void` — searches anywhere

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `pattern` | str | yes | — | the regex pattern |
| `text` | str | yes | — | the text to match |
| `flags` | int | no | `0` | flag combination (see the flag table) |

Return value:
- On match: a `Match` object (methods in the "Match object" section below)
- No match: `void`

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `RegexError` | pattern compile failure (e.g. `(unclosed`) | `.position` `.pattern` `.errorCode` |

Behavior:
- A pattern compile failure throws `RegexError`
- Runtime scan errors (an illegal UTF-8 subject found during scanning, etc.) also throw `RegexError`, uniformly across every `re` scan function (`findAll`/`search`/`fullMatch`/`split`/`sub`/`subn`/`findIter`)
- An out-of-range `m.group(i)` index throws `IndexError` (compared in the 64-bit domain, never truncated)
- `re.match("", "hello")` returns a Match whose `m.group()` is `""`
- Type errors throw `TypeError`

Examples:
```al
import re

# case 1: basic matching
m = re.match("hello", "hello world")
if m != void {
  <: m.group()          # "hello"
}

# case 2: fullMatch on the whole string
m = re.fullMatch("hello", "hello world")  # void (the whole string did not match)
m = re.fullMatch("hello", "hello")         # Match

# case 3: search anywhere
m = re.search("world", "hello world")
<: m.group()            # "world"

# case 4: flags take effect
m = re.search("hello", "HELLO WORLD", re.I)  # Match (case-insensitive)

# case 5: compile errors throw RegexError
try {
  re.match("(unclosed", "text")
} catch e : RegexError {
  <: "pattern error at " + str(e.position) + ": " + e.message
}
```

##### `re.findAll(pattern, text[, flags])` / `re.findIter`

Signatures:
- `re.findAll(pattern: str, text: str, flags: int = 0) -> list` — all matches as a list
- `re.findIter(pattern: str, text: str, flags: int = 0) -> iterator` — a Match iterator

Return values:
- `findAll` without capture groups: `list[str]` (each item the full match)
- `findAll` with capture groups: `list[list[str]]` (each item a group list)
- `findIter`: an iterator yielding one `Match` object per step

Exceptions: same as `re.match`

Edge cases:
- Zero-length matches: the offset increments to avoid an infinite loop
- No match: `findAll` returns `[]`; `findIter` ends immediately

Examples:
```al
import re

# findAll without groups
<: re.findAll("\\d+", "a1b2c3")  # ["1", "2", "3"]

# findAll with groups
<: re.findAll("(\\w+)=(\\d+)", "a=1 b=2")
# [["a", "1"], ["b", "2"]]

# an unmatched optional group in findAll yields the empty string (unlike m.group(2), which returns void)
<: re.findAll("(a)(b)?(c)", "ac")
# [["a", "", "c"]]

# findIter iteration
for m : re.findIter("\\d+", "a1b2c3") {
  <: m.group()  # "1", "2", "3"
}
```

##### `re.sub(pattern, repl, text[, flags])` / `re.subn`

Signatures:
- `re.sub(pattern: str, replacement: str, text: str, flags: int = 0) -> str` — global substitution
- `re.subn(pattern: str, replacement: str, text: str, flags: int = 0) -> [str, int]` — returns `[result, replacement count]`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `pattern` | str | yes | — | the regex pattern |
| `replacement` | str | yes | — | the replacement string (supports `$1`/`$2` backreferences) |
| `text` | str | yes | — | the input text |
| `flags` | int | no | `0` | flag combination |

Return values:
- `sub`: the replaced `str`; the original `text` when nothing matched
- `subn`: a `[str, int]` list (replaced string + replacement count)

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `RegexError` | pattern compile failure; an illegal backreference in the replacement (e.g. `(\9)` with no such group) | `.position` (codepoint offset for compile errors, `-1` for substitution errors) `.pattern` `.errorCode` |

Behavior:
- The `flags` parameter applies (pattern and replacement interpreted per the flag combination)
- A pattern compile failure throws `RegexError`
- Runtime scan errors (an illegal UTF-8 subject found during scanning, etc.) also throw `RegexError`, uniformly across every `re` scan function (`findAll`/`search`/`fullMatch`/`split`/`sub`/`subn`/`findIter`)
- An out-of-range `m.group(i)` index throws `IndexError` (compared in the 64-bit domain, never truncated)
- The output buffer grows on demand (two-pass substitution): replacement output arbitrarily larger than the input is never truncated
- Substitution-time errors (illegal backreferences etc.) throw `RegexError` rather than silently returning the original

Backreferences: `replacement` supports `$1`/`$2`/... referencing capture groups.

Examples:
```al
import re

# case 1: basic substitution
<: re.sub("world", "earth", "hello world")  # "hello earth"

# case 2: backreferences
<: re.sub("(\\w+)", "[$1]", "a b c")  # "[a] [b] [c]"

# case 3: flags take effect
<: re.sub("hello", "hi", "Hello HELLO hello", re.I)  # "hi hi hi" (3 replacements)

# case 4: subn returns the replacement count
result = re.subn("\\d", "X", "a1b2c3")
<: result[0]           # "aXbXcX"
<: result[1]           # 3
```

##### `re.split(pattern, text[, flags])`

Signature: `(pattern: str, text: str, flags: int = 0) -> list`

Return value: `list[str]` — the split fragments

Behavior: splits text by the pattern; capture groups are included in the result; unmatched groups are skipped. A trailing delimiter produces a trailing empty-string element (e.g. `re.split(",", ",a,b,")` returns `["", "a", "b", ""]`); an empty pattern splits per character (e.g. `re.split("", "abc")` returns `["", "a", "b", "c", ""]`).

Exceptions: same as `re.match`

Examples:
```al
import re

<: re.split("\\s+", "a b   c")         # ["a", "b", "c"]
<: re.split("(,)", "a,b,c")            # ["a", ",", "b", ",", "c"] (capture groups included)
<: re.split("x", "axbxc")              # ["a", "b", "c"]
<: re.split("x", "abc")                # ["abc"] (no match)
```

##### `re.compile(pattern[, flags])`

Signature: `(pattern: str, flags: int = 0) -> RegexObject`

Return value: a `RegexObject` with methods mirroring the module-level functions

Behavior:
- the flags are stored in the RegexObject: `re.compile("hello", re.I).match("HELLO")` matches correctly
- a compile failure throws `RegexError`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `RegexError` | pattern compile failure |

Examples:
```al
import re

r = re.compile("world", re.I)  # flags preserved
m = r.search("HELLO WORLD")
<: m.group()                   # "WORLD" (case-insensitive)

<: r.pattern                   # "world"
<: r.flags                     # 1 (re.I)
```

##### `re.escape(string)`

Signature: `(string: str) -> str`

Return value: the string with every non-alphanumeric character escaped (everything outside `[A-Za-z0-9_]` gets a backslash); safe as a literal pattern

Examples:
```al
import re

literal = re.escape("a.b*c+d")
<: literal  # "a\\.b\\*c\\+d"

# the escaped string as a literal pattern
parts = re.split(re.escape("."), "file.txt.tar.gz")
<: parts  # ["file", "txt", "tar", "gz"]
```

##### `re.purge()`

Signature: `() -> void`

Behavior: clears the regex compile cache (frees memory)

---

##### Match Object Methods

Match objects from `re.match`/`fullMatch`/`search`/`findIter` support:

| Method | Signature |
| --- | --- |
| `m.group([idx])` | `([int=0]) -> str\|void` |
| `m.groups(default)` | `([any=void]) -> list` |
| `m.start([idx])` | `([int=0]) -> int` |
| `m.end([idx])` | `([int=0]) -> int` |
| `m.span([idx])` | `([int=0]) -> [int, int]` |
| `m.groupDict()` | `() -> dict` |
| `m.re` | `RegexObject` (only when the Match came from a `re.compile()` object; Matches from module-level `re.match(...)` etc. lack this attribute) |
| `m.string` | `str` |

##### `m.group([idx=0])`

Signature: `(idx: int = 0) -> str | void`

Parameter: `idx` — the capture group number, default `0` (the whole match)

Return values:
- A matched group: `str`
- An empty match (zero length): `""`
- An unmatched optional group: `void`

Examples:
```al
import re

m = re.match("hello", "hello world")
<: m.group()            # "hello"
<: m.group(0)           # "hello"

# an empty pattern matches
m = re.match("", "abc")
<: m.group()            # ""

# an unmatched optional group returns void
m = re.search("(a)(b)?(c)", "ac")
<: m.group(1)           # "a"
<: m.group(2)           # void (optional unmatched)
<: m.group(3)           # "c"
```

##### `m.groups(default=void)`

Signature: `(default: any = void) -> list`

Return value: all capture groups (group 0 excluded); unmatched groups return `void`

Examples:
```al
import re
m = re.search("(a)(b)?(c)", "ac")
<: m.groups()           # ["a", void, "c"]
<: m.groups("default")  # ["a", "default", "c"] (default replaces void)
```

##### `m.start([idx])` / `m.end([idx])` / `m.span([idx])`

Signatures:
- `m.start(idx: int = 0) -> int` — the starting codepoint offset
- `m.end(idx: int = 0) -> int` — the ending codepoint offset
- `m.span(idx: int = 0) -> [int, int]` — `[start, end]`

Return values: codepoint indices (not byte offsets); unmatched groups return `-1`/`[-1, -1]`

##### `m.groupDict()` / `m.re` / `m.string`

Signatures:
- `m.groupDict() -> dict` — the named-group dict (numeric keys for now)
- the `m.re` property — the RegexObject that compiled this Match (only Matches produced by `re.compile()` objects have it; Matches from direct module-level calls do not)
- the `m.string` property — the original string matched against

---

##### RegexObject Methods

The RegexObject returned by `re.compile()` mirrors the module-level functions:

| Method | Signature | Description |
|---|---|---|
| `r.match(text)` | `(str) -> Match\|void` | same as `re.match(r.pattern, text, r.flags)` |
| `r.fullMatch(text)` | `(str) -> Match\|void` | same as `re.fullMatch(...)` |
| `r.search(text)` | `(str) -> Match\|void` | same as `re.search(...)` |
| `r.findAll(text)` | `(str) -> list` | same as `re.findAll(...)` |
| `r.findIter(text)` | `(str) -> iterator` | same as `re.findIter(...)` |
| `r.sub(replacement, text)` | `(str, str) -> str` | **note the argument order**: replacement first, text second |
| `r.split(text)` | `(str) -> list` | same as `re.split(...)` |
| `r.pattern` | property | the pattern string |
| `r.flags` | property | the compile-time flags |

Examples:
```al
import re

r = re.compile("(\\w+)@(\\w+)", re.I)
m = r.search("USER@EXAMPLE")
<: m.group(1)           # "USER"
<: m.group(2)           # "EXAMPLE"

<: r.sub("[$1]", "a@b c@d")  # "[a] [c]"
<: r.split(",")               # splits by the pattern
<: r.pattern                  # "(\\w+)@(\\w+)"
<: r.flags                    # 1 (re.I)
```

### 16.3 The socket Module (TCP/UDP/DNS)

The `socket` module provides cross-platform coroutine-asynchronous I/O (Linux/macOS/Windows) built on `lang::EventLoop` (epoll/kqueue/WSAPoll). All blocking I/O is non-blocking via `LANG_LOOP_FD` watch handles plus coroutine parks (the coroutine table's `Park`). The client functions (`dnsResolve`/`tcpConnect`/`unixConnect`/`tcpRecv`/`tcpRecvBytes`/`tcpAccept`/`udpRecvFrom`) are dual-mode: called from the main coroutine (top-level code) they block cooperatively to completion (or throw on timeout); inside `co` they suspend the coroutine and resume automatically on completion. `tcpListen`/`tcpSend`/`tcpClose`/`udpBind`/`udpSendTo`/`udpClose` are synchronous, callable from any context.

Import:
```al
import socket
```

##### Function Overview

| Function | Signature | Mode | Description |
| --- | --- | --- | --- |
| `socket.dnsResolve(host)` | `(str) -> str` | dual-mode | resolves a host name to an IPv4 dotted-decimal string; IPv4 literals return directly |
| `socket.tcpListen(host, port[, manual])` | `(str, int[, bool]) -> obj` | sync | creates a TCP listening socket (non-blocking, registered with the event loop), returning the listener handle object; `manual=true` disables the built-in echo, connections wait for `tcpAccept` |
| `socket.tcpAccept(listener[, timeout])` | `(obj[, num]) -> obj` | dual-mode | accepts one connection from a `manual=true` listener handle (optional timeout), returning a connection object (with the same structure as `tcpConnect`'s return value); connections that arrived earlier are returned immediately from the pending queue |
| `socket.tcpConnect(host, port[, timeout])` | `(str, int[, num]) -> obj` | dual-mode | establishes a TCP connection (optional timeout), returning a connection object for subsequent I/O |
| `socket.unixConnect(path[, timeout])` | `(str[, num]) -> obj` | dual-mode | connects a Unix-domain stream socket (local IPC, optional timeout), returning a connection object shaped like `tcpConnect`'s |
| `socket.tcpSend(conn, data)` | `(obj, str|bytes) -> int` | sync | sends data over the connection, returning the number of bytes actually sent (a partial send or a full buffer returns the actual value or 0, without throwing); both str and bytes payloads send by length (NUL bytes included) |
| `socket.tcpRecv(conn[, timeout])` | `(obj[, num]) -> str` | dual-mode | receives from the connection (a partial read of at most 4096 bytes); a peer close returns `""`; a non-connection object (plain dict, listener handle, UDP handle) raises `TypeError` |
| `socket.tcpRecvBytes(conn[, maxBytes][, timeout])` | `(obj[, int][, num]) -> bytes` | dual-mode | receives raw bytes (a partial read, at most maxBytes per call, default 4096, cap 1MB); the peer closing returns empty bytes; a non-connection object raises `TypeError` |
| `socket.tcpClose(conn)` | `(obj) -> void` | sync | closes the connection and frees resources; re-closing a closed connection is an idempotent no-op |
| `socket.udpBind(host, port)` | `(str, int) -> obj` | sync | creates and binds a UDP socket, returning the socket handle object |
| `socket.udpSendTo(handle, data, host, port)` | `(obj, str, str, int) -> int` | sync | sends a UDP datagram to the given address, returning the bytes actually sent |
| `socket.udpRecvFrom(handle[, timeout])` | `(obj[, num]) -> dict` | dual-mode | receives a UDP datagram, returning a `{data, host, port}` dict (with the sender's address) |
| `socket.udpClose(handle)` | `(obj) -> void` | sync | closes the UDP socket (or a `tcpListen` handle) and frees resources; re-closing is an idempotent no-op, and using a closed handle throws typed errors |

##### Handle Lifecycle (Native Resources and GC)

Handles from `tcpListen`/`udpBind` are GC-traceable container objects (`type(h).name == "dict"`) holding the native `SocketContext` in an internal `__ctx__` attribute (not directly accessible), with the same structure as the connection object returned by `tcpConnect`. Handles are not bare `ptr`s: the native resource always hangs off a GC object and is released through three paths:

1. Explicit close: `udpClose(handle)` closes the fd's watch handle immediately, closes the fd, frees the native context, clears the container's internal `__ctx__`, and sets `__closed__`. Re-closing is an idempotent no-op (no throw).
2. GC collection of UDP handles: `udpBind` handles register a `__finalize`: when the handle object loses its last reference and is collected, `__finalize` closes the fd and frees the resource automatically (the handle is the only way to touch the socket; once the handle is unreachable, the resource can be released).
3. Exit cleanup: at process/VM shutdown (including the `exit()` abnormal path), handles still alive (or dropped but not closed) are released in that cleanup pass: UDP handles via `__finalize`, `tcpListen` handles via the module-level registry. Holding a handle until exit does not leak (fds close, native memory frees).

The listener's fire-and-forget contract: `tcpListen` handles have no GC finalizer (closing is not tied to collection); the spec allows creating a listener with a bare expression and dropping the handle while the listener keeps working in the background (with its built-in echo service). To that end the listener container is registered in the socket module namespace's internal registry (kept GC-reachable, never collected in the meantime), and its release happens only through "explicit `udpClose`" or "the cleanup at VM shutdown".

Use after close: calling `udpSendTo` on a closed handle throws `OSError`, `udpRecvFrom` throws `TypeError` (no more undefined behavior from the bare-ptr era). Passing a non-handle object (a plain dict, int, etc.) to `udpSendTo`/`udpRecvFrom`/`udpClose` throws `TypeError`.

---

##### `socket.dnsResolve(host)`

Signature: `(host: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `host` | str | yes | host name or IPv4 literal |

Return value: `str` — the IPv4 dotted-decimal string

Coroutine requirement: dual-mode. From the main coroutine it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends and resumes on completion while other coroutines schedule normally.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `DnsError` | DNS resolution failed (unknown host or no A record) | — |

Edge cases:
- IPv4 literal input (e.g. `"127.0.0.1"`): returned as-is, no DNS query
- IPv6 host names: unsupported (AF_INET only), throws `DnsError`
- An empty host string: throws `DnsError`

Examples:
```al
import socket

# DNS resolution inside a coroutine
function ResolveHost(name) {
  ip = socket.dnsResolve(name)
  return ip
}

c = co ResolveHost("example.com")
<: c.result  # "93.184.216.34" (example)

# a DNS failure throws
function BadResolve() {
  try {
    return socket.dnsResolve("nonexistent.invalid")
  } catch e : DnsError {
    return "DNS failed"
  }
}

c = co BadResolve()
<: c.result  # "DNS failed"
```

##### `socket.tcpListen(host, port[, manual])`

Signature: `(host: str, port: int, manual: bool = false) -> obj`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `host` | str | yes | bind address (e.g. `"0.0.0.0"`/`"127.0.0.1"`); an unparseable value falls back to `INADDR_ANY` |
| `port` | int | yes | TCP port (1-65535) |
| `manual` | bool | no | `true` disables the built-in echo service in favor of manual accept mode (connections queue for `tcpAccept`); defaults to `false` |

Return value: `obj` — the listener handle container object (holding the native listening socket; `type(h).name == "dict"`). Close it with `socket.udpClose(handle)`. The handle has no GC finalizer: dropping the handle does not stop the listener (fire-and-forget, see "Handle Lifecycle"); it is released on explicit close or at the VM shutdown cleanup.

Coroutine requirement: a synchronous function, callable from the main context

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `OSError` | `bind` failed (port in use) | EADDRINUSE |
| `OSError` | `listen` failed | — |
| `OSError` | event-loop registration of the listening fd failed | — |
| `PermissionError` | `bind` to a privileged port (<1024) without permission | EACCES |

Behavior:
- Sets `SO_REUSEADDR` for fast rebinding
- The socket is non-blocking, registered with the event loop as `LANG_LOOP_READ`
- Echo service (default): accepted client connections echo received data verbatim (built-in, cannot be overridden)
- Manual accept mode (`manual=true`): no echo; accepted connections enter a pending queue of capacity 16 waiting for `tcpAccept`; connections beyond the queue capacity are closed (rejected). Manual listeners must use `tcpAccept` — calling `tcpAccept` on an echo handle throws `TypeError`
- The listener container registers in the module-level registry (GC-reachable), guaranteeing "create and drop the handle" listeners keep working; the fd and native context are freed by explicit `udpClose` or the exit cleanup. Closing a manual listener also closes the connections queued in its pending queue
- Accepted connections (both modes) default to `TCP_NODELAY` (Nagle disabled, avoiding the tens-of-milliseconds stalls caused by the interaction of the request-response pattern with delayed ACK)
- Accepted connection fds are not inherited by child processes (close-on-exec): `os.spawn` children never hold a connection fd, and the peer sees the disconnect as soon as the parent closes

Platform differences: Windows's `SO_REUSEADDR` allows repeated binds on the same port (looser than POSIX), so the `EADDRINUSE` `OSError` guarantee holds only on Linux/macOS; on Windows a port held by another process may still succeed — verify by actual behavior.

Examples:
```al
import socket

# form 1: hold the handle and close it explicitly (recommended)
srv = socket.tcpListen("127.0.0.1", 8080)
# ... accept connections and echo ...
socket.udpClose(srv)   # closes the listener; re-closing is an idempotent no-op
socket.udpClose(srv)   # idempotent no-op, no throw

# form 2: fire-and-forget -- create with a bare expression, drop the handle, the listener keeps working
socket.tcpListen("127.0.0.1", 8081)
# even after many GC rounds, 8081 still listens and echoes; the exit sweep releases it at process exit

# form 3: manual accept -- the listening side of a custom protocol server
srv2 = socket.tcpListen("127.0.0.1", 8082, manual=true)
conn = socket.tcpAccept(srv2, 10)   # blocks waiting, or returns from the pending queue (see below)
socket.udpClose(srv2)
```

##### `socket.tcpAccept(listener[, timeout])`

Signature: `(listener: obj, timeout: num = void) -> obj`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `listener` | obj | yes | the listener handle from `tcpListen(host, port, manual=true)`; echo handles do not accept |
| `timeout` | num | no | timeout in seconds (fractional allowed); defaults to `void` (wait indefinitely) |

Return value: `obj` — a connection object (with the same structure as `socket.tcpConnect`'s return value; usable with `tcpSend`/`tcpRecv`/`tcpClose`)

Coroutine requirement: dual-mode. Called from the main coroutine it blocks cooperatively until a connection arrives (or throws on timeout); inside `co` it suspends the coroutine and resumes automatically on connection/timeout/listener close

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (§16.1 conventions); `listener` is not a `tcpListen` handle; the handle is an echo listener (no `manual`) |
| `TimeoutError` | no connection within the timeout window (carries the `.timeoutSec` extension attribute) |
| `ConnectionError` | the listener handle is already closed; the listener was closed by `udpClose` while waiting |

Behavior:
- Drains the pending queue first (connections are never lost: a client that connects before `tcpAccept` is queued and returned immediately by the next call); when the queue is empty the call parks
- After a timed-out accept the listener keeps working: connections arriving during the window still enter the pending queue and are returned by the next `tcpAccept`
- A listener closed by `udpClose` while an accept is parked wakes the parked call with `ConnectionError`
- Accepted connections default to `TCP_NODELAY` (same as `tcpConnect`)
- Calling on an already-closed listener handle throws `ConnectionError` (aligning with the `udpClose` idempotent-close semantics)

Examples:
```al
import socket
import time

srv = socket.tcpListen("127.0.0.1", 9000, manual=true)

# block directly on the main coroutine (dual-mode)
conn = socket.tcpAccept(srv, 10)          # 10 second timeout
data = socket.tcpRecv(conn, 5)
socket.tcpSend(conn, "reply")
socket.tcpClose(conn)

# early connections are not lost: the client connects first, the server accepts later
function Client() {
    c = socket.tcpConnect("127.0.0.1", 9000)
    socket.tcpSend(c, "early")
    socket.tcpRecv(c, 5)
    socket.tcpClose(c)
}
cl = co Client()
time.sleep(0.2)                # the client connection is already queued
conn2 = socket.tcpAccept(srv)  # returns from the queue immediately, no park
socket.tcpRecv(conn2, 5)
socket.tcpSend(conn2, "ok")
socket.tcpClose(conn2)
cl.result

socket.udpClose(srv)
```

##### `socket.tcpConnect(host, port[, timeout])`

Signature: `(host: str, port: int, timeout: num = void) -> obj`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `host` | str | yes | — | remote host name or IPv4 |
| `port` | int | yes | — | remote port |
| `timeout` | num | no | `void` (system default) | connect timeout in seconds |

Return value: `obj` — the connection object (with an internal `__ctx__` pointer, not directly accessible; used via `socket.tcpSend`/`tcpRecv` etc.)

Coroutine requirement: dual-mode. From the main coroutine it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends and resumes on completion while other coroutines schedule normally.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `DnsError` | host name resolution failed | — |
| `ConnectionRefusedError` | connection refused | `.peerHost` `.peerPort` |
| `TimeoutError` | connect timed out | `.timeoutSec` |
| `OSError` | other system errors | — |

Examples:
```al
import socket

function HttpGet(host, port, path) {
  conn = socket.tcpConnect(host, port, timeout=10)
  data = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\n\r\n"
  socket.tcpSend(conn, data)
  response = socket.tcpRecv(conn)
  socket.tcpClose(conn)
  return response
}

c = co HttpGet("example.com", 80, "/")
<: c.result

# error handling
function SafeConnect(host, port) {
  try {
    return socket.tcpConnect(host, port)
  } catch e : ConnectionRefusedError {
    return "connection refused"
  } catch e : TimeoutError {
    return "connect timed out"
  } catch e : DnsError {
    return "DNS failed"
  }
}
```

##### `socket.unixConnect(path[, timeout])`

Signature: `(path: str, timeout: num = void) -> obj`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | str | yes | — | Unix-domain socket path (a filesystem socket node) |
| `timeout` | num | no | `void` (system default) | connect timeout in seconds, same semantics as `tcpConnect` |

Return value: `obj` — connection object shaped like `tcpConnect`'s, usable with `socket.tcpSend`/`socket.tcpRecv`/`socket.tcpRecvBytes`/`socket.tcpClose`

Coroutine requirement: dual-mode. Called from the main coroutine it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends the coroutine and resumes automatically on completion while other coroutines keep scheduling

Exceptions:

| Exception | Trigger | Attributes |
|---|---|---|
| `TypeError` | argument type mismatch; an empty `path` | — |
| `OSError` | `path` exceeds the platform `sun_path` length limit | `.errno` |
| `FileNotFoundError` | the socket path does not exist | `.path` `.errno` |
| `PermissionError` | the socket path is not accessible to this run | `.path` `.errno` |
| `ConnectionRefusedError` | the path exists but nothing listens on it | `.path` `.errno` |
| `TimeoutError` | the connect timed out | `.path` `.timeoutSec` `.errno` |
| `ConnectionError` | other connection-layer failures | `.path` `.errno` |

Behavior:
- Stream sockets (SOCK_STREAM); once connected the object rides the same send/recv/close paths as a TCP connection, without `TCP_NODELAY` (Unix domain has no Nagle interaction)
- The connection fd is not inherited by child processes (close-on-exec, like `tcpConnect`)
- The capability gate judges it as `net.connect` with the socket path as the resource; `--allow-net=<path>` rules compare the path EXACTLY (no host-suffix folding, no case folding), and `--deny-net=<path>` applies the same way
- Platform requirement: Windows needs AF_UNIX support (Windows 10 1803+); without the family a typed error is raised
- Typical uses: the `al verify --control=unix:<path>` control channel and other local IPC such as a permission broker

Example:
```al
import socket

# Connect to an al verify unix control channel
conn = socket.unixConnect("/tmp/verify_ctl.sock", timeout=10)
socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
reply = socket.tcpRecv(conn, 5)
socket.tcpClose(conn)

# Error handling
try {
  socket.unixConnect("/tmp/not_exists.sock")
} catch e : FileNotFoundError {
  <: "socket path does not exist"
}
```

##### `socket.tcpSend(conn, data)`

Signature: `(conn: obj, data: str|bytes) -> int`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `conn` | obj | yes | the connection object from `tcpConnect`/`tcpAccept` |
| `data` | str\|bytes | yes | the data to send; `str` sends by C-string length, `bytes` sends by length (raw bytes including `\0` are sent intact) |

Return value: `int` — the bytes actually sent

Coroutine requirement: a synchronous function

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (including a non-str `data`) |
| `BrokenPipeError` | the peer already closed the connection; or sending on an object after `tcpClose` |
| `OSError` | other send errors (with `.errno`) |

Edge cases:
- Empty data (empty string or empty bytes): returns `0`
- `bytes` data sends by length — `\0` bytes are not truncated (pairs with `tcpRecvBytes` for binary protocols)
- Partial send: returns the bytes actually sent (no throw; the caller retries the rest)
- Non-blocking send with a full buffer: returns `0` (0 bytes sent this time; the caller retries)
- Type errors throw `TypeError`

##### `socket.tcpRecv(conn[, timeout])`

Signature: `(conn: obj, timeout: num = void) -> str`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `conn` | obj | yes | — | the connection object |
| `timeout` | num | no | `void` (wait forever) | receive timeout in seconds |

Return value: `str`
- Data arrived: the received string (at most 4096 bytes per call — a partial read; the caller loops)
- Peer closed normally: `""` (the empty string)
- Called after `tcpClose`: returns `void` (idempotent, no error; `""` only means the peer closed)

Coroutine requirement: dual-mode. From the main coroutine it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends and resumes on completion while other coroutines schedule normally.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `TimeoutError` | `timeout` set and expired | `.timeoutSec` |
| `ConnectionResetError` | the connection was reset by the peer | — |
| `OSError` | other receive errors | — |

Examples:
```al
import socket

# a full receive loop
function RecvAll(conn) {
  result = ""
  while true {
  chunk = socket.tcpRecv(conn, timeout=5)
    if chunk == "" {
      break  # the peer closed
    }
    result = result + chunk
  }
  return result
}
```

##### `socket.tcpRecvBytes(conn[, maxBytes][, timeout])`

Signature: `(conn: obj, maxBytes: int = 4096, timeout: num = void) -> bytes`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `conn` | obj | yes | — | the connection object (from `tcpConnect`/`tcpAccept`) |
| `maxBytes` | int | no | `4096` | per-call read cap (1 ≤ maxBytes ≤ 1048576); larger transfers loop over calls |
| `timeout` | num | no | `void` (wait indefinitely) | receive timeout in seconds |

Return value: `bytes`
- Data arrived: the received byte sequence (a partial read: whatever is currently available, at most `maxBytes`; callers loop)
- Peer closed normally: empty bytes (`len == 0`)
- Called after `tcpClose`: returns `void` (idempotent, no error; empty bytes only signals a peer close)

Coroutine requirement: dual-mode. Called from the main coroutine (top-level code) it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends the coroutine and resumes automatically, with the remaining coroutines scheduled normally

Exceptions:

| Exception | Trigger | Attribute |
|---|---|---|
| `TypeError` | argument type mismatch; `maxBytes` out of range (outside [1, 1048576]) | — |
| `TimeoutError` | `timeout` set and elapsed | `.timeoutSec` |
| `ConnectionResetError` | the connection was reset by the peer | — |
| `OSError` | other receive errors | — |

Behavior:
- The payload is delivered as raw bytes (the `bytes` type): `\0` and non-UTF-8 bytes are untouched, so binary protocols (length fields, mask keys) parse directly
- One call reads whatever is currently available (POSIX `recv` semantics); it does not wait to fill `maxBytes`
- Paired with `socket.tcpSend(c, bytes)`, `\0` bytes survive the round trip intact

Examples:
```al
import socket

srv = socket.tcpListen("127.0.0.1", 9000, manual=true)
conn = socket.tcpAccept(srv, 10)

# a binary frame header (length field containing \0 bytes) reads as raw bytes
header = socket.tcpRecvBytes(conn, 8, 5)
payloadLen = header[0]          # a bytes index returns int (0-255)

# large transfers loop (per-call cap 1MB)
total = b""
while true {
  chunk = socket.tcpRecvBytes(conn, 1048576, 5)
  if chunk.len == 0 {
    break
  }
  total = total + chunk
}

socket.tcpClose(conn)
socket.udpClose(srv)
```

##### `socket.tcpClose(conn)`

Signature: `(conn: obj) -> void`

Behavior: closes the connection fd, frees the `SocketContext`, and clears `conn.__ctx__`. Re-closing a closed connection is an idempotent no-op.

Coroutine requirement: a synchronous function

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (§16.1 conventions); or `conn` is not a connection object from `tcpConnect` (e.g. a plain dict — a closed connection object is internally marked `__closed__`, and repeated closes take the idempotent path) |

##### `socket.udpBind(host, port)`

Signature: `(host: str, port: int) -> obj`

Return value: `obj` — the UDP socket handle container object (`type(h).name == "dict"`). The handle registers `__finalize`: when the handle is GC-collected, the fd closes and the resource frees automatically (see "Handle Lifecycle").

Coroutine requirement: a synchronous function

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type mismatch; `port` outside `[0, 65535]` | — |
| `OSError` | `bind` failed (port in use) | EADDRINUSE |
| `PermissionError` | `bind` to a privileged port without permission | EACCES |

Datagram endpoints follow the POSIX bind contract: a second `udpBind` to the same address and port raises `OSError` (EADDRINUSE) — UDP does not set `SO_REUSEADDR`, so a wildcard binding and a specific-address binding cannot silently share one port and split the datagram stream; rebinding the same port right after an explicit `udpClose` always works (datagram sockets have no TIME_WAIT). `tcpListen` keeps `SO_REUSEADDR` for fast rebinding.

Examples:
```al
import socket

u = socket.udpBind("127.0.0.1", 9000)
r = socket.udpSendTo(u, "hi", "127.0.0.1", 9000)   # send to self, receive from self
pkt = socket.udpRecvFrom(u, 2.0)                    # {data, host, port}
socket.udpClose(u)                                  # explicit close; re-closing is idempotent
```

##### `socket.udpSendTo(handle, data, host, port)`

Signature: `(handle: obj, data: str, host: str, port: int) -> int`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `handle` | obj | yes | the handle container object from `udpBind` |

Return value: `int` — the bytes actually sent

Coroutine requirement: a synchronous function

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch (§16.1 conventions); or `handle` is not a handle object from `udpBind` (e.g. a plain dict) | — |
| `DnsError` | `host` resolution failed | — |
| `OSError` | the send failed; or sending on a handle after `udpClose` | `.errno` (on send failure) |

##### `socket.udpRecvFrom(handle[, timeout])`

Signature: `(handle: obj, timeout: num = void) -> dict`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `handle` | obj | yes | — | the handle container object from `udpBind` |
| `timeout` | num | no | `void` (wait forever) | timeout in seconds |

Return value: `dict` — with these fields:

| Field | Type | Description |
|---|---|---|
| `data` | str | the received datagram |
| `host` | str | the sender's IPv4 |
| `port` | int | the sender's port |

Coroutine requirement: dual-mode. From the main coroutine it blocks cooperatively to completion (or throws on timeout); inside `co` it suspends and resumes on completion while other coroutines schedule normally.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch; or `handle` is not a valid UDP handle (a non-handle object, or already `udpClose`d) | — |
| `TimeoutError` | `timeout` set and expired | `.timeoutSec` |
| `OSError` | the receive failed (with `.errno`) | — |

Behavior:
- Returns the dict `{data, host, port}` (populating `data` plus the sender's `host`/`port`)
- Supports the `timeout` parameter; the default `void` waits forever
- Socket handles live across calls: datagrams arriving between two `udpRecvFrom` calls stay in the socket buffer and are read by the next call

##### `socket.udpClose(handle)`

Signature: `(handle: obj) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `handle` | obj | yes | the UDP handle from `udpBind`, or the listener handle from `tcpListen` |

Behavior: closes the UDP socket (or the listener handle from `tcpListen`) and frees the native resources (event-loop deregistration, fd close, internal context release), also cancelling any pending receive timeout timer on the handle. The handle container becomes invalid after closing: re-closing is an idempotent no-op (no throw); later `udpSendTo`/`udpRecvFrom` on the closed handle throw typed errors (see each function's exception table).

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (§16.1 conventions); or `handle` is not a handle object from `udpBind`/`tcpListen` |

Examples:
```al
import socket

u = socket.udpBind("127.0.0.1", 9001)
socket.udpClose(u)
socket.udpClose(u)      # idempotent no-op

srv = socket.tcpListen("127.0.0.1", 9002)
socket.udpClose(srv)    # listener handles close through udpClose too
socket.udpClose(srv)    # idempotent no-op

socket.udpClose(42)     # TypeError: not a handle object
```

### 16.4 The http Module (HTTP Client/Server)

The `http` module provides HTTP client and server functionality, with the event loop driven by `lang::EventLoop`. Both `http://` and `https://` URLs work directly because TLS is built in. TLS certificate verification is on by default: `https://` requests validate the server certificate chain and host name, and the trust store defaults to the system CAs. A verification failure throws `VerifyError` (MRO parents `ConnectionError`/`OSError`, carrying `.peerHost`/`.peerPort`). Every request verb accepts two keyword arguments: `verify` (bool, default true; if you disable verification explicitly, you carry the security responsibility yourself) and `caBundle` (str, a CA bundle path for explicitly trusting private certificates). Client URLs must be absolute: carrying an `http://` or `https://` scheme and a non-empty host; a relative path, an empty string, or a bare host name throws `ValueError`. The client never resends a failed request on its own: a transport failure (including a connection reset) surfaces as its typed exception, and retrying is the caller's decision — a non-idempotent request (POST and friends) is therefore never silently submitted twice. Request header names and values must not contain CR/LF, otherwise `ValueError` is thrown. The client request functions have two modes: called from the main coroutine (top-level code) they block cooperatively until completion; called inside `co` they suspend that coroutine, yield scheduling, and resume automatically on completion. The server works through a handle: `http.server(host, port, handler)` synchronously creates and binds the server and returns the handle immediately. `Server.serve()` has two modes and blocks until `Server.stop()` is called or the process exits. `Server.stop()` synchronously starts a graceful shutdown. For server-side TLS, after `http.server(host, port, handler, cert=..., key=...)` is given a certificate and a private key, that port listens https-only; the certificate and key must be provided as a pair. Each request is handled by its own coroutine. Every request dict carries a per-request SSE stream handle (`req["stream"]`, see below). `http.staticFile` and the stream handle methods (`stream.write`/`stream.end`) are synchronous and callable from any context. The server bounds concurrent requests: once the pending-request queue is full (256), new requests get `503`; a declared request body beyond 64MB gets `413` and the handler never runs.

Logging: the http module's transport-layer logging is controlled by the environment variable `AL_HTTP_LOG`, whose value is an integer log level (`0`=VERBOSE ... `5`=FATAL). Setting the variable enables logging into `libhttp.YYYYMMDD.log` in the current directory; when it is unset, logging is disabled by default. See §19.3.

Import:
```al
import http
```

##### Client Function Overview

| Function | Signature | Mode | Description |
| --- | --- | --- | --- |
| `http.get(url[, timeout[, connectTimeout]])` | `(str[, num[, num]]) -> Response` | dual-mode | sends GET, returning a Response object (any status code returns a Response; no `headers`/`body` parameters) |
| `http.post(url, body, headers, chunkCb, timeout, connectTimeout)` | `(str, str[, dict[, fn[, num[, num]]]]) -> Response` | dual-mode | sends POST (with `chunkCb` streaming callbacks), returning a Response |
| `http.put(url, body, headers, timeout, connectTimeout)` | `(str, str[, dict[, num[, num]]]) -> Response` | dual-mode | sends PUT, returning a Response |
| `http.delete(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | dual-mode | sends DELETE, returning a Response |
| `http.patch(url, body, headers, timeout, connectTimeout)` | `(str, str[, dict[, num[, num]]]) -> Response` | dual-mode | sends PATCH, returning a Response |
| `http.head(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | dual-mode | sends HEAD, returning a Response |
| `http.options(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | dual-mode | sends OPTIONS, returning a Response |

The streaming `chunkCb` is also dual-mode: in the main coroutine, each arriving chunk resumes the callback, which then suspends again to await the next chunk.

##### The Response Object

All client functions return a `Response` object:

| Attribute/Method | Type | Description |
|---|---|---|
| `.body` | str | the response body, UTF-8 decoded; invalid byte sequences are replaced with U+FFFD; the str view is length-carried and preserves an embedded U+0000 (like every module string), and the full raw bytes are available through `.bytes()` |
| `.status` | int | the HTTP status code (e.g. `200`, `404`, `500`) |
| `.headers` | dict[str,str] | the response headers |
| `.contentType` | str | the Content-Type header |
| `.ok` | bool | the status is in 200-299 |
| `.bytes()` | bytes | the raw response bytes, independent of `.body`'s UTF-8 decode; the raw sequence is preserved, suitable for images, audio/video, and other non-text responses |
| `.json()` | any | parses `body` as JSON; a failure throws `JSONDecodeError`. **Depends on the `json` module**: the script must `import json` first, otherwise it returns `void`, neither parsing nor reporting an error |

---

##### `http.get(url, timeout=5, connectTimeout=5)`

Signature: `(url: str, timeout: num = 5, connectTimeout: num = 5) -> Response`

Parameters (all keyword arguments, equivalent to positional):

| Parameter | Type | Default | Description |
|---|---|---|---|
| `url` | str | required | the target URL (with scheme) |

> Note: `http.get` currently does not accept `headers`/`body` parameters: `headers` is supported only by POST/PUT/PATCH/DELETE/HEAD/OPTIONS, and `body` only by POST/PUT/PATCH; passing them produces the error `TypeError: native function has no parameter named 'headers'`.

Common parameter table (each parameter applies to the client functions that support it):

| Parameter | Type | Default | Description |
|---|---|---|---|
| `body` | str | required (POST/PUT/PATCH) | the request body |
| `headers` | dict | `void` | request headers (str→str; entries of other types are skipped; header names and values must not contain CR/LF, otherwise `ValueError` is thrown; `http.get` does not accept this parameter) |
| `chunkCb` | fn | `void` | supported by `http.post` only: the streaming callback `chunkCb(chunk: str) -> bool`; returning `false` aborts the stream |
| `timeout` | num (seconds) | `5` | the total/read timeout; must be a finite positive number not above 65535 (negative, 0, NaN/inf, and out-of-range values throw `ValueError`); for streaming requests it is the idle timeout between two chunks; for LLM streaming pass a large explicit value such as `600` |
| `connectTimeout` | num (seconds) | `5` | the timeout for the TCP connect phase; same value range as `timeout`; when it exceeds `timeout`, `timeout` takes precedence. A connect-phase timeout throws `TimeoutError` (carrying `.timeoutSec`). Recorded transport constraint: the connect phase has a 10-second internal cap, so a `connectTimeout` above 10 seconds takes effect as 10 seconds |

Return value: a `Response` object (any HTTP status returns a Response, including 4xx/5xx)

Coroutine requirement: dual-mode. Called from the main coroutine it blocks cooperatively until completion, or throws on timeout; inside `co` it suspends the coroutine and resumes on completion, while other coroutines schedule normally in the meantime.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch (including a non-bool `verify` or a non-string `caBundle`) | — |
| `ValueError` | the URL lacks an `http://`/`https://` scheme or has an empty host; `timeout`/`connectTimeout` negative, 0, non-finite, or above 65535; request header names/values containing CR/LF | — |
| `DnsError` | the URL host failed to resolve | — |
| `ConnectionRefusedError` | connection refused | `.peerHost` `.peerPort` |
| `VerifyError` | TLS verification failed (self-signed certificate, expired certificate, or hostname mismatch; `verify=false` disables verification explicitly) | `.peerHost` `.peerPort` |
| `TimeoutError` | the request timed out (total timeout or connect-phase timeout) | `.timeoutSec` |
| `OSError` | other network errors (TLS failure, protocol errors, connection resets, etc.) | `.errno` |

- Returns a `Response` object; the caller distinguishes success/failure via `.status`/`.ok`/`.body`
- Failures throw the corresponding exception
- A non-200 status is not an error (4xx/5xx still return a Response; the caller checks `.ok`)

Examples:
```al
import http

# case 1: basic GET
function Fetch(url) {
  resp = http.get(url, timeout=10)
  if resp.ok {
    return resp.body
  }
  return "error " + resp.status
}

c = co Fetch("https://example.com")
<: c.result

# case 2: catching exceptions by class
function SafeFetch(url) {
  try {
    return http.get(url)
  } catch e : DnsError {
    return "DNS failed"
  } catch e : ConnectionRefusedError {
    return "connection refused"
  } catch e : TimeoutError {
    return "timed out"
  }
}

# case 3: parsing response JSON
function GetJSON(url) {
  resp = http.get(url)
  return resp.json()  # parses the body into a dict/list automatically
}
```

##### `http.post(url, body, headers=void, chunkCb=void, timeout=5, connectTimeout=5)`

Signature: see the client function overview

The `chunkCb` streaming contract:
- Signature: `chunkCb(chunk: str) -> bool`
- Called once as each chunk arrives, so chunks can be processed in real time (e.g. LLM token streams)
- Returning `true`: keep receiving
- Returning `false`: abort the stream immediately; `http.post` returns the `Response`, whose `body` holds what was received
- Throwing: the stream aborts and the exception propagates upward
- The streaming `timeout` is the idle timeout between two chunks, not a total timeout

Examples:
```al
import http

# case 1: basic POST
function PostData(url, payload) {
  resp = http.post(url, payload, headers={"Content-Type": "application/json"})
  return resp.body
}

# case 2: a streaming response (LLM scenario)
function StreamLLM(url) {
  chunks = []
  resp = http.post(url, body="", chunkCb=function(c) {
    chunks.append(c)
    return true
  }, timeout=600)
  return chunks
}

c = co StreamLLM("https://api.openai.com/v1/chat/completions")
```

##### `http.put` / `http.delete` / `http.patch` / `http.head` / `http.options`

Signatures resemble `http.get`/`http.post`, depending on whether the HTTP method carries a body:

| Function | Required | Optional |
|---|---|---|
| `http.put` | `url` `body` | `headers` `timeout` `connectTimeout` |
| `http.patch` | `url` `body` | same |
| `http.delete` | `url` | `headers` `timeout` `connectTimeout` |
| `http.head` | `url` | same (per the HTTP spec a HEAD response has no body; `.body` is usually `""`; the response headers mirror the matching GET, with `Content-Length` reflecting the GET body length) |
| `http.options` | `url` | same |

All return a `Response` object; exceptions match `http.get`.

---

##### HTTP Server Function Overview

| Interface | Signature | Mode | Description |
| --- | --- | --- | --- |
| `http.server(host, port, handler[, cert, key])` | `(str, int, function[, str, str]) -> Server` | sync | creates and binds the HTTP server, **returns the handle immediately**. With `cert`+`key` the port listens https-only. Bind failures throw `OSError` synchronously |
| `Server.serve()` | `() -> void` | dual-mode | blocks until the server stops (`stop()` is called or the process exits), returning void |
| `Server.stop()` | `() -> void` | sync | starts a graceful shutdown and returns immediately (idempotent) |
| `http.staticFile(req, rootDir)` | `(dict, str) -> dict` | sync | a static-file response helper, called from a handler, see below |

##### `req["stream"]` — the per-request SSE stream handle

Every request dict carries a `stream` key, which is a native handle bound to that request's connection. It has two methods:

| Method | Signature | Description |
|---|---|---|
| `stream.write(data)` | `(str) -> void` | writes one SSE event to the connection; the event is sent immediately and is not buffered at the call site |
| `stream.end()` | `() -> void` | closes the stream and the connection |

Lifecycle:
- The stream is activated when the handler returns `{stream: true, contentType?}`. Writes issued before that return takes effect (a writer coroutine may run first) are buffered in request order and flushed in order at activation; an `end()` called before activation is replayed after the buffered writes.
- After `end()` has been called, or after the request has been answered with a plain response, any further `write` throws `OSError` with the message `"stream already ended"`; calling `end()` again is an idempotent no-op.
- Multiple streams can run concurrently. Each request owns its handle; there is no global state and no cross-stream interference.
- `Server.stop()` force-ends every still-live stream of that server so the graceful drain cannot be blocked; a write that races the stop throws `OSError`.
- A write on a request that was answered with a plain body is rejected the same way, because its stream was never activated.

##### `http.server(host, port, handler[, cert, key])`

Signature: `(host: str, port: int, handler: function[, cert: str, key: str]) -> Server`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `host` | str | yes | bind address (e.g. `"127.0.0.1"`) |
| `port` | int | yes | bind port (0-65535; out of range throws `TypeError`) |
| `handler` | function | yes | the request handler (see "Request dict structure" and "Handler return values") |
| `cert` | str | no | TLS certificate (PEM); when provided the port listens https-only; a non-string value throws `TypeError` (it never silently falls back to a plaintext listener) |
| `key` | str | no | TLS private key (PEM); must be provided together with `cert` (otherwise `TypeError`) |

Behavior: constructs and binds the server synchronously, returning the `Server` handle immediately on success. A bind failure (for example the port is in use) throws `OSError` synchronously, so the error surfaces at the construction site rather than after the service starts. The server accepts requests as soon as it is created; whether it blocks waiting for a stop is decided by `Server.serve()`.

The Server handle is an Object with two methods: `serve()` (dual-mode) and `stop()` (sync). Dropping the handle does not destroy the server; it lives until `stop()` is called or the process exits.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type mismatch / missing arguments / only one of `cert` and `key` given | — |
| `OSError` | bind failure (port in use etc.) or certificate/key load failure | EADDRINUSE |

##### `Server.serve()`

Signature: `() -> void`, dual-mode.

| Calling context | Behavior |
|---|---|
| Main coroutine (top-level code) | blocks until the server stops, returning void; code after it does not run until the stop. The one-line static server `al 'import http http.server("127.0.0.1",8080,handler).serve()'` relies on exactly this behavior |
| Inside a `co` coroutine | suspends the serve coroutine while the server runs in the background; the main coroutine and the other coroutines schedule normally. After `stop()`, the serve coroutine resumes once with a void result |

Completion paths: the only in-process completion signal is `Server.stop()`. A server whose `stop()` is never called never completes, and the serve call blocks until process exit. This degenerate case of a call that never completes is the same as calling `fs.readFile` on a pipe that is never closed, and it needs no special handling.

Execution model: each incoming request is handled by an independent handler child coroutine, and the handler may use any dual-mode I/O without blocking other requests; the serve coroutine itself does not participate in request handling, it only waits for the shutdown.

Exceptions:

| Exception | Trigger |
|---|---|
| `RuntimeError` | the same server already has a `serve()` waiting |
| `TypeError` | called on a non-Server object |

Edge case: `serve()` on an already-stopped server returns void immediately.

##### `Server.stop()`

Signature: `() -> void`, synchronous, idempotent, non-blocking.

Behavior: starts the graceful shutdown and returns immediately. The steps are:
1. New connections stop being accepted (new requests get 503);
2. Every still-live SSE stream of the server is force-ended (each request owns its stream handle; a write that races the stop throws `OSError`);
3. In-flight handler child coroutines continue until their responses are fully written (the drain);
4. When draining completes, the listener closes, the port is freed and can be rebound immediately, and `serve()` resumes, returning void.

In-flight request draining advances asynchronously: `stop()` itself does not wait. To wait for the drain to complete, wait for the corresponding `serve()` to finish (`.wait()` / `.result` on the handle). For a server on which `serve()` was never called, `stop()` is a pure teardown. Any coroutine, the handler itself included, may call it.

Edge cases: a repeated `stop()` is a no-op; `serve()` after stop returns void.

##### `http.staticFile(req, rootDir)`

Signature: `(req: dict, rootDir: str) -> dict`, synchronous. A static-file response helper. Call it in a handler and return its result to serve static files:

```al
s = http.server("127.0.0.1", 8080, function(req) {
    return http.staticFile(req, "/var/www")
}).serve()   # the main coroutine blocks until process exit
```

| Behavior | Description |
|---|---|
| Resolution | the query is stripped from `req.path`, then it is URL-decoded and lexically normalized (`..` escapes are rejected; traversal requests always return 404; files outside rootDir are never served) |
| Containment | the hit file must still resolve inside rootDir after symlink resolution: a symlink inside the root pointing outside, and a NUL byte in the URL, both answer 404; containment is unconditional and does not depend on the gate |
| Gating | under `--permission` the RESOLVED served path is judged per request as `fs.read` (the path is computed from the URL inside the module, so the call boundary cannot judge it); audit mode logs one event line per served file and proceeds |
| Directories | when the path resolves to a directory, `index.html` is tried (404 when it is absent; no directory listing is generated) |
| File type | only regular files are served: a named pipe (FIFO), a device node, or any other non-regular entry answers 404 and never blocks the handler waiting for a writer |
| MIME | guessed by extension (extension matching is case-insensitive — `IMG.PNG` serves `image/png`; html/css/js/json/png/jpg/gif/svg/ico/txt/xml/pdf/wasm/woff/mp3/mp4...), unknown types become `application/octet-stream` |
| Returns | `{status: 200, body: <file content>, contentType: <MIME>}` or `{status: 404, body: "Not Found", contentType: "text/plain"}` |

Handler recipe: how the old data-mode behavior is implemented with a handler (the arg=dict input mode was removed):

```al
# route dict (formerly the arg=dict mode; GET/HEAD/DELETE/OPTIONS answer static text,
# POST/PUT/PATCH echo the request body with an X-Test header -- matching the old contract)
function RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}
s = http.server("127.0.0.1", 8080, RouteHandler({"/hello": "Hello!"}))

# the default-response form (formerly arg=void)
s = http.server("127.0.0.1", 8080, function(req) {
    return "Hello from ALang HTTP Server\n"
})
```

The following clarifies common misreadings:

| Misreading | Fact |
|---|---|
| "serve blocks the whole program/event loop" | it blocks only the calling coroutine. After `co { s.serve() }` the main coroutine and the others keep running and requests keep being handled |
| "dropping the handle stops the server" | no. The server lives until `stop()` or process exit; `stop()` is the only in-process shutdown |
| "stop() returns only after draining" | no. `stop()` returns immediately; draining advances asynchronously, and completion is signalled by `serve()` returning void |
| "a server can re-enter serve / be awaited repeatedly" | it cannot. Only one `serve()` waiter is allowed per server at any time |

Every server supports all 7 HTTP methods: GET, POST, PUT, DELETE, PATCH, HEAD, OPTIONS.

##### Request Dict Structure (handler mode)

The `req` dict a handler receives:

| Key | Type | Description |
|---|---|---|
| `method` | str | the HTTP method (`"GET"`/`"POST"`/...) |
| `path` | str | the request path (e.g. `"/hello"`) |
| `body` | str | the request body (`""` when absent) |
| `headers` | dict[str,str] | the request headers |
| `stream` | stream handle | the per-request SSE stream handle (`write`/`end` methods, see below); inert unless the handler returns `{stream: true}` |

##### Handler Return Values

| Return type | Effect |
|---|---|
| `str` | status 200, `Content-Type: text/plain`, the string as the body |
| `dict` | may contain `body`/`status`/`contentType`/`stream` fields |
| `void` | status 204, no body |
| `false` (bool) | status 204, then a **graceful server stop** (`serve()` returns) |

dict fields:

| Field | Type | Default | Description |
|---|---|---|---|
| `body` | str | `""` | the response body |
| `status` | int | `200` | status code |
| `contentType` | str | `"text/plain"` | Content-Type |
| `stream` | bool \| int | `false` | `true` starts an SSE stream |
| `stop` | bool | `false` | `true` gracefully stops the server after the response (equivalent to the handler returning `false`) |

---

##### Comprehensive Examples

```al
import http
import time

# case 1: handler mode (a background service)
function HandleRequest(req) {
  if req["method"] == "GET" && req["path"] == "/hello" {
    return "Hello from ALang!"
  }
  return {"status": 404, "body": "Not Found"}
}

s = http.server("127.0.0.1", 8080, HandleRequest)
c = co { s.serve() }
time.sleep(2)  # let the server run a while (it is destroyed with the process)
s.stop()       # graceful shutdown: the serve coroutine completes with void
```

```al
# case 2: SSE streaming - the handler owns the per-request stream handle and
# spawns a writer coroutine (writes may start before the {stream:true} return
# is applied; they are replayed in order at activation)
function HandleSSE(req) {
  st = req["stream"]
  co {
    for i : range(5) {
      st.write("data: event " + i + "\n\n")
      time.sleep(0.5)
    }
    st.end()
  }
  return {"stream": true}
}

s = http.server("127.0.0.1", 8081, HandleSSE)
co { s.serve() }
```

```al
# case 3: the route-dict recipe (co background) + client verification
function RouteHandler(routes) {
  return function(req) {
    if routes.has(req["path"]) { return routes[req["path"]] }
    return {"status": 404, "body": "Not Found"}
  }
}
s = http.server("127.0.0.1", 8082, RouteHandler({"/hello": "Hello!"}))
co { s.serve() }
time.sleep(0.2)
resp = http.get("http://127.0.0.1:8082/hello")
assert(resp.body == "Hello!")
s.stop()
```

```al
# case 4: static file service + a one-line server
# script form (background):
s = http.server("0.0.0.0", 3000, function(req) {
  return http.staticFile(req, "/var/www")
})
co { s.serve() }
# ... the main coroutine continues; s.stop() or process exit stops the service

# a one-line command-line static server (the main coroutine blocks; Ctrl-C exits):
#   al 'import http http.server("127.0.0.1", 8080, function(req) {
#         return http.staticFile(req, "/var/www")
#       }).serve()'
```

Stop-semantics example:

```al
s = http.server("127.0.0.1", 8083, handler)
c = co { s.serve() }
time.sleep(1)
s.stop()                # returns immediately; draining advances asynchronously
c.wait(5000)            # void -- the serve coroutine completes once draining is done
http.server("127.0.0.1", 8083, handler)  # the port was freed; rebind immediately
```

### 16.5 The math Module

The `math` module provides math functions and constants, built on libm (the C standard math library). All functions take `int|float` arguments (converted to `double`); most return `float`, but `min`/`max`/`clamp`/`sum`/`prod` keep `int` when both arguments are `int`, `sign`/`gcd`/`lcm` return `int`, and the `is*` predicates return `bool` (see the function table). A `bool` argument is not treated as `int`; passing one throws `TypeError`.

Import:
```al
import math
```

##### Constants

| Constant | Type | Value | Description |
|---|---|---|---|
| `math.pi` | float | 3.141592653589793 | π |
| `math.e` | float | 2.718281828459045 | Euler's number e |
| `math.inf` | float | +∞ | positive infinity |
| `math.nan` | float | NaN | not a number (`nan != nan`) |

##### Function Overview

| Category | Function | Signature | Description |
| --- | --- | --- | --- |
| Basic (21) | `math.sqrt(x)` | `(num) -> float` | square root; negative input throws `DomainError` |
| Basic (21) | `math.pow(x, y)` | `(num, num) -> float` | power `x^y` (`0^0=1`); a negative base with a fractional exponent throws `DomainError`, overflow throws `OverflowError` |
| Basic (21) | `math.sin(x)` | `(num) -> float` | sine (radians) |
| Basic (21) | `math.cos(x)` | `(num) -> float` | cosine (radians) |
| Basic (21) | `math.tan(x)` | `(num) -> float` | tangent (radians) |
| Basic (21) | `math.asin(x)` | `(num) -> float` | arcsine; domain `[-1, 1]`, out of range throws `DomainError` |
| Basic (21) | `math.acos(x)` | `(num) -> float` | arccosine; domain `[-1, 1]`, out of range throws `DomainError` |
| Basic (21) | `math.atan(x)` | `(num) -> float` | arctangent |
| Basic (21) | `math.atan2(y, x)` | `(num, num) -> float` | two-argument arctangent (quadrant-aware) |
| Basic (21) | `math.exp(x)` | `(num) -> float` | computes `e^x`; overflow throws `OverflowError` |
| Basic (21) | `math.log(x)` | `(num) -> float` | natural log; `log(0)` returns `-inf` (no throw), negatives throw `DomainError` |
| Basic (21) | `math.log2(x)` | `(num) -> float` | base-2 log; edge behavior matches `log` |
| Basic (21) | `math.log10(x)` | `(num) -> float` | base-10 log; edge behavior matches `log` |
| Basic (21) | `math.ceil(x)` | `(num) -> float` | ceiling (returns float) |
| Basic (21) | `math.floor(x)` | `(num) -> float` | floor (returns float) |
| Basic (21) | `math.div(a, b)` | `(int, int) -> int` | integer division: the quotient truncated toward zero (satisfies `a == b * div(a, b) + a % b` with `%`), exact for large magnitudes; a zero divisor raises `ZeroDivisionError`, `INT64_MIN / -1` raises `OverflowError` |
| Basic (21) | `math.round(x)` | `(num) -> float` | round half away from zero (C `round()`, not banker's) |
| Basic (21) | `math.trunc(x)` | `(num) -> float` | truncates the fraction toward zero |
| Basic (21) | `math.fabs(x)` | `(num) -> float` | absolute value |
| Basic (21) | `math.random()` | `() -> float` | a random float in `[0.0, 1.0)` |
| Basic (21) | `math.min(a, b)` | `(num, num) -> int\|float` | the lesser of the two numbers; when both arguments are `int` the result is `int`, and for mixed arguments or two `float` arguments it is `float` |
| Basic (21) | `math.max(a, b)` | `(num, num) -> int\|float` | the greater of the two numbers; the type rules are the same as for `min` |
| Classification | `math.isinf(x)` | `(num) -> bool` | whether the value is ±infinity (camelCase alias `math.isInf`) |
| Classification | `math.isnan(x)` | `(num) -> bool` | whether the value is NaN (camelCase alias `math.isNaN`) |
| Classification | `math.isfinite(x)` | `(num) -> bool` | whether the value is finite (not inf and not nan) |
| Hyperbolic | `math.sinh(x)` | `(num) -> float` | hyperbolic sine |
| Hyperbolic | `math.cosh(x)` | `(num) -> float` | hyperbolic cosine |
| Hyperbolic | `math.tanh(x)` | `(num) -> float` | hyperbolic tangent |
| Hyperbolic | `math.asinh(x)` | `(num) -> float` | inverse hyperbolic sine |
| Hyperbolic | `math.acosh(x)` | `(num) -> float` | inverse hyperbolic cosine; domain `[1, +∞)`, out of range throws `DomainError` |
| Hyperbolic | `math.atanh(x)` | `(num) -> float` | inverse hyperbolic tangent; domain `(-1, 1)`, out of range throws `DomainError` |
| Utility | `math.hypot(*coords)` | `(...num) -> float` | the Euclidean norm `sqrt(sum(x_i^2))` (variadic) |
| Utility | `math.copysign(x, y)` | `(num, num) -> float` | |x| with y's sign |
| Utility | `math.fmod(x, y)` | `(num, num) -> float` | float modulo (C `fmod`, the result shares x's sign) |
| Utility | `math.gcd(*ints)` | `(...int) -> int` | greatest common divisor (variadic; a 0 argument throws `ValueError`) |
| Utility | `math.lcm(*ints)` | `(...int) -> int` | least common multiple (variadic; a 0 argument throws `ValueError`) |
| Utility | `math.degrees(x)` | `(num) -> float` | radians → degrees (`x * 180 / pi`) |
| Utility | `math.radians(x)` | `(num) -> float` | degrees → radians (`x * pi / 180`) |
| Utility | `math.cbrt(x)` | `(num) -> float` | cube root (accepts negatives, `cbrt(-8) = -2`) |
| Utility | `math.sign(x)` | `(num) -> int` | sign: `-1`/`0`/`1` |
| Utility | `math.clamp(x, lo, hi)` | `(num, num, num) -> num` | clamps `x` into `[lo, hi]` (`lo > hi` throws `ValueError`) |
| Statistics | `math.sum(arr)` | `(list[num]) -> num` | list sum; an empty list returns `0` |
| Statistics | `math.prod(arr)` | `(list[num]) -> num` | list product; an empty list returns `1` |
| Statistics | `math.mean(arr)` | `(list[num]) -> float` | arithmetic mean (an empty list throws `ValueError`) |
| Statistics | `math.variance(arr)` | `(list[num]) -> float` | population variance (an empty list throws `ValueError`) |
| Statistics | `math.stddev(arr)` | `(list[num]) -> float` | population standard deviation (`sqrt(variance)`) |
| Statistics | `math.median(arr)` | `(list[num]) -> float` | median (the middle of the sorted list; for even counts the average of the middle two) |
| Special | `math.ldexp(x, i)` | `(num, int) -> float` | computes `x * 2^i`; overflow throws `OverflowError` |
| Special | `math.frexp(x)` | `(num) -> [float, int]` | decomposes into `[mantissa, exponent]` (`x = mantissa * 2^exponent`, mantissa ∈ [0.5, 1)) |
| Special | `math.modf(x)` | `(num) -> [float, float]` | decomposes into `[fraction, integer]` (both signed) |
| Special | `math.erf(x)` | `(num) -> float` | the error function |
| Special | `math.erfc(x)` | `(num) -> float` | the complementary error function (`1 - erf(x)`) |
| Special | `math.tgamma(x)` | `(num) -> float` | the gamma function |
| Special | `math.lgamma(x)` | `(num) -> float` | the natural log of the gamma function |
| Random | `math.seed(n)` | `(int) -> void` | seeds the mt19937 generator with `n`, making later `random()` sequences reproducible |

---

##### Basic Functions

Signatures and return values:

| Function | Signature | Behavior |
|---|---|---|
| `math.sqrt(x)` | `(num) -> float` | square root; `sqrt(-1)` throws `DomainError` |
| `math.pow(x, y)` | `(num, num) -> float` | `x^y`; `0^0=1`; a negative base with a fractional exponent throws `DomainError`; overflow throws `OverflowError` |
| `math.sin(x)` | `(num) -> float` | sine (radians) |
| `math.cos(x)` | `(num) -> float` | cosine (radians) |
| `math.tan(x)` | `(num) -> float` | tangent (radians); near `pi/2` it returns a large value |
| `math.asin(x)` | `(num) -> float` | arcsine; domain `[-1, 1]`; out of range throws `DomainError` |
| `math.acos(x)` | `(num) -> float` | arccosine; domain `[-1, 1]`; out of range throws `DomainError` |
| `math.atan(x)` | `(num) -> float` | arctangent |
| `math.atan2(y, x)` | `(num, num) -> float` | two-argument arctangent (quadrant-aware) |
| `math.exp(x)` | `(num) -> float` | `e^x`; overflow throws `OverflowError` |
| `math.log(x)` | `(num) -> float` | natural log; `log(0)` returns `-inf` (it does not throw); `log(-1)` throws `DomainError` |
| `math.log2(x)` | `(num) -> float` | base-2 log; edge behavior matches `log` |
| `math.log10(x)` | `(num) -> float` | base-10 log; edge behavior matches `log` |
| `math.ceil(x)` | `(num) -> float` | ceiling (returns float) |
| `math.floor(x)` | `(num) -> float` | floor (returns float) |
| `math.div(a, b)` | `(int, int) -> int` | integer division: quotient truncated toward zero, identity with `%`; a zero divisor raises `ZeroDivisionError`, `INT64_MIN / -1` raises `OverflowError` |
| `math.round(x)` | `(num) -> float` | round half away from zero (C `round()`, not banker's) |
| `math.trunc(x)` | `(num) -> float` | truncates the fraction toward zero |
| `math.fabs(x)` | `(num) -> float` | absolute value |
| `math.random()` | `() -> float` | a random float in `[0.0, 1.0)` |
| `math.min(a, b)` | `(num, num) -> int\|float` | when both arguments are `int` the result is `int`; for mixed arguments or two `float` arguments it is `float` |
| `math.max(a, b)` | `(num, num) -> int\|float` | same as `min` |

Common exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (including `bool`/`str`/`list` etc.) or argument count mismatch |
| `DomainError` | math domain errors (`sqrt(-1)`, `log(-1)`, `asin(2)`, etc.) |
| `OverflowError` | numeric overflow (`pow` overflow, `exp` overflow, etc.) |

Behavior:
- Type errors throw `TypeError` (non-numeric arguments are never silently treated as `0.0`)
- `sqrt(-1)`, `log(-1)`, `asin(2)` etc. throw `DomainError`
- `log(0)` returns `-inf` (the industry convention; it does not throw)
- `pow` overflow throws `OverflowError`
- `bool` arguments are not treated as `int`

Examples:
```al
import math

# basic operations
<: math.sqrt(16)          # 4.0
<: math.pow(2, 10)        # 1024.0
<: math.pi                # 3.141592653589793
<: math.ceil(3.2)         # 4.0
<: math.floor(3.8)        # 3.0
<: math.round(2.5)        # 3.0 (round half away from zero)
<: math.round(-2.5)       # -3.0
<: math.trunc(-3.8)       # -3.0
<: math.fabs(-5)          # 5.0

# trigonometry
<: math.sin(0)            # 0.0
<: math.cos(0)            # 1.0
<: math.tan(math.pi / 4)  # ~1.0

# logarithms
<: math.log(math.e)       # 1.0
<: math.log2(8)           # 3.0
<: math.log10(100)        # 2.0
<: math.log(0)            # -inf (not throws)
<: math.exp(1)            # 2.718281828459045

# DomainError
try {
  math.sqrt(-1)
} catch e : DomainError {
  <: "cannot take the square root of a negative number"
}

# TypeError (bool is not treated as int)
try {
  math.sqrt(true)
} catch e : TypeError {
  <: "the argument must be a num"
}

# random numbers
r = math.random()
assert(r >= 0.0 && r < 1.0)

# min/max type preservation
<: math.min(3, 7)         # 3 (int)
<: math.min(3.5, 7)       # 3.5 (float, mixed types)
<: math.max(3.0, 7.0)     # 7.0 (float)
```

##### Classification Functions

| Function | Signature | Behavior |
|---|---|---|
| `math.isinf(x)` | `(num) -> bool` | whether the value is ±infinity |
| `math.isInf(x)` | `(num) -> bool` | same as `isinf` (camelCase alias) |
| `math.isnan(x)` | `(num) -> bool` | whether the value is NaN |
| `math.isNaN(x)` | `(num) -> bool` | same as `isnan` (camelCase alias) |
| `math.isfinite(x)` | `(num) -> bool` | whether the value is finite (not inf and not nan) |
| `math.isFinite(x)` | `(num) -> bool` | same as `isfinite` (camelCase alias) |

Examples:
```al
import math

assert(math.isinf(math.inf) == true)
assert(math.isinf(1.0) == false)
assert(math.isnan(math.nan) == true)
assert(math.isnan(1.0) == false)
assert(math.isfinite(1.0) == true)
assert(math.isfinite(math.inf) == false)
assert(math.isfinite(math.nan) == false)
```

##### Hyperbolic Functions

| Function | Signature | Description |
|---|---|---|
| `math.sinh(x)` | `(num) -> float` | hyperbolic sine |
| `math.cosh(x)` | `(num) -> float` | hyperbolic cosine |
| `math.tanh(x)` | `(num) -> float` | hyperbolic tangent |
| `math.asinh(x)` | `(num) -> float` | inverse hyperbolic sine |
| `math.acosh(x)` | `(num) -> float` | inverse hyperbolic cosine; domain `[1, +∞)`, out of range throws `DomainError` |
| `math.atanh(x)` | `(num) -> float` | inverse hyperbolic tangent; domain `(-1, 1)`, out of range throws `DomainError` |

Examples:
```al
import math
<: math.sinh(0)       # 0.0
<: math.cosh(0)       # 1.0
<: math.tanh(0)       # 0.0
<: math.asinh(0)      # 0.0
```

##### Utility Functions

| Function | Signature | Description |
|---|---|---|
| `math.hypot(*coords)` | `(...num) -> float` | the Euclidean norm `sqrt(sum(x_i^2))` |
| `math.copysign(x, y)` | `(num, num) -> float` | `|x|` with y's sign |
| `math.fmod(x, y)` | `(num, num) -> float` | float modulo (C `fmod`, the result shares x's sign) |
| `math.gcd(*ints)` | `(...int) -> int` | greatest common divisor |
| `math.lcm(*ints)` | `(...int) -> int` | least common multiple |
| `math.degrees(x)` | `(num) -> float` | radians → degrees (`x * 180 / pi`) |
| `math.radians(x)` | `(num) -> float` | degrees → radians (`x * pi / 180`) |
| `math.cbrt(x)` | `(num) -> float` | cube root (accepts negatives, `cbrt(-8) = -2`) |
| `math.sign(x)` | `(num) -> int` | sign: `-1`/`0`/`1` |
| `math.clamp(x, lo, hi)` | `(num, num, num) -> num` | clamps `x` into `[lo, hi]` |

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | a `gcd`/`lcm` argument is 0; `clamp`'s `lo > hi` |

Examples:
```al
import math

# hypot: the 2D distance
<: math.hypot(3, 4)        # 5.0
<: math.hypot(1, 1, 1)     # 1.7320508... (3D)

# copysign
<: math.copysign(3, -1)    # -3.0
<: math.copysign(-3, 1)   # 3.0

# fmod
<: math.fmod(10.5, 3)     # 1.5 (shares 10.5's sign)
<: math.fmod(-10, 3)      # -1.0

# gcd / lcm
<: math.gcd(12, 18)        # 6
<: math.gcd(12, 18, 24)   # 6 (variadic)
<: math.lcm(4, 6)          # 12

# degrees / radians
<: math.degrees(math.pi)   # 180.0
<: math.radians(180)       # 3.141592653589793

# cbrt
<: math.cbrt(27)           # 3.0
<: math.cbrt(-8)           # -2.0 (negatives accepted, unlike sqrt)

# sign
<: math.sign(-5)           # -1
<: math.sign(0)            # 0
<: math.sign(3.14)         # 1

# clamp
<: math.clamp(15, 0, 10)   # 10
<: math.clamp(-5, 0, 10)   # 0
<: math.clamp(5, 0, 10)    # 5
```

##### Statistics Functions

| Function | Signature | Description |
|---|---|---|
| `math.sum(arr)` | `(list[num]) -> num` | sum; an empty list returns `0` |
| `math.prod(arr)` | `(list[num]) -> num` | product; an empty list returns `1` |
| `math.mean(arr)` | `(list[num]) -> float` | arithmetic mean |
| `math.variance(arr)` | `(list[num]) -> float` | population variance |
| `math.stddev(arr)` | `(list[num]) -> float` | population standard deviation (`sqrt(variance)`) |
| `math.median(arr)` | `(list[num]) -> float` | median (the middle of the sorted list) |

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not a list or its elements are not nums |
| `ValueError` | `mean`/`variance`/`stddev`/`median` on an empty list |

Examples:
```al
import math

nums = [1, 2, 3, 4, 5]
<: math.sum(nums)          # 15
<: math.prod(nums)         # 120
<: math.mean(nums)         # 3.0
<: math.variance(nums)      # 2.0
<: math.stddev(nums)        # 1.4142135...
<: math.median(nums)       # 3.0
<: math.median([1, 2, 3, 4])  # 2.5 (even count: the average of the middle two)

<: math.sum([])             # 0
<: math.prod([])            # 1
```

##### Special Functions

| Function | Signature | Description |
|---|---|---|
| `math.ldexp(x, i)` | `(num, int) -> float` | `x * 2^i`; overflow throws `OverflowError` |
| `math.frexp(x)` | `(num) -> [float, int]` | decomposes into `[mantissa, exponent]`, `x = mantissa * 2^exponent`, `mantissa ∈ [0.5, 1)` |
| `math.modf(x)` | `(num) -> [float, float]` | decomposes into `[fraction, integer]` (both signed) |
| `math.erf(x)` | `(num) -> float` | the error function |
| `math.erfc(x)` | `(num) -> float` | the complementary error function (`1 - erf(x)`) |
| `math.tgamma(x)` | `(num) -> float` | the gamma function |
| `math.lgamma(x)` | `(num) -> float` | the natural log of the gamma function |

Examples:
```al
import math

# ldexp / frexp
<: math.ldexp(0.5, 3)       # 4.0 (0.5 * 2^3)
parts = math.frexp(8.0)     # [0.5, 4] (8 = 0.5 * 2^4)
<: parts[0]                  # 0.5
<: parts[1]                  # 4

# modf
parts = math.modf(-3.7)     # [-0.7, -3.0]
<: parts[0]                  # -0.7
<: parts[1]                  # -3.0

# erf / erfc
<: math.erf(0)               # 0.0
<: math.erf(math.inf)        # 1.0
<: math.erfc(0)              # 1.0

# tgamma / lgamma
<: math.tgamma(5)            # 24.0 (4!)
<: math.lgamma(5)            # ~3.178 (ln(24))
```

##### `math.seed(n)`

Signature: `(n: int) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `n` | int | yes | the random seed |

Behavior: seeds the mt19937 generator with `n`, making later `math.random()` sequences deterministically reproducible.

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not an int or the count mismatches |

Examples:
```al
import math

math.seed(42)
r1 = math.random()
r2 = math.random()

math.seed(42)  # reset to the same seed
assert(math.random() == r1)
assert(math.random() == r2)
```

### 16.6 The array Module (Arrays / Matrices)

The `array` module provides the ndarray (N-dimensional array) object, supporting 1D vector and 2D matrix construction, element-wise operations, broadcasting, reductions, and linear algebra. The underlying C++ storage is float64 (row-major); all values are converted to `float64` at construction, and `.dtype` is always `"float64"`.

Only 1D and 2D are supported: 3D+ input is rejected (`ValueError`). For 3D+ tensors use the `tensor` type (see §15.4).

Since ALang has no operator overloading, all operations are method calls (e.g. `a.matmul(b)`).

Import:
```al
import array
```

##### Module-Level Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `array.ndarray(list)` | `(list) -> ndarray` | builds a 1D vector or 2D matrix from a (nested) list, all values converting to `float64` |
| `array.zeros(r[, c])` | `(int[, int]) -> ndarray` | an all-0 array; without `c` a 1D vector, with `c` an r×c matrix |
| `array.ones(r[, c])` | `(int[, int]) -> ndarray` | an all-1 array; shape rules as `zeros` |
| `array.eye(n)` | `(int) -> ndarray` | the n×n identity matrix (diagonal 1.0, the rest 0.0) |
| `array.arange(stop)` / `(start, stop[, step])` | `(num[, num[, num]]) -> ndarray` | an arithmetic 1D array over the half-open `[start, stop)` with a step (negative allowed) |
| `array.zerosLike(a)` | `(ndarray) -> ndarray` | an all-0 array shaped like `a` |
| `array.onesLike(a)` | `(ndarray) -> ndarray` | an all-1 array shaped like `a` |
| `array.linspace(start, stop, num)` | `(num, num[, int=50]) -> ndarray` | `num` evenly spaced samples over `[start, stop]` (endpoints included) |
| `array.diag(list \| ndarray)` | `(list\|ndarray) -> ndarray` | builds a 2D square matrix with the input as its diagonal (the rest 0) |
| `array.full(shape, val)` | `(int\|list, num) -> ndarray` | an array filled with `val` (shape an int or `[r, c]`) |
| `array.identity(n)` | `(int) -> ndarray` | an alias of `eye(n)` (the n×n identity matrix) |
| `array.fromBytes(bytes, dtype)` | `(bytes[, str="float64"]) -> ndarray` | interprets the raw bytes as little-endian float64 into a 1D array (the byte count must be a multiple of 8; a non-str dtype is silently treated as the default `float64`, no error) |

---

##### `array.ndarray(list)`

Signature: `(list: list) -> ndarray`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `list` | list | yes | a (nested) list; a 1D list → a vector, a 2D list → a matrix |

Return value: `ndarray` — a 1D or 2D array, values converted to `float64`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not a list |
| `ValueError` | argument count mismatch (including missing arguments); a non-rectangular 2D input; mixed 1D/2D; non-numeric elements; 3D+ input; an empty list |

Edge cases:
- 1D: `[1, 2, 3]` → shape `[3]`
- 2D: `[[1, 2], [3, 4]]` → shape `[2, 2]`
- Mixed int/float: converts to `float64` automatically
- Single-element 1D: `[42]` → shape `[1]`
- 1×1 2D: `[[42]]` → shape `[1, 1]`
- 3D+ input: `[[[1,2]]]` throws `ValueError` (the inner list counts as a non-numeric element)

Examples:
```al
import array

# a 1D vector
v = array.ndarray([1, 2, 3, 4])
assert(v.shape[0] == 4 && v.ndim == 1)

# a 2D matrix
m = array.ndarray([[1, 2, 3], [4, 5, 6]])
assert(m.shape[0] == 2 && m.shape[1] == 3 && m.ndim == 2)

# mixed int/float
mix = array.ndarray([1, 2.5, 3])
assert(mix.toList()[1] == 2.5)

# a non-rectangular input throws ValueError
try {
  array.ndarray([[1, 2], [3]])
} catch e : ValueError {
  <: "non-rectangular"
}
```

##### `array.zeros(r[, c])` / `array.ones(r[, c])` / `array.full(shape, val)`

Signatures:
- `array.zeros(r: int, c: int = void) -> ndarray` — an all-zero array
- `array.ones(r: int, c: int = void) -> ndarray` — an all-one array
- `array.full(shape: int|list, val: num) -> ndarray` — filled with `val`

Parameters:

| Function | Parameter | Description |
|---|---|---|
| `zeros` / `ones` | `r` (int, required) | rows (2D) or length (1D) |
| `zeros` / `ones` | `c` (int, optional) | columns; omitted → a 1D vector |
| `full` | `shape` (int or `[r, c]`) | the shape |
| `full` | `val` (num, required) | the fill value |

Return value: `ndarray`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `r <= 0` or `c <= 0` |

Examples:
```al
import array

a = array.zeros(5)              # 1D, shape [5], all 0.0
b = array.zeros(2, 3)           # 2D, shape [2, 3]
c = array.ones(4)               # 1D, shape [4], all 1.0
d = array.full(3, 7.5)          # 1D, shape [3], all 7.5
e = array.full([2, 2], -1)      # 2D, shape [2, 2], all -1.0
```

##### `array.eye(n)` / `array.identity(n)`

Signatures:
- `array.eye(n: int) -> ndarray` — the n×n identity matrix
- `array.identity(n: int) -> ndarray` — an alias of `eye(n)`

Return value: a 2D ndarray with a diagonal of 1.0 and the rest 0.0

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not an int |
| `ValueError` | argument count mismatch (including missing arguments); `n <= 0` |

Examples:
```al
import array
I = array.eye(3)
# [[1, 0, 0],
#  [0, 1, 0],
#  [0, 0, 1]]
```

##### `array.arange(stop)` / `(start, stop[, step])`

Signatures:
- `array.arange(stop: num) -> ndarray` — `[0, stop)`
- `array.arange(start: num, stop: num) -> ndarray` — `[start, stop)`
- `array.arange(start: num, stop: num, step: num) -> ndarray` — with a step

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `start` | num | no | `0` | the starting value |
| `stop` | num | yes | — | the end value (**exclusive**) |
| `step` | num | no | `1` | the step; may be negative |

Return value: a 1D ndarray of `start + i*step`, `i ∈ [0, count)`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `step == 0` |

Behavior:
- Half-open interval: `array.arange(10, 0, -3)` returns `[10, 7, 4, 1]` (4 elements), including the boundary value `1`
- `step > 0` with `stop <= start`: an empty array
- `step < 0` with `stop >= start`: an empty array

Examples:
```al
import array

<: array.arange(5).toList()              # [0, 1, 2, 3, 4]
<: array.arange(1, 7).toList()          # [1, 2, 3, 4, 5, 6]
<: array.arange(0, 10, 2).toList()       # [0, 2, 4, 6, 8]
<: array.arange(5, 1, -2).toList()       # [5, 3]
<: array.arange(10, 0, -3).toList()      # [10, 7, 4, 1] (bug fixed)
<: array.arange(0.0, 1.0, 0.25).toList()  # [0.0, 0.25, 0.5, 0.75]
```

##### `array.linspace(start, stop, num=50)`

Signature: `(start: num, stop: num, num: int = 50) -> ndarray`

Return value: a 1D ndarray of `num` evenly spaced samples including both `start` and `stop`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `num < 1` |

Examples:
```al
import array
<: array.linspace(0, 1, 5).toList()   # [0.0, 0.25, 0.5, 0.75, 1.0]
<: array.linspace(-1, 1, 3).toList()  # [-1.0, 0.0, 1.0]
```

##### `array.diag(list|ndarray)`

Signature: `(input: list|ndarray) -> ndarray`

Return value: a 2D square matrix with the input on its diagonal, the rest 0

Examples:
```al
import array
d = array.diag([1, 2, 3])
# [[1, 0, 0],
#  [0, 2, 0],
#  [0, 0, 3]]
```

##### `array.zerosLike(a)` / `array.onesLike(a)`

Signatures:
- `array.zerosLike(a: ndarray) -> ndarray` — an all-zero array of the same shape
- `array.onesLike(a: ndarray) -> ndarray` — an all-one array of the same shape

Exceptions: `TypeError` (the argument is not an ndarray)

##### `array.fromBytes(bytes, dtype="float64")`

Signature: `(data: bytes, dtype: str = "float64") -> ndarray`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `data` | bytes | yes | — | the raw bytes |
| `dtype` | str | no | `"float64"` | only `"float64"` is supported (other values raise `ValueError`) |

Return value: a 1D ndarray interpreting the bytes as little-endian float64

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `dtype` is not `"float64"`; the byte count is not a multiple of 8 |

---

##### ndarray Properties

| Property | Type | Description |
|---|---|---|
| `.shape` | `list[int]` | the shape; a vector `[n]`, a matrix `[r, c]` |
| `.ndim` | `int` | the dimension count (1 or 2, never 3D+) |
| `.size` | `int` | the total element count (`r*c` or `n`) |
| `.dtype` | `str` | always `"float64"` |
| `.T` | `ndarray` | a property alias of `transpose()` |

##### ndarray Method Overview

| Method | Signature |
| --- | --- |
| `a.toList()` | `() -> list` |
| `a.matmul(b)` | `(ndarray) -> ndarray\|float` |
| `a.dot(b)` | `(ndarray) -> ndarray\|float` |
| `a.transpose()` | `() -> ndarray` |
| `a.inverse()` | `() -> ndarray` |
| `a.det()` | `() -> float` |
| `a.add/sub/mul/div(x)` | `(num\|ndarray) -> ndarray` |
| `a.sum/mean/max/min()` | `() -> float` |
| `a.abs/sqrt()` | `() -> ndarray` |
| `a.reshape(r, c)` | `(int, int) -> ndarray` |
| `a.norm(p)` | `([num=2]) -> float` |
| `a.trace()` | `() -> float` |
| `a.fill(val)` | `(num) -> void` |
| `a.flatten()` | `() -> ndarray` |
| `a.copy()` | `() -> ndarray` |
| `a.at(i[, j])` | `(int[, int]) -> float` |
| `a.set(i[, j], val)` | `(int[, int], num) -> void` |
| `a.row(i)` | `(int) -> ndarray` |
| `a.col(j)` | `(int) -> ndarray` |
| `a.apply(fn)` | `(function) -> ndarray` |

---

##### `a.toList()` / `a.copy()` / `a.flatten()` / `a.fill(val)`

Signatures:
- `a.toList() -> list` — to a (nested) list of floats
- `a.copy() -> ndarray` — a deep copy
- `a.flatten() -> ndarray` — flattens to 1D (row-major)
- `a.fill(val: num) -> void` — fills in place

Examples:
```al
import array
m = array.ndarray([[1, 2], [3, 4]])
<: m.toList()             # [[1.0, 2.0], [3.0, 4.0]]
c = m.copy()
m.fill(0)
<: m.toList()             # [[0.0, 0.0], [0.0, 0.0]]
<: c.toList()             # [[1.0, 2.0], [3.0, 4.0]] (unaffected)
<: m.flatten().toList()   # [0.0, 0.0, 0.0, 0.0]
```

##### `a.matmul(b)` / `a.dot(b)`

Signature: `(b: ndarray) -> ndarray | float`

Return value (by shape combination):

| `a` shape | `b` shape | Return type | Description |
|---|---|---|---|
| `(n,)` | `(n,)` | `float` | a scalar dot product |
| `(m, n)` | `(n, p)` | `ndarray [m, p]` | matrix multiplication |
| `(m, n)` | `(n,)` | `ndarray [m]` | matrix-vector |
| `(n,)` | `(n, p)` | `ndarray [p]` | vector-matrix |

`dot` behaves identically to `matmul`.

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not an ndarray |
| `ValueError` | inner dimensions mismatch; 1D lengths mismatch; an unsupported shape combination |

Examples:
```al
import array

# matrix multiplication
a = array.ndarray([[1, 2, 3, 4, 5],
                   [6, 7, 8, 9, 10],
                   [11, 12, 13, 14, 15],
                   [16, 17, 18, 19, 20]])
b = array.ndarray([[1, 2, 3, 4],
                   [2, 3, 4, 5],
                   [3, 4, 5, 6],
                   [4, 5, 6, 7],
                   [5, 6, 7, 8]])
c = a.matmul(b)  # shape [4, 4]
assert(c.shape[0] == 4 && c.shape[1] == 4)
assert(c.toList()[0][0] == 55)

# a vector dot product
v1 = array.ndarray([1, 2, 3])
v2 = array.ndarray([4, 5, 6])
<: v1.dot(v2)  # 32.0 (1*4 + 2*5 + 3*6)
```

##### `a.transpose()` / `a.T`

Signature: `a.transpose() -> ndarray`

Return values:
- 1D: a copy (same shape)
- 2D: the transposed matrix, shape `[c, r]`
- The result is an independent copy of the array's data, like the results of `row()` and `col()`: later writes to the array do not reach a result already obtained, and writes to the result do not reach the array. Taking the transpose of a result again yields another independent copy, never the original array object itself

`.T` is a property alias of `transpose()`. Each call of `transpose()` works from the array's current data; the result of `a.T` is determined when `a` is built as a snapshot of its data at that time, and writes made through `set` are mirrored into it, so `a.T` always equals the transpose of `a`'s current data.

##### `a.inverse()` / `a.det()`

Signatures:
- `a.inverse() -> ndarray` — square-matrix inversion (Gauss-Jordan with partial pivoting)
- `a.det() -> float` — the determinant (Gaussian elimination with partial pivoting)

Exceptions:

| Exception | Trigger |
|---|---|
| `ValueError` | not square; an empty matrix |
| `ArithmeticError` | inverting a singular matrix (`inverse`); `det` of a singular matrix returns `0.0` (no exception is thrown) |

Examples:
```al
import array

m = array.ndarray([[4, 7], [2, 6]])
inv = m.inverse()
det = m.det()
<: det                       # 10.0 (4*6 - 7*2)

# a singular matrix
singular = array.ndarray([[1, 2], [2, 4]])
try {
  singular.inverse()
} catch e : ArithmeticError {
  <: "a singular matrix is not invertible"
}
<: singular.det()           # 0.0 (no throw)
```

##### `a.add/sub/mul/div(x)` — Element-wise Operations and Broadcasting

Signature: `a.add(x: num | ndarray) -> ndarray` (same for sub/mul/div)

Parameter: `x` may be a scalar (num) or an ndarray

Broadcasting rules (limited):
- A scalar against any shape: ✓
- 2D `(m, n)` with 1D `(n,)`: row broadcast ✓ (each row plus the vector)
- 1D `(n,)` with 1D `(n,)`: ✓
- 2D `(m, n)` with 2D `(m, n)`: ✓
- 1D `(m,)` with 2D `(m, n)`: ✗ (no column broadcast)
- NumPy's full broadcasting rules are not supported

Return value: a new ndarray (the original array is left untouched)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | shape mismatch (and broadcasting does not apply) |
| `ArithmeticError` | `div` by zero |

Examples:
```al
import array

a = array.ndarray([[1, 2], [3, 4]])
b = array.ndarray([10, 20])

<: a.add(1).toList()         # [[2, 3], [4, 5]] (scalar)
<: a.add(b).toList()         # [[11, 22], [13, 24]] (row broadcast)
<: a.mul(2).toList()         # [[2, 4], [6, 8]]
<: a.sub(b).toList()         # [[-9, -18], [-7, -16]]
```

##### `a.sum/mean/max/min()` — Reductions

Signature: `() -> float`

Return value: the reduction over all elements (a float)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | an invalid ndarray |
| `ValueError` | `mean`/`max`/`min` on an empty ndarray |

Edge cases:
- `sum` of an empty ndarray returns `0.0`
- `max`/`min`/`mean` of an empty ndarray throw `ValueError`

##### `a.abs()` / `a.sqrt()` — Element-wise Unary Operations

Signature: `() -> ndarray`
Behavior:
- `abs`: element-wise `fabs`
- `sqrt`: element-wise `sqrt`; negative values return nan (no exception is thrown)

##### `a.reshape(r, c)`

Signature: `(r: int, c: int) -> ndarray`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `r` | int | yes | rows; `-1` infers automatically |
| `c` | int | yes | columns; `-1` infers automatically |

Return value: a new ndarray (the original array is left untouched), shape `[r, c]`

Behavior:
- When `r == 1` or `c == 1` the result collapses to 1D (`reshape(6, 1)` returns shape `[6]`); otherwise 2D
- `r` and `c` cannot both be `-1`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `r` and `c` both `-1`; `r*c != size`; inference failure |

Examples:
```al
import array

a = array.arange(6)
m = a.reshape(2, 3)
<: m.shape                  # [2, 3]
m2 = a.reshape(-1, 2)        # infers r=3
<: m2.shape                  # [3, 2]
m3 = a.reshape(3, -1)        # infers c=2
<: m3.shape                  # [3, 2]
```

##### `a.norm(p=2)` / `a.trace()`

Signatures:
- `a.norm(p: num = 2) -> float` — the Lp norm (`sqrt(sum(x_i^p))` for p>=1)
- `a.trace() -> float` — the matrix trace (the diagonal sum)

Exceptions:

| Exception | Trigger |
|---|---|
| `ValueError` | `trace` on a non-square matrix; `norm`'s `p < 1` |

Examples:
```al
import array

v = array.ndarray([3, 4])
<: v.norm(2)                 # 5.0 (the Euclidean norm)
<: v.norm(1)                 # 7.0 (the L1 norm)

m = array.ndarray([[1, 2], [3, 4]])
<: m.trace()                 # 5.0 (1 + 4)
```

##### `a.at(i[, j])` / `a.set(i[, j], val)` / `a.row(i)` / `a.col(j)` / `a.apply(fn)`

Signatures:
- `a.at(i: int[, j: int]) -> float` — element access (one argument for 1D, two for 2D)
- `a.set(i: int[, j: int], val: num) -> void` — element assignment
- `a.row(i: int) -> ndarray` — row `i` as a 1D array
- `a.col(j: int) -> ndarray` — column `j` as a 1D array
- `a.apply(fn: function) -> ndarray` — applies `fn(x) -> num` to each element; `fn` must return a `num`, and returning a non-num value throws `TypeError`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch; `apply`'s `fn` is not a function |
| `ValueError` | index out of bounds |

Examples:
```al
import array

m = array.ndarray([[1, 2, 3], [4, 5, 6]])
<: m.at(0, 1)                # 2.0
m.set(1, 2, 99)
<: m.at(1, 2)                # 99.0

row = m.row(0)               # [1.0, 2.0, 3.0]
col = m.col(1)               # [2.0, 5.0]

squared = m.apply(function(x) { return x * x })
<: squared.toList()          # [[1.0, 4.0, 9.0], [16.0, 25.0, 36.0]]
```

### 16.7 The fs Module (Filesystem)

The `fs` module provides file I/O and path operations. Every path argument follows the §16.1 path-resolution convention. The blocking I/O functions (`readFile`/`readBytes`/`writeFile`/`copyFile`) are dual-mode: inside a `co` coroutine they yield automatically and the I/O runs on a background thread, while in the main coroutine they block synchronously. The remaining functions are synchronous. On failure the module functions throw an `OSError` subclass or `TypeError`/`ValueError`; they never silently return `void`/`false`/`""`.

Import:
```al
import fs
```

Module-level function overview:

| Function | Signature | Mode | Description |
| --- | --- | --- | --- |
| `fs.open(path, mode)` | `(str, str) -> FileObj` | sync | opens a file and returns a FileObj (fopen-style mode; text mode reads and writes str, binary mode reads and writes bytes) |
| `fs.readFile(path)` | `(str) -> str` | dual-mode | reads the whole file as str (strict UTF-8 validation, the BOM is stripped) |
| `fs.readBytes(path)` | `(str) -> bytes` | dual-mode | reads the whole file as raw bytes (no UTF-8 decoding) |
| `fs.writeFile(path, content)` | `(str, str\|bytes) -> void` | dual-mode | writes str/bytes, overwriting the file (mode `"w"`; a missing parent directory throws `FileNotFoundError`) |
| `fs.writeBytes(path, data)` | `(str, bytes) -> void` | sync | writes bytes in binary mode (equivalent to `writeFile` when it accepts bytes) |
| `fs.appendFile(path, content)` | `(str, str\|bytes) -> void` | sync | appends str/bytes (mode `"a"`, the original content is kept) |
| `fs.exists(path)` | `(str) -> bool` | sync | whether the path exists (follows symlinks; never throws, a missing path returns `false`; a Unix-domain socket endpoint file counts as existing - it is a plain inode on POSIX and an AF_UNIX reparse-point file on Windows, and the existence query does not need to open it) |
| `fs.isDir(path)` | `(str) -> bool` | sync | whether the path is a directory (follows symlinks; never throws) |
| `fs.isFile(path)` | `(str) -> bool` | sync | whether the path is a regular file (follows symlinks; never throws) |
| `fs.isLink(path)` | `(str) -> bool` | sync | whether the path is a symlink itself (uses lstat, does not follow; a broken link returns `true`) |
| `fs.removeFile(path)` | `(str) -> void` | sync | deletes a file, or deletes the symlink itself; a directory path throws `IsADirectoryError` |
| `fs.removeTree(path)` | `(str) -> void` | sync | recursively deletes a file or an entire directory tree (non-empty directories are deleted too) |
| `fs.rename(old, new)` | `(str, str) -> void` | sync | atomic rename (POSIX semantics; an existing target is overwritten; a cross-device rename throws `OSError`) |
| `fs.copyFile(src, dst, preserveMeta)` | `(str, str[, bool]) -> void` | dual-mode | copies a single file (an existing target is overwritten; `preserveMeta=true` applies the source's mode and atime/mtime to the target, xattrs are copied best-effort on POSIX; the default `false` copies content only) |
| `fs.copyTree(src, dst, followLinks=false)` | `(str, str[, bool]) -> void` | sync | recursively copies a directory tree (the target must not exist, or must be an empty directory; interior symlinks copy as links unless `followLinks` is set) |
| `fs.mkDir(path, recursive, existOk, mode)` | `(str[, bool[, bool[, int]]]) -> void` | sync | creates a directory; `recursive` creates intermediate directories, `existOk` tolerates an existing directory, `mode` sets the permission bits of every newly created directory (default `0o755`, the umask applies; Windows ignores it) |
| `fs.removeDir(path)` | `(str) -> void` | sync | deletes an **empty** directory; a non-empty directory throws `OSError`(ENOTEMPTY) |
| `fs.listDir(path)` | `(str) -> list[str]` | sync | lists directory entry names (basenames only, `.`/`..` excluded, the order is unspecified) |
| `fs.walk(path)` | `(str) -> iterator` | sync | traverses the directory tree top-down and lazily, yielding `[dirPath, dirs, files]` at each step |
| `fs.size(path)` | `(str) -> int` | sync | the file size in bytes; a directory returns `-1`, avoiding misleading inode sizes |
| `fs.scanDir(path)` | `(str) -> list[dict]` | sync | lists directory entries as dicts (fields name/isDir/isFile/isLink/hidden/size; a single traversal, efficient) |
| `fs.stat(path)` | `(str) -> dict` | sync | returns a file metadata dict (size/mode/mtime/ctime/atime and other fields, following symlinks) |
| `fs.realpath(path)` | `(str) -> str` | sync | resolves the path to an absolute path (normalizes `.`/`..`, resolves symlinks of components that exist; does not expand `~`) |
| `fs.watch(path)` / `fs.watch([path, ...])` | `(str \| list[str]) -> int` | async | registers a recursive file-change watch (OS notification: Linux inotify, macOS kqueue, Windows ReadDirectoryChangesW, never polling) and returns the watch id. The list form registers several trees with one call; any number of watches may be active at the same time. Capability gate: every registered path needs the fs.read capability (denied: `CapabilityError`); `waitChange`/`unwatch` are not gated separately. See §16.7.1 |
| `fs.waitChange(id \| [id, ...], timeoutMs)` | `(int \| list[int][, int]) -> str\|void` | async | parks the calling coroutine until a change arrives on any of the watches and returns the change path; a timeout or the `unwatch` of one of the ids returns `void`. Paths that arrived with no waiter parked are returned by the next `waitChange` immediately. See §16.7.1 |
| `fs.unwatch(id)` | `(int) -> bool` | async | stops the watch and releases its resources; `true` on success, `false` for an unknown id. Parked `waitChange` calls wake with `void` |
| `fs.chmod(path, mode)` | `(str, int) -> void` | sync | changes permission bits (POSIX `chmod(2)`; unsupported on Windows, the call throws `OSError`) |
| `fs.isWritable(path)` | `(str) -> bool` | sync | whether the current process can write the path (POSIX `access(W_OK)`; Windows uses the read-only attribute bit; a missing path returns `false` without throwing) |
| `fs.touch(path)` | `(str) -> void` | sync | creates an empty file when the path is missing, otherwise updates mtime/atime |

---

##### `fs.open(path, mode)`

Signature: `(path: str, mode: str) -> FileObj`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path; `~` is expanded and symlinks are resolved automatically |
| `mode` | str | yes | a fopen-style mode string, see the table below |

Mode values:

| mode | Behavior | Existing file | Missing file |
|---|---|---|---|
| `"r"` / `"rb"` | read-only (text/binary) | opens | throws `FileNotFoundError` |
| `"w"` / `"wb"` | write-only, truncates | truncated to empty | created |
| `"a"` / `"ab"` | append | content kept, writes go to the end | created |
| `"r+"` / `"r+b"` | read-write | opens | throws `FileNotFoundError` |
| `"w+"` / `"w+b"` | read-write, truncates | truncated | created |
| `"a+"` / `"a+b"` | read + append | kept | created |
| `"x"` / `"xb"` | exclusive-create write | throws `FileExistsError` | created |
| `"x+"` / `"x+b"` | exclusive-create read-write | throws `FileExistsError` | created |

The `"b"` suffix decides the return type and the accepted type of `read`/`write`:
- Text mode (no `"b"`): `read` returns `str` (strict UTF-8 validation), `write` accepts `str`
- Binary mode (with `"b"`): `read` returns `bytes`, `write` accepts `bytes` or `str` (`str` is UTF-8 encoded automatically)

On POSIX the system ignores the `"b"` character, but the ALang layer uses it to decide the return-type semantics.

Return value: a `FileObj` object supporting the methods in the "FileObj methods" section below.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `ValueError` | an invalid `mode` string (e.g. `"q"`, `"xy"`) | — |
| `FileNotFoundError` | the path does not exist (mode `"r"`/`"r+"`) | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `FileExistsError` | the file exists (mode `"x"`/`"x+"`) | EEXIST |
| `IsADirectoryError` | the path is a directory | EISDIR |

Edge cases:
- Opening a directory with `"r"` throws `IsADirectoryError` (ALang validates proactively, not relying on fopen errors)
- The same path can be opened multiple times, and each open keeps its own FILE* and read/write position
- A missing intermediate directory component (e.g. `/no-such-dir/file`) throws `FileNotFoundError`
- A symlink at the leaf is followed per the POSIX standard: writes land on the link target (`fs.removeFile` instead removes the link itself; the two operations have different roles)
- Under `--permission` the mode selects the capability direction: modes containing `w`/`a`/`x`/`+` require `fs.write`, modes containing `r` or `+` require `fs.read` (a write through the returned handle is already authorized at open time; the handle methods do not check again — but the `--max-fs-bytes` quota is still judged per call for handle writes and growing truncates)

Examples:
```al
import fs

# case 1: basic text read/write
f = fs.open("/tmp/hello.txt", "w")
f.write("hello, world")
f.close()

f = fs.open("/tmp/hello.txt", "r")
<: f.read()              # "hello, world"
f.close()

# case 2: binary mode
b = fs.open("/tmp/data.bin", "wb")
b.writeBytes(b"\x00\xFF\x42")
b.close()
b = fs.open("/tmp/data.bin", "rb")
raw = b.readBytes()
assert(raw.len == 3 && raw[1] == 255)
b.close()

# case 3: exclusive creation
try {
  fs.open("/tmp/exists.txt", "x")
} catch e : FileExistsError {
  <: "file already exists: " + e.path
}

# case 4: catching exceptions by class
try {
  fs.open("/etc/shadow", "r")
} catch e : PermissionError {
  <: "permission denied"
} catch e : FileNotFoundError {
  <: "file not found"
}
```

##### `fs.readFile(path)`

Signature: `(path: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path |

Return value: `str`, the file's full content (a UTF-8 character-level string; `len` counts codepoints)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the file does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `IsADirectoryError` | the path is a directory | EISDIR |
| `ValueError` | the file contains invalid UTF-8 (`.position` marks the failing offset) | — |

Edge cases:
- An empty file returns `""`
- Multi-byte UTF-8 content decodes correctly; `len` counts codepoints (not bytes)
- A leading BOM is stripped automatically

Examples:
```al
import fs

# case 1: basic read
fs.writeFile("/tmp/greet.txt", "你好，世界")
content = fs.readFile("/tmp/greet.txt")
<: content              # "你好，世界"
<: content.len           # 6 (codepoints)

# case 2: invalid UTF-8 throws ValueError
fs.writeBytes("/tmp/bad.bin", b"\xFF\xFE")
try {
  fs.readFile("/tmp/bad.bin")
} catch e : ValueError {
  <: "invalid UTF-8 byte at: " + str(e.position)  # 0
}

# case 3: catching a missing file by class
try {
  fs.readFile("/no/such/file")
} catch e : FileNotFoundError {
  <: "file not found: " + e.path
}
```

##### `fs.readBytes(path)`

Signature: `(path: str) -> bytes`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path |

Return value: `bytes`, the file's raw bytes (no UTF-8 decoding)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the file does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `IsADirectoryError` | the path is a directory | EISDIR |

Edge cases:
- An empty file returns `bytes` (`len == 0`)
- Binary content (e.g. `b"\xFF\xFE"`) is returned verbatim
- `.decode()` converts to `str`; the default replace mode does not throw and invalid bytes become U+FFFD. For strict validation use `.decode("utf-8", "strict")`, which raises `ValueError` on invalid UTF-8 (see §10.8.2)

Examples:
```al
import fs

fs.writeBytes("/tmp/data.bin", b"\x00\xFF\x42")
raw = fs.readBytes("/tmp/data.bin")
assert(raw.len == 3)
assert(raw[0] == 0 && raw[1] == 255 && raw[2] == 66)

# bytes to str (when the UTF-8 is valid)
text = raw.decode()
```

##### `fs.writeFile(path, content)` / `fs.writeBytes(path, data)` / `fs.appendFile(path, content)`

Signatures:
- `fs.writeFile(path: str, content: str|bytes) -> void` — overwrites the file (mode `"w"`)
- `fs.writeBytes(path: str, data: bytes) -> void` — writes bytes only (mode `"wb"`, equivalent to `writeFile` given bytes)
- `fs.appendFile(path: str, content: str|bytes) -> void` — appends to the file (mode `"a"`)

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the target path, resolved automatically |
| `content` / `data` | str \| bytes | yes | the content to write; `str` is UTF-8 encoded automatically, `bytes` is written verbatim |

Return value: `void`; failures throw.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the parent directory does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `IsADirectoryError` | the target path is a directory | EISDIR |
| `OSError` | other system errors (e.g. disk full) | — |

Edge cases:
- `writeFile` overwrites an existing file; `appendFile` keeps the original and appends
- Writing the empty string `""` creates or overwrites the file as an empty file
- A `str` with embedded NUL bytes (e.g. `"a\0b"`) writes all 3 bytes correctly
- `writeFile` and `appendFile` open the file with the given mode, write, close, and flush automatically

Examples:
```al
import fs

# case 1: overwrite and append
fs.writeFile("/tmp/log.txt", "line1\n")
fs.appendFile("/tmp/log.txt", "line2\n")
<: fs.readFile("/tmp/log.txt")  # "line1\nline2\n"

fs.writeFile("/tmp/log.txt", "reset")  # overwrite
<: fs.readFile("/tmp/log.txt")  # "reset"

# case 2: writing bytes
fs.writeBytes("/tmp/data.bin", b"\x00\xFF")

# case 3: a missing parent directory throws FileNotFoundError
try {
  fs.writeFile("/no/such/dir/file.txt", "x")
} catch e : FileNotFoundError {
  <: "the parent directory does not exist"
}
```

##### `fs.exists(path)` / `fs.isDir(path)` / `fs.isFile(path)` / `fs.isLink(path)`

Signatures:
- `fs.exists(path: str) -> bool` — whether the path exists (follows symlinks)
- `fs.isDir(path: str) -> bool` — whether the path is a directory (follows symlinks)
- `fs.isFile(path: str) -> bool` — whether the path is a regular file (follows symlinks)
- `fs.isLink(path: str) -> bool` — whether the path is a symlink itself (does not follow, uses `lstat`)

Return value: `bool`; the functions never throw on a missing path (they return `false`), and only argument type errors throw `TypeError`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |

Edge cases:
- `fs.exists`/`fs.isDir`/`fs.isFile` follow symlinks; the symlink target decides the result
- `fs.isLink` does not follow symlinks; it only reports whether the path itself is a symlink
- For a broken symlink, `exists` returns `false` and `isLink` returns `true`
- `fs.exists("")` returns `false`

Examples:
```al
import fs

fs.writeFile("/tmp/x.txt", "hi")
assert(fs.exists("/tmp/x.txt") == true)
assert(fs.isFile("/tmp/x.txt") == true)
assert(fs.isDir("/tmp/x.txt") == false)
assert(fs.isLink("/tmp/x.txt") == false)

# create a symlink (POSIX, via os.system)
os.system("ln -s /tmp/x.txt /tmp/link.txt")
assert(fs.isLink("/tmp/link.txt") == true)
assert(fs.isFile("/tmp/link.txt") == true)  # follows the link

# a missing path
assert(fs.exists("/no/such/path") == false)
```

##### `fs.removeFile(path)` / `fs.removeTree(path)`

Signatures:
- `fs.removeFile(path: str) -> void` — deletes a file, not a directory (a directory path throws `IsADirectoryError`)
- `fs.removeTree(path: str) -> void` — recursively deletes a file or an entire directory tree

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the target path |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the path does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `IsADirectoryError` | `fs.removeFile` received a directory path | EISDIR |
| `OSError` | other system errors | — |

Edge cases:
- `fs.removeFile` deletes only files and symlinks themselves; a directory path throws `IsADirectoryError`
- `fs.removeTree` recursively deletes any directory tree, including non-empty directories
- Deleting a symlink with `fs.removeFile` deletes the link itself, not the target
- `fs.removeTree` throws `OSError` when the root of `path` is a symbolic link (the message carries the target resolved by `realpath`) and does not follow the link into the target tree; use `fs.removeFile` to remove only the link

Examples:
```al
import fs

# case 1: delete a file
fs.writeFile("/tmp/trash.txt", "x")
fs.removeFile("/tmp/trash.txt")
assert(fs.exists("/tmp/trash.txt") == false)

# case 2: fs.removeFile refuses directories
fs.mkDir("/tmp/trashdir")
try {
  fs.removeFile("/tmp/trashdir")  # throws IsADirectoryError
} catch e : IsADirectoryError {
  <: "use fs.removeTree for directories"
}

# case 3: recursively delete a directory tree
fs.mkDir("/tmp/tree/a/b/c", recursive=true)
fs.writeFile("/tmp/tree/a/b/c/file.txt", "deep")
fs.removeTree("/tmp/tree")
assert(fs.exists("/tmp/tree") == false)
```

##### `fs.rename(old, new)`

Signature: `(old: str, new: str) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `old` | str | yes | the source path |
| `new` | str | yes | the target path |

Return value: `void`

Behavior: calls POSIX `rename(2)` or Windows `_wrename`; the operation is atomic.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the source path does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `FileExistsError` | the target exists and overwriting is not allowed (the Windows directory case) | EEXIST |
| `OSError` | a cross-device rename (`EXDEV`) and other errors | EXDEV |

Edge cases:
- File rename: an existing target is atomically overwritten (POSIX semantics)
- Renaming a directory: the target must be a non-existent or empty directory (a POSIX limitation)
- A rename across filesystems throws `OSError`(`EXDEV`); use `fs.copyFile` plus `fs.removeFile` instead
- When `old == new` the call is a no-op and returns `void`
- A symbolic link at the root of `old` or `new` follows directory-entry semantics: the link itself is moved or replaced, never dereferenced (`rename(2)` does not follow the leaf; links in intermediate path components are still resolved)

Examples:
```al
import fs

fs.writeFile("/tmp/a.txt", "content")
fs.rename("/tmp/a.txt", "/tmp/b.txt")
assert(fs.exists("/tmp/a.txt") == false)
assert(fs.exists("/tmp/b.txt") == true)

# a cross-device rename throws OSError
try {
  fs.rename("/tmp/file", "/other-fs/file")
} catch e : OSError {
  if e.errno == 18 {  # EXDEV
    <: "cross-device; use copy + remove"
  }
}
```

##### `fs.copyFile(src, dst)` / `fs.copyTree(src, dst, followLinks=false)`

Signatures:
- `fs.copyFile(src: str, dst: str, preserveMeta: bool = false) -> void` — copies a single file (overwriting the target)
- `fs.copyTree(src: str, dst: str, followLinks: bool = false) -> void` — recursively copies a directory tree

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `src` | str | yes | — | the source path |
| `dst` | str | yes | — | the target path (`copyFile` overwrites it; `copyTree` requires the target to be missing or an empty directory) |
| `followLinks` | bool | no | `false` | how interior symlinks of the source tree are handled, see the edge cases |
| `preserveMeta` | bool | no | `false` | `true` applies the source's metadata to the copy: permission bits and atime/mtime are preserved (**required**: a failure throws `OSError`); POSIX extended attributes are copied best-effort and never fail the call; Windows preserves mtime only (no POSIX permission bits, consistent with `fs.chmod`) and skips xattrs. `false` (the default) keeps plain-copy behavior: fresh timestamps and default permissions |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch (including a non-bool `preserveMeta`) | — |
| `FileNotFoundError` | the source path does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |
| `IsADirectoryError` | `fs.copyFile` received a directory as source (use `copyTree`) | EISDIR |
| `FileExistsError` | the `fs.copyTree` target exists and is non-empty | EEXIST |
| `OSError` | other system errors | — |

Edge cases:
- `fs.copyFile` without `preserveMeta` copies only the file content: the destination gets fresh timestamps and default permissions
- `fs.copyFile` with `preserveMeta=true` applies the source's mode and atime/mtime (xattrs best-effort on POSIX)
- `fs.copyTree` does not take `preserveMeta`; it always copies content only
- `fs.copyFile` overwrites an existing target
- `fs.copyFile` refuses a source and destination that resolve to the same path (including different spellings and a leaf symlink pointing at the source) with `OSError` (EINVAL, message contains "same file"): the copy opens the destination for writing before reading the source, which would truncate the shared file to empty - the refusal must happen before the destination opens
- `fs.copyTree` recursively copies directories and files, preserving the structure; directory and file permission bits travel with the source; a non-empty existing target throws `FileExistsError`, an empty existing target is merged into
- `fs.copyTree` copies interior symlinks AS links by default (matching `cp -R` / `rsync -a` / Node `fs.cp` / Go `os.CopyFS`): the link text is recreated at the destination (dangling links included), the link target's content is never read, so nothing outside the source tree is read and link cycles cannot arise
- with `followLinks=true` interior symlinks are dereferenced instead: a directory link expands into a real directory, a file link copies its target's content; an unresolvable dangling link throws `OSError` (ENOENT), and a canonical-visited set refuses a link cycle with `OSError` (ELOOP) instead of recursing forever
- `fs.copyTree` throws `OSError` when the destination sits inside the source (the copy would recurse into itself) and when the root of `src` or `dst` is a symbolic link (the message carries the target resolved by `realpath`): following the link on the `dst` side would merge the copy into the target tree; to copy the link target's content, resolve the real path with `fs.realpath` first
- other entry kinds (fifos, sockets, devices) are skipped; the tree's write size is covered by the `--max-fs-bytes` quota (the whole-tree byte total is checked before any destination side effect)
- Large files stream in 4KB blocks

Examples:
```al
import fs

# case 1: copy a file
fs.writeFile("/tmp/src.txt", "data")
fs.copyFile("/tmp/src.txt", "/tmp/dst.txt")
assert(fs.readFile("/tmp/dst.txt") == "data")

# case 1b: copy with metadata preserved (mode + mtime/atime)
fs.chmod("/tmp/src.txt", 0o600)
fs.copyFile("/tmp/src.txt", "/tmp/dst2.txt", preserveMeta=true)
assert((fs.stat("/tmp/dst2.txt")["mode"] & 0o7777) == 0o600)

# case 2: a directory source throws IsADirectoryError
fs.mkDir("/tmp/srcdir")
try {
  fs.copyFile("/tmp/srcdir", "/tmp/dstdir")
} catch e : IsADirectoryError {
  fs.copyTree("/tmp/srcdir", "/tmp/dstdir")
}

# case 3: recursively copy a directory tree
fs.mkDir("/tmp/tree/sub", recursive=true)
fs.writeFile("/tmp/tree/sub/file.txt", "deep")
fs.copyTree("/tmp/tree", "/tmp/tree-copy")
assert(fs.readFile("/tmp/tree-copy/sub/file.txt") == "deep")
```

##### `fs.mkDir(path, recursive=false, existOk=false, mode=0o755)`

Signature: `(path: str, recursive: bool = false, existOk: bool = false, mode: int = 0o755) -> void`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `path` | str | yes | — | the directory path |
| `recursive` | bool | no | `false` | `true` creates all missing intermediate directories |
| `existOk` | bool | no | `false` | `true` tolerates an existing directory; `false` throws `FileExistsError` when it exists |
| `mode` | int | no | `0o755` | the permission bits for every directory **this call creates** (leaf and, when `recursive=true`, all intermediate levels); still filtered by the process umask per `mkdir(2)`; range `0..0o7777` |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch (including a non-int `mode`) | — |
| `ValueError` | `mode` out of range (not in `0..0o7777`) | — |
| `FileNotFoundError` | the parent directory is missing and `recursive=false` | ENOENT |
| `FileExistsError` | the directory exists and `existOk=false` | EEXIST |
| `PermissionError` | permission denied | EACCES |
| `NotADirectoryError` | an intermediate path component is a file | ENOTDIR |

Edge cases:
- Without `mode`, directories are created with permissions `0777 & ~umask` (the process umask applies, typically `0755`)
- `mode` is filtered by the process umask: the effective permission is `mode & ~umask`
- `recursive=true` creates all missing intermediate directories, each with `mode`
- `recursive=true, existOk=true` is the most common safe creation mode
- Windows accepts `mode` but ignores it (no POSIX permission bits), consistent with `fs.chmod`

Examples:
```al
import fs

# case 1: recursive creation
fs.mkDir("/tmp/a/b/c", recursive=true, existOk=true)

# case 2: default parameters
fs.mkDir("/tmp/single")  # the parent /tmp must exist; existing throws FileExistsError
fs.mkDir("/tmp/single", existOk=true)  # existing does not throw

# case 3: a missing parent directory
try {
  fs.mkDir("/tmp/no/x/y")  # /tmp/no does not exist
} catch e : FileNotFoundError {
  <: "parent missing; use recursive=true"
}

# case 4: custom permissions (owner-only, applied to every created level)
fs.mkDir("/tmp/private/x", recursive=true, mode=0o700)
```

##### `fs.removeDir(path)`

Signature: `(path: str) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the directory path |

Return value: `void`

Behavior: deletes only an empty directory; a non-empty one throws `OSError`(`ENOTEMPTY`).

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the directory does not exist | ENOENT |
| `NotADirectoryError` | the path is a file | ENOTDIR |
| `PermissionError` | permission denied | EACCES |

Note: when `path` itself can be `stat`ed but cannot be opened for iteration (stat'ing a directory needs only execute permission on the parent chain; opening it for iteration needs read permission on the directory itself, denied when the permission bits are 0 or the platform permission framework refuses), the same exceptions as the table above are thrown; an empty list is never silently returned, and an empty list means the directory is genuinely empty. Signal interruption (EINTR) is a transient interruption rather than a failure: open and iteration retry a bounded number of times immediately per POSIX semantics, and only after the retries are exhausted are the exceptions above thrown by class.
| `NotADirectoryError` | the path is a file (not a directory) | ENOTDIR |
| `OSError` | the directory is non-empty | ENOTEMPTY |

Edge cases:
- A directory containing hidden files still counts as non-empty (throws `OSError`)
- Deleting a symlink with `fs.removeDir` fails (POSIX `rmdir` does not accept symlinks); use `fs.removeFile` instead

Examples:
```al
import fs

fs.mkDir("/tmp/emptydir")
fs.removeDir("/tmp/emptydir")

# a non-empty directory throws OSError
fs.mkDir("/tmp/nonempty")
fs.writeFile("/tmp/nonempty/file.txt", "x")
try {
  fs.removeDir("/tmp/nonempty")
} catch e : OSError {
  if e.errno == 39 {  # ENOTEMPTY
    fs.removeTree("/tmp/nonempty")
  }
}
```

##### `fs.listDir(path)`

Signature: `(path: str) -> list[str]`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the directory path |

Return value: `list[str]`, the entry names (basenames only, not full paths); `"."` and `".."` are excluded; the order is unspecified (sort with `arr.sort()` if needed)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the directory does not exist | ENOENT |
| `NotADirectoryError` | the path is a file | ENOTDIR |
| `PermissionError` | permission denied | EACCES |

Edge cases:
- Hidden files (starting with `.`) are returned normally
- An empty directory returns `[]`
- Symlinks appear as entries (under the link's own name)
- Windows uses `FindFirstFileW`/`FindNextFileW` and converts UTF-16 to UTF-8

Examples:
```al
import fs

fs.mkDir("/tmp/listdir")
fs.writeFile("/tmp/listdir/a.txt", "1")
fs.writeFile("/tmp/listdir/b.txt", "2")

entries = fs.listDir("/tmp/listdir")
# entries may be ["a.txt", "b.txt"] (order unspecified)
assert(entries.len == 2)
assert(entries.contains("a.txt"))

# sorting
sorted = entries
sorted.sort()
assert(sorted[0] == "a.txt")

# a file path instead of a directory throws NotADirectoryError
try {
  fs.listDir("/tmp/listdir/a.txt")
} catch e : NotADirectoryError {
  <: "not a directory"
}
```

##### `fs.scanDir(path)`

Signature: `(path: str) -> list[dict]`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the directory path |

Return value: `list[dict]`; each item carries the fields below (fetched in a single syscall, so the caller does not need a stat loop):

| Field | Type | Description |
|---|---|---|
| `name` | str | the entry name (basename, no path) |
| `isDir` | bool | whether the entry is a directory |
| `isFile` | bool | whether the entry is a regular file |
| `isLink` | bool | whether the entry is a symlink (does not follow) |
| `hidden` | bool | the platform hidden attribute. Windows reads `FILE_ATTRIBUTE_HIDDEN` (a per-entry `GetFileAttributesW`); always `false` on POSIX |
| `size` | int | the file size (bytes); a directory returns `-1` |

Versus `fs.listDir`:
- `fs.listDir` returns `list[str]` (names only, no type information)
- `fs.scanDir` returns `list[dict]` (with type and size, one traversal is efficient)
- Neither sorts (use `.sort()` when needed)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the directory does not exist | ENOENT |
| `NotADirectoryError` | the path is a file | ENOTDIR |
| `PermissionError` | permission denied | EACCES |

Examples:
```al
import fs

# case 1: telling files from directories
entries = fs.scanDir("/tmp")
for entry : entries {
  if entry["isDir"] {
    <: "[DIR]  " + entry["name"]
  } else {
    <: "[FILE] " + entry["name"] + " (" + str(entry["size"]) + " bytes)"
  }
}

# case 2: list only files
files = []
for entry : fs.scanDir("/tmp") {
  if entry["isFile"] {
    files.append(entry["name"])
  }
}
files.sort()
<: files
```

##### `fs.walk(path)`

Signature: `(path: str) -> iterator`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the root directory path |

Return value: an iterator yielding one `list` per step: `[dirPath: str, dirs: list[str], files: list[str]]`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the root directory does not exist | ENOENT |
| `NotADirectoryError` | the path is a file | ENOTDIR |
| `PermissionError` | no read/enter permission on the root directory | EACCES |
| `OSError` | other I/O errors (e.g. the directory vanished between stat and open) | — |

Edge cases:
- Traversal is top-down by default: the parent directory yields first (the root yields exactly once), then the children
- Empty directories are legal: only `[root, [], []]` is yielded and then iteration ends, with no exception
- Traversal is lazy: entries are produced on demand as for-in advances; after a `break` the remaining directories are never traversed
- The traversal is synchronous and does not yield the coroutine automatically; for very large trees, run it in its own coroutine or bound the traversal
- Unreadable subtrees are skipped; an unreadable, missing, or file root throws according to the exception table
- A subdirectory's `dirs` list is a read-only snapshot; mutating it does not steer the traversal (filter subdirectories by skipping them in the loop body)

Examples:
```al
import fs

fs.mkDir("/tmp/walk/a/b", recursive=true)
fs.writeFile("/tmp/walk/root.txt", "1")
fs.writeFile("/tmp/walk/a/file.txt", "2")
fs.writeFile("/tmp/walk/a/b/deep.txt", "3")

for entry : fs.walk("/tmp/walk") {
  dirPath = entry[0]
  dirs = entry[1]
  files = entry[2]
  <: dirPath + " dirs=" + str(dirs.len) + " files=" + str(files.len)
}
# output:
# /tmp/walk dirs=1 files=1
# /tmp/walk/a dirs=1 files=1
# /tmp/walk/a/b dirs=0 files=1
```

##### `fs.size(path)`

Signature: `(path: str) -> int`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path (follows symlinks) |

Return value: `int`, the file size (bytes); a directory returns `-1` (a directory's inode size is meaningless, so -1 is returned explicitly instead of it, avoiding confusion)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the path does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |

Edge cases:
- Follows symlinks: the size of the target file is returned
- A directory returns `-1` (avoiding misleading inode sizes)
- An empty file returns `0`
- Large files (>2GB) return correctly (int64)

Examples:
```al
import fs

fs.writeFile("/tmp/size.txt", "hello")
assert(fs.size("/tmp/size.txt") == 5)

fs.mkDir("/tmp/sizedir")
assert(fs.size("/tmp/sizedir") == -1)

try {
  fs.size("/no/such")
} catch e : FileNotFoundError {
  <: "not found"
}
```

##### `fs.stat(path)`

Signature: `(path: str) -> dict`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path (follows symlinks) |

Return value: `dict` with the fields below:

| Field | Type | Description |
|---|---|---|
| `size` | int | the file size (bytes); a directory returns `-1` |
| `isDir` | bool | whether the path is a directory |
| `isFile` | bool | whether the path is a regular file |
| `isLink` | bool | whether the path is a symlink (an `lstat` on the **original path**, does not follow; a symlink returns `true`, a regular file returns `false`) |
| `hidden` | bool | the platform hidden attribute. Windows reads `FILE_ATTRIBUTE_HIDDEN`; always `false` on POSIX (the `.` prefix is an application-layer convention, not a filesystem attribute) |
| `system` | bool | the platform system attribute. Windows reads `FILE_ATTRIBUTE_SYSTEM`; always `false` on POSIX |
| `mode` | int | the full `st_mode` (file-type bits included, e.g. a regular file `0o100644`; pure permission bits need `mode & 0o777`); simplified on Windows |
| `mtime` | float | last modification time (Unix seconds, fractional) |
| `ctime` | float | creation/status-change time (Unix seconds, fractional). Windows fills it from the Win32 `ftCreationTime` (MSVCRT stat does not carry it); POSIX uses `stat(2)`'s `st_ctime` |
| `atime` | float | last access time (Unix seconds, fractional). Windows fills it from the Win32 `ftLastAccessTime`; POSIX uses `st_atime` |

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the path does not exist | ENOENT |
| `PermissionError` | permission denied | EACCES |

Examples:
```al
import fs

fs.writeFile("/tmp/stat.txt", "hello")
info = fs.stat("/tmp/stat.txt")
assert(info.size == 5)
assert(info.isFile == true)
assert(info.isDir == false)
assert(info.mtime > 0)
assert(info.mode > 0)
```

##### `fs.realpath(path)`

Signature: `(path: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the path (`~` is not expanded automatically; that is `path.expandUser`'s job) |

Return value: `str`, the resolved absolute path; implemented with `std::filesystem::weakly_canonical`

Behavior:
- Lexically normalizes `.` and `..`
- Resolves symlinks of existing path components
- Resolves relative paths against `os.getCwd()`
- A missing path returns its lexically normalized absolute form

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |

Edge cases:
- On macOS `fs.realpath("/tmp")` returns `"/private/tmp"` (resolving the symlink)
- `fs.realpath("nonexistent")` returns the absolute path `"$cwd/nonexistent"` (no throw)
- `~` is not expanded: `fs.realpath("~/x")` returns `"$cwd/~/x"` (call `path.expandUser` first)

Examples:
```al
import fs
import path

# case 1: resolving symlinks
<: fs.realpath("/tmp")  # macOS: "/private/tmp"

# case 2: expanding ~ needs path.expandUser
expanded = path.expandUser("~/notes.txt")
<: fs.realpath(expanded)  # "/Users/you/notes.txt"

# case 3: relative paths resolve to absolute
<: fs.realpath("a/b/../c")  # "$cwd/a/c"

# case 4: a missing path does not throw
<: fs.realpath("/no/such/path/x")  # "/no/such/path/x"
```

##### `fs.chmod(path, mode)`

Signature: `(path: str, mode: int) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path |
| `mode` | int | yes | the permission bits (POSIX octal, e.g. `0o755`) |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the path does not exist | ENOENT |
| `PermissionError` | permission denied (a non-root owner change, etc.) | EACCES |
| `OSError` | unsupported on Windows or an improper path | — |

Edge cases:
- POSIX: `mode` passes straight to `chmod(2)`
- Windows: unsupported; the call throws `OSError` directly

Examples:
```al
import fs

fs.writeFile("/tmp/perm.txt", "x")
fs.chmod("/tmp/perm.txt", 0o600)  # owner read/write only
fs.chmod("/tmp/perm.txt", 0o755)  # owner full, others read/execute
```

##### `fs.isWritable(path)`

Signature: `(path: str) -> bool`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file or directory path |

Return value: `bool`; it reports whether the current process can write the path and never throws (a missing path returns `false`); only argument type errors throw `TypeError`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |

Edge cases:
- POSIX: decided by `access(W_OK)` and reflects the process's effective uid/gid (any of the owner/group/other write bits grants the right); root can write even without a write bit
- Windows: there is no `access(2)` equivalent; the read-only attribute decides, and the path is writable when `FILE_ATTRIBUTE_READONLY` is clear
- A missing path returns `false` (consistent with the `isDir`/`isFile` predicate family, no throw)
- For a directory the question is whether entries can be created or deleted inside it (POSIX needs the directory's write and execute bits)
- ACLs, read-only mounts, and other mechanisms beyond mode/attribute bits are out of scope (the result may diverge from actual write ability)

Examples:
```al
import fs

fs.writeFile("/tmp/w.txt", "x")
assert(fs.isWritable("/tmp/w.txt") == true)
fs.chmod("/tmp/w.txt", 0o444)
assert(fs.isWritable("/tmp/w.txt") == false)  # except root
fs.chmod("/tmp/w.txt", 0o644)
assert(fs.isWritable("/tmp/w.txt") == true)

# a missing path
assert(fs.isWritable("/no/such/path") == false)
```

##### `fs.touch(path)`

Signature: `(path: str) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path |

Return value: `void`

Behavior: creates an empty file when the path is missing; otherwise updates mtime/atime to now.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `PermissionError` | no write permission on the parent directory | EACCES |
| `OSError` | other system errors | — |

Examples:
```al
import fs

fs.touch("/tmp/touched.txt")
assert(fs.exists("/tmp/touched.txt") == true)
assert(fs.size("/tmp/touched.txt") == 0)
```

---

##### FileObj Methods

The `FileObj` object returned by `fs.open(path, mode)` supports:

| Method | Signature |
| --- | --- |
| `f.read([size])` | `([int]) -> str\|bytes` |
| `f.readBytes([size])` | `([int]) -> bytes` |
| `f.write(data)` | `(str\|bytes) -> int` |
| `f.writeBytes(data)` | `(bytes\|str) -> int` |
| `f.close()` | `() -> void` |
| `f.seek(offset, whence)` | `(int, int=0) -> int` |
| `f.tell()` | `() -> int` |
| `f.readLine([keepNewline])` | `([bool=true]) -> str\|void` |
| `f.readLines([keepNewline])` | `([bool=true]) -> list[str]` |
| `f.flush()` | `() -> void` |
| `f.truncate([size])` | `([int]) -> void` |
| `f.iter()` | `() -> iterator` |
| `f.fileno()` | `() -> int` |

##### `f.read([size])` / `f.readBytes([size])`

Signatures:
- `f.read(size: int = void) -> str | bytes` — text mode returns `str` and binary mode returns `bytes`
- `f.readBytes(size: int = void) -> bytes` — always returns `bytes` (regardless of mode)

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `size` | int | no | `void` | how many bytes to read; omitted or `void` reads from the current position to EOF |

Return values:
- Text-mode `f.read()`: `str` with strict UTF-8 validation (invalid bytes raise `ValueError`)
- Binary-mode `f.read()` / `f.readBytes()`: `bytes`
- A closed file throws `OSError`(`EBADF`)
- `size > the remaining bytes`: the rest is returned (no padding, no throw)
- `size <= 0`: throws `ValueError` (error message `file.read: size must be positive`, a size of `0` included)

Behavior:
- Argument-less `f.read()` reads from the current position to EOF
- `f.read()` at EOF returns `""`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |
| `ValueError` | `size < 0`; invalid UTF-8 in text mode |
| `OSError` | the file is closed (`EBADF`) |

Examples:
```al
import fs

# case 1: text mode
fs.writeFile("/tmp/r.txt", "hello world")
f = fs.open("/tmp/r.txt", "r")
<: f.read(5)    # "hello" (position=5)
<: f.tell()     # 5
<: f.read()     # " world" (from position 5 to EOF)
<: f.read()     # "" (EOF)
f.close()

# case 2: binary mode
fs.writeBytes("/tmp/r.bin", b"\x00\xFF\x42")
b = fs.open("/tmp/r.bin", "rb")
raw = b.readBytes(2)
assert(raw.len == 2 && raw[1] == 255)
b.close()

# case 3: size<0 throws ValueError
f = fs.open("/tmp/r.txt", "r")
try {
  f.read(-1)
} catch e : ValueError {
  <: "size cannot be negative"
}
f.close()
```

##### `f.write(data)` / `f.writeBytes(data)`

Signatures:
- `f.write(data: str|bytes) -> int` — text mode accepts `str`; binary mode accepts `bytes`/`str`
- `f.writeBytes(data: bytes|str) -> int` — accepts `bytes` or `str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `data` | str \| bytes | yes | the data; `str` is UTF-8 encoded automatically |

Return value: `int`, the bytes actually written (a partial write returns the real count, never 0)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch (e.g. `bytes` in text mode) |
| `OSError` | the file is closed, or the write failed (e.g. disk full) |

Behavior:
- Accepts `bytes` and `str` depending on the mode
- `bytes` are written byte-complete (NUL included); `str` writes by its byte-string length, and a `str` with embedded NUL truncates at the first `\0` (use `bytes` for binary content)
- A partial write returns the bytes actually written

Examples:
```al
import fs

# case 1: text mode accepts only str
f = fs.open("/tmp/w.txt", "w")
assert(f.write("hello") == 5)
try {
  f.write(b"\x00")  # TypeError
} catch e : TypeError {
  <: "text mode does not accept bytes"
}
f.close()

# case 2: binary mode accepts bytes/str
b = fs.open("/tmp/w.bin", "wb")
assert(b.writeBytes(b"\x00\xFF") == 2)
assert(b.write("AB") == 2)  # str is UTF-8 encoded automatically
b.close()

# case 3: append mode
a = fs.open("/tmp/a.txt", "a")
a.write("line1\n")
a.write("line2\n")
a.close()
```

##### `f.close()` / `f.flush()` / `f.truncate([size])`

Signatures:
- `f.close() -> void` — closes the file and frees resources; idempotent
- `f.flush() -> void` — flushes the buffers (ensuring the data reaches the OS)
- `f.truncate(size: int = void) -> void` — truncates; with `size` omitted it truncates at the current position

Return value: `void`

Exceptions:

| Exception | Trigger |
|---|---|
| `OSError` | `flush`/`truncate` failed (e.g. already closed) |
| `TypeError` | `truncate`'s `size` is not an `int` |
| `ValueError` | `truncate`'s `size < 0` |

Examples:
```al
import fs

f = fs.open("/tmp/x.txt", "w")
f.write("hello")
f.flush()           # flush to disk immediately
f.truncate(3)       # truncate to 3 bytes
f.close()

# close is idempotent
f.close()
f.close()  # no throw

# truncate at the current position
f = fs.open("/tmp/y.txt", "r+")
f.write("abcdef")
f.truncate()        # truncates at position 6 (6 bytes written)
f.close()
```

##### `f.seek(offset, whence=0)` / `f.tell()`

Signatures:
- `f.seek(offset: int, whence: int = 0) -> int` — sets the position, returning the new one
- `f.tell() -> int` — returns the current position

whence values:

| whence | Meaning |
|---|---|
| `0` (default) | `SEEK_SET`, from the file start |
| `1` | `SEEK_CUR`, from the current position |
| `2` | `SEEK_END`, from the file end |

Return values:
- `seek`: the new position (int, the byte offset from the file start)
- `tell`: the current position (int)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |
| `ValueError` | `whence` not in 0/1/2; `offset < 0` when `whence=0` |
| `OSError` | the file is closed |

Edge cases:
- `f.seek(0, 0)` resets to the start
- `f.seek(0, 2)` seeks to the end (a way to get the file size: `seek(0,2)` then `tell()`)
- `f.seek(-3, 1)` moves back 3 bytes (`whence=1`/`2` allow negative offsets)
- `f.seek(1000000, 0)` beyond EOF succeeds (POSIX permits sparse files)

Examples:
```al
import fs

f = fs.open("/tmp/x.txt", "r")
f.seek(5)             # whence defaults to 0
assert(f.tell() == 5)
f.seek(2, 1)          # advance 2 from the current position
assert(f.tell() == 7)
f.seek(0, 2)          # seek to the end
endPos = f.tell()
f.seek(-3, 2)          # 3 back from the end
assert(f.tell() == endPos - 3)
f.close()

# an invalid whence throws ValueError
f = fs.open("/tmp/x.txt", "r")
try {
  f.seek(0, 99)
} catch e : ValueError {
  <: "whence must be 0/1/2"
}
f.close()
```

##### `f.readLine([keepNewline=true])` / `f.readLines([keepNewline=true])`

Signatures:
- `f.readLine(keepNewline: bool = true) -> str | void` — reads a line
- `f.readLines(keepNewline: bool = true) -> list[str]` — reads all lines

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `keepNewline` | bool | no | `true` | `true` keeps the trailing `\n` (a `\r\n` ending is also kept whole); `false` strips the trailing newline |

Return values:
- `readLine`: returns a `str` and keeps the line terminator; the queue-read and direct-read internal paths behave the same. EOF returns `void` (as before)
- `readLines`: returns a `list[str]`; an empty file returns `[]`

Behavior:
- Strict UTF-8 validation is applied
- The trailing `\n`/`\r\n` is kept by default
- There is no line-length cap; the buffer grows dynamically and an over-long line is returned whole in one call
- Calling `readLine` repeatedly until it returns `void` means the file is fully read

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |
| `ValueError` | the line contains invalid UTF-8 |
| `OSError` | the file is closed |

Examples:
```al
import fs

fs.writeFile("/tmp/lines.txt", "line1\nline2\nline3")
f = fs.open("/tmp/lines.txt", "r")

# the trailing \n is kept by default
<: f.readLine()       # "line1\n"
<: f.readLine()       # "line2\n"
<: f.readLine()       # "line3" (no trailing \n)
<: f.readLine()       # void (EOF)
f.close()

# stripping the trailing newline
f = fs.open("/tmp/lines.txt", "r")
<: f.readLine(keepNewline=false)  # "line1"
lines = f.readLines(keepNewline=false)
# ["line2", "line3"]
f.close()
```

##### `f.iter()` / `f.fileno()`

Signatures:
- `f.iter() -> iterator` — a line iterator, supporting `for line : f.iter() { ... }`
- `f.fileno() -> int` — the underlying file descriptor (a POSIX fd, or a Windows HANDLE converted to int)

Return values:
- `iter`: yields one line (`str`, with `\n`) per step; snapshot semantics: it reads all lines from the current position to EOF at call time, and later writes to the file during iteration do not affect the iteration; the file must be open, otherwise `OSError`
- `fileno`: the `int` file descriptor

Examples:
```al
import fs

# case 1: line iteration
fs.writeFile("/tmp/iter.txt", "a\nb\nc\n")
f = fs.open("/tmp/iter.txt", "r")
for line : f.iter() {
  <: line.chomp()  # chomp removes a trailing \n if present
}
f.close()

# case 2: getting the fd
f = fs.open("/tmp/x.txt", "r")
fd = f.fileno()
<: fd  # the integer file descriptor (for low-level system interfaces; note os.kill takes a pid, not an fd)
f.close()
```

#### 16.7.1 File Change Notification (fs.watch)

`fs.watch(path)` registers a recursive change watch on `path`'s directory tree, driven by the operating system's notification mechanism (Linux inotify, macOS kqueue `EVFILT_VNODE`, Windows `ReadDirectoryChangesW`), never polling. `fs.waitChange(id, timeoutMs)` parks the calling coroutine; when a change arrives the coroutine resumes on the VM event loop and receives the change path. `fs.watch([path, ...])` registers several trees with one call and returns one watch id covering all of them; `fs.waitChange([id, ...], timeoutMs)` waits on several watches and returns the path of whichever watch fires.

Behavior:

- **Concurrent watches**: a process may register any number of watches at the same time, each with its own id, independent of one another. When `fs.waitChange` takes a list of ids, the path is the one the arriving change belongs to; changes that arrive on the other watches before the wait ends stay on their own watches and are returned by a later `waitChange`. The `unwatch` of one id wakes the waiter with `void`, and the remaining ids keep working.
- **List-of-paths form**: every path in the list must exist; one missing path raises `FileNotFoundError` and leaves no watch registered. Nested and duplicate paths deduplicate: a path contained in another path of the same call is not registered separately, and repeated paths keep their first occurrence.
- **Recursive watch**: every subdirectory of the tree (on macOS also every regular file) is registered; subdirectories and regular files created inside the tree join the watch automatically.
- **Path granularity**: on Linux and Windows the event names the changed file directly; on macOS a structural directory change is resolved against the snapshot taken at registration, and only the children that actually appeared, disappeared or changed are reported (a content write to a newly saved file reports the file itself); when the snapshot comparison finds no difference, the directory path itself is reported. Dependency trackers should handle directory-form events by directory-prefix matching.
- **Batch coalescing**: several OS events from one save are deduplicated per change path within one processing batch; each distinct path is delivered once. A batch is delimited by arrival spacing: a same-path arrival within the write-batch gap (20 milliseconds) of the path's previous arrival belongs to that write's fan-out and the batch reports only the first one; an arrival after the gap is a new write batch and reports normally however close it lands to the previous delivery, so a genuine second write inside a short interval is never dropped. A parked waiter takes one path per event; the rest of the batch is returned by subsequent `waitChange` calls.
- **Accumulation with no waiter**: paths that arrive while nothing is parked are kept on the watch and returned by the next `waitChange` immediately; the same path arriving repeatedly keeps one entry.
- **Capability gate**: `fs.watch` probes every path's metadata at registration and needs the fs.read capability for every path; denied: `CapabilityError`, and the call registers no watch at all. `waitChange`/`unwatch` touch no path metadata and are not gated separately (authorization happened at registration).
- **Idle exemption**: while a watch is active, the process counts as having a registered wakeup for the event loop - a program that only waits for file changes is not declared wedged by the idle-pump check (§19.3.1).
- **Watched directory removed**: the directory path is reported (`waitChange` returns it), and the directory produces no further events; the watch id stays valid and `unwatch` returns `true`.
- **Windows path cap**: one watch covers at most 62 paths (the Windows wait-handle limit); beyond that the call raises `OSError`. The other platforms have no such cap.
- **Process exit**: exiting stops every watch and wakes parked waiters; the watcher threads release their resources afterwards, without requiring an explicit `unwatch`.
- **Unrelated to the bytecode cache**: watching is a runtime capability; it writes no cache and does not affect the build fingerprint.

### 16.8 The path Module (Path Operations)

The `path` module provides path operations (joining, normalizing, parsing). Except for `path.resolve` (needs `getcwd`) and `path.expandUser` (needs `getenv`), all functions are purely lexical and never touch the filesystem (no `lstat`/`stat`/`realpath` syscalls). The module is cross-platform and handles the Windows `\` and POSIX `/` separators automatically.
It is built on C++17 `std::filesystem::path`.

Import:
```al
import path
```

##### Constants

| Constant | Type | Value | Description |
|---|---|---|---|
| `path.sep` | str | always `"/"` | the path separator (it is `/` on every platform, and every path function returns forward slashes; use `path.fromSlash` when the OS-native separator is needed) |
| `path.delimiter` | str | POSIX `":"`, Windows `";"` | the PATH environment variable separator |

##### Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `path.join(...)` | `(...str) -> str` | joins the given paths with the separator and always returns forward slashes; an absolute path in the middle discards the accumulated result and joining restarts from it |
| `path.normalize(p)` | `(str) -> str` | lexical normalization: collapses `.`/`..` segments, merges consecutive separators, and drops trailing separators |
| `path.resolve(...)` | `(...str) -> str` | joins and normalizes into an absolute path (relative to the working directory when no absolute argument is given; it does not expand `~` and does not resolve symlinks) |
| `path.relative(from, to)` | `(str, str) -> str` | the relative path from `from` to `to`; identical paths return `"."` |
| `path.dirName(p)` | `(str) -> str` | the directory part (before the last separator); `""` when there is none |
| `path.baseName(p[, ext])` | `(str[, str]) -> str` | the file-name part; when `ext` is given and matches the suffix exactly, that suffix is stripped |
| `path.extName(p)` | `(str) -> str` | the extension (including the leading `.`; `""` when there is none) |
| `path.parse(p)` | `(str) -> dict` | parses a path into a dict (`root`/`dir`/`base`/`name`/`ext`) |
| `path.format(parts)` | `(dict) -> str` | rebuilds a path from a `path.parse`-style dict (`base` wins over `name`+`ext`) |
| `path.isAbsolute(p)` | `(str) -> bool` | whether the path is absolute (Windows requires a drive letter) |
| `path.toSlash(p)` | `(str) -> str` | OS-native separators → POSIX `/` (a no-op on POSIX) |
| `path.fromSlash(p)` | `(str) -> str` | POSIX `/` → OS-native separators (a no-op on POSIX) |
| `path.expandUser(p)` | `(str) -> str` | expands a leading `~`/`~user` to the home directory (a mid-path `~` is untouched) |
| `path.commonPath(...)` | `(...str) -> str` | the longest common path prefix of 2+ paths (`""` when there is none) |
| `path.sameFile(a, b)` | `(str, str) -> bool` | whether two paths point at the same file (`weakly_canonical` comparison; touches the filesystem) |
| `path.isLink(p)` | `(str) -> bool` | whether the path itself is a symlink (lstat, no follow; a broken link returns `true`) |

NUL rejection: every path entry (including the five `format` fields) refuses input carrying an embedded U+0000 with a `ValueError` (message contains "path must not contain NUL bytes"); the same refusal as the fs and os modules, so a C-string truncation cannot land the operation on the prefix path.

---

##### `path.join(...args)`

Signature: `(...args: str) -> str`

Parameters: variadic, one or more string components.

Return value: `str` — the joined path (always forward slashes `/`, consistent cross-platform)

Behavior: joins the components via `std::filesystem::path::operator/=` in order. When an absolute path appears in the middle, the accumulated result is discarded and joining restarts from that absolute path (POSIX semantics).
Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (non-str) or an argument count of 0 |
| `ValueError` | any argument is the empty string |

Edge cases:
- A single argument: it is normalized to forward slashes and returned
- An absolute path mid-list: `path.join("a", "/b", "c")` → `"/b/c"`
- `..` and `.` segments are not normalized (use `path.normalize` for that)

Examples:
```al
import path

# case 1: basic joining
<: path.join("usr", "local", "bin")  # "usr/local/bin"

# case 2: an absolute path resets
<: path.join("a", "/b", "c")         # "/b/c"

# case 3: a single argument returns as-is
<: path.join("/usr/local/bin")       # "/usr/local/bin"

# case 4: the return value uses forward slashes on Windows too
<: path.join("Users", "test")        # Windows: "Users/test" (use path.fromSlash for native separators)
```

##### `path.normalize(p)`

Signature: `(p: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path string |

Return value: `str` — the normalized path (always forward slashes)

Behavior: calls `std::filesystem::path::lexically_normal()`, collapsing `.` and `..` segments, merging consecutive separators, and dropping trailing separators (except on root paths).

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |

Edge cases:
- `path.normalize("a/./b/../c")` → `"a/c"`
- `path.normalize("a//b///c")` → `"a/b/c"`
- `path.normalize("../a/b")` → `"../a/b"` (leading `..` kept)
- `path.normalize("/a/../../b")` → `"/b"` (`..` past the root is dropped)
- `path.normalize("")` → `"."`

Examples:
```al
import path

<: path.normalize("usr//lib/../bin")   # "usr/bin"
<: path.normalize("/a/./b/../c/")       # "/a/c"
<: path.normalize("../a/b")             # "../a/b"
```

##### `path.resolve(...args)`

Signature: `(...args: str) -> str`

Parameters: variadic, 0 or more strings. With 0 arguments it returns the current working directory.

Return value: `str` — an absolute path (always forward slashes)

Behavior:
1. Scans arguments right to left; the first absolute path becomes the base, and earlier arguments are discarded
2. With no absolute argument, the value of `os.getCwd()` becomes the base
3. Lexical normalization (`lexically_normal()`) strips trailing separators (except on root paths)
4. Does not expand `~` (use `path.expandUser` for that) and does not resolve symlinks (use `fs.realpath` for that)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |

Edge cases:
- `path.resolve()` returns the current working directory
- `path.resolve("/usr/local", "../bin")` → `"/usr/bin"`
- `path.resolve("/a/b", "/c/d")` → `"/c/d"` (the last absolute path wins)
- `path.resolve("relative", "path")` → `"$CWD/relative/path"`

Examples:
```al
import path
import os

# case 1: against an absolute path
<: path.resolve("/usr/local", "../bin")  # "/usr/bin"

# case 2: against the cwd
<: path.resolve("relative", "path")  # "$CWD/relative/path"

# case 3: no arguments returns the cwd
<: path.resolve()  # same as os.getCwd()

# case 4: multiple absolute paths, the last wins
<: path.resolve("/a/b", "/c/d", "e")  # "/c/d/e"
```

##### `path.relative(from, to)`

Signature: `(from: str, to: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `from` | str | yes | the base path |
| `to` | str | yes | the target path |

Return value: `str` — the relative path from `from` to `to`; across different roots (e.g. different Windows drives) it returns `to` itself.

Behavior: calls `std::filesystem::path::lexically_relative()`.

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |

Edge cases:
- The same path: `path.relative("/a/b", "/a/b")` → `"."`
- A subdirectory: `path.relative("/usr/local", "/usr/local/bin")` → `"bin"`
- A parent directory: `path.relative("/usr/local/bin", "/usr/local")` → `".."`
- Different roots (POSIX always shares `/`): `path.relative("/a/b", "/c/d")` → `"../../c/d"`

Examples:
```al
import path

<: path.relative("/usr/local/bin", "/usr/local/lib")  # "../lib"
<: path.relative("/a/b", "/a/b")                       # "."
<: path.relative("/a/b", "/a/b/c")                     # "c"
```

##### `path.dirName(p)`

Signature: `(p: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path |

Return value: `str` — the directory part (before the last separator)

Behavior: calls `std::filesystem::path::parent_path()`.

Exceptions: `TypeError` (bad arguments)

Edge cases:
- `path.dirName("/usr/local/bin/al")` → `"/usr/local/bin"`
- `path.dirName("filename.txt")` → `""` (no directory part)
- `path.dirName("/")` → `"/"` (the root's parent is itself)
- Trailing separator: `path.dirName("/usr/local/")` → `"/usr/local"` (stripped before taking the parent)

Examples:
```al
import path
<: path.dirName("/usr/local/bin/al")  # "/usr/local/bin"
<: path.dirName("file.txt")          # ""
<: path.dirName("/")                 # "/"
```

##### `path.baseName(p[, ext])`

Signature: `(p: str, ext: str = void) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path |
| `ext` | str | no | the extension to strip (**case-sensitive** exact suffix match) |

Return value: `str` — the file-name part (after the last separator)

Behavior: calls `std::filesystem::path::filename()`; when `ext` is given and the file name ends with `ext`, the suffix is stripped.

Exceptions: `TypeError` (bad arguments)

Edge cases:
- `path.baseName("/usr/local/bin/al")` → `"al"`
- `path.baseName("/usr/local/file.txt", ".txt")` → `"file"`
- A non-matching ext: `path.baseName("/x/file.txt", ".md")` → `"file.txt"`
- Hidden files: `path.baseName("/home/.bashrc")` → `".bashrc"`
- The root path: `path.baseName("/")` → `""`
- An empty-string ext: the full basename is returned (no strip)

Examples:
```al
import path
<: path.baseName("/usr/local/bin/al")          # "al"
<: path.baseName("/usr/local/file.txt", ".txt")  # "file"
<: path.baseName("/home/.bashrc")                # ".bashrc"
<: path.baseName("archive.tar.gz", ".gz")        # "archive.tar"
```

##### `path.extName(p)`

Signature: `(p: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path |

Return value: `str` — the extension (with the leading `.`; `""` when none)

Behavior: calls `std::filesystem::path::extension()`, returning the text after the last `.` (the `.` included).

Exceptions: `TypeError` (bad arguments)

Edge cases:
- `path.extName("file.txt")` → `".txt"`
- `path.extName("archive.tar.gz")` → `".gz"` (the last segment only)
- `path.extName("Makefile")` → `""` (no extension)
- `path.extName(".bashrc")` → `""` (hidden files have no extension)
- `path.extName("file.")` → `"."` (a trailing dot counts as an empty extension)
- `path.extName("a.b.c")` → `".c"`

Examples:
```al
import path
<: path.extName("file.txt")          # ".txt"
<: path.extName("archive.tar.gz")    # ".gz"
<: path.extName("Makefile")          # ""
<: path.extName(".bashrc")           # ""
```

##### `path.parse(p)`

Signature: `(p: str) -> dict`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path |

Return value: `dict` — with these keys:

| Key | Type | Description |
|---|---|---|
| `root` | str | the root part (POSIX `"/"`, Windows `"C:\\"`, `""` for relative paths) |
| `dir` | str | the directory part (the parent path; rooted when the path is absolute, trailing separator removed) |
| `base` | str | the file name (extension included) |
| `name` | str | the file name (extension excluded) |
| `ext` | str | the extension (leading `.` included) |

Behavior: combines `root_path`/`parent_path`/`filename`/`stem`/`extension`.

Exceptions: `TypeError` (bad arguments)

Examples:
```al
import path

parts = path.parse("/usr/local/bin/al")
# parts == {"root": "/", "dir": "/usr/local/bin", "base": "al", "name": "al", "ext": ""}

parts = path.parse("dir/file.txt")
# parts == {"root": "", "dir": "dir", "base": "file.txt", "name": "file", "ext": ".txt"}

parts = path.parse("archive.tar.gz")
# parts.base == "archive.tar.gz", parts.name == "archive.tar", parts.ext == ".gz"
```

##### `path.format(parts)`

Signature: `(parts: dict) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `parts` | dict | yes | the dict from `path.parse`, possibly partial |

Return value: `str` — the rebuilt path

Behavior (field precedence):
1. When the `base` field is non-empty: use `dir + sep + base` (or just `base` when `dir` is empty)
2. Otherwise: compose `base` from `name + ext` and then prepend `dir`
3. The `root` field is ignored (`dir` already contains the root part)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not a dict or the count mismatches |
| `ValueError` | a dict field has the wrong type |

Edge cases:
- Empty fields are skipped sensibly
- `base` wins over `name + ext`

Examples:
```al
import path

# case 1: rebuild from name + ext
<: path.format({"dir": "/usr/local/bin", "name": "al", "ext": ".al"})
# "/usr/local/bin/al.al"

# case 2: rebuild with base winning
<: path.format({"dir": "/usr/local/bin", "base": "al"})
# "/usr/local/bin/al"

# case 3: a file name only
<: path.format({"base": "file.txt"})
# "file.txt"
```

##### `path.isAbsolute(p)`

Signature: `(p: str) -> bool`

Return value: `bool` — whether the path is absolute

Behavior: calls `std::filesystem::path::is_absolute()`.

Exceptions: `TypeError` (bad arguments)

Edge cases:
- POSIX: `path.isAbsolute("/usr/local")` → `true`
- POSIX: `path.isAbsolute("relative/path")` → `false`
- Windows: `path.isAbsolute("C:\\Users")` → `true`
- Windows: `path.isAbsolute("/usr/local")` is `false` on Windows (a drive letter is required)
- `path.isAbsolute("")` → `false`

Examples:
```al
import path
<: path.isAbsolute("/usr/local")  # true (POSIX)
<: path.isAbsolute("relative")   # false
<: path.isAbsolute("")            # false
```

##### `path.toSlash(p)` / `path.fromSlash(p)`

Signatures:
- `path.toSlash(p: str) -> str` — OS-native separators → POSIX `/`
- `path.fromSlash(p: str) -> str` — POSIX `/` → OS-native separators

Behavior:
- `toSlash`: on Windows replaces `\` with `/`; a no-op on POSIX (POSIX paths already use `/`)
- `fromSlash`: on Windows replaces `/` with `\`; a no-op on POSIX
Exceptions: `TypeError` (bad arguments)

Examples:
```al
import path

# a no-op on POSIX
<: path.toSlash("/usr/local/bin")     # "/usr/local/bin"
<: path.fromSlash("/usr/local/bin")  # "/usr/local/bin"

# conversion on Windows
# path.toSlash("C:\\Users\\test")    # "C:/Users/test"
# path.fromSlash("C:/Users/test")    # "C:\\Users\\test"
```

##### `path.expandUser(p)`

Signature: `(p: str) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `p` | str | yes | the path, possibly starting with `~` or `~user` |

Return value: `str` — the expanded path

Behavior (purely lexical, `getenv` only, never touches the filesystem):
1. When `p` does not start with `~`: returned as-is
2. When `p` is `~` or `~/...`: the home directory comes from `getenv("HOME")` on POSIX, or from the Windows fallback `getenv("USERPROFILE")`
3. When `p` is `~user/...`: POSIX queries `getpwnam(user)`; unsupported on Windows
4. A mid-path `~` is not expanded (e.g. `/usr/~user/x`)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not a `str` |
| `OSError` | a `~` prefix but the home directory cannot be determined (`HOME`/`USERPROFILE` unset); the `~user` user does not exist; `~user` on Windows |

Edge cases:
- When neither `HOME` nor `USERPROFILE` is set: `~/file.txt` throws `OSError` (it is never a silent pass-through)
- `~user` is POSIX-only (an unknown user throws `OSError`); it also throws `OSError` on Windows

Examples:
```al
import path

# POSIX
<: path.expandUser("~/documents/file.txt")  # "/home/user/documents/file.txt"
<: path.expandUser("~")                     # "/home/user"
<: path.expandUser("/usr/local/bin")        # "/usr/local/bin" (no ~)

# a mid-path ~ is not expanded
<: path.expandUser("/usr/~user/file")       # "/usr/~user/file"
```

##### `path.commonPath(...args)`

Signature: `(...args: str) -> str`

Parameters: variadic, 2 or more path strings.

Return value: `str` — the longest common path prefix shared by all arguments

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch or fewer than 2 arguments |

Edge cases:
- With no common prefix, `""` is returned
- When one path is a prefix of the other, the path that is the prefix is returned

Examples:
```al
import path

<: path.commonPath("/usr/local/bin", "/usr/local/lib", "/usr/local/share")
# "/usr/local"

<: path.commonPath("/a/b", "/c/d")
# "" (no common prefix)

<: path.commonPath("/usr/local", "/usr/local/bin")
# "/usr/local"
```

##### `path.sameFile(a, b)`

Signature: `(a: str, b: str) -> bool`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `a` | str | yes | path 1 |
| `b` | str | yes | path 2 |

Return value: `bool` — whether the two paths point at the same file (a `weakly_canonical` comparison)

Behavior: calls `std::filesystem::weakly_canonical()` on both paths and compares. Touches the filesystem: canonicalization resolves symlinks of existing components; when either path cannot be canonicalized (e.g. a missing parent) it returns `false` without throwing.

Exceptions: `TypeError` (bad arguments)

Examples:
```al
import path

assert(path.sameFile("/usr/local/bin", "/usr/local/bin/../bin") == true)
assert(path.sameFile("/usr/local/bin", "/usr/local/lib") == false)
```

##### `path.isLink(p)`

Signature: `(p: str) -> bool`

Return value: `bool` — whether the path itself is a symlink (`lstat`-based, no follow)

Behavior: calls `std::filesystem::is_symlink()` (equivalent to `lstat`) to test the path itself. A broken symlink also returns `true`; a missing path returns `false` without throwing.

> Note: `path.isLink(p)` matches `fs.isLink(p)` in semantics (`lstat`, no follow); `fs.exists` returns `false` for a broken symlink while `isLink` returns `true`.

Exceptions: `TypeError` (bad arguments)

Examples:
```al
import path

# POSIX symlink check (lstat, no follow)
<: path.isLink("/usr/local/symlink")

# a broken symlink (target missing) also returns true
<: path.isLink("/tmp/broken_link")
```

---

##### `path.resolve` vs `fs.realpath`

| Aspect | `path.resolve` | `fs.realpath` |
|---|---|---|
| `~` expansion | **not** expanded | **not** expanded |
| Symlink resolution | **not** resolved | **resolved** (calls the OS `realpath`) |
| Relative resolution | via `os.getCwd()` | via `os.getCwd()` |
| Performance | fast (purely lexical) | slow (involves syscalls) |

Recommended combinations:

```al
import path
import fs

# 1) lexical resolution (fast, no I/O)
absPath = path.resolve(path.expandUser("~/file.txt"))

# 2) physical resolution (slower; resolves symlinks and cwd)
realPath = fs.realpath(path.expandUser("~/file.txt"))
```

### 16.9 The time Module

The `time` module provides timestamps, date formatting, and sleep. Wall-clock time (`time`/`timeMs`/`timeNs`/`now`) is based on `std::chrono::system_clock`; the monotonic clock (`clock`/`monotonic*`) is based on `std::chrono::steady_clock` and is suitable for measuring intervals (it is immune to system-clock adjustments). `sleep` yields automatically in a `co` context and blocks synchronously in the main context.

Import:
```al
import time
```

##### Function Overview

| Function | Signature | Mode | Description |
| --- | --- | --- | --- |
| `time.time()` | `() -> float` | sync | seconds since the Unix epoch (`system_clock` wall clock, float; not monotonic) |
| `time.timeMs()` | `() -> int` | sync | milliseconds since the Unix epoch (int64) |
| `time.timeNs()` | `() -> int` | sync | nanoseconds since the Unix epoch (int64, exact) |
| `time.sleep(delay)` | `(int\|float) -> void` | dual-mode | sleeps the given seconds (fractions allowed); yields automatically inside `co`, blocks synchronously in the main context |
| `time.strftime(format, timestamp)` | `(str, int\|float) -> str` | sync | formats a timestamp per a strftime format string into a local-time string |
| `time.localTime(timestamp)` | `(int\|float) -> dict` | sync | a timestamp → local-time dict (year/month/day/hour/min/sec/wday/yday/isdst) |
| `time.gmTime(timestamp)` | `(int\|float) -> dict` | sync | a timestamp → UTC dict (fields as `localTime`) |
| `time.clock()` | `() -> float` | sync | monotonic seconds (`steady_clock`, immune to clock adjustments; good for timing) |
| `time.monotonic()` | `() -> float` | sync | an alias of `clock` (monotonic seconds) |
| `time.monotonicMs()` | `() -> int` | sync | monotonic milliseconds (int64) |
| `time.monotonicNs()` | `() -> int` | sync | monotonic nanoseconds (int64, exact) |
| `time.now()` | `() -> dict` | sync | a `{"sec": int, "nsec": int}` high-resolution wall-clock dict |
| `time.strptime(text, format)` | `(str, str) -> dict` | sync | parses time text under a format into a dict with the fields of `localTime` |
| `time.mkTime(dict)` | `(dict) -> int` | sync | reads the dict as local time and returns epoch seconds; the inverse of `localTime` |

---

##### `time.strptime(text, format)`

Signature:
- `time.strptime(text, format) -> dict` - parses the text under the format into a dict with the fields of `time.localTime`

Supported format directives:

| Directive | Meaning |
|---|---|
| `%Y` | the year, up to 4 decimal digits |
| `%y` | the two-digit year: 00 to 68 mean 2000 to 2068, 69 to 99 mean 1969 to 1999 |
| `%m` | the month, 1 to 12 |
| `%d` | the day of the month, 1 to 31 |
| `%H` | the hour, 0 to 23 |
| `%M` | the minute, 0 to 59 |
| `%S` | the second, 0 to 59 |
| `%j` | the day of the year, 1 to 366; fixes the date together with `%Y` |
| `%b`, `%B` | the abbreviated or the full month name, in any letter case |
| `%a`, `%A` | the abbreviated or the full weekday name, in any letter case. When the format gives the whole date, the name must match it; otherwise the result's `wday` comes from the name |
| `%p` | `AM` or `PM`, in any letter case; with `%H` it turns 1 to 12 into 0 to 11 or 12 to 23 |
| `%z` | a timezone offset written `+HH:MM`, `+HHMM` or `Z`; the result describes the same instant in local time |
| `%%` | a literal percent sign |

A whitespace character in the format matches any run of whitespace in the text; every other ordinary character must match itself. A field the format does not mention takes its default: year 1900, month 1, day 1 and zero for the rest. `wday` and `yday` follow from the parsed date. The parser is written in the module, so all platforms behave the same.

When the text does not match the format, or a field is not a valid date and time, the call raises `ValueError` with the position or the reason in its message.

##### `time.mkTime(dict)`

Signature:
- `time.mkTime(dict) -> int` - reads the dict as local time and returns epoch seconds

The dict's keys are `year`, `month`, `day`, `hour`, `min` and `sec`, and their values must be `int`. A missing key takes the same default as in `strptime`. The function accepts the results of `time.localTime` and `time.strptime`. An invalid date (February 30, for example) or a year outside 1900 to 9999 raises `ValueError`; a non-dict argument or a non-`int` field raises `TypeError`.

```al
import time

stamp = 1766324147
text = time.strftime("%Y-%m-%d %H:%M:%S", stamp)
assert(time.mkTime(time.strptime(text, "%Y-%m-%d %H:%M:%S")) == stamp)
```

##### `time.time()` / `time.timeMs()` / `time.timeNs()` / `time.now()`

Signatures:
- `time.time() -> float` — seconds since the Unix epoch (`system_clock`, float)
- `time.timeMs() -> int` — milliseconds since the Unix epoch (int64)
- `time.timeNs() -> int` — nanoseconds since the Unix epoch (int64)
- `time.now() -> dict` — a `{"sec": int, "nsec": int}` high-resolution wall clock

Return values:
- `time`: `float` (nanosecond precision typically, bounded by the `system_clock` resolution)
- `timeMs`: `int` (int64, good to about year 292 million)
- `timeNs`: `int` (int64, exact nanoseconds; the parts beyond the inline Int47 range are heap-boxed automatically by the VM, see §21.3)
- `now`: a `dict`, `sec` the Unix seconds (int), `nsec` the nanosecond part (int, 0-999999999)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | passing any argument (the signature takes none) |

Edge cases:
- The wall clock is not monotonic: NTP adjustments can move `time` backwards; measure intervals with `clock`/`monotonic*`
- `timeNs` returns an int: epoch nanoseconds ~1.7e18 exceed the inline Int47 range, but the VM's heap-boxed int64 represents them exactly (for split nanoseconds use `now`, `{"sec": int, "nsec": int}`)
- The three agree: `timeMs ≈ time * 1000`, `timeNs ≈ timeMs * 1_000_000`

Examples:
```al
import time

ts = time.time()
<: ts                       # 1700000000.0 (example)
<: time.timeMs()            # 1700000000123
<: time.timeNs()            # 1700000000123456789 (int, exact)

n = time.now()
<: n.sec                    # 1700000000
<: n.nsec                   # 123456789
```

##### `time.sleep(delay)`

Signature: `(delay: int|float) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `delay` | int \| float | yes | the sleep duration, **always in seconds** (fractions allowed, e.g. `0.5` for 500ms) |

Return value: `void`

Behavior:
- Main context: blocks synchronously via `std::this_thread::sleep_for`
- In a `co` coroutine context: registers an event-loop timer (when available) or dispatches to the thread pool, yielding automatically
- Both `int` and `float` mean seconds; `time.sleep(1)` sleeps 1 second

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (not int/float) or count mismatch |
| `ValueError` | `delay < 0`, or `delay` is NaN/±inf (a non-finite delay reaching the timer primitives is undefined behavior and is rejected outright) |

Edge cases:
- `time.sleep(0)` and `time.sleep(0.0)`: return immediately (no coroutine yield)
- `time.sleep(1)`: sleeps 1 second
- `time.sleep(0.5)`: sleeps 0.5 seconds (500ms)
- `time.sleep(100)`: sleeps 100 seconds
- Very large values fall back to the thread pool automatically in coroutine mode

Examples:
```al
import time

time.sleep(1)      # 1 second (int, seconds everywhere)
time.sleep(0.5)    # 0.5 seconds (500ms)
time.sleep(0)      # returns immediately

# negatives throw ValueError
try {
  time.sleep(-1)
} catch e : ValueError {
  <: "delay cannot be negative"
}

# non-numbers throw TypeError
try {
  time.sleep("hello")
} catch e : TypeError {
  <: "delay must be an int or float"
}
```

##### `time.strftime(format, timestamp)`

Signature: `(format: str, timestamp: int|float) -> str`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `format` | str | yes | a C99/POSIX `strftime` format string |
| `timestamp` | int \| float | yes | a Unix timestamp |

Return value: `str` — the formatted time string (local time; output length is not limited)

Common directives:

| Directive | Description |
|---|---|
| `%Y` | the 4-digit year |
| `%m` | the 2-digit month (01-12) |
| `%d` | the 2-digit day (01-31) |
| `%H` | the 2-digit hour (00-23, 24-hour) |
| `%M` | the 2-digit minute (00-59) |
| `%S` | the 2-digit second (00-60, 60 a leap second) |
| `%A` | the full weekday name (e.g. `"Monday"`) |
| `%a` | the abbreviated weekday (e.g. `"Mon"`) |
| `%B` | the full month name (e.g. `"January"`) |
| `%b` | the abbreviated month (e.g. `"Jan"`) |
| `%j` | the day of the year (001-366) |
| `%w` | the weekday (0-6, 0=Sunday) |
| `%y` | the 2-digit year (00-99) |
| `%p` | AM/PM |
| `%I` | the 12-hour clock hour (01-12) |
| `%Z` | the time-zone name |
| `%z` | the time-zone offset |
| `%%` | a literal `%` |

Other directives follow the platform C library. Literal text (non-`%` segments) passes through unchanged.

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (e.g. a non-str `format`) or count mismatch |
| `ValueError` | the `timestamp` exceeds the platform's `time_t`/`tm` range (thrown when conversion fails, never returning garbage) |

An empty `format` is legal and returns `""` (no throw).

Edge cases:
- Output length is not limited: the internal buffer grows dynamically (from 256 bytes up to a 1 MiB cap; a pathological format whose expansion still exceeds the cap returns `""` without throwing)
- Negative timestamps (pre-1970): platform-libc dependent; most modern libcs support them
- An int `timestamp`: converted internally to `time_t`

Examples:
```al
import time

ts = time.time()
<: time.strftime("%Y-%m-%d %H:%M:%S", ts)  # "2024-01-15 10:30:45"
<: time.strftime("%A, %B %d", ts)            # "Monday, January 15"
<: time.strftime("%Y%m%dT%H%M%S", 0)         # the epoch in local time

# an int timestamp
<: time.strftime("%Y", 1700000000)           # "2023"
```

##### `time.localTime(timestamp)` / `time.gmTime(timestamp)`

Signatures:
- `time.localTime(timestamp: int|float) -> dict` — converts to a local-time dict
- `time.gmTime(timestamp: int|float) -> dict` — converts to a UTC dict

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `timestamp` | int \| float | yes | a Unix timestamp |

Return value: a `dict` with these fields:

| Field | Type | Range | Description |
|---|---|---|---|
| `year` | int | 1900+ | the year (`tm_year + 1900`) |
| `month` | int | 1-12 | the month (`tm_mon + 1`, 1=Jan) |
| `day` | int | 1-31 | the day |
| `hour` | int | 0-23 | the hour |
| `min` | int | 0-59 | the minute |
| `sec` | int | 0-60 | the second (60 a leap second) |
| `wday` | int | 0-6 | the weekday (0=Sunday) |
| `yday` | int | 0-365 | the day of the year (0=Jan 1) |
| `isdst` | int | -1/0/1 | the DST flag (-1 unknown, 0 no, 1 yes) |

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |
| `ValueError` | the `timestamp` exceeds the platform's `time_t`/`tm` range, or is NaN/±inf (thrown when conversion fails, never returning garbage) |

Edge cases:
- `time.gmTime(0.0)` corresponds to `1970-01-01 00:00:00 UTC` (`wday=4` Thursday, `yday=0`)
- `time.localTime(0.0)` is timezone-dependent: UTC+8 gives `1970-01-01 08:00:00`
- Negative timestamps: platform-libc dependent
- Very large timestamps: 32-bit `time_t` overflows in 2038 (64-bit is fine)

Examples:
```al
import time

ts = time.time()
d = time.localTime(ts)
<: d.year                    # 2024
<: d.month                   # 1
<: d.hour                    # 10

utc = time.gmTime(ts)
<: utc.hour                  # the UTC hour

# an int timestamp
<: time.gmTime(0).year       # 1970
```

##### `time.clock()` / `time.monotonic()` / `time.monotonicMs()` / `time.monotonicNs()`

Signatures:
- `time.clock() -> float` — monotonic seconds (`steady_clock`, float)
- `time.monotonic() -> float` — an alias of `clock`
- `time.monotonicMs() -> int` — monotonic milliseconds (int64)
- `time.monotonicNs() -> int` — monotonic nanoseconds (int64)

Return values:
- `clock`/`monotonic`: `float` (seconds from system boot or some unspecified origin; always >= 0, monotonically increasing)
- `monotonicMs`: `int` (milliseconds)
- `monotonicNs`: `int` (int64 nanoseconds, exact; past ~38 hours of runtime it exceeds the inline Int47 range and the VM heap-boxes automatically, see §21.3)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | passing any argument (the signature takes none) |

Edge cases:
- The monotonic clock is immune to NTP/system-clock adjustments, so it suits interval measurement
- Its origin is system boot (implementation-defined by `steady_clock`), and it is not comparable across processes
- The three agree: `monotonicNs ≈ monotonicMs * 1_000_000 ≈ monotonic * 1e9`

Examples:
```al
import time

# measuring execution time
start = time.clock()
# ... some operations ...
elapsed = time.clock() - start
<: "elapsed: " + str(elapsed) + " seconds"

# high-precision timing
startNs = time.monotonicNs()
# ... operations ...
endNs = time.monotonicNs()
<: "elapsed: " + str(endNs - startNs) + " nanoseconds"
```

### 16.10 The os Module (Operating System)

The `os` module provides OS interaction (environment variables, processes, command execution). The blocking functions (`system`/`popen`/`popenBytes`/`sleep` and the `spawn` handle's `write`/`wait`) are dual-mode: inside `co` they yield automatically (the work runs on a background thread) and in the main coroutine they block synchronously; synchronous metadata functions (`getCwd`/`uname`/`pid`/`ppid`/`getTermSize`/`uid`/`gid`/`hostname`/`kill` etc.) never yield. Module failures throw an `OSError` subclass or `TypeError`/`ValueError`/`ProcessError`.

Import:
```al
import os
```

##### Function Overview

| Function | Signature | Mode | Description |
| --- | --- | --- | --- |
| `os.getEnv(name, default)` | `(str[, any]) -> str\|any` | sync | reads an environment variable; a missing one returns `default` (normally `void`), and an empty value is distinguishable from unset |
| `os.setEnv(name, value)` | `(str, str) -> void` | sync | sets an environment variable (overwriting) |
| `os.unsetEnv(name)` | `(str) -> void` | sync | deletes an environment variable (succeeds even when missing) |
| `os.system(cmd)` | `(str) -> int` | dual-mode | runs a shell command, returning the exit code (signal death returns `128+signal`; an empty command returns 0) |
| `os.popen(cmd, mode)` | `(str, str="r") -> str` | dual-mode | runs a command returning stdout text (strict UTF-8 decoding; the output is fully read into memory) |
| `os.popenBytes(cmd, mode)` | `(str, str="r") -> bytes` | dual-mode | runs a command returning stdout raw bytes (no UTF-8 validation) |
| `os.spawn(argv)` | `([str]) -> SpawnPipe` | sync | spawns a child with stdin/stdout pipes, returning a handle (a protocol-IPC primitive; on all platforms: POSIX uses pipe/fork/execvp and Windows uses CreateProcess plus anonymous pipes) |
| `os.getCwd()` | `() -> str` | sync | the current working directory (absolute) |
| `os.chDir(path)` | `(str) -> void` | sync | switches the working directory (immediately affects later relative resolution) |
| `os.tmpDir()` | `() -> str` | sync | resolves the system temporary directory (POSIX reads `TMPDIR` then falls back to the standard temp locations; Windows goes through `GetTempPathW`); deterministic within the process, no trailing separator |
| `os.mkTmpDir(prefix=void)` | `([str]) -> str` | sync | exclusively creates a unique subdirectory inside the temp directory (`al_` plus a random 16-hex-digit suffix, bounded retries) and returns the path; POSIX mode 0700 (Windows inherits the %TEMP% ACL); the caller cleans up via `fs.removeTree` |
| `os.mkTmpFile(prefix=void)` | `([str]) -> str` | sync | exclusively creates (O_EXCL/CREATE_NEW, 0600) an empty file inside the temp directory and returns the path; the caller opens it via `fs.open` and cleans up via `fs.removeFile`; no TOCTOU window |
| `os.uname()` | `() -> dict` | sync | a system-info dict (sysname/nodename/release/version/machine) |
| `os.pid()` | `() -> int` | sync | the current process ID |
| `os.ppid()` | `() -> int` | sync | the parent process ID |
| `os.getTermSize()` | `() -> dict` | sync | the terminal size `{cols, rows}`; non-TTY throws `OSError` |
| `os.isatty([fd])` | `([int]) -> bool` | sync | whether fd is a terminal (fd defaults to 0 = stdin). Never throws `OSError`: closed or out-of-range fds return `false`; a negative fd throws `ValueError`, a non-int throws `TypeError`. camelCase alias `os.isAtty` |
| `os.consoleOwned()` | `() -> bool` | sync | Windows: whether the console was created for this process (the double-click launch of a console-subsystem executable; `GetConsoleProcessList` returns exactly 1); POSIX always `false` (no console-ownership concept) |
| `os.uid()` | `() -> int` | sync | the current user ID (POSIX only; Windows throws `OSError`) |
| `os.gid()` | `() -> int` | sync | the current group ID (POSIX only; Windows throws `OSError`) |
| `os.chmod(path, mode)` | `(str, int) -> void` | sync | changes file permission bits (equivalent to `fs.chmod`) |
| `os.kill(pid, signal)` | `(int, int=15) -> void` | sync | sends a signal to a process (default SIGTERM; signal 0 probes existence; unsupported on Windows) |
| `os.sleep(seconds)` | `(num) -> void` | dual-mode | sleeps the given seconds (same as `time.sleep`, yielding inside `co`) |
| `os.hostname()` | `() -> str` | sync | the host name (the network name, not an FQDN) |

---

##### `os.getEnv(name, default=void)`

Signature: `(name: str, default: any = void) -> str | any`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | str | yes | — | the variable name |
| `default` | any | no | `void` | the value returned when the variable is missing; any type |

Return values:
- The variable exists: its `str` value
- Missing: `default` (normally `void`)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | a non-str `name` or a count mismatch |

Edge cases:
- An unset variable returns the `default` argument (not `""`)
- An empty-string value is distinguishable from unset: the former returns `""`, the latter `default`
- An empty-string name: POSIX `getenv("")` returns void (treated as unset)

Examples:
```al
import os

# case 1: basic read
os.setEnv("MY_VAR", "hello")
<: os.getEnv("MY_VAR")           # "hello"

# case 2: a missing variable returns the default
<: os.getEnv("NONEXISTENT", "fallback")  # "fallback"
<: os.getEnv("NONEXISTENT")              # void

# case 3: distinguishing empty from unset
os.setEnv("EMPTY_VAR", "")
if os.getEnv("EMPTY_VAR", "_sentinel_") == "" {
  <: "the variable exists but is empty"
}
```

##### `os.setEnv(name, value)` / `os.unsetEnv(name)`

Signatures:
- `os.setEnv(name: str, value: str) -> void` — sets (overwriting an existing value)
- `os.unsetEnv(name: str) -> void` — deletes the variable

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `name` | str | yes | the variable name (not the empty string) |
| `value` | str | yes | the value (`setEnv`) |

Return value: `void` (failures throw)

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `ValueError` | `name` is the empty string | — |
| `OSError` | the syscall failed | EINVAL etc. |

Edge cases:
- `setEnv` overwrites an existing value (POSIX `overwrite=1`)
- `setEnv(name, "")` sets an empty-string value on POSIX; on Windows it equals `unsetEnv` (a platform difference)
- `unsetEnv` on a missing variable: succeeds on POSIX (POSIX semantics), and on Windows too

Examples:
```al
import os

os.setEnv("DEBUG", "true")
os.setEnv("DEBUG", "false")  # overwrite
<: os.getEnv("DEBUG")        # "false"

os.unsetEnv("DEBUG")
<: os.getEnv("DEBUG", "unset")  # "unset"
```

##### `os.system(cmd)`

Signature: `(cmd: str) -> int`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `cmd` | str | yes | the shell command (POSIX via `/bin/sh -c`, Windows via `cmd.exe /c`) |

Return value: `int` — the exit code (0-255); signal death returns `128 + signal` (POSIX); an empty command returns `0`

Behavior:
- On POSIX the `system()` status word decodes via `WEXITSTATUS` (returning a 0-255 exit code, not the raw `wait` status; exit code 1 returns 1)
- Signal death: returns `128 + signal` (SIGTERM=15 → 143, SIGKILL=9 → 137)
- Yields automatically inside `co` (dispatched to a background thread so the event loop never blocks)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | a non-str `cmd` or a count mismatch |
| `OSError` | the `system()` call itself failed (e.g. fork failure) |

Edge cases:
- An empty command: `os.system("")` → `0` (the shell runs nothing, successfully)
- A nonexistent command: the shell returns 127
- Signal-terminated children: `128 + signal`

Examples:
```al
import os

# case 1: success
code = os.system("true")
assert(code == 0)

# case 2: failure
code = os.system("false")
assert(code == 1)  # correctly returns 1

# case 3: a nonexistent command
code = os.system("nonexistent_cmd_xyz")
assert(code == 127)  # the shell convention

# case 4: signal death (POSIX)
code = os.system("kill -9 $$")  # self-kill
# returns 137 (128 + 9)
```

##### `os.popen(cmd, mode="r")` / `os.popenBytes(cmd, mode="r")`

Signatures:
- `os.popen(cmd: str, mode: str = "r") -> str` — stdout content (strict UTF-8 decoding)
- `os.popenBytes(cmd: str, mode: str = "r") -> bytes` — stdout raw bytes

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `cmd` | str | yes | — | the shell command |
| `mode` | str | no | `"r"` | the popen mode, only `"r"`/`"w"`/`"rb"`/`"wb"` are accepted |

Return values:
- `popen`: `str` (the command's stdout, UTF-8 character-level)
- `popenBytes`: `bytes` (stdout raw bytes, no UTF-8 validation)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type or count mismatch |
| `ValueError` | `mode` not in `["r", "w", "rb", "wb"]` |
| `ProcessError` | the process **failed to start** (spawn failure, with `.exitCode`/`.cmd` fields); a non-zero child exit or signal death does **not** throw (stdout returns as usual; see the edge cases below) |
| `ValueError` | `popen` output contains invalid UTF-8 (with `.position`; in the streaming-read path `.position` is always `-1`) |
Edge cases:
- A nonexistent command: the shell returns a non-zero exit code and prints "command not found" to stderr; stdout is empty → `popen` returns `""`
- Windows quoting contract: the command string is expanded via `cmd /c`, and `cmd /c` strips leading/trailing quote characters. A command starting with a quoted executable path (e.g. `"C:\Program Files\app.exe" --flag "value"`) must be wrapped in one extra pair of quotes to survive intact. `popen`/`popenBytes`/`system` normalize this automatically (commands whose first token is quoted get one extra wrapping pair, idempotent for an already double-quoted command), leaving POSIX `/bin/sh -c` semantics untouched. For structured arguments without shell quoting concerns prefer `os.spawn(argv)`, whose argv-array channel does not go through cmd expansion
- Binary output (e.g. `printf '\377'`): `popen` throws `ValueError` — use `popenBytes` for raw bytes
- Multi-line output: newlines preserved
- The child's stdout is fully read into memory before returning (no size cap; huge output may exhaust memory; use `pty.spawn` for streaming)
- Yields automatically inside `co`

Examples:
```al
import os

# case 1: basic read
output = os.popen("echo hello", "r")
<: output  # "hello\n"

# case 2: multi-line
output = os.popen("printf 'a\\nb\\nc'", "r")
<: output  # "a\nb\nc"

# case 3: UTF-8 output
output = os.popen("echo 你好", "r")
<: output  # "你好\n"

# case 4: binary output via popenBytes
raw = os.popenBytes("printf '\\377'", "r")
assert(raw.len == 1 && raw[0] == 255)

# case 5: an invalid mode throws ValueError
try {
  os.popen("echo hi", "q")
} catch e : ValueError {
  <: "invalid mode"
}
```

##### `os.spawn(argv)` — Bidirectional Child Pipes

Signature:
- `os.spawn(argv: [str]) -> SpawnPipe` — starts a child with independent stdin/stdout pipes, returning a handle object. Aimed at protocol IPC (JSON-RPC over stdio and other long-lived sessions); complements `popen`'s one-shot, whole-output semantics.

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `argv` | [str] | yes | a non-empty program+arguments array (no shell parsing; launched directly via `execvp`) |

Handle methods:

| Method | Signature | Mode | Semantics |
|---|---|---|---|
| `write(s)` | `(str) -> void` | dual-mode | writes fully to the child's stdin (blocks on a full pipe; yields inside `co`); a child that has already exited throws `OSError` (EPIPE made explicit; the runtime ignores SIGPIPE). Note: a string is written length-carried, embedded U+0000 bytes included |
| `writeBytes(b)` | `(bytes) -> void` | dual-mode | writes raw bytes fully (NUL included; for binary protocol frames) |
| `read()` | `() -> str` | sync | **non-blocking** drain of stdout, `""` when no new data; lenient UTF-8 decode (protocol framing may split multi-byte sequences, which are then replaced with U+FFFD rather than throwing an error) |
| `readBytes()` | `() -> bytes` | sync | a non-blocking drain of stdout raw bytes (for byte-exact framing) |
| `closeStdin()` | `() -> void` | sync | closes the write side (the child's stdin EOF) |
| `exited()` | `() -> bool` | sync | a `waitpid(WNOHANG)` probe with a cached result |
| `exitCode()` | `() -> int\|void` | sync | the exit code once exited (signal death `128+signal`); `void` while still running |
| `wait()` | `() -> int` | dual-mode | blocks to reap and returns the exit code; the handle's fds close afterwards |
| `pid()` | `() -> int` | sync | the child's process ID |

Edge cases:
- After stdout reaches EOF in `read()` (read returning 0) the fd closes automatically and later `read()`s return `""` forever; distinguish EOF from "no data yet" with `exited()`.
- If the handle is GC-collected while the child still runs: SIGTERM, then a 1s grace period, then SIGKILL and a reap (no zombies), the same contract as `pty` handles.
- stderr is not redirected (passes through to the terminal).
- A child's non-zero exit does not throw from `write`/`read` (the read side presents EOF); `wait()`'s return code carries the exit status.

Platforms: consistent everywhere. POSIX uses `pipe`/`fork`/`execvp`/`poll`; Windows uses `CreateProcessW` + two anonymous pipes (`PeekNamedPipe` for non-blocking reads, `WaitForSingleObject`/`TerminateProcess` for reaping, handles bound to their objects through `Wrap`), stderr passing through to the parent in both, and the same GC-reap contract (SIGTERM grace ↔ TerminateProcess).

Examples:
```al
import os
import time

p = os.spawn(["/bin/sh", "-c", "while IFS= read -r l; do echo \"got:$l\"; done"])
p.write("ping\n")
resp = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && !resp.contains("got:ping") {
    s = p.read()
    if s != "" {
        resp += s
    }
    time.sleep(0.01)
}
p.closeStdin()
code = p.wait()   # 0
```

##### `os.getCwd()` / `os.chDir(path)`

Signatures:
- `os.getCwd() -> str` — the current working directory (absolute)
- `os.chDir(path: str) -> void` — switches the working directory

Parameters (`chDir`):

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the target directory (absolute or relative) |

Return values:
- `getCwd`: `str` (absolute, POSIX `/abs/path`, Windows `C:\abs\path`)
- `chDir`: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the `chDir` path does not exist | ENOENT |
| `NotADirectoryError` | the `chDir` path is a file | ENOTDIR |
| `PermissionError` | permission denied | EACCES |
| `OSError` | `getCwd` failed (an over-long or deleted path) | — |

Edge cases:
- `getCwd` always returns an absolute path (symlinks resolved)
- `chDir` immediately affects `getCwd` and relative resolution (including `fs.realpath` and `path.resolve`)
- An over-long path (> 4095 characters): `getCwd` throws `OSError`
- The CWD deleted externally: `getCwd` throws `OSError`

Examples:
```al
import os

<: os.getCwd()  # the current directory
os.chDir("/tmp")
<: os.getCwd()  # "/tmp"

# error handling
try {
  os.chDir("/no/such/dir")
} catch e : FileNotFoundError {
  <: "no such directory"
} catch e : NotADirectoryError {
  <: "the path is a file"
}
```

##### `os.uname()`

Signature: `() -> dict`

Return value: a `dict` with these fields:

| Field | Type | POSIX | Windows |
|---|---|---|---|
| `sysname` | str | `utsname.sysname` (e.g. `"Linux"`/`"Darwin"`) | hardcoded `"Windows"` |
| `nodename` | str | `utsname.nodename` (the host name) | `GetComputerNameW` converted to UTF-8 |
| `release` | str | `utsname.release` (the kernel version) | `"N.N"` (e.g. `"10.0"`) |
| `version` | str | `utsname.version` (the kernel build string) | the `dwBuildNumber` as a string |
| `machine` | str | `utsname.machine` (e.g. `"x86_64"`/`"arm64"`) | the processor architecture (`x86_64`/`x86`/`aarch64`/`arm`/`"unknown"`) |

Exceptions: none (this function never throws; the signature takes no arguments. A failing POSIX `uname()` returns an empty dict `{}` — see the edge cases)

Edge cases:
- A POSIX `uname()` failure: returns an empty dict `{}` (no fields)
- A `GetVersionExW` failure on Windows: `release` and `version` are `""` (the other fields are still filled)
- Windows version lying: on Windows 8+ the operating system may lie about its version, so the reported values can be inaccurate

Examples:
```al
import os

info = os.uname()
<: info.sysname   # "Linux" / "Darwin" / "Windows"
<: info.machine   # "x86_64" / "arm64"
<: info.nodename  # the host name
```

##### `os.pid()` / `os.ppid()`

Signatures:
- `os.pid() -> int` — the current process ID
- `os.ppid() -> int` — the parent process ID

Return value: `int` (always > 0 on POSIX; a Windows failure falls back to `-1`)

Exceptions:

| Exception | Trigger |
|---|---|
| none | always succeeds |

Behavior:
- `os.ppid()` returns the real parent PID on Windows (via `NtQueryInformationProcess` or the snapshot API)

Edge cases:
- POSIX: `getpid()`/`getppid()` are always > 0
- A dead parent: on POSIX the process re-parents to init (PID 1), so `ppid` becomes 1
- Windows: returns the real value; if the parent already exited it may be PID 1 or the orphan's PID

Examples:
```al
import os

<: os.pid()    # the current PID (e.g. 12345)
<: os.ppid()   # the parent PID (e.g. 1)
```

##### `os.getTermSize()`

Signature: `() -> dict`

Return value: a `dict` with `cols` (int) and `rows` (int)

| Field | Type | Description |
|---|---|---|
| `cols` | int | the terminal column count |
| `rows` | int | the terminal row count |

Behavior:
- POSIX: `ioctl(STDOUT_FILENO, TIOCGWINSZ)`
- Windows: `GetConsoleScreenBufferInfo`

Exceptions:

| Exception | Trigger |
|---|---|
| `OSError` | the size query failed (non-TTY, redirected to a file/pipe, a detached process, etc.) |

Edge cases:
- Non-TTY (stdout redirected to a file/pipe): throws `OSError` (no fabricated default size)
- Detached processes/services: throws `OSError`
- After a window resize the next call reflects the new size (POSIX queries live; Windows returns the most recently set size)

Examples:
```al
import os

term = os.getTermSize()
<: "cols=" + str(term.cols) + " rows=" + str(term.rows)
# the terminal window size (e.g. 120x40); when stdout is not a TTY the call above throws OSError directly, never a default size
```

##### `os.isatty([fd])`

Signature: `([int]) -> bool`

Return value: `bool` — whether fd is a terminal

Behavior:
- POSIX: `isatty(fd)`
- Windows: `_isatty(fd)`
- fd defaults to 0 (stdin), which serves as the user-attachment signal for launch-medium resolution (`getTermSize` probes stdout and would misjudge a redirected stdout)
- Never throws `OSError`: closed, out-of-range or terminal-unrelated fds simply return `false`

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | fd is not an int, or more than one argument |
| `ValueError` | fd is negative |

Examples:
```al
import os

if os.isatty() {
    <: "attached to a terminal (stdin)"
}
<: os.isatty(1)   # whether stdout is a terminal
<: os.isatty(9999)   # false (a closed or out-of-range fd is not an error)
```

##### `os.consoleOwned()`

Signature: `() -> bool`

Return value: `bool` — whether the current process's console was created for this process

Behavior:
- Windows: `GetConsoleProcessList` returning exactly 1 entry (ourselves) → `true`. Explorer double-clicking a console-subsystem executable allocates a fresh console for it; a console inherited from cmd/powershell carries the shell process too (>= 2 entries); no console counts 0; all of these return `false`
- POSIX: always `false`; a double-clicked executable has no controlling terminal at all (that fact is what `os.isatty` reports), so there is no console-ownership concept

Purpose: launch-medium resolution for single-file packed artifacts — a double-click (fresh console) should enter the graphical medium, and a command line (inherited console) should enter the terminal medium.

Examples:
```al
import os

if os.consoleOwned() {
    <: "console allocated for this process (double-click launch)"
}
```

##### `os.uid()` / `os.gid()`

Signatures:
- `os.uid() -> int` — the current user ID (POSIX)
- `os.gid() -> int` — the current group ID (POSIX)

Return value: `int` (always >= 0 on POSIX; root's uid is 0)

Exceptions:

| Exception | Trigger |
|---|---|
| `OSError` | unsupported on Windows (throws `OSError` with `.errno` set to `ENOSYS` or similar) |

Edge cases:
- POSIX: calls `getuid()`/`getgid()` directly
- Windows: throws `OSError` (no uid/gid concept); users can substitute `os.uname().machine` or `os.getEnv("USERNAME")`

Examples:
```al
import os

# POSIX
<: os.uid()  # 1000 (a regular user) or 0 (root)

# throws on Windows
try {
  os.uid()
} catch e : OSError {
  <: "Windows does not support uid"
}
```

##### `os.tmpDir()` / `os.mkTmpDir(prefix=void)` / `os.mkTmpFile(prefix=void)`

Signatures:
- `os.tmpDir() -> str` — resolves the system temporary directory
- `os.mkTmpDir(prefix: str = void) -> str` — exclusively creates a unique temporary subdirectory
- `os.mkTmpFile(prefix: str = void) -> str` — exclusively creates a unique empty temporary file

Parameter:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `prefix` | str | no | entry-name prefix, default `al_`; must not contain path separators (`/`, `\`), otherwise `ValueError` is thrown — an entry name can never escape the temp directory's containment boundary |

Return value: `str` — the entry's absolute path. `tmpDir` returns without a trailing separator and is deterministic within the process (same value on every call).

Resolution rule (unified across platforms): POSIX reads the `TMPDIR` environment variable and falls back to the standard temp locations when it is missing or unusable; Windows goes through `GetTempPathW` (`TMP`/`TEMP` → the per-user profile temp directory). The resolution matches the runtime's own infrastructure (pack self-extract, the crash-dump resolver), so scripts no longer hand-roll the `TMPDIR`/`TEMP`/`TMP` fallback chain.

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | prefix is not a string | — |
| `ValueError` | prefix contains a path separator | — |
| `OSError` | the temp directory could not be resolved; no unique name could be allocated within the retry cap (64 attempts) | — |

Edge cases:
- `mkTmpDir`/`mkTmpFile` retry with a fresh name on a (rare) collision; the random suffix is 16 hex digits
- `mkTmpDir` carries POSIX mode 0700 (`owner_all`); Windows inherits the per-user %TEMP% ACL
- `mkTmpFile` creates exclusively (O_EXCL / `CREATE_NEW`) and closes immediately, leaving no TOCTOU window
- The lifecycle belongs to the caller: directories go through `fs.removeTree`, files through `fs.removeFile`
- Gating: under `--permission` this family is the system-temp-area exception and is not judged as `fs.write` (the temp area is per-user isolated; entry names cannot cross the containment boundary; the runtime's own infrastructure uses the same area ungated)

Example:
```al
import os
import fs

base = os.tmpDir()          # e.g. "/tmp" (macOS: $TMPDIR without the trailing separator)
work = os.mkTmpDir()        # base + "/al_" + 16 hex digits
fs.writeFile(work + "/state.txt", "v")
...
fs.removeTree(work)         # caller cleans up

scratch = os.mkTmpFile("probe_")
fh = fs.open(scratch, "w")
fh.write("x")
fh.close()
fs.removeFile(scratch)
```

##### `os.chmod(path, mode)`

Signature: `(path: str, mode: int) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `path` | str | yes | the file path |
| `mode` | int | yes | the permission bits (POSIX octal, e.g. `0o755`) |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `FileNotFoundError` | the path does not exist | ENOENT |
| `PermissionError` | a non-root owner change etc. | EACCES |
| `OSError` | unsupported on Windows or an improper path | — |

Edge cases:
- POSIX: `mode` passes straight to `chmod(2)`
- Windows: unsupported; the call throws `OSError` directly
- Equivalent to `fs.chmod` (the same underlying implementation)

Examples:
```al
import os

os.chmod("/tmp/script.sh", 0o755)  # owner full, others read/execute
os.chmod("/tmp/secret.txt", 0o600)  # owner read/write only
```

##### `os.kill(pid, signal=15)`

Signature: `(pid: int, signal: int = 15) -> void`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `pid` | int | yes | — | the target process ID |
| `signal` | int | no | `15` (SIGTERM) | the signal number (a standard POSIX signal) |

Return value: `void`

Exceptions:

| Exception | Trigger | errno |
|---|---|---|
| `TypeError` | argument type or count mismatch | — |
| `ValueError` | `pid <= 0` (process-group and broadcast forms are unavailable; the governed-run managed-child `-pgid` form is the exception) | — |
| `PermissionError` | permission denied (neither owner nor root) | EPERM |
| `FileNotFoundError` | the process does not exist | ESRCH |
| `OSError` | other system errors; Windows does not support user signals | — |

Edge cases:
- POSIX: calls `kill(2)`; signal 0 probes existence (no signal actually sent)
- Signal 0 probing also accepts a positive pid only: `pid` of `0` or negative raises `ValueError`, because the process-group forms (`0`, a negative pid) and the `-1` broadcast reach processes the run does not own. In a governed run the negative-pid form (`-pgid`) is reserved for the process group of a managed child created by this run (see §20.12)
- Windows: throws `OSError` (Windows has no POSIX signal concept; use `pty.kill` or `os.system("taskkill /PID " + str(pid))`)
- Common signals: `1` SIGHUP, `9` SIGKILL, `15` SIGTERM, `2` SIGINT

Examples:
```al
import os

# case 1: sending SIGTERM
os.kill(12345, 15)  # the default SIGTERM

# case 2: probing existence
try {
  os.kill(12345, 0)  # signal 0 probes existence
  <: "the process exists"
} catch e : FileNotFoundError {
  <: "the process does not exist"
}

# case 3: unsupported on Windows
try {
  os.kill(12345, 9)
} catch e : OSError {
  <: "Windows does not support kill"
}
```

##### `os.sleep(seconds)`

Signature: `(seconds: num) -> void`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `seconds` | int \| float | yes | the sleep duration (fractions allowed) |

Return value: `void`

Behavior: sleeps `seconds` seconds. Similar to `time.sleep` but not a call into it (a mirrored implementation), with observable divergences on the coroutine path: inside `co` millisecond durations truncate (no rounding; `time.sleep` rounds and guarantees at least 1ms for very short sleeps), `os.sleep(0)` lacks the "return immediately without yielding" short-circuit, and durations beyond ~49.7 days inside a coroutine have no thread-pool fallback (the uint32 millisecond timer wraps, so `os.sleep(1e8)` actually sleeps about 14 days). Yields automatically inside `co`.

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |
| `ValueError` | `seconds < 0` |

Examples:
```al
import os

os.sleep(0.5)   # sleeps 0.5 seconds
os.sleep(2)     # sleeps 2 seconds
```

##### `os.hostname()`

Signature: `() -> str`

Return value: `str` — the host name (the network name, not an FQDN)

Behavior:
- POSIX: calls `gethostname()`
- Windows: `GetComputerNameW` converted to UTF-8

Exceptions:

| Exception | Trigger |
|---|---|
| `OSError` | the syscall failed |

Examples:
```al
import os

<: os.hostname()  # "myserver" or "MacBook-Pro"
```

### 16.11 The json Module (JSON / JSONC)

The `json` module provides JSON parsing and serialization.

`parse` / `loads` default to JSONC (JSON with Comments, the de facto standard in the VSCode/Microsoft ecosystem), i.e. `jsonc=true`; passing `jsonc=false` explicitly reverts to standard JSON.

Import:
```al
import json
```

##### Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `json.parse(text, jsonc)` | `(str[, bool=true]) -> any` | parses JSON/JSONC text into ALang values (JSONC by default: comments and trailing commas accepted) |
| `json.stringify(value, indent, sortKeys)` | `(any[, int\|void[, bool]]) -> str` | serializes to a JSON string (`indent` controls indentation, `sortKeys` sorts dict keys) |
| `json.loads` | `(str[, bool=true]) -> any` | an alias of `parse` (fully equivalent) |
| `json.dumps` | `(any[, int\|void[, bool]]) -> str` | an alias of `stringify` (fully equivalent) |
| `json.scan(text)` | `(str) -> dict` | scans JSONC text into a structure tree with text spans (the basis of comment/format-preserving editing) |
| `json.locate(text, path)` | `(str, list) -> dict` | locates the value at `path` in the original text |
| `json.edit(text, edits)` | `(str, list) -> str` | batch-replaces `[start, end)` spans (applied in descending order; overlaps/out-of-bounds rejected) |
| `json.modify(text, ops)` | `(str, list) -> str` | semantic editing (`set`/`add`/`remove`), preserving comments and formatting in untouched regions |

---

##### `json.parse(text, jsonc=true)`

Signature: `(text: str, jsonc: bool = true) -> any`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `text` | str | yes | — | the JSON / JSONC text |
| `jsonc` | bool | no | `true` | `true`: parse as JSONC (comments, trailing commas); `false`: standard JSON |

Return value: `any` — the parsed value, mapped per the table below:

| JSON type | ALang type | Notes |
|---|---|---|
| object `{...}` | dict | an empty `{}` → an empty dict |
| array `[...]` | list | an empty `[]` → an empty list |
| pure-integer literal | int | an integer literal in int64 range becomes int; **literals beyond 2^53 restore exactly from the original numeric text** (snowflake IDs etc. round-trip losslessly) |
| literal with fraction or exponent | float | any literal containing `.` or an exponent becomes float even when integral (`1.0`, `2e2` → float); a value beyond int64 becomes float (`1e999` → `+inf`) |
| string | str | escapes decoded |
| `true`/`false` | bool | |
| `null` | void | |

> Top-level scalars work too: `json.parse("5")` → `int 5`; `json.parse("true")` → `bool true`; `json.parse("\"hi\"")` → `str "hi"`.

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch | — |
| `JSONDecodeError` | invalid text with `jsonc=false` (the message carries the position: `parse: invalid JSON at position N (line L, column C)`) | `.position` `.line` `.col` `.doc` |
| `JSONDecodeError` | `NaN`/`Infinity` literals (standard JSON forbids them) | same |
| `JSONDecodeError` | unparseable even with `jsonc=true` (the message carries the position too) | same |

Edge cases:
- `jsonc=false` (standard JSON): rejects trailing commas (`{"a":1,}`), comments, `NaN`, `Infinity`, single-quoted strings, and trailing non-whitespace data (`{"x":1} extra` throws `JSONDecodeError`)
- `jsonc=true` (the default, JSONC): accepts `//` line comments, `/* */` block comments, trailing commas, and trailing non-whitespace data; still rejects `NaN`/`Infinity` and single-quoted strings (JSONC, like JSON, forbids single quotes — that is a JSON5 feature)
- Top-level scalars (`5`, `true`, `"hi"`, `null`) return the corresponding scalar types
- The empty string throws `JSONDecodeError`
- A non-string argument (`json.parse(42)`) throws `TypeError`
- Trailing whitespace after the text (spaces/tabs/newlines) is legal

Examples:
```al
import json

# case 1: basic parsing
data = json.parse("{\"name\": \"Alice\", \"age\": 30}")
<: data.name         # "Alice"
<: data.age          # 30 (int)

# case 2: type mapping
<: type(json.parse("42")).name       # "int"
<: type(json.parse("3.14")).name     # "float"
<: type(json.parse("true")).name     # "bool"
<: type(json.parse("null")).name     # "void"
<: type(json.parse("[1,2]")).name    # "list"
<: type(json.parse("{}")).name       # "dict"

# case 3: standard-JSON mode (jsonc=false) rejects trailing commas
try {
  json.parse("{\"a\": 1,}", jsonc=false)  # throws JSONDecodeError
} catch e : JSONDecodeError {
  <: "position " + str(e.position) + ": " + e.message
}

# case 4: the default JSONC mode tolerates trailing commas and comments
text = "{\n  // comment\n  \"a\": 1, /* inline */\n  \"b\": 2,\n}"
data = json.parse(text)
assert(data.a == 1 && data.b == 2)

# case 5: NaN/Infinity always rejected
try {
  json.parse("NaN")
} catch e : JSONDecodeError {
  <: "NaN is not supported"
}
```

##### `json.stringify(value, indent=void, sortKeys=false)`

Signature: `(value: any, indent: int|void = void, sortKeys: bool = false) -> str`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `value` | any | yes | — | the value to serialize |
| `indent` | int \| void | no | `void` | the indent width; `void` or `0` = compact, no whitespace; `N>0` = N spaces |
| `sortKeys` | bool | no | `false` | `true` sorts dict keys lexicographically |

Return value: `str` — the JSON string

ALang → JSON type mapping:

| ALang type | JSON output | Notes |
|---|---|---|
| bool | `true` / `false` | |
| int | number | integers without `.0` |
| float | number | **integral floats carry `.0`** (`1.0` → `"1.0"`, `-0.0` → `"-0.0"`); non-integral floats use the shortest round-trip form (`0.1` → `"0.1"`) |
| str | string | escaped |
| void | `null` | |
| list | array | recursed |
| dict | object | an empty `{}` → `"{}"` |
| set | array | element order unspecified |
| bytes | `null` | not serializable |
| tensor | `null` | not serializable |
| function | `null` | not serializable (a **top-level** function throws `TypeError`) |

dict keys coerce to str: str keys pass through, int keys format as `%lld`, floats follow the float number rules (`1.0` → `"1.0"`, non-integral values in shortest round-trip form); other types (bool/void/object) have that entry skipped.

Module namespaces and class instances have no JSON representation: top-level occurrences throw `TypeError` (no disguised-`{}` silent degradation); when nested they serialize as the empty object `{}` (the key/element is not skipped).

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch; a non-`int`/`void` `indent`; a non-bool `sortKeys`; a missing `value`; a top-level module namespace/class instance/function or other unserializable form |
| `ValueError` | a circular container reference (a self-referencing list/dict) |

Edge cases:
- An empty dict `json.stringify({})` → `"{}"`
- An empty list `json.stringify([])` → `"[]"`
- Float type survives a round-trip: `json.stringify(1.0)` → `"1.0"`, and `json.parse("1.0")` → `1.0` (float); non-finite floats → `null`
- Nested structures recurse
- `indent=2` produces multi-line indented output; `indent=0` or `void` produces compact output
- `sortKeys=true` sorts dict keys lexicographically (list element order unaffected); the default (`sortKeys=false`) emits keys in the dict's insertion order

Examples:
```al
import json

# case 1: compact output
obj = {"x": 1, "y": [2, 3]}
<: json.stringify(obj)                  # {"x":1,"y":[2,3]}

# case 2: indented output
<: json.stringify(obj, indent=2)
# {
#   "x": 1,
#   "y": [
#     2,
#     3
#   ]
# }

# case 3: key sorting
data = {"b": 1, "a": 2, "c": 3}
<: json.stringify(data, void, true)     # {"a":2,"b":1,"c":3}

# case 4: an empty dict
<: json.stringify({})                   # "{}"

# case 5: round-trip
data = {"name": "Alice", "tags": ["a", "b"]}
restored = json.parse(json.stringify(data))
assert(restored.name == "Alice")
assert(restored.tags[0] == "a")
```

##### `json.loads` / `json.dumps`

- `json.loads(text, jsonc=true)` — an alias of `parse`
- `json.dumps(value, indent=void, sortKeys=false)` — an alias of `stringify`

Behavior is identical to the main functions; they exist as aliases.

Examples:
```al
import json

data = json.loads("[1, 2, 3]")
assert(data[0] == 1)

text = json.dumps({"a": 1})
<: text  # {"a":1}
```

---

##### `json.scan` / `json.locate` / `json.edit` / `json.modify` (Text-Level Editing)

This primitive group edits at the text level with the original text as the source of truth: `parse`/`stringify` are "pure data" semantics (comments and layout discarded), while scan/locate/edit/modify touch only the edited spans; comments, key order, indentation, and blank lines in untouched regions are preserved byte for byte. The typical use is programmatically saving hand-written config files (user comments in `config.json` survive). All offsets are codepoint indices (matching ALang string indexing, not bytes).

The scanner works by JSONC grammar: `//` line comments, `/* */` block comments, and trailing commas are accepted; `//` inside strings is not mistaken for a comment; duplicate keys do not error but mark `"unsafe": true`; the nesting depth caps at 64.

##### `json.scan(text)`

Signature: `(text: str) -> dict`

Scans JSONC text into a structure tree, each node carrying text spans:

| Node kind | Fields |
|---|---|
| `"object"` | `open`/`close` (the `{`/`}` positions), `entries` (a list), `unsafe` (present only with duplicate keys, `true`) |
| `"array"` | `open`/`close`, `items` (a list) |
| `"value"` | `start`/`end` (the scalar-lexeme span, quotes included) |
| all nodes | `kind`, `triviaStart` (the start of leading comments/whitespace) |

- `entries[i]`: `key` (the decoded key string), `keyStart` (the key's opening-quote position), `triviaStart` (the member's leading-trivia start; own-line comments belong to the member, which is the basis for deleting a comment with its key), `val` (the value node), `comma` (the member's trailing comma position, `-1` when absent; a trailing comma records on the last member)
- `items[i]`: `triviaStart`, `val`, `comma`
- The root node additionally carries `"indentUnit"`: the document's dominant indent unit (`"  "` / `"    "` / `"\t"`; `""` for none, i.e. a compact document)
- A same-line comment (`{"a": 1, // trailing}`'s `// trailing`) is the previous token's trailing trivia and does not belong to the next member's `triviaStart`

```al
import json

s = json.scan('{\n  // header\n  "a": 1, // tail\n}')
<: s.entries[0].key          # "a"
<: s.entries[0].triviaStart  # 1 (the own-line comment belongs to the member)
<: s.indentUnit              # "  "
```

##### `json.locate(text, path)`

Signature: `(text: str, path: list) -> dict`

`path` is a list alternating keys (decoded strings) and array indices (ints), e.g. `["a", "b", 0]`; an empty list locates the root. Returns `{"kind", "triviaStart", "start", "end"}` (a container node's `start`/`end` span `open` to `close+1`). A member's `triviaStart` matches `json.scan`'s `entries[i].triviaStart` semantics (own-line comments included). A missing path / type mismatch throws `JsonEditError`.

##### `json.edit(text, edits)`

Signature: `(text: str, edits: list) -> str`

`edits` is a list of `{"start": int, "end": int, "text": str}`, replacing each `[start, end)` span with `text` (`start == end` inserts; `text == ""` deletes). Edits sort by position and apply back to front, independent of input order; overlapping or out-of-bounds spans throw `JsonEditError`.

```al
import json

t = '{"model": "gpt4", "n": 1}'
r = json.edit(t, [{"start": 10, "end": 16, "text": "\"claude\""}])
<: r  # {"model": "claude", "n": 1}
```

##### `json.modify(text, ops)`
Signature: `(text: str, ops: list) -> str`

Applies a sequence of semantic edit operations, returning the new text. Each op is a dict:

| op | Fields | Behavior |
|---|---|---|
| `"set"` | `path`, `value` | replaces a scalar in place (surrounding whitespace/trailing comments untouched); a container, or a container replacing a scalar, re-renders wholly per the replaced value's original layout (multi-line containers re-flow at the document's indent unit, single-line containers stay single-line) |
| `"add"` | `path` (the parent container), `key` (required for objects), `value` | appends at the end: the comma is completed (reusing an existing trailing comma), and indentation/`": "` infer from the container's own layout; an empty container inserts before `close` (a multi-line container unfolds to a first-line member) |
| `"remove"` | `path` | deletes the member: leading own-line comments go with the key, the member's own comma is removed, and deleting the last member repairs the predecessor's dangling comma |

Layout-preservation rules: the document indent unit auto-detects (2 spaces / 4 spaces / tab); CRLF documents keep CRLF on inserted lines; a compact document yields compact style. Only containers wholly replaced by `set` re-flow internally at the uniform indent; every other line stays unchanged.

Errors: any failing op throws `JsonEditError` (the message carries the op index and path); a non-dict `ops` element / a missing `op` field throws `TypeError`; documents with duplicate keys refuse modification (`unsafe` → `JsonEditError`); the caller should fall back to a full `stringify`.

```al
import json

t = '{\n  // user comment\n  "model": "gpt4",\n  "n": 1\n}'
r = json.modify(t, [{"op": "set", "path": ["model"], "value": "claude"}])
<: r.find("// user comment") > 0  # true -- the comment survived
```

### 16.12 The pty Module (Pseudo-Terminal)

The `pty` module provides cross-platform pseudo-terminal facilities for driving interactive terminal programs, with character-level input simulation, timeout reads, and terminal resizing. `read`/`readBytes` are dual-mode (the main coroutine blocks synchronously until timeout; inside `co` they dispatch to the thread pool and yield, resuming on data or timeout); the other methods are synchronous.

- Linux / macOS: based on POSIX `forkpty()`, creating a master/slave PTY pair
- Windows: based on ConPTY (`CreatePseudoConsole`, requiring Windows 10 1809+ build 17763)

Both platforms behave alike:
- `wait()` returns the child's exit code (0 on success)
- On POSIX, signal death returns `128 + signal number` (SIGKILL=9 → 137)
- Windows has no signal concept and returns the process exit code
- After the child was reaped by `kill()`/`close()`/a prior `wait()`, it returns `-1`
- `read()`/`poll()`/`kill()`/`close()` semantics are identical cross-platform

Import:
```al
import pty
```

##### Module-Level Function

| Function | Signature | Mode |
| --- | --- | --- |
| `pty.spawn(argv, rows, cols[, opts])` | `(list[str], int=24, int=80[, dict]) -> object` | sync |

##### `pty.spawn(argv, rows=24, cols=80[, opts])`

Signature: `(argv: list[str], rows: int = 24, cols: int = 80, opts: dict = void) -> object`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `argv` | list[str] | yes | — | the command and arguments (**non-empty**, all str) |
| `rows` | int | no | `24` | the terminal row count |
| `cols` | int | no | `80` | the terminal column count |
| `opts` | dict | no | `void` | process-launch options, see the table below |

`opts` options:

| Option | Type | Description |
|---|---|---|
| `env` | dict[str, str] | explicit environment map layered over the inherited environment (subject to the capability policy's env-inheritance rules) |
| `clearEnv` | bool | `true` clears the inherited environment, keeping only the explicit map and the platform-required loader variables |
| `cwd` | str | the child's working directory; a failed `chdir` exits the child with status 126 |
| `newProcessGroup` | bool | `true` (default) creates a new process group for whole-group reclamation |
| `shell` | bool | `true` joins `argv` into one command line run through a shell (POSIX `/bin/sh -c`, Windows `cmd.exe /c`) |
| `timeoutMs` | int | timeout in milliseconds; the whole group is force-killed when it elapses |
| `stderrFile` | str | standard-error redirection: the child's descriptor 2 opens the file (created if missing, appended), while standard input and output stay on the pseudo terminal; composes with `env`/`clearEnv`/`cwd`/`newProcessGroup`/`timeoutMs`. An open failure raises a typed error (`FileNotFoundError`/`PermissionError`/`OSError` carrying `.errno`) and no child is started. A run under an enforcing capability policy judges the path as `fs.write`. Without the option the behavior is byte-for-byte the previous one |

Return value: the PTY object, supporting the methods in the "PTY object methods" section below

Coroutine requirement: a synchronous function (callable from the main context)

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `TypeError` | argument type mismatch (`argv` not a list, containing non-str elements, or empty) | — |
| `OSError` | `forkpty` failed (POSIX) | `.errno` (syscall errno) |
| `OSError` | `CreatePseudoConsole` failed (Windows; ConPTY unavailable) | `.errno` (system error code) |
| `OSError` | `CreatePipe`/`CreateProcess` failed (Windows) | `.errno` (system error code) |

Windows limitations:
- `argv` must be a real executable (`cmd.exe`/`powershell.exe`/`python.exe` etc.)
- Shell built-ins (e.g. `echo`) cannot spawn directly; wrap them: `["cmd.exe", "/c", "echo", "hello"]`
- About a 1-second startup delay (the ConPTY DA1 query-response worker thread)

Examples:
```al
import pty
import time

# case 1: run an echo command (POSIX)
p = pty.spawn(["echo", "hello world"], 24, 80)
output = p.read(2000)
<: output  # "hello world\r\n"
code = p.wait()  # 0
p.close()

# case 2: an interactive PTY
p2 = pty.spawn(["bash"], 40, 120)
p2.write("echo hello\n")
time.sleep(0.1)  # wait for the child's output (seconds)
result = p2.read(1000)
<: result

# case 3: a Windows built-in command (needs the cmd.exe wrapper)
# p3 = pty.spawn(["cmd.exe", "/c", "echo", "hello"], 24, 80)

# case 4: bad arguments throw TypeError
try {
  pty.spawn([])
} catch e : TypeError {
  <: "argv cannot be empty"
}
```

---

##### PTY Object Methods

| Method | Signature | Mode |
| --- | --- | --- |
| `pty:write(data)` | `(str\|bytes) -> int` | dual-mode |
| `pty:read(timeoutMs)` | `(int=1000) -> str` | dual-mode |
| `pty:readBytes(timeoutMs)` | `(int=1000) -> bytes` | dual-mode (registered on all three platforms) |
| `pty:poll()` | `() -> bool` | sync |
| `pty:pid()` | `() -> int` | sync |
| `pty:wait()` | `() -> int` | dual-mode |
| `pty:kill()` | `() -> void` | sync |
| `pty:close()` | `() -> void` | sync |
| `pty:setSize(rows, cols)` | `(int, int) -> void` | sync |
| `pty:getSize()` | `() -> dict` | sync |
| `pty:fileno()` | `() -> int` | sync (**POSIX-only registration**; calling on Windows reports an unknown method) |

##### `pty:write(data)`

Signature: `(data: str|bytes) -> int`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `data` | str \| bytes | yes | the data; `str` is UTF-8 encoded automatically |

Return value: `int` — the bytes actually written

Coroutine requirement:
- Main context: blocks synchronously
- Inside `co`: dispatches to the thread pool and yields

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch (not str/bytes) or count mismatch |
| `OSError` | the PTY is closed or the write failed (a write failure carries `.errno`; a closed PTY is a plain state error with no `.errno`) |

Behavior:
- Returns the written byte count
- Accepts `str` and `bytes`
- Type errors throw `TypeError`
- Write failures throw `OSError`

Edge cases:
- The length counts bytes: a `str` is UTF-8 encoded and written whole (e.g. "中" → 3 bytes), and multi-byte UTF-8 (CJK included) writes byte by byte without loss; `pty:write` is verified to write whole strings and per-character forms byte-completely (see `tests/pty/test_pty_cjk_write.al`)
- The `write()` syscall may write partially; an internal loop continues until every byte is sent, and a failure or a 0 return throws `OSError`
- Inside `co` the write drain runs on the blocking thread pool and the calling coroutine suspends until it completes; when the child never reads stdin and the master fd buffer fills, the block confines itself to that coroutine while the VM thread and the remaining coroutines (timers included) keep scheduling
- Writing the empty string is a no-op

##### `pty:read(timeoutMs=1000)` / `pty:readBytes(timeoutMs=1000)`

Signatures:
- `pty:read(timeoutMs: int = 1000) -> str`
- `pty:readBytes(timeoutMs: int = 1000) -> bytes`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `timeoutMs` | int | no | `1000` | the timeout in milliseconds; `< 0` waits forever; `0` polls only |

Return values:
- `read`: `str` — currently readable data (at most 65536 bytes per call, 65535 on the `co` path; a partial read); a timeout returns `""`
- `readBytes`: `bytes` — the raw bytes

Coroutine requirement:
- Main context: blocks synchronously
- Inside `co`: dispatches to the thread pool and yields

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not an int |
| `OSError` | the PTY is closed, `poll` failed, or an allocation failed (syscall failures on the poll/read paths carry `.errno`; closed-PTY and allocation failures are plain state errors with no `.errno`) |

Edge cases:
- read after the child exits: on POSIX `read` returns EOF (`""`); on Windows a broken pipe also returns `""` (no throw)
- At most 65536 bytes per call (65535 on the `co` path); more requires looping
- A timeout with no data returns `""`

##### `pty:poll()` / `pty:pid()` / `pty:wait()`

Signatures:
- `pty:poll() -> bool` — whether the child is still running
- `pty:pid() -> int` — the child's PID (`-1` once reaped)
- `pty:wait() -> int` — waits for the child to exit and reaps it, returning the exit code

Return values:
- `poll`: `true` still running; `false` exited or reaped
- `pid`: always an `int` (the PID or `-1`)
- `wait`: on POSIX a normal exit returns `WEXITSTATUS` (0-255); signal death returns `128 + signal`; Windows returns the process exit code; already reaped returns `-1`

Coroutine requirement: `poll`/`pid` are synchronous. `wait` is dual-mode: in the main coroutine (or a finalizer/embedder context) it blocks the calling thread like the other synchronous methods; inside a `co` it parks the calling coroutine and runs its drain-and-reap window on a background thread, so the event loop and other coroutines keep running. While parked the child may still be `kill`ed/`close`d; the reap picks the result up and the wait returns normally. A child that stays alive through the full drain window keeps a bounded hangup fallback on resume (normally milliseconds; at most 3s for a child that ignores the hangup).

Exceptions: none (never throws)

Note: `wait` is one-shot: the first call reaps the child, every later call returns `-1`. `poll()` can be used to check for exit before waiting.

##### `pty:kill()` / `pty:close()`

Signatures:
- `pty:kill() -> void` — terminates the child
- `pty:close() -> void` — terminates the child and frees resources

Behavior:
- POSIX `kill`: SIGTERM first, SIGKILL after 2s; if the child is still stuck, closing the master fd forces a hangup
- Windows `kill`: Ctrl+C (`0x03`) first, `TerminateProcess` after 2s
- `close`: calls `kill`, then closes every handle

Coroutine requirement: synchronous functions

Exceptions: none (idempotent; calls after reaping are no-ops)

##### `pty:setSize(rows, cols)` / `pty:getSize()` / `pty:fileno()`

Signatures:
- `pty:setSize(rows: int, cols: int) -> void`
- `pty:getSize() -> dict` — returns `{"rows": int, "cols": int}`
- `pty:fileno() -> int` — the master fd (registered on POSIX only; unregistered on Windows, where calling reports an unknown-method error)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | `setSize` argument type mismatch |
| `OSError` | the PTY is closed; `setSize`/`getSize`'s `ioctl` failed (an ioctl failure carries `.errno`; a closed PTY is a plain state error with no `.errno`) |

Edge cases:
- POSIX `getSize`: queries the kernel live via `ioctl(TIOCGWINSZ)`
- Windows `getSize`: returns the value most recently set by `setSize` (no live query)

### 16.13 The sys Module (System Info and Debug Hooks)

The `sys` module provides system-level information and execution trace hooks. `sys.setTrace()` installs a callback that fires on function calls, line executions, returns, and exception throws; it serves debugging, profiling, and coverage. When no hook is installed it is zero-cost (the VM only checks the `traceActive_` bool and the branch predictor always takes the "off" path).

Import:
```al
import sys
```

##### Module Attributes

| Attribute | Type | Description |
| --- | --- | --- |
| `sys.version` | str | the language version (e.g. `"v0.1"`) |
| `sys.platform` | str | the platform: `"linux"` on POSIX Linux, `"darwin"` on macOS, `"windows"` on Windows |
| `sys.argv` | list | the raw command-line argument list (details in §16.14) |
| `sys.opts` | dict | the named command-line options dict (details in §16.14) |
| `sys.executable` | str | the interpreter executable's absolute path |
| `sys.path` | list | the module search path list, in the import resolver's real search order: the entry script directory, the `AL_MODULE_PATH` entries, the interpreter-relative lib directory, and the POSIX system module directory `/usr/lib/alang` |

##### Module-Level Functions

| Function | Signature |
| --- | --- |
| `sys.setTrace(func)` | `(function) -> void` |
| `sys.clearTrace()` | `() -> void` |
| `sys.exit(code)` | `(int=0) -> void` |
| `sys.frame(depth)` | `(int=0) -> dict\|void` |
| `sys.coroId()` | `() -> int` - the scheduling id of the current coroutine (the main coroutine is 1, ids increment per spawn; 0 outside a coroutine context) |
| `sys.tid()` | `() -> int` - the OS thread id of the calling thread (distinct per worker) |
| `sys.modules()` | `() -> list[str]` |
| `sys.processMemory(pid)` | `(int) -> dict` |

---

##### `sys.setTrace(func)` / `sys.clearTrace()`

Signatures:
- `sys.setTrace(func: function) -> void` — installs the trace hook
- `sys.clearTrace() -> void` — clears the trace hook

Trace hook signature: `function traceFunc(frame: dict, event: str, arg: any) -> void | function`

frame dict fields:

| Key | Type | Description |
|---|---|---|
| `filename` | str | the current source file path |
| `lineno` | int | the current line number |
| `colStart` | int | the current column start offset |
| `codeName` | str | the function/module/class name |
| `codeType` | str | `"function"` / `"module"` / `"class"` / `"block"` / `"graph"` |

event types:

| event | Fired when | arg |
|---|---|---|
| `"call"` | a function is about to be called | the function name string |
| `"line"` | a new line is about to execute | void |
| `"return"` | a function is about to return | the return value |
| `"exception"` | an exception is thrown | the exception value |

Callback return-value rules:
- Returning `void`: keeps the current hook
- Returning a function: replaces it with a new local hook (a local tracer, effective for that frame only)
- Throwing: the hook clears automatically

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | `setTrace`'s argument is not a function |

Performance: zero cost when uninstalled.

Examples:
```al
import sys

function MyTrace(frame, event, arg) {
  <: event + " @ line " + str(frame["lineno"]) + " in " + frame["codeName"]
  return void
}

sys.setTrace(MyTrace)

function Add(a, b) {
  return a + b
}

r = Add(3, 4)
<: "Result: " + r

sys.clearTrace()
```

##### `sys.exit(code=0)`

Signature: `(code: int = 0) -> void`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `code` | int | no | `0` | the exit code; a non-int (float/str included) throws `TypeError`, `void` means `0` |

Behavior:
- Throws the `SystemExit` exception (rather than calling `std::exit`), allowing `try/finally` cleanup
- If uncaught, it terminates the process with exit code `code`
- Catchable with `catch e : SystemExit`

Exceptions:

| Exception | Trigger | Extra fields |
|---|---|---|
| `SystemExit` | always thrown | `.code` |

Examples:
```al
import sys

function Cleanup() {
  <: "releasing resources"
}

try {
  doWork()
  sys.exit(0)
} catch e : SystemExit {
  Cleanup()
  throw  # rethrow to propagate the exit code
}
```

##### `sys.frame(depth=0)`

Signature: `(depth: int = 0) -> dict | void`

Parameters:

| Parameter | Type | Required | Default | Description |
|---|---|---|---|---|
| `depth` | int | no | `0` | the upward backtrack count; `0`=the caller itself; `1`=the caller's caller |

Return value: a `dict` (at depth >= the stack depth it returns the bottom frame; depth < 0 returns `void`)

frame dict fields:

| Key | Type | Description |
|---|---|---|
| `filename` | str | the source file's full path |
| `lineno` | int | the current line number |
| `codeName` | str | the function/module/class name (the module layer uses the script file name) |
| `codeType` | str | `"function"` / `"module"` / `"class"` / `"block"` / `"graph"` |
| `locals` | dict | the frame's locals (name → value) |

depth semantics:
- `depth=0`: the frame of the function calling `sys.frame()`
- `depth=1`: the caller's caller
- `depth >= the stack depth`: the stack bottom (the topmost module frame)
- `depth < 0`: returns `void`

Exceptions: `TypeError` (the argument is not an int)

Examples:
```al
import sys

function Inner() {
  f0 = sys.frame(0)  # Inner's own frame
  f1 = sys.frame(1)  # Outer's frame
  f2 = sys.frame(2)  # the module frame
  return f1["codeName"]
}

function Outer() {
  return Inner()
}

name = Outer()
assert(name == "Outer")

# accessing locals
function ShowLocals() {
  x = 42
  y = "hello"
  f = sys.frame(0)
  assert(f["locals"]["x"] == 42)
  assert(f["locals"]["y"] == "hello")
}
ShowLocals()
```

##### `sys.modules()`

Signature: `() -> list[str]`

Return value: `list[str]` — the loaded module names

Examples:
```al
import sys
mods = sys.modules()
assert(mods.contains("sys"))
```

---

##### `sys.processMemory(pid)`

Signature: `(pid: int) -> dict`

Return value: a `dict` — the process's current memory footprint (KB):
- `rssKb`: the resident set (Linux VmRSS / macOS proc_pidinfo resident pages / Windows WorkingSetSize)
- `dataKb`: the private data segment (Linux VmData; not exposed on macOS/Windows, always 0)
- `sizeKb`: the total virtual size (Linux VmSize; not exposed on macOS/Windows, always 0)

Exceptions: `TypeError` (a non-int argument or a non-positive pid), `OSError` (the process does not exist or cannot be queried).

Examples:
```al
import os
import sys
m = sys.processMemory(os.pid())
assert(m.rssKb > 0)
```

---

### 16.14 Command-Line Arguments (sys.argv and sys.opts)

ALang programs receive configuration through command-line arguments, accessed in-program via `sys.argv` (the raw argument list) and `sys.opts` (the named-options dict), giving two complementary views of the same data.

##### 16.14.1 Invocation Syntax

```bash
al [interpreter options] script.al [script options...]
al [interpreter options] --code "code string" [script options...]
al [interpreter options] script.al -- [script options...]   # an explicit separator
al [interpreter options]                                # no script argument: start the REPL (see 18.1)
```

Argument-forwarding rules:

| Rule | Description |
|------|------|
| Interpreter options come first | interpreter options (e.g. `-l`, `-p`, `-c`, `--bytecode-cache`) must precede the script file name |
| The script file name is the boundary | everything after the script file name forwards to the script program automatically |
| The `--` explicit separator | marks the interpreter/script boundary explicitly (mainly for `--code` mode or edge cases) |
| Unknown leading options error | an unknown `--flag` before the script file name is an interpreter error (argp rejects it), which catches typos |
| Trailing options forward | `--flag` arguments after the script file name forward to the script unparsed |

Examples:

```bash
# the common form: named options directly after the script file name
al script.al --log lama.log --output out.json

# interpreter options precede the script file name
al -l script.al --verbose
# -l is an interpreter option (dumps lex results); --verbose is a script option

# bare positional arguments
al script.al arg1 arg2

# --code mode needs the -- separator
al --code "print(sys.argv)" -- --log test.log

# a -- immediately after the script file name is consumed by the CLI layer (absent from argv); only mid-stream -- survives
al script.al -- --output result.json   # argv = ["script.al", "--output", "result.json"]
al script.al a -- b                    # argv = ["script.al", "a", "--", "b"] (mid-stream kept)
```

##### 16.14.2 sys.argv (the raw argument list)

`sys.argv` is a `list` of all raw command-line arguments passed to the script, with no structural parsing.

| Rule | Description |
|------|------|
| argv[0] | the script file's **canonicalized absolute path** (via `fs::canonical` at entry, not the command-line spelling) |
| argv[1..] | all arguments after the script file name, in original order and form |
| No script options | argv contains only argv[0] (the script file name) |
| The `--` separator | a `--` in the interpreter region (the separator right at the script-argument start, as in `--code` mode) is consumed by the CLI layer and absent from argv; a **mid-stream** `--` stays in argv verbatim (skipped by `sys.opts` parsing, see below) |

Example:

```bash
cd /work && al script.al --log lama.log --output out.json pos_arg
```

```al
import sys
# sys.argv = ["/work/script.al", "--log", "lama.log", "--output", "out.json", "pos_arg"]
assert(sys.argv[0] == "/work/script.al")  # argv[0] is the canonicalized absolute path
assert(sys.argv[1] == "--log")
assert(sys.argv.len == 6)
```

##### 16.14.3 sys.opts (the named-options dict)

`sys.opts` is a `dict` auto-parsed from `--key value` and `--key=value` style options in the command line — a structured view complementing the raw `sys.argv` list.

Only double-dash (`--`) long options are parsed. Single-dash (`-x`) short options and bare positional arguments stay out of `sys.opts` and live only in `sys.argv`.

Parsing rules:

| Input form | Result | Notes |
|----------|----------|------|
| `--key value` | `{key: "value"}` (str) | value is the immediately following argument, and only when it does not start with `-` |
| `--key=value` | `{key: "value"}` (str) | the equals syntax: value is everything after `=` |
| `--flag` | `{flag: true}` (bool) | a boolean flag: the next argument starts with `-` or does not exist |
| `--key -3` | `{key: true}` (bool) | the next argument starts with `-` → treated as a boolean flag; pass negatives as `--key=-3` |
| `--` | not in the dict | a bare separator, skipped |
| `-x value` | not in the dict | single-dash options survive only in argv |
| `pos_arg` | not in the dict | bare positionals survive only in argv |

Key extraction: the `--` prefix is stripped off as the key name. The `--key=value` form splits at `=`.

Value-determination rules (in priority order):

1. The argument contains `=` (`--key=value`): the value is everything after `=`, typed `str`
2. No `=`, and the next argument does not start with `-`: the next argument is the value, typed `str`; it is consumed
3. No `=`, and the next argument starts with `-` or does not exist: the value is `true`, typed `bool`

Duplicate keys: when the same `--key` appears repeatedly, the dict keeps the last value.

Example:

```bash
al script.al --log lama.log --output out.json --verbose --count=10
```

```al
import sys
# sys.argv = ["script.al", "--log", "lama.log", "--output", "out.json", "--verbose", "--count=10"]
# sys.opts = {"log": "lama.log", "output": "out.json", "verbose": true, "count": "10"}

assert(sys.opts["log"] == "lama.log")
assert(sys.opts["output"] == "out.json")
assert(sys.opts["verbose"] == true)
assert(sys.opts["count"] == "10")
assert(sys.opts.len == 4)
```

Checking boolean options:

```al
import sys
if sys.opts.contains("verbose") {
    <: "verbose mode enabled"
}
```

Passing negative values:

```bash
# wrong: --offset -5 treats -5 as a new option, not a value
al script.al --offset -5
# sys.opts = {"offset": true}  # -5 starts with -, so it is a boolean flag

# correct: pass negatives with the equals syntax
al script.al --offset=-5
# sys.opts = {"offset": "-5"}  # the equals syntax; the value is the string "-5"
```

---

### 16.15 The debug Module (Interactive Debugger)

The `debug` module provides interactive debugging: breakpoints, stepping, frame-stack inspection, and expression evaluation. Breakpoint paths canonicalize automatically (`std::filesystem::weakly_canonical`).

Import:
```al
import debug
```

##### Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `debug.breakPoint(filename, lineno)` | `(str, int) -> void` | sets a breakpoint (the path canonicalizes automatically; repeated sets at one position dedup) |
| `debug.clearBreakPoint(filename, lineno)` | `(str, int) -> void` | clears a breakpoint (a no-op when absent) |
| `debug.clearAllBreakPoints()` | `() -> void` | clears every breakpoint |
| `debug.breakPoints()` | `() -> list[dict]` | lists all breakpoints (each with `file`/`lineno` keys) |
| `debug.where()` | `() -> list[dict]` | the current frame stack (index 0 innermost, each with filename/lineno/codeName/locals etc.) |
| `debug.step()` | `() -> void` | step into: pause on every line (a one-shot trigger) |
| `debug.next()` | `() -> void` | step over: pause only at the same or shallower frame depth (one-shot) |
| `debug.continueExec()` | `() -> void` | run until the next breakpoint |
| `debug.printExpr(expr)` | `(str) -> any` | evaluates an expression in the paused frame's context and returns the result (complex expressions compile and run dynamically) |
| `debug.setHook(func)` | `(function) -> void` | sets the debug callback (eventType `"breakPoint"`/`"step"`); `debug.setHook(void)` clears it |
| `debug.clearHook()` | `() -> void` | clears the debug callback (the symmetric release for `setHook`) |
| `debug.getHook()` | `() -> function\|void` | the current debug callback; `void` when unset |
| `debug.locals(frameDepth)` | `(int=0) -> dict` | the locals dict for a frame depth (0 = the current frame) |
| `debug.runUntilBreak()` | `() -> void` | runs until the next breakpoint or step trigger (same as `continueExec`) |

---

##### `debug.breakPoint(filename, lineno)` / `debug.clearBreakPoint` / `debug.clearAllBreakPoints` / `debug.breakPoints`

Signatures:
- `debug.breakPoint(filename: str, lineno: int) -> void` — sets a breakpoint
- `debug.clearBreakPoint(filename: str, lineno: int) -> void` — clears one (a no-op when absent)
- `debug.clearAllBreakPoints() -> void` — clears all
- `debug.breakPoints() -> list[dict]` — lists all

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `filename` | str | yes | the source file path (canonicalized automatically: relative paths resolve against the cwd, symlinks resolve) |
| `lineno` | int | yes | the line number |

Return values:
- `breakPoints`: a `list[dict]`, each `{"file": str, "lineno": int}` (note the key is `file`, not `filename`)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | argument type mismatch |

Behavior:
- The list from `breakPoints()` is safe to for-in
- Repeatedly setting the same `(file, lineno)`: a no-op (dedup)

Examples:
```al
import debug

debug.breakPoint("target.al", 5)
debug.breakPoint("/abs/path/target.al", 10)  # canonicalizes automatically

# iterate the breakpoints (safe for-in)
for bp : debug.breakPoints() {
  <: bp["file"] + ":" + str(bp["lineno"])
}

debug.clearBreakPoint("target.al", 5)
debug.clearAllBreakPoints()
```

##### `debug.where()` / `debug.locals(frameDepth=0)`

Signatures:
- `debug.where() -> list[dict]` — the current frame stack (top innermost, index 0 = innermost)
- `debug.locals(frameDepth: int = 0) -> dict` — a frame's locals

Return values:
- `where`: a `list[dict]`, each frame dict with `filename`/`lineno`/`codeName`/`codeType`/`locals`
- `locals`: a `dict` (name → value)

Behavior:
- The list from `where()` is safe to for-in

Exceptions: `TypeError` (`locals`'s argument is not an int)

Examples:
```al
import debug

function Inner() {
  x = 42
  frames = debug.where()
  for f : frames {  # safe to traverse
    <: f["codeName"] + " @ " + str(f["lineno"])
  }
  locals0 = debug.locals(0)  # Inner itself
  assert(locals0["x"] == 42)
}

function Outer() {
  return Inner()
}

Outer()
```

##### `debug.step()` / `debug.next()` / `debug.continueExec()` / `debug.runUntilBreak()`

Signatures:
- `debug.step() -> void` — step into (pauses on every line)
- `debug.next() -> void` — step over (pauses only at the same or shallower depth)
- `debug.continueExec() -> void` — runs until the next breakpoint
- `debug.runUntilBreak() -> void` — runs until the next breakpoint or step trigger (same as `continueExec`)

Behavior: all are one-shot triggers (after firing once, `debugStepMode_` resets to 0).

Exceptions: none

##### `debug.printExpr(expr)`

Signature: `(expr: str) -> any`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `expr` | str | yes | the expression string |

Return value: the result evaluated in the paused frame's context

Behavior:
- A simple identifier: looks up the frame's locals directly
- A complex expression: compiled and executed (a compile error throws `ValueError`); runtime errors in the expression (e.g. `1/0`, `arr[99]`) propagate as-is (not swallowed)

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | the argument is not a str |
| `ValueError` | an expression syntax error |

Behavior:
- An undefined variable returns `void`
- A syntax error throws `ValueError`

Examples:
```al
import debug

# assuming OnDebug is a registered debug hook
function OnDebug(eventType, filename, lineno) {
  x = debug.printExpr("x")         # a simple identifier
  sum = debug.printExpr("x + 8")   # a complex expression
  <: "x=" + str(x) + " sum=" + str(sum)
  debug.continueExec()
}
```

##### `debug.setHook(func)` / `debug.getHook()` / `debug.clearHook()`

Signatures:
- `debug.setHook(func: function) -> void` — sets the debug callback; `setHook(void)` clears it
- `debug.getHook() -> function | void` — gets the current callback
- `debug.clearHook() -> void` — clears the callback (same effect as `setHook(void)`)

The callback's reference is released when the hook is cleared, and the hook stays inactive until something is installed again.

Hook callback signature: `function hook(eventType: str, filename: str, lineno: int) -> void`

eventType values:

| Value | Trigger |
|---|---|
| `"breakPoint"` | a breakpoint hit |
| `"step"` | a step trigger |

Exceptions:

| Exception | Trigger |
|---|---|
| `TypeError` | `setHook`'s argument is not a function |

Note: the debug hook differs from `sys.setTrace`'s trace hook:
- trace hook signature: `(frame, event, arg)`, firing on `"call"`/`"line"`/`"return"`/`"exception"`
- debug hook signature: `(eventType, filename, lineno)`, firing on `"breakPoint"`/`"step"`

Examples:
```al
import debug

# set a breakpoint
debug.breakPoint("target.al", 5)

# define the debug callback
function OnDebug(eventType, filename, lineno) {
  <: "[" + eventType + "] " + filename + ":" + str(lineno)
  frames = debug.where()
  <: "Frame depth: " + str(frames.len)
  # inspect a variable
  val = debug.printExpr("importantVar")
  <: "importantVar = " + str(val)
  debug.continueExec()
}

debug.setHook(OnDebug)

# verify the hook
hook = debug.getHook()
assert(hook != void)
```

---

##### How Debugging Works

Activation conditions (`UpdateDebugActive`): debug checks activate only when all of the following hold:
1. Not currently paused (`debugPaused_ == false`)
2. A `debugCallback_` is installed
3. At least one breakpoint exists, or `debugStepMode_ != 0`

With no hook installed, `breakPoint()` calls only fill the breakpoint table, never triggering checks.

Check timing: the VM calls `CheckDebugBreak()` whenever an instruction's line number changes (the same occasion as the trace hook's `"line"` event).

Re-entrancy safety during callbacks: `debugPaused_ = true` is set during the callback, preventing re-entrant triggers.

---

### 16.16 The signal Module (Signal Events)

The module provides coroutine-friendly asynchronous signal waiting. POSIX/macOS/Linux implement it via `sigaction(SA_RESTART)`, a self-pipe, and a daemon watcher thread; Windows implements it via `SetConsoleCtrlHandler` (`SIGINT`→`CTRL_C_EVENT`, `SIGBREAK`→`CTRL_BREAK_EVENT`), with `SIGWINCH` as a Windows-synthesized signal: when a module registers a resize callback, the VM event loop enables `ENABLE_WINDOW_INPUT` on the console input source and intercepts `WINDOW_BUFFER_SIZE_EVENT` each polling round (both the stdin path and the event-loop polling path consume the record and forward it to the registered callback), feeding the same pending/delivery mechanism. On signal arrival the watcher thread does exactly two things: it sets the per-signal pending atomic flag and posts the delivery callback to the VM event-loop thread. All waiter-list operations and wakes happen only on the VM thread.

##### Functions

| Function | Signature | Semantics |
|---|---|---|
| enableSignals | `enableSignals(names: list) -> void` | enables a set of signals by name (union semantics; repeated enabling has no effect). The OS handler is installed when a signal is first enabled. The call is atomic: every name and gate verdict is validated first, then installation proceeds - an unknown or non-string name mid-list fails the whole call and leaves nothing half-armed. |
| disableSignals | `disableSignals(names: list) -> void` | disables signals: clears pending and fails all parked `waitSignal`s on that signal with `false`. Installed handlers are not uninstalled (they live for the process lifetime). |
| waitSignal | `waitSignal(name: str[, timeoutMs: int]) -> bool` | waits for an enabled signal. `timeoutMs > 0` waits bounded; `timeoutMs == 0` probes pending non-blockingly; `timeoutMs < 0` (the default) waits forever. A hit returns `true`, a timeout returns `false`. |
| number | `number(name: str) -> int` | the signal's number on the current platform (POSIX and Windows numbering differ, so never hardcode). An unknown name throws `ValueError`. |
| names | `names() -> list` | all **waitable** signal names on the current platform (platform differences: Linux has `SIGSTKFLT`/`SIGPWR`, macOS has `SIGINFO`; macOS's `SIGEMT` is runtime-reserved, not waitable, absent from the list). |

> Naming constraint: every signal function follows §24.5's camelCase module-function convention.

##### Coverage

- Signal names accept both `"SIGWINCH"` and the prefix-less `"WINCH"`.
- Not waitable (`enableSignals`/`waitSignal` always throw `ValueError`):
  - `SIGKILL` / `SIGSTOP` (uncatchable and unblockable in the kernel);
  - the synchronous crash classes `SIGILL` / `SIGTRAP` / `SIGABRT` (alias `SIGIOT`) / `SIGBUS` / `SIGFPE` / `SIGSEGV` / `SIGSYS` (alias `SIGUNUSED`) keep the default terminate/dump semantics.
  - `SIGURG` (POSIX) is a runtime-reserved signal: SysMon async preemption and GC safepoint suspension both send `SIGURG` to the VM's own threads (§19.3.1), so user space always sees spurious "arrival" events, and enabling it would replace the VM's installed handler. `number()` resolves it; `enableSignals`/`waitSignal` throw `ValueError`; `names()` omits it.
  - `SIGUSR1` / `SIGUSR2` (POSIX) are runtime-reserved signals: `SIGUSR1` drives the VM's per-thread native stack capture and `SIGUSR2` is the external dump request signal (installed for every VM - the `SIGUSR2` default action is process termination). Enabling either one would replace the VM's own handlers and silently break the watchdog dump machinery, so `number()` resolves them, `enableSignals`/`waitSignal` throw `ValueError`, and `names()` omits both.
  - `SIGEMT` (macOS) is handled like `SIGURG`: `number()` resolves it, `enableSignals`/`waitSignal` throw `ValueError`, `names()` omits it.
- All other standard signals (POSIX + the BSD/SYSV aliases `SIGCLD`/`SIGPOLL`) are waitable; whether a particular alias is defined varies by platform; probe with `try`.
- Windows: `SIGINT`/`SIGBREAK`/`SIGWINCH` are waitable; the other signals in the Windows name table (`SIGABRT`/`SIGFPE`/`SIGILL`/`SIGSEGV`/`SIGTERM`) resolve numbers via `number()` but `enableSignals`/`waitSignal` throw `ValueError`; names absent from the table (e.g. `SIGUSR1`, `SIGKILL`) also throw `ValueError` from `number()`. Window-close/logoff/shutdown events are out of scope. `SIGWINCH` has no kernel signal on Windows and its number is fixed at 28 (aligned with Linux); the event source is the `WINDOW_BUFFER_SIZE_EVENT` console record produced by terminal resizes (arriving via the console input buffer on both real consoles and ConPTY), with consecutive resizes coalesced by the pending flag.

##### Errors

| Scenario | Error |
|---|---|
| An unknown signal name / a non-string element in the list | `ValueError` / `TypeError` |
| A non-waitable signal (KILL/STOP/crash classes/platform-unsupported) | `ValueError` |
| `waitSignal` without enabling first | `ValueError` |
| Watcher-thread startup or handler installation failure | `OSError` |

##### Coalescing and pending semantics

- One pending atomic flag per signal: repeated arrivals coalesce into one delivery (no queueing, no counting).
- Retention: if a signal arrives with no waiter, the pending flag stays; the next `waitSignal` (including a `timeoutMs=0` probe) consumes it immediately and returns `true`.
- One delivery wakes all waiters on that signal, then clears pending.
- Different signals are independent: `SIGUSR2`'s arrival does not wake a coroutine waiting on `SIGUSR1`.

##### Blocking behavior

- Inside a coroutine: `waitSignal` parks the current coroutine (the VM is not blocked); timeouts run on event-loop timers, and the delivery callback or timer (both on the VM thread) resumes the coroutine. Any number of waiters may park on one signal.
- Top level (not a coroutine): blocks the calling thread until the signal arrives or the timeout expires (the top-level `time.sleep` semantics); no other VM coroutine advances meanwhile. For an infinite wait, arrange the deliverer before waiting (e.g. `os.system("sleep 0.3 && kill -28 <pid>")` first).

##### Examples

```alang
import signal
import os

signal.enableSignals(["SIGWINCH"])

# wait inside a coroutine (the main flow is not blocked)
function OnResize() {
    return signal.waitSignal("SIGWINCH", -1)
}
w = co OnResize()

# self-delivery loop (always resolve numbers via number(); never hardcode)
os.kill(os.pid(), signal.number("SIGWINCH"))
assert(w.result == true)

# coalescing: two kills consume once
os.kill(os.pid(), signal.number("SIGWINCH"))
os.kill(os.pid(), signal.number("SIGWINCH"))
assert(signal.waitSignal("SIGWINCH", 1000) == true)
assert(signal.waitSignal("SIGWINCH", 0) == false)

# a top-level non-blocking probe
signal.enableSignals(["SIGHUP"])
assert(signal.waitSignal("SIGHUP", 0) == false)
```

---

### 16.17 The codec Module (Character-Set Transcoding and Byte Encodings)

`codec` is a native module providing bidirectional transcoding between non-UTF-8 character sets and strings. The built-in `bytes.decode` supports UTF-8 only (SPEC §10.8); `codec` completes the UTF-16 and single/multi-byte encoding families for "read/write files in a specified encoding" scenarios. The namespace is `codec`, imported with `import codec`.

| API | Signature | Description |
|---|---|---|
| `codec.decode(b, name)` | `(bytes, str) -> str` | decodes the byte sequence per the `name` encoding into a string; invalid sequences take replacement semantics. The result is length-carried — an embedded U+0000 survives intact and `len` reports the true byte length — and round-trips losslessly through the bytes-safe `encode` |
| `codec.encode(s, name)` | `(str, str) -> bytes` | encodes the string into the `name` encoding's byte sequence; unmappable codepoints take replacement semantics |
| `codec.names()` | `() -> list[str]` | the supported encoding names: `["utf-8", "utf-16le", "utf-16be", "latin-1", "gb18030", "base64", "hex"]` |
| `codec.encode(name, b)` | `(str, bytes) -> str` | for `name` `base64` or `hex`: encodes the bytes as text |
| `codec.decode(name, s)` | `(str, str) -> bytes` | for `name` `base64` or `hex`: decodes the text into bytes; invalid input raises `ValueError` with the position in its message |

base64 and hex are byte encodings rather than character sets, and their argument order is the reverse of a character-set conversion: the name comes first, `encode` takes `bytes` and returns text, and `decode` takes text and returns `bytes`. base64 uses the standard alphabet with `=` padding and skips whitespace while decoding; any other malformed input raises `ValueError`. hex is written in lower case and decodes either letter case.

Replacement semantics are the only error policy of character-set transcoding (there is no strict mode; callers needing strict validation should probe validity with `bytes.decode("utf-8", "strict")` first):

- Decoding: each byte position that cannot form a valid sequence yields one U+FFFD (on the UTF-8 side, byte-identical to `bytes.decode`'s replace behavior).
- Encoding: unmappable codepoints encode as the U+FFFD counterpart form under UTF-16/GB18030; latin-1 has no U+FFFD form and encodes them as `'?'` (0x3F).
- A lone surrogate counts as one codepoint: decode/encode each produce one replacement (U+FFFD) without recombining with the following bytes.

Per-encoding semantics:

| Encoding | Decode | Encode |
|---|---|---|
| `utf-8` / `utf8` | identical to `bytes.decode("utf-8")` (replace): rejects overlong encodings, surrogate encodings, and > U+10FFFF | standard UTF-8 |
| `utf-16le` / `utf-16be` | 2 bytes per unit; surrogate pairs compose supplementary-plane codepoints; BOM bytes are **data** (neither stripped nor generated); a trailing dangling half-unit → U+FFFD | the supplementary plane splits into surrogate pairs; no BOM written automatically |
| `latin-1` | bytes ↔ codepoints one-to-one (0-255) | codepoints <= U+00FF are written directly, otherwise `'?'` |
| `gb18030` | single-byte ASCII + 0x80 (U+20AC euro) + the two-byte GBK ranges + the four-byte linear range (the whole supplementary plane included); invalid sequences replace by position | the **shortest form** wins: ASCII single byte → the 0x80 euro → two-byte GBK → the four-byte linear range |

The GB18030 mapping tables: the mapping data is generated by `modules/codec/gen_gb18030_tables.al` from a host-authoritative implementation (Python's gb18030 codec, full supplementary-plane coverage) into `modules/codec/gb18030_tables.h`, checked in; the generator's header documents how the dump was made. The four-byte linear space's correspondence with Unicode codepoints (including the supplementary plane from U+10000 and the contiguous range from linear index 189000) follows the GB18030 normative mapping.

Error semantics:

| Exception | Trigger |
|---|---|
| `TypeError` | `decode`'s first argument is not bytes / `encode`'s is not str / the name is not a str / an argument count mismatch |
| `ValueError` | `name` is not among `codec.names()`'s encodings |

Platform note: the `decode` result is length-carried — a U+0000 in the decoded text survives intact and `len` reports the true byte length; `encode` accepts NUL-carrying text and writes it byte-exactly, so decode/encode round-trips without loss. For raw binary semantics use `fs.readBytes`.

Examples:

```al
import codec

assert(codec.decode(b"\xd6\xd0\xce\xc4", "gb18030") == "中文")
assert(codec.encode("中文", "gb18030").hex() == "d6d0cec4")   # the shortest form (two bytes)
assert(codec.decode(b"\xff\xfe*\x00", "utf-16le") == chr(0xFEFF) + "*")  # the BOM is data
assert(codec.decode(b"\x95\x32\x82\x36", "gb18030") == chr(0x20000))

# reading a file in a specified encoding (the typical host-side flow: readBytes + decode)
raw = fs.readBytes("/tmp/data.txt")
text = codec.decode(raw, "gb18030")

# writing a file in a specified encoding
fs.writeBytes("/tmp/out.txt", codec.encode(text, "gb18030"))
```

---

### 16.18 The digest Module (Message Digests)

`digest` is a native module that computes message digests and HMAC values. Every result is a lowercase hexadecimal string. The implementation uses OpenSSL.

| API | Signature | Description |
|---|---|---|
| `digest.md5(data)` | `(str\|bytes) -> str` | the MD5 digest |
| `digest.sha1(data)` | `(str\|bytes) -> str` | the SHA-1 digest |
| `digest.sha256(data)` | `(str\|bytes) -> str` | the SHA-256 digest |
| `digest.sha512(data)` | `(str\|bytes) -> str` | the SHA-512 digest |
| `digest.hmacSha256(key, data)` | `(str\|bytes, str\|bytes) -> str` | HMAC-SHA256 under `key` |
| `digest.hmacSha512(key, data)` | `(str\|bytes, str\|bytes) -> str` | HMAC-SHA512 under `key` |

`data` and `key` may be `str` or `bytes`; a `str` is hashed as its UTF-8 bytes, embedded NUL bytes included. A wrong argument count or type raises `TypeError`.

```al
import digest

<: digest.sha256("abc")   # ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
<: digest.hmacSha256("key", "The quick brown fox jumps over the lazy dog")
                          # f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8
```

---

### 16.19 The uuid Module (UUIDs)

`uuid` is a native module that produces and converts RFC 4122 version 4 UUIDs.

| API | Signature | Description |
|---|---|---|
| `uuid.v4()` | `() -> str` | a new version 4 UUID in canonical form: lowercase hexadecimal in five groups of 8-4-4-4-12 digits |
| `uuid.parse(str)` | `(str) -> bytes` | the UUID text as 16 `bytes`. Accepts the canonical form with hyphens and the 32-digit form, in either letter case |
| `uuid.format(bytes)` | `(bytes) -> str` | 16 `bytes` as canonical text |

The random bits come from the operating system; the version field is fixed at 4 and the variant field at `10`.

| Exception | Trigger |
|---|---|
| `ValueError` | the text given to `parse` is not 32 or 36 characters long, contains a non-hexadecimal character, or has a hyphen in the wrong place; the bytes given to `format` are not 16 bytes long |
| `TypeError` | an argument has the wrong type, or the argument count is wrong |

```al
import uuid

id = uuid.v4()                       # like "3f2504e0-4f89-41d3-9a0c-0305e82c3301"
assert(uuid.format(uuid.parse(id)) == id)
```

---

### 16.20 The random Module (Pseudorandom Numbers)

`random` is a native module with general-purpose pseudorandom numbers. They are not for security purposes; use `uuid.v4()` when a value must be unpredictable.

| API | Signature | Description |
|---|---|---|
| `random.seed([n])` | `([int]) -> void` | seeds the calling thread's generator with the integer `n`; without an argument the generator is reseeded from the operating system |
| `random.int(min, max)` | `(int, int) -> int` | an integer in the closed interval `[min, max]` |
| `random.float()` | `() -> float` | a float in `[0, 1)` |
| `random.bytes(n)` | `(int) -> bytes` | `n` random bytes |
| `random.choice(list)` | `(list) -> any` | one element of the list |
| `random.shuffle(list)` | `(list) -> list` | shuffles the list in place and returns the list itself |

Every thread has its own generator, so coroutines on different threads do not disturb each other. The generator is SplitMix64: the state is one 64-bit integer, and for every number the state first advances by `0x9E3779B97F4A7C15` and then passes through fixed exclusive-or, multiply and shift steps. The same seed therefore yields the same sequence on every platform. A thread that was never seeded takes one value of the VM random generator as its initial state on first use: once `--verify-seed` or `math.seed()` has fixed the VM generator, the sequence of the `random` module is fixed in a new process as well; in an ordinary run the VM generator is itself initialized from the operating system.

- `random.float()` takes the top 53 bits of an output into `[0, 1)`, so the result never equals 1.
- `random.int(min, max)` draws with rejection sampling, so every integer of the interval is equally likely.
- `random.shuffle` is a Fisher-Yates shuffle, so every permutation is equally likely.

`math.random` and `math.seed` keep a state of their own (see 16.5) and share nothing with this module.

| Exception | Trigger |
|---|---|
| `ValueError` | `min` greater than `max` in `int`; `n` negative or above 16777216 in `bytes`; an empty list in `choice` |
| `TypeError` | an argument has the wrong type or count |

```al
import random

random.seed(42)
assert(random.int(1, 6) >= 1 && random.int(1, 6) <= 6)
list = [1, 2, 3, 4, 5]
random.shuffle(list)
assert(str(sorted(list)) == "[1, 2, 3, 4, 5]")
```

---

### 16.21 Built-in Source Modules (stdlib)

Built-in source modules are standard-library modules written in ALang itself, compiled to `.alc` bytecode and packaged into `output/lib/`. Unlike native `.so` modules, they are implemented in ALang; after `import module_name` they behave exactly like native modules, and users need not care how a module is implemented.

Import and namespace access match native modules:
```al
import logging
logging.warning("message")
```

#### 16.21.1 The logging Module (Log Output)

The `logging` module is ALang's built-in source stdlib module (implemented in `.al`, compiled to `.alc` bytecode packaged into `output/lib/`), providing leveled logging. It supports the debug/info/warning/error/critical levels, hierarchical logger naming, propagation, and multiple output targets (terminal, file, rotating file, network, etc.). The API is deliberately minimal: it covers only levels, hierarchical naming, propagation, and the common handlers; filters and other advanced facilities are not included.

Import:
```al
import logging
```

##### Level Constants

| Constant | Value | Description |
|------|------|------|
| `logging.NOTSET` | `0` | unset (inherits the parent logger's level) |
| `logging.DEBUG` | `10` | debug |
| `logging.INFO` | `20` | info |
| `logging.WARNING` | `30` | warning (the default) |
| `logging.ERROR` | `40` | error |
| `logging.CRITICAL` | `50` | critical |

##### Module-Level Function Overview

| Function | Signature | Description |
| --- | --- | --- |
| `logging.getLogger(name)` | `(str) -> Logger` | gets the named Logger (the same name returns the same instance; `""` is the root logger; dotted hierarchy auto-creates parents) |
| `logging.getLevelName(level)` | `(int) -> str` | level value → name (`10` → `"DEBUG"`; unknown → `"Level N"`) |
| `logging.addLevelName(level, name)` | `(int, str) -> void` | registers/overrides a level name |
| `logging.basicConfig(level, fmt, style, filename, filemode, stream)` | `(int, str, str, str, str, str) -> void` | one-shot root-logger configuration (level → format group → output group) |
| `logging.debug(msg)` | `(str) -> void` | logs at DEBUG to the root logger (the caller's position captured automatically) |
| `logging.info(msg)` | `(str) -> void` | logs at INFO to the root logger (position auto-captured) |
| `logging.warning(msg)` | `(str) -> void` | logs at WARNING to the root logger (position auto-captured) |
| `logging.error(msg)` | `(str) -> void` | logs at ERROR to the root logger (position auto-captured) |
| `logging.critical(msg)` | `(str) -> void` | logs at CRITICAL to the root logger (position auto-captured) |
| `logging.levelName(level)` | `(int) -> str` | an alias of `getLevelName` |
| `logging.formatMessage(name, level, message)` | `(str, int, str) -> str` | formats `"[name] LEVELNAME: message"` per the default format |
| `logging.shutdown()` | `() -> void` | closes every handler of every registered logger and frees resources (recommended before process exit) |
| `logging.lastResort` | `_Handler` property | the default fallback StreamHandler instance (used when no handler is attached along the logger chain) |

##### Factory Function Overview

Every factory called with zero arguments returns an unconfigured instance; configure with `.config()` or `.set()`. `StreamHandler` additionally accepts the optional `stream` argument at construction:

| Function | Returns | Description |
|------|-----------|------|
| `logging.Formatter()` | `_Formatter` | formatter |
| `logging.StreamHandler(stream = void)` | `_StreamHandler` | stream handler; `stream` is `"stdout"`/`"stderr"` (void/`""` → stderr); `.config("stdout")` reconfigures it |
| `logging.FileHandler()` | `_FileHandler` | file handler |
| `logging.NullHandler()` | `_NullHandler` | discard handler (for tests) |
| `logging.RotatingFileHandler()` | `_RotatingFileHandler` | size-based rotation |
| `logging.TimedRotatingFileHandler()` | `_TimedRotatingFileHandler` | time-based rotation |
| `logging.HTTPHandler()` | `_HTTPHandler` | HTTP POST handler |
| `logging.SocketHandler()` | `_SocketHandler` | TCP socket handler |

> Internal-class naming convention: all handler and formatter classes start with an underscore `_` (e.g. `_StreamHandler`), marking them internal implementation classes. An underscore-prefixed class or function is visible only inside the defining module, and an underscore-prefixed member only inside the defining class; instances from the factories configure via `.config()`/`.set()`.

---

##### `logging.getLogger(name)`

Signature: `(name: str) -> Logger`

Parameters:

| Parameter | Type | Required | Description |
|---|---|---|---|
| `name` | str | yes | the logger name; dotted hierarchies supported (`"a.b.c"`, parents auto-created); the empty string `""` returns the root logger |

Return value: the `Logger` object (created on first get; the same name returns the same instance afterwards)

Exceptions: `TypeError` (argument type mismatch)

Examples:
```al
import logging

logger = logging.getLogger("app")
dbLogger = logging.getLogger("app.db")  # auto-creates the parents "app" and "app.db"
rootLogger = logging.getLogger("")       # the root logger
```

##### `logging.basicConfig(level, fmt, style, filename, filemode, stream)`

Signature: `(level: int, fmt: str = void, style: str = "%", filename: str = void, filemode: str = "a", stream: str = void) -> void`

Parameters (positional or keyword; the order groups required → format → output):

| Position | Parameter | Type | Default | Description |
|---|---|---|---|---|
| 1 | `level` | int | required | the root logger's level |
| 2 | `fmt` | str | `void` | the format string (void uses the default `[name] LEVELNAME: message`) |
| 3 | `style` | str | `"%"` | the format style (`"%"`/`"{"`/`"$"`; effective only when `fmt` is non-void) |
| 4 | `filename` | str | `void` | the file path (void → console); interpreted as an strftime date pattern, see `_FileHandler` |
| 5 | `filemode` | str | `"a"` | the file mode (`"w"`/`"a"`; effective only when `filename` is non-void) |
| 6 | `stream` | str | `void` | the console target (`"stdout"`/`"stderr"`; void/`""` → stderr); mutually exclusive with `filename` |

Behavior:
- Gets the root logger (`getLogger("")`)
- When `level != void`, calls `root.setLevel(level)`
- Closes the outgoing handler set (file handlers release their handles) before `clearHandlers()`, then installs one new handler
- Always `clearHandlers()` and then adds one new handler:
  - `filename != void` → a `FileHandler` configured with `(filename, filemode)`
  - otherwise → `StreamHandler(stream)`
- When `fmt != void`, creates a `Formatter` with `.set(fmt, void, style)` and attaches it to the handler

Exceptions: `TypeError` (argument type mismatch); `ValueError` when both `filename` and `stream` are given (stream is an alternative to the file, not an addition)

Examples:
```al
import logging

# defaults: console handler on stderr
logging.basicConfig(logging.ERROR)

# positional: level → format → output
logging.basicConfig(logging.DEBUG, "%(levelname)s: %(message)s")
logging.basicConfig(logging.INFO, "%(message)s", "%", "/tmp/app.log", "a")
logging.basicConfig(logging.INFO, void, void, void, void, "stdout")

# keyword form
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s: %(message)s", stream="stderr")
```

##### `logging.debug(msg)` / `info` / `warning` / `error` / `critical`

Signature: `(msg: str) -> void`

Behavior: calls the root logger's corresponding level method; the caller's position is captured with `sys.frame(1)`

##### `logging.getLevelName(level)` / `addLevelName(level, name)`

Signatures:
- `logging.getLevelName(level: int) -> str`: the level name (`10` → `"DEBUG"`; unknown → `"Level N"`)
- `logging.addLevelName(level: int, name: str) -> void`: registers/overrides a level name

##### `logging.levelName(level)` / `formatMessage(name, level, message)`

Signatures:
- `logging.levelName(level: int) -> str`: an alias of `getLevelName`
- `logging.formatMessage(name: str, level: int, message: str) -> str`: returns `"[name] LEVELNAME: message"`

##### `logging.shutdown()`

Signature: `() -> void`

Behavior: closes every handler of every registered logger (calling `.close()`), freeing resources. Recommended before process exit.

##### `logging.lastResort`

Type: a `_Handler` property

Behavior: the default `StreamHandler` (stderr, WARNING level) used as the fallback when no handler is attached along the logger chain. The check is attachment-based: a handler that filters the record by level still counts as attached and suppresses `lastResort`.

---

##### Logger Object Methods

The Logger object from `logging.getLogger()`:

Attributes:

| Attribute | Type | Default | Description |
|---|---|---|---|
| `name` | str | — | the logger name |
| `level` | int | `NOTSET` (0) | the current level |
| `parent` | Logger \| void | `void` | the parent logger (non-root loggers only) |
| `propagate` | bool | `true` | whether records propagate to the parent |
| `disabled` | bool | `false` | whether fully disabled |

Methods:

| Method | Signature | Description |
|---|---|---|
| `setLevel(level)` | `(int\|str) -> void` | sets the level (str accepts `"DEBUG"` and names registered via `addLevelName`, case-sensitive); unknown name strings and non-int values throw `TypeError` (a silently stored invalid level breaks every comparison on the logger chain, so the error surfaces at the call) |
| `getEffectiveLevel()` | `() -> int` | the first non-NOTSET up the parent chain; all-NOTSET returns `WARNING` |
| `isEnabledFor(level)` | `(int) -> bool` | false when `disabled` is true; otherwise `level >= getEffectiveLevel()` |
| `addHandler(handler)` | `(Handler) -> void` | adds a handler |
| `removeHandler(handler)` | `(Handler) -> void` | removes a handler |
| `clearHandlers()` | `() -> void` | empties the handler list |
| `handlers()` | `() -> list` | the handler list |
| `log(level, msg, pathname, lineno, codeName)` | `(int, str[, str[, int[, str]]]) -> void` | the general log method |
| `debug(msg)` / `info` / `warning` / `error` / `critical` | `(str) -> void` | level shortcuts (the caller's position captured automatically) |
| `callHandlers(record)` | `(dict) -> void` | walks the handlers; recurses to the parent when `propagate` is true |
| `makeRecord(level, msg)` | `(int, str) -> dict` | builds a log-record dict |

##### The Handler Base-Class Methods

All handlers inherit from the `_Handler` base class:

| Method | Signature | Description |
|---|---|---|
| `setLevel(level)` | `(int\|str) -> void` | sets the handler level; invalid levels throw `TypeError` (same contract as the logger side) |
| `setFormatter(formatter)` | `(Formatter) -> void` | sets the formatter |
| `format(record)` | `(dict) -> str` | formats a record; without a formatter, `[name] LEVELNAME: message` |
| `handle(record)` | `(dict) -> void` | checks the level then calls `emit()`; a throwing formatter reports its cause once per handler and degrades to the built-in default format (`[name] LEVELNAME: message`) instead of propagating |
| `emit(record)` | `(dict) -> void` | abstract (a base-class no-op; subclasses implement). **Must never throw to the caller**: file/network sink failures report their cause once per handler and keep copying every record to stderr; a throwing user handler is caught at the logger layer |
| `close()` | `() -> void` | frees resources (a base-class no-op; FileHandler etc. override) |

##### Formatter Object Methods

| Method | Signature | Description |
|---|---|---|
| `set(fmt, datefmt, style)` | `(str, str, str) -> this` | sets the format, date format, and style; returns this for chaining |
| `usesTime()` | `() -> bool` | whether the format string contains `%(asctime)`/`{asctime}`/`$asctime` |
| `format(record)` | `(dict) -> str` | formats a record |

Supported styles and fields:

| Style | Value | Placeholder examples |
|------|-----|---------|
| `%` style | `"%"` | `%(name)s`/`%(levelname)s`/`%(message)s`/`%(asctime)s`/`%(funcName)s`/`%(pathname)s`/`%(filename)s`/`%(lineno)d`/`%(levelno)d` |
| `{` style | `"{"` | `{name}`/`{levelname}`/`{message}`/`{asctime}`/`{funcName}`/`{pathname}`/`{filename}`/`{lineno}`/`{levelno}` |
| `$` style | `"$"` | `$name`/`$levelname`/`$message`/`$asctime`/... (also `${name}`) |

Log-record fields:

| Field | Type | Source |
|---|---|---|
| `name` | str | the logger name |
| `level` | int | the level value |
| `levelname` | str | the level name |
| `message` | str | the user message |
| `created` | float | a `time.time()` timestamp |
| `asctime` | str | the formatted time (filled when `usesTime()` fires) |
| `funcName` | str | `sys.frame(1)`'s codeName |
| `lineno` | int | `sys.frame(1)`'s line number |
| `pathname` | str | `sys.frame(1)`'s source file |
| `filename` | str | pathname's basename |
| `formatted` | str | filled after `handle()` calls `format()` |

##### Concrete Handlers

##### `_StreamHandler`

Writes to one of the two process streams: stderr by default (stdout is the render channel of fullscreen TUI apps; an unconfigured logger never writes there). Select the target at construction with `StreamHandler("stdout")`/`StreamHandler("stderr")`, or later with `config(...)`.

`config(stream)` accepts only `void`, `""`, `"stdout"`, and `"stderr"`; `void`/`""` keep the current target, a non-str argument raises `TypeError`, and any other string raises `ValueError`. It returns `this` for chaining. `config` itself stays a required-argument method (class-method parameter defaults do not accept the `void` literal).

```al
handler = logging.StreamHandler()                    # stderr (default)
handler = logging.StreamHandler("stdout")            # stdout
handler = logging.StreamHandler().config("stdout")   # equivalent
handler.setLevel(logging.WARNING)
handler.setFormatter(logging.Formatter())
```

##### `_FileHandler`

Writes to a file, lazily opened (`fs.open` on the first `emit`).

The file-name date pattern: the `filename` passed to `config`/`basicConfig` is always interpreted as an strftime pattern (directives per §16.9's `time.strftime`, local time):

- The active file name = the pattern expanded to the current moment; names without directives pass through unchanged, behaving exactly like ordinary file names
- Before each `emit` the pattern re-expands and compares against the active name; on a mismatch the current handle closes and the newly expanded name reopens (`filemode` semantics unchanged; in append mode the new file auto-creates). The switch is lazy: it is triggered by the first log after the change, with no timer; if nothing is written during the change, no new file is created
- Old files stay in place (e.g. one file per day under `%Y%m%d`)
- A literal `%` must be written `%%`; the pattern goes through `time.strftime` (dynamically sized buffer, no truncation)

| Method | Signature | Description |
|---|---|---|
| `config(filename, mode)` | `(str, str) -> void` | configures the file-name pattern and the open mode (`"w"` truncate/`"a"` append) |
| `emit(record)` | `(dict) -> void` | syncs the active name (reopening when the expansion changes), then writes `record.formatted + "\n"` |
| `close()` | `() -> void` | closes the file |

##### `_NullHandler`

Discards all messages (for tests / suppressing output).

##### `_RotatingFileHandler`

Rotates by file size. `filename` supports the date pattern too: `doRollover` chain-renames `name.N` against the current expansion, and writing continues into the newly expanded name after rollover.

| Method | Signature | Description |
|---|---|---|
| `config(filename, mode, maxBytes, backupCount)` | `(str, str, int, int) -> void` | configuration |
| `doRollover()` | `() -> void` | triggers rotation: deletes `name.N` (when present); `name.i` → `name.(i+1)` (i = N-1 downto 1); `name` → `name.1` |
| `emit(record)` | `(dict) -> void` | first syncs the active name (reopening on a date change); when `currentSize >= maxBytes` it rotates; then writes and updates `currentSize` |

`maxBytes=0` disables rotation.

##### `_TimedRotatingFileHandler`

Rotates by time interval. `filename` supports the date pattern too (`_FileHandler`'s sync semantics apply).

| Method | Signature | Description |
|---|---|---|
| `config(filename, when, interval, backupCount, utc)` | `(str, str, int, int, bool) -> void` | configuration |
| `doRollover()` | `() -> void` | closes the current file; renames with a `time.strftime("%Y%m%d_%H%M%S", lastRollover)` suffix; updates `lastRollover` |

`when` values: `"s"`/`"m"`/`"h"`/`"d"`/`"w"`/`"midnight"`, i.e. 1/60/3600/86400/604800/86400 seconds.

> Note: `backupCount` is declared but the current implementation does not delete old backups; it only renames the current file.

##### `_HTTPHandler`

Sends logs via HTTP POST.

| Method | Signature | Description |
|---|---|---|
| `config(url, httpMethod)` | `(str, str) -> void` | configures the URL and method |
| `emit(record)` | `(dict) -> void` | `http.post(url, record.formatted, {"Content-Type": "text/plain"})` |

##### `_SocketHandler`

Sends over a TCP socket.

| Method | Signature | Description |
|---|---|---|
| `config(host, port)` | `(str, int) -> void` | configures the target |
| `emit(record)` | `(dict) -> void` | a new connection per message: `tcpConnect` → `tcpSend` → `tcpClose` |

---

##### Logger Hierarchy and Propagation

```al
import logging

parent = logging.getLogger("app")
child = logging.getLogger("app.db")
assert(child.parent == parent)

# a child's messages propagate to the parent's handlers by default
parent.addHandler(logging.StreamHandler())
child.warning("handled by both the child's and the parent's handlers")

# disabling propagation
child.propagate = false
child.info("does not propagate to the parent")

# fully disabling
child.disabled = true
child.warning("never outputs")
```

##### Effective-Level Computation

```al
import logging

logger = logging.getLogger("myapp")
assert(logger.level == logging.NOTSET)
assert(logger.getEffectiveLevel() == logging.WARNING)  # the default

parent = logging.getLogger("myapp")
parent.setLevel(logging.ERROR)
child = logging.getLogger("myapp.db")
assert(child.getEffectiveLevel() == logging.ERROR)  # inherited from the parent
```

##### The Logging Flow

Calling `log(level, msg)`:
1. When `disabled == true`, return immediately
2. The `isEnabledFor(level)` check (return on false)
3. `makeRecord(level, msg)` builds the record dict
4. `callHandlers(record)` walks the handlers; recursing to the parent when `propagate` is true

##### A Complete Example

```al
import logging
import fs

# configure the root logger
logging.basicConfig(logging.DEBUG, "%(levelname)s: %(message)s")
logging.info("application started")

# create a child logger
dbLogger = logging.getLogger("app.db")
dbLogger.setLevel(logging.WARNING)

# add a file handler
fh = logging.FileHandler()
fh.config("/tmp/app.log", "a")
fmt = logging.Formatter()
fmt.set("%(asctime)s %(levelname)s %(name)s: %(message)s", void, "%")
fh.setFormatter(fmt)
dbLogger.addHandler(fh)

dbLogger.warning("database connection timed out")
dbLogger.error("database query failed")

# cleanup
dbLogger.removeHandler(fh)
fh.close()

# before process exit
logging.shutdown()
```

---

**Part 4 · Tooling and Runtime**

---

## 17. Memory and Leak Governance

In production, ALang's memory management relies solely on reference counting (pure RC) as its reclamation path: every heap object maintains an exact reference count, and an object is destroyed as soon as its count reaches zero. The cycle/full collectors are provided only as optional diagnostic and forensic tools and are not production dependencies. This chapter defines the memory semantics, the mechanisms for breaking reference cycles, the observation and governance interface of the `gc` module, the leak-detection contract, and the debugging methodology.

### 17.1 Memory Model

#### 17.1.1 Pure RC Semantics

Every heap object (Object/List/Dict/Set/String/Bytes/HeapFrame/ExceptionInfo/Iterator) carries a reference count. Strong references are established and released one-to-one: assignment, argument passing, and writing an element into a container each hold one strong reference; overwriting a slot, leaving a scope, and shrinking a container each release one.

When the count reaches zero, the object is destroyed immediately: `__finalize` runs first (if defined), then child objects are released in cascade. An object's destruction is deterministic and immediate, independent of GC rounds.

Objects in a cycle (mutually referencing and no longer held from outside) never reach zero; pure RC does not reclaim cycles. Ways to break cycles are described in 17.2; automatic cycle collection is enabled only in the `AL_GC_MODE=cycle|full` diagnostic modes.

Weak references (`weak` attributes, WeakRef, weak containers) hold no strong references; see 17.2.1/17.2.2.

Guard: `tests/SPEC/17_memory_governance/1_pure_rc/`.

#### 17.1.2 Lifecycle and Finalizers

Objects may define a `__finalize` method, which runs at destruction (at most once) to return native resources (handles, sockets, temporary files). The two forms share one semantics: the in-class method form runs through the deferred finalize queue at the next mutator safe point (the queue's retained unit pins the object and the reachable subgraph of its attributes while it runs); the native registration form (an attrs-registered `__finalize`, the form of native-handle objects) runs inline on the refcount-zero destruction path. A native module can also bind its own native data to an object with the API's `Wrap` entry (§22, the `LangObjectApi` domain table) and supply a finalize callback: the callback runs exactly once per binding when the object dies or at VM teardown, and `RemoveWrap` detaches a binding without running it; inside the callback only the value constructors and `Release` may be used, and exceptions are swallowed and logged.

Resurrection rule: when a finalizer creates a new strong reference to the object itself (a native module retains it inside `__finalize`, or the finalizer stores the object back into an attribute slot of itself or of another reachable object) and the reference count becomes positive again, the destruction is cancelled and the object stays usable. The finalizer has already run for this lifecycle (at most once): the next time the object really loses its last reference it is destroyed directly, and the finalizer does not run again. An attribute slot holds a real reference, so storing the object into one of its own attributes forms a single-node self-cycle (like any user-built cycle, it cannot be reclaimed in pure rc mode; remove the self-reference yourself).

Exceptions thrown inside a finalizer are swallowed and logged (exceptions in finalizer context cannot be caught by user code).

On the normal process exit path (`~VM`), the root set is cleared, the deferred-release queues are drained, and the remaining heap is released as a whole; the `exit()` and panic paths take the emergency release instead (finalizer ordering is skipped; see the implementation note in §21).

Guard: `tests/SPEC/17_memory_governance/2_lifecycle_finalize/`.

#### 17.1.3 Ownership Tree

Containers and their elements, and objects and their attributes, form an ownership tree: the parent holds strong references to its children. References outside the tree (edges other than parent-to-child links, such as closure captures, coroutine holds, and native registries) hold real strong references as well and are fully enumerated by the root walk (`gc_root_walk`).

The internals of list/dict/set (their storage) attach to the parent object as embedded data holding real strong references; they are released when the parent is destroyed.

Every object's rc must equal the sum of strong-reference edges over all its enumerable holders; `gc.rcAudit()` (17.5.3) asserts this invariant.

Guard: `tests/SPEC/17_memory_governance/3_ownership_tree/`.

### 17.2 Cycle Breaking

#### 17.2.1 weak Attributes

See §7.1.2 (weak attribute semantics): a `weak` attribute slot holds no strong reference and reads void once the target dies. It fits non-owning parent-to-child edges (observers, caches, back-pointers).

#### 17.2.2 weakref and Weak Containers

See §15.5 (WeakRef/WeakDict/WeakSet/WeakKeyDict): the registries hold raw pointers in both directions without occupying reference counts; upgrade adds one strong reference under the target's shard lock while it lives.

#### 17.2.3 Explicit Cycle Breaking

`gc.collect("cycle")` (17.3.1) is the statement-level synchronous cycle-reclamation entry: one call iterates to convergence, reclaiming cycles (rc mode seeds from the root-mark walk, so cycles can be reclaimed in every mode). Manual breaking uses weak edges or explicit `void` assignment.

Guard: `tests/SPEC/17_memory_governance/4_explicit_break/`.

#### 17.2.4 GUI/Editor Ownership Patterns

Ownership conventions for long-lived hosts (GUI/editors):

- The host owns the tree roots, the script owns leaves: window/document trees belong to the host; script callbacks hold weak edges or borrowed handles (via the `retain-object`/`pin-arg` site conventions, see the native-related fields of `gc.stats()`).
- Listener deregistration must be symmetric: an API that registers a listener under a strong reference must provide the matching deregistration; otherwise establish the listening edge with WeakRef.
- Reference accounting across the language boundary: an object handed out through a LangSlot is held by the native side with a real strong reference and must be released through `ConsumeLangSlotGCRef`; such leaks are located by the exit canary's `native-held` sites (17.4.1).

Guard: `tests/SPEC/17_memory_governance/5_host_ownership/`.

### 17.3 The gc Module

`import gc` binds the VM-internal builtin native module (no filesystem probing, visible in `sys.modules`).

#### 17.3.1 collect

- `gc.collect(mode = "cycle")`: statement-level synchronous explicit reclamation. `mode` is `"cycle"` or `"full"`; invalid values raise TypeError; collector-less builds refuse outright.
- Convergence: one call loops internally for at most 8 rounds; convergence requires the freed count, the candidate queue, the deferred-release queue, and the verdict backlog all drained to zero. Exceeding the cap records `truncated` (no work is lost; the teardown drain is the final backstop).
- Statement-level synchronous: a call issued inside a native frame (GcGuard active) defers to the next cadence window outside any guard; after arrival the thread joins every convergence round until the terminal state.
- Returns void; results are observed via `gc.stats()["lastCollect"]` (four states: `completed | truncated | deferred | refused`).
- Request merging: overlapping in-flight automatic rounds merge with the request (the explicit request wins and pacing is bypassed); inside the merge window a later collect may legitimately read `deferred` or `none` from `lastCollect` until the merged round reaches its terminal state.

Guard: `tests/SPEC/17_memory_governance/6_collect/`.

#### 17.3.2 stats / liveCount / mode

- `gc.stats()`: returns a single-snapshot dict with the nine type buckets (object/list/dict/set/string/bytes/heapFrame/exceptionInfo/iterator), `other`, `live` (their sum), `slabPages`, `mallocLive`, bookkeeping fields (`internPoolSize`/`abandonedNewborns`/`pendingDataReleases`), `mode`, and `lastCollect` (`state/kind/rounds/freed/durationMs`).
- `gc.liveCount(cls?)`: no argument returns the total live count; type names like `"object"` read the type bucket; a user class name returns that class's live instance count (a dense counter id is allocated at class definition); unknown names raise TypeError.
- `gc.mode()`: the process selector (`rc|cycle|full`, from `AL_GC_MODE`, see §19.2).

Guard: `tests/SPEC/17_memory_governance/7_stats_surface/`.

#### 17.3.3 audit / findCycles / retainers

Two-step protocol (diagnostic rounds run at the barrier quiescent window; a calling thread inside its native frame cannot arrive mid-call): the issuing call returns void, the round runs at the next statement-level window, then `gc.result()` delivers the report (void while pending; keep polling).

- `gc.audit()`: a census of unreachable retained objects: the histogram of unmarked objects with a live refcount (`total` plus `byType`).
- `gc.findCycles()`: a read-only view of the trial-deletion verdict: island groups (`islandCount` plus `islands[].byType`); v1 groups are dead-set partitions, not SCCs.
- `gc.retainers(obj)`: reverse-holder lookup returning `refcount`, `expectedIn`, and `holders[]` (frame/heap/native/upvalue/argument categories).
- `gc.auditObject(obj)`: single-object reference accounting (the retainers' expected-in edge accounting).
- One request at a time: issuing while a report is pending or unread raises an error.

Guard: `tests/SPEC/17_memory_governance/8_diagnostics/`.

#### 17.3.4 snapshot / diff / auditObject / rcAudit

- `gc.snapshot()`: archives the whole-heap histogram (up to 8), returns `id`.
- `gc.diff(id)`: the difference against the archive (`total` plus `byType`); unknown ids error.
- `gc.rcAudit()`: the universal rc bookkeeping audit — per non-interned, non-namespace heap object, the diff of rc against its enumerable strong references (root slots, heap child edges, and collector pins). Report keys: `audited`/`unaccounted`/`corrupt`/`edges` (accounting totals), `unaccountedByType`/`corruptByType` (histograms keyed by type), `unaccountedSamples`/`corruptSamples` (up to 8 samples: `type`/`rc`/`expected`/`flags` (sweepGrace bits, the pin arbitration state)/`holders` (reverse-holder lookup)). `unaccounted` (rc above expected) signals a non-enumerable C++ holder; `corrupt` (rc below expected) is bookkeeping damage and a hard invariant that must stay zero.
- `gc.result()`: fetches the last diagnostic report (the retrieval step of the two-step protocol).

Guard: `tests/SPEC/17_memory_governance/9_rc_audit/`.

### 17.4 Leak Detection

#### 17.4.1 Canary Contract

`AL_GC_LEAKCANARY=1` (or the embedder switch, 17.4.2) runs a census over
the residual heap on the normal completion path (`VM::Run` returned,
`~VM` releasing the heap):

- The census point sits after the deferred-release drain and before registry invalidation, so the residual heap is the precise leak set.
- The set partitions into by-design retention (interned strings, module namespaces and their reachable closure, the native-held set) versus leaks; the leak set partitions into strong-edge components: pure cycle islands versus dangling-rooted components (members whose rc exceeds their internal edges signal a non-enumerable C++ holder), with reverse-holder lookup and creation sites per dangling sample (cross-referenced with `AL_GC_SITES`).
- Non-leak bookkeeping buckets: `candidatePinned` and `birthPinned` (the collector's own pins are already counted inside rc; reported separately): non-zero values are not leak signals; `abandonedNewborns` is an aggregate note (abandoned newborns carry no per-object flag and surface as singleton dangling roots bounded by that counter).
- Report: `<dump dir>/alang_gc_leakcanary.log` (append mode), format frozen (version field v1 in the header); `SystemExit`, panic and emergency-release paths never trigger it.
- Fingerprint gate: `tests/gc/baselines/canary_fingerprint.txt` line-diffs the stable fields of a fixed workload (a CI gate: format drift, reclamation regressions and retention changes all break it).

Guard: `tests/SPEC/17_memory_governance/10_canary/`.

#### 17.4.2 Embedder Switches and Environment

- env `AL_GC_LEAKCANARY=1` (`0`/empty = off; production default off).
- Embedder API (C++, see §21): `VM::SetGcLeakCanary(bool)` enables the
  census; `VM::SetGcLeakCanaryReportPath(path)` overrides the report file
  path (empty keeps the dump dir default). Call them before Run().
- No ALang-level switch (scripts cannot enable or disable the census).

Guard: `tests/SPEC/17_memory_governance/10_canary/` (the pure-API checks are
covered by the heavyweight UT `tests/ut/gc_canary_api/`).

### 17.5 GC Debugging

#### 17.5.1 Three-Mode Behavior

| Mode | Selector | Responsibility |
|---|---|---|
| `rc` (production default) | `AL_GC_MODE` unset | Pure RC; no cycle collection; the explicit collect seeds from the root-mark walk |
| `cycle` | `AL_GC_MODE=cycle` | RC main path + candidate cycle collection (trial-deletion) |
| `full` | `AL_GC_MODE=full` | Forensic mark-sweep (grace ladder + holder-island verdict; the mem_suite oracle) |

- An unknown `AL_GC_MODE` value aborts at startup (fail-fast, with the variable named in the message).
- The `ALANG_NO_COLLECTORS` build switch strips the collectors (a compile-time gate); `gc.collect` refuses, and a flag-build requesting cycle/full aborts.
- Explicit-collect reclamation semantics split by mode: rc is deterministic (with asserts on the freed counts); cycle/full leave candidate-pinned islands alive-biased toward the automatic machinery (17.5.4).

Guard: `tests/gc/test_gc_module_mode_matrix.al` (the three-mode
differential matrix).

#### 17.5.2 Diagnostic Switch Domains

| Switch | Domain | Purpose |
|---|---|---|
| `AL_GC_STATS` | Round sampling | Comma tokens: `1` (sample)/`report`/`preserve`/`strict` (abort on islands)/`fanout`/`census`/`sweep`/`nocensus`/`ins-check`; unknown tokens abort |
| `AL_GC_WATCH` | Per-round class deltas | `A,B` class-name list (cold-path resolved); prints non-zero `[GCWATCH] class=X delta=+N live=M` per round |
| `AL_GC_GROWTH_ALARM` | Steady-state growth alarm | `on|1|true` (default off): a class growing monotonically across a 10-round window by >= 100 emits a one-shot `[GCGROWTH]` warning |
| `AL_GC_SITES` | Allocation-site tracking | `full` (every allocation)/`sample` (1/N, `AL_GC_SITES_N` default 256)/`off` (production default, zero recording); ALang sites = (codeIndex, pc), resolved to source lines in reports |
| `AL_GC_LEAKCANARY` | Exit census | 17.4.1 |
| `AL_REF_REC` / `AL_REF_BALANCE_REPORT` | Reference accounting | Recording ring + balance report (`AL_REF_BALANCE_COLD=1` includes cold nodes + the full op history) |
| `[GCROUND]`/`[GCSTATS]` under `AL_GC_STATS=1` | Round forensics | The round shape/verdict counters of 17.5.1 |

Guard: `tests/gc/test_gc_module_growth_alarm.al`,
`tests/gc/test_gc_module_alloc_sites.al`.

#### 17.5.3 The RC Bookkeeping Audit

`gc.rcAudit()`'s contract (17.3.4): rc equal to the sum of enumerable strong references means the accounting is balanced. The design is deliberately not completeness: omissions (unaccounted) are signals, not assertions, while `corrupt` (rc below the enumerable expectation) is a hard invariant that must hold in every mode. CI gate: `tests/gc/test_gc_module_rc_audit.al`'s strict round (the rc default round) runs on every commit.

Guard: `tests/gc/test_gc_module_rc_audit.al`.

#### 17.5.4 Symptom Quick Reference

| Symptom | First tool | Reading |
|---|---|---|
| live climbing, GCPAGES flat | `gc.audit` / `gc.rcAudit` | Real object retention: unaccounted samples locate holders |
| live flat, GCPAGES climbing | `[SLABTREND]`/`[GCPAGES]` | Allocator residency (fragmentation/deferred frees), not object leaks |
| Short-process PASS blind spot | mem_suite end-live ceiling | Short-lived runs judge the [GCSTATS] end state (same source as the 17.4.1 fingerprint) |
| full rounds never converge | `[GCROUND]` ambig/kept | Permanent Ambiguous = a leak held by non-enumerable holders (the #281-family signature) |
| Non-zero exit leak report | canary + `AL_GC_SITES=full` | island = cycles; danglingRoots = dangling strong references (with holder lookup) |

(The quick reference is methodology guidance; no mirror assertions.)

## 18. CLI and Execution Modes


The ALang interpreter `al` (`output/bin/al`) supports the following command-line options:

### 18.1 Invocation Syntax

```bash
al [interpreter options] script.al [script options...]
al [interpreter options] --code "code string" [script options...]
al --version
```

The `--` separator divides interpreter options from script options. Everything after it reaches the ALang program through `sys.argv` and `sys.opts` (see §16.14).

With no script positional argument `al` starts the built-in REPL (the bare invocation `python`, `node`, and `lua` share): the interpreter loads the REPL stdlib module from the install tree `bin/../lib/repl/` through the code-string entry and runs the interactive loop. On an interactive terminal (stdin is a tty, non-Windows) the loop enters line-editing mode: the arrow keys walk the input history (a non-empty buffer filters by prefix, a draft buffer is preserved and restored), Left/Right/Home/End/Backspace/Delete edit in place, Ctrl-A/E/B/F/K/U/W/L provide line editing, Ctrl-C aborts the current input (raw mode clears ISIG, so Ctrl-C arrives as a byte), Ctrl-D exits on an empty line, and Tab completes keywords, builtin globals, `/` commands, and names the session has defined (a unique candidate inserts in place, a common prefix extends the word, otherwise candidates list in columns). An unclosed bracket or quote, or a trailing operator, moves the prompt to `...> ` for continuation. A line ending in an odd run of backslashes in plain code context is a shell-style explicit continuation: the REPL deletes the backslash-newline pair and joins the next physical line directly before handing the statement to eval (a stripped line that would otherwise look complete still fetches its continuation). Inside a string or comment the run is literal content, not a request. This is a REPL input-layer convenience; ALang source files have no backslash-continuation syntax. Accepted lines flush to `~/.al_repl_history` (`AL_REPL_HISTORY` redirects it; piped sessions never touch the file) and load back at startup, capped at 1000 entries. Expression results echo through `repr` (strings quoted), `void` stays silent. The REPL is eval-driven: it refuses to start under `--no-eval`, and a gated run (§20) without `--allow-eval` is refused with guidance. One exception keeps the misplaced-script guidance: when the raw last argument is a real `.al` path and no script positional survived (`al --allow-net app.al`, the option value swallowed the script), the interpreter still reports the misplacement instead of silently starting the REPL.

### 18.2 The Full Option Table

| Short | Long | Value | Default | Description |
|--------|--------|------|------|------|
| `-v` | `--verbose` | — | off | equals `-l -p -c` (prints tokens + AST + bytecode) |
| `-s` | `--silent` | — | off | suppresses compile output (the inverse of `-v`) |
| `-l` | `--lex` | — | off | prints the lexer tokens |
| `-p` | `--parse` | — | off | prints the parser AST |
| `-c` | `--compile` | — | off | prints the compiler bytecode |
| `-t` | `--timing` | — | off | prints per-stage timings (lexer/parser/compiler/VM) |
| `-r` | `--run[=disable]` | `=disable`/`=0` | on | interprets the code. `--run=disable` skips execution |
| — | `--interpret` | — | — | an alias of `--run` |
| `-o` | `--output <FILE>` | a file path | — | writes bytecode to a file **[not yet implemented]** |
| — | `--code <CODE>` | a code string | — | executes the code string (a positional argument containing the `.al` substring, which covers `.al`/`.alc`/`.alb` endings, is treated as a script file; otherwise it is treated as a code string) |
| `-b` | `--bytecode-cache[=disable]` | `=disable`/`=0` | on | the module bytecode cache |
| `-f` | `--from-cache` | — | off | runs from an `.alc` cache (no source needed) |
| `-j` | `--jit[=disable]` | `=disable`/`=0` | on | JIT compilation (see §21.6) |
| — | `--jit-dump` | — | off | dumps the JIT-compiled machine code (hex bytes) + IR to stderr |
| `-B` | `--bundle` | — | off | creates a `.alb` bundle directory (automatically disables interpretation) |
| — | `--bundle-output <DIR>` | a directory path | — | the bundle output directory (with `--bundle`) |
| — | `--pack` | — | off | creates a self-extracting single-file executable (automatically disables interpretation, see §18.5) |
| — | `--pack-lib <FILE>` | a file path | — | an extra file copied into the payload root (repeatable, with `--pack`) |
| — | `--pack-dir <DIR>` | a directory path | — | every file below the directory copied into the payload under its path relative to the directory, so subdirectories and same-named files keep their layout (repeatable, with `--pack`; an entry name that is not payload-safe fails the pack) |
| — | `--app-tag <TAG>` | a string | — | the app tag written into the trailer (defaults to the `-o` file name; identifies the app, not a version; `--uninstall` sweeps caches by `<TAG>-*`) |
| — | `--app-version <VER>` | a string | — | the version string written into the trailer, injected into the embedded program at runtime via `AL_APP_VERSION` (<= 16 bytes) |
| — | `--permission` | — | — | enable the capability gate: fs/net/env/spawn default-deny (see §20.2/§20.3) |
| — | `--permission-audit` | — | — | audit mode: record violations as stderr event lines instead of denying (see §20.8) |
| `-A` | `--allow-all` | — | — | grant every capability (escape valve; never overrides deny lists or the `--no-*` unconditional denials) |
| — | `--allow-fs <PATH>` | a path | — | allow filesystem READ+WRITE access under PATH (repeatable; no PATH = the whole fs, written as `--allow-fs=`; a valued flag would consume the following script path as its own argument) |
| — | `--allow-fs-read <PATH>` | a path | — | allow filesystem READ access under PATH (repeatable; `--allow-fs-read=` = whole fs readable) |
| — | `--allow-fs-write <PATH>` | a path | — | allow filesystem WRITE access under PATH (repeatable; `--allow-fs-write=` = whole fs writable) |
| — | `--deny-fs <PATH>` | a path | — | deny filesystem access under PATH, both directions (repeatable; overrides every fs grant and `-A`) |
| — | `--no-fs-read` | — | — | unconditionally forbid every filesystem read (overrides every fs grant and `-A`; effective in ungated runs too) |
| — | `--no-fs-write` | — | — | unconditionally forbid every filesystem write (overrides every fs grant and `-A`; effective in ungated runs too) |
| — | `--allow-net <HOST>` | a host | — | allow CONNECT+LISTEN for HOST, with `.suffix` subdomain matching (repeatable; `--allow-net=` = all) |
| — | `--allow-net-connect <HOST>` | a host | — | allow CONNECT to HOST (repeatable; `--allow-net-connect=` = all) |
| — | `--allow-net-listen <HOST>` | a host | — | allow LISTEN on HOST (repeatable; `--allow-net-listen=` = all) |
| — | `--deny-net <HOST>` | a host | — | deny network access to HOST, both directions (repeatable; overrides every net grant and `-A`) |
| — | `--no-net-connect` | — | — | unconditionally forbid every network connect (overrides every net grant and `-A`; effective in ungated runs too) |
| — | `--no-net-listen` | — | — | unconditionally forbid every network listen (overrides every net grant and `-A`; effective in ungated runs too) |
| — | `--allow-env <VAR>` | a name | — | allow reading+writing environment variable VAR (repeatable; `--allow-env=` = all) |
| — | `--allow-env-read <VAR>` | a name | — | allow reading environment variable VAR (repeatable; `--allow-env-read=` = all reads) |
| — | `--allow-env-write <VAR>` | a name | — | allow writing environment variable VAR (repeatable; `--allow-env-write=` = all writes) |
| — | `--deny-env <VAR>` | a name | — | deny environment variable VAR, both directions (repeatable; overrides every env grant and `-A`) |
| — | `--no-env-read` | — | — | unconditionally forbid every environment read (overrides every env grant and `-A`; effective in ungated runs too) |
| — | `--no-env-write` | — | — | unconditionally forbid every environment write (overrides every env grant and `-A`; effective in ungated runs too) |
| — | `--allow-run` | — | — | allow spawning subprocesses (`os.system/popen/spawn`, `pty.spawn`, `os.kill`) |
| — | `--no-run` | — | — | unconditionally forbid subprocess spawning (overrides `--allow-run` and `-A`) |
| — | `--allow-native <MOD>` | a module | — | allow loading native module MOD (repeatable; `--allow-native=` = all; gated runs allow imports by default, per-function gates apply) |
| — | `--deny-native <MOD>` | a module | — | deny loading native module MOD (repeatable; overrides the whitelist and `-A`) |
| — | `--no-native` | — | — | forbid loading any native module (stdlib natives included) |
| — | `--allow-eval` | — | — | allow `eval`/`exec` in gated mode |
| — | `--no-eval` | — | — | unconditionally forbid dynamic evaluation (`eval`/`exec`/`debug.printExpr`) plus the solo gate (resource gates stay open); overrides `--allow-eval` and `-A` (see §20.4) |
| — | `--allow-signal` | — | — | allow re-arming/waiting on non-protected signals in gated mode (the protected table still refuses; see §20.5) |
| — | `--no-signal` | — | — | unconditionally forbid `signal.enableSignals/waitSignal` (overrides `--allow-signal` and `-A`) |
| — | `--allow-exit-handler` | — | — | allow `registerExitHandler` in gated mode (denied by default under the gate) |
| — | `--no-exit-handler` | — | — | unconditionally forbid `registerExitHandler` (overrides `--allow-exit-handler` and `-A`) |
| — | `--allow-terminal` | — | — | allow terminal raw-mode operations in gated mode (`setRawMode/feedInput/readRaw`) |
| — | `--no-terminal` | — | — | unconditionally forbid terminal raw-mode operations (overrides `--allow-terminal` and `-A`) |
| — | `--allow-gc-collect` | — | — | allow `gc.collect` in gated mode |
| — | `--no-gc-collect` | — | — | unconditionally forbid `gc.collect` (overrides `--allow-gc-collect` and `-A`) |
| — | `--timeout-ms <MS>` | an int | 0 | process-wide wall-clock budget in ms (0 = none); soft semantics by default (see §20.7) |
| — | `--timeout-hard` | — | — | with `--timeout-ms`: when exceeded, the run ends through the watchdog terminal state (dump + abort) instead of a catchable error |
| — | `--stdout-diagnostics` | — | — | transition switch: diagnostics (errors/warnings/uncaught reports) go to stdout; stderr by default (see §8.2.1) |
| — | `--max-heap <BYTES>` | bytes | 0 | GC heap footprint ceiling (soft budget error, delivered once per run; see §20.7.1) |
| — | `--max-output-bytes <BYTES>` | bytes | 0 | fd 1 output-volume ceiling (stderr not counted; see §20.7.1) |
| — | `--max-fs-bytes <BYTES>` | bytes | 0 | per-call fs write-size ceiling (refused before any side effect; see §20.7.1) |
| — | `--max-coroutines <N>` | int | 0 | live-coroutine ceiling (spawn-site error; see §20.7.1) |
| — | `--capability-scan <script>` | file | — | static capability pre-scan: prints a JSON capability manifest, no execution (see §20.10) |
| — | `run [--json] [governance flags] <script> [args...]` | — | — | subcommand: recovery-mode frontend diagnostics (with error codes) + child-interpreter execution; `--json` prints a structured envelope (ok/exitCode/diagnostics/stdout/stderr/durationMs/events; events are parsed from the child's stderr capability-audit lines, see §20.8); without `--json` it relays the run verbatim |
| — | `--install` | — | — | copies this executable into the user's local executable directory under its app tag (see §18.5) |
| — | `--uninstall` | — | — | removes the installed copy by its installed name and cleans the app's extraction cache (config files survive, see §18.5) |
| `-V` | `--version` | — | — | prints version info and exits |

### 18.3 Execution Modes

File mode (the default): `al script.al` executes from an `.al` source file.

Code-string mode: `al --code "1+2"` or `al "1+2"` (auto-detection: a positional argument containing the `.al` substring is a script file path, otherwise a code string; substring matching means `x.cal` would count as a file; mind your naming).

Cache mode: `al -f module.alc` runs from a pre-compiled `.alc` bytecode cache, no source needed.

Bundle mode: `al -B -o bundle script.al` creates a `.alb` bundle directory with the compiled bytecode and dependencies; `al bundle/` runs from the bundle directory.

Pack mode: `al --pack [-o APP] script.al` creates a self-extracting single-file executable (see §18.5).

### 18.4 Passing Script Arguments

Arguments after the `--` separator go to the script, accessed via `sys.argv` (the raw list) and `sys.opts` (the named-options dict):

```bash
al script.al --name Alice --count 3 pos_arg
# sys.argv = ["script.al", "--name", "Alice", "--count", "3", "pos_arg"]
# sys.opts  = {"name": "Alice", "count": "3"}  # pos_arg is not in opts
```
Parsing rules (see §16.14): `--key value` → a string value (only when the next argument does not start with `-`, otherwise it is a boolean flag, e.g. `--key -5` → `{key: true}`); `--key=value` → a string value; `--flag` → `true` (bool); `--` → consumed; single-dash `-x` is not parsed into opts.

A packed app's argument surface (§18.5) bypasses interpreter option parsing: every argument except the reserved actions enters `sys.argv` / `sys.opts` by the rules above; `--` carries no special meaning.

### 18.5 Self-Extracting Single-File Applications

`al --pack` bundles the entry program with its complete runtime closure into a single executable that runs on machines without ALang installed.

Pack commands:

```bash
al --pack -o dist/tide main.al     # outputs dist/tide(.exe); the app tag comes from the -o file name
al --pack main.al                  # defaults to <entry file name minus extension> in the current directory
al --pack --pack-lib data.bin main.al   # extra files copied into the payload root (by file name)
al --pack --pack-dir licenses main.al   # every file below licenses/ copied under its relative path (licenses/<sub>/<file>)
```

Image format: `[interpreter binary][ALPA payload][ALANGSFX trailer]`. The trailer is a fixed 96 bytes carrying the magic, the payload offset/length, the payload SHA-256, and the app tag (<= 16 bytes).

Payload contents (the ALPA format, flat file-name entries):

- The compiled bundle: `main.alc`, each imported module's `.alc` (by module-name hierarchy), and `manifest.alb`;
- External pre-compiled stdlib modules (e.g. `logging.alc`) and their transitive dependencies;
- Native module libraries reachable from the import tree (e.g. `fs.dll`/`libfs.so`);
- The native libraries' non-system dynamic-library dependency closure (collected layer by layer with dumpbin on Windows, otool on macOS, ldd on Linux; system built-ins are not packed, while the VC runtime is).

Running: execute the packed file directly. The packed app keeps only the reserved terminal actions for itself: aside from the three mutually exclusive terminal actions `--install` / `--uninstall` / `--version`, every other argument reaches the embedded program verbatim, in order (into `sys.argv`, with `sys.opts` parsed per §18.4). The interpreter's own options do not exist in packed mode: runtime debugging flags belong to source runs, not shipped artifacts; `--` carries no special meaning and is passed through like any other argument. The artifact never reads `AL_OPTIONS`; the only external control input it honors is the inherited policy channel `AL_INHERITED_OPTIONS` (see §20.12), which can only narrow the policy.

```bash
./tide                             # run the embedded program
./tide one two                     # sys.argv contains ["one", "two"]
./tide --key value ~/dir           # "--key value" parses into sys.opts; positionals pass through
./tide --version                   # prints "<app tag> <version>" and exits
```

Deployment-form declaration (`AL_APP_TAG` / `AL_APP_VERSION` / `AL_APP_DIR`): before running the embedded program, the runner injects the trailer's app tag and app version into `AL_APP_TAG` and `AL_APP_VERSION` respectively (both overriding inherited values), letting the embedded program sense the single-file deployment form and its release version (e.g. showing `--install`/`--uninstall` hints only when packed, or the version in About); it also injects `AL_APP_DIR` = the extraction root, from which the embedded program can read files shipped in the payload (e.g. build info placed via `--pack-lib`). An unpacked interpreter injects none of the three; apps can fall back to displaying their development-form identity. The version string writes into the trailer's formerly reserved region (NUL-padded, <= 16 bytes; old artifacts have it all zeros, parsing as an empty version — compatible both ways). The runner offers no other packed-form query API; deployment-form information travels only through this channel and never enters the language runtime.

The extraction cache: the first run extracts the payload into a content-addressed directory (the app tag + the first 16 hex digits of the payload SHA-256), writing a `.complete` marker when done; later runs validate and reuse it. The cache root:

| Platform | Default cache root |
|------|-----------|
| Windows | `%LOCALAPPDATA%\alang-sfx` |
| macOS | `~/Library/Caches/alang-sfx` |
| Linux | `${XDG_CACHE_HOME:-~/.cache}/alang-sfx` |

The environment variable `AL_SFX_CACHE_DIR` overrides the cache root. A payload validation failure (SHA-256 mismatch, missing marker) re-extracts; the extraction directory rebuilds atomically so a damaged run never leaves a half-built directory. On POSIX a freshly created cache root and extraction directory are owner-private (0700); a cache hit additionally verifies the directory's owner is the current user and that group/other write permission is closed, otherwise it counts as invalid and re-extracts — a directory planted by someone else in a shared cache root is never executed.

Relationship with bundles: `--pack` first builds a bundle directory (same as `-B`), then packs it together with the interpreter and the runtime closure into the payload; running the packed file equals `al bundle/` from the extraction root.

Install and uninstall (the stub lifecycle): the packed single-file program carries three terminal actions, `--install` / `--uninstall` / `--version`, mutually exclusive and not combinable with any other argument; none of them runs the embedded program or builds a bundle.

```bash
./tide --install
./tide --uninstall
```

- `--install` copies the running executable into the user's local executable directory, overwriting an existing copy (idempotent; a repeat install hints "already installed"): `~/.local/bin` on POSIX (created automatically; an error-exit when the host has no `HOME`), `%LOCALAPPDATA%\Programs` on Windows (falling back to `%USERPROFILE%\AppData\Local\Programs`). The installed name = the app tag (`--app-tag`, the version-independent stable command name: upgrading a versioned artifact overwrites the same-named copy and the command never changes with versions; Windows appends `.exe` per platform convention while the command input carries no suffix). Unpacked binaries and old artifacts without a trailer tag fall back to the executable's own file name. PATH is never rewritten automatically: when the directory is not on PATH it only prints a hint and the directory path. A successful install makes this payload the current entry for the tag (see invariant 3 below for the retirement rule).
- `--uninstall` removes the installed copy (resolved the same way as `--install`, so starting from any copy with the same tag — including the downloaded original — locates the same installed copy); when the process is running from that copy (the file is locked on Windows), it prints the exact manual delete command (`del "<path>"`) instead of attempting deletion; POSIX permits deleting a running image (the disk entry disappears while the process keeps its mapping until exit), with an explanatory note in that case. It also cleans every entry of this app under the extraction-cache root (all directories shaped `<app tag>-<hash>`); the cleanup runs only for a packed file (with a valid ALANGSFX trailer), otherwise it only hints. The user config directory (POSIX `~/.config/<app tag>`) is never deleted: after uninstall its path prints for the user to handle. Never-installed and unpacked cases are idempotent and exit 0.

The three usage forms and their storage locations are as follows. A packed program has three usage forms: direct run (self-extracting), `--install`, and `--uninstall`. They act on four non-overlapping storage locations, and their behavior is fully defined by these invariants:

| Storage location | Writer | Notes |
|---|---|---|
| The distributed artifact itself | obtained by the user's download | all three actions only read it |
| The installed copy (`<installed name>` in the user's local executable directory) | only `--install` (an overwriting copy) | only `--uninstall` deletes it |
| The extraction cache `<cache root>/<tag>-<first 16 hex of payload SHA>` | created on demand by the first run of any copy | content-addressed: all copies of one payload (the installed copy + same-version artifacts) share one entry; different versions hold parallel entries |
| The user config directory | the app itself | none of the three actions writes it; only uninstall prints its path |

1. No implicit upgrades: running any artifact directly only creates/reuses its own payload's cache entry and never rewrites the installed copy — the installed copy changes only with an explicit `--install` (last-install-wins; downgrading by reinstalling is allowed).
2. Version coexistence: cache entries of different versions coexist naturally via payload content addressing, never overwriting each other; concurrent first runs are safe via the extraction directory's atomic rebuild and the `.complete` marker.
3. Installing promotes this app's cache entry: after a successful `--install`, cache entries of other payloads with the same tag are removed (cache entries are regenerable; retained old artifacts re-extract on demand when reused), so after an upgrade the cache root holds exactly one entry for this app; other tags' entries are untouched.
4. Uninstalling sweeps all of the app's cache entries: `--uninstall` deletes the installed copy and sweeps all of this tag's cache entries (the current version included); the config directory is never deleted.
5. App isolation: apps with different tags (installed names, cache prefixes, config directories) are fully independent.

Historical constraint: tag-less old artifacts shared the `app` prefix in cache naming and uninstall sweeps (`SanitizeAppTag`'s default for an empty tag), so two different tag-less old artifacts shared that prefix; the current pack flow enforces `--app-tag`, so the constraint affects only historical artifacts.

---

### 18.6 Shebang

An `.al` file may start with `#!al` as its shebang marker. The lexer treats any `#`-starting line as a comment, so the shebang line is skipped whole:

```al
#!al
# ALang script
<: "hello world\n"
```

Rules:
- The lexer has no `#!al` special case and no first-line detection — any `#`-starting line is a comment; `#!al` is therefore not "recognized only on line 1": a `#!/usr/bin/env al` first line is likewise skipped whole as a comment and the script runs normally (the direct-execution limit on Unix comes from the kernel exec's shebang parsing, not the lexer)
- `#!al` is not required — omitting it changes nothing
- On Unix, `chmod +x script.al` enables direct `./script.al` execution (with `al` configured as the associated interpreter)

## 19. Environment Variables

The ALang runtime controls much of its behavior through environment variables. All are optional; when unset, defaults apply.

Default rule for the forensics switches: the memory-forensics/crash-attribution switches (`AL_MEM_DEBUG` family, `AL_SLAB_TRAP`, `AL_DEAD_REF`, `AL_FRAME_REC`, `AL_OVERUNREF_TRACE`, `AL_SWEEPLIVE_SCAN`, etc.) default by build type. ASan builds enable them all (this is the forensics build shipped downstream; crash sites carry the full native stack and attribution chain). Debug builds enable the cheap capture layers (`AL_SLAB_TRAP` defaults off because of the mprotect cost). Release builds disable them all. An explicit `1`/`0` always overrides the build-type default.

### 19.1 Module and Library Paths

| Variable | Default | Description |
|----------|--------|------|
| `AL_MODULE_PATH` | unset | extra module search directories, inserted into the search path (after the entry directory, before the binary-relative `../lib/`). A list: `:`-separated on POSIX, `;`-separated on Windows; empty entries are skipped; searched in order, the first match wins. See §13.1.13. |
| `AL_SFX_CACHE_DIR` | unset | overrides the self-extracting single-file app's (§18.5) payload cache root (the platform cache directory by default). Owner/permission validation and invalidation rules in §18.5. |
| `AL_KERNEL_LIB_PATH` | unset | the kernel-library search path (comma-separated) for tensor graph execution. Only with a `RUN_TENSOR` build. |
| `AL_KERNEL_LIB_NAME` | `"Mindspore"` | the kernel-library name for tensor graph execution (looked up in `KernelLibRegistry`). Only with a `RUN_TENSOR` build. |
| `AL_GRAPH_THREAD_POOL_SIZE` | `1` | the thread-pool size for tensor graph execution. Only with a `RUN_TENSOR` build. |

### 19.2 GC Modes and Tuning

The reclamation mode switch `AL_GC_MODE` (replaces and removes the old `AL_GC_CYCLE`/`AL_GC_FULL`/`AL_GC_RC_ONLY` switches with no compatibility aliases; read once at process start, immutable afterwards):

| Value | Semantics |
|----|------|
| `rc` (default) / `0` | **Pure reference counting**. Candidate capture and both collectors are off; every reclamation round degrades to the drain-only body (newborn prune + allocator drains). RC is the reclamation main path, and the newborn network (birth pin + prune) keeps covering abandoned half-built temporaries. A refcount>0 cyclic island is retained until process exit; the `AL_GC_STATS` `report`/`preserve`/`strict` tokens surface it rather than reclaim it. |
| `cycle` / `1` | **The candidate-based cycle collector** (production opt-in, see §21.5): RC stays the reclamation main path and the collector only runs trial deletion over the candidate subgraph, reclaiming refcount>0 cyclic islands only. |
| `full` / `2` | **The full mark-sweep forensics mode** (see §21.5): global root marking + whole-heap sweep. The mem_suite leak verdicts always use it — everything reachable from the roots survives and the rest is reclaimed, so the RSS-slope/live-set verdicts measure true application retention. |

An invalid value (anything but the literals above) fails fast at startup (`alang: AL_GC_MODE='...' is not one of rc|cycle|full`); a silently mis-selected collector invalidates every memory verdict the session produces.

The GC diagnostics switch `AL_GC_STATS` (a comma-separated token domain, one token per diagnostics surface; replaces the old `AL_GC_FANOUT_DEBUG`/`AL_GC_CENSUS_DEBUG`/`AL_GC_SWEEP_DEBUG` variables and the `AL_GC_CENSUS=0` escape hatch; unknown tokens and mutually exclusive token pairs fail fast at startup):

| Token | Semantics |
|------|------|
| `1` | per-round stderr stats sampling: `[GCSTATS] live=... obj=... list=... dict=... str=... frame=...` (live object counts by type), `[GCPAGES]` (the slab allocator's page counts per bucket) and `[GCROUND]` (round shape and timing/verdict counters). Purpose: distinguishing "GC works but heap residency climbs" (live flat while GCPAGES grows monotonically = an allocator residency problem) from a genuine leak (live growing in step). See `GcCollector::EmitStatsTrace`, `tests/gc/mem_suite/`. |
| `report` | island report: every found (unreclaimed) cyclic island appends one report line to a file in the **dump directory** (the `AL_CRASH_DUMP_DIR` channel, `alang_gc_islands.log`, append-only) with member count/verdict/safety-drop counters/type histogram/module-namespace names. **Never stderr**: in pty-hosted apps stderr is the terminal (the standing `AL_OVERUNREF_TRACE` lesson). |
| `preserve` | report + **keep the island** (drop the reclamation verdict): for heap-inspection sessions that examine the cyclic islands while the process is alive. |
| `strict` | report + a full forensic dump + **abort** (exit code 134): the dev/CI leak gate — a found island is a failure. Mutually exclusive with `preserve`; setting both fails at startup. |
| `fanout` | the `[GCFANOUT]` breadcrumb: when a trial-deletion walk is truncated by the visited budget, one line names the node type and scale, attributing the huge-fanout container. |
| `census` | the `[CENSUSDBG]` per-round root-census histogram: expands the root-named candidate set by type/math-dead count, locating the inflated set of GC roots. |
| `sweep` | the data-release pipeline census (deferred pin drain queue/ticket outcomes) and the forensic sweep's per-branch walk census. |
| `nocensus` | disables the root-anchor census override (pure rc-arithmetic verdicts); it is the A/B comparison point for census-verdict investigations. |
| `ins-check` | **creation-site cycle check (dev)**: at every container put/add/insert and object attr store, run a budgeted DFS (10k nodes) from the new value looking for the receiving host — a hit raises a **catchable** `RuntimeError` at the storing site (the ALang stack names the cause). Graphs beyond the budget stay silent (under-reporting is safe: a missed cycle still surfaces through the `report`/`strict` island diagnostics). |

GC tuning (parameterized options, kept as standalone variables):

| Variable | Default | Description |
|----------|--------|------|
| `AL_GC_THRESHOLD` | unset | when set, switches GC to **fixed-threshold mode** (adaptive growth disabled). The fixed threshold defaults to 100000. |
| `AL_GC_GROWTH` | unset | the adaptive mode's GC growth factor (a double, default 2.0). Overrides the factor without disabling adaptive mode. |
| `AL_GC_MAX_THRESHOLD` | unset (default 4000000) | the adaptive mode's per-round allocation-budget cap: the `gcThreshold_ = liveCount × growthFactor_` value is clamped to this cap, preventing large-live-set workloads (burst allocation/large-buffer rebuilds) from pushing the heap into multiple GB and timing out single sweeps. Fixed-threshold mode (`AL_GC_THRESHOLD`) is unaffected. See `GcCollector::InitThreshold`. |
| `AL_GC_ALLOC_TRACE_MS` | unset | in ASan builds, prints `ALLOC_TRACE <ms> <bytes>` lines to stderr at a millisecond interval, exposing the GC heap's byte footprint (the slope is the leak signal). Ineffective in non-ASan builds. Diagnostic use. See `lang/c/vm/gc.cc`, `tests/gc/mem_suite/`. |
| `AL_GC_FAULTINJ_PHANTOM_EDGES` | unset | **test fault-injection seam**: inflates internalIn by one for every root-named visited candidate (the measured "phantom internal edge exactly cancels the external anchor unit" defect shape), driving the root-census override path. Combined with `nocensus` it forms the census on/off × fault-injection A/B matrix (consumed by `tests/gc/test_gc_root_anchor_census.al`). |
| `AL_GC_LEAKCANARY` | unset (off) | Exit leak census gate (§17.4): the normal completion path classifies the residual heap into `<dump dir>/alang_gc_leakcanary.log`; `0`/empty = off. Embedder API: `VM::SetGcLeakCanary`/`SetGcLeakCanaryReportPath` (§21). |
| `AL_GC_WATCH` | unset | Per-round class delta sampling (§17.5.2): comma-separated class names, printing non-zero `[GCWATCH] class=X delta=+N live=M` per round. |
| `AL_GC_GROWTH_ALARM` | unset (off) | Steady-state growth alarm (§17.5.2): `on`/`1`/`true` turns it on — a class growing monotonically across a 10-round window by >= 100 emits a one-shot `[GCGROWTH]` warning. |
| `AL_GC_SITES` | unset (off) | Allocation-site tracking tiers (§17.5.2): `full`/`sample` (1/N, `AL_GC_SITES_N` default 256)/`off`. Leak report samples carry creation sites (source lines). |

Embedded-host forensics switches:

| Variable | Default | Description |
|----------|--------|------|
| `AL_CRASH_FORENSICS` | unset | `1` installs compact SIGSEGV/SIGBUS/SIGABRT handlers at the start of VM destruction (fault address + an FP-chain native stack, written to stderr on an async-signal-safe path). The CLI already installs full handlers from main(); this serves apy/host-process troubleshooting. See `InstallEmbeddedForensics`. |

### 19.3 Debugging and Diagnostics

| Variable | Default | Description |
|----------|--------|------|
| `AL_GRAPH_DUMMY_RUN` | unset | `"on"` enables dummy-run mode (graph mode skips actual execution, recording structure only). Hidden/debug use only. |
| `AL_HTTP_LOG` | unset | controls the http module's transport-layer logging. An integer log level: `0`=VERBOSE, `1`=DEBUG, `2`=INFO, `3`=WARN, `4`=ERROR, `5`=FATAL (parsed via `atoi`). When set, the http module's transport-layer logging enables and writes `libhttp.YYYYMMDD.log` into the current working directory; unset or empty disables it fully. Effective only in builds with the transport-layer log enabled (the build script's `-L` switch, ON by default). |
| `AL_CRASH_DUMP_DIR` | unset | the forensic dump directory (a cross-platform contract): crash dumps (POSIX `al_crash_<timestamp>_<pid>.log` text forensics; Windows minidumps `al_crash_<timestamp>_<pid>.dmp`), watchdog dumps and the GC island report (`alang_gc_islands.log` from `AL_GC_STATS=report`) all land here. When unset, POSIX uses `<TMPDIR\|/tmp>/alang_crash` and the Windows crash minidump falls to the current working directory. See `lang/c/vm/crash_dump.h` (`ResolveDumpDir`) and the SEH crash path in `lang/cli/main.cc`. |
| `AL_VM_INST_COUNT` | unset | when set (any non-empty value) with the `DEBUG_VM_TRACE` compile flag enabled, counts each instruction's dispatches and prints `AL_INSTS <opcode> <count>` to stderr at exit. Debug builds only. |
| `AL_VM_WATCHDOG` | unset | the watchdog hang-detection switch: unset or `on`/`1` = on (the default), running all three hang detections; `off`/`0` = hang detection off. `AL_VM_WATCHDOG` does not affect SysMon's scheduling observations (preemption/reclaim/GC nudges). See §19.3.1. |
| `AL_VM_WATCHDOG_TIMEOUT` | `30` | the watchdog timeout threshold, in **seconds**. `0` falls back to the default 30. See §19.3.1. |
| `AL_CO_STATE_TRACE` | unset | coroutine state-machine transition tracing (any non-empty value): each successful state CAS transition prints `[COROTRACE] trans hf=... id=... N->M`, and forced state writes print `[COROTRACE] force ... ->M`. A finer view inside the state machine of `AL_CO_TRACE` (lifecycle events), for hunting lost wakeups/duplicate wakeups/parking-transition bugs. See `lang/c/vm/vm.h` (`TryTransition`/`ForceState`). |
| `AL_FRAME_TRACE` | unset | HeapFrame leak diagnostics (any non-empty value): every 5000th frame construction prints the cumulative create/destroy delta to stderr. A monotonically growing frame count with a positive delta is a leak signal. See `lang/c/vm/vm.cc`. |
| `AL_UV_DEBUG` | unset | compiler upvalue-capture debugging (any non-empty value): the assignment statement's upvalue-ownership analysis prints `[UVDBG] assign-target <name> in code=<code object>` lines to stderr. Compiler diagnostics. See `lang/c/compiler/compiler.cc`. |
| `AL_DEPTH_TRACE` | unset | the coroutine park/resume frame-depth invariant trace (any non-empty value): at the stack-swap resume point it inspects frames above the resume depth — residual live slots/live variables mean "the swap skipped a frame still holding references", printing the scene (a guard against resume-time reuse-Clear wrongly freeing a live caller's operands). See `lang/c/vm/core/coro/slice.cc`. |
| `AL_CRASH_DUMP_SELFTEST` | unset | `1` runs the crash-dump pipeline self-test at CLI startup (`RunCrashDumpSelfTest`, POSIX-only): verifying the signal handlers, dump-file creation, and the fault-address forensics chain end to end. For CI/pre-release verification. See `lang/cli/main.cc`. |
| `AL_VM_STRAGGLER_SIM_MS` | unset | a **test fault injector**: when set to a positive number of milliseconds, the first worker reaching a GC barrier deliberately stalls that long (the bare-sleep variant, `MaybeSimulateBarrierStraggler`); it drives the guard case asserting that watchdog dumps under barrier-straggler hangs name the barrier shape and carry every worker's native stack. It costs nothing when unset. See `lang/c/vm/core/mn/scheduler.cc`. |
| `AL_VM_STRAGGLER_SIM_WAIT` | unset | the same stall via the **real native-wait-point protocol** (`BeginNativeWait` → sleep → `EndNativeWait`): the worker registers as quiescent, GC rounds during the stall complete normally, and the process survives; it is the wait-point primitive's liveness guard (the counterpart assertion to the bare-sleep variant's "must abort"). It requires `AL_VM_STRAGGLER_SIM_MS` set as well. |
| `AL_VM_MAIN_STALL_SIM_MS` | unset | a **test fault injector** (main-executor variant): when set to a positive number of milliseconds, the coordinator's coroutine-loop thread stalls that long at the loop top (one-shot, `MaybeSimulateMainThreadStall`) - the shape a blocking native module call produces on the VM thread (heartbeat frozen mid-slice, preemption unable to reach it). With a short watchdog budget, the guard case asserts that the wait-point form (`AL_VM_MAIN_STALL_SIM_WAIT=1`) holds the heartbeat-stall escalation, the process survives, and a residence notice is logged. It costs nothing when unset. See `lang/c/vm/core/mn/scheduler.cc`, `lang/c/vm/core/coro/drive.cc`. |
| `AL_VM_MAIN_STALL_SIM_WAIT` | unset | the same stall via the **real native-wait-point protocol** (`BeginNativeWait` → sleep → `EndNativeWait`): the main executor registers as quiescent, the GC quorum counts it as arrived. It requires `AL_VM_MAIN_STALL_SIM_MS` set as well. |

#### 19.3.2 Slab Allocator Diagnostics (`AL_SLAB_*`)

The GC heap's slab allocator requests 64KB pages wholesale and carves them into fixed-size slots, with no quarantine between slots in a page: intra-heap overflows (adjacent-object overflows, stale writes to freed slots) are invisible to ASan and surface only much later as a wild-pointer dereference while walking the freelist (`Refill`/`ReturnSurplus`), by which time the original writer's evidence is gone. This section's switches surface such corruption at diagnosis time.

| Variable | Default | Description |
|----------|--------|------|
| `AL_SLAB_VERIFY` | unset (all off) | tiered shared-freelist integrity walking. **Unset = all off (the production default; the walk once cost gc_pause +8ms per round)**: no walking at all. `1` = bucket-membership validation on Free only (catching external pointers/wrong-bucket-size Frees, printing `[SLABBAD]`); `2` = Free validation + a whole-chain walk of each bucket's shared freelist per GC round (nodes must lie within the bucket's pages and the chain must not exceed the bucket capacity; on failure it prints `[SLABCHAIN] ...` and deliberately errors) + a per-thread private-cache walk (`[SLABCACHE]`); `0` = all off. Escalate `1` → `2` during forensics sessions. |
| `AL_SLAB_DEPTH` | unset | any non-empty value extends each bucket's `[GCPAGES]` with `(f=<shared freelist depth>,c=<the current thread's private cache length>)`. Purpose: locating the "live flat but pages growing" residency problem — a deep f with still-growing pages = refill supply falling behind, continuously carving; a high c = slots stranded in some thread's private cache; both low with pages growing = slots genuinely lost (the chain was corrupted). See `SlabAllocator::DumpBucketPages`. |
| `AL_SLAB_POISON` | **on** | **the shared-freelist canary (on by default)**. The two paths that move a slot into the shared freelist (private-cache overflow return, new-page carve) paint bytes `[8..64)` with the canary value `0x5AFEC0DEBAADF00D` (`[0..8)` is always the list pointer and stays unpainted); leaving the shared freelist (`Refill`'s batch take) verifies qword by qword. If code still holds a freed object and writes to it (a use-after-free-class defect), that write landing on a resident shared-freelist slot is caught **at the next allocation moment**: printing `[SLABCANARY]`, the slot address, the bucket number, and 7 qwords of surviving bytes — the residue directly characterizes the writer's shape (a NaN-boxed Slot tag / a `CodeType` enum value / a raw pointer) — then deliberately errors with a stack dump. `AL_SLAB_POISON=0` disables it (e.g. when a benchmark needs an absolutely clean path). |

| `AL_SLAB_TRAP` | by build type (ASan builds default on; Debug/release default off) | `1` (or the ASan default) enables mprotect trap pages: a slab page whose slots have all entered the shared freelist/quarantine becomes read-only wholesale, and any touch of a trapped slot (including uninstrumented raw reads/writes) SIGSEGVs on the spot at the **toucher's site** (the use-after-free writer/referrer's native stack comes straight out). Trap mode additionally disables thread-cache distribution (Refill no longer splices; thread caches stay empty) and runs VerifyPtr at every Free; each GC round returns the previous round's trap pages via `ReleaseTrappedPages`, bounding residency. The Debug default is off because per-page mprotect protection costs about 3.5x wall clock / 2x sys under churn, while the per-slot `AL_DEAD_REF` canary layer already covers ref/unref-site attribution. POSIX-only (a Windows no-op). See `SlabAllocator::TrapOn`, `tests/gc/test_gc_slab_trap_churn.al`. |
| `AL_SLAB_TRAP_ROUNDS` | `1` (clamped 1..64) | how many GC rounds a trap page stays read-only: the default 1 returns the previous round's trap pages at each GC round; raising it keeps recently freed slots trapped across N rounds — a late writer (a polluter touching tens of milliseconds after free) also detonates in its own context. The memory bound = N rounds of frees. Relevant only while `AL_SLAB_TRAP` is active. |

Implementation and cost notes:

- The walking and canary switches above all live on cold paths only (the trap-page switch likewise — see its row; also a cold path plus one mprotect round trip per round): `AL_SLAB_VERIFY=1` adds only a bucket-membership check at Free; `=2` walks each bucket's chain once per GC round after sweeping; `AL_SLAB_POISON`'s painting happens on overflow-return/new-page carve (at most one batch paint per <=128 frees) and validation on refill batches (once per <=64 allocations). The alloc/free hot paths gain nothing.
- The canary has no false-positive path: slots on the shared freelist have no legitimate writer (only the list pointer `[0..8)` is modified, under the page mutex); once a slot is delivered as an object, the constructor overwrites `[0..object size)`; trailing canary bytes beyond the object size (e.g. `[112..128)` of a 128B slot holding a 112B object) re-paint when the slot re-enters the shared freelist, never surviving across validations.
- Troubleshooting order: the default configuration already runs both guardrails (`AL_SLAB_POISON`'s canary catches `[8..64)` stale writes with a writer fingerprint + the shared-freelist chain walk catching `next`-pointer corruption and rings/duplicate Frees) → to attribute a suspect Free on the spot add `AL_SLAB_VERIFY=1` → for benchmarks needing an absolutely clean path use `AL_SLAB_VERIFY=0` (walking only) or additionally `AL_SLAB_POISON=0`.

#### 19.3.3 Memory Forensics and Reference Accounting (`AL_MEM_DEBUG` family)

| Variable | Default | Description |
|----------|--------|------|
| `AL_MEM_DEBUG` | by build type (on for ASan/Debug, off for release) | the memory-forensics master switch: the total gate over the ref record ring (REFREC), slab poison/canary, per-node reference accounting records, dead-object probes, and all other probe surfaces. An explicit `1`/`0` overrides the build default (a release binary can run the full probe set for downstream; an ASan binary can also run stripped). When off, the hot path keeps only one predictable branch. The `AL_SLAB_*`/`AL_REF_*` switches refine within it. See `lang/c/vm/memdbg.h` (`MemDebugOn`). |
| `AL_REF_REC` | on by default when the forensics layer is on | the per-reference history ring (REFREC): per-operation `GcRef`/`GcUnref` records (the caller's RA(0..2), the slot address, the post-op rc) — the data source for dead-object bust replay and the over-release attribution behind the `#190` family. `0` disables (an escape hatch on Linux release when the RA frame-chain walk conflicts with LTO's frame-pointer omission — see the reference-accounting ticket). |
| `AL_REF_BALANCE_REPORT` | unset | prints a per-node reference balance record at the end of the VM Run: the hot nodes (>= 100 operations) with ref/unref count divergence and their last ref/unref caller pairs; this is the deterministic invariant of the "lost one +1" family. See `tests/gc/test_gc_refbalance_churn.al` (a self-spawning subprocess asserting zero imbalance lines). |
| `AL_DEAD_REF` | by build type (on for ASan/Debug, off for release) | the dead-object canary guard layer: each slab Free paints a canary at slot `[8..16)`, and the dead-object probes in `GcRef`/`GcUnref`/`FreeObject` attribute on a canary hit on the spot — **a ref-side hit throws a catchable `RuntimeError` by default** (an application-level data race presents as a language-level exception; the process does not crash); **an unref-side hit never throws** (throwing from destruction context is undefined) — the decrement is withheld, the object leaks phantom count units (bounded, harmless), and stderr carries a bounded diagnostic; `AL_DEAD_REF_ACTION=abort` restores the "dump then `_Exit(139)`" behavior. Combined with free-site ring replay for releaser attribution. Per-slot granularity, complementing `AL_SLAB_TRAP`'s page granularity (trapping is unavailable while a page still holds live slots). The hot path is a bucket-range check + a direct read (slab pages are never unmapped, avoiding per-access syscalls). |
| `AL_DEAD_REF_ACTION` | `"throw"` | the dead-object hit action: `"throw"` (the default) = a ref-side hit throws `RuntimeError` (the message includes the object address and a "unsynchronized concurrent access" hint) and the unref side skips the decrement; `"abort"` = a hit dumps full forensics and `_Exit(139)` (the old behavior, for forensics sessions needing a core). The first hit emits the full dump; repeats print one line (flood control). `AL_SLAB_TRAP`'s mprotect trapping does not apply to this switch — a raw-write trap is a SIGSEGV and cannot become an exception. |
| `AL_FRAME_REC` | by build type (on for ASan/Debug, off for release) | the instruction flight recorder: each slice claim records (code, pc) while executing, so a dead-object bust dump can name the exact instruction site (frame records refresh at the claim point — "at claim time" semantics). |
| `AL_REFNODE_TRACE` | unset | per-reference-operation tracing (the value is a **class-name substring** filter): for nodes whose class name contains the substring, every ref/unref prints a `[REFNODE]` line (the operation, the prior rc, the RA(0..2) caller chain, mirror-relative addresses). The per-site histogram source for reference-balance audits — which copy site lacks a paired destructor site is immediately visible. |
| `AL_OVERUNREF_TRACE` | unset | over-release stderr tracing (env-explicit; **not on by default with the forensics layer**; the printing lands on stderr, which in a pty host application is the terminal screen, polluting rendered frames and breaking e2e assertions): the reference record's first over-release per entry prints `[OVERUNREF]` (with a native stack); an honest imbalance signal from the rc<=0 guard prints `[OVERUNREF-REAL]`. Printing caps globally at 64 each (under churn, record entries recycle by address, so the per-entry gate is not a total bound); the counters and first-offending caller chains are captured unconditionally into bust-dump replay, and printing itself adds no attribution power. |
| `AL_SWEEPLIVE_ECHO` | unset (default 0 = silent) | the per-round echo cap for sweep-live releases (objects swept while unmarked with rc>0). The in-ring records and dead-object bust replay are always on; echoing defaults off (under churn, rc>0 grace objects once flooded stderr). Raise it per capture session. |
| `AL_SWEEPLIVE_SCAN` | by build type (on for ASan/Debug, off for release) | holder-island scanning: the first few sweep-live victims each round trigger `VM::SweepLiveScanIsland`, a whole-heap holder walk identifying the exact untracked field or C++-side holder keeping the "dead" object alive (the adjudicating evidence for a mark gap vs a reference-accounting imbalance). 8 per round max. |
| `AL_MARK_VERIFY` | unset | mark-phase validation: at push it verifies the pushed object carries a registration stamp (a bare container buffer/freed slot pushed busts on the spot) + at pop it detects stale references (`CheckMarkedObjectAlive`). The trail ring and the active flag exist unconditionally (feeding the fatal-signal forensics path); this switch controls only the per-point validation. The test suite's GC Stress rounds add it by default (`tests/run.sh`). |
| `AL_RC_FREE_HELD` | unset | the rc-release holder probe: `FreeObject` runs `VM::ScanExecFramesForPtr` on the dying object (budgeted from sweep, never burdening the churn hot path); a hit names the exact frame and slot still referencing it when the rc path declared it dead (the holder half of use-after-free attribution). |
| `AL_WEAK_PROBE` | unset | the weak-registry holder probe: `FreeObject` runs `VM::ScanWeakRegistriesForPtr` on the dying object (a per-registry try_lock, never self-locking with prune/detach); every C++ registry holding GC objects by raw pointer (the stdout/stdin park tables, scheduler queues, native-module caches, native-holder handoff registries, etc.) is checked at the rc-death moment, and a hit names the exact holder invisible to the mark roots but still holding on the C++ side. |
| `AL_CONST_AUDIT` | unset | the constant-pointer audit registry: every pointer installed by `StabilizeConstants` registers, and `InstLoadConst`'s bare-fallback path checks membership — a pointer bypassing the VM's stabilization (a Code copied from a dying constant pool) busts as a code/offset identity rather than a raw ASan strlen abort. |
| `AL_DUMP_CODE` | unset | a bytecode dump (once per process): every Code's instruction array prints to stderr as (pc, mnemonic, offset). Cross-referenced with the `AL_FRAME_REC` dump to map a stale resume pc back to the exact instruction. |

#### 19.3.1 The SysMon Service Thread and the Watchdog Hang Detection (`AL_VM_WATCHDOG`)

Each VM starts a resident service thread (SysMon, `lang/c/vm/sysmon.cc`) polling the execution threads every 500us, carrying two duties: scheduling-fairness observation and watchdog hang detection.

**Duty 1: scheduling-fairness observation (always running)**

| Duty | Trigger | Action |
|------|----------|------|
| Directed preemption (async preempt) | an execution thread's coroutine slice surviving past `AL_CO_PREEMPT_MS` (default 2ms; `AL_CO_SCHED_STRESS=on` lowers it to 100us as a preemption-storm amplifier) | sends `SIGURG` to that thread; the slice ends at the next tick checkpoint (every 64 instructions / JIT back-edge). Short slices get zero signals; long native calls receive signals continuously but are **never interrupted** (defer-to-completion) |
| Queue reclaim (retake) | an execution thread's dispatch progress frozen past `AL_CO_RETAKE_MS` (default 100ms) — a slice alive but stuck in one long native call | moves that thread's local ready queue to the global queue so the stranded coroutines stay schedulable by other threads |
| GC nudge | a GC safepoint request unmet by any thread for 5ms | triggers a preemption broadcast, bounding GC latency (after slices lost their instruction caps, safepoint arrival is backstopped by this mechanism) |

`AL_CO_PREEMPT_MS=0` disables the whole observation loop (a debugging escape hatch). The three thresholds' env docs are in §19.7.

The Windows platform difference (no signal preemption): directed preemption relies on POSIX signals (`SIGURG`), unsupported on Windows. There SysMon runs only queue reclaim and the GC nudge, and force-ending a timed-out slice is unavailable; slices can only end at their cooperative yield points (the wall-clock slice-budget check, blocking-I/O entry, `yield`). So the longest occupancy of one uncooperative pure-compute slice on Windows equals its time-slice budget (2ms wall clock, §14.3) rather than being signal-truncated, and the same batch's other coroutines see coarser granularity. The semantic contract (results, exceptions, cancellation, timeouts, §14.14) is unaffected; the difference is only in the granularity of scheduling fairness. The watchdog's detections behave identically on Windows (dump then `abort()`, producing a WER crash dump); the difference is only in the heartbeat-stall escalation path: Windows has no `SIGURG`, so a detected stall dumps and aborts directly, while POSIX first tries up to 4 rounds of async preemption.

**Duty 2: watchdog hang detection (`AL_VM_WATCHDOG`)**

The watchdog monitors three hang shapes (on the same service thread, on a 500ms real-time cadence):

- The stale-timer detection: a registered one-shot timer overdue past `AL_VM_WATCHDOG_TIMEOUT` without firing. Covers the "the whole coroutine froze" hang class: a lost one-shot wakeup, a wedged event loop.
- The quiescent-blocking-pump detection: the VM thread entered a blocking event pump with neither runnable coroutines nor any registered wakeup at the pump entry (watchers/timers/pending posts — the VM's own parallel-kick polling timer assembles after and does not count), sustained past `AL_VM_WATCHDOG_TIMEOUT`. Covers the "a due timer fired and was destroyed but the wakeup was lost" shape. The heartbeat keeps refreshing on the kick timer's period and the event loop has no stale entry, blinding the previous detection; the detection also covers application-level deadlocks (e.g. a channel receive with no sender). The detection keys on coroutine zero-progress duration; a wait with timers/waiters already assembled at the pump entry (e.g. `time.sleep`'s wakeup timer, an interactive stdin watcher) is not quiescent — a bounded wait is driven by its own wakeup source. Thread-pool waits (`os.system`/`os.sleep`/`os.popen`/async fs reads/long `time.sleep` etc., the `BlockingWorkQueue` shape) declare their external driver via a completion probe: as long as a task is in flight, `CoroCompletionHub` keeps a 500ms self-renewing one-shot probe timer on the event loop, keeping the pump entry non-quiescent; after the last task completes the probe chain stops renewing, with no leak.
- The heartbeat-stall detection: the VM thread's heartbeat stale past its timeout (`RunCoroUntilDone` no longer iterating). It catches wedges with no pending timers; it is skipped while the VM thread resides in a blocking pump — an armed watcher (an interactive stdin wait) may legitimately exceed any timeout, and pump-resident hangs are the quiescent-pump detection's job. It also holds while the VM thread carries a **registered native wait point** (a blocking call bracketed by `BeginNativeWait`/`EndNativeWait` - the wait-point protocol guarantees the thread is quiescent and mutates no heap, and the GC quorum counts it as arrived): blocking calls may legitimately outlive the base budget (a modal dialog, a query wait, a slow device), and escalating against a registered wait has no recovery path - it only kills healthy applications. While held, a residence notice lands in the log every 30s ("heartbeat-stall escalation held"), spoken only on checks where the heartbeat is actually stale - the pixel mediums' idle pump park keeps the wait depth above zero around most checks, and a healthy idle app stays silent - keeping a wedged filler (a native call that never returns) visible; `kill -USR2` still dumps on demand. On POSIX the remaining shapes first fire up to 4 rounds of async preemption (`SIGURG`; a running slice ends at its next tick checkpoint) before escalating to a dump-and-abort. Only a stall unresolvable by multiple preemption rounds (an uninterruptible native call or a genuinely lost one) aborts; Windows, without signal preemption, dumps and aborts directly.

All three detections are on by default (`AL_VM_WATCHDOG=on`/`1` equals unset); `off`/`0` disables them all. The 500ms detection cadence measures real time, not poll-round counts. Windows' default scheduler timer granularity (~15.6ms) inflates the 500us polling wait to ~15.6ms, and counting rounds would drift the cadence to ~15.6s, making an `AL_VM_WATCHDOG_TIMEOUT` smaller than that ineffective.

Historically the watchdog was a separate optional thread (off by default) with heartbeat-stall detection opted in via `AL_VM_WATCHDOG=on`; in the current model the SysMon thread always starts with the VM (scheduling observation is not disableable) and `AL_VM_WATCHDOG` only gates hang detection.

Behavior on trigger:

1. Writes a full diagnostic dump to `al_watchdog_dump.log` in the current working directory
2. Prints a summary to stderr (the hang duration, the dump path, a core-dump hint)
3. Prints the full dump content to stderr
4. Calls `abort()` (POSIX generates a core dump; Windows generates a WER crash dump)

Dump contents:

The dump file `al_watchdog_dump.log` contains:

```
=== ALang Watchdog: Hang Detected ===
No VM progress for 1 seconds (last heartbeat: 2354592 ms, now: 2355666 ms)

=== Coroutine State ===
  Coroutines in readyQueue_: 1

Coroutine #0: 0x...
  State: WAITING  retryPc: 0  coroNativeContext: 0x... (blocked in native module)
  Call stack (1 frames):
    [0] main  /path/program.al  pc=4  line=7

=== Event Loop State ===
  Watchers: 0
  Timers: 1
  Posted callbacks pending: 0

=== VM Thread Native Stack ===
  #0  NtWaitForSingleObject+0x14  [0x7ffb3fe20404]      <- Windows
  #1  ...
  (POSIX: backtrace_symbols output, including RunEventLoop -> kevent/epoll_wait)

Aborting. Set AL_VM_WATCHDOG=off to disable.
```

| Section | Content |
|------|------|
| **Coroutine State** | every coroutine in `readyQueue_` with its state (READY/RUNNING/WAITING/SUSPENDED/DONE), `retryPc`, the full call stack (function names, source files, PC, line numbers), and `coroNativeContext` (non-empty = blocked in a native module) |
| **Stdin-Blocked Coroutines** | the coroutines blocked reading stdin |
| **Event Loop State** | the event loop's watcher count and fd/events, the timer count, the pending posted-callback count (sustained growth means background I/O completion callbacks cannot be scheduled) |
| **VM Thread Native Stack** | the VM thread's C++ native call stack. POSIX captures it via `pthread_kill(SIGUSR1)` + `backtrace()`; Windows via `SuspendThread` + `StackWalk64` + `SymFromAddr`. It shows the exact stuck location (e.g. `NtWaitForSingleObject` = the wait under `WSAPoll`, `kevent` = the macOS kqueue wait) |

Typical scenarios:

| Scenario | Native-stack signature | Root cause |
|------|-----------|------|
| A ConPTY pipe's `ReadFile` blocking | `NtWaitForSingleObject` (Windows) | the ConPTY parser mid-conversion |
| A VT-input `ReadFile` blocking | `NtWaitForSingleObject` (Windows) | a signal-only record with no character bytes |
| `epoll_wait`/`kevent` blocking | `epoll_wait` / `kevent` (POSIX) | normal I/O waits (not a hang; the watchdog timeout must exceed the longest normal wait) |
| A native module blocking | `read`/`recv`/`connect` etc. | a blocking native call that never parks via the coroutine table's `Park` |

False-positive protection:

- The default 30-second timeout — normal I/O waits (50ms WSAPoll polls, event-loop iterations) are far shorter
- The heartbeat-stall detection skips while the VM thread resides in a blocking pump — an armed watcher (an interactive stdin wait) may legitimately exceed any timeout; hangs inside a pump residence are the quiescent-pump detection's job, and that detection requires no registered wakeup at the pump entry, which an armed wait violates
- The quiescent-pump detection keys on coroutine zero-progress duration — in normal operation any wait with watchers/timers assembled or coroutines rotating is not quiescent; only the pure standstill of "no runnable coroutine and no registered wakeup at the pump entry" triggers (`tests/watchdog/test_watchdog_hang_channel_deadlock.al` pins that contract; `test_watchdog_default_no_false_alarm.al` covers timer-driven `time.sleep` not triggering; the thread pool's in-flight tasks carry the completion-probe timer keeping `os.system`/`os.sleep` pool waits non-quiescent; `tests/watchdog/test_watchdog_pool_wait_kill.al` covers a timeout child surviving)
- The heartbeat updates on every `RunCoroUntilDone` iteration — the VM thread blocking in one long native call past the threshold may false-positive the heartbeat: such operations should park through the coroutine table's `Park`, raise `AL_VM_WATCHDOG_TIMEOUT`, or disable detection with `AL_VM_WATCHDOG=off`
- `time.sleep()` registers a future one-shot timer — an unexpired timer is not stale, so the stale-timer detection does not false-positive; only a timer overdue and still unfiring (a lost wakeup) counts as a hang

Internal forensics switches (a non-public contract): the following environment variables serve memory/scheduling forensics and are not expanded here; their behavior may change between versions, such as `AL_FRAME_LEAK_SCAN`, `AL_GC_CENSUS` (and `_DEBUG`), `AL_GC_FAULTINJ_PHANTOM_EDGES`, `AL_GC_SWEEP_DEBUG`, `AL_SLAB_FREELIST_SCAN`, `AL_SLAB_THREAD_TRACE`, `AL_VM_STRAGGLER_SIM_COUNT`. Consult the sources (`memdbg.h`, `gc*.cc`, `scheduler.cc`) before use.

### 19.4 Log Configuration (`AL_LOG_*`)

The C++ implementation layer (lexer/parser/compiler/VM/runtime) uses one unified streaming log system (`lang/common/logger.h`). The API is stream-style (`LOG_W << "message"`):

```cpp
LOG_D << "loading module " << name;   // debug
LOG_I << "module " << name << " loaded";  // info
LOG_E << "open failed: " << path;     // error
```

Design principles:

- Zero output by default: the default level is `info` and the default sink `stderr`, keeping a normal script's stdout and diagnostics apart; with no `AL_LOG_*` configured, a disabled debug log costs one atomic read and its stream arguments (e.g. `ToString(x)`) are never evaluated.
- The module name = the source file's parent directory name: logs from `lang/c/vm/vm.cc` belong to the `vm` module. Derived from `__FILE__` at compile time (`constexpr`); no runtime registration.
- Runtime configuration: everything is env-driven with no compile-time switches; read once at process start, with tests and embedding able to override via the programmatic API (`Init(Config)`).

#### 19.4.1 The Environment Variable Table

| Variable | Default | Values | Description |
|------|--------|------|------|
| `AL_LOG_LEVEL` | `info` | verbose/debug/info/warning/error/fatal | the global level threshold (case-insensitive; an invalid value falls back to the default) |
| `AL_LOG_MODULES` | unset | a comma list of `module:level` | per-module overrides, e.g. `lexer:debug,vm:off`; `off` mutes a module; invalid segments are ignored |
| `AL_LOG_OUTPUT` | `stderr` | stderr/stdout/split/none | the console output destination |
| `AL_LOG_FILE` | unset | a path | the file sink's base path; directories auto-create level by level; a missing extension gains `.log`; an empty or all-whitespace value equals unset (the file sink stays off) |
| `AL_LOG_ROTATE` | `size` | size/daily | the rotation mode |
| `AL_LOG_FILE_MAX` | `10485760` | a non-negative integer (bytes) | the size mode's per-file cap, `0` = unlimited |
| `AL_LOG_FILE_COUNT` | `10` | an integer >= 1 | the rotated old files kept |
| `AL_LOG_KEEP_DAYS` | `0` | a non-negative integer (days) | cleans expired logs by mtime, `0` = never |
| `AL_LOG_FORMAT` | `full` | full/brief/plain | the log-line format |
| `AL_LOG_COLOR` | `auto` | auto/on/off | console coloring; auto detects a tty |
| `AL_LOG_FLUSH` | `auto` | auto/always/never | the flush policy; auto = flush each Warning-and-above line |
| `AL_LOG_ASYNC` | `off` | on/off | writes the file sink from a background thread |
| `AL_LOG_ASYNC_MAX` | `65536` | an integer > 0 | the async queue cap (full → drop and count) |

#### 19.4.2 Variable Details

`AL_LOG_LEVEL` — the global threshold; only logs at or above it output. The seven levels from low to high: verbose < debug < info < warning < error < fatal. When to adjust: drop to `debug` or `verbose` when troubleshooting the language implementation; keep the default `info` for long runs/production (debug/verbose then silence entirely with zero I/O). An invalid value (e.g. `bogus`) falls back to `info`.

`AL_LOG_MODULES` — per-module fine control, a comma list of `module:level` (whitespace around the colon stripped). Two rules: (1) a module override may be louder than the global threshold — with `AL_LOG_LEVEL=error AL_LOG_MODULES=vm:debug` only vm emits debug; (2) `module:off` mutes the module completely (even under a verbose global). Typical scenarios: running vm scheduling traces alone under an info-level process, or silencing a noisy module. Modules without an entry fall back to the global threshold; segments without a colon or with an invalid level name are ignored.

`AL_LOG_OUTPUT` — controls the console output destination (stderr/stdout/split/none). Logs default to stderr, naturally separated from the program's stdout; `stdout` merges logs into standard output (suits `2>/dev/null`); `split` writes Info-and-below to stdout and Warning-and-above to stderr; this is the most useful for script pipelines: with `al prog.al | grep results` the normal output enters the pipe while diagnostics/errors go straight to the terminal, never polluting each other; `none` disables console output (pair with `AL_LOG_FILE` for file-only).

`AL_LOG_FILE` — enables the file sink (stacked on top of the console sink, not replacing it; for file-only pair with `AL_LOG_OUTPUT=none`). Missing directories auto-create level by level; a last segment without a `.` gains `.log`. Writes append, so restarts never overwrite old files. An empty string equals unset: the file sink stays off and no extension-guessed nameless `.log` appears in the working directory.
`AL_LOG_ROTATE` — `size` (the default) rotates by byte count; `daily` rotates by day, naming files `base.YYYYMMDD.log`, switching automatically on the first write of a new day.

`AL_LOG_FILE_MAX` — the size mode's per-file cap (bytes). When the current file would exceed it: close and shift `base.log → base.1.log → … → base.N.log`, with new logs writing into a fresh base file. `0` means unlimited.

`AL_LOG_FILE_COUNT` — the rotated old files kept (`.1` through `.N`); older ones are overwritten/deleted at rotation.

`AL_LOG_KEEP_DAYS` — mtime-based expiry: each time the file sink reopens it deletes only files of the form `base.<digits>.<ext>` (i.e. this sink's rotations — `base.1.log`, `base.20260903.log`, etc.) whose mtime precedes `now - KEEP_DAYS days`; unrelated files sharing only the prefix (e.g. `basefoo.log`) are untouched. `0` = never. For log hygiene on long-running machines.

`AL_LOG_FORMAT` — the three line formats, see §19.4.3.

`AL_LOG_COLOR` — the console sink only: Warning yellow, Error red, Fatal bright red. `auto` (the default) colors when the output is a tty and turns off under redirection/pipes; `on`/`off` force. The file sink never colors.

`AL_LOG_FLUSH` — `auto` (the default): flushes each Warning-and-above line, with lower levels left to `Flush()` or process exit; `always` flushes every line (safest, slowest); `never` never flushes proactively (fastest, a crash may lose the tail).

`AL_LOG_ASYNC` — `on` writes the file sink from a background thread, moving file I/O off the VM thread (low-latency scripts / high-frequency logging). Two guarantees: (1) Error and above take the synchronous bypass, jumping the queue straight to disk so the last error before a crash survives; (2) a full queue drops and counts, never blocking, and after recovery emits one `AL_LOG: dropped N async messages (queue full)`. Turning off (the default, or back to off) drains the queue and joins the thread.

`AL_LOG_ASYNC_MAX` — the async queue capacity. Raising it lowers the drop probability; lowering it caps memory.

#### 19.4.3 Log-Line Formats

`full` (the default):

```
2026-09-02 19:10:30.192 P21027 T9fb9fdae C53003534344 DEBUG [vm.cc:15966 InstCompareLocalConstJumpFalse] CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

| Field | Meaning |
|------|------|
| `2026-09-02 19:10:30.192` | the local timestamp, millisecond precision |
| `P21027` | the process ID (decimal) |
| `T9fb9fdae` | the thread ID (the low 32 bits of `std::hash<thread::id>`, 8 hex digits) |
| `C53003534344` | the coroutine ID (the coroutine object's address, decimal); **the whole field is omitted outside coroutines** |
| `DEBUG` | the level name (VERBOSE/DEBUG/INFO/WARNING/ERROR/FATAL) |
| `[vm.cc:15966 InstCompareLocalConstJumpFalse]` | the source file's basename:line and function name |
| the rest | the log message body |

`brief` (time/level/location, human-readable):

```
19:10:30.192 D [vm.cc:15966] CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

`plain` (the message body only, for further scripting):

```
CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

#### 19.4.4 The Module-Name List

The module name = the source file's parent directory name. Modules currently logging:

| Module | Source directory | Content |
|--------|----------|------|
| `lexer` | `lang/c/lexer/` | lexing |
| `parser` | `lang/c/parser/` | parsing |
| `compiler` | `lang/c/compiler/` | bytecode compilation |
| `cache` | `lang/c/compiler/cache/` | the bytecode cache |
| `vm` | `lang/c/vm/` | the VM, coroutine scheduling, the event loop |
| `ops` | `lang/ir/ops/` | tensor operators |
| `pass` | `lang/ir/pass/` | IR optimization passes |
| `tensor` | `lang/ir/tensor/` | tensor representation |
| `runtime` | `lang/rt/runtime/` | the graph executor, kernel libraries |
| `py` | `py/lang_py/` | the Python binding |
| `common` | `lang/common/` | the logging core itself |
| `api` / `cli` | `lang/api/`, `lang/cli/` | the C API / the command-line entry |

Same-named directories (two `pass` dirs) share one module switch. Native modules under `modules/` (independent `.so`s) do not use this log system. A path without a parent directory in `lang/common/logger.h` falls back to the `core` module.

#### 19.4.5 Typical Uses

```bash
# 1. troubleshooting VM/coroutine scheduling: enable only the vm module's debug traces
AL_LOG_MODULES=vm:debug ./output/bin/al lang/sample/fibonacci_20.al

# 2. rotated file logs: 10MB per file, 5 kept, the console silent
AL_LOG_OUTPUT=none AL_LOG_FILE=/tmp/alang.log \
AL_LOG_FILE_MAX=10485760 AL_LOG_FILE_COUNT=5 \
./output/bin/al lang/sample/fibonacci_20.al

# 3. process-wide debug but mute vm (its scheduling logs too noisy)
AL_LOG_LEVEL=debug AL_LOG_MODULES=vm:off ./output/bin/al prog.al

# 4. the default low-overhead long run: set nothing (info level + stderr; disabled paths cost one atomic read)
./output/bin/al long_running.al
```

#### 19.4.6 Rotation and Cleanup Rules

- size mode: crossing `AL_LOG_FILE_MAX` triggers the shift `base.log → .1 → … → .N` (N = `AL_LOG_FILE_COUNT`); an overflowing `.N+1` file is deleted at the next open. On Windows the target is deleted before renaming (the CRT rename does not overwrite).
- daily mode: files named `base.YYYYMMDD.log`; the first write on a new day switches files, old files retained (not auto-deleted).
- KEEP_DAYS cleanup: runs once per file-sink open (Init and rotations included), deleting only rotated files of the form `base.<pure digits>.<ext>` (size rotations `.1`/`.2`… and daily rotations `.YYYYMMDD` share the same numeric-middle shape and are both subject to KEEP_DAYS cleanup) whose mtime predates the threshold (POSIX `stat` / Windows `GetFileAttributesEx` semantics). Files sharing only the prefix (e.g. `basefoo.log`, `base.log` with no numeric middle) and the currently written base file are untouched.

#### 19.4.7 Relationship with Other Diagnostic Switches

- `AL_HTTP_LOG` (the http module): controls the http module's built-in transport-layer logger, writing the separate file `libhttp.YYYYMMDD.log`, outside the `AL_LOG` system (needs the transport-layer-log build switch). See §19.3.
- `AL_VM_WATCHDOG`: a hang-diagnostics tool that dumps `al_watchdog_dump.log` once and aborts — not a log stream. See §19.3.1.
- The stdlib `logging` module: the ALang script-level logging API (`import logging`), writing to the script process's stderr by default, independent of this section's C++ implementation-layer logs.

#### 19.4.8 Performance Characteristics

- A disabled log point = one relaxed atomic read + one well-predicted branch; streaming arguments (function calls, string concatenation) are never evaluated.
- Without module overrides the whole fast path is lock-free; with overrides the slow path consults one mutex-protected table.
- The vm hot path's local-variable traces (`InstLoadLocal`/`InstStoreLocal`/`InstDeclareVar`) add a static-cached gate: the first call caches the `ShouldLog(Verbose)` result and each later instruction pays one ordinary memory read; these traces are therefore verbose-level (absent from the hot path under `AL_LOG_MODULES=vm:debug` — you need `vm:verbose`), and level changes after process start do not affect the cached gates.
- With `AL_LOG_ASYNC=on`, file I/O runs on a background thread; Error+ still writes synchronously.
- Multi-DSO scenarios (`liblang` and the Python extension `_py`) each hold one logging singleton (OBJECT-library object copies); identical env vars give identical behavior.

### 19.5 System Environment Variables

| Variable | Description |
|----------|------|
| `HOME` | used for `~` expansion in the `fs` module |
| `USERPROFILE` | the Windows fallback for `~` expansion when `HOME` is unset |

### 19.6 Runtime Access

ALang code reads/writes environment variables through the `os` module:

```al
import os
path = os.getEnv("AL_MODULE_PATH")    # a string; "" when unset
os.setEnv("MY_VAR", "value")      # sets an environment variable
os.unsetEnv("MY_VAR")             # deletes an environment variable
```

### 19.7 Parser and Runtime Tuning

| Variable | Default | Description |
|----------|--------|------|
| `AL_PARSE_DEPTH` | `1000` | the parser's recursion depth cap (expression nesting and statement-block nesting share it). Exceeding it is a compile error `expression or statement nesting too deep (limit N)` with exit (embedded-parse scenarios like eval throw a runtime exception instead). The value must be an integer >= 1 (capped at 1000000), otherwise a warning prints and the default applies. The limit prevents deeply nested input from overflowing the parser stack (SIGSEGV). It is a clean compile-time guard, **not a stack-capacity guarantee**: on an 8MB main-thread stack a value above ~8000 can still genuinely overflow (Windows builds raise the main-thread stack to 8MB via `/STACK`).|
| `AL_COMPILE_DEPTH` | `1000` | the **compiler's expression-walk** depth cap (counted by the `CallExprHandler` dispatcher, covering binary operator chains, unary chains, call/attribute chains, nested containers — every expression-compile recursion). A flat token string (`1+1+...+1`) is expanded by the parser's **loop**, invisible to `AL_PARSE_DEPTH`, but the resulting left-deep AST recurses layer by layer at compile time; a 16k-token chain once SIGSEGV'd straight through the thread stack. Exceeding it is a compile error `expression nesting too deep to compile (limit N)` with exit; in eval/exec's embedded compile it becomes a **catchable** `RuntimeError: eval: compile error: ...` (the same policy as parse failure at that boundary). The value must be an integer >= 1 (capped at 1000000), otherwise a warning prints and the default applies.|
| `AL_RECURSION_LIMIT` | `10000` | the ALang **function recursion** depth cap (VM frame depth, entry frame included; the self-recursion fast path's frame reuse counts too). Exceeding it throws a **catchable** `RuntimeError: maximum recursion depth exceeded (limit N)` (uncaught, it exits cleanly as a runtime error). The frame stack lives on the heap; without this limit the only outcome of runaway recursion (a missing base case) is a diagnosis-free memory-exhaustion abort. The value must be an integer >= 1 (capped at 1000000), otherwise a warning prints and the default applies. The JIT and coroutine paths enter through the same call site, so the guard covers them too.|
| `AL_JIT` | unset | `0` disables JIT trace recording (falling back to pure interpretation, no rebuild needed). Diagnostic: isolating behavior differences between compiled traces and the interpreter. See `lang/c/vm/vm.h`. |
| `AL_JIT_TICK` | unset (on by default) | the JIT trace back-edge tick: loop back-edges consume the slice budget, and past the limit they return to the interpreter through the dedicated yielding exit (see §14.11, §21.6.8). `0` disables.|
| `AL_BLOCKING_QUEUE_WORKERS` | `4` | the shared blocking work pool's (BlockingWorkQueue) worker thread count (1..64, out-of-range falls back to the default). Blocking operations of http and other modules submit here; the queue caps at 1024 — at saturation it warns and executes inline, with completion callbacks still reposting through the event loop.|
| `AL_CO_MN` | `1` | the M:N coroutine runtime's **execution-form selector**, three forms side by side: `0` = **single**: one executor (the main thread only), never promoting (scheduling and the exit rule in §14.3); `1` or unset = **lazy** (the default): starting with one executor, the first coroutine creation (`co`/`coScope.run`) auto-promotes to the `AL_CO_MAXPROCS` cap at a quiescent point (one-way, no demotion); `2` = **eager**: the full pool at startup (the historical pre-promotion behavior). Single-coroutine scripts under lazy pay none of the container-lock, GC-quorum-handshake, and thread-memory parallel costs. Promotion semantics in §14.14.|
| `AL_CO_MAXPROCS` | unset | the pool cap (total executors, main thread included; clamped 1..64). **Unset or `0` (the default) = chosen by hardware core count.** Shared by all three forms: in eager form it is also the immediate startup count (the two concepts coincide); in lazy form it is only the promotion target (`1` = promotion is a no-op, equal to single); in single form it is meaningless. `>1` = the main thread as coordinator (the event loop + fill-in execution) plus N-1 worker threads executing coroutine slices in parallel on the shared heap. The parallel-mode semantic boundaries are in §14.14.|
| `AL_CO_EXIT_DRAIN` | `1` | In the single-executor form, whether the coroutines that are still runnable keep running after the main coroutine finishes (see the exit rule in §14.3). `1` or unset: they run until none is runnable; `0`: the ready coroutines are dropped and the process exits as soon as the main coroutine ends. It applies to the single-executor form only; the parallel form's worker drain is not affected. |
| `AL_CO_SCHED_STRESS` | unset | `"on"` (exact match, with `AL_CO_MN` not set to `0`) enables scheduler stress mode: slices shrink to 12-instruction micro-slices with forced worker handoffs, and SysMon's preemption threshold drops to 100us (a preemption storm), amplifying low-probability M:N scheduling race windows (a reproduction amplifier). See `lang/c/vm/vm.cc` (`MnConfigure`), `lang/c/vm/sysmon.h`.|
| `AL_CO_PREEMPT_MS` | `2` | SysMon's directed-preemption threshold (ms): a coroutine slice surviving past it receives a signal and ends at the next tick checkpoint. `0` disables SysMon's whole observation loop (a debugging escape hatch; scheduling fairness and the GC nudge go with it).|
| `AL_CO_RETAKE_MS` | `100` | SysMon's queue-reclaim threshold (ms): when an execution thread is stuck in a long native call with its dispatch progress frozen past the value, its local ready queue moves to the global queue, keeping the stranded coroutines schedulable.|
| `AL_CO_SCHED_DBG` | unset | the event-loop scheduling debug switch (any non-empty value enables kqueue/event-loop scheduling trace printing). Diagnostic. See `lang/c/vm/event_loop.cc`. |
| `AL_CO_TRACE` | unset | the coroutine lifecycle trace switch (any non-empty value): prints `[COROTRACE]`-prefixed lines to stderr (coroutine creation/queueing/wake/reclaim/destroy etc.). For GC root-coverage audits. See `lang/c/vm/gc.h`. |
| `AL_CO_WAIT_CHAIN_DEPTH` | unset (M:N defaults to 64, single-worker to 1024; 96 for single-worker under ASan) | the nested wait-pump depth cap: chain-style coroutine waits (recursive spawn+wait) account the **per-thread real nested pump depth**, and past the limit it throws a **catchable** RuntimeError (`maximum wait-chain depth`) before pushing frames. The same parser as `AL_RECURSION_LIMIT`. An explicit value wins over any build-type default. See `lang/c/vm/core/mn/scheduler.cc`, `tests/coroutine/test_co_wait_chain_native_stack.al`. |
| `AL_EV_DBG` | unset | the event-loop per-event forensics switch (any non-empty value): each kevent return prints an `[EVDBG]` line (ident/filter/data/flags); a permanently positive EVFILT_READ data = an fd nobody drains (locating spin sources). See `lang/c/vm/event_loop.cc`. |
| `AL_JITSTATS` | unset | per-trace JIT stats: when `1`, the recorder counts instructions/side-exits/aborts per trace and prints a summary at process exit (diagnostics; combine with `AL_JIT=0` to compare recording overhead). See `lang/c/jit/jit_stats.h`. |
| `AL_EXC_TRANSPORT` | unset | the exception transport selector across VM boundaries: unset or any non-`legacy` value = the modern slot transport (default); `legacy` = the C++-exception transport fallback (the legacy-behavior escape hatch). See `lang/c/vm/core/ops/control.cc`. |

---

## 20. Execution Governance (Capability Gates and Resource Budgets)

This chapter defines script-execution governance for agent hosts: capabilities are deny-by-default, resources are budgeted, and the host's termination handles cannot be neutralized by script code. A normal run (no governance flags) is unaffected; the full-trust semantics are identical to previous versions.

### 20.1 Threat Model and Responsibility Boundary

Execution governance is a **governance layer**: it contains runaway AI-generated code and limits the reach of an agent's actions; it is not a security boundary against a malicious attacker. That boundary needs OS-level sandboxes (Landlock/Seatbelt/AppContainer) and container isolation. Two capability boundaries:

- `--allow-run` ≈ `--allow-all`: subprocesses run with full privileges; the language layer cannot constrain their internals
- modules listed in `--allow-native` issue system calls directly; the gate cannot see their internals

The governance configuration is host-injected (CLI flags are fixed before VM construction) and immutable from script code: `os.setEnv` has no reach into the gate configuration.

### 20.2 Gate-On Default Behavior

Normal runs are fully trusted (seat belt). With `--permission` the gate turns on and everything becomes default-denied:

- fs read/write, net connect/listen, env read/write, `run.spawn`, `eval`, `signal`, `exit.handler`, `terminal`, `gc.collect` are all default-denied and granted per operation by the matching `--allow-*` flag (see §20.3)
- the **native module import door stays open** (`native.load`): the stdlib itself loads through dlopen (`import fs` must keep working), and the function-level fs/net/env gates are the real boundary; `--no-native` closes it entirely (stdlib included)
- `exit`/`exit.handler`: `exit()` becomes the host's termination handle (uncatchable by script catch blocks, finally blocks still run); `registerExitHandler` is default-denied, granted by `--allow-exit-handler`
- the protected signal table is in effect (§20.5)
- `--timeout-ms` implicitly turns the gate on; `--max-*` quotas do not

Typical scenario combinations (agent sandbox, read-only execution, restricted network clients, ...) are listed in the §20.11 recipe tables.

### 20.3 Capability Gates

With the gate on (`--permission`), side-effecting APIs map onto capability checks at the call boundary:

| Capability | Covered APIs | Granting flag |
|---|---|---|
| `fs.read` | the fs read family (readFile/stat/listDir/walk/...); `fs.open` is classified by mode, see below; `http.staticFile` is judged per request on the resolved served path | `--allow-fs=<dir>` / `--allow-fs-read=<dir>` |
| `fs.write` | the fs write family (writeFile/remove*/rename/copy*/mkDir/chmod/...), `fs.open` write modes (containing `w`/`a`/`x`/`+`), `os.chDir`/`os.chmod`; exception: `os.tmpDir`/`os.mkTmpDir`/`os.mkTmpFile` are ungated (the system temp area is per-user isolated, entry names cannot cross the containment boundary, and the runtime's own infrastructure uses the same area ungated) | `--allow-fs=<dir>` / `--allow-fs-write=<dir>` |
| `net.connect` | `socket.tcpConnect/dnsResolve/udpSendTo`, the http client verbs | `--allow-net=<host>` / `--allow-net-connect=<host>` |
| `net.listen` | `socket.tcpListen/udpBind`, `http.server` | `--allow-net=<host>` / `--allow-net-listen=<host>` |
| `env.read` / `env.write` | `os.getEnv` / `os.setEnv`/`os.unsetEnv` | `--allow-env=<var>` / `--allow-env-read=<var>` / `--allow-env-write=<var>` |
| `run.spawn` | `os.system/popen/spawn`, `pty.spawn`, `os.kill` | `--allow-run` (unconditional deny: `--no-run`) |
| `native.load` | native module loading (dlopen and built-in binding) | `--allow-native=<mod>` / `--no-native` / `--deny-native=<mod>` |
| `eval` | `eval`/`exec`/`debug.printExpr` | `--allow-eval` (unconditional deny: `--no-eval`, overrides grants and `-A`) |
| `signal` | `signal.enableSignals/waitSignal` (non-protected signals) | `--allow-signal` (unconditional deny: `--no-signal`) |
| `exit.handler` | `registerExitHandler` | `--allow-exit-handler` (denied by default under the gate; unconditional deny: `--no-exit-handler`) |
| `terminal` | `setRawMode`/`feedInput`/`readRaw` | `--allow-terminal` (unconditional deny: `--no-terminal`) |
| `gc.collect` | `gc.collect` | `--allow-gc-collect` (unconditional deny: `--no-gc-collect`) |

Order of decision: first the unconditional denials (`--no-*`, one per capability kind, 13/13) and the deny lists (`--deny-*`), which nothing can undo, neither `-A` nor any grant; then `-A`, which grants everything not unconditionally denied; then the default deny, which the `--allow-*` grants lift one by one. `--deny-fs`/`--deny-net`/`--deny-env` apply in both directions; each direction-split flag affects its own side only, and the three legacy flags (`--allow-fs`/`--allow-net`/`--allow-env`) keep their both-directions grant semantics.

Path-rule hard constraints: every path — both the operation path and the stored rule paths — has `~`/`~user` expanded before symlink resolution (weakly_canonical) and comparison; deny rules always win over allow rules; directory prefixes match by path segment (`/data` does not match `/database`).

Host rules: `--allow-net=example.com` matches exactly; `.example.com` matches any subdomain; URL/host:port endpoints are stripped of scheme/path/port before comparison. `udpSendTo(handle, data, host, port)` judges the destination host in its third slot (not the bound handle in the first), so destination grants and deny rules govern UDP sends.

Denial throws a catchable `CapabilityError` (§8.3.5.15) carrying `.capability` and `.resource`. Audit mode (`--permission-audit`) does not deny; it emits one structured event line to stderr:

```
[CAPABILITY-AUDIT] {"capability":"fs.write","resource":"...","line":N}
```

Handles opened under a granted check are not revoked (revoke semantics match Node; documented explicitly).

### 20.4 The --no-eval Solo Gate

`--no-eval` denies only dynamic evaluation (`eval`/`exec`/`debug.printExpr` raise `CapabilityError`); the resource gates (fs/net/env/spawn/native.load/signal) stay open, so a host can remove dynamic evaluation without denying every resource by default.

The solo form applies only when `--no-eval` is the sole posture flag. Combined with `--permission`, `--permission-audit`, or any `--allow-*`/`--deny-*`/`--no-*`, the requested gate stays on and `--no-eval` only adds the Eval denial: stacking a deny never reduces the existing denial surface.

### 20.5 The Protected Signal Table

In gated mode `SIGTERM`/`SIGINT`/`SIGQUIT` are the host's kill switch and forensics channels: `signal.enableSignals`/`signal.waitSignal` raise `CapabilityError` for them unconditionally (`--allow-signal` does not exempt them). `SIGUSR1`/`SIGUSR2` are runtime-reserved signals and raise `ValueError` gated or not (`names()` omits them). Other signals need `--allow-signal`. In audit mode a signal denial downgrades to the structured stderr event line and the operation proceeds, like every other audit verdict. Ungated runs keep the existing semantics.

### 20.6 The Native-Module Load Gate

In gated mode importing native modules is allowed by default (the per-function gates are the real boundary); `--no-native` forbids every load (stdlib natives included); an `--allow-native=<mod>` list narrows loading to the whitelist. Denial raises `CapabilityError` (capability `native.load`).

### 20.7 The Wall-Clock Budget (--timeout-ms)

`--timeout-ms <MS>` sets a process-wide wall-clock budget. Expiry delivery has two flavors:

- **soft (default)**: one catchable `BudgetExceededError` (`.kind = "time"`) is delivered; a catch lets the script wrap up gracefully, and the budget is one-shot, not re-triggering after delivery
- **hard (`--timeout-hard`)**: expiry goes through the watchdog terminal (a full diagnostic dump + `abort()`), checked both at the dispatch cadence and on the sysmon poll thread, so a run stuck inside a long native call still terminates

Exit codes: an uncaught soft budget = 1; a hard budget = signal termination (POSIX SIGABRT).

### 20.7.1 Resource Quotas (--max-* flags)

Quotas are independent of the gate (they work without `--permission`) and all deliver catchable errors:

| Flag | Quota | Trigger point | Delivery |
|---|---|---|---|
| `--max-output-bytes <N>` | fd 1 output volume (eprint/stderr not counted) | single counter at the cooperative stdout writer | `BudgetExceededError` (kind `"output"`) |
| `--max-fs-bytes <N>` | per-call fs write size: the content argument of writeFile/writeBytes/appendFile, the source size of copyFile, the whole-tree byte total of copyTree (pre-checked before the destination is created), the per-call payload of handle write/writeBytes, and the growth of a size-increasing truncate; judged by the fs module via GetQuota("fs") right before each side effect, covering gated and ungated runs alike, with capability.setQuota narrowings applying to the next call | before the fs write side effect | `BudgetExceededError` (kind `"fs"`) |
| `--max-coroutines <N>` | live-coroutine ceiling | the coroutine-creation funnel (spawn site) | `RuntimeError: coroutine limit exceeded` |
| `--max-heap <N>` | GC heap footprint (slab pages x 64KB) | the dispatch cadence (same channel as the wall-clock budget) | `BudgetExceededError` (kind `"heap"`, delivered once per run) |

### 20.8 Audit Mode

`--permission-audit` turns every would-be denial into a stderr event line (§20.3 format) so agent hosts can profile behavior and adopt restrictions gradually ("observe first, tighten later"). Events never land on stdout and do not pollute program output.

### 20.9 The Runtime Capability API (`import capability`)

Scripts can query and narrow their own permissions at runtime (the official
"drop privileges after startup" route):

| Function | Semantics |
|---|---|
| `capability.query(cap, resource?)` | whether the current policy grants the capability (bool; audit mode reports true because audit never denies) |
| `capability.request(cap, resource?)` | ungated runs already hold everything (true); gated non-interactive runs have no prompt channel and return false (fail-closed; interactive prompts arrive with the permission-broker integration) |
| `capability.revoke(cap, resource?)` | **irreversible narrowing**: fs/net/env take a resource (exact path/host/variable-name deny); no resource = the whole door; `native.load` with a module name denies that module exactly (deny wins over `--allow-native` and the whitelist). Already-open handles are not closed (Node revoke semantics, documented) |

`cap` uses the §20.3 capability names. Unknown names raise `ValueError`.
Revocation lists are consulted before the gate itself; **a revoke applies to
ungated runs too**, and it cannot be undone (no later `--allow` flag restores a
revoked capability).

#### Runtime Quota and Budget Lowering (setQuota / quota / shortenTimeout / setSliceBudget / sliceBudget)

Quota and budget settings also support runtime narrowing (lower-only, effective
immediately, and applied to ungated runs too):

| Function | Semantics |
|---|---|
| `capability.setQuota(kind, ceiling)` | lowers a resource-quota ceiling; `kind` ∈ `output`/`fs`/`coroutines`/`heap` (mirroring `--max-output-bytes`/`--max-fs-bytes`/`--max-coroutines`/`--max-heap`). `ceiling` must be positive and strictly below the current value (any positive value applies when the current one is 0 = unlimited); the next check already runs against the new ceiling |
| `capability.quota(kind)` | read-only query of the current ceiling (0 = unlimited) |
| `capability.shortenTimeout(ms)` | shortens the wall-clock budget: `deadline = min(current deadline, now+ms)`; when the host armed none this imposes a script-side budget (also a narrowing). The soft budget's deliver-once semantics are unchanged, hard budgets stay hard |
| `capability.setSliceBudget(ms)` | lowers the per-slice wall-clock budget (it tunes scheduling fairness; default 2 ms, floor 1 ms, applied per slice) |
| `capability.sliceBudget()` | read-only query of the current slice budget (ms) |

Widening (raising a quota, extending or removing the timeout, raising the
slice budget) always raises `ValueError`. Script-side changes can only
narrow, irreversibly; embedding hosts (C++ `SetCapabilityPolicy`/
`SetResourceQuotas`) are not restricted. Concurrent narrowings merge to the
monotonic minimum (CAS), so parallel M:N workers can never restore an already
lowered ceiling.

### 20.10 Static Capability Pre-Scan (`al --capability-scan <script>`)

A pre-run capability manifest: a token scan over the script (following one
level of sibling .al imports) maps module-qualified calls onto the §20.3
capability vocabulary and prints a JSON manifest:

```json
{"capabilities":[{"capability":"fs.read","source":"fs.readFile"},{"capability":"run.spawn","source":"os.system"}]}
```

The scan **over-approximates on purpose**: a syntactically present call
counts as a requirement (hosts generate `--allow-*` arguments from it, or a
human reviews the list); no script code executes. Imports without capability
mappings (e.g. `import time`) contribute nothing.

### 20.11 Typical Scenarios and Command Combinations (Recipes)

This chapter's flags are split per operation: every capability kind has a grant flag (`--allow-*`) and an unconditional-deny flag (`--no-*`), and paths, hosts, and environment variables additionally have exact-deny list flags (`--deny-*`). The tables below list common combinations by scenario. The language itself ships no preset flags; scenarios such as the agent sandbox or read-only execution are compositions of these flags.

**Read this before using the recipes**:

- Order of decision: `--no-*` and `--deny-*` come first, then `-A`, then the `--allow-*` grants and the default deny
- The unconditional denials are **effective in ungated runs too** (the same mechanics as the runtime `capability.revoke`); `-A` cannot undo any of them
- With the gate on, these are denied by default: fs read/write, net connect/listen, env read/write, spawn, `eval`, `signal`, `exit.handler`, `terminal`, `gc.collect`; native imports stay allowed (close with `--no-native`)
- Whole-domain grants are written with an empty `=` value (`--allow-fs-read=`): a valued flag would otherwise consume the following script file name as its own argument
- The `AL_OPTIONS` environment variable preloads control options (space-separated) before the command line; command-line options override it per option and list options compound. It accepts only control options (`--permission`, `--permission-audit`, `--allow-*`, `--deny-*`, `--no-*`, `--max-*`, `--timeout-*`, `--permission-broker`, `-A`); budget options and `--permission-broker` require a value (e.g. `--max-heap=1073741824`); a value containing whitespace is wrapped in double quotes as one option (e.g. `--allow-fs-write="/path with space"`), and an unterminated quote exits with an error; `--capability-scan` is a top-level scan mode and cannot be set through the variable. Anything else exits with an error, and the run prints one `Picked up AL_OPTIONS=...` line to stderr. Packed single-file apps never read the variable
- Note that `--timeout-ms` also turns the gate on; `--max-*` quotas do not
- A run under an enforcing capability policy writes its control options into the `AL_INHERITED_OPTIONS` environment variable, and every interpreter it starts reads them as a locked policy baseline: the nested run carries the grants, audit mode and budgets of the run that started it, the permission broker address (`--permission-broker`) belongs to the baseline as well (the nested run handshakes with the same broker the starting run is connected to and asks it for decisions, so a broker refusal holds for the nested run too), its own command line may still narrow them with `--deny-*`/`--no-*`, and every other control option is ignored and reported on stderr one by one. The process creation interfaces keep the variable in an explicit environment (`clearEnv` included) and replace any value a script passes for it; in a run under a policy `os.setEnv`/`os.unsetEnv` cannot rewrite the variable. `--ignore-options-env` and `--policy-locked` do not affect the variable, the run prints one `Picked up AL_INHERITED_OPTIONS=...` line, and a host may set it directly to lock a baseline for one run. A packed single-file app is an interpreter started by that run and reads the variable as a locked baseline as well (`--install`/`--uninstall`/`--version` excepted), printing the same `Picked up` notice; the host takes that line as confirmation that the policy reached the embedded program and treats its absence as unconfirmed. Non-ALang children do not read the variable; the OS sandbox confines them
- **Semantics confirmed for verification scenarios**: the following points are not new features; they exist to keep a verification environment from being misused. (1) A capability denial is not a product error: when a host policy withholds a capability and the program raises `CapabilityError`, that is a verification configuration error and the capability profile must be corrected; to verify how a program handles a read-only file, a permission refusal or a full disk, model the condition through the world or through fault injection (`--fault-inject`), never through a capability denial. (2) Audit mode is for one-shot sandboxes only: `--permission-audit` records and does not deny, and it must not be used on real user data or outside an isolated environment. (3) The minimum capability profile of a terminal interface application is `--allow-terminal` (raw mode, `readRaw`, `feedInput`) plus `--allow-signal` (for example `SIGWINCH`); `SIGTERM`/`SIGINT`/`SIGQUIT` stay reserved as the termination channel of the host. (4) System calls made inside a native module are not covered by the function-level gate; the OS sandbox (`--sandbox-os`) is the real boundary. (5) Temporary directory isolation is guaranteed by `--tmp-root` together with the OS sandbox, never by `--allow-fs` alone. (6) The policy, the evidence and the control channel of the verification host itself stay outside the capabilities of the program under test and are implemented through the runner or the host API.
- For read-only runs that must not even write `.alc` compile caches, add `--bytecode-cache=disable`

#### Agent sandbox

| Scenario | Command |
|---|---|
| Standard agent sandbox | `al --permission --timeout-ms=600000 --timeout-hard app.al` |
| agent + file workspace | `al --permission --allow-fs=<workdir> --timeout-ms=600000 --timeout-hard app.al` |
| agent + whitelisted network | `al --permission --allow-net-connect=api.example.com --timeout-ms=300000 --timeout-hard app.al` |
| agent + whitelisted native modules | `al --permission --allow-native=json --allow-native=re --timeout-ms=600000 --timeout-hard app.al` |
| agent + exit handlers allowed | `al --permission --allow-exit-handler --timeout-ms=600000 --timeout-hard app.al` |
| agent + dynamic evaluation allowed | `al --permission --allow-eval --timeout-ms=600000 --timeout-hard app.al` |

#### Read-only execution

| Scenario | Command |
|---|---|
| Whole-fs/env reads (further grants still possible) | `al --permission --allow-fs-read= --allow-env-read= app.al` |
| Whole reads, strict form (`-A` and later grants cannot restore write access) | `al --permission --allow-fs-read= --allow-env-read= --no-fs-write --no-env-write app.al` |
| Read-only + one writable output dir | `al --permission --allow-fs-read= --allow-env-read= --allow-fs-write=<outdir> app.al` |
| Read-only + hidden secrets subtree | `al --permission --allow-fs-read= --allow-env-read= --deny-fs=<secrets-dir> app.al` |
| Strict read-only (compile caches excluded too) | `al --permission --allow-fs-read= --allow-env-read= --bytecode-cache=disable app.al` |
| Read-only + single-variable env whitelist | `al --permission --allow-fs-read= --allow-env-read=API_TOKEN app.al` |
| Read-only + no network | `al --permission --allow-fs-read= --allow-env-read= --no-net-connect --no-net-listen app.al` |

#### Restricted networking

| Scenario | Command |
|---|---|
| Single-host API client | `al --permission --allow-net-connect=api.example.com app.al` |
| Subdomain batch grant (`.suffix` rule) | `al --permission --allow-net-connect=.example.com app.al` |
| Local service listen | `al --permission --allow-net-listen=127.0.0.1 app.al` |
| Listen on all hosts | `al --permission --allow-net-listen= app.al` |
| Listen-only, no outbound (webhook receiver) | `al --permission --allow-net-listen= --no-net-connect app.al` |
| Both connect and listen forbidden | `al --permission --no-net-connect --no-net-listen app.al` |
| Grant all hosts, deny one | `al --permission --allow-net= --deny-net=evil.example.com app.al` |

#### Restricted filesystem

| Scenario | Command |
|---|---|
| Build script (writable workspace + subprocesses) | `al --permission --allow-fs=<builddir> --allow-run app.al` |
| Config reads / output writes split | `al --permission --allow-fs-read=<confdir> --allow-fs-write=<outdir> app.al` |
| Append-log style (whole-fs reads, only log dir writable) | `al --permission --allow-fs-read= --allow-fs-write=<logdir> app.al` |
| Write-only, never readable (e.g. dropping secrets into a directory) | `al --permission --allow-fs-write=<dir> --no-fs-read app.al` |
| Protected source subtree (single-path deny inside a grant) | `al --permission --allow-fs=<dir> --deny-fs=<dir>/src app.al` |
| Pure computation (fs fully denied) | `al --permission --no-fs-read --no-fs-write app.al` |

#### Environment variables

| Scenario | Command |
|---|---|
| One injected variable | `al --permission --allow-env-read=API_TOKEN app.al` |
| All reads, no writes (container configuration) | `al --permission --allow-env-read= --no-env-write app.al` |
| Write whitelist (preparing a child environment) | `al --permission --allow-env-read= --allow-env-write=MY_APP_HOME app.al` |
| Two variables, each direction granted | `al --permission --allow-env-read=API_TOKEN --allow-env-write=APP_MODE app.al` |

#### Subprocesses / native modules / dynamic evaluation

| Scenario | Command |
|---|---|
| Toolchain unlock (build/pack) | `al --permission --allow-fs=<dir> --allow-run app.al` |
| Subprocess ban the escape valve cannot lift | `al -A --no-run app.al` |
| Native module whitelist | `al --permission --allow-native=json --allow-native=re app.al` |
| Deny a single native module | `al --permission --deny-native=ffi_ext app.al` |
| No dynamic evaluation, resources open (solo gate) | `al --no-eval app.al` |
| Gate + eval exception | `al --permission --allow-eval app.al` |
| Deny gc.collect / terminal raw mode | `al --permission --no-gc-collect --no-terminal app.al` |

#### Resource budgets (usable without the gate)

| Scenario | Command |
|---|---|
| CI test limits | `al --max-coroutines=64 --max-output-bytes=1000000 app.al` |
| Memory-capped long task | `al --max-heap=536870912 --timeout-ms=3600000 app.al` |
| Output flood guard | `al --max-output-bytes=100000 app.al` |
| Per-call fs write-size cap | `al --max-fs-bytes=1000000 app.al` |
| Budgets + hard timeout | `al --max-coroutines=64 --timeout-ms=10000 --timeout-hard app.al` (note: `--timeout-ms` implicitly turns the gate on) |

#### Audit and observability

| Scenario | Command |
|---|---|
| Observe first, tighten later | `al --permission --permission-audit app.al` (add `--allow-*` flags step by step from the stderr audit lines) |
| Host event-stream integration | `al run --json --permission app.al` (events array, see §20.8) |
| Static capability gate (no execution) | `al --capability-scan app.al` (see §20.10) |
| Audit + workspace | `al --permission --permission-audit --allow-fs=<dir> app.al` |

#### Runtime privilege dropping (script-side narrowing, see §20.9)

| Scenario | Combination |
|---|---|
| Grant at startup, drop after self-init | `al --permission --allow-fs=<dir> --allow-net=api.example.com app.al`; once initialization completes the script calls `capability.revoke("fs.write")` / `capability.revoke("net.connect")` |
| Shorten the budget from inside | script calls `capability.shortenTimeout(30000)` |
| Tighten memory at runtime | script calls `capability.setQuota("heap", 268435456)` |
| Tighten the coroutine slice budget | script calls `capability.setSliceBudget(1)` |

### 20.12 Verification Runtime (Deterministic Execution, Policy Governance, Events, Sandboxing, Fault Injection)

Verification capabilities are opt-in; ordinary runs keep their existing behavior and performance. Hosts inject them through the embedded VM API or the command line:

- **Deterministic execution (`al verify`, `--verify-mode`)**: injects a virtual monotonic clock and a configurable wall-clock epoch (`--verify-epoch-ms`); `time.sleep`, timers, coroutine wait timeouts and I/O timeouts all read the injected clock: a timed `waitGroup.wait`, `channelSelect`, coroutine handle `wait`/`result`, `waitAll`/`waitAny` and `coScope.wait`, a `waitSignal` outside a coroutine, the read timeout of `pty.read`, and the `timeout`/`connectTimeout` of the `http` client all expire exactly when the virtual time reaches their deadline, and elapsed real time does not count; data that really arrives (child output, a server answer) still wakes the wait on arrival. `AdvanceTime(ms)` wakes timers in deadline/registration order and virtual waits never sleep in real time. Deterministic scheduling forces a single executor and a fixed ready order. `--verify-seed` initializes the VM-local random generator, which fixes the sequences of `math.random()` and of the `random` module in a new process; `math.seed()` and `random.seed()` still override it, and unseeded runs keep the default behavior. Host methods include `SetDeterministicRuntime`, `SetVirtualClock`, `AdvanceTime`, `PumpVirtual` and `SetRandomSeed`; `al verify --control=<unix-socket|tcp:PORT|stdio>` exposes a local-only JSON Line control channel (`hello`/`advanceTime`/`pump`/`runUntilIdle`/`setSeed`/`query`/`shutdown`) and no time-advance API is exposed to ordinary scripts; the forms split by platform: the Unix-socket form runs over a Unix-domain socket on POSIX and over a Winsock AF_UNIX endpoint on Windows (Windows 10 1803 or newer; the endpoint is the socket file itself and the path length is capped by the sockaddr's 108-byte endpoint field), while Windows also provides `tcp:PORT` (a Winsock loopback listener) and `stdio` (ReadFile/WriteFile over the standard handles).
- **Temporary and cache roots**: `--tmp-root=<dir>` makes `os.tmpDir` report the configured root and confines `mkTmpDir`/`mkTmpFile` beneath it; prefixes with path separators or `..` are rejected, symlink escapes are rejected by real path, and root preparation failures exit at startup. `--bytecode-cache-dir=<dir>` redirects bytecode caches to the configured directory; `--bytecode-cache=disable` writes no `.alc` file through CLI, packed or embedded paths.
- **Policy locking and effective policy**: `--ignore-options-env` ignores `AL_OPTIONS`; `--policy-locked` implies it and locks the host-injected policy so environment grants cannot widen it. Embedded host policy takes precedence over the command line, and merging/validation share one implementation. The startup `policy_effective` event reports the normalized policy, quotas, budget, temp/cache roots, lock state, sandbox state and source (no secret values); the `sandbox` field is always an explicit object, `{"status":"disabled","backend":"none"}` when no sandbox is configured. `--expect-policy-digest=<hex>` verifies the `policy_effective` digest at startup and fails closed on mismatch, letting the host confirm the policy was not altered by the environment. A nested interpreter that takes its locked baseline from `AL_INHERITED_OPTIONS` reports `inherited` as the `policy_effective` source. Scripts can still only query or narrow through the existing `capability.query`/`revoke` and quota APIs.
- **Restricted process creation and supervision**: bare `--allow-run` retains the legacy allow-all behavior; `--allow-run=<path|name>` adds executable allow rules (a path matches the canonical absolute path, a name matches the resolved basename; on Windows the name match is case-insensitive and the rule name may omit the .exe extension), and `--deny-run=<...>` wins. Decisions happen before process creation and denial raises `CapabilityError` (`run.spawn`). `pty.spawn(argv, rows?, cols?, opts?)` and `os.spawnProcess(exe, argv?, opts?)` accept `env`, `clearEnv`, `cwd`, `newProcessGroup`, `shell` (explicit option) and `timeoutMs`; `pty.spawn` additionally accepts `stderrFile` (the child's standard error is redirected to the file while standard input/output stay on the pseudo terminal; an open failure raises a typed error and no child is started, and a run under an enforcing capability policy judges the path as `fs.write`), while `os.spawnProcess` does not support it and raises `TypeError` when given. Default execution bypasses the shell, and an explicit shell executable is itself subject to the rules. `clearEnv=true` passes only the explicit map and the platform-required variables (`SystemRoot` and `SystemDrive` on Windows); host secrets do not reach the child environment. In a run under an enforcing capability policy a managed child inherits only the host variables the run may read by default: each one is judged by the `env.read` rules without an audit or denial event, the platform-required variables are exempt from the rules and always travel with the child, an attached permission broker judges the allowed ones as well, and the explicit `env` map is unaffected. Audit mode and runs without a policy keep the full inheritance. In `os.spawnProcess(exe, argv?, opts?)` the `argv` carries arguments only (`exe` serves as the child's `argv[0]`) and an empty array is the no-argument call; the `os.spawn(argv)` array is itself the full `argv` and must be non-empty. Managed processes (the children created by `os.spawnProcess`, `os.spawn` and `pty.spawn`) are reclaimed by process group/session on POSIX or a Job Object on Windows; the `wait` endpoint of a managed child terminates what is left of its process group (its Job Object on Windows) before the final reap — a run under an enforcing capability policy takes the child's in-group background descendants down with it, `os.spawn` registers as a managed process on Windows too and records the `process_spawn`/`process_exit` events, and a POSIX run without an enforcing policy keeps the legacy direct-child-only semantics. When the run ends through the hard timeout, the watchdog, a fatal-error exit or a lost permission broker, the managed children are reclaimed before the process exits and each one is recorded as a `process_exit` event. On POSIX the runtime starts a separate reclaiming guardian process when it registers the first managed process: the guardian holds a channel to the interpreter, and when the interpreter exits for any reason (an external `SIGKILL` or `SIGTERM` sent straight to the interpreter process included) the channel closes and the guardian terminates every process group still registered, so an externally terminated interpreter reclaims its managed children as well. Shell commands started by `os.system`/`os.popen`/`os.popenBytes` are managed processes too: the `process_spawn` event records their pid, and the hard termination and the guardian cover the command. In a run under an enforcing capability policy a shell command runs in its own process group (its own Job Object on Windows), the whole command tree ends with the command, and the command inherits only the host variables the run may read (judged the same way as for `os.spawnProcess`); an interactive command that needs terminal job control runs through `pty.spawn` in that mode. Runs without an enforcing capability policy keep a shell command in the caller's process group with the full host environment inherited. Quotas reach children as follows: with `--max-fs-bytes` set, no single file a POSIX managed child writes exceeds the quota (`RLIMIT_FSIZE`); the memory, output and coroutine quotas apply to ALang children only, which receive them through the inherited channel. Non-ALang children are not bound by language-level quotas; timeout supervision, group reclamation and the optional OS sandbox confine them. In a run under an enforcing capability policy, real `os.kill` signals (non-zero) and the process-group form (a negative pid) may target only the managed child processes this run created, or their process groups; any other target raises `CapabilityError` and is recorded as a `capability_denied` event, and the `-1`/`0` broadcast forms are refused as well. A signal-0 probe of any other process follows the executable rules. Runs without an enforcing capability policy keep the `os.kill` argument contract (`pid <= 0` raises `ValueError`, a positive pid keeps the `kill(2)` semantics, see §16.10), including a real signal to the interpreter itself. POSIX process groups cannot stop a descendant from calling `setsid`; absolute isolation requires the OS sandbox. Children inherit OS limits, timeout supervision and the optional sandbox; ALang children also receive the language-level policy of the run that started them as a locked baseline through `AL_INHERITED_OPTIONS`, packed single-file apps read the channel as well (see the environment variable section above), and non-ALang children do not inherit language-level capability semantics.
- **Structured runtime events and diagnostics**: `--event-fd=<fd>` writes versioned JSON Lines events (`schemaVersion: 1`) with type, phase, time, capability/resource, error code, source file/line, coroutine/task source, pid and details. Event types include `policy_effective`, `policy_digest_mismatch`, `policy_narrowed`, `quota_changed`, `capability_denied`, `capability_audit`, `native_call_resident`, `signal_protected`, `budget_exceeded`, `fault_injected`, `exit_forced`, `exit_handler_timeout`, `process_spawn`/`process_spawn_denied`/`process_exit`/`process_signal`/`process_reap_failed`, `sandbox_applied`/`sandbox_failed`, `coro_fault`, `uncaught_exception` and `watchdog_termination`. Human output keeps the compatible `[CAPABILITY-AUDIT]` line; `al run --json` uses the dedicated event channel, keeps the legacy envelope fields and adds `eventSchemaVersion`. The `--event-fd` value is a CRT descriptor of this process (0-2 are its standard streams); on Windows it may also take the form `handle:<value>`, adopting an inheritable Win32 handle as a descriptor — `al run --json` passes its dedicated event pipe in that form on Windows, and an unusable value fails the run. The watchdog supports `--watchdog-dump=full|metadata|off` and `--watchdog-dump-path=<file>` directs the full dump output; `metadata` prints only structured termination information, `off` suppresses the full dump, and verification/sandbox runs disable OS core dumps by default.
- **OS sandbox orchestration**: `--sandbox-os=<policy.json>` reads a versioned platform-neutral policy (`version`, `fs.read/write/deny`, `net: none|loopback|all`, `exec`, `display: true|false`). Policy parse errors (a document that is not valid JSON, a non-object root, an unknown or repeated key, a value of the wrong type, trailing content after the document), an unavailable backend or an unexpressible constraint fail immediately instead of silently running unsandboxed. macOS uses a Seatbelt sandbox profile; Linux uses the Landlock filesystem subset (the ruleset size follows the running kernel's ABI version, kernel 5.13 or newer with the landlock LSM enabled in the boot-time `lsm=` list, otherwise every policy fail-closes; newer fields described by the libc headers do not fail the ruleset creation), and with `net: none` a seccomp filter denies the creation of any socket outside the Unix domain (kernel 3.5 or newer), with Landlock's TCP rules layered on top from ABI v4 (kernel 6.7); `fs.deny` and an executable allowlist cannot be expressed on Linux and make the policy fail closed, and `net: all` imposes no network restriction; under `net: none` the `al verify` control channel must use the Unix-socket or stdio form, and Unix-domain listener binds and outbound connects keep working under `net: none` (the macOS profile grants the Unix-domain outbound and bind operations explicitly, aligning with the Linux seccomp filter that denies only the socket families outside AF_UNIX). `net: loopback` allows listeners and connections on the loopback addresses and denies everything else: macOS expresses it with the `localhost:*` filters (the SBPL ip filter accepts only `*`/`localhost`/IPv4 literals; `localhost` covers 127.0.0.1 and `::1` alike, so the IPv6 loopback is allowed as well; binding the wildcard address still succeeds, but the inbound and outbound filters confine reachable peers to the loopback); Linux's Landlock network rules are TCP-port based and cannot scope by address, so `net: loopback` is expressed through namespaces instead: before the policy applies, the process enters a new user namespace and a network namespace owned by it, the sandbox holds nothing but the loopback interface and every address outside it is unreachable; Unix-domain sockets and the standard descriptors are unaffected, loopback TCP does not cross the namespace boundary, so the control channel between host and sandbox uses the Unix-socket or stdio form in this mode; a host that does not allow unprivileged user namespaces fails closed with the reason. Windows containers block loopback by default; when the launcher token is elevated it enrolls the loopback exemption of the container identity for the run and removes the enrollment when the run ends, and a launcher without that token fails closed with the elevation requirement. The `display` grant carries the minimal desktop-display access: on macOS the WindowServer mach lookups are explicitly denied without the grant (window paths beyond offscreen creation become unavailable) and restored with it; on Linux the grant adds the X11 (`/tmp/.X11-unix`) or Wayland (`XDG_RUNTIME_DIR`) socket directories to the readable set and fails closed when the environment configures no display server; on Windows the launcher writes the container identity's ACEs into the window-station and desktop DACLs (revoked at exit) and fails closed when they cannot be written. The `policy_effective` sandbox object records the `net` and `display` grants and the policy digest covers them. Terminal-device access belongs to the verification contract: the macOS profile keeps the tty file-ioctl grant always on (a terminal program the host runs in a pty enters raw mode through it) plus write access to the pty device nodes (a sandboxed process allocating its own pty). Unsupported platforms/constraints report an explicit error. Windows uses an AppContainer plus a job object (Windows 10 or newer): the process given `--sandbox-os` becomes a launcher that first grants the policy paths to the sandbox identity (`fs.deny` entries become explicit deny ACEs and write paths also get a Low integrity label), then relaunches the interpreter inside the container with the same command line; the relaunched process verifies its own token before running script code, every child inherits the container, the whole tree dies with the launcher through the job object, and a normal launcher exit revokes the granted entries. An executable allowlist cannot be expressed on Windows and fails the run; `net: none` is the container default, `net: all` adds the outbound network capabilities while loopback stays blocked by the container, and no interactive terminal is available inside the container. On macOS `/bin/sh` is a launcher that execs `/bin/bash` as the real shell, so an executable allowlist has to name the implementation as well. `--permission-broker=<local socket>` connects a host policy proxy; every allow decision is queried and broker loss denies and terminates. Sandboxing and brokering only orchestrate/fail closed; containers, credential isolation and host egress remain deployment responsibilities.
- **Permission broker wire protocol**: `--permission-broker=<path>` connects to a Unix domain stream socket on POSIX or opens a named pipe on Windows (`\\\\.\\pipe\\<name>`, read and written as a byte stream). Messages are one JSON object per line, each terminated by a newline, and no message exceeds 4096 bytes. Handshake: the run sends `{"type":"hello","schemaVersion":1,"pid":<pid>,"policyDigest":"<effective policy digest>"}`; the broker answers with one line that contains `"ok":true`, `"ack":true` or `"decision":"allow"` to accept, `"ok":false` or `"decision":"deny"` to reject, and anything else counts as unacknowledged; an answer carrying `policyDigest` must echo the digest of the run. The handshake and every decision wait at most 2 seconds for an answer; a timeout counts as a failure. A failed handshake exits the run immediately with a non-zero status and a `broker_lost` event whose `status` is `broker_failed`. Decision request: for every call the static policy allows, the run sends `{"type":"request","capability":"<name>","resource":"<resource>","pid":<pid>}`, one request at a time per process; the broker answers with one line whose `decision` is `allow` to proceed, `audit` to record an audit line and proceed, and any other value denies the call with a `CapabilityError`. Calls the static policy already denies are not sent to the broker. A failed write, a closed connection, a timed-out answer or an oversized answer during the run means the broker is lost: `broker_lost` and `capability_denied` events are recorded and the process exits with status 125. `capability` uses the capability names of §20.3, and every host variable a managed child inherits is requested as `env.read` as well.
- **Capability scan**: `al --capability-scan` follows the full transitive import graph and emits `schemaVersion`, `complete`, `entry`, `capabilities` (capability, source, relative file, line), `nativeModules`, `missingDependencies` and `diagnostics`; it never executes scripts or auto-grants, marks `complete:false` with a non-zero exit on missing dependencies/lex errors, and emits only relative file names without host absolute paths.
- **Fault injection**: `--fault-inject=op:target:errno[:count[:windowMs]]` (rules separated by `;`) injects deterministic system errors for matching operation/target/count (for example `fs.write:/path:28:1`); the optional `windowMs` confines a rule to a time window measured on the injected clock: a verification run retires the rule exactly when the virtual time crosses the window, and elapsed real time does not count. It is disabled unless configured, runs after the capability gate, surfaces as the matching system exception class and emits a `fault_injected` event distinct from `CapabilityError`.

---

## 21. The ALang Implementation and Runtime Architecture

This section describes the implementation architecture: the compilation pipeline, the execution model, value representation, memory management, and just-in-time (JIT) compilation.

### 21.1 The Compilation and Execution Pipeline

An ALang program executes through the classic four-stage pipeline lexing → parsing → bytecode compilation → VM interpretation:

```
source (.al)
  -> Lexer (lexing, producing a token stream)
  -> Parser (parsing, producing an AST)
  -> Compiler (bytecode compilation, producing Code objects + an InstCall sequence)
  -> Bytecode Optimization Passes (post-compile optimization: instruction fusion/specialization)
  -> VM (a stack-based bytecode interpreter executing the InstCall sequence)
```

Stage responsibilities:

| Stage | Input | Output | Main work |
|------|------|------|----------|
| Lexer | an `.al` source file or code string | a token stream (with indent-level tracking, auto-inserting `}` to close blocks) | lexing, keyword/operator/literal recognition, indent-block closing |
| Parser | the token stream | the AST | recursive-descent parsing, building expression/statement/function/class/graph nodes |
| Compiler | the AST | `Code` object arrays + the `InstCall` sequence | visitor traversal of the AST, symbol/constant pool construction, bytecode generation |
| Pass Manager | `Code` objects | optimized `Code` objects | 15 post-compile optimization passes (instruction fusion, type specialization, table below) |
| VM | the `Code` objects | the program's results | stack-based bytecode interpretation, GC, exception handling, coroutine scheduling |

The post-compile optimization passes (15, in execution order):

| # | Pass | Fusion | Fused/specialized instructions | Effect |
|---|------|----------|----------|------|
| 1 | IncLocalFusion | 4 → 1 | `IncLocalInt`/`IncLocalFloat`/`IncLocal` | `LoadLocal+LoadConst+BinaryAdd+StoreLocal` → one increment instruction |
| 2 | ArithAugLocalFusion | 4 → 1 | `DecLocalInt`/`MulLocalInt`/`DivLocalInt` | compound assignment of a local with a constant (`-=`/`*=`/`/=`) |
| 3 | CompareLocalLocalFusion | 4 → 1 | `CompareLocalLocalJumpFalse` | two-local comparison + conditional jump |
| 4 | CompareJumpFusion | 4 → 1 or 2 → 1 | `CompareJumpTrue`/`False`/`CompareLocalConstJumpFalse` | compare+jump fusion, skipping the intermediate bool Slot |
| 5 | BinaryConstFusion | 2 → 1 | `BinaryAddConst`/`BinarySubConst`/etc. | `LoadConst+BinaryOp` → a constant binary operation |
| 6 | ReturnFusion | 2 → 1 | `LoadLocalReturn`/`BinaryAddReturn` | return-value load fused with return |
| 7 | ArithLocalFusion | 4 → 1 | `ArithAddLocal`/`ArithSubLocal`/etc. | two-local arithmetic + store back |
| 8 | TailCallOptimization | 2 → 1 | `TailCallSelf` | a self-recursive tail call → reuses the current frame |
| 9 | StoreLocalFast | 1 → 1 | `StoreLocalFast` | in-function StoreLocal → skips the module-object check |
| 10 | AttrImmFusion | 1 → 1 | `LoadAttrImm`/`StoreAttrImm` | `LoadAttr`/`StoreAttr` → an inlined flat attr index |
| 11 | TypeSpecializeBinary | 1 → 1 | `BinaryAddInt`/`BinarySubInt`/`BinaryMulInt`/`BinaryModInt` | type-stack tracking specializes generic binary ops to int versions |
| 12 | CallMethodImmFusion | backtracking fusion | `LoadLocalCallMethodImm` | `LoadLocal+[args]+CallMethodImm` → one fused instruction |
| 13 | LoadLocalAttrImmFusion | 2 → 1 | `LoadLocalAttrImm` | `LoadLocal+LoadAttrImm` → one fused instruction |
| 14 | LoadLocalStoreAttrImmFusion | backtracking fusion | `LoadLocalStoreAttrImm` | `LoadLocal+[value]+StoreAttrImm` → one fused instruction |
| 15 | LoadAttrReturnFusion | 2 → 1 | `LoadAttrReturn` | `LoadAttrImm+ReturnVal` → one fused instruction |

The pass order is fixed by `Compiler::BuildDefaultPassPipeline` (`compiler.cc:150-187`); longer-matching passes must run before shorter ones that could consume the same instructions (e.g. `ArithAugLocalFusion` before `BinaryConstFusion`). When any pass reports `changed=true`, all analysis results invalidate and everything reruns.

### 21.2 The Execution Model

ALang's main execution engine is a stack-based bytecode interpreter.

Execution characteristics:

- Interpreted: the VM interprets bytecode directly, with no ahead-of-time machine-code compilation
- Stack architecture: each function call has a Frame containing an operand stack (`slots`) and local variables (`vars`)
- Computed-goto dispatch: under GCC, dispatch uses `goto *dispatch_table[instType]`, about 15-25% faster than switch/case; other compilers fall back to switch/case
- Coroutine slice scheduling: the VM switches coroutines on a 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`) with no instruction cap per slice, supporting cooperative scheduling across blocking I/O; a nested native callback over-consuming its budget yields immediately at the next slice boundary
- Instruction-pointer caching: `ip_`/`ipEnd_` point directly into the current instruction array, avoiding triple indirection
- Inline caches: LoadName/StoreName cache in an `unordered_map<(codeIndex<<32)|pc, ...>`, skipping scope-chain walks on hits
- The self-recursion fast path: a CallDirect whose target equals the current function reuses the Frame, avoiding PushFrame/PopFrame costs

Instruction format (InstCall):

```c
struct InstCall {
  Inst inst;         // the instruction-type enum (64 base + 38 optimized = 102, plus the Inst_End sentinel)
  ssize_t offset;    // the operand: a constant-pool index, a jump target, bit-packed multi-fields, etc.
  ssize_t lineno;    // the source line number
  int colStart;      // the column start (-1 = unknown)
  int colLen;        // the column length (-1 = unknown)
};
```

`offset` encodes different meanings per instruction type; optimized instructions often bit-pack several fields:

| Instruction | offset encoding |
|------|-------------|
| `LoadConst`/`LoadLocal`/`StoreLocal` | a plain index |
| `CallDirect` | `(codeIndex << 32) | argc` |
| `CallDirectLocalConstSub` | `(codeIndex << 32) | (localIndex << 16) | constIndex` |
| `IncLocalInt` | `(localIndex << 16) | constIndex` |
| `CompareLocalConstJumpFalse` | `(compareOp << 56) | (localIndex << 40) | (constIndex << 24) | jumpTarget` |
| `ArithAddLocal` | `(a << 16) | b` (a, b are local indices) |

### 21.3 Value Representation (Slot)

All ALang runtime values use NaN-boxing: type tags live in the NaN mantissa bits of an IEEE 754 double, and the whole Slot occupies only 8 bytes.

```cpp
// The Slot stores the value + type tag in a uint64_t (8 bytes)
// The high 16 bits (48-63) = the type tag
// The low 48 bits (0-47) = the value data (or a pointer)
//
// The Int encoding (inline, kTagInt = 0xFFFC << 48):
//   the value = a 48-bit signed integer (two's complement), range [-2^47, 2^47-1] ~ [-1.4e14, 1.4e14]
//
// The Int encoding (heap-boxed, kTagInt64Box = 0x7FFC << 48):
//   an int64 beyond the inline Int47 range boxes automatically: the low 48 bits =
//   a GcBytes pointer (48-bit masked); GcBytes.data holds the full 8-byte int64
//   (range [-2^63, 2^63-1]). The boxed value is GC-reference-counted and takes
//   part in the ordinary copy/destruction lifecycle.
//
// The Double encoding:
//   when the value is a canonical NaN (an IEEE 754 NaN whose high 16 bits match a
//   known tag like kTagInt), it decodes as Int/Object/etc.; otherwise it reads
//   directly as an IEEE 754 double. Hardware-generated NaNs canonicalize to 0x7FF8,
//   guaranteeing 0x7FFC (kTagInt64Box) stays unique.
//
// The Object/Ptr encoding (kTagObject = 0xFFF1 << 48):
//   the low 48 bits = the object pointer (the actual address & the 48-bit mask)
```

The NaN-boxing layout:

```
 63  62  61  60  59  58  57  56  55  54  53  52  51  50  49  48  47 --- 0
+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---------+
| tag (16 bits) ...                                                       |
+------------------------------------------------------------------+------+
                                                                    ^ value/pointer
```

`kTagInt` = `0xFFFC << 48` — the integer tag. The value is a 48-bit signed integer (two's complement).
`kTagObject` = `0xFFF1 << 48` — the object pointer. The value is the actual pointer & the 48-bit mask, restored by the mask on decode.

The integer range (dual representation: inline Int47 + heap box):

Inline integers encode in the low 48 bits (bit 47 the sign), directly representing:

$$-2^{47} \leq n \leq 2^{47}-1 \quad (\approx -1.4 \times 10^{14} \text{ ~ } 1.4 \times 10^{14})$$

Beyond that, integers switch automatically to the heap-boxed representation (`kTagInt64Box`): the Slot's low 48 bits point at a GC-managed `GcBytes` holding the full 8-byte int64, so `int`'s full value range is:

$$-2^{63} \leq n \leq 2^{63}-1$$

Key behaviors:

- Transparency: inline/boxed is fully transparent at the language level. Assignment, argument passing, container storage, and equality (value equality, independent of encoding) all handle it automatically, and `type()` always returns `"int"`
- Exact arithmetic: int64 add/subtract/multiply wrap in two's complement (`INT64_MAX + 1 == INT64_MIN`); division and modulo truncate toward zero, and `INT64_MIN % -1 == 0` (the hardware trap is avoided)
- GC lifecycle: boxed values are protected by both reference counting and mark-sweep, safe in containers, globals, and stack frames
- The JIT safety boundary: when a trace compiles arithmetic/stores whose results exceed Int47, or encounters a boxed value, it side-exits back to the interpreter (both x86 and arm64 carry the tag guard and shl/sar range checks) and never truncates
- Literals support the full int64 range too (including `9223372036854775807` and `-9223372036854775808`)

The tag table (the `vm.h` TagValue enum; all pointer payloads are the actual pointer & the 48-bit mask `kPtrMask`, restored by the mask on decode):

| Tag (bits 48-63) | Main-tag enum | Value range (bits 0-47) |
|---------------------|-----------|-------------------|
| `0xFFF0` | `kTagMisc` | a sub-tag (bits 47:44) + payload (bits 43:0): void / bool / ops / intrinsic / native_class and other non-pointer values |
| `0xFFF1` | `kTagObject` | `Object*` (list/dict/set distinguished by the Object's data pointer) |
| `0xFFF2` | `kTagString` | `GcString*` |
| `0xFFF3` | `kTagFunction` | `CallableExt*` (functions) |
| `0xFFF4` | `kTagGraph` | `CallableExt*` (graphs) |
| `0xFFF5` | `kTagClass` | `CallableExt*` (classes) |
| `0xFFF6` | `kTagNativeFunc` | `NativeFuncExt*` (native module C functions) |
| `0xFFF7` | `kTagCoro` | `HeapFrame*` (coroutine frames) |
| `0xFFF8` | `kTagException` | `ExceptionInfo*` (exception metadata) |
| `0xFFF9` | `kTagTypeType` | `GcString*` (type descriptors) |
| `0xFFFA` | `kTagPtr` | `void*` (raw opaque pointers) |
| `0xFFFB` | `kTagTensor` | `void*` or `Object*` (tensor data) |
| `0xFFFC` | `kTagInt` | an inline 48-bit signed integer (Int47, bit 47 the sign) |
| `0x7FFC` | `kTagInt64Box` | `GcBytes*` (the box holds the full int64) |
| `0xFFFD` | `kTagInternedString` | `GcString*` (an interned string, a borrowed reference, no GcRef/GcUnref) |
| `0xFFFE` | `kTagBytes` | `GcBytes*` |
| `0xFFFF` | `kTagIterator` | `Iterator*` (lazy iterators) |
| non-NaN | — | an IEEE 754 double (SlotFloat) |

> module has no "main tag" — a module is a `kTagObject`-pointed `Object` (the `"module"` from `type()` is a derived distinction).

Design points:

- NaN-boxing: the Slot is only 8 bytes, encoding non-float types in the IEEE 754 NaN mantissa region — cache-friendly with cheap value passing
- The dual Int47-inline + heap-box representation: the common range (list indices, counters, ordinary math) stays inline with zero heap allocation; beyond it boxes automatically into a full int64 with no precision loss (never converting to float)
- GC reference counting: the Slot's copy constructor/destructor automatically call `GcRef`/`GcUnref` to manage GC objects' reference counts (int64 heap boxes included)
- The public API: the external C API uses the `LangSlot` with a `strLen` byte-length tail field (an explicit tag + union; string slots carry embedded NULs by length), converted both ways with the internal 8-byte `Slot` via `ConvertVmSlotToLangSlot`/`ConvertLangSlotToVmSlot`

The SlotType enum (`vm.h`):

| SlotType | The `.name` string | Purpose |
|---------|----------------|------|
| `SlotInvalid` | `"invalid"` | sentinel: uninitialized or invalid |
| `SlotFunction` | `"function"` | user-defined functions (a Code reference) |
| `SlotGraph` | `"graph"` | graph definitions (tensor computation graphs) |
| `SlotClass` | `"class"` | class objects (instantiable Code) |
| `SlotModule` | `"module"` | an imported module's namespace object |
| `SlotObject` | `"object"` | object instances (with optional listData/dictData/setData) |
| `SlotBool` | `"bool"` | booleans |
| `SlotInt` | `"int"` | integers: inline Int47 or boxed int64 (the dual representation) |
| `SlotFloat` | `"float"` | IEEE 754 doubles |
| `SlotString` | `"str"` | GC-managed strings (a GcString pointer) |
| `SlotBytes` | `"bytes"` | byte strings (a GcBytes pointer) |
| `SlotPtr` | `"ptr"` | raw `void*` pointers (no GC) |
| `SlotTensor` | `"tensor"` | tensors (the computation-graph runtime) |
| `SlotVoid` | `"void"` | the no-value marker |
| `SlotOps` | `"ops"` | the tensor operator module (`ops.matmul` etc.) |
| `SlotIntrinsic` | `"intrinsic"` | built-in function references |
| `SlotTypeType` | `"type"` | the type descriptor returned by `type()` |
| `SlotCoro` | `"coro"` | coroutine handles (`co Func()`'s return value) |
| `SlotNativeFunc` | `"native_func"` | C functions in native modules |
| `SlotException` | `"exception"` | exception info (metadata at catch time) |
| `SlotNativeClass` | `"native_class"` | native classes (e.g. `Exception`) |
| `SlotIterator` | `"iterator"` | lazy iterators (the iter/next protocol) |

The `type(x)` built-in returns a `SlotTypeType` value whose `.name` is the third column above. `SlotObject` refines within `type()` by its `listData`/`dictData`/`setData`/`classCodeIndex` fields, returning `"list"`/`"set"`/`"dict"`/`"class"`/`"module"`.

Numeric and resource limits:

| Item | Limit | Notes |
|------|------|------|
| int range | -2^63 ~ 2^63-1 (the full int64) | Int47 inline [-2^47, 2^47-1], beyond which it heap-boxes automatically (`kTagInt64Box`); arithmetic wraps in two's complement |
| float precision | IEEE 754 double (53 significant bits) | range ±1.8×10^308; NaN/Inf included |
| Max line length | none | the lexer's `getline` buffers lines dynamically (the 4096 cap came from an early fixed-size buffer and no longer exists; `tests/lexer/test_long_string_line.al` pins the fact) |
| Expression/block nesting depth | 1000 by default (`AL_PARSE_DEPTH` tunable) | the parser's recursion cap; exceeding it is the compile error `nesting too deep (limit N)` (see §19.7) |
| Function recursion depth | 10000 by default (`AL_RECURSION_LIMIT` tunable) | the VM frame depth (entry frame included); exceeding throws a catchable RuntimeError (see §19.7) |
| Initial call-stack capacity | 64 frames | `frameStack_` starts at 64, doubling on overflow |
| String length | none | bounded by GC memory |
| List size | none | bounded by GC memory |
| Max locals per function | none | bounded by the symbol-pool index range |
| Max constants per function | none | bounded by the constant-pool index range |
| Max JIT trace length | 1024 IR nodes | `kMaxTraceLength` (see §21.6.8) |
| Coroutine time slice | a 2ms wall-clock budget (no instruction cap) | `kCoroSliceTimeBudgetMs` (see §14.3); the instruction-count budget exists only in stress mode (`AL_CO_SCHED_STRESS`, see §19.7) |
| GC default threshold | 100000 allocations | `gc.h` (the GcCollector constructor), tunable (see §19.2) |

### 21.4 Stack Frames

Each function call has a Frame holding the operand stack, locals, and execution state:

```c
struct Frame {
  CodeType type;                   // CodeBlock/CodeFunction/CodeGraph/CodeClass/CodeModule
  size_t code;                     // the index into codes_
  size_t pc;                       // the program counter
  SlotStack slots;                 // the operand stack (a fixed-capacity stack with preallocated slots)
  std::vector<Slot> vars;          // locals (index = the symbol-pool index)
  std::unique_ptr<std::unordered_map<std::string, Slot>> names;           // module-level name storage (allocated on demand)
  std::unique_ptr<std::unordered_map<std::string, ssize_t>> symbolIndex;  // name -> variable index (allocated on demand)
  Upvalue **upvalues;              // the closure's upvalue pointer array
  Slot retainedCallable;           // the callee slot's liveness anchor (keeping a temporary closure alive after the stack pops)
  Object *moduleObject;            // the module namespace object
  bool returnModuleToCaller;       // the module-frame return-semantics marker
  bool cacheModule;                // the module-cache marker
  std::unique_ptr<std::unordered_map<std::string, Slot>> initializerOverrides;       // class initializer overrides (allocated on demand)
  std::unique_ptr<std::unordered_set<std::string>> usedInitializerOverrides;         // consumed overrides (allocated on demand)
  const InstCall *instsBase;       // the cached instruction-array base pointer
  size_t instsCount;               // the cached instruction count
  size_t numVars;                  // the cached symbol count
  size_t numArgs;                  // the cached argument count
  std::unique_ptr<std::vector<size_t>> returnStack;  // the self-recursion return-address stack (allocated on demand)
  std::unique_ptr<std::vector<Slot>> savedVars;      // locals saved for self-recursion (allocated on demand)
};
```

The frame pool: Frames live in a preallocated `std::vector<Frame> frameStack_` (64 slots initially, doubling on overflow). `PushFrame` reuses existing slots (calling `clear()` to empty the vectors), avoiding repeated Frame allocation/free.

### 21.5 Garbage Collection

> This section is the implementation view. The language-level memory
> semantics, cycle-breaking mechanisms, the `gc` module contract and leak
> governance live in §17.

ALang's memory reclamation makes reference counting (RC) the only production reclamation path, with the collectors as opt-in components (`AL_GC_MODE` three-value selection, see §19.2):

- Reference counting (the main path): `GcRef`/`GcUnref` free objects immediately at refcount 0 (a cascading destroy: finalizer → child-slot release → memory back to the slab). The vast majority of objects (all non-cyclic garbage included) are reclaimed by the RC path
- `rc` (the default): pure RC. Candidate capture and both collectors are off and every reclamation round degrades to the drain-only body; a refcount>0 cyclic island is retained until process exit, surfaced by the `AL_GC_STATS` `report`/`preserve`/`strict` tokens (the island report goes to the dump directory, not to stderr)
- The candidate-based cycle collector (`cycle`, production opt-in): a trial-deletion cycle collector using "step-down without zeroing" (rc 2→1) as its candidate signal, reclaiming only refcount>0 cyclic islands and never freeing a non-cyclic object with rc>0 — the GC strictly degenerates into a cycle backstop. The newborn network (birth pin + barrier prune, shared by the rc and cycle modes) covers half-constructed temporaries; embedded-host teardown is gated by the host-teardown guard (`SetEmbedTeardown`). The weak-holding audits are complete: the stdout cooperative-write slack, extern shadows, and other borrowed windows now hold real references, with candidate snapshots clearing flags before release
- Mark-sweep (`full`, the forensics mode): the global mark-sweep, reclaiming all unreachable objects (cycles included) and ignoring refcount during sweep. Retained as the leak-detection/forensics backstop (the mem_suite leak verdicts always use it); the production path never depends on it
- Container data substructures hold real references: an Object's listData/dictData/setData `GcRef` on attach and defer detachment through `DeferDataChildRelease` to the next safepoint round (the borrowed-reference window stays valid, matching the old orphan-sweep lifecycle model)
- The newborn network (rc/cycle modes): an object born in `GcNew` carries a collector-held birth pin; the first real reference releases the pin via the ticket mechanism; a never-referenced newborn retires its flag and accounting at the round barrier's prune, with the object itself kept until the VM teardown frees everything — native handoff borrow windows (module-API LangSlot holders, non-participant I/O threads) have no reference-counting edge, making destruction unsafe; the retained volume is bounded (only the mid-construction throw paths), and a late first reference releases the pin normally via entry erasure

GC trigger conditions:
- Every heap allocation (`GcNew<T>`) increments `allocCount_`
- When `allocCount_ >= gcThreshold_`, a safepoint-barrier collection round is requested
- The default threshold is `100000` and the default growth factor `2.0` (`gc.h`, the GcCollector constructor)

The adaptive threshold algorithm (`AdjustThreshold`, `gc.cc`):
- After each `Collect()`, `gcThreshold_ = liveCount * growthFactor_` (minimum 100)
- `liveCount` is maintained incrementally by RegisterObject/FreeObject (O(1), no whole-heap walks)
- The growth factor is overridable via `AL_GC_GROWTH` (see §19.2)

Fixed-threshold mode: setting `AL_GC_THRESHOLD` disables adaptive growth and uses a fixed threshold — for workloads needing predictable GC behavior (see §19.2).

Round shapes (dispatched by `AL_GC_MODE` inside the safepoint barrier, see §14.3/§19.2):
- rc mode / the drain-only round: newborn prune + retiring container buffers (SlabAlloc deferred frees) + data-substructure pin releases — allocator churn no longer demands a full collection; in rc mode every reclamation request takes this shape
- The cycle-collector round (cycle mode): newborn prune + candidate subgraph trial deletion
- The forensics round (full mode): full mark-sweep (explicitly selected by `AL_GC_MODE=full`)

Deferred GC: with `gcDisableCount_ > 0` GC is deferred (`gc.cc`). The GC switch is a VM-internal C++ method (`EnableGC`/`DisableGC`, paired with the `GcGuard` RAII guard) and is not in the native module C API (`LangModuleApi`) — native modules cannot control GC directly. During deferral allocations still count `allocCount_`, but `Collect()` does not fire until `gcDisableCount_` returns to zero.

GC cannot be forced from ALang: there is no `gc.collect()` built-in or module. GC fires only automatically when allocations reach the threshold.

The object types GC manages:

| Type | GcType enum | Description |
|------|-------------|------|
| Object | GcType_Object | class instances/containers (with optional listData/dictData/setData) |
| GcString | GcType_String | GC-managed strings |
| List | GcType_List | the list's underlying data |
| Dict | GcType_Dict | the dict's underlying data |
| Set | GcType_Set | the set's underlying data |
| GcBytes | GcType_Bytes | byte strings / int64 box payloads |
| HeapFrame | GcType_HeapFrame | coroutine frames (with the full call stack) |
| ExceptionInfo | GcType_ExceptionInfo | exception metadata |
| Iterator | GcType_Iterator | lazy iterators |

Key GC design decisions:

- The GcHeader must be the first field: every GC-managed struct's first member is a `GcHeader` (refcount, type, marked, prev/next links), making `reinterpret_cast<GcHeader*>(obj)` safe
- The destruction path cascades child releases: at RC-zero destruction, `UnrefChildSlots` `GcUnref`s each child slot then clears it (function/graph/class slots expose only weak module back-pointers and are not unref'd). `ClearChildSlots` (reference-free clearing) is used only by `ReleaseAll`'s exit batch
- The string pool (GcStringPool): `Intern()` maintains string uniqueness in a hash table — the first Intern allocates `GcNew<GcString>` and later ones return the cached pointer. The intern pool never expires (a GC root) and serves only compile-time constants and identifiers/names; runtime data strings (f-string interpolations, `str()`/`repr()`, `readLine`/`readRaw`, native module returns, etc.) always allocate uniquely via `StoreUnique` and are GC-reclaimed when unreachable, never entering the intern pool
- The single-character cache: `singleCharCache_[128]` pre-interns ASCII 0-127, avoiding the hash lookup + GC allocation in `str[i]` subscript access

The weak-reference protocol (WeakRef registry): `weakref()`, the four weak containers and class-body `weak` attributes share one sharded registry (target header → intrusive WeakRefData chain); every structural mutation and the upgrade's validation run under the target's shard lock, and the weak-side payload holds no refcount unit:

- Attach / upgrade: building a weak reference links the node under the target's header and sets `kWeakReferedBit` (only then does FreeObject take the clearing path); a read (`get()` / weak-attr unwrap / weak-container resolution) validates under the shard lock and hands the caller one unit via `fetch_add` — an upgrade is declined once the dying flag is up or the rc has reached zero, so a condemned object can never be resurrected
- Synchronous clear: the destroy path raises `kWeakDyingFlag` before cascading, and nulls every node pointing at the target (erasing the registry entry) before the cascade — weak-side death reads are synchronous, not deferred to any later collector round; a dying `WeakRef` payload unlinks itself before its memory is recycled
- Interned exemption: interned strings are immortal (GC roots), never enter the registry and need no unit handover; weak reads return them directly
- The three forms: `weakref()` / `weak` attributes attach a WeakRef-shaped payload (a `weak` attribute slot stores the wrapper object and reads unwrap it, see §7.1.2); weak containers wrap their weak sides into the same shape of wrapper objects stored in an inner plain dict/set, prune dead entries lazily on access/`len()`, and iterate over a live snapshot with `iter()` (see §15.5)

### 21.6 Just-In-Time Compilation

On top of the bytecode interpreter ALang implements a trace-based JIT, using the LuaJIT/PyPy-style trace recording + type specialization + guard model, compiling hot loops to native machine code at runtime. The JIT code lives in `lang/c/jit/`, supporting x86-64 and ARM64.

#### 21.6.1 Architecture Overview

The JIT's core idea: collect type information at runtime and compile hot loops to native machine code. Compared with interpretation, JIT-compiled code eliminates:
- The per-instruction type-tag checks and type dispatch
- Slot push/pop (JIT values live directly in CPU registers)
- `GcRef`/`GcUnref` reference-count operations (locals within the JIT scope need no refcounting)
- The dispatch loop itself (computed goto / switch/case)

The JIT source layout (in `lang/c/jit/`):

| File | Role |
|------|------|
| `arch.h` | compile-time CPU architecture detection, defining `JIT_ARCH_X86_64` / `JIT_ARCH_ARM64` / `JIT_ARCH_NONE` |
| `ir.h` / `ir.cc` | the JIT IR: the `IrOpcode` enum and the `IrNode`/`IrRef`/`SideExit`/`Trace` structs |
| `trace_recorder.h` / `.cc` | the `TraceRecorder` class translating VM instructions into SSA-form IR (~2100 lines) |
| `trace_compiler_arch.h` / `.cc` | architecture dispatch: choosing the x86 or ARM64 backend per `JIT_ARCH_*` |
| `trace_compiler.h` / `.cc` | the x86-64 backend code generator (~1500 lines) |
| `trace_compiler_arm64.h` / `.cc` | the ARM64 backend code generator (~1150 lines) |
| `x86_emitter.h` / `.cc` | the x86-64 raw byte emitter (no external assembler dependency) |
| `arm64_emitter.h` / `.cc` | the ARM64 32-bit instruction word emitter |
| `jit_runtime.h` / `.cc` | runtime helpers: the side-exit handler and the attr/subscript/method/new-object helpers |

The record → compile → execute pipeline:

```
the VM interprets bytecode normally
  -> a Jump's back-edge count passes kHotThreshold = 1000 (hot detection)
  -> IsJitTraceableLoop() pre-scans the loop body (unsupported instructions mark it untraceable immediately)
  -> trace recording mode begins
  -> each executed bytecode instruction translates synchronously into an SSA IR node
  -> guards (runtime type-check conditions) embed into the IR
  -> the trace ends (back at the loop head) -> Finish()
  -> CompileTrace() dispatches by architecture: x86_64 uses TraceCompiler, ARM64 uses TraceCompilerArm64
  -> backend: last-use analysis -> EmitPrologue (saving callee-saved registers + type guards) -> per-IR-node emit -> EmitSideExitStubs -> PatchGuardJumps -> PatchLoopBackJump -> an mmap RWX page + copying the machine code
  -> installed into jitTraceCache_, keyed by (codeIndex << 32) | loopPc
  -> the next execution of that loop has InstJump jump straight into the JIT native entry
  -> on guard failure JitSideExitHandler returns to the VM interpreter
```

Where the JIT enters: the VM triggers the JIT in two places — the `InstJump` handler (the non-inline path) and the `do_hot_Jump:` label (the hot-instruction fast path) — both detecting back-edges, querying the trace cache, and calling `trace->nativeCode + nativeEntryOffset` directly.

#### 21.6.2 Platform and Architecture Support

The JIT supports two CPU architectures (others fall back to pure interpretation automatically):

| Architecture | Macro | Backend file | Register pool | Status |
|------|--------|----------|----------|------|
| x86-64 | `JIT_ARCH_X86_64` (`__x86_64__` or `_M_X64`) | `trace_compiler.cc` | 8 GP (Win) / 10 GP (Linux) + 16 XMM | fully supported |
| ARM64 | `JIT_ARCH_ARM64` (`__aarch64__` or `_M_ARM64`) | `trace_compiler_arm64.cc` | 25 GP + 16 D | fully supported |
| others | `JIT_ARCH_NONE` | — | — | `CompileTrace` returns nullptr, falling back to the interpreter |

> The GP pool (`kGpRegPool`, `trace_compiler.cc`): Linux uses RAX/RCX/RDX/RSI/RDI/R8/R9/RBP/R12/R14; Windows excludes RSI/RDI (callee-saved and unsaved by the prologue), using RAX/RCX/RDX/R8/R9/RBP/R12/R14. R10/R11/R15 are compiler-reserved (shift/tag constant scratch and the hoisted `kTagInt`) and stay out of the pool.

OS-specific executable-memory handling:

| OS | Mechanism | Location |
|----|------|----------|
| Windows | `VirtualAlloc(... PAGE_EXECUTE_READWRITE)` + `FlushInstructionCache` | `trace_compiler.cc` |
| macOS (Apple Silicon) | `mmap(MAP_PRIVATE|MAP_ANON|MAP_JIT)` + `pthread_jit_write_protect_np(0/1)` toggling W/X | `trace_compiler.cc`, `trace_compiler_arm64.cc` |
| Linux and other Unix | `mmap(PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANONYMOUS)` | `trace_compiler.cc` |

ABI differences:
- The Windows x64 ABI: reserves the 32-byte shadow space (`sub rsp, 0x28` / `0x38`), excludes RSI/RDI from the GP pool (callee-saved), and saves XMM8-XMM15 in the prologue
- The SysV ABI (Linux/macOS x86-64): passes arguments in RDI/RSI/RDX/RCX/R8/R9 with 16-byte stack alignment
- ARM64 AAPCS64: passes arguments in X0-X7; X19-X28 + LR + D8-D15 are callee-saved (`EmitPrologue` saves them)

#### 21.6.3 Traceable Instructions

The trace recorder recognizes the following VM instructions in `RecordInstruction` and translates them to IR. Other instructions (including `try`/`catch`/`throw`/`finally`) trigger `Abort()`, adding the loop to the `untraceable_` set with no retries.

Constants and locals:
- `Inst_LoadConst` (int/float only; strings etc. abort)
- `Inst_LoadLocal` (int/float/object only)
- `Inst_StoreLocal`, `Inst_StoreLocalFast`, `Inst_PopTop`

Binary arithmetic (int/float type-specialized):
- `Inst_BinaryAdd` / `Inst_BinaryAddInt`
- `Inst_BinarySub` / `Inst_BinarySubInt`
- `Inst_BinaryMul` / `Inst_BinaryMulInt`
- `Inst_BinaryDiv`, `Inst_BinaryMod` / `Inst_BinaryModInt`
- the constant-combined variants: `Inst_BinaryAddConst`, `Inst_BinarySubConst`, `Inst_BinaryMulConst` / `*Int`, `Inst_BinaryDivConst` / `*Int`

Fused arithmetic (one VM instruction = local+local+op+store):
- `Inst_ArithAddLocal` / `ArithSubLocal` / `ArithMulLocal` / `ArithDivLocal`
- `Inst_IncLocal` / `IncLocalInt` / `IncLocalFloat` / `DecLocalInt` / `MulLocalInt` / `DivLocalInt`

Comparison and control flow:
- `Inst_CompareJumpFalse`, `Inst_CompareLocalConstJumpFalse`, `Inst_CompareLocalLocalJumpFalse` (compiled to guards)
- `Inst_Jump` (finalizes the trace only when the target is the loop head; other jumps abort)

Subscripts and attribute access:
- `Inst_LoadSubscript` (int/float elements only)
- `Inst_LoadAttr` / `Inst_LoadAttrImm` (int/float attributes only)
- `Inst_StoreAttr` / `Inst_StoreAttrImm`
- `Inst_LoadLocalAttrImm` (fusing local-load + attr-load)*
- `Inst_LoadLocalStoreAttrImm` (fusing local-load + attr-store)*
- `Inst_LoadAttrReturn` (fusing attr-load + return)*

\* The recorder translates these three fused instructions, but they are not in `IsJitTraceableLoop`'s `traceableInsts` whitelist — when the loop body itself contains them, the loop is marked untraceable at the hot-detection stage. They appear only inside inlined method bodies (inlined method instructions are exempt from the loop whitelist — see §21.6.5 method inlining).

OOP / globals / allocation:
- `Inst_LoadGlobal`
- `Inst_NewObject` (constant initializer arguments only; variable arguments abort)
- `Inst_CallMethodImm`, `Inst_LoadLocalCallMethodImm` (method inlining attempted first, falling back to `IR_CALL_METHOD_RUNTIME`)

Instructions that abort: `Inst_ReturnVal` (outside a non-inlined method), `Inst_LoadLocalReturn` (aborting after recording the load), all `try`/`catch`/`throw`/`finally` instructions, string-value operations, direct function calls `Inst_DoCall` / `Inst_CallIntrin`, etc.

#### 21.6.4 IR Design and Type Specialization

The JIT uses a static single-assignment (SSA) intermediate representation: every operation produces one SSA value and guards are side-effect nodes. Type specialization means int and float operations use different IR opcodes (`IR_ADD_INT` vs `IR_ADD_FLOAT`); recording embeds the expected type in `IR_GUARD_TYPE`, and a runtime type mismatch side-exits.

The full IrOpcode enum (`ir.h`):

```c
IR_NOP
// constant loads (type-specialized)
IR_LOAD_CONST_INT, IR_LOAD_CONST_FLOAT, IR_LOAD_CONST_VOID
// locals
IR_LOAD_LOCAL, IR_STORE_LOCAL
// integer arithmetic
IR_ADD_INT, IR_SUB_INT, IR_MUL_INT, IR_DIV_INT, IR_MOD_INT
// float arithmetic
IR_ADD_FLOAT, IR_SUB_FLOAT, IR_MUL_FLOAT, IR_DIV_FLOAT, IR_MOD_FLOAT
// conversions
IR_INT_TO_FLOAT, IR_FLOAT_TO_INT
// unary negation
IR_NEG_INT, IR_NEG_FLOAT
// comparison guards (int and float separated)
IR_CMP_LT_INT, IR_CMP_LE_INT, IR_CMP_EQ_INT, IR_CMP_NE_INT, IR_CMP_GT_INT, IR_CMP_GE_INT
IR_CMP_LT_FLOAT, IR_CMP_LE_FLOAT, IR_CMP_EQ_FLOAT, IR_CMP_NE_FLOAT, IR_CMP_GT_FLOAT, IR_CMP_GE_FLOAT
// guards
IR_GUARD_TYPE,            // a type guard
IR_GUARD_CMP,             // a comparison guard
IR_GUARD_NO_OVERFLOW,     // the integer-overflow guard (defined but unused: EmitGuardNoOverflow has no emit sites — dead code)
// control flow
IR_JUMP,                  // the back-edge to the loop head
IR_SIDE_EXIT,             // the guard-failure exit point
// runtime helper calls
IR_CALL_RUNTIME,          // calls a helper in jit_runtime.cc
IR_LOAD_SUBSCRIPT_INT, IR_LOAD_SUBSCRIPT_INTMODE, IR_LOAD_SUBSCRIPT_FLOAT,  // list subscript reads (int/float/intMode inline-compiled, string/dict via a helper)
IR_LOAD_ATTR, IR_STORE_ATTR,                       // object attribute read/write (direct offsets)
IR_CALL_METHOD_RUNTIME,   // the method-call runtime fallback
IR_LOAD_GLOBAL,           // global loads (a runtime helper)
IR_NEW_OBJECT,            // object instantiation (a runtime helper, reusing the class-init cache)
IR_OPCODE_END
```

JitSlotType (`ir.h`): `JitSlotInvalid`, `JitSlotBool`, `JitSlotInt`, `JitSlotFloat`, `JitSlotString`, `JitSlotObject`. Actual recording accepts only `JitSlotInt`, `JitSlotFloat`, and `JitSlotObject` value operations; string/bool abort at record time. `IR_LOAD_CONST_VOID` is emitted by the recorder and handled by both the x86 and ARM64 backends (void constants participating in stores and other raw-bit-pass scenarios).

A trace-recording and type-specialization example:

For this ALang loop:
```al
while i < n {
    sum = sum + i * 2 - 1
    i = i + 1
}
```

when the VM observes `i`, `n`, and `sum` all as `SlotInt`, the trace recorder produces this IR (already specialized to int):

```
; guards: i is int, n is int, sum is int
v0 = IR_LOAD_LOCAL(2)              ; i (with IR_GUARD_TYPE: type == SlotInt)
v1 = IR_LOAD_LOCAL(0)              ; n (with IR_GUARD_TYPE)
v2 = IR_GUARD_CMP(v0, v1, LT)      ; guard: i < n, otherwise side exit
v3 = IR_LOAD_LOCAL(1)              ; sum (with IR_GUARD_TYPE)
v4 = IR_LOAD_CONST_INT(2)
v5 = IR_MUL_INT(v0, v4)            ; i * 2
v6 = IR_ADD_INT(v3, v5)            ; sum + i*2
v7 = IR_LOAD_CONST_INT(1)
v8 = IR_SUB_INT(v6, v7)           ; sum + i*2 - 1
v9 = IR_STORE_LOCAL(1, v8)         ; sum = result
v10 = IR_LOAD_CONST_INT(1)
v11 = IR_ADD_INT(v0, v10)          ; i + 1
v12 = IR_STORE_LOCAL(2, v11)       ; i = i + 1
IR_JUMP(loop_start)                ; back to the loop head
```

Compiled to machine code, `v0`-`v12` map directly to CPU registers, guards generate compact compare+conditional-jump instructions, and a side exit jumps to the trailing exit stub calling `JitSideExitHandler`.

#### 21.6.5 Optimizations

Method inlining (commits 7c4ec0b3, f2e338d1):

`TryInlineMethod()` (`trace_recorder.cc`) inlines method bodies of <= 15 instructions into the trace, avoiding method-dispatch overhead. Inlinable methods may contain only: `LoadLocal`, `LoadConst`, `LoadAttr`/`*Imm`, `LoadLocalAttrImm`, `StoreAttr`/`*Imm`, `LoadLocalStoreAttrImm`, `ReturnVal`, `LoadAttrReturn`, and `BinaryAdd/Sub/Mul/Div` with their Const/Int variants.

Inlining maps the callee's local 0 to `self` and locals 1..n to the arguments; the state saves before the attempt and rolls back on failure. After successful inlining, `CallMethodImm`'s actual execution is elided via frame-depth skipping (`RecordInstruction` skips all instructions inside the callee frame when `frameDepth_ != entryFrameDepth_`, recording none of them into the IR; runaway is bounded by a `skipInstrCount_` cap).

The class-init vars cache (commits e50e19e1, 7bbb9dbb):

`JitNewObject` (`jit_runtime.cc`) calls `vm->TryUseCachedClassInitVars(classCode)` to reuse the previous class initialization's variable snapshot, skipping re-execution of the class-init bytecode. `BuildClassInitVarsCache()` (`vm.cc`):
- The snapshot copies the raw `data_` (avoiding refcount churn)
- It caches only when every method slot references `cachedPlainMethodClosure` (no free variables) — methods with free variables create a new closure per instantiation, so they do not cache and take the slow path

The free-variable-free method closure cache (commit 4fb8cb50):

`InstDefineFunc` detects methods with no free variables and caches their closure objects. Repeated instantiations of the same class reuse one closure, avoiding repeated allocation.

Instruction fusion during trace recording:

Fused instructions from the VM compiler fuse further into single IR nodes at record time:
- `Inst_LoadAttrImm` / `Inst_LoadLocalAttrImm` → `IR_LOAD_ATTR` (with a flat attr-index constant)
- `Inst_StoreAttrImm` / `Inst_LoadLocalStoreAttrImm` → `IR_STORE_ATTR`
- `Inst_LoadAttrReturn` → handled in `TryInlineMethod` as a fused attr-load + return
- `Inst_LoadLocalCallMethodImm` → method inlining first, falling back to `IR_CALL_METHOD_RUNTIME`
- `Inst_ArithAddLocal/Sub/Mul/Div` → a single local-load + arithmetic + local-store node (`RecordArithLocal()`)

Register reuse and last-use analysis:

- `lastUseGp_` / `lastUseXmm_` maps track each ref's last-using node
- Once a node compiles, an operand whose last use is this node returns its register to `freeGpRegs_` / `freeXmmRegs_` immediately
- `AllocGpReg` / `AllocXmmReg` allocate from the free pools first

Micro-optimizations:

- The SHR-48 type-tag trick: a NaN-boxed Slot's high 16 bits are the type tag; one `shr reg, 48` + `cmp` replaces an AND/TEST/Jcc/OR sequence
- LoadConstInt mov imm32: 32-bit constants use the 5-byte `mov r32, imm32` instead of the 10-byte `mov r64, imm64`
- LoadLocal/LoadSubscriptInt shift decode: a NaN-boxed int decodes via `shl reg, 16` + `sar reg, 16` sign extension; before decoding it runs an Int tag guard (`shr reg, 48` + `cmp 0xFFFC`, side-exiting on mismatch) so a heap-boxed int64 (`kTagInt64Box`) is never misdecoded
- The StoreLocal INT shift trick: `shl rax, 16` + `shr rax, 16` normalizes before OR-ing the tag; before packing it runs an Int47 range check (a `shl 16` + `sar 16` round trip compared against the original, side-exiting on inequality) so an int64 beyond the inline range is never silently truncated (x86 and arm64 implemented alike; `CallMethodRuntime`'s IR_INT argument packing and return decoding carry the same guards)
- The trace-cache data structures: `Uint64FlatMap<jit::Trace*>` and `Uint64FlatSet` (replacing `unordered_map`/`unordered_set`) reduce hash-lookup overhead

#### 21.6.6 Side Exits and Deoptimization

The guard-failure flow:

```
JIT native code executes
  -> a guard (IR_GUARD_TYPE / IR_GUARD_CMP) fails
  -> jumps to that guard's side-exit stub
  -> the stub restores callee-saved registers and loads (codeIndex, pc, exitId) into the argument registers
  -> calls JitSideExitHandler (a C function in jit_runtime.cc)
  -> JitSideExitHandler calls VM::HandleJitSideExit (vm.cc)
  -> HandleJitSideExit:
      - frame_->pc = exit.pc        // restores the interpreter PC to the side-exit position
      - trace->isCompiled = false   // invalidates the trace
      - jitTraceCache_.Erase(key)   // removes it from the cache
      - hotCounters_.Erase(key)     // clears the hot counter (counting restarts)
  -> returns to the VM dispatch loop to keep interpreting
```

Trace invalidation and re-recording: after a guard failure the trace is removed and the loop re-counts. Reaching the 1000 hot threshold again re-triggers `IsJitTraceableLoop`'s pre-scan, and if still traceable it re-records — this time possibly specializing differently from the new type observations.

Permanent fallback (the untraceable set): if recording `Abort()`s (an unsupported instruction, a type mismatch, etc.), the loop key joins `untraceable_` (a `Uint64FlatSet`) and `IsJitTraceableLoop` returns false directly thereafter, never retrying. That loop stays interpreted forever. Every abort logs at error level (the reason, the loop key, the recording position), observable via `AL_LOG_MODULES=jit:info` or the default logs.

The resume-point contract (the reliability of a side exit's restored PC): during compiled execution the interpreter's operand stack is frozen at the loop-head depth (the compiled code receives only `vars` and the `Frame`). A mid-body side exit's restored PC is reliable only if two conditions hold: (1) the bytecode model's stack depth at that PC equals the loop-head depth, otherwise the interpreter pops values never pushed; (2) no compiled-execution-committed statement (a store, a fallback call) sits between the restored PC and the guard, otherwise that statement replays and state silently corrupts (measured: an accumulator gains one per deopt). The attribute-read and div/mod-zero guards choose their resume points via `TraceRecorder::SafeResumePc()`, scanning backwards along the recorded instruction stream; compare-jump guards resume at the structured exit (not taken during recording → the jump target; taken during recording → the fall-through, i.e. `currentPc_` itself — the dispatch loop pre-increments `frame_->pc`, so `currentPc_` is the guarded instruction's own pc plus one).

The FrameStack capacity guarantee: before entering JIT native code the VM ensures `frameStack_` holds capacity for at least 16 more nested frames — a JIT trace can re-enter the interpreter for method calls via `IR_CALL_METHOD_RUNTIME` (the `RunCoroSlice` JIT entry and `HandleJitSideExit`, `vm.cc`).

#### 21.6.7 Controls

The JIT is controlled through CLI options plus the environment-variable escape hatches (`AL_JIT=0` disables trace recording, `AL_JIT_TICK=0` disables the back-edge tick — see §19.7), on by default:

| Flag | Effect | Default |
|------|------|------|
| `-j` / `--jit` | enables the JIT | on |
| `-j=disable` / `--jit=disable` / `-j=0` | disables the JIT, pure interpretation | — |
| `--jit-dump` | dumps the JIT-compiled machine code (hex bytes) + IR to stderr | off |

`lang/cli/options.cc` parses these into `args.jitEnabled` / `args.jitDump`, and `lang/cli/main.cc` applies them to the VM via `vm.SetJitEnabled()` / `vm.SetJitDump()`.

The VM-side state (`vm.h`, the VM class fields):
- `jitEnabled_` (bool, default true)
- `jitDump_` (bool, default false)
- `hotCounters_` (an `unordered_map<uint64_t, uint32_t>`, keyed by `(codeIndex << 32) | pc`)
- `kHotThreshold = 1000` (the hot threshold, a compile-time constant)
- `jitTraceCache_` (a `Uint64FlatMap<jit::Trace*>`)
- `untraceable_` (a `Uint64FlatSet`, the never-retried loop set)
- `jitRecorder_` (a `TraceRecorder*`, non-null while recording)
- `jitRecording_` (bool, true while recording)

Design guarantees:

- With the JIT off, behavior matches the pure interpreter exactly: the VM skips all hot counting, trace recording, and JIT code caching
- With the JIT off, zero extra cost: the dispatch loop's JIT check is a single bool branch, stably predicted
- JIT failure never affects correctness: a guard failure automatically falls back to the interpreter, with results identical to pure interpretation
- Direct performance comparison: run the same program with `-j=disable` to compare JIT on/off

#### 21.6.8 Limitations

The JIT currently does not support the following (loops containing them join `untraceable_` and stay interpreted forever):

Unsupported data types:
- Strings: a string-typed local/attr aborts recording (the recorder's type-check path) — no JIT for string concatenation, slicing, or method calls
- Booleans as operands: `JitSlotBool` appears in the type map but the recorder rejects it in `LoadLocal`
- list/dict/set container operations: only `Inst_LoadSubscript`'s int/float element reads are supported; no `append`/`pop`/`insert`/`keys`/`values` etc.
- tensor: unsupported

Unsupported control flow:
- Exception handling: `try`/`catch`/`throw`/`finally` instructions are absent from `traceableInsts`
- Direct function calls: `Inst_DoCall` and `Inst_CallIntrin` are untraceable (executed only inside inlined methods via frame-depth skipping, recorded into no IR)
- Module-frame loops: a module frame's locals are the module globals; a compiled trace writing only the vars array would bypass attribute synchronization, so module-frame loops are never traced; only loops inside function frames can be JIT-compiled
- Fallback-call results are raw slots: `IR_CALL_METHOD_RUNTIME`'s result is `IR_VOID` (raw slot bits), unknowable at record time. Store consumption is legal (a raw direct store); arithmetic/comparison/attribute-store consumption aborts recording (conservatively correct). Typing the fallback result (int + a tag guard) caused per-round deopt churn and loop-head-window replays after runtime type flips (fixed — see the 19.6.6 resume-point contract)
- `Inst_ReturnVal`: aborts outside a non-inlined method
- Forward jumps: only a back-edge to the loop head finalizes the trace; other jumps abort

Unsupported OOP scenarios:
- Multiple-inheritance attribute remapping: when `RemapAttrFlatIdx`'s result differs from the original flat index it aborts (only a class's own layout is supported; inherited remapping is not)
- Nested attribute chains in inlined methods: `self.foo.bar` aborts (the attr check would target the wrong object)
- Non-self attribute access in inlined methods: `obj.id != objRef.id` aborts
- Methods with free variables: `BuildClassInitVarsCache` rejects non-`cachedPlainMethodClosure` methods, taking the slow path
- NewObject's non-constant arguments: `JitNewObject` supports constant initializer arguments only; variable/expression arguments abort

Structural limitations:
- The max trace length: 1024 IR nodes (`kMaxTraceLength`)
- Register pool capacity: x86_64 8 GP (Windows) / 10 GP (Linux) + 16 XMM; ARM64 25 GP + 16 D. Exhaustion sets `compileFailed_ = true` and returns nullptr, falling back to the interpreter
- Only hot loops are traceable: no straight-line code or function-level traces
- The monomorphic assumption: `IR_LOAD_ATTR` carries no class guard, so a trace is valid only for the class layout observed at record time; mixed-class calls produce wrong results (a known current limitation)
- Coroutines: the JIT does not handle `coroYieldRequested_` (the hot path exits via side exit). The back-edge tick mechanism (`AL_JIT_TICK`-controlled, on by default, `=0` off) checks a global counter at each loop back-edge, and past the limit calls `LangJitLoopTick` to check the slice's wall-clock budget and return to the interpreter through the dedicated yielding exit (without evicting the trace); enabled, traced hot loops are time-sliced normally (verified on ARM64/x86_64 SysV/Win64 hardware, see §14.11)
- Debug hooks: breakpoints do not fire while a trace executes, until the trace exits

#### 21.6.9 The Cooperation Model with the Interpreter

JIT-compiled traces share the same Frame/vars structures as the interpreter. While JIT code executes:

- Local reads/writes: the JIT reads/writes `Frame.vars[index]` directly, skipping the Slot boxing overhead — reads decode the NaN-boxed tag via `shr reg, 48` to verify the type, writes normalize via `shl/shr` before OR-ing the tag
- Guard-failure recovery: the side-exit stub need not write back every register — `HandleJitSideExit` resumes with `frame_->pc` as the exit PC, keeping the most recently written values in vars
- GC safety: GC objects created in JIT code (e.g. `IR_NEW_OBJECT`) go through `IR_CALL_RUNTIME` into the VM's runtime functions (`JitNewObject` etc.), keeping them GC-traceable
- Coroutine interaction: on seeing the `coroYieldRequested_` flag a JIT trace side-exits back to the VM, keeping coroutine scheduling intact
- The method-call fallback: uninlined methods call `JitCallMethodRuntime` via `IR_CALL_METHOD_RUNTIME`, which re-enters the VM's method dispatch, letting JIT code safely call any method

### 21.7 Modules and the Bytecode Cache

ALang supports three module-loading paths:

| Path | Execution route | Notes |
|------|----------|------|
| `.al` source | Lexer → Parser → Compiler → VM | the default, on first execution |
| the `.alc` cache | the VM deserializes bytecode directly | a cache hit skips the three compile stages |
| a `.so` native module | `dlopen` + `LangModuleInit` | native modules written in C/C++ (the C API: chapter 20) |

The bytecode cache writes compilation results to disk so later imports deserialize directly, skipping lexing/parsing/compilation. The cache file format, validation rules, and usage are described in 19.7.1-19.7.6.

#### 21.7.1 The Cache File Format (.alc)

Module bytecode caches in .alc files in this binary format:

```
┌─────────────────────────────────────┐
│ Header (variable size)              │
│   Magic: "ALC1" (4 bytes)           │
│   Version: uint32 (4 bytes)         │
│   Build ID: 8 bytes (the compiler   │
│     build fingerprint; a mismatch   │
│     voids the cache)                │
│   Module name (varint len + bytes)  │
│   Source path (varint len + bytes)  │
│   Timestamp: uint64 (8 bytes)       │
│   File size: uint32 (4 bytes)       │
│   Content hash: 16 bytes            │
│   Payload checksum: uint64 (8 bytes)│
├─────────────────────────────────────┤
│ Dependency List                     │
│   Count: varint                     │
│   Dependencies: [string]...         │
├─────────────────────────────────────┤
│ String Pool (all strings pooled)    │
│   Count: varint                     │
│   Strings: [varint len + bytes]...  │
├─────────────────────────────────────┤
│ Code Vector                         │
│   Count: varint                     │
│   For each Code:                    │
│     type: uint32                    │
│     name: string_ref (varint)       │
│     symbols: [string_refs]          │
│     symbolIndex: [(string_ref,      │
│                    ssize_t)]        │
│     constants: [(type, value)]      │
│     instructions: [(inst, offset,   │
│                     lineno)]        │
│     ... other fields                │
├─────────────────────────────────────┤
│ Compile Diagnostics Section         │
│   (compile-time warning records,    │
│    replayed on cache hits)          │
└─────────────────────────────────────┘
```

Notes:
- string_ref: a varint index into the string pool (avoiding duplicate storage)
- Integer encoding: the header's fixed-width fields (Magic/Version/Build ID/Timestamp/FileSize/Content hash/Payload checksum) are little-endian; lengths, counts, and string_refs use varint (protobuf style)
- The dependency list: sits after the Content hash, before the String Pool (the canonical ids of the module's import dependencies)
- The content hash: dual 64-bit FNV-1a (two independent 64-bit FNV-1a values filling the 16-byte hash array, for content validation; not cryptographic)
- The timestamp: the source file's mtime, for cache invalidation
- The Build ID: the compiler build fingerprint; after an interpreter upgrade old caches invalidate and rebuild automatically (see §21.7.3)
- The payload checksum: an FNV-1a checksum of the whole payload, verified before deserialization

#### 21.7.2 Cache Location and Module Identity

Cache files live in the entry script's directory under `.alc/` (`GetCachePath` / `ModuleCacheFilePath`, `bytecode_cache.cc`, `module_path.cc`). The cache path is fully determined by the module's canonical module id and the entry directory:

```
<entry dir>/.alc/<canonical id>.alc
```

Canonical id construction rules:

- For every `.al` source module, the canonical id = the file's path relative to the entry directory (minus the `.al` suffix)
- `..` segments in the path (the module living in ancestor directories outside the entry directory) encode as the reserved segment `__alc_parent_dir__`, keeping the id a safe relative path
- Example: the entry script `tests/unit/main.al` imports `../../agent/core` (the physical file `<proj>/agent/core.al`), so the canonical id is:
  ```
  __alc_parent_dir__/__alc_parent_dir__/agent/core
  ```
  and its cache file lives at:
  ```
  tests/unit/.alc/__alc_parent_dir__/__alc_parent_dir__/agent/core.alc
  ```

Identity consistency:

- The same physical file imported any which way (different entries, different spellings) keeps one canonical id → one cache key, with the bytecode compiled/saved once
- Same-named modules in different directories (`x/helper` vs `y/helper`) get different canonical ids → no mutual overwrite (eliminating the old "flattened basename" collisions)
- When a module file cannot be expressed relative to the entry directory (e.g. across volumes), the canonical id falls back to `<basename>_<a 16-hex FNV-1a of the path>`, still unique
- The canonical id writes into the `.alc` cache header (the `moduleName` field) and serves as `Inst_ImportModule`'s module name, keeping "compile time → cache → runtime re-resolution" consistent in all three places

Example (the full structure under the entry directory's `.alc/`):

```
<entry>/                # the entry script's directory
  main.al
  utils.al         -> .alc/utils.alc (cache)
  math/
    calc.al        -> .alc/math/calc.alc (cache)
  ../lib/helper.al -> .alc/__alc_parent_dir__/lib/helper.alc (cache, a module outside the entry directory)
```

#### 21.7.3 Cache Validation

Cache validity uses four standard checks:
1. The Build ID: the cache header's compiler build fingerprint must match the current interpreter (old caches invalidate automatically after an upgrade)
2. The timestamp: the source file must not be newer than the cache
3. The file size: must match the original
4. The content hash: must match the computed hash

Beyond the source checks, the cache payload carries its own integrity check: the header records an FNV-1a 64 checksum of the whole payload (the dependency table + string pool + code section), verified before deserialization; deserialization is fail-fast throughout (lengths/counts bounded by the remaining bytes; any read failure aborts). Any validation failure (payload truncation, bit flips, a magic/version mismatch) invalidates the cache and recompiles: damaged bytecode never executes, and a corrupted cache never aborts the process.

Standalone execution (`-f` / `--from-cache`): runs `.alc` bytecode directly, skipping the three source checks above (timestamp/size/content hash); the magic, version, and payload-integrity checks still apply. For deployments distributing bytecode separately from source.

If any check fails, the cache invalidates and the module recompiles.

#### 21.7.4 Usage

Enabling the cache (the default):
```bash
./al program.al
./al --bytecode-cache=enabled program.al
```

Disabling the cache:
```bash
./al --bytecode-cache=disable program.al
```

Clearing the cache manually:
```bash
rm -f <entry dir>/.alc/**/*.alc
```

#### 21.7.5 Performance Impact

- First import: compiles the module and saves the cache (~100ms for large modules)
- A cached import: loads the bytecode directly (~1-2ms, a 50-100x speedup)
- The hit rate: depends on module stability

#### 21.7.6 Runtime Module Resolution

At runtime `Inst_ImportModule` resolves modules in this order (`vm.cc`, `module_loader.cc`):

1. The loaded registry: the module's canonical name already loaded in this process → reused directly (dedup)
2. Entry-escaped modules (canonical names containing `__alc_parent_dir__`): the canonical name decodes into an entry-relative path and the physical `.al` file resolves under the entry directory (`module_path.cc ResolveEntryModuleFile`). This branch only intercepts names carrying the reserved marker and does not affect the existing lookups for stdlib, native, or entry-directory modules
3. The regular lookup (`FindModuleFile`): the current file's directory → the entry directory → `AL_MODULE_PATH` → `<binDir>/../lib` → `/usr/lib/alang` (matching §13.1.13; the stdlib's pre-compiled `.alc`s and native `.so`s take this path, unaffected)
4. The cache load: on a hit the bytecode loads straight from `<entryDir>/.alc/<canonical id>.alc`; on a miss the module compiles anchored to that entry (a unified `SetEntryDirectory` anchoring), then saves the cache
5. Source-less modules (the source file was deleted and only the `.alc` remains): the runtime loads and runs the cache directly, the same path as a cache hit with the source present. When the compiler resolves an `import` it reads the cache and registers the module's class information (variable names, class names, class initializers and the module code), so a class inherited in the current module from a class of that module gets exactly the attribute layout, inherited methods and attribute initializers it gets while the source exists; the module's top-level functions and classes stay usable.

---

### 21.8 Coroutines and the Event Loop

ALang supports cooperative concurrency through the `co`/`yield` keywords and an event loop:

- Coroutine creation: a `co` expression creates a HeapFrame (a GC-managed independent call stack, preallocating 32 frames)
- The scheduling policy: the VM slices coroutine execution on a 2ms wall-clock budget (`kCoroSliceTimeBudgetMs`, see §14.3), with `RunCoroUntilDone` round-robining `readyQueue_`; under M:N the SysMon service thread handles timeout preemption and reclaim (see §19.3.1)
- The 5 coroutine states (via `.state`): `ready` / `running` / `suspended` (slice exhaustion or `yield`) / `waiting` (I/O or `waitGroup.wait()`) / `done`
- Blocking I/O: native modules park the coroutine via the coroutine table's `Park` (setting `CORO_WAITING` + a resume PC; `LangParkOpts` in §22's domain tables) and the I/O's readiness restores it via `Wake` to `CORO_READY` and re-queueing. `Wake` reports the delivery result through `delivered`: `LANG_WAKE_DELIVERED`; `LANG_WAKE_REJECTED` (the coroutine is not in `CORO_WAITING`, or its parked native wait context does not match `ioContext` — e.g. the coroutine is blocked on a cooperative stdout wait inside an outer call's callback). A refused wakeup must not be lost: the originating module must re-deliver (e.g. the HTTP streaming callback) or drop it once that operation has definitively ended
- Nested blocking is forbidden: a coroutine has exactly one wait slot (`retryPc` + `coroNativeContext`). An ALang callback executing nested inside a native call (e.g. `http.post`'s `chunkCb`, running on the caller's stack via `CallFunctionAndReturn`) that blocks again would overwrite the outer call's parked wait, re-dispatching on resume with the wrong PC/context (presenting as stack underflow, a coroutine fault, or a dangling wakeup writing a freed frame). Therefore a coroutine park raises a catchable `RuntimeError` and reports `LANG_EXCEPTION_PENDING` in nested contexts, and cooperative stdout writes degrade to synchronous waits there (no park, no wait-slot overwrite)
- The event loop: the VM maintains a `lang::EventLoop` (self-hosted epoll/kqueue/WSAPoll) managing stdin, timers, fd watchers, and posted completion events. When all coroutines are `waiting`, the scheduler calls `RunEventLoop` to pump
- Exception propagation: an uncaught exception inside a coroutine stores into `coroExceptionValue_`, rethrown on `.result` access as `RuntimeError("unhandled exception in coroutine: " + msg)` (preserving the original class name), catchable by an outer `try/catch`
- Inter-coroutine communication: shared module-level globals (the main module's vars sync into the coroutine root frame before each slice). Note that read-modify-write compounds are not atomic and concurrent writes may lose increments (see §14.5)
- The scheduler stall detection: when all coroutines wait and no event loop can advance, a stall counter increments; at >= 100 it throws `coroutine stalled on I/O - no event loop available`

### 21.9 Thread Safety

The ALang VM's main thread is single-threaded: bytecode interpretation, JIT compilation, GC collection, and coroutine scheduling all run on the same (VM) thread.

Native modules and threads:
- Native modules may run blocking I/O in the background via the `BlockingWorkQueue` (4 background worker threads) (e.g. `socket.tcpRecv`, `fs.readFile`, `pty.read`)
- `CoroCompletionHub::PostCompletion` posts completion callbacks back to the VM thread through the loop table's `Post` entry — that entry is thread-safe and callable from any thread
- `Wake` is thread-safe by implementation (a state CAS + lock-protected field publication), callable from any thread; but modules must not cache coroutine frame pointers across park lifetimes — the frame may free after the coroutine completes and sweeps. Close-style paths (e.g. `socket.tcpClose` waking a recv parked on the same connection) use the frame-free `Wake` (`opts->frame == nullptr`): it scans the parked registry (`Park` registers and GcRef-pins the frame at park time) for parked coroutines matching `ioContext` and wakes them, never touching the module's in-memory frame pointer
- The native module's other APIs (`MakeInt`/`MakeString`/`Set` etc.) are not callable from non-VM threads

Embedding hosts:
- A result slot a C++ host obtains from `VM::Run` may reference an object on this VM's heap (a string, a container, an integer outside the inline range). The result slot and any other slot the host holds must be released before the VM is destroyed; the VM destructor releases every object on its heap, and a slot destroyed afterwards decrements the reference count of freed memory

Data races:
- When coroutines share module-level variables, read-modify-write operations (e.g. `counter = counter + 1`) are not atomic and concurrent writes may lose increments (see §14.5)
- ALang has no built-in mutex/atomic operations — concurrency safety comes from `waitGroup` synchronization or single-coroutine serialization

---

## 22. Native Module Development (The C API)

A native module is a dynamic library (`.so`) written in C/C++, loaded into ALang via `import`. Native modules can provide high-performance computation, system calls, networking, and similar capabilities.

Native modules talk to the VM through the C interface, version `LANG_MODULE_API_VERSION = 1` (`lang/api/lang_module.h`). The header is valid C11, so modules written in C and in C++ use the same interface. The module entry `int LangModuleInit(LangModuleApi *api)` is generated by the macro `LANG_MODULE_ENTRY` (see §22.1) and called by the VM after the dynamic library is loaded.

The interface is one core struct and six domain tables. The core struct `LangModuleApi` starts with `structSize` and `version`, followed by the entries every module uses (registration, values and containers, calls, references, error reporting, call context) and, at the end, one pointer member per domain table: `coro` (coroutines), `loop` (event loop), `debug` (debugging), `vm` (script environment, module lifecycle and threads), `object` (native data on objects and native bindings on classes) and `policy` (capability gate, quotas and the verification runtime). Every entry takes `api` as its first parameter, inside the domain tables too, for example `api->loop->Post(api, cb, ctx)`. The table below is an overview; the complete contract of each entry is written next to the entry in the header:

| Group | Entries | Purpose |
|------|------|------|
| **Registration** | `RegisterFunctions` / `NewFunction` | `RegisterFunctions(api, regs, &failedIndex)` registers a `LangFunctionReg` table terminated by `LANG_FUNC_END` into the module namespace. The table is validated before anything is registered: a row that breaks the contract (a struct shorter than the layout, an empty name, a null function, a name repeated in the table or already registered) yields `LANG_INVALID_ARG`, the index of the row is delivered through `failedIndex`, and nothing is registered. The `data` pointer of a row reaches the native function as its `data` argument on every call; `argNames` is a C array of parameter names, `NULL` for a function that takes positional arguments only; `argCount` is the number of declared parameters, and a negative value marks a function that accepts any number of arguments. `NewFunction(api, reg, &out)` creates a function value (`LANG_SLOT_FUNCTION`) from one `LangFunctionReg` row: `data` is bound into the value and handed to the callback as its `data` argument on every call. Stored on an object with `Set`, the value becomes a method and `Receiver` returns that object during the call. The function value slot is a call-scope borrow; keep it across calls with `Retain` |
| **Value creation** | `MakeInt` / `MakeFloat` / `MakeBool` / `MakeString` / `MakeVoid` / `MakeBytes` | Create slots of the primitive types (a returned value must come from these functions and must not alias `args[i]`; see §22.4) |
| **Container protocol** | `NewContainer` / `ContainerKind` / `Len` / `Get` / `Set` / `Has` / `Delete` / `Iter` / `Next` | One protocol covers list/dict/set/plain object: a list's key is the int index, a dict's key is the key name, a set's key and value are both the member, a plain object's key is the attribute name; every key and value is a LangSlot. `NewContainer` creates an empty container by kind code (`LANG_CONTAINER_NONE` creates a plain object whose attributes are read and written through `Get`/`Set` with the attribute name as the key); on a store the container takes its own reference: object/iterator/function slots are stored as borrows (a borrowed argument slot may be stored directly), string/bytes slots are consumed once (every store takes a fresh `MakeString`/`MakeBytes` slot); `Iter` returns an iterator and `Next` produces key-value pairs and fires read events. Each `Next` releases the pair the previous call handed out (callback-scope discipline; copy or `Retain` a value to keep it longer); an iterator slot lives until the end of the native call that created it (unless it is returned to the VM or `Retain`ed) |
| **Native iterators** | `NewIterator` | Wraps a C callback pair (next/destroy) into a lazy ALang iterator (`LANG_SLOT_ITERATOR`) consumable by for-in and by `Next` |
| **Call context** | `Receiver` / `Module` | Return, as an object slot, the object the current native call is invoked on (the receiver of a method call, the object a finalizer runs for, the module namespace while `LangModuleInit` runs and for a module-level function call; a Void slot when the call has no receiver) / the namespace of the module that registered the running function. Both slots borrow their object for the lifetime of the call they belong to; read a raw pointer with `LangSlotPtr` or `LangReceiverPtr` |
| **Calls** | `Call` / `CallEx` / `Spawn` | `Call(api, func, args, argc, &out)` calls an ALang function or a native function and writes the result to `out`. `LANG_OK` means `out` is filled; when the callee fails with an ALang exception the entry returns `LANG_EXCEPTION_PENDING`, the report is read with `PendingError`, and `out` holds a Void slot; a null `out`, a `func` that is not a function slot or a negative `argc` yield `LANG_INVALID_ARG`. The callee runs without a receiver. `CallEx(api, func, args, argc, &opts, &out)` calls under the options in `LangCallOpts`: `receiver` names the receiver of a native callee; `argNames` corresponds to `args` element by element, and a non-null entry fills the parameter of that name as a keyword argument while a positional argument fills the parameter at its own index; an unfilled parameter of an ALang callee takes its declared default and a native callee receives a Void slot; a parameter filled twice, an unknown name or a missing required parameter raises a pending TypeError and returns `LANG_EXCEPTION_PENDING`. `Spawn` starts a child coroutine on the parallel scheduler; the completion callback receives the api of the thread that ran the final slice and the result slot (`faulted` marks an end by an uncaught exception) |
| **References and scopes** | `Retain` / `Release` / `ReleaseToBorrow` / `OpenScope` / `CloseScope` | `Retain` adds one module-owned reference to a GC-backed value so the value survives across calls (a retained string or bytes payload stays readable past the call that handed it out) and returns a persistent handle slot; `Release` decrements per value (an unbalanced release is a safe no-op); `ReleaseToBorrow` gives up one persistent reference and takes the same value back as a call-scope borrow (return or store a retained value without leaking the pin); `OpenScope`/`CloseScope` open and close a release scope inside a call, and `CloseScope` releases every value handed out since the matching `OpenScope` in one batch (a call that creates many intermediate values keeps a flat memory peak); scopes nest |
| **Errors** | `RaiseError(api, info)` / `PendingError(api, out)` | A failure is reported by storing and returning; no C++ exception crosses the module boundary: `info` is the length-prefixed `LangErrorInfo` (the type name may be `nullptr` for the plain runtime error shape, and extension attributes may be attached), and the VM raises the equivalent typed exception at the call boundary. `PendingError` queries and consumes the pending report of the current call: an exception raised by the callee of a nested `Call` lands in the pending slot too, and the module either takes the report and handles it or lets the call boundary raise it. Every fallible entry returns a `LangStatus` code and delivers its result through an out parameter |
| **Domain tables** | `coro` / `loop` / `debug` / `vm` / `object` / `policy` | Reach the domain tables (see "Domain tables" below) |

Call context: the struct has no public data fields. While a native call runs, the module reaches its context through entries: `Receiver(api)` is the receiver object of the current call, `Module(api)` is the module namespace, `Frame(api)` in the coroutine table is the HeapFrame of the current coroutine (`nullptr` outside a coroutine context), and `ResumeContext(api)` is the context pointer the VM hands to this call when it resumes a coroutine (`nullptr` on the first call). These values change with every native call; under the parallel runtime each thread uses its own copy of the interface struct.

Domain tables: besides the core struct there are six domain tables, `LangCoroApi` (6 entries), `LangLoopApi` (7 entries), `LangDebugApi` (13 entries), `LangVmApi` (12 entries), `LangObjectApi` (5 entries) and `LangPolicyApi` (18 entries). Each table starts with `structSize`, the number of bytes of the table the VM filled in. A module reaches a table through the pointer member of the core struct (`api->coro`, `api->loop`, `api->debug`, `api->vm`, `api->object`, `api->policy`), and the entries of a table still take `api` as their first parameter:

| Table | Entries | Purpose |
|---|---|---|
| `LangCoroApi` | `Frame` / `ResumeContext` / `SetResumeContext` | HeapFrame of the current coroutine; the resume context this call carries; replace it. A native function that handles a resume and then parks again in the same invocation clears it to `nullptr` first, otherwise the park entry treats the call as the resume of the earlier wait |
| `LangCoroApi` | `Park` | Park the calling coroutine to wait for I/O: the option struct `LangParkOpts` (`ioContext` and the release callbacks `cleanup` and `abandon`, both optional); `LANG_OK` plus `resumed` reports `LANG_PARKED` (the yield happened; save the state and return promptly) or `LANG_RESUMED` (the wait completed; the context is read back through `ResumeContext`); a park inside a nested native call raises a catchable `RuntimeError` and returns `LANG_EXCEPTION_PENDING`. `cleanup` runs when the process exits with the coroutine still parked, `abandon` runs when the coroutine is cancelled (the module cancels its wake sources); both receive the `api` captured at `Park` time and a `LangParkInfo` |
| `LangCoroApi` | `Wake` | Resume a coroutine after an I/O completion: a non-null `frame` wakes that coroutine (the result is `LANG_WAKE_DELIVERED` / `LANG_WAKE_REJECTED`, and a rejected wake must be re-posted or dropped deliberately); a null `frame` wakes every coroutine parked on the context (no frame pointer is held) |
| `LangCoroApi` | `CancelWake` | Drop the staged early wakes matching (coroutine frame, context) before the wait context is freed |
| `LangLoopApi` | `OpenTimer` / `WatchFd` / `OpenActivity` / `Close` | `OpenTimer(api, &opts)` opens a one-shot timer (option struct `LangLoopTimerOpts`); `WatchFd(api, &opts)` watches a non-blocking fd for readiness (option struct `LangLoopFdOpts`, events `LANG_LOOP_READ` / `LANG_LOOP_WRITE`; several handles may stack on one fd and each callback receives the union of the registered interests); `OpenActivity(api)` registers an fd-less activity source. Option structs start with `structSize`; a failed open returns null. `Close(api, handle)` releases a handle (an fd leaves the loop when its last handle closes; closing a fired one-shot timer only frees the handle) |
| `LangLoopApi` | `Post` / `RunOnce` / `Stop` | Post a callback into the event loop (thread-safe; the callback receives the `api` captured at Post time); process the posted callbacks without blocking; stop the event loop so blocking waits return to their drive loop. Every callback runs on the event-loop thread with the `api` captured when the handle was opened or the callback was posted |
| `LangDebugApi` | `SetTraceHook` | Install or clear the `sys.setTrace` callback (`frame`/`event`/`arg`) |
| `LangDebugApi` | `SetBreakPoint` / `ClearBreakPoint` / `ClearAllBreakPoints` / `GetBreakPointCount` / `GetBreakPointAt` / `GetFrameDepth` / `GetPausedFrameDepth` / `GetFrameInfo` / `EvalInFrame` / `SetDebugStepMode` / `SetDebugCallback` / `GetDebugCallback` | Breakpoints, stepping, frame information, expression evaluation (see §16.15, the debug module) |
| `LangVmApi` | `GetScriptArgv` / `GetScriptOpts` / `GetEntryDirectory` / `GetLoadedModules` | Return the `sys.argv` list, the `sys.opts` dict, the entry directory of the script and the names of the loaded modules |
| `LangVmApi` | `GetCoroutineId` / `GetThreadId` | The current coroutine id (0 outside a coroutine) and a per-process-stable thread id, for log correlation |
| `LangVmApi` | `BeginNativeWait` / `EndNativeWait` | Wrap a long blocking syscall executed inline on an executor thread: while blocked the thread counts toward the GC safepoint quorum, and afterwards the collection rounds requested during the wait are handled first |
| `LangVmApi` | `SetWindowResizeHook` | Register a callback for console window resizes (fired by the console input path of the VM on Windows; never fired on POSIX) |
| `LangVmApi` | `IsVmShuttingDown` | True once the VM began shutting down. A background thread checks it before posting, so that nothing touches the api or the event loop after the VM is gone; the entry is safe to call from any thread |
| `LangVmApi` | `Import` | `Import(api, moduleName, &out)` loads a module by name and delivers its namespace object through `out` as a call-scope borrow (keep it longer with `Retain`): a native module and a VM-bound module load on demand, and a source or precompiled module resolves to the namespace the VM already initialized. `Get` with an export name reads a function, a class or a constant, and `Call` runs a function read this way. A module that cannot be loaded raises a catchable ImportError and returns `LANG_EXCEPTION_PENDING`; a null `out` or `moduleName` returns `LANG_INVALID_ARG` |
| `LangVmApi` | `OnShutdown` | `OnShutdown(api, cb, ctx)` registers a callback the VM runs when it shuts down: on the VM thread, last registered first, before any GC object is freed. Modules release process-wide resources here (retained values, worker threads, handles). Passing the same `ctx` with a null `cb` cancels the registration; a callback registered after the VM began shutting down does not run |
| `LangObjectApi` | `Wrap` / `Unwrap` / `RemoveWrap` | Bind module-owned native data to an object (the key is the object plus a module-defined kind tag; one object carries one binding per tag), read it back by tag (a missing binding returns `LANG_TYPE_ERROR` with no pending exception), and detach a binding without running its finalize callback (see "Native data" below) |
| `LangObjectApi` | `BindMethod` / `BindConstructor` | Bind native functions to a class declared in ALang: `BindMethod(api, cls, reg)` makes the function of the row a method of the class, `BindConstructor(api, cls, reg)` makes it the constructor of the class (see §22.12) |
| `LangPolicyApi` | `CheckCapability` / `EnforceCapability` / `GetQuota` | Query or enforce a capability verdict for a resource the module computed itself, and read the current quota ceiling (the fs write accounting). `CheckCapability` returns the verdict (0 proceed, 1 denied, 2 a protected signal) without raising; `EnforceCapability` raises a pending CapabilityError carrying `.capability` and `.resource` on a denial and returns `LANG_EXCEPTION_PENDING`, and reports an unknown capability name as a pending TypeError the same way |
| `LangPolicyApi` | `WallNowNs` / `MonotonicNowNs` / `IsVirtualClock` / `WaitVirtualMs` / `NextRandomU64` / `SeedRandom` | The wall clock and monotonic clock injected by the verification runtime, the virtual-clock flag with the synchronous wait, and the VM-local random source |
| `LangPolicyApi` | `GetTempRoot` / `GetCacheRoot` / `EmitEvent` / `FaultCheck` | The verification temp and cache roots, structured JSON event emission, and the fault-injection probe |
| `LangPolicyApi` | `RegisterManagedProcess` / `UnregisterManagedProcess` / `IsManagedProcess` / `IsGovernedRun` / `MayInheritEnv` | The managed child-process registry; `IsGovernedRun` reports whether an enforcing capability policy governs the run (the `os.kill` target restrictions are enforced at the native-call boundary, and a module uses the flag to accept the process-group form for a managed child); `MayInheritEnv` decides whether a child process may inherit one host environment variable — process creation calls it once per inherited variable, it emits no audit record or event, and a lost permission broker still fails closed |

Native data: `Wrap` binds module-owned native data to an object. A binding is keyed by the object plus a kind tag — one object can carry several payloads under different tags, a repeated (object, tag) pair reports `LANG_INVALID_ARG`, and a non-zero `flags` or an option struct that does not meet the requirements is rejected the same way. The payload is not traced by the GC: references to GC values inside it are held with `Retain` and released in the finalize callback. `Unwrap` reads the payload back under its tag; an object without that tag reports `LANG_TYPE_ERROR` (no pending exception, so Unwrap doubles as a query) — which is also the answer for "not this module's handle". `RemoveWrap` detaches a binding and hands the data back without running its finalize callback: the explicit-close path takes the pointer back and frees it itself. The finalize callback runs exactly once per binding when the object dies (refcount zero, cycle reclaim or sweep free) or at process exit, possibly on any worker thread; it receives the `structSize`-prefixed `LangWrapInfo` (the data and the hint bound at Wrap time), may only call the value constructors and `Release`, must not `Call`, `Park` or `Retain` the dying object, and an exception escaping it is ignored with a diagnostic line. Native data always goes through `Wrap`: object attributes are the shape ALang code sees, they carry no type check, and they do not hold module-private pointers.

Event loop integration: every entry of `LangLoopApi` drives the VM-default event loop. A timer, an fd watch (`LANG_LOOP_READ` / `LANG_LOOP_WRITE`) and an activity source each open through their own entry, and `Close` releases the handle; `Post` is thread-safe and hands a callback from a background thread over to the event-loop thread.

### 22.1 Module Structure

Each native module is a dynamic library exporting `LangModuleInit` as its entry point. The module writes its initialization as a plain function and generates the entry with the macro `LANG_MODULE_ENTRY`:

```c
#include "lang_module.h"

static LangSlot MyFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  return api->MakeInt(api, args[0].value.intVal + args[1].value.intVal);
}

static const LangFunctionReg kMyModuleFunctions[] = {
    LANG_FUNC("myFunc", MyFunc, NULL, 2, NULL),
    LANG_FUNC_END,
};

static int Init(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kMyModuleFunctions)) {
    return 1;  // a rejected row: nothing was registered
  }
  return 0;  // 0 = success
}

LANG_MODULE_ENTRY(Init);
```

`LANG_MODULE_ENTRY(Init)` generates `LangModuleInit`. The generated entry first checks the interface the VM handed over with `LangModuleAbiReady` — the version matches, the six table pointers are set, and the core struct and every table are at least as long as the layout the module knows. When the check fails the entry returns `LANG_MODULE_ABI_MISMATCH`, and the VM reports with an ImportError that the module and the VM were not built from the same interface header. Only after the check passes is the module's `Init` called. Each `LangFunctionReg` row is written as `LANG_FUNC(name, function, data, argument count, argument names)`; a negative `argCount` marks a function that accepts any number of arguments and reads `argc` itself. Exported function names use lower camel case.

`LangModuleInit` is called once when the module is imported, once per VM instance. The module lists the functions it exports in a `LangFunctionReg` table terminated by `LANG_FUNC_END` and registers them with one `RegisterFunctions` call.

> Error channel: a module reports a failure with `RaiseError` and returns
> normally; the VM raises the equivalent typed exception at the native-call
> boundary, inside its own frames. No C++ exception crosses the module
> boundary: the module and the VM may be built with different compiler
> families and standard library ABIs, and a module may be written in C or in
> C++ with exceptions disabled. Every fallible entry returns a `LangStatus`
> code and delivers its result through an out parameter. An ALang failure of
> the called code (an exception raised by a nested call, a module that cannot
> be loaded) is reported in the pending slot of the current call together with
> `LANG_EXCEPTION_PENDING`; a call that breaks its own contract (a null out
> parameter, a negative argument count, an option struct that does not meet
> the requirements) returns `LANG_INVALID_ARG`. The pending slot lives for one
> call: it is cleared before every native call and consumed when the call
> completes; it cannot be combined with a coroutine park (the `Park` entry of
> the coroutine table) — a yielded call discards the slot, and the
> re-dispatched invocation reports again.
>
> Interface growth rules: `lang/api/lang_module.h` is shared by the VM and
> every module. Four rules keep it extendable:
> 1. An entry is appended at the end of its table. Entries are never inserted,
>    reordered, removed, or changed in signature or meaning.
> 2. A new domain table is reached through one pointer member appended at the
>    end of `LangModuleApi`.
> 3. Every struct that crosses the module boundary starts with `structSize`. A
>    later revision appends fields at the end of such a struct: the revision
>    keeps the previous layout as a nested first member, a receiver accepts
>    every `structSize` that covers that layout, and it reads an appended
>    field only when `structSize` covers it.
> 4. `LangSlot` keeps its size and field order. A new value kind is a new
>    `LangSlotType` value whose payload fits the existing union: a scalar of at
>    most 8 bytes, or a pointer.
>
> The module and the VM are built from the same header; when they differ, the
> check of `LANG_MODULE_ENTRY` makes the module refuse to load instead of
> reading members the VM never set.

### 22.2 Function Signatures

Every native function's signature must be:

```cpp
LangSlot MyFunction(LangModuleApi *api, void *data, const LangSlot *args, int argc);
```

Parameters:
- `api` — the module API interface pointer, for creating values, operating containers, and accessing runtime facilities
- `data` — the context pointer bound at registration (the `LangFunctionReg` row's or `NewFunction`'s `data`), handed to the function unchanged on every call; `nullptr` when the function needs no context
- `args` — the read-only argument array, ordered as the ALang call site
- `argc` — the argument count

Return value: a `LangSlot` struct representing the function's return value.

### 22.3 The LangSlot Type System

`LangSlot` is a C struct (trivially copyable) composed of a type tag and a value union:

```cpp
typedef struct {
  LangSlotType type;       // the type tag
  union {
    int boolVal;           // LANG_SLOT_BOOL
    int64_t intVal;        // LANG_SLOT_INT
    double floatVal;       // LANG_SLOT_FLOAT
    const char *strVal;    // LANG_SLOT_STRING (the VM frees via ConvertLangSlotToVmSlot; modules must not)
    void *ptrVal;          // LANG_SLOT_OBJECT / LANG_SLOT_FUNCTION / LANG_SLOT_BYTES / LANG_SLOT_ITERATOR / LANG_SLOT_CLASS
  } value;
  size_t strLen;           // string payload byte length (see below)
} LangSlot;
```

The `strLen` tail field carries the string payload's true byte length (strings
may carry embedded NULs per §10.1, which a C-string pointer cannot express).
The VM writes it when staging native-call arguments (`ConvertVmSlotToLangSlot`)
and in `MakeString` (which records the `len` it is given). A non-NULL `strVal` with `strLen == 0` means NUL-terminated text — consumers
fall back to `strlen` (the same convention as the compiler's `Constant::strLen`).
Read argument lengths through `LangSlotStrLen(&args[i])`, which applies these rules.
Note: `strLen` is authoritative only on VM-staged argument slots and `MakeString`
results; slots a module hand-builds (error extension attributes, `Call`
arguments) keep `strLen` at 0, and the VM consumes such slots with `strlen` semantics.

The available type constants:
- `LANG_SLOT_INVALID` — uninitialized
- `LANG_SLOT_BOOL` — a boolean (`value.boolVal`)
- `LANG_SLOT_INT` — an integer (`value.intVal`)
- `LANG_SLOT_FLOAT` — a float (`value.floatVal`)
- `LANG_SLOT_STRING` — a string (`value.strVal`, a length-preserving copy staged by the VM; the VM frees it when consuming the return value — modules must not, see §22.6. Byte length lives in the `strLen` tail field / `LangSlotStrLen`; embedded NULs are preserved)
- value.ptrVal, an `Object*`)
- `LANG_SLOT_VOID` — no value
- `LANG_SLOT_FUNCTION` — an ALang function reference (`value.ptrVal`, a `LangFuncRef*`)
- `LANG_SLOT_BYTES` — a byte string (`value.ptrVal` pointing at a `LangBytesBuffer`; created by `MakeBytes`, freed by the VM when consuming the return value)
- `LANG_SLOT_CLASS` — an ALang class (`value.ptrVal`; reaches a module as an argument, or through `Import` and `Get`; see §22.12)

### 22.4 Return Values: Make* Factories and Borrow Hand-off

Values created for the return must go through the `api->Make*` factories; returning a value that already exists inside the call (the `args[i]` arguments, `Get`/`Next` results, `Call` results) returns the slot directly — under the borrow model these are call-scope borrows, the hand-off transfers no ownership, and the VM takes its own reference in the return conversion.

#### The correct way

```cpp
// correct: create return values through the Make* factories
static LangSlot MyFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return api->MakeInt(api, 42);                          // an integer
  return api->MakeFloat(api, 3.14);                      // a float
  return api->MakeString(api, "hello", strlen("hello"));                  // a string
  return api->MakeBool(api, 1);                       // a bool
  return api->MakeVoid(api);                           // void
  return api->NewContainer(api, LANG_CONTAINER_LIST);  // a new list
  return api->NewContainer(api, LANG_CONTAINER_DICT);  // a new dict
  return api->NewContainer(api, LANG_CONTAINER_SET);   // a new set
}
```

#### Returning an argument directly (borrow hand-off)

```cpp
// correct: return the argument as-is — a borrow hand-off; object, iterator,
// function and string slots are all safe
static LangSlot EchoArg(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid(api);
  }
  return args[0];
}
```

#### Why the value kinds differ

`LangSlot` is a C struct with no destructor; copying it does not adjust GC reference counts. Ownership is managed at the VM-side boundary, and the module treats the value kinds differently:

1. Object/iterator/function slots are call-scope borrows: the VM adds a temporary pin and registers it in the handout registry when the arguments are staged, the return conversion (`ConvertLangSlotToVmSlot`) takes the reference for the VM value itself, and the call-end sweep releases the borrow pin. Returning `args[i]` directly neither releases the object early nor double-frees it.
2. String/bytes slots carry one-shot staging: buffers created by `MakeString`/`MakeBytes` and the staging behind VM-handed argument slots are consumed and released by any boundary conversion (a return, a `Set` store, the deep-copy of `Call` arguments). Releases are deduplicated by resource pointer — when one buffer is touched by two paths (say a directly returned `args[i]` and the argument sweep), it is freed once. A consumed slot must not be read again: reusing a consumed string slot reads freed memory.
3. Keeping a value across calls goes through `Retain` (see §22.8): a borrow slot is invalid after the call ends; storing a borrow into module-owned state and reading it in the next call is a use-after-free.

#### Storage semantics differ by value kind

Every value-taking entry (`Set` stores, `Call` arguments, the return hand-off) routes through `ConvertLangSlotToVmSlot`, which handles references and string ownership uniformly, so `args[i]` can be passed as a value directly. Object/iterator/function slots store as borrows — the container takes its own reference and the caller's slot stays valid and reusable (a borrowed argument slot may be stored directly); string/bytes slots carry one-shot staging consumed at the store, so every store takes a freshly created `MakeString`/`MakeBytes` slot (reusing an already-consumed string slot reads freed memory). Storing a receiver obtained through `api->Receiver(api)` directly onto an attribute is therefore safe — the store consumes no borrow:

```cpp
// Borrow store: the container holds an independent reference and selfSlot
// stays usable after the store.
LangSlot matchObj = api->Receiver(api);
api->Set(api, matchObj, api->MakeString(api, "re", strlen("re")), selfSlot, LANG_SET_PUT);
// One-shot string payload: a fresh slot for every store.
api->Set(api, list, api->MakeVoid(api), api->MakeString(api, text, len), LANG_SET_APPEND);
```

#### Returning an argument's value

Return the argument itself by returning the slot directly (a borrow hand-off; string/bytes argument staging is consumed by the return conversion); create a copy through `Make*` when a new value is needed:

```cpp
static LangSlot ReturnArg(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) return api->MakeVoid(api);
  switch (args[0].type) {
    case LANG_SLOT_INT:
      return api->MakeInt(api, args[0].value.intVal);      // a new int value
    case LANG_SLOT_FLOAT:
      return api->MakeFloat(api, args[0].value.floatVal);  // a new float value
    case LANG_SLOT_BOOL:
      return api->MakeBool(api, args[0].value.boolVal);    // a new bool value
    case LANG_SLOT_STRING:
      return args[0];                                      // borrow hand-off: staging consumed on return
    case LANG_SLOT_OBJECT:
      return args[0];                                      // borrow hand-off: the same object
    default:
      return api->MakeVoid(api);
  }
}
```

### 22.5 Creating and Operating Objects

#### Creating an object and setting attributes

```cpp
static LangSlot MakePerson(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, obj, api->MakeString(api, "name", strlen("name")), api->MakeString(api, "Alice", strlen("Alice")), LANG_SET_PUT);
  api->Set(api, obj, api->MakeString(api, "age", strlen("age")), api->MakeInt(api, 30), LANG_SET_PUT);
  return obj;
}
```

#### Creating a list

```cpp
static LangSlot MakeNumberList(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  for (long i = 0; i < n; ++i) {
    api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, i), LANG_SET_APPEND);
  }
  return list;
}
```

#### Creating a dict

```cpp
static LangSlot MakeConfig(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, api->MakeString(api, "host", strlen("host")), api->MakeString(api, "localhost", strlen("localhost")), LANG_SET_PUT);
  api->Set(api, dict, api->MakeString(api, "port", strlen("port")), api->MakeInt(api, 8080), LANG_SET_PUT);
  return dict;
}
```

#### Creating a set

```cpp
static LangSlot MakeIdSet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot set = api->NewContainer(api, LANG_CONTAINER_SET);
  for (long i = 1; i <= 3; ++i) {
    LangSlot member = api->MakeInt(api, i);
    api->Set(api, set, member, member, LANG_SET_PUT);
  }
  return set;
}
```

### 22.6 String Ownership Rules

`LANG_SLOT_STRING` strings pass in as length-preserving copies (argument slots
keep embedded NULs and record the true byte length in the `strLen` tail field;
the buffer stays NUL-terminated, so strlen-based consumers are unchanged). The
ownership rules:

1. `api->MakeString(api, data, len)`: internally copies `len` bytes from `data` and appends a trailing NUL (strlen-based consumers unaffected; `strLen = len`; `data` may contain embedded NULs); the returned LangSlot owns that copy. The VM frees the copy when converting the result. NUL-terminated literals and buffers pass `strlen(data)` as `len`
2. Strings in arguments: `args[i].value.strVal` is a length-preserving copy the VM created (embedded NULs preserved); the module may read it safely. Get the byte length via `LangSlotStrLen(&args[i])` and stage payloads as a `(ptr, len)` pair (e.g. `std::string(ptr, len)`)
3. Modules must not free argument strings directly: argument cleanup is `CleanupLangSlotArgs`'s job
4. Returning an argument string: must go through `api->MakeString(api, args[i].value.strVal, strlen(args[i].value.strVal))` to create a new copy — never return `args[i]` directly. Text with embedded NULs must travel as a `(data, len)` pair carrying the true byte length

Call-scope ownership tracking: on entering each native call the VM empties and archives the thread-local "handout registry" (`PushLangSlotScope`); buffers created by `MakeString`/`MakeBytes` and the object/iterator/function borrows the VM hands out register into it automatically. At call end `CleanupUnconsumedArgs` releases the registry's unconsumed resources — giving MakeString buffers three consumption paths:

5. Handed to the VM (a function return value, a `Set` store, a container element): string/bytes payloads are consumed and freed at the conversion, owned by the VM's string-free mechanism from there; object/iterator/function slots hand out as borrows and the registration releases the VM's temporary pin at call end
6. Unconsumed at call end: the end-of-call sweep frees them as a backstop (no leak, but poor design; see discipline 7)
7. An exception throw: the VM's native-call dispatch runs the same end-of-call sweep inside `catch (...)`, so the throw path releases unconsumed registered resources exactly like the return path (historically throw bypassed the sweep and error helpers had to free manually — that defect class is closed). Assembling messages as `std::string` and converting only at the throw boundary remains the recommended discipline: intermediate buffers should not lean on the sweep as a backstop

When one call also needs a batch release point (many intermediate values inside one call, as in json parsing), `OpenScope`/`CloseScope` open and close a release scope inside the call: values handed out after OpenScope release in one batch at CloseScope instead of waiting for the call's end (see §22.8).

The ownership discipline (mandatory): values never handed to the VM do not go through `MakeString`. Use `MakeString`/`MakeBytes` only at the boundary where a value reaches VM-visible storage (return values, attributes, container elements); values used purely inside native code (log assembly, path joining, error-message construction) always use `std::string` — never MakeString-then-read-`strVal` "for convenience", since such buffers lean on the sweep as a backstop, needlessly complicating lifetimes and readily leaking again on new dispatch paths (historical cases: the sys module's init and the fs/json error helpers). Native buffers in background threads/task objects are likewise outside call-scope protection and must carry their own explicit ownership and release points.

### 22.7 Object Borrows and References

`LANG_SLOT_OBJECT` objects are GC-managed. Under the borrow model (object/iterator/function slots hand out as borrows) the VM manages references uniformly and the module no longer adjusts GC references by hand:

1. Objects in arguments: `args[i].value.ptrVal` is a call-scope borrow — the VM adds a temporary pin at argument staging and registers it; the call's end (return/yield/throw) releases it in the unified sweep, and GC cannot collect the object in between. Reading, storing (`Set` borrow store) and keeping across calls (`Retain`) are all safe
2. Objects from `NewContainer`: creation holds one reference and registers the handout. Once the object reaches the VM (return value / `Set`), the VM side owns the lifecycle; intermediate objects created and never handed out within the call are released by the call-end sweep
3. Iterator slots: an iterator from `Iter` stays valid until the native call that created it ends (unless returned to the VM or `Retain`'d); a walk must finish inside the call that created the iterator
4. Keeping across calls or on async paths: take a persistent handle with `Retain` (see §22.8) and give it back with `Release` or `ReleaseToBorrow`; never call `GcRef`/`GcUnref` directly — they are internal APIs

### 22.8 Call/Spawn and Retain/Release/ReleaseToBorrow

A module calls ALang functions or native functions through `api->Call`, calls with a receiver or keyword arguments through `api->CallEx`, spawns child coroutines through `api->Spawn`, and reaches the namespace of another module through `api->vm->Import`:

```cpp
static LangSlot CallLangFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // args[0] is an ALang function (a borrow slot, callable directly)
  LangSlot callArgs[2] = { api->MakeInt(api, 1), api->MakeInt(api, 2) };
  LangSlot result = api->MakeVoid(api);
  if (api->Call(api, args[0], callArgs, 2, &result) != LANG_OK) {
    // the callee failed: its report sits in the pending slot; returning lets
    // the call boundary raise it
    return result;
  }
  // the result is a call-scope borrow
  return result;
}
```

Ownership contract (the borrow model): `func` and every slot in the argument array are borrows — the call takes its own references, the caller's slots stay valid and reusable across calls, and the result is a call-scope borrow (keep it longer with `Retain`). String argument slots are one-shot: `Call` deep-copies the argument array and the original slots are consumed after the call returns (object/iterator/function slots are borrows and reuse safely).

Calling into another module: `api->vm->Import` delivers the namespace of the target module, `Get` reads a function by its export name, and `Call` runs it. A native module loads on demand; a loaded source module resolves to the namespace the VM initialized:

```cpp
LangSlot jsonModule = api->MakeVoid(api);
if (api->vm->Import(api, "json", &jsonModule) != LANG_OK) {
  // the ImportError sits in the pending slot (LANG_EXCEPTION_PENDING); the
  // call boundary raises it
  return api->MakeVoid(api);
}
LangSlot parseFn = api->Get(api, jsonModule, api->MakeString(api, "parse", 5), LANG_READ_HAND_OUT);
LangSlot parsed = api->MakeVoid(api);
api->Call(api, parseFn, args, argc, &parsed);
```

Spawning a child coroutine: `Spawn(api, func, args, argc, onCompleteCtx, onComplete)` starts `func` on the parallel scheduler. The completion callback fires exactly once (at CORO_DONE); its first parameter is the api clone of the thread that ran the final slice (safe to call api entries from inside the callback), and the result slot is a borrow of the callback's own scope; `faulted` is true when the coroutine ended with an uncaught exception (the result slot must not be used as a value). negative `argc` returns `LANG_INVALID_ARG` instead of asking the allocator for a huge argument vector.

Delivery discipline for the completion callback: do not `Call` back into ALang directly from the completion — a `Call` on a foreign thread's api clone joins the GC safepoint quorum and mutual-waits with the parked caller (the process hangs). Deliver by waking the parked caller coroutine with the coroutine table's `Wake` (store the result in the wait context while parked; the resume path reads it back through `ResumeContext`), or post the delivery through the event loop's `Post`. Parking the caller also yields the executor to the child, which is how the child gets runtime under the single-executor form.

The `Retain`/`Release`/`ReleaseToBorrow` contracts:

1. `Retain(api, slot, &out)`: adds one module-owned reference to a GC-backed value (objects, containers, iterators, functions, strings, bytes) so the value survives across calls; a retained string or bytes keeps its payload readable past the call that handed it out. Returns `LANG_OK` and delivers the persistent handle slot (feed it to `Release`/`ReleaseToBorrow`/`Call`) through `out`; non-GC slots (int/float/bool/void/ptr) are accepted and no-op (the handle is the input slot)
2. `Release(api, slot)`: drops one module-owned reference added by `Retain`, per-value counting (releases must balance retains). Releasing a value with no outstanding module reference is a safe no-op
3. `ReleaseToBorrow(api, slot, &out)`: gives up one module-owned reference on a retained value and takes the same value back as a call-scope borrow (valid until the call ends) — return or store a retained value without leaking the persistent pin. `LANG_TYPE_ERROR` when the slot holds no module reference

The typical pattern: a module keeps an object across calls by storing the `Retain` handle in its own state, and uses `ReleaseToBorrow` to give the persistent reference back before returning or storing the value:

```cpp
// Keep long-term: Retain, then store the handle in the module's context
LangSlot handle{};
api->Retain(api, args[0], &handle);
ctx->heldObj = handle;                 // persistent handle in module state

// Give back: return a retained value without leaking the pin
LangSlot borrow{};
if (api->ReleaseToBorrow(api, ctx->heldObj, &borrow) == LANG_OK) {
  return borrow;                       // the borrow slot goes to the VM
}
```

`OpenScope`/`CloseScope` open and close a release scope inside the call: values handed out after OpenScope (Make*/Get/Next/Call results) release in one batch at CloseScope instead of waiting for the call's end — a module that creates many intermediate values inside one call (json parsing) keeps its memory peak flat. Scopes nest; CloseScope closes the innermost open scope and releases its handouts.

The thread and GC-safepoint contract: `Call`, `CallEx` and `Spawn` must run on an executor thread (never on a thread the module owns); coroutine spawning goes through `Spawn`, and background threads' completion callbacks post through the event loop. From a thread the module owns only three entries are safe: `Post` in the event-loop table, `Wake` in the coroutine table and `IsVmShuttingDown` in the `vm` table; every other entry runs on an executor thread or inside an event-loop callback. The host must stop its threads' ALang calls after `Run()` returns and before VM destruction.

### 22.9 Coroutine Support (yield)

Native modules can support coroutine yield for asynchronous operations. The basic pattern:

```cpp
// the async context struct (the callback's first parameter is the api
// captured at post time, so no copy is stored here)
struct MyAsyncCtx {
  void *coro;       // api->coro->Frame(api)
  int someData;
};

// the callback: resumes the coroutine when the operation completes
static void OnComplete(LangModuleApi *api, void *ctx) {
  auto *mc = (MyAsyncCtx *)ctx;
  LangWakeOpts wakeOpts;
  LANG_STRUCT_INIT(wakeOpts);  // zeroed, with structSize filled in
  wakeOpts.frame = mc->coro;
  wakeOpts.ioContext = mc;
  int delivered = LANG_WAKE_REJECTED;
  api->coro->Wake(api, &wakeOpts, &delivered);
  api->loop->Stop(api);
}

// the native function
static LangSlot MyAsyncFunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // the resume path: return the result
  if (api->coro->ResumeContext(api) != nullptr) {
    auto *ctx = (MyAsyncCtx *)api->coro->ResumeContext(api);
    LangSlot result = ctx->someData ? api->MakeString(api, "done", strlen("done")) : api->MakeString(api, "", 0);
    delete ctx;
    return result;
  }

  // the first call: start the async operation and yield
  auto *ctx = new MyAsyncCtx{api->coro->Frame(api), 42};
  StartAsyncOperation(ctx);            // start async
  LangParkOpts parkOpts;
  LANG_STRUCT_INIT(parkOpts);
  parkOpts.ioContext = ctx;
  int resumed = LANG_RESUMED;
  api->coro->Park(api, &parkOpts, &resumed);  // LANG_PARKED = yielded
  return api->MakeVoid(api);              // the yield path's return value
}
```

How the yield path works:
- `Park` sets the coroutine state to `CORO_WAITING`, pausing the current coroutine
- The `LangSlot` returned afterwards (usually `MakeVoid()` or `MakeString("", 0)`) is discarded by the VM (the yield path). When the coroutine resumes, the instruction re-dispatches and the function is called again
- On the second call `api->coro->ResumeContext(api) != nullptr`, so the function takes the resume path and returns the real result

### 22.10 Error Handling

Modules report errors with `RaiseError(api, info)` and return normally; `info` is the length-prefixed `LangErrorInfo` (`structSize` + type name + message + extension-attribute arrays, a `nullptr` type name giving the plain RuntimeError shape). The VM consumes the report at that native call's completion boundary and throws the equivalent typed exception within its own frame; ALang-side catching behaves exactly as before (typed catch, exception attributes, position info).

```cpp
static LangSlot SafeDivide(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    LangErrorInfo info;
    LANG_STRUCT_INIT(info);
    info.msg = "divide requires two integers";
    api->RaiseError(api, &info);  // the VM raises the equivalent exception at the call boundary
    return api->MakeVoid(api);
  }
  if (args[1].value.intVal == 0) {
    LangErrorInfo info;
    LANG_STRUCT_INIT(info);
    info.typeName = "ZeroDivisionError";
    info.msg = "division by zero";
    api->RaiseError(api, &info);
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, args[0].value.intVal / args[1].value.intVal);
}
```

Errors with extension attributes (OSError `.path`/`.errno`, JSONDecodeError `.position`) fill the struct's `attrNames`/`attrValues`/`attrCount`; each value's LangSlot type determines the exposed attribute type (INT/FLOAT/STRING).

`PendingError(api, out)` queries and consumes the current call's pending report and returns whether one was reported. Two uses: a module may check after a call and handle the failure itself (handling consumes the report, so the outer boundary does not raise), and an ALang exception escaping a nested `Call` no longer crosses the boundary as a C++ exception — it lands in the pending slot, where the module reads it out through `PendingError` (the type name, message and extension attributes borrow the call state and stay valid until the next VM call entry on the same thread) or lets the outer call boundary raise it as usual.

### 22.11 A Complete Example

A complete native module example:

```cpp
// my_module.cc
#include "lang_module.h"
#include <cstring>

static LangSlot Hello(LangModuleApi *api, LangSlot *args, int argc) {
  const char *name = (argc > 0 && args[0].type == LANG_SLOT_STRING)
                     ? args[0].value.strVal : "world";
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return api->MakeString(api, buf, strlen(buf));
}

static LangSlot MakePerson(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  api->Set(api, obj, api->MakeString(api, "name", strlen("name")),
           (argc > 0) ? args[0] : api->MakeString(api, "unknown", strlen("unknown")), LANG_SET_PUT);
  api->Set(api, obj, api->MakeString(api, "score", strlen("score")), api->MakeInt(api, 100), LANG_SET_PUT);
  return obj;
}

static const LangFunctionReg kExampleFunctions[] = {
    LANG_FUNC("hello", Hello, nullptr, 1, nullptr),
    LANG_FUNC("makePerson", MakePerson, nullptr, 1, nullptr),
    LANG_FUNC_END,
};

static int Init(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kExampleFunctions)) {
    return 1;
  }
  return 0;
}

LANG_MODULE_ENTRY(Init);
```

Compiling:
```bash
g++ -shared -fPIC -o libmy_module.so my_module.cc -I/path/to/lang/api
```

Using it in ALang:
```
import my_module

msg = my_module.hello("Alice")
assert(msg == "Hello, Alice!")

p = my_module.makePerson("Bob")
assert(p.name == "Bob")
assert(p.score == 100)
```

### 22.12 Native Classes: ALang Declaration and Native Bindings

An ALang class is declared in source. A native module binds native functions to the class after the class is defined: the module that declares the class calls a bind function the native module provides, at module level, with the class as an argument. The class argument reaches the native function as a `LANG_SLOT_CLASS` slot; reading a class export through `Import` and `Get` yields the same kind of slot.

```al
# shapes.al
import shapes_native

class Point {
  x = 0
  y = 0
}

shapes_native.bindPoint(Point)
```

The bind function uses two entries of the object table:

| Entry | Purpose |
|---|---|
| `BindMethod(api, cls, reg)` | Makes the native function of the row a method of the class under the name `reg->name`. A call `obj.name(args)` on an instance of the class, or of a class that inherits from it, runs the native function with `Receiver` returning the instance; keyword arguments resolve through `reg->argNames`. The ALang methods of the class win over a binding: when the class chain of the instance has an ALang method of that name, that method is called, so a class that inherits from the bound class overrides the binding with an ALang method of the same name. Returns `LANG_INVALID_ARG` when `cls` is not a class slot, when `cls` or one of its ALang base classes already has an ALang method of that name, or when `cls` already carries a binding under that name |
| `BindConstructor(api, cls, reg)` | Makes the native function of the row the constructor of the class. Constructing an instance of the class, or of a class that inherits from it, binds the declared attributes first and then runs the constructor of every bound class in the inheritance chain, base classes first; the arguments are the construction arguments and `Receiver` returns the new instance. A constructor attaches native data with `Wrap` and reports a failure with `RaiseError`; the failure is raised at the construction site. Returns `LANG_INVALID_ARG` when the class already carries a constructor |

Rules:
- The class is declared in ALang source. The compiler reads the attribute table of a base class at compile time and cannot see a class that is only registered at runtime, so a module cannot register an inheritable class on its own.
- The binding happens once, after the class is defined. The module that declares the class is the place to bind: it imports the native module and calls the bind function at module level, and every other module imports that module to obtain the same bound class.
- A bound function follows the rules of a module-level function: its signature is `(api, data, args, argc)`, it must not let a C++ exception escape, and it must not park a coroutine.
- Users inherit a bound class with the existing syntax (`class ColoredPoint(Point) { ... }`), and `type(x).name` reports the name of the declaring class of the instance.



---

**Part 5 · Reference and Appendix**

---

## 23. Syntax Reference
This chapter is a lookup reference: the keyword list, paired symbols, every use of brackets and the colon, and source-file encoding rules.

### 23.1 Keywords

The keywords below are defined in `keyword.list` and cannot serve as identifiers:

| Keyword | Aliases | Description |
|--------|------|------|
| `function` | `func`, `def`, `method` | function definition |
| `class` | `cls` | class definition |
| `if` | - | conditional |
| `elif` | - | else-if shorthand, equivalent to `else if` |
| `else` | - | else branch |
| `for` | - | for-in loop |
| `while` | - | while loop |
| `break` | - | exit a loop |
| `continue` | `cont` | next loop iteration |
| `pass` | - | a no-op statement |
| `return` | - | return statement |
| `import` | - | import a module |
| `as` | - | import alias |
| `this` | `self` | the instance reference |
| `try` | - | exception handling |
| `catch` | - | exception catching |
| `throw` | - | throw an exception |
| `finally` | - | the finally block |
| `void` | - | the no-value type / literal |
| `yield` | - | explicit coroutine yield |
| `co` | - | coroutine creation |
| `graph` | - | graph definition |
| `ops` | - | the tensor-operator namespace |
| `extern` | - | outer-variable declaration (a nested function referencing an outer scope) |

> Note: `true` and `false` are not keywords but boolean literals (matched in the lexer via `TYPE(bool)`, taking precedence over identifiers). `not` is not a keyword but a logical operator (equivalent to `!`, matched as an operator in the lexer). None of the three can serve as identifiers.

### 23.2 Reserved Keywords

| Keyword | Description | Parsing behavior |
|--------|------|---------|
| `inline` | an inline modifier | compile error; the message asks for the modifier to be removed |
| `static` | a static modifier | compile error; the message asks for the modifier to be removed |
| `const` | a constant modifier | a read-only binding (effective on variable declarations, see §3.5; class attributes and other forms silently ignored) |
| `weak` | a weak-attribute modifier | contextual keyword: only effective on a bare `weak name` attribute declaration inside a class body (see §7.1.2); anywhere else an ordinary identifier |
| `do` | a do-while loop | reserved; using it is a parse error |
| `goto` | an unconditional jump | reserved; using it is a parse error |

---

### 23.3 Paired Symbols (Block-Closing Paired Symbols)

#### 23.3.1 `()` Parentheses

| Use | Example | Notes |
|------|------|------|
| Expression grouping | `(a + b) * c` | changes operator precedence |
| Function parameter lists | `function foo(a, b)` | a function's formal parameters |
| Function calls | `foo(1, 2)` | calls with actual arguments |
| Class/object initialization (named) | `Point(x=5, y=3)` | initializing by attribute name |
| Class/object initialization (positional) | `Point(5, 3)` | initializing in declaration order |
| Empty initialization | `Point()` | using the defaults |
| Module initializers | `import m(level=3)` | overriding module variable defaults at import |

Syntax rules:
- Control-flow conditions (`if`/`while` etc.) do not require parentheses (`if x > 5 {`, not `if (x > 5) {`); written parentheses are merely expression grouping, not syntactically mandated
- Commas inside parentheses separate expressions or arguments
- Object initialization supports both named `(key=val)` and positional `(val1, val2)` syntax
- `(expr)` is expression grouping, not a single-element list (distinct from `[expr]`)

#### 23.3.2 `[]` Square Brackets

| Use | Example | Notes |
|------|------|------|
| List literals | `[1, 2, 3]` | creates a list |
| A single-element list | `[42]` | a single element must use `[]` |
| An empty list | `[]` | creates an empty list |
| Nested lists | `[[1, 2], [3, 4]]` | multi-dimensional lists |
| Subscript access | `arr[0]` | 0-based indexing |
| Negative subscript access | `arr[-1]` | -1 is the last element |
| Slice syntax | `arr[1:5]` | the `[start:end]` form |
| Slicing with a step | `arr[1:5:2]` | the `[start:end:step]` form |
| Omitted-bound slices | `arr[:5]`, `arr[2:]`, `arr[::-1]` | start/end/step omitted |
| Expression slices | `arr[a:b:c]` | start/end/step may be expressions |

Syntax rules:
- `[42]` is a single-element list, strictly distinct from `(42)` (expression grouping)
- Subscript access supports negative indices
- In slice syntax `:` separates; start/end/step are all omissible
- Slices never error on out-of-range bounds; out-of-range access truncates automatically

#### 23.3.3 `{}` Braces

| Use | Example | Notes |
|------|------|------|
| Code blocks | `if x > 5 { body }` | statement bodies |
| Function bodies | `function foo() { body }` | function definitions |
| Class bodies | `class Point { attrs }` | class definitions |
| Graph bodies | `graph net() { body }` | graph definitions |
| Dict literals | `{"a": 1, "b": 2}` | key-value pairs, `:`-separated |
| Set literals | `{1, 2, 3}` | comma-separated, no colon |
| Formatted-string interpolation | `%"value = {x}"` | expressions embedded in `%"..."` |
| Escaped braces | `%"{{literal}}"` | `{{` outputs `{`, `}}` outputs `}` |

Syntax rules:
- Code blocks use `{ }`; whitespace and indentation carry no meaning
- Inside `%"..."` formatted strings, `{ }` marks interpolation expressions
- An `{expr}` with a colon in an initializer is a dict literal: the `{key: val}` form evaluates to a dict
- `{expr, expr}` without a colon is a set literal
- Empty `{ }` is an empty dict (not an empty set)

#### 23.3.4 `""` Double Quotes

| Use | Example | Notes |
|------|------|------|
| String literals | `"hello world"` | defines a string |
| The empty string | `""` | a zero-length string |
| The formatted-string prefix | `%"..."` or `f"..."` | a formatted string |
| Multi-line strings | `"line1\nline2"` or a literal newline | strings may contain newlines |

Escape sequences:
| Sequence | Description |
|------|------|
| `\'` | a literal single quote |
| `\"` | a literal double quote |
| `\\` | a literal backslash |
| `\?` | a literal question mark |
| `\n` | newline |
| `\r` | carriage return |
| `\t` | tab |
| `\v` | vertical tab |
| `\a` | bell |
| `\b` | backspace |
| `\e` | the ESC character (U+001B) |
| `\f` | form feed |
| `\xNN` | a hex escape (exactly two digits): in strings it yields codepoint U+00NN (UTF-8 encoded as a multi-byte sequence when `NN >= 0x80`); in `b"..."` byte strings a raw byte `0xNN` |
| `\uXXXX` | a Unicode escape (exactly 4 hex digits): yields the codepoint UTF-8 encoded; surrogate pairs merge automatically and lone surrogates are a compile error; illegal in `b"..."` byte strings |
| `\UXXXXXXXX` | a Unicode escape (exactly 8 hex digits, codepoint <= U+10FFFF, beyond that a compile error); illegal in `b"..."` byte strings |
| `\0` ... `\377` | octal escapes (1-3 octal digits, value <= 0o377, beyond that a compile error): in strings they yield codepoint U+00NN (UTF-8 encoded when >= 0x80); in `b"..."` byte strings raw bytes |

Syntax rules:
- Strings may use double `""` or single `''` quotes; the two are equivalent
- Inside the `%"..."` (or `%'...'`) formatted-string prefix, `{expr}` interpolates
- Strings may span lines (containing literal newlines)
- Unlisted escapes (e.g. `\q`, `\8`, `\9`) are compile errors (`unexpected string literal`); `\u`/`\U` in `b"..."` byte strings are compile errors too

#### 23.3.5 `''` Single Quotes

Two single quotes work exactly like two double quotes, and the two forms are interchangeable.

#### 23.3.6 `<>` Angle Brackets (Compound Operators)

| Use | Example | Notes |
|------|------|------|
| The output operator | `<: "hello"` | standard output (`<:` is a two-character compound token) |
| The input operator | `>: x` | standard input (`>:` is a two-character compound token) |

Syntax rules:
- `<>` is not used as an independent bracket pair
- `<:` and `>:` are independent compound operators (single tokens of two characters each)
- `print()` is the built-in function equivalent to `<:`

#### 23.3.7 `'''...'''` Triple Single Quotes (Block Comments)

The `'''` triple-quote block comment:

```al
'''SKIP
# everything here is ignored directly by the parser
# suitable for temporarily disabling a large block of code

function SkippedCode() {
  return 42
}
'''
```
Syntax rules:
- Starts with three consecutive single quotes `'''` and ends with three `'''`
- Opening and closing quotes must match (`'''` cannot mix with `"""`)
- Supports a single line (`'''comment'''`) as well as multiple lines
- May appear mid-expression: `x = 5 '''comment''' + 3`
- Two quotes `''` are the empty-string literal (not a comment); four quotes `''''` are a `'''` comment start plus one stray `'`
- No nesting: the first `'''` closes the comment

#### 23.3.8 `"""..."""` Triple Double Quotes (Block Comments)

The double-quote version, fully equivalent to `'''...'''`:

```al
"""SKIP
# everything here is ignored directly by the parser
function Skipped() {
  return 0
}
"""
```

Syntax rules:
- Starts and ends with three consecutive double quotes `"""`
- Fully equivalent to `'''...'''`; choose as needed
- Single-line, inline, and multi-line forms (as §23.3.7)
- Two quotes `""` are the empty-string literal (not a comment)

#### 23.3.9 `/*...*/` Block Comment Symbols

Fully equivalent to the triple quotes:

```al
/*SKIP
# everything here is ignored directly by the parser
function Skipped() {
  return 0
}
*/
```

Syntax rules:
- Starts with `/*`, ends with `*/`
- Equivalent to triple-quote comments; choose as needed
- Single-line, inline, and multi-line forms (as §23.3.7)

---

### 23.4 Bracket-Purpose Summary

The important distinctions:

| Syntax | Meaning | Notes |
|------|------|------|
| `[1, 2, 3]` | a list literal | comma-separated elements |
| `[42]` | a **single-element list** | square brackets around one element produce a list |
| `(expr)` | **expression grouping** | parentheses around an expression change precedence |
| `(42)` | expression grouping (the value 42) | parentheses around one value yield that value itself |
| `{1, 2}` | a set literal | comma-separated, no colon |
| `{"a": 1}` | a dict literal | key-value pairs, colon-separated |
| `"text"` | a string literal | double quotes |
| `%"text {x}"` | a formatted string | double quotes with a `%` prefix, interpolating |

### 23.5 Code Blocks

Code blocks use `{ }` (C style):

```al
if x > 5 {
  <: "greater"
}

function Foo() {
  x = 10
  return x
}
```

Note: spaces and tabs only separate tokens; they never delimit blocks (blocks are delimited by `{}`).

### 23.6 The Many Uses of `:`

`:` is multi-purpose; its meaning depends on context:

| Context | Use | Example |
|--------|------|------|
| Type annotation (prefix) | annotating a declaration | `x : int = 5` |
| Type annotation (suffix) | annotating a value | `x = 5 : int` |
| Type annotation (declaration) | declaring without assigning | `x : int` |
| Return annotation | a function's return type (runtime-checked) | `function foo() : int` |
| Parameter annotation | a function parameter type (parsed then discarded today, never checked) | `function foo(a : int)` |
| for-in | the iteration separator | `for x : arr { }` |
| Slices | separating start/end/step | `arr[1:5:2]` |
| Dicts | the key-value separator | `{"key": "value"}` |

Declaring a name without a type annotation and without a value does not use `:`: a name on a line by itself is the declaration (see §3.4.1).

### 23.7 Source-File Encoding

- Source files are UTF-8. String literals, f-strings, and comments pass UTF-8 bytes through transparently; Unicode letters in identifiers follow the "Identifier Naming Rules".
- A UTF-8 BOM (`EF BB BF`) at the start of the first line is skipped automatically by the lexer, consistent with `fs.readFile`'s BOM stripping (§16) and the standard-input path; BOM-less files are unaffected.
- A first-line `#!al` shebang (§18.6) may coexist with a BOM (BOM first).
- Line endings normalize to LF semantics: a `\r` immediately before each line's `\n` (Windows CRLF endings) is stripped silently by the lexer, so CRLF and LF sources parse identically (files checked out with Windows editors / git autocrlf work directly). A stray `\r` mid-line (not at line end) remains an illegal character, reported as the escaped form `'\x0d'` rather than an invisible null.

---

## 24. Naming Conventions

Identifier casing, private-member prefixes, and the built-in-name collision rules are defined here; the compiler issues guiding errors per this chapter.

### 24.1 Identifier Naming Rules

Identifiers (variables, functions, classes, etc.) must start with a letter (`a-z`/`A-Z`), an underscore `_`, or a Unicode letter, followed by letters, digits, underscores, or Unicode letters. The ASCII regex: `[a-zA-Z_][a-zA-Z0-9_]*`. Identifiers are case-sensitive. Unicode letters are supported: non-ASCII characters judge by the Unicode XID_Start (first) / XID_Continue (subsequent) classes (Unicode 16.0), and UTF-8 sequences must be valid (strict RFC 3629: overlong encodings, surrogates, beyond U+10FFFF, and truncation all error); combining marks (class Mn, e.g. U+0301) cannot start an identifier but may continue one. No NFC/NFD normalization: composed and decomposed forms are distinct identifiers. Invisible format characters (class Cf: zero-width space U+200B, bidi controls U+202A-202E, U+FEFF, etc.), symbols, and emoji are not identifier characters and error clearly at lex time. Keywords remain ASCII; an XID_Continue suffix makes `ifπ` lex as one identifier. Module/directory naming remains ASCII-only for now. Identifier length has no explicit cap (the lexer buffers lines dynamically).

### 24.2 Casing Conventions

| Category | Convention | Examples |
|------|------|------|
| User functions | **PascalCase** | `function Fibonacci(n)`, `function ParseAction()` |
| Class names | **PascalCase** | `class Point`, `class StreamReader` |
| Class methods | **PascalCase** | `function SetValue()`, `function IsAlive()` |
| Local variables | **camelCase** | `actionPos`, `emptyCount`, `baseVal` |
| Class attributes | **camelCase** | `this.count`, `this.filePath` |
| Module/directory names | snake_case allowed | `math_utils`, `string_utils` |
| File names | snake_case allowed | `test_array_methods.al`, `repl_utils/` |

### 24.3 snake_case Rejection

Built-in type method names must be camelCase. The VM explicitly rejects snake_case and other misspellings at method dispatch with guiding errors:

| Misspelling | Correct | Error message |
|--------------------|--------------------|----------|
| `.to_string()` | `.toString()` | `'to_string' is incorrect, use 'toString'` |
| `.startswith()` | `.startsWith()` | `'startswith' is incorrect, use 'startsWith'` |
| `.endswith()` | `.endsWith()` | `'endswith' is incorrect, use 'endsWith'` |
| `.rFind()` | `.rfind()` | `'rFind' is incorrect, use 'rfind'` |
| `.rStrip()` | `.rstrip()` | `'rStrip' is incorrect, use 'rstrip'` |
| `.to_list()` | `.toList()` | `'to_list' is incorrect, use 'toList'` |

String methods reject 4 wrong aliases (`rFind`/`startswith`/`endswith`/`rStrip`), with `rfind` and `rstrip` as the all-lowercase exceptions; list methods reject `to_string`; dict methods reject `to_string`; set methods reject `to_list` and `to_string`.

### 24.4 The Private-Member Convention

Identifiers starting with `_` (including the `__` double-underscore form) are private members:

- Module-level private: `_var`, `_func()` are accessible only inside the defining module
- Class-level private: `_attr`, `_method()` are accessible only inside class methods (bare `_attr` or `this._attr`)
- Accessing a `_`-prefixed member from outside (e.g. `module._var`, `obj._attr`) is a compile-time error (and a runtime error on dynamic paths)

### 24.5 Built-in Function Naming

| Category | Convention | Examples |
|------|------|------|
| Built-in type constructors | lowercase | `int()`, `float()`, `str()`, `bool()`, `list()`, `set()`, `dict()`, `tensor()`, `bytes()`, `void()`, `fstr()` |
| Built-in global functions | lowercase | `len()`, `range()`, `type()`, `print()`, `assert()`, `eval()`, `exec()`, `chr()`, `ord()`, `abs()`, `min()`, `max()`, `exit()`, `registerExitHandler()`, `input()`, `readLine()`, `readRaw()`, `setRawMode()`, `feedInput()`, `waitGroup()` |
| Module functions | camelCase | `socket.tcpConnect`, `http.get`, `fs.readFile`, `time.timeNs`, `os.getEnv`, `signal.waitSignal` |
| Module constants | lowercase camelCase | `math.pi`, `math.e`, `logging.DEBUG`, `logging.INFO` |

The constraint (mandatory for new native/stdlib modules): functions and methods exported via the `RegisterFunctions` table of `LangModuleInit` (native modules) or by stdlib source modules must use camelCase (multi-word: a lowercase first word, e.g. `waitSignal`, `getTermSize`); single words all-lowercase (e.g. `names`, `kill`). Never export built-in APIs in PascalCase or snake_case. All-lowercase exceptions: `time.strftime` (a C standard-library name) and the string methods `str.rfind` and `str.rstrip`.

### 24.6 Reserved Words

Every keyword in the keyword list (§23.1) is unusable as an identifier. `true` and `false` (boolean literals) and `not` (a logical operator) take precedence over identifier matching in the lexer and cannot serve as identifiers.

### 24.7 Canonical Style Quick Reference

A small number of equivalent-spelling families exist in the language (historical and cross-language compatibility). This section designates the **canonical form** for each family. Non-canonical forms are legal and never rejected, but the docs, the formatter, and the lint all steer toward the canonical column; new code should use the canonical form consistently. Spellings carried over from other languages are NOT equivalent families (e.g. `for x in arr`, `lambda`, `__init__`): they are not legal syntax and produce a guiding error instead (§5.2.2, §6.1, §7.2, §8.1).

| Family | Canonical | Non-canonical (legal) |
|--------|-----------|----------------------|
| Function keyword | `function` | `func`, `def`, `method` |
| Class keyword | `class` | `cls` |
| else-if | `else if` | `elif` |
| Logical not | `!` | `not` |
| continue | `continue` | `cont` |
| Instance reference | `this` | `self` |
| f-string prefix | `%"..."` | `f"..."`, `%'...'`, `f'...'` |
| Comments | `#` | `//`, `/* */`, `''' '''`, `""" """` |
| String quotes | `""` | `''` |
| Type annotation position | prefix `x : int = 5` | suffix `x = 5 : int`, bare `x : int` |
| dict insertion | `put` | `insert` |
| dict lookup | `contains` | `has` |
| list append | `push` | `append` |
| String trimming | `trim` | `strip` (except the `lstrip`/`rstrip` scenarios) |
| json serialize/parse | `json.stringify` / `json.parse` | `json.dumps` / `json.loads` |
| Output | statement-level `print(x)`; streaming/no-space `<: x` | mixing the two (pick one per function) |
| Import-initializer separator | `,` | `;` |
| Length read | the `.len` property | `len(x)` (prefer the property for containers) |

Canonicalization is not a language hard constraint: the compiler never rejects a non-canonical form and no new rejection tables are added for existing aliases (the §24.3 snake_case rejections and the per-method guiding errors still apply). The formatter's canonicalize mode (§26.3) and the lint style hints (`als --check --strict`) both follow this table.

---

## 25. Appendix: Complete Example Programs

This appendix collects runnable full-program samples; smaller fragment examples appear in each chapter's body.

### 25.1 A Basic Example

```al
#!al
# a Hello World example

function Main() {
  <: "Hello, ALang!\n"
  
  x = 10
  y = 20
  <: %"x + y = {x + y}\n"
  
  arr = [1, 2, 3, 4, 5]
  sum = 0
  for n : arr {
    sum = sum + n
  }
  <: %"sum of list = {sum}\n"
}

Main()
```

### 25.2 A Class Example

```al
#!al
# a class definition example

class Person {
  name = "unknown"
  age = 0
  
  function Greet() {
    <: %"Hello, I'm {this.name}, age {this.age}\n"
  }
  
  function SetAge(a) {
    this.age = a
  }
}

p = Person(name="Alice")
p.SetAge(25)
p.Greet()
```

### 25.3 A Module Example

```al
#!al
# a module usage example

import math_utils as math

result = math.factorial(5)
<: %"5! = {result}\n"

import config(environment="production")
<: %"Environment: {config.environment}\n"
```
## 26. Language Server (als)

`als` is the official ALang language server (the ALang equivalent of
clangd). It shares the interpreter's frontend (lexer/parser/compiler), so
diagnostics are semantically identical; it implements LSP 3.17 over stdio
and works with any LSP client.

### 26.1 Command-Line Forms

| Command | Behaviour |
|---|---|
| `als` | Run the language server (LSP JSON-RPC over stdin/stdout); prints a hint and exits when stdin is a TTY |
| `als --check <file>` | One-shot diagnostics for one file: prints a JSON array of diagnostics, exit code 0/1 (1 when errors); `--semantic` adds compiler-level diagnostics |
| `als --gen-stubs --out <dir> [--llm]` | Generate the stub and manifest files (modules.json / stdlib.json / intrinsics.json / builtins.json); `--llm` additionally writes `llm_context.md`, a single-file LLM quick reference (a canonical style table, a common-mistake table, the builtin API list, the exception hierarchy, and the native module list) that can be injected whole as a model system prompt |
| `als --version` | Print the version |

Each diagnostic object printed by `--check` carries the fields `file`,
`line` (1-based), `col` (1-based), `len` (bytes), `severity`
(`error`/`warning`), and `message`. Syntax-level diagnostics use
statement-level error recovery: one file reports multiple diagnostics
(capped at 50), so later statement errors are no longer hidden by the
first one.

### 26.2 Capability Matrix

- Text sync: full (`TextDocumentSyncKind.Full`)
- Diagnostics: `publishDiagnostics` (parse level; `--semantic` extends it to compile level)
- Outline/symbols: `documentSymbol` (hierarchical), `workspace/symbol`
- Folding: `foldingRange` (block level)
- Selection: `selectionRange` (AST node chains)
- Navigation/rename: `definition`, `references`, `documentHighlight`, `rename` (with `prepareRename`)
- Hover: `hover` (a plaintext declaration form covering
  annotation/inference/signature/import plus the attached `#` doc block;
  stub manifests cover native/stdlib/builtin names)
- Completion: `completion` (member access: import members, builtin methods chosen by
  receiver type, and `this.` class members; contexts cover type annotations, imports, and
  the default scope; keywords and block snippets are offered; ordering is heuristic, capped
  at 120 items)
- Signature help: `signatureHelp` (a backward token walk locates the enclosing call,
  including multi-line and nested calls; top-level commas pick `activeParameter`; the
  callee resolves through document declarations (fn/graph) and then through the stub
  manifests)
- Inlay hints: `inlayHint` (the compiler's own inference records the initializer type of
  every unannotated name-target assignment, using the same engine as the annotation checks;
  each `": type"` hint attaches in the gap after the target name; analysis diagnostics go
  to a scratch sink, and published diagnostics stay parse-level)
- Code actions: `codeAction` (when the cursor rests on an unannotated name-target
  assignment, exactly one refactor action is offered: title `Annotate 'x' as 'type'`, with
  a WorkspaceEdit inserting `": type"` at a zero-width range right after the name;
  annotated targets and broken parses yield no actions)
- Call hierarchy: `prepareCallHierarchy` + `incomingCalls`/`outgoingCalls` (prepare resolves
  the innermost function/method containing the position, and the declaration with the widest
  name coverage wins; incoming maps identifier occurrences, the same machinery as references,
  to the innermost enclosing function, and definition names never count as call sites;
  outgoing reads the analysis pass's callee records and resolves top-level function/graph
  declarations only, so method and constructor calls stay unresolved, a documented v1
  boundary; open documents walk their live parse, never-opened files resolve through the
  index snapshot, and NO ad-hoc re-parse happens because the frontend AST pools are
  single-alive (a second parse while document parses are held corrupts the pools))
- Type hierarchy: `prepareTypeHierarchy` + `supertypes`/`subtypes` (class base chains resolve
  across open documents and indexed files; the index collects each file's definition lines and
  base names at rebuild time)
- Semantic highlighting: `semanticTokens/full` (lexical keyword/operator/comment/string/number plus analysis-pass type/function; type annotations and class names are colored as type, and function/method definition names and call callees are colored as function; records embedded inside string literals are skipped, and the semantic classification wins over the lexical keyword at coinciding starts)
- Formatting: `documentFormattingProvider`, `documentRangeFormattingProvider`
- Position encoding: negotiated via `positionEncodings`; `utf-8` is preferred
  (byte columns pass through), with `utf-16` as the fallback

### 26.3 Formatting Rules

The als formatter is a comment-preserving token-level formatter with fixed
rules:

- 4-space indent; `{` stays on its header line; a multi-line block's `}`
  gets its own line, `} else {` / `} elif ... {` stay on one line
- One space around binary operators; one space after commas; `(`/`[` hug
  their call target; unary operators hug their operand
- Slice colons stay compact (`s[1:3]`); all other colons are spaced
  (`x : int`, `a ? b : c`)
- Comment content and blank lines are preserved verbatim; long lines are
  never re-wrapped; no quote normalization (string literals re-emit their
  original source slices)
- Blocks written on one source line (`if x { return 1 }`) stay single-line
- Hard requirements: formatting is idempotent (formatting its own output
  changes nothing); comments are preserved

### 26.3.1 Strict lint (`als --check --strict`)

`--strict` appends WARNING-severity lint hints to the diagnostics JSON (they
are never reported as errors), covering three families:

- **duplicate top-level definitions**: the same top-level function name
  defined more than once (the later one silently wins at runtime)
- **snake_case user identifiers**: top-level function names containing an
  underscore (the canonical form is PascalCase, §24.7; builtin-API camelCase
  is unaffected)
- **unused imports**: the bound name (alias or last module-namespace segment)
  never appears again after the import statement

The checks are a token-stream scan after parsing
(design/ai_affinity_plan.md section 3.4); they are advisory and never
blocking.

### 26.4 Tooling Tests

als consistency tests live in `tests/lsp/` (ALang scripts that drive the
real als over stdio with scripted JSON-RPC assertions) and `tests/ut/lsp/`
(C++ unit tests for JSON-RPC framing and formatter idempotency); the
reusable frontend layer (`Frontend::Parse`) is covered by
`tests/ut/frontend/`.

---

## 27. Version Information

- Language version: v0.1 (injected as `LANG_VERSION` by the build script `build.sh`; the version 1.0 declared in the CMake `project` does not determine the language version)
- Capabilities and limitations: the language has a trace-based JIT with x86-64 and ARM64 backends, including Apple Silicon W^X and the Windows Win64 ABI. The JIT covers int/float arithmetic, object attributes, method inlining, class-init caching, and related optimizations. `co`/`yield`/`waitGroup` coroutines integrate with socket/http/fs/os/time I/O. The standard library provides the native re/socket/http/math/array/fs/path/time/os/json/pty/sys/debug modules and the logging module written in ALang source. Limitations: circular imports are unsupported; the JIT does not support string operations, exception handling, dict/set operations, multiple-inheritance attribute remapping, etc. (details in §21.6.8).

---


## 28. Discriminant and Dispatch Idioms

This chapter defines the recommended forms for discriminants (finite vocabularies such as
states, actions, and protocol tags) and dispatch logic. The idioms are combinations of existing
syntax and introduce no new semantics. Two measured facts motivate them: a misspelled bare
string literal in a discriminant comparison passes silently, and the vocabulary exists only as
literals repeated at every comparison site; and type-name discrimination costs about an order
of magnitude more than method dispatch (one builtin `type()` call is ~190 ns, one method call
~22 ns, see §21.6).

### 28.1 Discriminant vocabularies as module-level const tables

Define a finite vocabulary (state-machine states, event actions, protocol kinds) as module-level
`const` named constants, and reference the constant at every comparison site instead of writing
the literal:

```
# lexer states (closed vocabulary)
const ST_GROUND = 0
const ST_ESC = 1
const ST_CSI = 2

# mouse event kinds (string-valued: the value crosses a wire boundary)
const MK_DOWN = "down"
const MK_MOVE = "move"
```

Rules:

- Constants must be declared at module level. `const` inside a `class` body is ignored (§3.5),
  a plain module variable can be rewritten from outside (§13.1.9), and only `const` is read-only.
- Use UPPER_SNAKE_CASE names (§24).
- Tier the values: vocabularies whose values cross a wire format (JSON, protocol parsing) keep
  string values, and the boundary converts the external string into the vocabulary constant
  exactly once; purely internal hot-path vocabularies use int values (int compares ride the
  fastest interpreter and JIT paths, see §21.6.4).
- Comparison sites always reference the constant name. Literals are allowed in exactly two
  places: the constant definition and the wire-format parsing boundary.

### 28.2 Long dispatch chains as dict tables

When a comparison chain over one variable grows past 4 branches, rewrite it as a dict lookup.
Functions are first-class values (a function can be assigned to a variable, stored in a
container, and passed as an argument; closures in §6.5, `function` is a legal annotation type
name in §3.3.5) and can serve as table entries:

```
# module-level table, built once
_HANDLERS = {
    "open": HandleOpen,
    "save": HandleSave,
    "close": HandleClose,
}

function Dispatch(action) {
    fn = _HANDLERS.get(action)
    if fn != void {
        return fn()
    }
    throw ValueError(%"unknown action: {action}")
}
```

A dict lookup locates the entry with one hash (§11); its cost does not grow with the branch
count, while a comparison chain pays per branch. The table also collapses "every legal action"
into one enumerable place.

### 28.3 Type discrimination through isinstance or polymorphism

The `type(x).name == "ClassName"` form has two problems: a subclass instance does not match
(the comparison is an exact name match, ignoring the inheritance chain), and every `type()`
call pays about 190 ns of builtin dispatch. Preferred forms, in order:

1. **Polymorphism**: write the dispatch as a base-class method that subclasses override. One
   method call costs about 22 ns, and adding a subclass requires no change to the dispatcher
   (§7).
2. **isinstance**: use it when code must branch on type but a method does not fit. It matches
   subclasses through the inheritance chain (MRO, see §15 builtin table).
3. Use `type(x).name` only for logging and diagnostics, never for logic.

```
# polymorphic form (preferred)
class Shape {
    function Draw(canvas) {
        throw NotImplementedError("Shape.Draw")
    }
}
class Circle(Shape) {
    function Draw(canvas) {
        canvas.DrawCircle(...)
    }
}
for s in shapes {
    s.Draw(canvas)          # one virtual call per shape
}

# isinstance form (when methods do not fit)
if isinstance(ev, MouseEvent) {
    ...
} elif isinstance(ev, KeyEvent) {
    ...
}
```

### 28.4 Errors are thrown, not returned as status strings

The `return "ok"` / `return "error: too large"` form forces every caller to compare strings,
couples the status decision to the message text, and lets a misspelled status string pass
silently. Instead:

- return a bool for binary outcomes;
- throw on failure (§8) and let the error message travel with the exception object;
- for multi-valued states (loading/ok/empty), use int constants (§28.1).

```
# before
function Load(path) {
    ...
    return "ok"              # caller: if r == "ok" { ... }
}

# after
function Load(path) {
    ...
    return data              # failure throws
}
# the caller wraps the call in try/catch where failure is expected
```

The native module API already follows this convention (§16.1: a failure throws the matching
exception subclass instead of returning a `void`/`""`/`-1` sentinel); this chapter extends the
convention to ALang code.

### 28.5 Performance notes

- Literals are interned at compile time: the same literal text is one runtime object, and the
  compare paths answer equality on the same object with a pointer shortcut (§21.5). Strings
  built at runtime (f-string interpolation, `str()`, `readLine`) are not interned.
- A dict/set lookup with string keys recomputes the hash on every query (§11). High-frequency
  lookups over a large vocabulary may use int keys or a prebuilt index instead.
- Open vocabularies (extensible sets such as canonical key names) are out of scope for this
  chapter: keep the string literals and document the openness at the definition site.

---
