#include "jit/ir.h"

namespace lang {
namespace jit {

const char *IrNode::OpcodeName() const {
  switch (opcode) {
    case IR_NOP:
      return "NOP";
    case IR_LOAD_CONST_INT:
      return "LOAD_CONST_INT";
    case IR_LOAD_CONST_FLOAT:
      return "LOAD_CONST_FLOAT";
    case IR_LOAD_CONST_VOID:
      return "LOAD_CONST_VOID";
    case IR_LOAD_LOCAL:
      return "LOAD_LOCAL";
    case IR_STORE_LOCAL:
      return "STORE_LOCAL";
    case IR_ADD_INT:
      return "ADD_INT";
    case IR_SUB_INT:
      return "SUB_INT";
    case IR_MUL_INT:
      return "MUL_INT";
    case IR_DIV_INT:
      return "DIV_INT";
    case IR_MOD_INT:
      return "MOD_INT";
    case IR_ADD_FLOAT:
      return "ADD_FLOAT";
    case IR_SUB_FLOAT:
      return "SUB_FLOAT";
    case IR_MUL_FLOAT:
      return "MUL_FLOAT";
    case IR_DIV_FLOAT:
      return "DIV_FLOAT";
    case IR_MOD_FLOAT:
      return "MOD_FLOAT";
    case IR_INT_TO_FLOAT:
      return "INT_TO_FLOAT";
    case IR_FLOAT_TO_INT:
      return "FLOAT_TO_INT";
    case IR_NEG_INT:
      return "NEG_INT";
    case IR_NEG_FLOAT:
      return "NEG_FLOAT";
    case IR_CMP_LT_INT:
      return "CMP_LT_INT";
    case IR_CMP_LE_INT:
      return "CMP_LE_INT";
    case IR_CMP_EQ_INT:
      return "CMP_EQ_INT";
    case IR_CMP_NE_INT:
      return "CMP_NE_INT";
    case IR_CMP_GT_INT:
      return "CMP_GT_INT";
    case IR_CMP_GE_INT:
      return "CMP_GE_INT";
    case IR_CMP_LT_FLOAT:
      return "CMP_LT_FLOAT";
    case IR_CMP_LE_FLOAT:
      return "CMP_LE_FLOAT";
    case IR_CMP_EQ_FLOAT:
      return "CMP_EQ_FLOAT";
    case IR_CMP_NE_FLOAT:
      return "CMP_NE_FLOAT";
    case IR_CMP_GT_FLOAT:
      return "CMP_GT_FLOAT";
    case IR_CMP_GE_FLOAT:
      return "CMP_GE_FLOAT";
    case IR_GUARD_TYPE:
      return "GUARD_TYPE";
    case IR_GUARD_CMP:
      return "GUARD_CMP";
    case IR_GUARD_NO_OVERFLOW:
      return "GUARD_NO_OVERFLOW";
    case IR_JUMP:
      return "JUMP";
    case IR_SIDE_EXIT:
      return "SIDE_EXIT";
    case IR_CALL_RUNTIME:
      return "CALL_RUNTIME";
    case IR_LOAD_SUBSCRIPT_INT:
      return "LOAD_SUBSCRIPT_INT";
    case IR_LOAD_SUBSCRIPT_INTMODE:
      return "LOAD_SUBSCRIPT_INTMODE";
    case IR_LOAD_SUBSCRIPT_FLOAT:
      return "LOAD_SUBSCRIPT_FLOAT";
    case IR_LOAD_SUBSCRIPT_STRING:
      return "LOAD_SUBSCRIPT_STRING";
    case IR_LOAD_SUBSCRIPT_DICT:
      return "LOAD_SUBSCRIPT_DICT";
    case IR_STORE_SUBSCRIPT_DICT:
      return "STORE_SUBSCRIPT_DICT";
    case IR_LOAD_CONST_PTR:
      return "LOAD_CONST_PTR";
    case IR_CALL_METHOD_RUNTIME:
      return "CALL_METHOD_RUNTIME";
    case IR_LOAD_GLOBAL:
      return "LOAD_GLOBAL";
    case IR_NEW_OBJECT:
      return "NEW_OBJECT";
    case IR_OPCODE_END:
      return "OPCODE_END";
    default:
      return "UNKNOWN";
  }
}

const char *IrNode::TypeName() const {
  switch (resultType) {
    case IR_VOID:
      return "void";
    case IR_INT:
      return "int";
    case IR_FLOAT:
      return "float";
    case IR_PTR:
      return "ptr";
    case IR_STRING_SLOT:
      return "string_slot";
    case IR_BOOL:
      return "bool";
    default:
      return "unknown";
  }
}

}  // namespace jit
}  // namespace lang
