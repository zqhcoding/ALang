import ../agent/tui/code_tokenizer as ct

# Test Python tokenizing
pyTokens = ct.TokenizeLine("def hello(name):", "python")
<: "Python tokens: " + pyTokens.len + "\n"
for t : pyTokens {
    <: "  " + t["text"] + " -> " + t["tokenType"] + "\n"
}

# Test multi-line
jsSource = "function foo() {\n  // comment\n  return 42;\n}"
jsTokens = ct.TokenizeCode(jsSource, "javascript")
<: "JS tokens: " + jsTokens.len + "\n"

# Test color map
kwColor = ct.TokenColor("keyword")
strColor = ct.TokenColor("string")
cmColor = ct.TokenColor("comment")
<: "Keyword color len: " + kwColor.len + "\n"
<: "String color len: " + strColor.len + "\n"
<: "Comment color len: " + cmColor.len + "\n"

# Test keyword lookup
pyKws = ct.GetKeywords("python")
<: "Python keywords: " + pyKws.len + "\n"
