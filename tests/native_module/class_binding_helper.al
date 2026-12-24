#!al
# Class declarations of the native-binding guard. The module level binds the
# native methods and the native constructor of the probe module to Point;
# a class is bound once, so the binding lives here and every test imports
# this module instead of binding again.

import api_probe_mod

class Point {
  x = 0
  y = 0
}

methodStatus = api_probe_mod.bindPointMethods(Point)
assert(methodStatus == 0, %"binding the native methods of Point, status: {methodStatus}")
constructorStatus = api_probe_mod.bindPointConstructor(Point)
assert(constructorStatus == 0, %"binding the native constructor of Point, status: {constructorStatus}")
