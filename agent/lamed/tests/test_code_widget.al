import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/layout
import ../agent/tui/code_tokenizer as ct

# Test 1: Code factory — verify all props
cd1 = widget.Code("", "", {}, {})
<: "Test 1: Code type: " + cd1["type"] + "\n"
<: "  source: " + cd1["props"]["source"] + "\n"
<: "  language: " + cd1["props"]["language"] + "\n"
<: "  lineNumbers: " + cd1["props"]["lineNumbers"] + "\n"
<: "  children.len: " + cd1["children"].len + "\n"

# Test 2: Code factory with source and language
cd2 = widget.Code("def hello():\n    return 42", "python", {"lineNumbers": true}, {})
<: "Test 2: source len: " + cd2["props"]["source"].len + "\n"
<: "  language: " + cd2["props"]["language"] + "\n"
assert(cd2["props"]["source"].len > 0, "source should be non-empty")
assert(cd2["props"]["language"] == "python", "language should be python")

# Test 3: Code layout
layout.LayoutVertical(cd2, 1, 1, 40, 5)
<: "Test 3: _x: " + cd2["_x"] + "\n"
<: "  _y: " + cd2["_y"] + "\n"
<: "  _width: " + cd2["_width"] + "\n"
assert(cd2["_x"] == 1, "x should be 1")

# Test 4: TokenizeLine for Python
pyTokens = ct.TokenizeLine("def hello(name):", "python")
assert(pyTokens.len > 0, "should have tokens")
# First token should be keyword "def"
assert(pyTokens[0]["text"] == "def", "first token should be 'def'")
assert(pyTokens[0]["tokenType"] == "keyword", "'def' should be keyword")

# Test 5: TokenizeLine for JavaScript
jsTokens = ct.TokenizeLine("function foo() {", "javascript")
assert(jsTokens.len > 0, "should have JS tokens")
assert(jsTokens[0]["text"] == "function", "first token should be 'function'")
assert(jsTokens[0]["tokenType"] == "keyword", "'function' should be keyword")

# Test 6: TokenizeLine for C
cTokens = ct.TokenizeLine("int main(void) {", "c")
assert(cTokens.len > 0, "should have C tokens")
assert(cTokens[0]["text"] == "int", "first token should be 'int'")
assert(cTokens[0]["tokenType"] == "keyword", "'int' should be keyword")

# Test 7: TokenizeLine for A-Lang
alTokens = ct.TokenizeLine("function Test() {", "alang")
assert(alTokens.len > 0, "should have A-Lang tokens")
assert(alTokens[0]["text"] == "function", "first token should be 'function'")

# Test 8: String tokenization
strTokens = ct.TokenizeLine("x = \"hello world\"", "python")
foundStr = false
for tok : strTokens {
    if tok["tokenType"] == "string" { foundStr = true }
}
assert(foundStr, "should find a string token")

# Test 9: Comment tokenization — single line
cmTokens = ct.TokenizeLine("# this is a comment", "python")
assert(cmTokens.len == 1, "single comment token")
assert(cmTokens[0]["tokenType"] == "comment", "should be comment token")

# Test 10: Comment tokenization — C style
cmCTokens = ct.TokenizeLine("// C comment", "c")
assert(cmCTokens.len == 1, "single C comment token")
assert(cmCTokens[0]["tokenType"] == "comment", "should be C comment")

# Test 11: Number tokenization
numTokens = ct.TokenizeLine("x = 42.5", "python")
foundNum = false
for tok : numTokens {
    if tok["tokenType"] == "number" { foundNum = true }
}
assert(foundNum, "should find a number token")

# Test 12: TokenColor mapping
kwColor = ct.TokenColor("keyword")
strColor = ct.TokenColor("string")
cmColor = ct.TokenColor("comment")
numColor = ct.TokenColor("number")
assert(kwColor.len > 0, "keyword should have color")
assert(strColor.len > 0, "string should have color")
assert(cmColor.len > 0, "comment should have color")
assert(numColor.len > 0, "number should have color")

# Test 13: TokenizeCode multi-line
multiSource = "def foo():\n    # comment\n    return 1"
multiTokens = ct.TokenizeCode(multiSource, "python")
assert(multiTokens.len > 0, "should have multi-line tokens")

# Test 14: Code with no language (plain text)
plainTokens = ct.TokenizeLine("just plain text", "")
for tok : plainTokens {
    assert(tok["tokenType"] == "identifier" || tok["tokenType"] == "whitespace", "plain text should be identifier or whitespace")
}

# Test 15: Identifier vs keyword distinction
identTokens = ct.TokenizeLine("myVariable = 5", "python")
foundIdent = false
for tok : identTokens {
    if tok["text"] == "myVariable" && tok["tokenType"] == "identifier" { foundIdent = true }
}
assert(foundIdent, "myVariable should be identifier, not keyword")

<: "All Code widget tests passed\n"
