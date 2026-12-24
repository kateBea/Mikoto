//    Copyright 2026 ケイト
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_COMPILER_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_COMPILER_HH

#include <ankerl/unordered_dense.h>
#include <EASTL/functional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>

#include <Material/Graph/MaterialDocument.hh>
#include <Material/Graph/MaterialIR.hh>

namespace mikoto::material::graph {
    /** Finds a material function by its asset path; null when it cannot be loaded. */
    using FunctionResolver = eastl::function<const MaterialDocument *( eastl::string_view path )>;

    /** What a graph is compiled with besides its nodes. */
    struct CompileOptions {
        FunctionResolver mFunctions{};
        ankerl::unordered_dense::map<eastl::string, bool> mStaticSwitches{}; /**< Instance overrides by parameter name. */
    };

    /** The compiled graph, or why it didn't compile. */
    struct CompileResult {
        MaterialIR mIR{};
        eastl::vector<IRDiagnostic> mDiagnostics{};

        MKT_NODISCARD auto Succeeded() const -> bool { return mDiagnostics.empty(); }
    };

    /** Compiles a material document to IR: expands function calls ( recursion is an
     * error ), resolves static switches, converts linked values to their pins' types and
     * fills unlinked inputs with their defaults. Every diagnostic names its node.
     *
     * A material function has no outputs of its own: its body is checked with the
     * interface defaults as inputs, and the IR only matters for its diagnostics.
     */
    MKT_NODISCARD auto Compile( const MaterialDocument &document, const CompileOptions &options = {} ) -> CompileResult;

    /** A material function's body on its own, for reading it: its inputs become parameters
     * ( never folded into constants ) and its Group Output pins become the IR's outputs, so
     * GenerateFunctionSlang can print it as a function. Materials still inline functions.
     */
    MKT_NODISCARD auto CompileFunction( const MaterialDocument &document, const CompileOptions &options = {} ) -> CompileResult;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_COMPILER_HH
