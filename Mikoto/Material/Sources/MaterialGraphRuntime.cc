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

#include <cstring>

#include <EASTL/algorithm.h>

#include <Material/MaterialGraphRuntime.hh>
#include <Material/Graph/MaterialCodegen.hh>

namespace mikoto::material {
    using Output = MaterialGraphOutput;

    static auto Bit( Output output ) -> core::u32 {
        return 1u << core::as<core::u32>( output );
    }

    auto MaterialGraphProgram::GetValue( Output output, core::float4 fallback ) const -> core::float4 {
        return IsConstant( output ) ? mHeader.mValues[core::as<core::u32>( output )] : fallback;
    }

    auto MaterialGraphProgram::HasOutput( Output output ) const -> bool {
        return ( mHeader.mOptions.y & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::IsConstant( Output output ) const -> bool {
        return ( mHeader.mOptions.z & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::IsConnected( Output output ) const -> bool {
        return ( mHeader.mOptions.w & Bit( output ) ) != 0;
    }

    auto MaterialGraphProgram::operator==( const MaterialGraphProgram& other ) const -> bool {
        return mHeader.mOptions == other.mHeader.mOptions && mHeader.mValues == other.mHeader.mValues &&
            mProperties == other.mProperties && mTextures == other.mTextures && mInstructions.size() == other.mInstructions.size() &&
            ( mInstructions.empty() || std::memcmp( mInstructions.data(), other.mInstructions.data(),
                mInstructions.size() * sizeof( MaterialGraphInstruction ) ) == 0 );
    }

    auto MaterialGraphProgram::GetBinding() const -> MaterialGraphBinding {
        const auto color{ GetValue( Output::eColor, core::float4{ 1.0f } ) };
        const auto opacity{ GetValue( Output::eOpacity, core::float4{ 1.0f } ) };
        return {
            .mConstantMask = mHeader.mOptions.z,
            .mConnectedMask = mHeader.mOptions.w | ( graph::FindCompiledShape( mShapeHash ) << kMaterialGraphCompiledShapeShift ) |
                              ( ReadsInput( graph::MaterialInput::eObjectPosition ) || ReadsInput( graph::MaterialInput::eObjectNormal ) ? kMaterialGraphObjectSpaceBit : 0u ),
            .mColorOpacity = core::float4{ core::float3{ color }, opacity.x },
            .mSurface = core::float4{ GetValue( Output::eMetallic, {} ).x,
                GetValue( Output::eRoughness, core::float4{ 1.0f } ).x,
                GetValue( Output::eEmissionStrength, {} ).x,
                GetValue( Output::eDensity, core::float4{ 1.0f } ).x },
            .mEmission = GetValue( Output::eEmissionColor, {} ),
            .mNormal = GetValue( Output::eNormal, {} ),
            .mLayers = core::float4{ GetValue( Output::eCoatWeight, {} ).x, GetValue( Output::eFuzzWeight, {} ).x,
                GetValue( Output::eTransmissionWeight, {} ).x, GetValue( Output::eThinFilmWeight, {} ).x },
            .mLobes = core::float4{ GetValue( Output::eSpecularWeight, core::float4{ 1.0f } ).x, GetValue( Output::eCoatRoughness, {} ).x,
                GetValue( Output::eSubsurfaceWeight, {} ).x, 0.0f },
            .mFuzzColor = GetValue( Output::eFuzzColor, core::float4{ 1.0f } ),
        };
    }

    auto MaterialGraphProgram::ReadsInput( graph::MaterialInput input, core::u32 outputs ) const -> bool {
        const bool tangentFrame{ input == graph::MaterialInput::eTangent || input == graph::MaterialInput::eWorldNormal };

        return eastl::any_of( mInstructions.begin(), mInstructions.end(), [&]( const MaterialGraphInstruction& instruction ) {
            const auto operation{ instruction.GetOperation() };
            const auto feeds{ instruction.GetOutputs() };

            if ( !( feeds & outputs ) ) {
                return false;
            }

            return ( operation == MaterialGraphOperation::eInput && instruction.mOperation.w == core::as<core::u32>( input ) ) ||
                   ( tangentFrame && ( operation == MaterialGraphOperation::eNormalMap || operation == MaterialGraphOperation::eTransform ) );
        } );
    }

}// namespace mikoto::material
