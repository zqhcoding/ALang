import re

// Test match
m = re.match("hello", "hello world")
if m != void {
    <: "match: " + m.group()
} else {
    <: "match: no match"
}

// Test match (no match)
m2 = re.match("world", "hello world")
if m2 == void {
    <: "match no: correctly void"
} else {
    <: "match no: " + m2.group()
}

// Test search
s = re.search("world", "hello world")
if s != void {
    <: "search: " + s.group()
} else {
    <: "search: no match"
}

// Test fullmatch
f = re.fullmatch("hello", "hello")
if f != void {
    <: "fullmatch: " + f.group()
} else {
    <: "fullmatch: no match"
}

f2 = re.fullmatch("hello", "hello world")
if f2 == void {
    <: "fullmatch no: correctly void"
} else {
    <: "fullmatch no: " + f2.group()
}
