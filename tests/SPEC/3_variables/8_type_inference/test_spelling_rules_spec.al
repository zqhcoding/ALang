#!al
# SPEC 3.3.5 + SPEC 3.8 (stage-4 rulings D/E): spelling rules for annotation
# type names.
# - 'string' is a legal alias of 'str' on the variable AND return paths
# - capitalized variants are compile errors -> RED-guarded by
#   tests/type_annot/test_capitalized_{var,ret}_annot.al,
#   not duplicated here
# - unknown names / class names are compile errors -> RED-guarded by
#   tests/type_annot/test_unknown_type_name.al + test_class_type_annot.al
#  
# - dict[K,V] validation is declared in SPEC 3.7 (target state) -> tracked
#   by tests/type_annot/test_dict_param_validation.al

x : string = "alias"
assert(x == "alias")

function Ret() : string {
  return "ret"
}
assert(Ret() == "ret")

<: "spelling rules PASS"
