#!al
# + spelling rules for annotation (rulings D/E):
# type names.
# - 'string' is a legal alias of 'str' on the variable AND return paths
# - capitalized variants are compile errors -> RED-guarded by
#   tests/type_annot/test_capitalized_{var,ret}_annot.al,
#   not duplicated here
# - unknown names / class names are compile errors -> RED-guarded by
#   tests/type_annot/test_unknown_type_name.al + test_class_type_annot.al
#  
# - dict[K,V] validation is is a target-state declaration -> tracked
#   by tests/type_annot/test_dict_param_validation.al

x : string = "alias"
assert(x == "alias")

function Ret() : string {
  return "ret"
}
assert(Ret() == "ret")

<: "spelling rules PASS"
