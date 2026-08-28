#!al
# Regression: an import whose bound name collides with a builtin intrinsic
# (e.g. import x/input binding input) must shadow the intrinsic for the whole
# module. Covers EVERY intrinsic name registered by InitIntrinsicSymbols.
# Bare references are exercised at module scope (LoadLocal path) and inside
# a function (LoadGlobal path, the co input.Monitor() crash site), plus
# coroutine calls and alias imports.
# The exit/assert builtins are captured BEFORE the imports below shadow them,
# so Check can still abort the process on a FAIL. void is a lexer keyword
# (not a pool symbol) and is asserted to stay the void literal.
exitRef = exit

import ../import_shadow/bool
import ../import_shadow/int
import ../import_shadow/float
import ../import_shadow/str
import ../import_shadow/fstr
import ../import_shadow/bytes
import ../import_shadow/list
import ../import_shadow/set
import ../import_shadow/dict
import ../import_shadow/tensor
import ../import_shadow/print
import ../import_shadow/assert
import ../import_shadow/eval
import ../import_shadow/exec
import ../import_shadow/readLine
import ../import_shadow/type
import ../import_shadow/len
import ../import_shadow/range
import ../import_shadow/chr
import ../import_shadow/ord
import ../import_shadow/abs
import ../import_shadow/min
import ../import_shadow/max
import ../import_shadow/exit
import ../import_shadow/input
import ../import_shadow/feedInput
import ../import_shadow/setRawMode
import ../import_shadow/readRaw
import ../import_shadow/waitGroup
import ../import_shadow/println
import ../import_shadow/eprint
import ../import_shadow/repr
import ../import_shadow/isinstance
import ../import_shadow/hasattr
import ../import_shadow/getattr
import ../import_shadow/setattr
import ../import_shadow/delattr
import ../import_shadow/hash
import ../import_shadow/id
import ../import_shadow/hex
import ../import_shadow/oct
import ../import_shadow/bin
import ../import_shadow/sorted
import ../import_shadow/reversed
import ../import_shadow/enumerate
import ../import_shadow/zip
import ../import_shadow/map
import ../import_shadow/filter
import ../import_shadow/sum
import ../import_shadow/iter
import ../import_shadow/next
import ../import_shadow/callable
import ../import_shadow/dir
import ../import_shadow/vars
import ../import_shadow/open
import ../import_shadow/format
import ../import_shadow/any
import ../import_shadow/all
import ../import_shadow/filter as filtAlias

function Check(name, cond) {
  if cond {
    <: "  PASS: " + name + "
"
  } else {
    <: "  FAIL: " + name + "
"
    exitRef(1)
  }
}

<: "=== Import vs Intrinsic Module-Scope References ===
"
Check("bool module-scope probe", bool.Probe() == "ok:bool")
Check("int module-scope probe", int.Probe() == "ok:int")
Check("float module-scope probe", float.Probe() == "ok:float")
Check("str module-scope probe", str.Probe() == "ok:str")
Check("fstr module-scope probe", fstr.Probe() == "ok:fstr")
Check("bytes module-scope probe", bytes.Probe() == "ok:bytes")
Check("list module-scope probe", list.Probe() == "ok:list")
Check("set module-scope probe", set.Probe() == "ok:set")
Check("dict module-scope probe", dict.Probe() == "ok:dict")
Check("tensor module-scope probe", tensor.Probe() == "ok:tensor")
Check("print module-scope probe", print.Probe() == "ok:print")
Check("assert module-scope probe", assert.Probe() == "ok:assert")
Check("eval module-scope probe", eval.Probe() == "ok:eval")
Check("exec module-scope probe", exec.Probe() == "ok:exec")
Check("readLine module-scope probe", readLine.Probe() == "ok:readLine")
Check("type module-scope probe", type.Probe() == "ok:type")
Check("len module-scope probe", len.Probe() == "ok:len")
Check("range module-scope probe", range.Probe() == "ok:range")
Check("chr module-scope probe", chr.Probe() == "ok:chr")
Check("ord module-scope probe", ord.Probe() == "ok:ord")
Check("abs module-scope probe", abs.Probe() == "ok:abs")
Check("min module-scope probe", min.Probe() == "ok:min")
Check("max module-scope probe", max.Probe() == "ok:max")
Check("exit module-scope probe", exit.Probe() == "ok:exit")
Check("input module-scope probe", input.Probe() == "ok:input")
Check("feedInput module-scope probe", feedInput.Probe() == "ok:feedInput")
Check("setRawMode module-scope probe", setRawMode.Probe() == "ok:setRawMode")
Check("readRaw module-scope probe", readRaw.Probe() == "ok:readRaw")
Check("waitGroup module-scope probe", waitGroup.Probe() == "ok:waitGroup")
Check("println module-scope probe", println.Probe() == "ok:println")
Check("eprint module-scope probe", eprint.Probe() == "ok:eprint")
Check("repr module-scope probe", repr.Probe() == "ok:repr")
Check("isinstance module-scope probe", isinstance.Probe() == "ok:isinstance")
Check("hasattr module-scope probe", hasattr.Probe() == "ok:hasattr")
Check("getattr module-scope probe", getattr.Probe() == "ok:getattr")
Check("setattr module-scope probe", setattr.Probe() == "ok:setattr")
Check("delattr module-scope probe", delattr.Probe() == "ok:delattr")
Check("hash module-scope probe", hash.Probe() == "ok:hash")
Check("id module-scope probe", id.Probe() == "ok:id")
Check("hex module-scope probe", hex.Probe() == "ok:hex")
Check("oct module-scope probe", oct.Probe() == "ok:oct")
Check("bin module-scope probe", bin.Probe() == "ok:bin")
Check("sorted module-scope probe", sorted.Probe() == "ok:sorted")
Check("reversed module-scope probe", reversed.Probe() == "ok:reversed")
Check("enumerate module-scope probe", enumerate.Probe() == "ok:enumerate")
Check("zip module-scope probe", zip.Probe() == "ok:zip")
Check("map module-scope probe", map.Probe() == "ok:map")
Check("filter module-scope probe", filter.Probe() == "ok:filter")
Check("sum module-scope probe", sum.Probe() == "ok:sum")
Check("iter module-scope probe", iter.Probe() == "ok:iter")
Check("next module-scope probe", next.Probe() == "ok:next")
Check("callable module-scope probe", callable.Probe() == "ok:callable")
Check("dir module-scope probe", dir.Probe() == "ok:dir")
Check("vars module-scope probe", vars.Probe() == "ok:vars")
Check("open module-scope probe", open.Probe() == "ok:open")
Check("format module-scope probe", format.Probe() == "ok:format")
Check("any module-scope probe", any.Probe() == "ok:any")
Check("all module-scope probe", all.Probe() == "ok:all")
Check("filter alias probe", filtAlias.Probe() == "ok:filter")
v = void
Check("void stays keyword literal", v == void)

function FnScopeAndCoro() {
  # Function-scope references resolve through the global pool; this is the path
  # that used to emit LoadIntrin (breaking co input.Monitor() in lama).
  cbool = co bool.CoroProbe()
  Check("bool fn-scope coroutine", cbool.result == "co-ok:bool")
  cint = co int.CoroProbe()
  Check("int fn-scope coroutine", cint.result == "co-ok:int")
  cfloat = co float.CoroProbe()
  Check("float fn-scope coroutine", cfloat.result == "co-ok:float")
  cstr = co str.CoroProbe()
  Check("str fn-scope coroutine", cstr.result == "co-ok:str")
  cfstr = co fstr.CoroProbe()
  Check("fstr fn-scope coroutine", cfstr.result == "co-ok:fstr")
  cbytes = co bytes.CoroProbe()
  Check("bytes fn-scope coroutine", cbytes.result == "co-ok:bytes")
  clist = co list.CoroProbe()
  Check("list fn-scope coroutine", clist.result == "co-ok:list")
  cset = co set.CoroProbe()
  Check("set fn-scope coroutine", cset.result == "co-ok:set")
  cdict = co dict.CoroProbe()
  Check("dict fn-scope coroutine", cdict.result == "co-ok:dict")
  ctensor = co tensor.CoroProbe()
  Check("tensor fn-scope coroutine", ctensor.result == "co-ok:tensor")
  cprint = co print.CoroProbe()
  Check("print fn-scope coroutine", cprint.result == "co-ok:print")
  cassert = co assert.CoroProbe()
  Check("assert fn-scope coroutine", cassert.result == "co-ok:assert")
  ceval = co eval.CoroProbe()
  Check("eval fn-scope coroutine", ceval.result == "co-ok:eval")
  cexec = co exec.CoroProbe()
  Check("exec fn-scope coroutine", cexec.result == "co-ok:exec")
  creadLine = co readLine.CoroProbe()
  Check("readLine fn-scope coroutine", creadLine.result == "co-ok:readLine")
  ctype = co type.CoroProbe()
  Check("type fn-scope coroutine", ctype.result == "co-ok:type")
  clen = co len.CoroProbe()
  Check("len fn-scope coroutine", clen.result == "co-ok:len")
  crange = co range.CoroProbe()
  Check("range fn-scope coroutine", crange.result == "co-ok:range")
  cchr = co chr.CoroProbe()
  Check("chr fn-scope coroutine", cchr.result == "co-ok:chr")
  cord = co ord.CoroProbe()
  Check("ord fn-scope coroutine", cord.result == "co-ok:ord")
  cabs = co abs.CoroProbe()
  Check("abs fn-scope coroutine", cabs.result == "co-ok:abs")
  cmin = co min.CoroProbe()
  Check("min fn-scope coroutine", cmin.result == "co-ok:min")
  cmax = co max.CoroProbe()
  Check("max fn-scope coroutine", cmax.result == "co-ok:max")
  cexit = co exit.CoroProbe()
  Check("exit fn-scope coroutine", cexit.result == "co-ok:exit")
  cinput = co input.CoroProbe()
  Check("input fn-scope coroutine", cinput.result == "co-ok:input")
  cfeedInput = co feedInput.CoroProbe()
  Check("feedInput fn-scope coroutine", cfeedInput.result == "co-ok:feedInput")
  csetRawMode = co setRawMode.CoroProbe()
  Check("setRawMode fn-scope coroutine", csetRawMode.result == "co-ok:setRawMode")
  creadRaw = co readRaw.CoroProbe()
  Check("readRaw fn-scope coroutine", creadRaw.result == "co-ok:readRaw")
  cwaitGroup = co waitGroup.CoroProbe()
  Check("waitGroup fn-scope coroutine", cwaitGroup.result == "co-ok:waitGroup")
  cprintln = co println.CoroProbe()
  Check("println fn-scope coroutine", cprintln.result == "co-ok:println")
  ceprint = co eprint.CoroProbe()
  Check("eprint fn-scope coroutine", ceprint.result == "co-ok:eprint")
  crepr = co repr.CoroProbe()
  Check("repr fn-scope coroutine", crepr.result == "co-ok:repr")
  cisinstance = co isinstance.CoroProbe()
  Check("isinstance fn-scope coroutine", cisinstance.result == "co-ok:isinstance")
  chasattr = co hasattr.CoroProbe()
  Check("hasattr fn-scope coroutine", chasattr.result == "co-ok:hasattr")
  cgetattr = co getattr.CoroProbe()
  Check("getattr fn-scope coroutine", cgetattr.result == "co-ok:getattr")
  csetattr = co setattr.CoroProbe()
  Check("setattr fn-scope coroutine", csetattr.result == "co-ok:setattr")
  cdelattr = co delattr.CoroProbe()
  Check("delattr fn-scope coroutine", cdelattr.result == "co-ok:delattr")
  chash = co hash.CoroProbe()
  Check("hash fn-scope coroutine", chash.result == "co-ok:hash")
  cid = co id.CoroProbe()
  Check("id fn-scope coroutine", cid.result == "co-ok:id")
  chex = co hex.CoroProbe()
  Check("hex fn-scope coroutine", chex.result == "co-ok:hex")
  coct = co oct.CoroProbe()
  Check("oct fn-scope coroutine", coct.result == "co-ok:oct")
  cbin = co bin.CoroProbe()
  Check("bin fn-scope coroutine", cbin.result == "co-ok:bin")
  csorted = co sorted.CoroProbe()
  Check("sorted fn-scope coroutine", csorted.result == "co-ok:sorted")
  creversed = co reversed.CoroProbe()
  Check("reversed fn-scope coroutine", creversed.result == "co-ok:reversed")
  cenumerate = co enumerate.CoroProbe()
  Check("enumerate fn-scope coroutine", cenumerate.result == "co-ok:enumerate")
  czip = co zip.CoroProbe()
  Check("zip fn-scope coroutine", czip.result == "co-ok:zip")
  cmap = co map.CoroProbe()
  Check("map fn-scope coroutine", cmap.result == "co-ok:map")
  cfilter = co filter.CoroProbe()
  Check("filter fn-scope coroutine", cfilter.result == "co-ok:filter")
  csum = co sum.CoroProbe()
  Check("sum fn-scope coroutine", csum.result == "co-ok:sum")
  citer = co iter.CoroProbe()
  Check("iter fn-scope coroutine", citer.result == "co-ok:iter")
  cnext = co next.CoroProbe()
  Check("next fn-scope coroutine", cnext.result == "co-ok:next")
  ccallable = co callable.CoroProbe()
  Check("callable fn-scope coroutine", ccallable.result == "co-ok:callable")
  cdir = co dir.CoroProbe()
  Check("dir fn-scope coroutine", cdir.result == "co-ok:dir")
  cvars = co vars.CoroProbe()
  Check("vars fn-scope coroutine", cvars.result == "co-ok:vars")
  copen = co open.CoroProbe()
  Check("open fn-scope coroutine", copen.result == "co-ok:open")
  cformat = co format.CoroProbe()
  Check("format fn-scope coroutine", cformat.result == "co-ok:format")
  cany = co any.CoroProbe()
  Check("any fn-scope coroutine", cany.result == "co-ok:any")
  call = co all.CoroProbe()
  Check("all fn-scope coroutine", call.result == "co-ok:all")
}

FnScopeAndCoro()

<: "
=== All Import/Intrinsic Shadow Tests Passed ===
"

