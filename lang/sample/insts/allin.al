#!al
# allin.al — Master entry point that imports and exercises ALL language features.
# Run with: alang -v lang/sample/insts/allin.al > allin.txt
# This file imports all sub-modules and native modules, then calls their functions.
# The -v output will show ALL tokens, ALL AST node types, and ALL instruction types.

# === Source module imports (ImportModule instruction) ===
import allin_base
import allin_class
import allin_closure
import allin_exception
import allin_co

# Import with alias → ImportModule + alias binding
import allin_class as cls_mod

# Import specific symbol → ImportModule + LoadAttr binding
import allin_closure.MakeAdder

# === Native module imports (ImportNativeModule instruction) ===
import math
import os
import time
import json
import fs
import re
import socket

# === EXERCISE NATIVE MODULES (CallIntrin / CallOps patterns) ===
<: math.PI
<: "\n"
<: math.E
<: "\n"
<: math.sin(1.0)
<: "\n"
<: math.sqrt(4.0)
<: "\n"

<: os.getEnv("HOME")
<: "\n"

<: time.timeNs()
<: "\n"

jsonData = json.encode({"key": "value"})
<: jsonData
<: "\n"

<: fs.exists("lang/sample/insts/allin.al")
<: "\n"

# === EXERCISE SOURCE MODULES ===
# Call functions from imported modules
adder5 = allin_closure.MakeAdder(5)
<: adder5(10)
<: "\n"

# Call through aliased module
cObj = cls_mod.Animal()
cObj.SetName("Parrot")
cObj.Speak()

# Call MakeAdder imported directly
directAdder = MakeAdder(7)
<: directAdder(3)
<: "\n"

# === GRAPH / TENSOR OPS (DefineGraph, LoadOps, CallOps) ===
graph TinyNet(x) {
    y = ops.add(x, x)          # CallOps: ops.add
    return y
}

<: "=== allin.al complete ===\n"