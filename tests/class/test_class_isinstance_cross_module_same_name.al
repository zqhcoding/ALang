#!al
# Guard: isinstance() with a class object answers by the identity of the
# class, not by its name. Two modules may each define a class of the same
# name; an instance of one module's class is not an instance of the other
# module's class, whether the queried class is given as the class object or
# as the type descriptor of an instance of it.
import isinstance_same_name_lib_a
import isinstance_same_name_lib_b

a = isinstance_same_name_lib_a.Shape()
b = isinstance_same_name_lib_b.Shape()
assert(isinstance(a, isinstance_same_name_lib_a.Shape), "an instance matches its own class")
assert(isinstance(b, isinstance_same_name_lib_b.Shape), "an instance matches its own class")
assert(!isinstance(a, isinstance_same_name_lib_b.Shape),
       "an instance of the first module's Shape is not an instance of the second module's Shape")
assert(!isinstance(b, isinstance_same_name_lib_a.Shape),
       "an instance of the second module's Shape is not an instance of the first module's Shape")
assert(!isinstance(a, type(b)), "the type descriptor form answers by class identity as well")
assert(!isinstance(b, type(a)), "the type descriptor form answers by class identity as well")
println("PASS: isinstance distinguishes same-named classes of different modules")
