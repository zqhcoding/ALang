/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "compiler/compiler.h"

#include "common/common.h"
#include "ops/ops_name.h"

#define TO_STR(s) #s
#define INSTRUCTION(I) TO_STR(I),
const char *_insts[]{// Inst strings.
#include "compiler/instruction.list"
                     "End"};
#undef INSTRUCTION

namespace lang {
namespace compiler {
const char *ToStr(CodeType type) {
  switch (type) {
    case CodeBlock: {
      return "block";
    }
    case CodeFunction: {
      return "function";
    }
    case CodeGraph: {
      return "graph";
    }
    case CodeClass: {
      return "class";
    }
    case CodeModule: {
      return "module";
    }
    default:
      return "<unknown>";
  }
}

const char *GetInstStr(Inst inst) {
  if (inst >= Inst_End) {
    LOG_ERROR << "inst is abnormal, " << inst << ", " << Inst_End;
  }
  return _insts[inst];
}

Compiler::Compiler(const std::string &filename, bool singleFunctionMode, bool forceGraphMode, bool importModule)
    : filename_{filename},
      selfManagedParser_{true},
      singleFunctionMode_{singleFunctionMode},
      forceGraphMode_{forceGraphMode},
      walker_{new CompilerNodeVisitor(this)},
      moduleLoader_{new ModuleLoader()} {
  parser_ = new Parser(filename, importModule);  // Pass importModule flag to Parser
  Init();
}

Compiler::Compiler(Parser *parser, bool singleFunctionMode, bool forceGraphMode, bool importModule)
    : parser_{parser},
      filename_{parser_->filename()},
      selfManagedParser_{false},
      singleFunctionMode_{singleFunctionMode},
      forceGraphMode_{forceGraphMode},
      walker_{new CompilerNodeVisitor(this)},
      moduleLoader_{new ModuleLoader()} {
  parser_->SetSkipPoolClear(importModule);  // Set skip pool clear flag
  Init();
}

Compiler::~Compiler() {
  if (selfManagedParser_) {
    delete parser_;
  }
  delete walker_;
  delete moduleLoader_;
  LOG_OUT << "Call ~Compiler";
}

void Compiler::Compile() {
  StmtPtr module = parser_->ParseCode();
  if (walker_ == nullptr) {
    LOG_ERROR << "AST walker should not be null.";
    exit(EXIT_FAILURE);
  }
  walker_->Visit(module);
}

bool Compiler::CompileModule(StmtConstPtr stmt) {
  LOG_OUT << ToString(stmt);
  return false;
}

bool Compiler::CompileExpr(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  CHECK_IF_NULL(stmt->stmt.Expr.value);
  LOG_OUT << ToString(stmt) << "/" << ToString(stmt->stmt.Expr.value);
  CallExprHandler(stmt->stmt.Expr.value);
  const auto lineno = stmt->lineStart;
  InstCall pop = {.inst = Inst_PopTop, .offset = 0, .lineno = lineno};
  AddInstruction(pop);
  return true;
}

bool Compiler::CompileAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Assign) {
    return false;
  }
  // Handle target.
  const auto &target = stmt->stmt.Assign.target;
  const auto lineno = target->lineStart;

  // Handle value first (push to stack)
  CallExprHandler(stmt->stmt.Assign.value);

  // Handle target based on type
  if (target->type == ExprType_Name) {
    // Regular variable assignment: name = value
    const auto &targetName = *target->expr.Name.identifier;
    const auto index = FindSymbolIndex(targetName);
    InstCall call = {.inst = Inst_StoreLocal,
                     .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : index),
                     .lineno = lineno};
    if (index == -1) {  // Not used before.
      symbolPool(CurrentCodeIndex()).emplace_back(targetName);
    }
    LOG_OUT << "name: " << targetName << ", index: " << call.offset;
    AddInstruction(call);
    return true;
  } else if (target->type == ExprType_Subscript) {
    // Subscript assignment: arr[index] = value
    // Stack order for InstStoreSubscript: [value, array, index] with index on top
    const auto &entity = target->expr.Subscript.entity;
    const auto &index = target->expr.Subscript.index;

    // Value is already on stack
    // Push array object
    CallExprHandler(entity);
    // Push index
    CallExprHandler(index);
    // Store subscript
    InstCall storeSubscript = {.inst = Inst_StoreSubscript, .offset = 0, .lineno = lineno};
    AddInstruction(storeSubscript);
    LOG_OUT << "Store subscript: arr[index] = value";
    return true;
  } else if (target->type == ExprType_Attribute) {
    // Attribute assignment: obj.attr = value or this.attr = value
    // Stack order for InstStoreAttr: [value, object] with object on top
    const auto &entity = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;

    if (entity->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;
      // Value is already on stack from CallExprHandler(stmt->stmt.Assign.value) above
      // Stack: [..., value]
      // Load object (either 'this' or any other named object)
      ssize_t entityIndex = FindSymbolIndex(entityName);
      if (entityIndex == -1) {
        CompileMessage(parser_->filename(), lineno, target->columnStart,
                       "error: '" + entityName + "' not defined");
        exit(EXIT_FAILURE);
      }
      InstCall loadEntity = {.inst = Inst_LoadLocal, .offset = entityIndex, .lineno = lineno};
      AddInstruction(loadEntity);
      // Now stack: [..., value, object]

      // Store attribute
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
        symbolPool(CurrentCodeIndex()).emplace_back(attrName);
        InstCall storeAttr = {.inst = Inst_StoreAttr, .offset = attrIndex, .lineno = lineno};
        AddInstruction(storeAttr);
        LOG_OUT << "Store " << entityName << "." << attrName;
        return true;
      }
    } else {
      // Entity is not a simple Name - could be attribute chain, subscript result, etc.
      // Handle nested attribute like obj.attr1.attr2 = value
      // Value is already on stack
      CallExprHandler(entity);  // Load the object
      // Stack: [..., value, object]
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
        symbolPool(CurrentCodeIndex()).emplace_back(attrName);
        InstCall storeAttr = {.inst = Inst_StoreAttr, .offset = attrIndex, .lineno = lineno};
        AddInstruction(storeAttr);
        LOG_OUT << "Store nested attribute: " << attrName;
        return true;
      }
    }
  }

  LOG_ERROR << "Not a Name, Attribute or Subscript, but " << ToString(target);
  exit(EXIT_FAILURE);
}

bool Compiler::CompileAugAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_AugAssign) {
    return false;
  }

  const auto &target = stmt->stmt.AugAssign.target;
  const auto op = stmt->stmt.AugAssign.op;
  const auto &value = stmt->stmt.AugAssign.value;
  const auto lineno = stmt->lineStart;

  // Load current value of target
  CallExprHandler(target);

  // Load RHS value
  CallExprHandler(value);

  // Apply binary operation
  switch (op) {
    case OpId_Add: {
      InstCall call = {.inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    case OpId_Sub: {
      InstCall call = {.inst = Inst_BinarySub, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    case OpId_Mul: {
      InstCall call = {.inst = Inst_BinaryMul, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    case OpId_Div: {
      InstCall call = {.inst = Inst_BinaryDiv, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    case OpId_Mod: {
      InstCall call = {.inst = Inst_BinaryMod, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    default: {
      LOG_ERROR << "Unsupported augmented assignment operator: " << op;
      return false;
    }
  }

  // Store result back to target
  if (target->type == ExprType_Name) {
    // Simple variable: StoreLocal or StoreGlobal
    const auto &name = *target->expr.Name.identifier;
    auto index = FindSymbolIndex(name);
    if (index == -1) {
      index = FindGlobalSymbolIndex(name);
      if (index == -1) {
        index = symbolPool(0).size();
        symbolPool(0).emplace_back(name);
      }
      InstCall storeGlobal = {.inst = Inst_StoreGlobal, .offset = index, .lineno = lineno};
      AddInstruction(storeGlobal);
    } else {
      InstCall storeLocal = {.inst = Inst_StoreLocal, .offset = index, .lineno = lineno};
      AddInstruction(storeLocal);
    }
  } else if (target->type == ExprType_Attribute) {
    // Attribute: StoreAttr (need object on stack)
    const auto &obj = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;
    // Object should be loaded again for StoreAttr
    CallExprHandler(obj);
    if (attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
      symbolPool(CurrentCodeIndex()).emplace_back(attrName);
      InstCall storeAttr = {.inst = Inst_StoreAttr, .offset = attrIndex, .lineno = lineno};
      AddInstruction(storeAttr);
    } else {
      LOG_ERROR << "Attribute name must be a Name expression";
      return false;
    }
  }

  return true;
}

bool Compiler::CompileReturn(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Return) {
    return false;
  }
  // Handle return value.
  const auto &returnVal = stmt->stmt.Return.value;
  if (returnVal != nullptr) {
    CallExprHandler(returnVal);
  }
  // Make return.
  const auto lineno = stmt->lineStart;
  InstCall ret = {.inst = Inst_ReturnVal,
                  .offset = (returnVal != nullptr ? 0 : -1),  // offset is 0, means return value.
                                                              // offset is not 0, means return void.
                  .lineno = lineno};
  AddInstruction(ret);
  return true;
}

bool Compiler::CompileGraph(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Graph) {
    return false;
  }
  const auto &graphStmt = stmt->stmt.Graph;
  // Graph name.
  ExprConstPtr name = graphStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto graphName = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;
  // Insert graph name into the symbol table.
  auto graphSymIndex = FindGlobalSymbolIndex(graphName);
  if (graphSymIndex == -1) {  // Not used before.
    graphSymIndex = symbolPool(0).size();
    symbolPool(0).emplace_back(graphName);
  }
  LOG_OUT << "graph name: " << graphName << ", index: " << graphSymIndex;

  InstCall defineGraph = {.inst = Inst_DefineGraph, .offset = static_cast<ssize_t>(codes().size()), .lineno = lineno};
  AddInstruction(defineGraph);
  Code code{.type = CodeGraph, .name = graphName};
  // Push the graph.
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
  Code *graphCode = &codes_.back();
  // Graph parameters.
  LOG_OUT << "graph args len: " << graphStmt.argsLen;
  for (size_t i = 0; i < graphStmt.argsLen; ++i) {
    const auto &argStmt = graphStmt.args[i];
    LOG_OUT << "graph args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_OUT << "param: " << argName;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_OUT << "default param: " << argName << ": " << defaultParam;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
    } else {
      CompileMessage(parser_->filename(), lineno, name->columnStart, "error: invalid graph parameters.");
      exit(EXIT_FAILURE);
    }
    // Add graph arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_OUT << "arg name: " << argName << ", offset: " << graphCode->symbols.size();
      index = symbolPool(CurrentCodeIndex()).size();
      symbolPool(CurrentCodeIndex()).emplace_back(argName);
    } else {
      CompileMessage(
        parser_->filename(), lineno, name->columnStart,
        "error: invalid graph parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
      exit(EXIT_FAILURE);
    }
    graphCode->argIndexes.emplace_back(index);
  }

  // Graph body.
  LOG_OUT << "graph body len: " << graphStmt.len;
  for (size_t i = 0; i < graphStmt.len; ++i) {
    const auto &stmt = graphStmt.body[i];
    CallStmtHandler(stmt);
    LOG_OUT << "graph body[" << i << "]: " << ToString(stmt);
  }
  // Make extra return if no explicit return.
  if (lastInst_.inst != Inst_ReturnVal) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno};
    AddInstruction(ret);
  }
  codeStack_.pop();

  // Store the graph with name.
  InstCall storeGraph = {.inst = Inst_StoreGlobal, .offset = graphSymIndex, .lineno = lineno};
  AddInstruction(storeGraph);
  return true;
}

void Compiler::CompileJitCallFunction(const std::string &funcName, ssize_t funcSymIndex, int lineno) {
  InstCall loadFunc = {.inst = Inst_LoadGlobal, .offset = funcSymIndex, .lineno = lineno};
  LOG_OUT << "function name: " << funcName << ", index: " << loadFunc.offset;
  AddInstruction(loadFunc);

  // Add JIT arguments here.
  const auto argsLen = 0;
  InstCall call = {.inst = Inst_DoCall,
                   .offset = static_cast<ssize_t>(argsLen),  // Set arguments size as offset.
                   .lineno = lineno};
  AddInstruction(call);
}

bool Compiler::CompileFunction(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Function) {
    return false;
  }
  const auto &funcStmt = stmt->stmt.Function;
  // Function name.
  ExprConstPtr name = funcStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto funcName = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;
  ssize_t funcSymIndex = -1;
  if (!singleFunctionMode_) {
    // Insert function name into the symbol table.
    funcSymIndex = FindGlobalSymbolIndex(funcName);
    if (funcSymIndex == -1) {  // Not used before.
      funcSymIndex = symbolPool(0).size();
      symbolPool(0).emplace_back(funcName);
    }
    LOG_OUT << "funcName: " << funcName << ", index: " << funcSymIndex;

    InstCall defineFunc = {.inst = Inst_DefineFunc, .offset = static_cast<ssize_t>(codes().size()), .lineno = lineno};
    AddInstruction(defineFunc);

    Code code{.type = CodeFunction, .name = funcName};
    // Push the function.
    codeStack_.emplace(codes_.size());
    codes_.emplace_back(std::move(code));
  }

  Code *funcCode = &codes_.back();
  if (singleFunctionMode_) {
    funcCode->name.append(funcName);
  }
  // Function parameters.
  LOG_OUT << "func args len: " << funcStmt.argsLen;
  for (size_t i = 0; i < funcStmt.argsLen; ++i) {
    const auto &argStmt = funcStmt.args[i];
    LOG_OUT << "func args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_OUT << "param: " << argName;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(Constant());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_OUT << "default param: " << argName << ": " << defaultParam;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(Constant());
    } else {
      CompileMessage(parser_->filename(), lineno, name->columnStart, "error: invalid function parameters.");
      exit(EXIT_FAILURE);
    }
    // Add function arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_OUT << "arg name: " << argName << ", offset: " << funcCode->symbols.size();
      index = symbolPool(CurrentCodeIndex()).size();
      symbolPool(CurrentCodeIndex()).emplace_back(argName);
    } else {
      CompileMessage(
        parser_->filename(), lineno, name->columnStart,
        "error: invalid function parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
      exit(EXIT_FAILURE);
    }
    funcCode->argIndexes.emplace_back(index);
  }

  // Function body.
  LOG_OUT << "func body len: " << funcStmt.len;
  for (size_t i = 0; i < funcStmt.len; ++i) {
    const auto &stmt = funcStmt.body[i];
    CallStmtHandler(stmt);
    LOG_OUT << "func body[" << i << "]: " << ToString(stmt);
  }
  // Make extra return if no explicit return.
  if (lastInst_.inst != Inst_ReturnVal) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno};
    AddInstruction(ret);
  }

  if (!singleFunctionMode_) {
    codeStack_.pop();
    // Store the function with name.
    InstCall storeFunc = {.inst = Inst_StoreGlobal, .offset = funcSymIndex, .lineno = lineno};
    AddInstruction(storeFunc);
  }
  return true;
}

bool Compiler::CompileClass(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Class) {
    return false;
  }
  const auto &classStmt = stmt->stmt.Class;

  // Class name
  ExprConstPtr name = classStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto className = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;

  // Insert class name into the global symbol table
  ssize_t classSymIndex = FindGlobalSymbolIndex(className);
  if (classSymIndex == -1) {
    classSymIndex = symbolPool(0).size();
    symbolPool(0).emplace_back(className);
  }
  declaredClasses_.insert(className);  // Track class definition
  LOG_OUT << "className: " << className << ", index: " << classSymIndex;

  // Create class code entry (stores method definitions)
  InstCall defineClass = {.inst = Inst_DefineClass, .offset = static_cast<ssize_t>(codes().size()), .lineno = lineno};
  AddInstruction(defineClass);

  // Immediately store the class slot before processing methods
  // (methods' DefineFunc would push SlotFunction onto stack and overwrite the class slot)
  InstCall storeClassEarly = {.inst = Inst_StoreGlobal, .offset = classSymIndex, .lineno = lineno};
  AddInstruction(storeClassEarly);

  Code classCode{.type = CodeClass, .name = className};
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(classCode));

  // Process class body - methods and attributes
  LOG_OUT << "class body len: " << classStmt.len;

  // Collect class attributes (assignment statements like x = 0)
  std::vector<std::pair<std::string, ExprConstPtr>> classAttrs;

  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child == nullptr) {
      continue;
    }
    LOG_OUT << "class body[" << i << "]: " << ToString(child);

    // Attributes are Assignment statements (x = 0)
    // Class attributes: collect into symbols and constants, no execution instructions
    if (child->type == StmtType_Assign) {
      const auto &assignStmt = child->stmt.Assign;
      if (assignStmt.target->type == ExprType_Name) {
        const auto &attrName = *assignStmt.target->expr.Name.identifier;

        // Add attribute name to symbols (analogous to function parameter names)
        symbolPool(CurrentCodeIndex()).emplace_back(attrName);

        // If has default value, record to constants (analogous to function parameter defaults)
        if (assignStmt.value != nullptr) {
          classAttrs.emplace_back(attrName, assignStmt.value);
          LOG_OUT << "Class attribute: " << attrName << " with default value";
        } else {
          // Attribute without default value
          classAttrs.emplace_back(attrName, nullptr);
          LOG_OUT << "Class attribute: " << attrName << " (no default)";
        }
      }
    }

    // Methods are Function statements inside class
    if (child->type == StmtType_Function) {
      const auto &methodStmt = child->stmt.Function;
      ExprConstPtr methodName = methodStmt.name;
      if (methodName != nullptr && methodName->type == ExprType_Name) {
        const auto mName = *methodName->expr.Name.identifier;

        // Create method code entry
        InstCall defineMethod = {.inst = Inst_DefineFunc, .offset = static_cast<ssize_t>(codes().size()), .lineno = methodName->lineStart};
        AddInstruction(defineMethod);

        Code methodCode{.type = CodeFunction, .name = className + "::" + mName};
        codeStack_.emplace(codes_.size());
        codes_.emplace_back(std::move(methodCode));

        Code *mCode = &codes_.back();

        // Add 'this' as first parameter
        mCode->argNames.emplace_back("this");
        mCode->argDefaults.emplace_back(Constant());
        ssize_t thisIndex = symbolPool(CurrentCodeIndex()).size();
        symbolPool(CurrentCodeIndex()).emplace_back("this");
        mCode->argIndexes.emplace_back(thisIndex);

        // Process method parameters
        LOG_OUT << "method args len: " << methodStmt.argsLen;
        for (size_t j = 0; j < methodStmt.argsLen; ++j) {
          const auto &argStmt = methodStmt.args[j];
          std::string argName;
          if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
            argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
          } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name) {
            argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
          }
          if (!argName.empty()) {
            mCode->argNames.emplace_back(argName);
            mCode->argDefaults.emplace_back(Constant());
            ssize_t argIndex = symbolPool(CurrentCodeIndex()).size();
            symbolPool(CurrentCodeIndex()).emplace_back(argName);
            mCode->argIndexes.emplace_back(argIndex);
          }
        }

        // Process method body
        for (size_t j = 0; j < methodStmt.len; ++j) {
          CallStmtHandler(methodStmt.body[j]);
        }

        // Constructors should return 'this' object
        if (mName == className) {
          // Load 'this' and return it
          InstCall loadThis = {.inst = Inst_LoadLocal, .offset = thisIndex, .lineno = methodName->lineStart};
          AddInstruction(loadThis);
          InstCall retThis = {.inst = Inst_ReturnVal, .offset = 0, .lineno = methodName->lineStart};
          AddInstruction(retThis);
        } else {
          // Add implicit return void if needed
          if (lastInst_.inst != Inst_ReturnVal) {
            InstCall ret = {.inst = Inst_ReturnVal, .offset = -1, .lineno = methodName->lineStart};
            AddInstruction(ret);
          }
        }

        codeStack_.pop();
      }
    } else {
      // Handle other statements (like attribute assignments)
      CallStmtHandler(child);
    }
  }

  codeStack_.pop();

  // No constructor function - class bytecode is pure metadata
  // initializer directly binds attributes via NewObject, no constructor needed

  // Save classAttrs info for initializer compilation
  ClassInfo info;
  for (const auto &attr : classAttrs) {
    info.attrNames.emplace_back(attr.first);
    info.attrDefaults.emplace_back(attr.second);
  }
  classInfos_[className] = info;

  LOG_OUT << "Class " << className << " compiled: " << classAttrs.size() << " attributes, no constructor";

  return true;
}

bool Compiler::CompileBlock(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Block) {
    return false;
  }

#if 0
  // Push the block code.
  auto codeIndex = codes_.size();
  Code code{.type = CodeBlock, .name = "block{#" + std::to_string(codeIndex) + "}"};
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
#endif

  // Block body.
  const auto &blockStmt = stmt->stmt.Block;
  LOG_OUT << "block body len: " << blockStmt.len;
  for (size_t i = 0; i < blockStmt.len; ++i) {
    const auto &stmt = blockStmt.body[i];
    CallStmtHandler(stmt);
    LOG_OUT << "block body[" << i << "]: " << ToString(stmt);
  }

#if 0
  // Make extra return if no explicit return.
  if (lastInst_.inst != Inst_ReturnVal) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1, // offset is not 0, means return void.
                    .lineno = stmt->lineStart};
    AddInstruction(ret);
  }

  codeStack_.pop();
  InstCall enterBlock = {.inst = Inst_EnterBlock,
                         .offset = static_cast<ssize_t>(codeIndex),
                         .lineno = lineno};
  AddInstruction(enterBlock);
#endif

  return true;
}

bool Compiler::CompileIf(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_If) {
    return false;
  }
  // Handle if condition.
  const auto &cond = stmt->stmt.If.condition;
  CallExprHandler(cond);

  // Create a jump-false branch instruction.
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,  // Set as else branch offset later.
                            .lineno = cond->lineStart};
  AddInstruction(jumpFalseInst);
  const auto pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

  // Handle if body.
  const auto ifLen = stmt->stmt.If.ifLen;
  const auto &ifBody = stmt->stmt.If.ifBody;
  for (size_t i = 0; i < ifLen; ++i) {
    CallStmtHandler(ifBody[i]);
  }
  // Add jump instruction for true branch, skip false branch instructions.
  const auto elseLen = stmt->stmt.If.elseLen;
  bool hasLastStmtRetInIfBody = (ifLen != 0 && ifBody[ifLen - 1]->type == StmtType_Return);
  size_t pendingJumpIndex;
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    InstCall jumpInst = {.inst = Inst_Jump,
                         .offset = 0,  // Set as if ending offset later.
                         .lineno = cond->lineStart};
    AddInstruction(jumpInst);
    pendingJumpIndex = CurrentCode().insts.size() - 1;
  }
  // Set else offset to jump-false instruction offset.
  CurrentCode().insts[pendingJumpFalseIndex].offset = CurrentCode().insts.size();

  // Handle else body.
  const auto &elseBody = stmt->stmt.If.elseBody;
  for (size_t i = 0; i < elseLen; ++i) {
    CallStmtHandler(elseBody[i]);
  }

  // Set if ending offset to jump instruction offset.
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    CurrentCode().insts[pendingJumpIndex].offset = CurrentCode().insts.size();
  }
  return true;
}

bool Compiler::CompileWhile(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_While) {
    return false;
  }

  // Push empty vectors for break/continue tracking
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());

  // Handle while condition.
  const auto condIndex = CurrentCode().insts.size();
  const auto &cond = stmt->stmt.While.condition;
  CallExprHandler(cond);

  // Create a jump-false branch instruction.
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,  // Set as the offset after jump-back instruction later.
                            .lineno = cond->lineStart};
  AddInstruction(jumpFalseInst);
  const auto pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

  // Handle while body.
  const auto len = stmt->stmt.While.len;
  const auto &body = stmt->stmt.While.body;
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }

  // Just jump back to while start position.
  InstCall jumpInst = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(condIndex),  // Set offset as while beginning.
                       .lineno = cond->lineStart};
  AddInstruction(jumpInst);

  // Set jump-false offset just after jump-back instruction.
  CurrentCode().insts[pendingJumpFalseIndex].offset = CurrentCode().insts.size();

  // Patch all break jumps to exit the loop
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = CurrentCode().insts.size();
  }

  // Patch all continue jumps to jump to condition check
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = condIndex;
  }

  // Pop break/continue tracking vectors
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();

  return true;
}

bool Compiler::CompileFor(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_For) {
    return false;
  }

  const auto &element = stmt->stmt.For.element;  // Loop variable (e.g., "i")
  const auto &iterator = stmt->stmt.For.iterator;  // Array or range
  const auto len = stmt->stmt.For.len;
  const auto &body = stmt->stmt.For.body;

  // Get element name
  if (element->type != ExprType_Name) {
    CompileMessage(parser_->filename(), stmt->lineStart, stmt->columnStart, "error: for loop element must be a variable name");
    exit(EXIT_FAILURE);
  }
  const auto &elemName = *element->expr.Name.identifier;
  const auto lineno = element->lineStart;

  // Add element variable to local symbol pool
  ssize_t elemIndex = FindSymbolIndex(elemName);
  if (elemIndex == -1) {
    elemIndex = symbolPool(CurrentCodeIndex()).size();
    symbolPool(CurrentCodeIndex()).emplace_back(elemName);
  }

  // Initialize counter index: i = 0
  InstCall loadZero = {.inst = Inst_LoadConst, .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()), .lineno = lineno};
  Constant zeroConst;
  zeroConst.type = ConstType_int;
  zeroConst.value.str = "0";
  constantPool(CurrentCodeIndex()).emplace_back(zeroConst);
  AddInstruction(loadZero);

  // Store counter as hidden variable "__for_idx_<elemName>"
  std::string idxVarName = "__for_idx_" + elemName;
  ssize_t idxIndex = FindSymbolIndex(idxVarName);
  if (idxIndex == -1) {
    idxIndex = symbolPool(CurrentCodeIndex()).size();
    symbolPool(CurrentCodeIndex()).emplace_back(idxVarName);
  }
  InstCall storeIdx = {.inst = Inst_StoreLocal, .offset = idxIndex, .lineno = lineno};
  AddInstruction(storeIdx);

  // Loop start position
  const auto loopStartIndex = CurrentCode().insts.size();

  // Check if index < array length
  // Load index
  InstCall loadIdx = {.inst = Inst_LoadLocal, .offset = idxIndex, .lineno = lineno};
  AddInstruction(loadIdx);

  // Load array
  CallExprHandler(iterator);

  // Get array length (stored as "len" attribute)
  // Add "len" to symbol pool for LoadAttr offset
  ssize_t lenSymIndex = FindSymbolIndex("len");
  if (lenSymIndex == -1) {
    lenSymIndex = symbolPool(CurrentCodeIndex()).size();
    symbolPool(CurrentCodeIndex()).emplace_back("len");
  }

  // Load attribute: array.len (array is on top of stack, attr name from symbol pool)
  InstCall loadAttr = {.inst = Inst_LoadAttr, .offset = lenSymIndex, .lineno = lineno};
  AddInstruction(loadAttr);

  // Compare: index < len (use OpId_LessThan directly, not symbol pool index)
  InstCall compare = {.inst = Inst_Compare, .offset = OpId_LessThan, .lineno = lineno};
  AddInstruction(compare);

  // Jump false if index >= len (exit loop)
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse, .offset = 0, .lineno = lineno};
  AddInstruction(jumpFalseInst);
  const auto pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

  // Load array element: array[index]
  CallExprHandler(iterator);  // Load array
  InstCall loadIdx2 = {.inst = Inst_LoadLocal, .offset = idxIndex, .lineno = lineno};
  AddInstruction(loadIdx2);  // Load index
  InstCall loadSubscript = {.inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno};
  AddInstruction(loadSubscript);

  // Store element in loop variable
  InstCall storeElem = {.inst = Inst_StoreLocal, .offset = elemIndex, .lineno = lineno};
  AddInstruction(storeElem);

  // Push empty vectors for break/continue tracking
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());

  // Execute body
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }

  // Increment index: idx = idx + 1 (this is where continue jumps to)
  const auto incrementIndex = CurrentCode().insts.size();
  InstCall loadIdx3 = {.inst = Inst_LoadLocal, .offset = idxIndex, .lineno = lineno};
  AddInstruction(loadIdx3);
  InstCall loadOne = {.inst = Inst_LoadConst, .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()), .lineno = lineno};
  Constant oneConst;
  oneConst.type = ConstType_int;
  oneConst.value.str = "1";
  constantPool(CurrentCodeIndex()).emplace_back(oneConst);
  AddInstruction(loadOne);
  InstCall addOne = {.inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno};
  AddInstruction(addOne);
  InstCall storeIdx2 = {.inst = Inst_StoreLocal, .offset = idxIndex, .lineno = lineno};
  AddInstruction(storeIdx2);

  // Jump back to loop start
  InstCall jumpBack = {.inst = Inst_Jump, .offset = static_cast<ssize_t>(loopStartIndex), .lineno = lineno};
  AddInstruction(jumpBack);

  // Set jump-false offset (exit loop)
  CurrentCode().insts[pendingJumpFalseIndex].offset = CurrentCode().insts.size();

  // Patch all break jumps to exit the loop
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = CurrentCode().insts.size();
  }

  // Patch all continue jumps to jump to increment section
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = incrementIndex;
  }

  // Pop break/continue tracking vectors
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();

  return true;
}

bool Compiler::CompileBreak(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Break) {
    return false;
  }

  // Generate jump to loop exit
  // The actual jump target will be patched by the enclosing loop (while/for)
  // We use a placeholder offset that will be fixed up later
  InstCall jumpToExit = {.inst = Inst_Jump, .offset = -1, .lineno = stmt->lineStart};
  AddInstruction(jumpToExit);

  // Track this jump instruction for later patching
  // Store in a pendingBreakJumps_ list that the loop will resolve
  if (pendingBreakJumps_.empty()) {
    CompileMessage(parser_->filename(), stmt->lineStart, stmt->columnStart, "error: break statement not inside a loop");
    exit(EXIT_FAILURE);
  }
  pendingBreakJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompileContinue(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Continue) {
    return false;
  }

  // Generate jump to loop condition/increment
  // The actual jump target will be patched by the enclosing loop (while/for)
  InstCall jumpToLoop = {.inst = Inst_Jump, .offset = -1, .lineno = stmt->lineStart};
  AddInstruction(jumpToLoop);

  // Track this jump instruction for later patching
  if (pendingContinueJumps_.empty()) {
    CompileMessage(parser_->filename(), stmt->lineStart, stmt->columnStart, "error: continue statement not inside a loop");
    exit(EXIT_FAILURE);
  }
  pendingContinueJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompilePass(StmtConstPtr stmt) {
  LOG_OUT << ToString(stmt);
  // Pass is a no-op statement, no bytecode needed
  return true;
}

bool Compiler::CompileImport(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_Import) {
    return false;
  }

  // Get module name
  if (stmt->stmt.Import.module_name == nullptr ||
      stmt->stmt.Import.module_name->type != ExprType_Name) {
    return false;
  }

  const std::string &moduleName = *stmt->stmt.Import.module_name->expr.Name.identifier;
  const auto lineno = stmt->lineStart;

  // Get optional symbol name and alias
  const std::string *symbolName = nullptr;
  if (stmt->stmt.Import.symbol_name != nullptr &&
      stmt->stmt.Import.symbol_name->type == ExprType_Name) {
    symbolName = stmt->stmt.Import.symbol_name->expr.Name.identifier;
  }

  const std::string *alias = nullptr;
  if (stmt->stmt.Import.alias != nullptr &&
      stmt->stmt.Import.alias->type == ExprType_Name) {
    alias = stmt->stmt.Import.alias->expr.Name.identifier;
  }

  // Get optional initializer list (e.g., import config { name="production" })
  ExprConstPtr initializerList = stmt->stmt.Import.initializer_list;

  // Determine namespace name:
  // - import module_a → namespace = "module_a"
  // - import module_a as ma → namespace = "ma"
  // - import module_a.PI → import single symbol (no namespace)
  // - import module_a.PI as myPI → import single symbol with alias "myPI"
  std::string namespaceName;
  bool isSingleSymbolImport = (symbolName != nullptr);

  if (isSingleSymbolImport) {
    // Single symbol import - no namespace needed
    namespaceName = "";
  } else {
    // Module import - use alias or module name as namespace
    namespaceName = (alias != nullptr) ? *alias : moduleName;
  }

  // Find module file path
  std::string moduleFile = moduleLoader_->FindModuleFile(moduleName, filename_);

  if (moduleFile.empty()) {
    LOG_ERROR << "Module '" << moduleName << "' not found";
    CompileMessage(parser_->filename(), lineno, stmt->columnStart,
                   "error: module '" + moduleName + "' not found");
    exit(EXIT_FAILURE);
  }

  LOG_OUT << "Loading module: " << moduleName << " from " << moduleFile;

  // Compile the imported module with importModule=true to prevent pool clearing
  Compiler moduleCompiler(moduleFile, false, false, true);
  moduleCompiler.Compile();

  const auto &moduleCodes = moduleCompiler.codes();
  if (moduleCodes.empty()) {
    LOG_OUT << "Module '" << moduleName << "' has no compiled codes";
    return true;
  }

  // Handle module initializer (import config { name="production", level=3 })
  if (initializerList != nullptr && !isSingleSymbolImport) {
    // Module initializer path: analogous to class initializer
    // 1. Merge function/class codes from imported module
    // 2. Merge module code itself as a "class-like" code
    // 3. Generate: DefineClass + StoreGlobal + LoadGlobal + push args + ImportModule + StoreGlobal

    // Track namespace info
    ModuleNamespaceInfo nsInfo;
    nsInfo.moduleName = moduleName;
    moduleNamespaces_[namespaceName] = nsInfo;

    // Merge function/class codes from imported module
    for (size_t i = 1; i < moduleCodes.size(); ++i) {
      const auto &code = moduleCodes[i];
      Code mergedCode;
      mergedCode.type = code.type;
      mergedCode.name = code.name;
      for (const auto &sym : code.symbols) {
        mergedCode.symbols.emplace_back(sym);
      }
      for (const auto &cons : code.constants) {
        Constant newCons;
        newCons.type = cons.type;
        if (cons.type == ConstType_str) {
          std::string strVal(cons.value.str);
          const char *internedStr = importedStringPool_.emplace(strVal).first->c_str();
          newCons.value.str = internedStr;
        } else {
          newCons.value = cons.value;
        }
        mergedCode.constants.emplace_back(newCons);
      }
      mergedCode.insts = code.insts;
      mergedCode.argNames = code.argNames;
      mergedCode.argIndexes = code.argIndexes;
      mergedCode.argTypes = code.argTypes;
      mergedCode.argDefaults = code.argDefaults;
      size_t mergedCodeIndex = codes_.size();
      codes_.emplace_back(std::move(mergedCode));

      if (code.type == CodeFunction || code.type == CodeClass) {
        std::string exportName = code.name;
        size_t colonPos = exportName.find("::");
        if (colonPos != std::string::npos) {
          exportName = exportName.substr(0, colonPos);
        }
        std::string finalSymbolName = namespaceName + "." + exportName;
        ssize_t symIndex = FindGlobalSymbolIndex(finalSymbolName);
        if (symIndex == -1) {
          symIndex = symbolPool(0).size();
          symbolPool(0).emplace_back(finalSymbolName);
        }
        Inst defineInst = (code.type == CodeFunction) ? Inst_DefineFunc : Inst_DefineClass;
        InstCall defineCall = {.inst = defineInst, .offset = static_cast<ssize_t>(mergedCodeIndex), .lineno = lineno};
        AddInstruction(defineCall);
        InstCall storeGlobal = {.inst = Inst_StoreGlobal, .offset = symIndex, .lineno = lineno};
        AddInstruction(storeGlobal);
        moduleNamespaces_[namespaceName].functions[exportName] = mergedCodeIndex;
        moduleNamespaces_[namespaceName].symbols[exportName] = symIndex;
        LOG_OUT << "Imported " << ToStr(code.type) << " '" << finalSymbolName << "' from " << moduleName;
      }
    }

    // Merge module code itself (codes[0]) into main module codes
    const auto &moduleCode = moduleCodes[0];
    Code mergedModuleCode;
    mergedModuleCode.type = CodeModule;
    mergedModuleCode.name = moduleName;
    for (const auto &sym : moduleCode.symbols) {
      mergedModuleCode.symbols.emplace_back(sym);
    }
    for (const auto &cons : moduleCode.constants) {
      Constant newCons;
      newCons.type = cons.type;
      if (cons.type == ConstType_str) {
        std::string strVal(cons.value.str);
        const char *internedStr = importedStringPool_.emplace(strVal).first->c_str();
        newCons.value.str = internedStr;
      } else {
        newCons.value = cons.value;
      }
      mergedModuleCode.constants.emplace_back(newCons);
    }
    // Module code is pure metadata (symbols + constants), no instructions needed
    // ImportModule uses symbols to know variable names, constants for default values
    size_t moduleCodeIndex = codes_.size();
    codes_.emplace_back(std::move(mergedModuleCode));

    // Register module code as a class-like slot (DefineClass + StoreGlobal)
    ssize_t nsSymIndex = FindGlobalSymbolIndex(namespaceName);
    if (nsSymIndex == -1) {
      nsSymIndex = symbolPool(0).size();
      symbolPool(0).emplace_back(namespaceName);
    }
    InstCall defineClass = {.inst = Inst_DefineClass, .offset = static_cast<ssize_t>(moduleCodeIndex), .lineno = lineno};
    AddInstruction(defineClass);
    InstCall storeClass = {.inst = Inst_StoreGlobal, .offset = nsSymIndex, .lineno = lineno};
    AddInstruction(storeClass);

    // Collect module variable info (skip intrinsic symbols and function/class symbols)
    // Only collect symbols that are initialized via LoadConst+StoreLocal (variables with default values)
    const auto &mergedCode = codes_[moduleCodeIndex];
    ssize_t intrinsicSize = 0;
    for (const auto &sym : mergedCode.symbols) {
      if (sym == "bool" || sym == "int" || sym == "float" || sym == "str" || sym == "fstr" ||
          sym == "list" || sym == "set" || sym == "dict" || sym == "tensor" || sym == "print") {
        intrinsicSize++;
      } else {
        break;
      }
    }
    // Collect variable names from original module code instructions (LoadConst+StoreLocal pattern)
    std::vector<std::string> varNames;
    std::set<std::string> funcSymbols;
    // First, identify function symbols (DefineFunc+StoreGlobal pattern)
    for (size_t j = 0; j + 1 < moduleCode.insts.size(); ++j) {
      if (moduleCode.insts[j].inst == Inst_DefineFunc && moduleCode.insts[j + 1].inst == Inst_StoreGlobal) {
        ssize_t symIdx = moduleCode.insts[j + 1].offset;
        if (symIdx >= 0 && symIdx < static_cast<ssize_t>(moduleCode.symbols.size())) {
          funcSymbols.insert(moduleCode.symbols[symIdx]);
        }
      }
    }
    // Then, collect variable names (StoreLocal with LoadConst, excluding function symbols)
    for (size_t j = 0; j + 1 < moduleCode.insts.size(); ++j) {
      if (moduleCode.insts[j].inst == Inst_LoadConst && moduleCode.insts[j + 1].inst == Inst_StoreLocal) {
        ssize_t varIdx = moduleCode.insts[j + 1].offset;
        if (varIdx >= intrinsicSize && varIdx < static_cast<ssize_t>(moduleCode.symbols.size())) {
          const auto &varName = moduleCode.symbols[varIdx];
          if (funcSymbols.find(varName) == funcSymbols.end()) {
            varNames.emplace_back(varName);
          }
        }
      }
    }

    // Collect user-specified values from initializer list
    std::unordered_map<std::string, ExprConstPtr> userValues;
    if (initializerList->type == ExprType_List) {
      const auto &listExpr = initializerList->expr.List;
      for (size_t i = 0; i < listExpr.len; ++i) {
        // Each element is a Call expression: function=varName, list=value
        ExprConstPtr elem = listExpr.values[i];
        if (elem != nullptr && elem->type == ExprType_Call) {
          const auto &callExpr = elem->expr.Call;
          if (callExpr.function != nullptr && callExpr.function->type == ExprType_Name) {
            const auto &varName = *callExpr.function->expr.Name.identifier;
            userValues[varName] = callExpr.list;
          }
        }
      }
    }

    // Generate: LoadGlobal namespace + push args by var order + ImportModule
    InstCall loadModule = {.inst = Inst_LoadGlobal, .offset = nsSymIndex, .lineno = lineno};
    AddInstruction(loadModule);

    for (const auto &varName : varNames) {
      auto userValIter = userValues.find(varName);
      if (userValIter != userValues.end()) {
        // User specified value
        CallExprHandler(userValIter->second);
      } else {
        // Use module default value - search original module code for LoadConst+StoreLocal pattern
        bool foundDefault = false;
        for (size_t j = 0; j + 1 < moduleCode.insts.size(); ++j) {
          const auto &curInst = moduleCode.insts[j];
          const auto &nextInst = moduleCode.insts[j + 1];
          if (curInst.inst == Inst_LoadConst && nextInst.inst == Inst_StoreLocal) {
            ssize_t varSymIndex = nextInst.offset;
            if (varSymIndex >= intrinsicSize && varSymIndex < static_cast<ssize_t>(moduleCode.symbols.size())) {
              if (moduleCode.symbols[varSymIndex] == varName) {
                // Found default value - add it to current code's constant pool
                const auto &defaultConst = moduleCode.constants[curInst.offset];
                ssize_t constIndex = CurrentCode().constants.size();
                Constant newCons;
                newCons.type = defaultConst.type;
                if (defaultConst.type == ConstType_str) {
                  std::string strVal(defaultConst.value.str);
                  const char *internedStr = importedStringPool_.emplace(strVal).first->c_str();
                  newCons.value.str = internedStr;
                } else {
                  newCons.value = defaultConst.value;
                }
                CurrentCode().constants.emplace_back(newCons);
                InstCall loadDefault = {.inst = Inst_LoadConst, .offset = constIndex, .lineno = lineno};
                AddInstruction(loadDefault);
                foundDefault = true;
                break;
              }
            }
          }
        }
        if (!foundDefault) {
          CompileMessage(parser_->filename(), lineno, 0,
                         "error: initializer must provide value for variable '" + varName +
                         "' (module '" + moduleName + "' has no default value)");
          exit(EXIT_FAILURE);
        }
      }
    }

    // ImportModule instruction (analogous to NewObject)
    InstCall importModule = {.inst = Inst_ImportModule, .offset = static_cast<ssize_t>(varNames.size()), .lineno = lineno};
    AddInstruction(importModule);

    // Store namespace object to global
    InstCall storeNs = {.inst = Inst_StoreGlobal, .offset = nsSymIndex, .lineno = lineno};
    AddInstruction(storeNs);

    // Save module info
    ModuleInfo moduleInfo;
    moduleInfo.moduleCodeIndex = moduleCodeIndex;
    for (const auto &vn : varNames) {
      moduleInfo.varNames.emplace_back(vn);
    }
    moduleInfos_[moduleName] = moduleInfo;

    LOG_OUT << "Module '" << moduleName << "' imported with initializer (" << varNames.size() << " vars)";
    return true;
  }

  // Track namespace info for module-level imports
  if (!isSingleSymbolImport) {
    ModuleNamespaceInfo nsInfo;
    nsInfo.moduleName = moduleName;
    moduleNamespaces_[namespaceName] = nsInfo;
  }

  // Track imported function symbol indexes (to skip their StoreGlobal in module-level code)
  std::set<ssize_t> importedFuncSymIndexes;

  // Merge function/class codes from imported module into main module
  // The first code (index 0) in moduleCodes is the module itself, which we skip
  for (size_t i = 1; i < moduleCodes.size(); ++i) {
    const auto &code = moduleCodes[i];

    // For single symbol import, only import matching function/class
    if (isSingleSymbolImport) {
      std::string exportName = code.name;
      size_t colonPos = exportName.find("::");
      if (colonPos != std::string::npos) {
        exportName = exportName.substr(0, colonPos);
      }
      if (exportName != *symbolName) {
        continue;  // Skip symbols that don't match
      }
    }

    // Merge code into main module's codes_
    Code mergedCode;
    mergedCode.type = code.type;
    mergedCode.name = code.name;

    // Merge symbols: copy symbols directly
    for (const auto &sym : code.symbols) {
      mergedCode.symbols.emplace_back(sym);
    }

    // Deep-copy constants (string constants need persistent storage)
    for (const auto &cons : code.constants) {
      Constant newCons;
      newCons.type = cons.type;
      if (cons.type == ConstType_str) {
        std::string strVal(cons.value.str);
        const char *internedStr = importedStringPool_.emplace(strVal).first->c_str();
        newCons.value.str = internedStr;
      } else {
        newCons.value = cons.value;
      }
      mergedCode.constants.emplace_back(newCons);
    }

    mergedCode.insts = code.insts;
    mergedCode.argNames = code.argNames;
    mergedCode.argIndexes = code.argIndexes;
    mergedCode.argTypes = code.argTypes;
    mergedCode.argDefaults = code.argDefaults;

    size_t mergedCodeIndex = codes_.size();
    codes_.emplace_back(std::move(mergedCode));

    // For functions and classes: add symbol to global pool
    if (code.type == CodeFunction || code.type == CodeClass) {
      std::string exportName = code.name;
      size_t colonPos = exportName.find("::");
      if (colonPos != std::string::npos) {
        exportName = exportName.substr(0, colonPos);
      }

      // Determine final symbol name:
      // - Single symbol with alias: use alias
      // - Single symbol without alias: use symbol name
      // - Module import: use namespace.symbol
      std::string finalSymbolName;
      if (isSingleSymbolImport) {
        finalSymbolName = (alias != nullptr) ? *alias : *symbolName;
      } else {
        finalSymbolName = namespaceName + "." + exportName;
      }

      // Add to global symbol pool
      ssize_t symIndex = FindGlobalSymbolIndex(finalSymbolName);
      if (symIndex == -1) {
        symIndex = symbolPool(0).size();
        symbolPool(0).emplace_back(finalSymbolName);
      }

      // Add DefineFunc/DefineClass instruction
      Inst defineInst = (code.type == CodeFunction) ? Inst_DefineFunc : Inst_DefineClass;
      InstCall defineCall = {.inst = defineInst, .offset = static_cast<ssize_t>(mergedCodeIndex), .lineno = lineno};
      AddInstruction(defineCall);

      // Add StoreGlobal
      InstCall storeGlobal = {.inst = Inst_StoreGlobal, .offset = symIndex, .lineno = lineno};
      AddInstruction(storeGlobal);

      importedFuncSymIndexes.insert(symIndex);

      // Track in namespace info for module-level imports
      if (!isSingleSymbolImport) {
        moduleNamespaces_[namespaceName].functions[exportName] = mergedCodeIndex;
        moduleNamespaces_[namespaceName].symbols[exportName] = symIndex;
      }

      LOG_OUT << "Imported " << ToStr(code.type) << " '" << finalSymbolName << "' from " << moduleName;
    }
  }

  // Process module-level variables with proper symbol pool remapping
  const auto &moduleCode = moduleCodes[0];
  auto &globalSymbolPool = symbolPool(0);

  // Build symbol remapping table
  std::vector<ssize_t> symbolRemap(moduleCode.symbols.size(), -1);
  for (size_t i = 0; i < moduleCode.symbols.size(); ++i) {
    const auto &sym = moduleCode.symbols[i];

    // For single symbol import, only remap matching symbol
    if (isSingleSymbolImport && sym != *symbolName) {
      continue;
    }

    // Determine final symbol name
    std::string finalSymbolName;
    if (isSingleSymbolImport) {
      finalSymbolName = (alias != nullptr) ? *alias : *symbolName;
    } else {
      finalSymbolName = namespaceName + "." + sym;
    }

    ssize_t newIndex = FindGlobalSymbolIndex(finalSymbolName);
    if (newIndex == -1) {
      newIndex = globalSymbolPool.size();
      globalSymbolPool.emplace_back(finalSymbolName);
    }
    symbolRemap[i] = newIndex;

    // Track in namespace info for module-level imports
    if (!isSingleSymbolImport) {
      moduleNamespaces_[namespaceName].symbols[sym] = newIndex;
    }

    LOG_OUT << "Symbol remap: " << sym << " [" << i << "] -> [" << newIndex << "] (" << finalSymbolName << ")";
  }

  // Build constant remapping table
  std::vector<ssize_t> constantRemap(moduleCode.constants.size(), -1);
  for (size_t i = 0; i < moduleCode.constants.size(); ++i) {
    const auto &cons = moduleCode.constants[i];
    ssize_t newIndex = -1;

    std::string strVal(cons.value.str != nullptr ? cons.value.str : "");

    for (size_t j = 0; j < CurrentCode().constants.size(); ++j) {
      const auto &existingCons = CurrentCode().constants[j];
      if (existingCons.type == cons.type && existingCons.value.str != nullptr &&
          std::string(existingCons.value.str) == strVal) {
        newIndex = j;
        break;
      }
    }

    if (newIndex == -1) {
      newIndex = CurrentCode().constants.size();
      Constant newCons;
      newCons.type = cons.type;
      const char *internedStr = importedStringPool_.emplace(strVal).first->c_str();
      newCons.value.str = internedStr;
      CurrentCode().constants.emplace_back(newCons);
    }

    constantRemap[i] = newIndex;
  }

  // Copy and remap module-level instructions
  // Track whether previous instruction was DefineFunc/DefineClass to skip paired StoreGlobal
  bool prevWasDefine = false;
  for (const auto &inst : moduleCode.insts) {
    InstCall newInst = inst;

    switch (inst.inst) {
      case Inst_LoadConst:
        if (inst.offset >= 0 && inst.offset < static_cast<ssize_t>(constantRemap.size())) {
          newInst.offset = constantRemap[inst.offset];
        }
        prevWasDefine = false;
        break;
      case Inst_StoreGlobal:
        if (inst.offset >= 0 && inst.offset < static_cast<ssize_t>(symbolRemap.size())) {
          ssize_t newSymIndex = symbolRemap[inst.offset];
          if (newSymIndex == -1) {
            // Symbol not imported (filtered out)
            prevWasDefine = false;
            continue;
          }
          if (importedFuncSymIndexes.count(newSymIndex)) {
            prevWasDefine = false;
            continue;
          }
          // Skip StoreGlobal paired with DefineFunc/DefineClass (already handled separately)
          if (prevWasDefine) {
            prevWasDefine = false;
            continue;
          }
          newInst.offset = newSymIndex;
        }
        prevWasDefine = false;
        break;
      case Inst_StoreLocal:
      case Inst_LoadLocal:
        if (inst.offset >= 0 && inst.offset < static_cast<ssize_t>(symbolRemap.size())) {
          ssize_t newSymIndex = symbolRemap[inst.offset];
          if (newSymIndex == -1) {
            prevWasDefine = false;
            continue;
          }
          // Module-level local vars are remapped to global symbol indices,
          // so convert StoreLocal/LoadLocal to StoreGlobal/LoadGlobal.
          newInst.inst = (inst.inst == Inst_StoreLocal) ? Inst_StoreGlobal : Inst_LoadGlobal;
          newInst.offset = newSymIndex;
        }
        prevWasDefine = false;
        break;
      case Inst_LoadGlobal:
      case Inst_LoadName:
      case Inst_StoreName:
        if (inst.offset >= 0 && inst.offset < static_cast<ssize_t>(symbolRemap.size())) {
          ssize_t newSymIndex = symbolRemap[inst.offset];
          if (newSymIndex == -1) {
            prevWasDefine = false;
            continue;
          }
          newInst.offset = newSymIndex;
        }
        prevWasDefine = false;
        break;
      case Inst_DefineFunc:
      case Inst_DefineClass:
        // Skip DefineFunc/DefineClass in module-level code (already handled via code merging)
        prevWasDefine = true;
        continue;
      default:
        prevWasDefine = false;
        break;
    }

    AddInstruction(newInst);
  }

  LOG_OUT << "Module '" << moduleName << "' imported successfully";

  return true;
}

bool Compiler::CompileStdCin(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_StdCin) {
    return false;
  }
  // Handle stdin variable.
  const auto &in = stmt->stmt.StdCin.value;
  if (in->type != ExprType_Name) {
    return false;
  }
  const auto &name = *in->expr.Name.identifier;
  const auto lineno = in->lineStart;
  const auto index = FindSymbolIndex(name);
  InstCall stdcin = {.inst = Inst_StdCin,
                     .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : index),
                     .lineno = lineno};
  if (index == -1) {  // Not used before.
    symbolPool(CurrentCodeIndex()).emplace_back(name);
  }
  AddInstruction(stdcin);
  return true;
}

bool Compiler::CompileStdCout(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_OUT << ToString(stmt);
  if (stmt->type != StmtType_StdCout) {
    return false;
  }
  // Handle stdout value.
  const auto &stdoutVal = stmt->stmt.StdCout.value;
  CallExprHandler(stdoutVal);
  // Make stdout instruction.
  const auto lineno = stdoutVal->lineStart;
  InstCall stdcout = {.inst = Inst_StdCout, .offset = 0, .lineno = lineno};
  AddInstruction(stdcout);
  return true;
}

bool Compiler::CompileBinary(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Binary) {
    return false;
  }
  const auto lineno = expr->expr.Binary.left->lineStart;

  switch (expr->expr.Binary.op) {
    case OpId_LogicalAnd: {
      // Short-circuit AND: if left is false, skip right evaluation
      // left -> JumpFalse -> result=false -> Jump -> end
      //        -> right -> result=right -> end
      CallExprHandler(expr->expr.Binary.left);

      // If left is false, result is false (skip right)
      InstCall jumpFalse = {.inst = Inst_JumpFalse, .offset = 0, .lineno = lineno};  // patched later
      size_t jumpFalseIndex = CurrentCode().insts.size();
      AddInstruction(jumpFalse);

      // Evaluate right operand
      CallExprHandler(expr->expr.Binary.right);

      // Result is on stack (right value), jump to end
      InstCall jumpEnd = {.inst = Inst_Jump, .offset = 0, .lineno = lineno};  // patched later
      size_t jumpEndIndex = CurrentCode().insts.size();
      AddInstruction(jumpEnd);

      // Patch jumpFalse: if left is false, push false and skip to end
      CurrentCode().insts[jumpFalseIndex].offset = CurrentCode().insts.size();
      InstCall pushFalse = {.inst = Inst_LoadConst, .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()), .lineno = lineno};
      Constant falseConst;
      falseConst.type = ConstType_bool;
      falseConst.value.str = "false";
      constantPool(CurrentCodeIndex()).emplace_back(falseConst);
      AddInstruction(pushFalse);

      // Patch jumpEnd
      CurrentCode().insts[jumpEndIndex].offset = CurrentCode().insts.size();

      LOG_OUT << "LogicalAnd compiled with short-circuit";
      return true;
    }
    case OpId_LogicalOr: {
      // Short-circuit OR: if left is true, skip right evaluation
      // left -> JumpTrue -> result=true -> Jump -> end
      //        -> right -> result=right -> end
      CallExprHandler(expr->expr.Binary.left);

      // If left is true, result is true (skip right)
      InstCall jumpTrue = {.inst = Inst_JumpTrue, .offset = 0, .lineno = lineno};  // patched later
      size_t jumpTrueIndex = CurrentCode().insts.size();
      AddInstruction(jumpTrue);

      // Evaluate right operand
      CallExprHandler(expr->expr.Binary.right);

      // Result is on stack (right value), jump to end
      InstCall jumpEnd = {.inst = Inst_Jump, .offset = 0, .lineno = lineno};  // patched later
      size_t jumpEndIndex = CurrentCode().insts.size();
      AddInstruction(jumpEnd);

      // Patch jumpTrue: if left is true, push true and skip to end
      CurrentCode().insts[jumpTrueIndex].offset = CurrentCode().insts.size();
      InstCall pushTrue = {.inst = Inst_LoadConst, .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()), .lineno = lineno};
      Constant trueConst;
      trueConst.type = ConstType_bool;
      trueConst.value.str = "true";
      constantPool(CurrentCodeIndex()).emplace_back(trueConst);
      AddInstruction(pushTrue);

      // Patch jumpEnd
      CurrentCode().insts[jumpEndIndex].offset = CurrentCode().insts.size();

      LOG_OUT << "LogicalOr compiled with short-circuit";
      return true;
    }
    default:
      break;
  }

  // For non-short-circuit operators, evaluate both operands first
  CallExprHandler(expr->expr.Binary.left);
  CallExprHandler(expr->expr.Binary.right);

  switch (expr->expr.Binary.op) {
    case OpId_Add: {
      InstCall call = {.inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      return true;
    }
    case OpId_Sub: {
      InstCall call = {.inst = Inst_BinarySub, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      return true;
    }
    case OpId_Mul: {
      InstCall call = {.inst = Inst_BinaryMul, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      return true;
    }
    case OpId_Div: {
      InstCall call = {.inst = Inst_BinaryDiv, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      return true;
    }
    case OpId_Mod: {
      InstCall call = {.inst = Inst_BinaryMod, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      return true;
    }
    case OpId_Equal:
    case OpId_NotEqual:
    case OpId_GreaterThan:
    case OpId_LessThan:
    case OpId_GreaterEqual:
    case OpId_LessEqual: {
      InstCall compare = {.inst = Inst_Compare, .offset = expr->expr.Binary.op, .lineno = lineno};
      AddInstruction(compare);
      return true;
    }
    default:
      break;
  }
  return false;
}

bool Compiler::CompileUnary(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Unary) {
    return false;
  }

  const auto &operand = expr->expr.Unary.operand;
  const auto op = expr->expr.Unary.op;
  const auto lineno = expr->lineStart;

  // Compile operand
  CallExprHandler(operand);

  // Generate unary instruction based on operator
  switch (op) {
    case OpId_Sub: {
      // Unary minus: -x
      InstCall call = {.inst = Inst_UnaryMinus, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    case OpId_LogicalNot: {
      // Logical not: not x (need to check if this OpId exists)
      InstCall call = {.inst = Inst_UnaryNot, .offset = 0, .lineno = lineno};
      AddInstruction(call);
      break;
    }
    default: {
      LOG_ERROR << "Unsupported unary operator: " << op;
      return false;
    }
  }

  return true;
}

bool Compiler::CompileAttribute(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Attribute) {
    return false;
  }

  const auto &entity = expr->expr.Attribute.entity;
  const auto &attr = expr->expr.Attribute.attribute;
  const auto lineno = expr->lineStart;

  // Check if entity is a namespace (e.g., ma.PI where ma is an imported namespace)
  if (entity->type == ExprType_Name) {
    const auto &entityName = *entity->expr.Name.identifier;

    // Check if this is a namespace
    auto nsIter = moduleNamespaces_.find(entityName);
    if (nsIter != moduleNamespaces_.end()) {
      // Namespace access: load namespace.symbol directly from global pool
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        std::string fullSymbolName = entityName + "." + attrName;

        ssize_t symIndex = FindGlobalSymbolIndex(fullSymbolName);
        if (symIndex != -1) {
          // Symbol found in global pool - use namespace path
          InstCall loadGlobal = {.inst = Inst_LoadGlobal, .offset = symIndex, .lineno = lineno};
          AddInstruction(loadGlobal);
          LOG_OUT << "Load namespace symbol: " << fullSymbolName << " [" << symIndex << "]";
          return true;
        }

        // Symbol not in global pool - check if namespace is an object (from ImportModule)
        // Fall through to LoadAttr path: load namespace object, then load attribute
        ssize_t nsSymIndex = FindGlobalSymbolIndex(entityName);
        if (nsSymIndex != -1) {
          // Load namespace object from global pool
          InstCall loadNs = {.inst = Inst_LoadGlobal, .offset = nsSymIndex, .lineno = lineno};
          AddInstruction(loadNs);

          // Load attribute from namespace object
          ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
          symbolPool(CurrentCodeIndex()).emplace_back(attrName);
          InstCall loadAttr = {.inst = Inst_LoadAttr, .offset = attrIndex, .lineno = lineno};
          AddInstruction(loadAttr);
          LOG_OUT << "Load namespace object attr: " << entityName << "." << attrName;
          return true;
        }

        CompileMessage(parser_->filename(), lineno, expr->columnStart,
                       "error: symbol '" + attrName + "' not found in namespace '" + entityName + "'");
        exit(EXIT_FAILURE);
      }
    }

    // Check for ops keyword (built-in tensor operations)
    if (entityName == lexer::ToStr(KwId_ops) && attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      LOG_OUT << "Load ops." << attrName;
      const auto index = ops::MatchOp(attrName.c_str());
      InstCall loadOps = {.inst = Inst_LoadOps, .offset = index, .lineno = lineno};
      AddInstruction(loadOps);
      return true;
    }

    // Check if this is 'this.attr' inside a method
    if (entityName == "this") {
      ssize_t thisIndex = FindSymbolIndex("this");
      if (thisIndex == -1) {
        CompileMessage(parser_->filename(), lineno, expr->columnStart, "error: 'this' not defined in current context");
        exit(EXIT_FAILURE);
      }
      InstCall loadThis = {.inst = Inst_LoadLocal, .offset = thisIndex, .lineno = lineno};
      AddInstruction(loadThis);

      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
        symbolPool(CurrentCodeIndex()).emplace_back(attrName);
        InstCall loadAttr = {.inst = Inst_LoadAttr, .offset = attrIndex, .lineno = lineno};
        AddInstruction(loadAttr);
        LOG_OUT << "Load this." << attrName;
        return true;
      }
    }
  }

  // General case: load entity, then load attribute
  CallExprHandler(entity);

  if (attr->type == ExprType_Name) {
    const auto &attrName = *attr->expr.Name.identifier;
    ssize_t attrIndex = symbolPool(CurrentCodeIndex()).size();
    symbolPool(CurrentCodeIndex()).emplace_back(attrName);
    InstCall loadAttr = {.inst = Inst_LoadAttr, .offset = attrIndex, .lineno = lineno};
    AddInstruction(loadAttr);
    LOG_OUT << "Load attribute: " << attrName;
    return true;
  }

  return false;
}

bool Compiler::CompileSubscript(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Subscript) {
    return false;
  }

  const auto &entity = expr->expr.Subscript.entity;
  const auto &index = expr->expr.Subscript.index;
  const auto lineno = expr->lineStart;

  // Load array object
  CallExprHandler(entity);

  // Load index
  CallExprHandler(index);

  // Generate subscript instruction
  InstCall loadSubscript = {.inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno};
  AddInstruction(loadSubscript);
  LOG_OUT << "Load subscript: arr[index]";

  return true;
}

bool Compiler::CompileList(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_List) {
    return false;
  }
  const auto &list = expr->expr.List;
  const auto lineno = expr->lineStart;

  // Load 'list' intrinsic FIRST (so it's at the bottom of args on stack)
  ssize_t listIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "list") {
      listIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (listIntrinIndex == -1) {
    LOG_ERROR << "list intrinsic not found";
    return false;
  }
  InstCall loadList = {.inst = Inst_LoadIntrin, .offset = listIntrinIndex, .lineno = lineno};
  AddInstruction(loadList);

  // Push all elements onto stack AFTER intrinsic
  for (size_t i = 0; i < list.len; ++i) {
    CallExprHandler(list.values[i]);
  }

  // Call list intrinsic to create array object (argsSize = list.len)
  InstCall callList = {.inst = Inst_CallIntrin, .offset = static_cast<ssize_t>(list.len), .lineno = lineno};
  AddInstruction(callList);
  LOG_OUT << "Create list object with " << list.len << " elements";

  return true;
}

bool Compiler::CompileCall(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Call) {
    return false;
  }

  // Not CallExprHandler(expr->expr.Call.function) to LoadLocal, but LoadGlobal
  // for function name.
  const auto &funcNameExpr = expr->expr.Call.function;

  // Handle attribute function calls: ops.add(x,y), ns.func(args), this.method(args), obj.method(args)
  if (funcNameExpr->type == ExprType_Attribute) {
    const auto &entity = funcNameExpr->expr.Attribute.entity;
    const auto &attr = funcNameExpr->expr.Attribute.attribute;

    if (entity->type == ExprType_Name && attr->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;
      const auto &funcName = *attr->expr.Name.identifier;
      const auto lineno = funcNameExpr->lineStart;

      // Support ops.xxx for tensor operations.
      if (entityName == lexer::ToStr(KwId_ops)) {
        LOG_OUT << "Call ops." << funcName;
        const auto index = ops::MatchOp(funcName.c_str());
        InstCall loadOps = {.inst = Inst_LoadOps, .offset = index, .lineno = lineno};
        AddInstruction(loadOps);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_CallOps,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart};
        AddInstruction(call);
        return true;
      }

      // Check if this is a namespace function call
      auto nsIter = moduleNamespaces_.find(entityName);
      if (nsIter != moduleNamespaces_.end()) {
        // Namespace function call
        std::string fullFuncName = entityName + "." + funcName;
        ssize_t funcIndex = FindGlobalSymbolIndex(fullFuncName);
        if (funcIndex == -1) {
          CompileMessage(parser_->filename(), lineno, funcNameExpr->columnStart,
                         "error: function '" + funcName + "' not found in namespace '" + entityName + "'");
          exit(EXIT_FAILURE);
        }

        // Load function slot
        InstCall loadFunc = {.inst = Inst_LoadGlobal, .offset = funcIndex, .lineno = lineno};
        AddInstruction(loadFunc);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }

        // DoCall
        InstCall call = {.inst = Inst_DoCall, .offset = static_cast<ssize_t>(argsList.len), .lineno = expr->lineStart};
        AddInstruction(call);
        LOG_OUT << "Call namespace function: " << fullFuncName << " with " << argsList.len << " args";
        return true;
      }

      // Method call on this: this.method(args)
      if (entityName == "this") {
        // Load 'this' object
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex == -1) {
          CompileMessage(parser_->filename(), lineno, funcNameExpr->columnStart, "error: 'this' not defined in current context");
          exit(EXIT_FAILURE);
        }
        InstCall loadThis = {.inst = Inst_LoadLocal, .offset = thisIndex, .lineno = lineno};
        AddInstruction(loadThis);

        // Load method name as string
        symbolPool(CurrentCodeIndex()).emplace_back(funcName);
        ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
        Constant methodConst;
        methodConst.type = ConstType_str;
        methodConst.value.str = funcName.c_str();
        constantPool(CurrentCodeIndex()).emplace_back(methodConst);
        InstCall loadMethodName = {.inst = Inst_LoadConst, .offset = methodNameIndex, .lineno = lineno};
        AddInstruction(loadMethodName);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }

        // Call method
        InstCall callMethod = {.inst = Inst_CallMethod,
                                .offset = static_cast<ssize_t>(argsList.len),
                                .lineno = expr->lineStart};
        AddInstruction(callMethod);
        LOG_OUT << "Call method this." << funcName;
        return true;
      }

      // General object method call: obj.method(args)
      ssize_t objIndex = FindSymbolIndex(entityName);
      if (objIndex == -1) {
        objIndex = FindGlobalSymbolIndex(entityName);
        if (objIndex == -1) {
          CompileMessage(parser_->filename(), lineno, funcNameExpr->columnStart, "error: undefined symbol '" + entityName + "'");
          exit(EXIT_FAILURE);
        }
        InstCall loadObj = {.inst = Inst_LoadGlobal, .offset = objIndex, .lineno = lineno};
        AddInstruction(loadObj);
      } else {
        InstCall loadObj = {.inst = Inst_LoadLocal, .offset = objIndex, .lineno = lineno};
        AddInstruction(loadObj);
      }

      // Load method name as string
      symbolPool(CurrentCodeIndex()).emplace_back(funcName);
      ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
      Constant methodConst;
      methodConst.type = ConstType_str;
      methodConst.value.str = funcName.c_str();
      constantPool(CurrentCodeIndex()).emplace_back(methodConst);
      InstCall loadMethodName = {.inst = Inst_LoadConst, .offset = methodNameIndex, .lineno = lineno};
      AddInstruction(loadMethodName);

      // Push arguments (iterate through list elements, not the list itself)
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }

      InstCall callMethod = {.inst = Inst_CallMethod,
                              .offset = static_cast<ssize_t>(argsList.len),
                              .lineno = expr->lineStart};
      AddInstruction(callMethod);
      LOG_OUT << "Call method " << entityName << "." << funcName;
      return true;
    }

    // Not a namespace call - handle as method call (obj.method(args))
    // For method calls, we need: [object, methodName, args...] on stack, then CallMethod

    // Load the object
    CallExprHandler(entity);

    // Get method name as string constant
    const auto &attrName = *attr->expr.Name.identifier;
    symbolPool(CurrentCodeIndex()).emplace_back(attrName);
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = attrName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    InstCall loadMethodName = {.inst = Inst_LoadConst, .offset = methodNameIndex, .lineno = funcNameExpr->lineStart};
    AddInstruction(loadMethodName);

    // Push arguments
    const auto &argsList = expr->expr.Call.list->expr.List;
    for (size_t i = 0; i < argsList.len; ++i) {
      CallExprHandler(argsList.values[i]);
    }

    // CallMethod instruction (stack: [object, methodName, args...])
    InstCall callMethod = {.inst = Inst_CallMethod, .offset = static_cast<ssize_t>(argsList.len), .lineno = expr->lineStart};
    AddInstruction(callMethod);
    LOG_OUT << "Call method: " << attrName << " with " << argsList.len << " args";
    return true;
  }

  if (funcNameExpr->type == ExprType_Name) {
    const auto &funcName = *funcNameExpr->expr.Name.identifier;
    const auto lineno = funcNameExpr->lineStart;
    const auto index = FindGlobalSymbolIndex(funcName);
    if (index != -1 && index < intrinsicSize_) {  // Call intrinsic.
      InstCall loadIntrinsic = {.inst = Inst_LoadIntrin, .offset = index, .lineno = lineno};
      LOG_OUT << "intrinsic name: " << funcName << ", index: " << loadIntrinsic.offset << ", size: " << intrinsicSize_;
      AddInstruction(loadIntrinsic);

      // Push arguments (iterate through list elements, not the list itself)
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      InstCall call = {.inst = Inst_CallIntrin,
                       .offset = static_cast<ssize_t>(argsList.len),  // Set arguments size as offset.
                       .lineno = expr->lineStart};
      AddInstruction(call);
      return true;
    } else if (index != -1) {
      // Check if this is a class constructor call
      if (declaredClasses_.count(funcName) > 0) {
        // This is a class - generate NewObject

        // Check if this is an object initializer (list contains assignments)
        // Any call to a class name is treated as an initializer (including empty Class{})
        bool isInitializer = false;
        if (expr->expr.Call.list != nullptr && expr->expr.Call.list->type == ExprType_List) {
          // Any class call is an initializer (empty or with attributes)
          isInitializer = true;
        }

        if (isInitializer) {
          // Object initializer: Class{ attr = val }
          // New design: push parameters by attribute order -> NewObject directly binds attrs
          // Analogous to function call: push by parameter order -> DoCall

          // 1. Load class slot
          InstCall loadClass = {.inst = Inst_LoadGlobal, .offset = index, .lineno = lineno};
          AddInstruction(loadClass);

          // 2. Get class attribute info
          auto classInfoIter = classInfos_.find(funcName);
          if (classInfoIter == classInfos_.end()) {
            CompileMessage(parser_->filename(), lineno, 0, "error: class '" + funcName + "' not found in classInfos");
            exit(EXIT_FAILURE);
          }
          const ClassInfo &info = classInfoIter->second;

          // 3. Collect user-specified attribute values {attrName: expr}
          std::unordered_map<std::string, ExprConstPtr> userValues;
          if (expr->expr.Call.list != nullptr && expr->expr.Call.list->type == ExprType_List) {
            const auto &listExpr = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < listExpr.len; ++i) {
              StmtConstPtr assignStmt = reinterpret_cast<StmtConstPtr>(listExpr.values[i]);
              if (assignStmt != nullptr && assignStmt->type == StmtType_Assign) {
                const auto &target = assignStmt->stmt.Assign.target;
                if (target->type == ExprType_Attribute) {
                  const auto &attr = target->expr.Attribute.attribute;
                  const auto &attrName = *attr->expr.Name.identifier;
                  userValues[attrName] = assignStmt->stmt.Assign.value;
                }
              }
            }
          }

          // 4. Push parameters by attribute definition order (analogous to function call)
          //    Unspecified ones use class defaults (loaded from class constants)
          for (size_t i = 0; i < info.attrNames.size(); ++i) {
            const std::string &attrName = info.attrNames[i];
            auto userValIter = userValues.find(attrName);
            if (userValIter != userValues.end()) {
              // User specified value
              CallExprHandler(userValIter->second);
            } else if (info.attrDefaults[i] != nullptr) {
              // Use class default value (need to find class code and load from constants)
              // Find class code index
              ssize_t classCodeIndex = -1;
              for (size_t j = 0; j < codes_.size(); ++j) {
                if (codes_[j].type == CodeClass && codes_[j].name == funcName) {
                  classCodeIndex = j;
                  break;
                }
              }
              if (classCodeIndex != -1 && i < codes_[classCodeIndex].constants.size()) {
                // Load default value from class constants
                // Need to switch to class code context for LoadConst
                // Simplified: compile default value expression
                CallExprHandler(info.attrDefaults[i]);
              } else {
                // No default value, use type default
                // Simplified: use compiled default value expression
                if (info.attrDefaults[i] != nullptr) {
                  CallExprHandler(info.attrDefaults[i]);
                }
              }
            } else {
              // Attribute without default value, initializer must provide (compile-time check)
              CompileMessage(parser_->filename(), lineno, 0,
                             "error: initializer must provide value for attribute '" + attrName +
                             "' (class '" + funcName + "' has no default value)");
              exit(EXIT_FAILURE);
            }
          }

          // 5. NewObject (analogous to DoCall)
          InstCall newObj = {.inst = Inst_NewObject, .offset = static_cast<ssize_t>(info.attrNames.size()), .lineno = expr->lineStart};
          AddInstruction(newObj);

          LOG_OUT << "Initializer: " << funcName << " with " << info.attrNames.size() << " attributes";
          return true;
        } else {
          // Normal constructor call with arguments
          // Load class slot first
          InstCall loadClass = {.inst = Inst_LoadGlobal, .offset = index, .lineno = lineno};
          AddInstruction(loadClass);

          // Push arguments (iterate through list elements, not the list itself)
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }

          // Create object - args are on stack, class slot is below them
          InstCall newObj = {.inst = Inst_NewObject,
                              .offset = static_cast<ssize_t>(argsList.len),
                              .lineno = expr->lineStart};
          AddInstruction(newObj);
          LOG_OUT << "New object: " << funcName << " with " << argsList.len << " args";
          return true;
        }
      } else {
        // This is a function - generate DoCall
        InstCall loadFunc = {.inst = Inst_LoadGlobal, .offset = index, .lineno = lineno};
        AddInstruction(loadFunc);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart};
        AddInstruction(call);
        LOG_OUT << "Call function: " << funcName << " with " << argsList.len << " args";
        return true;
      }
    } else {  // Call undefined function
      InstCall loadFunc = {.inst = Inst_LoadGlobal,
                           .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(0).size()) : index),
                           .lineno = lineno};
      if (index == -1) {  // Not used before.
        symbolPool(0).emplace_back(funcName);
      }
      LOG_OUT << "function name: " << funcName << ", index: " << loadFunc.offset;
      AddInstruction(loadFunc);

      // Push arguments (iterate through list elements, not the list itself)
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      InstCall call = {.inst = Inst_DoCall,
                       .offset = static_cast<ssize_t>(argsList.len),  // Set arguments size as offset.
                       .lineno = expr->lineStart};
      AddInstruction(call);
      return true;
    }
  }
  return false;
}

bool Compiler::CompileName(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Name) {
    return false;
  }
  const auto &name = *expr->expr.Name.identifier;
  const auto lineno = expr->lineStart;

  // First try local symbol pool
  auto localIndex = FindSymbolIndex(name);
  if (localIndex != -1) {
    InstCall load = {.inst = Inst_LoadLocal, .offset = localIndex, .lineno = lineno};
    LOG_OUT << "name: " << name << ", local index: " << load.offset;
    AddInstruction(load);
    return true;
  }

  // Then try global symbol pool
  auto globalIndex = FindGlobalSymbolIndex(name);
  if (globalIndex != -1) {
    InstCall load = {.inst = Inst_LoadGlobal, .offset = globalIndex, .lineno = lineno};
    LOG_OUT << "name: " << name << ", global index: " << load.offset;
    AddInstruction(load);
    return true;
  }

  // Not found in either pool
  CompileMessage(parser_->filename(), lineno, expr->columnStart, "error: not defined name: '" + name + "'");
  exit(EXIT_FAILURE);
}

bool Compiler::CompileLiteral(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_OUT << ToString(expr);
  if (expr->type != ExprType_Literal) {
    return false;
  }
  auto kind = expr->expr.Literal.kind;
  const auto &value = *expr->expr.Literal.value;
  LOG_OUT << "value: " << value;
  const auto lineno = expr->lineStart;
  const auto index = FindConstantIndex(value);
  InstCall load = {.inst = Inst_LoadConst,
                   .offset = index != -1 ? index : static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                   .lineno = lineno};
  if (index == -1) {  // Not used before.
    Constant cons = {.type = static_cast<ConstType>(kind)};
    cons.value.str = value.c_str();  // Use lexer constant string temporarily, intern it in VM later.
    constantPool(CurrentCodeIndex()).emplace_back(cons);
  }
  AddInstruction(load);
  return true;
}

// Return -1 if not found.
ssize_t Compiler::FindSymbolIndex(const std::string &name) {
  auto &currentSymbolPool = symbolPool(CurrentCodeIndex());
  return FindStringPoolIndex(currentSymbolPool, name);
}

ssize_t Compiler::FindGlobalSymbolIndex(const std::string &name) {
  auto &globalSymbolPool = symbolPool(0);
  auto iter = std::find(globalSymbolPool.cbegin(), globalSymbolPool.cend(), name);
  if (iter == globalSymbolPool.cend()) {
    return -1;
  }
  ssize_t index = std::distance(globalSymbolPool.cbegin(), iter);
  if (index < 0) {
    LOG_ERROR << "Not found symbol, index should not be negative " << index << ", name: " << name;
    exit(EXIT_FAILURE);
  }
  return index;
}

// Return -1 if not found.
ssize_t Compiler::FindConstantIndex(const std::string &str) {
  auto &currentConstantPool = constantPool(CurrentCodeIndex());
  auto iter = std::find_if(currentConstantPool.cbegin(), currentConstantPool.cend(), [&str](const Constant &cons) {
    if (cons.value.str != nullptr && cons.value.str == str.c_str()) {
      return true;
    }
    return false;
  });
  if (iter == currentConstantPool.cend()) {
    return -1;
  }
  ssize_t index = std::distance(currentConstantPool.cbegin(), iter);
  if (index < 0) {
    LOG_ERROR << "Not found constant, index should not be negative " << index << ", str: " << str;
    exit(EXIT_FAILURE);
  }
  return index;
}

void Compiler::Init() {
  InitCompileHandlers();
  codeStack_.emplace(codes_.size());
  if (singleFunctionMode_) {
    if (forceGraphMode_) {
      codes_.emplace_back(Code{.type = CodeGraph, .name = "@single/"});  // Preset module code.
    } else {
      codes_.emplace_back(Code{.type = CodeFunction, .name = "@single/"});  // Preset module code.
    }
  } else {
    codes_.emplace_back(Code{.type = CodeModule, .name = parser_->filename()});  // Preset module code.
  }
  InitIntrinsicSymbols();
}

void Compiler::InitIntrinsicSymbols() {
  // Preset intrinsic symbols in global symbol pool for
  // bool/int/float/str/fstr/tensor, and so on.
  // Must match enum order in intrinsic.h (generated from literal_type.list + print)
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_bool));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_int));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_float));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_str));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_fstr));  // Added fstr to match enum
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_list));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_set));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_dict));
  symbolPool(0).emplace_back(lexer::ToStr(LiteralId_tensor));
  symbolPool(0).emplace_back("print");
  intrinsicSize_ = symbolPool(0).size();
}

void Compiler::Dump() {
  std::cout << "--------------------" << std::endl;
  std::cout << "----- bytecode -----" << std::endl;
  std::cout << "total codes: " << codes().size() << std::endl;
  for (size_t codeIndex = 0; codeIndex < codes().size(); ++codeIndex) {
    const auto &code = codes()[codeIndex];
    std::cout << "----------" << std::endl;
    std::cout << "code: <" << ToStr(code.type) << " '" << code.name << "'>";
    std::cout << std::endl;
    if (!code.argNames.empty()) {
      std::cout << "arguments:" << std::endl;
      for (size_t i = 0; i < code.argNames.size(); ++i) {
        const auto &arg = code.argNames[i];
        const auto idx = code.argIndexes[i];
        const auto &def = code.argDefaults[i];
        std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
        if (def.value.str != nullptr && strlen(def.value.str) != 0) {
          std::cout << std::setfill(' ') << std::setw(8) << std::left << arg << ' ' << idx << ' ';
          std::cout << def.value.str;
        } else {
          std::cout << arg << ' ' << idx;
        }
        std::cout << std::endl;
      }
    }

    std::cout << "instructions:" << std::endl;
    ssize_t lastLineno = -1;
    for (size_t i = 0; i < code.insts.size(); ++i) {
      const auto &inst = code.insts[i];
      // Print lineno.
      std::cout << std::setfill(' ') << std::setw(8) << std::left;
      if (lastLineno != inst.lineno) {
        if (lastLineno != -1) {  // Print blank line between lines.
          std::cout << std::endl;
        }
        lastLineno = inst.lineno;
        std::cout << lastLineno;
      } else {
        std::cout << ' ';
      }
      // Print instruction number.
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      // Print instruction.
      std::cout << std::setfill(' ') << std::setw(16) << std::left << GetInstStr(inst.inst);
      // Print variable names or constants.
      switch (inst.inst) {
        case Inst_LoadName:
        case Inst_StoreName:
        case Inst_LoadLocal:
        case Inst_StoreLocal: {
          std::cout << inst.offset << " (" << symbolPool(codeIndex)[inst.offset] << ')';
          break;
        }
        case Inst_LoadGlobal:
        case Inst_StoreGlobal:
        case Inst_LoadIntrin: {
          LOG_OUT << "size: " << symbolPool(0).size() << ", index: " << inst.offset;
          std::cout << inst.offset << " (" << symbolPool(0)[inst.offset] << ')';
          break;
        }
        case Inst_LoadOps: {
          std::cout << inst.offset << " (" << ops::ToStr((ops::Op)inst.offset) << ')';
          break;
        }
        case Inst_StdCin: {
          std::cout << inst.offset << " (" << symbolPool(codeIndex)[inst.offset] << ')';
          break;
        }
        case Inst_JumpTrue:
        case Inst_JumpFalse: {
          std::cout << inst.offset;
          break;
        }
        case Inst_Jump: {
          std::cout << inst.offset;
          break;
        }
        case Inst_Compare: {
          std::cout << inst.offset << " (";
          switch (inst.offset) {
            case OpId_Equal: {
              std::cout << "==" << ')';
              break;
            }
            case OpId_NotEqual: {
              std::cout << "!=" << ')';
              break;
            }
            case OpId_GreaterThan: {
              std::cout << ">" << ')';
              break;
            }
            case OpId_LessThan: {
              std::cout << "<" << ')';
              break;
            }
            case OpId_GreaterEqual: {
              std::cout << ">=" << ')';
              break;
            }
            case OpId_LessEqual: {
              std::cout << "<=" << ')';
              break;
            }
            default: {
              std::cout << "error" << ')';
              break;
            }
          }
          break;
        }
        case Inst_LoadConst: {
          std::cout << inst.offset << " (";
          const auto &cons = constantPool(codeIndex)[inst.offset];
          if (cons.type == ConstType_str) {
            std::cout << "'";
          }
          CHECK_IF_NULL(cons.value.str);
          std::cout << ConvertEscapeString(std::string(cons.value.str));
          if (cons.type == ConstType_str) {
            std::cout << "'";
          }
          std::cout << ')';
          break;
        }
        case Inst_EnterBlock: {
          std::cout << inst.offset;
          break;
        }
        case Inst_LoadAttr:
        case Inst_StoreAttr: {
          std::cout << inst.offset << " (" << symbolPool(codeIndex)[inst.offset] << ')';
          break;
        }
        default:
          break;
      }
      std::cout << std::endl;
    }

    std::cout << "symbols:" << std::endl;
    for (size_t i = 0; i < code.symbols.size(); ++i) {
      const auto &var = code.symbols[i];
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      std::cout << var << std::endl;
    }

    std::cout << "constants:" << std::endl;
    for (size_t i = 0; i < code.constants.size(); ++i) {
      const auto &cons = code.constants[i];
      std::cout << std::setfill(' ') << std::setw(8) << std::left << i;
      std::cout << std::setfill(' ') << std::setw(8) << std::left << lexer::ToStr(static_cast<LtId>(cons.type));
      if (cons.type == ConstType_str) {
        std::cout << "'";
      }
      CHECK_IF_NULL(cons.value.str);
      std::cout << ConvertEscapeString(std::string(cons.value.str));
      if (cons.type == ConstType_str) {
        std::cout << "'";
      }
      std::cout << std::endl;
    }
  }
}

#define STMT(type) stmtHandlers_[StmtType_##type] = &Compiler::Compile##type;
#define EXPR(type) exprHandlers_[ExprType_##type] = &Compiler::Compile##type;
void Compiler::InitCompileHandlers() {
#include "parser/expr.list"
#include "parser/stmt.list"
}
#undef STMT
#undef EXPR
}  // namespace compiler
}  // namespace lang