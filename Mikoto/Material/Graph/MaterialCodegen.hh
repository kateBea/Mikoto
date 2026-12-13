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

#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_CODEGEN_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_CODEGEN_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>

#include <Material/Graph/MaterialDocument.hh>
#include <Material/Graph/MaterialIR.hh>
#include <Material/MaterialGraphRuntime.hh>

namespace mikoto::material::graph {
    /** A hash of a program's structure: operations, registers, immediates and output masks,
     * but not literal values. Parameter values and collections change only literals, so
     * programs with the same shape share one compiled function.
     */
    MKT_NODISCARD auto HashProgramShape( const MaterialGraphProgram &program ) -> core::u64;

    /** The name GenerateMaterialSlang gives a program of this shape. */
    MKT_NODISCARD auto GetCompiledMaterialName( const MaterialGraphProgram &program ) -> eastl::string;

    /** Slang for a compiled material ( phase 23e ). The function has EvaluateMaterialGraph's
     * signature and calls ExecuteMaterialGraphOperation ( MaterialGraph_Helpers.slang ) with
     * constant operations and registers, so it computes exactly what the interpreter does
     * without the loop and the switch. Literals and texture slots still load from the
     * material's program buffer, so instance values and collections need no new code.
     */
    MKT_NODISCARD auto GenerateMaterialSlang( const MaterialGraphProgram &program ) -> eastl::string;

    /** Readable Slang for a material function's body ( CompileFunction's IR ): a function named
     * @p name taking the interface inputs and returning its outputs, one statement per
     * operation. Functions have no compiled form of their own ( materials inline them ), so this
     * is for reading; texture, normal-map and space operations are written as calls named after
     * the operations the interpreter runs.
     */
    MKT_NODISCARD auto GenerateFunctionSlang( eastl::string_view name, const MaterialInterface &interface, const MaterialIR &ir ) -> eastl::string;

    /** Records the shape of a material marked Compiled. Shapes are numbered from 1 in the
     * order first seen and never renumbered in a session, so a shader built before a shape
     * existed interprets that material. Past kMaterialGraphMaxCompiledShapes, materials interpret.
     */
    auto RegisterCompiledShape( const MaterialGraphProgram &program ) -> void;

    /** The shape's number for MaterialGraphBinding, or 0 to interpret. */
    MKT_NODISCARD auto FindCompiledShape( core::u64 shapeHash ) -> core::u32;

    /** Changes whenever a shape is added. */
    MKT_NODISCARD auto GetCompiledShapesRevision() -> core::u64;

    /** base/CompiledMaterials.slang: a function per registered shape and
     * EvaluateCompiledMaterialGraph, which picks one by number.
     */
    MKT_NODISCARD auto GenerateCompiledMaterialsModule() -> eastl::string;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_CODEGEN_HH
