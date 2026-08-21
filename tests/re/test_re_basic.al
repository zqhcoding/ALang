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

// Test fullMatch
f = re.fullMatch("hello", "hello")
if f != void {
    <: "fullMatch: " + f.group()
} else {
    <: "fullMatch: no match"
}

f2 = re.fullMatch("hello", "hello world")
if f2 == void {
    <: "fullMatch no: correctly void"
} else {
    <: "fullMatch no: " + f2.group()
}
