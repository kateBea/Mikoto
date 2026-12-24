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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_ENCODER_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_ENCODER_HH

#include <EASTL/array.h>
#include <EASTL/span.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Material/MaterialGraphRuntime.hh>
#include <Material/Graph/MaterialIR.hh>
#include <Material/Graph/MaterialNodeLibrary.hh>

namespace mikoto::material::graph {
    /** A material IR with its closures resolved into the runtime's shading fields
     * ( MaterialGraphOutput ): mixes and adds become arithmetic on those fields.
     */
    struct LoweredMaterial {
        MaterialIR mIR{};
        eastl::array<IRValue, kMaterialGraphOutputCount> mFields{}; /**< kInvalidIRValue: the domain does not author it. */
        eastl::vector<IRDiagnostic> mDiagnostics{};
    };

    MKT_NODISCARD auto LowerClosures( const MaterialIR &ir, MaterialDomain domain ) -> LoweredMaterial;

    /** What the program is encoded for. */
    struct EncodeOptions {
        /** Outputs whose input is linked. Constant outputs outside it fall back to the
         * material's own settings, and the normal is only written when linked.
         */
        core::u32 mConnectedOutputs{ ~core::u32{} };

        /** Instance values for the IR's parameters, in order; missing ones use the defaults. */
        eastl::span<const Value> mParameters{};
    };

    /** The program for the graphics card, or why it doesn't fit. */
    struct EncodeResult {
        MaterialGraphProgram mProgram{};
        eastl::vector<IRDiagnostic> mDiagnostics{};

        MKT_NODISCARD auto Succeeded() const -> bool { return mDiagnostics.empty(); }
    };

    /** Encodes a material for the register VM ( MaterialGraph_Helpers.slang ): constant
     * outputs go to the header, the rest become instructions over at most
     * kMaterialGraphRegisterCount registers, each tagged with the outputs it feeds.
     */
    MKT_NODISCARD auto EncodeProgram( const MaterialIR &ir, MaterialDomain domain, const EncodeOptions &options = {} ) -> EncodeResult;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_ENCODER_HH
