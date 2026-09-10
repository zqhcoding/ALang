#!al
# Stage 3: whitespace/indentation have NO block semantics (SPEC §17.2 —
# C-style `{}` blocks, "空格和制表符只起分隔作用"). Leading indents, tabs,
# mixed indentation and dedents are purely cosmetic. A dedent does NOT
# close a `{` block (that error shape is pinned in
# test_dedent_no_autoclose.expected).
        x = 1
	assert(x == 1)
                if true {
                            y = 2
        }
	assert(y == 2)

	function DeeplyIndented(n) {
				return n + 1
	}
	assert(DeeplyIndented(41) == 42)

# trailing whitespace and blank lines are ignored
z = 3

assert(z == 3)

<: "indent insignificant PASS"
