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


#include <EASTL/algorithm.h>

#include <Core/Core.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Shaders/ShaderReflection.hh>

namespace mikoto::shaders {

    using namespace mikoto::core;

    auto ShaderParameterLayout::Find( eastl::string_view name ) const -> const ShaderParameter * {
        const auto found{ eastl::find_if( mParameters.begin(), mParameters.end(), [name]( const ShaderParameter &parameter ) {
            return parameter.mName == name;
        } ) };

        return found != mParameters.end() ? found : nullptr;
    }

    auto ShaderReflection::FindEntryPoint( eastl::string_view name ) const -> const ShaderEntryPoint * {
        const auto found{ eastl::find_if( mEntryPoints.begin(), mEntryPoints.end(), [name]( const ShaderEntryPoint &entry ) {
            return entry.mName == name;
        } ) };

        return found != mEntryPoints.end() ? found : nullptr;
    }

    auto ShaderReflection::FindEntryPoint( ShaderEntryStage stage ) const -> const ShaderEntryPoint * {
        const auto found{ eastl::find_if( mEntryPoints.begin(), mEntryPoints.end(), [stage]( const ShaderEntryPoint &entry ) {
            return entry.mStage == stage;
        } ) };

        return found != mEntryPoints.end() ? found : nullptr;
    }

    auto ShaderReflection::FindEffect( eastl::string_view name ) const -> const ShaderParameterLayout * {
        const auto found{ eastl::find_if( mEffects.begin(), mEffects.end(), [name]( const ShaderParameterLayout &effect ) {
            return effect.mStruct == name;
        } ) };

        return found != mEffects.end() ? found : nullptr;
    }

    static auto GetVectorName( cstr scalar, u32 components ) -> eastl::string {
        return components == 1 ? eastl::string{ scalar } : string::Format( "{}{}", scalar, components );
    }

    auto GetTypeName( const ShaderParameter &parameter ) -> eastl::string {
        switch ( parameter.mType ) {
            case ShaderValueType::eFloat: return GetVectorName( "float", parameter.mComponents );
            case ShaderValueType::eInt: return GetVectorName( "int", parameter.mComponents );
            case ShaderValueType::eUint: return GetVectorName( "uint", parameter.mComponents );
            case ShaderValueType::eMatrix: return "float4x4";
            case ShaderValueType::eBuffer: return string::Format( "Buffer<{}>", parameter.mElement.c_str() );
            case ShaderValueType::eRWBuffer: return string::Format( "RWBuffer<{}>", parameter.mElement.c_str() );
            case ShaderValueType::eTexture: return "Texture";
            case ShaderValueType::eRWTexture: return "RWTexture";
            case ShaderValueType::eScene: return "RayScene";
        }

        return {};
    }
}// namespace mikoto::shaders
