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

#include "pybind11_api.h"

DALangPy::~DALangPy() {
  if (callable_ != nullptr) {
    delete callable_;
    callable_ = nullptr;
  }
}

std::shared_ptr<DALangPy> DALangPy::GetInstance() {
  static auto dalangPy = std::make_shared<DALangPy>();
  return dalangPy;
}

std::vector<Argument> DALangPy::ConvertPyArgs(const py::tuple &args) {
  std::vector<Argument> arguments;
  for (const auto &arg : args) {
    if (py::isinstance<py::bool_>(arg)) {
      arguments.emplace_back(lang::vm::Slot::Bool(py::cast<bool>(arg)));
    } else if (py::isinstance<py::int_>(arg)) {
      arguments.emplace_back(lang::vm::Slot::Int(py::cast<int64_t>(arg)));
    } else if (py::isinstance<py::float_>(arg)) {
      arguments.emplace_back(lang::vm::Slot::Float(py::cast<double>(arg)));
    } else if (py::isinstance<py::str>(arg)) {
      auto *gs = lang::vm::GcNew<lang::vm::GcString>(py::cast<std::string>(arg));
      arguments.emplace_back(lang::vm::Slot::String(gs));
    } else {
#ifdef SKIP_RUN_TENSOR
      throw std::runtime_error("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)");
#else
      void *data = (void *)arg.ptr();
      auto tensor = callable_->graphExecutor().AddTensor(lang::tensor::Type_F32, 0, {0}, data);
      arguments.emplace_back(lang::vm::Slot::Tensor((void *)tensor));
#endif
    }
  }
  return arguments;
}

py::object DALangPy::ConvertPyResult(const Result &res) {
  if (res.Type() == lang::vm::SlotBool) {
    return py::bool_(res.GetBool());
  } else if (res.Type() == lang::vm::SlotInt) {
    return py::int_(res.GetInt());
  } else if (res.Type() == lang::vm::SlotFloat) {
    return py::float_(res.GetFloat());
  } else if (res.Type() == lang::vm::SlotString) {
    return py::str(res.GetString()->c_str());
  } else if (res.Type() == lang::vm::SlotTensor) {
    return py::object();
  } else if (res.Type() == lang::vm::SlotVoid) {
    return py::none();
  } else {
    return py::none();
  }
}

void DALangPy::Compile(const py::object &source, bool graph, bool dump) {
  // Check if the function or net is valid.
  if ((!py::isinstance<py::str>(source))) {
    LOG_E << "error: the source must be string.";
    exit(EXIT_FAILURE);
  }
  const auto srcStr = py::cast<std::string>(source);
  callable_ = LANG_API_Compile(srcStr.c_str(), graph, dump);
}

py::object DALangPy::Run(const py::tuple &args) {
  CHECK_IF_NULL(callable_);
  auto res = LANG_API_Run(callable_, ConvertPyArgs(args));
  auto pyres = ConvertPyResult(res);
  if (pyres.ptr() == nullptr) {
    return py::none();
  }
  LOG_D << "res: " << lang::vm::ToString(res) << ", pyres: " << py::str(pyres).cast<std::string>();
  return pyres;
}

// Interface with python
PYBIND11_MODULE(_py, mod) {
  (void)py::class_<DALangPy, std::shared_ptr<DALangPy>>(mod, "DALangPy_")
    .def_static("get_instance", &DALangPy::GetInstance, "DALangPy single instance.")
    .def("__call__", &DALangPy::Run, py::arg("args") = py::list(), "Run with arguments.")
    .def("compile", &DALangPy::Compile, py::arg("source"), py::arg("graph") = py::bool_(false),
         py::arg("dump") = py::bool_(false), "Compile the source with arguments.");
}
