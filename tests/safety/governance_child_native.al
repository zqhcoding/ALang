#!al
# Probe for the native.load query contract: the query must agree with the
# real load decision (whitelist entry allowed, strangers denied).
import capability

if capability.query("native.load", "mymod") {
    <: "ALLOWED-MYMOD"
} else {
    <: "WRONG-MYMOD-DENIED"
}
if !capability.query("native.load", "othermod") {
    <: "DENIED-OTHER"
} else {
    <: "WRONG-OTHER-ALLOWED"
}
