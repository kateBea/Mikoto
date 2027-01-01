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
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <Core/Core.hh>
#include <Core/String.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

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

    // ---------------------------------------------------------------- As text

    static auto WriteLayout( const ShaderParameterLayout &layout ) -> yaml::Node {
        yaml::Node node{};
        node["Struct"] = layout.mStruct;
        node["Size"] = layout.mSize;
        node["Parameters"] = yaml::NodeType::eSequence;

        for ( const auto &parameter: layout.mParameters ) {
            yaml::Node entry{};
            entry["Name"] = parameter.mName;
            entry["Type"] = static_cast<u32>( parameter.mType );
            entry["Components"] = parameter.mComponents;
            entry["Offset"] = parameter.mOffset;
            entry["Size"] = parameter.mSize;
            entry["Element"] = parameter.mElement;
            entry["Stride"] = parameter.mStride;

            for ( glm::length_t index{}; index < parameter.mDefault.length(); ++index ) {
                entry["Default"].push_back( parameter.mDefault[index] );
            }

            entry["Min"] = parameter.mMin;
            entry["Max"] = parameter.mMax;
            entry["HasRange"] = parameter.mHasRange;
            entry["IsColor"] = parameter.mIsColor;
            node["Parameters"].push_back( entry );
        }

        return node;
    }

    static auto ReadLayout( const yaml::Node &node ) -> ShaderParameterLayout {
        ShaderParameterLayout layout{
            .mStruct = node["Struct"].as<eastl::string>(),
            .mSize = node["Size"].as<u32>(),
        };

        for ( const auto &entry: node["Parameters"] ) {
            ShaderParameter parameter{
                .mName = entry["Name"].as<eastl::string>(),
                .mType = static_cast<ShaderValueType>( entry["Type"].as<u32>() ),
                .mComponents = entry["Components"].as<u32>(),
                .mOffset = entry["Offset"].as<u32>(),
                .mSize = entry["Size"].as<u32>(),
                .mElement = entry["Element"].as<eastl::string>(),
                .mStride = entry["Stride"].as<u32>(),
                .mMin = entry["Min"].as<f32>(),
                .mMax = entry["Max"].as<f32>(),
                .mHasRange = entry["HasRange"].as<bool>(),
                .mIsColor = entry["IsColor"].as<bool>(),
            };

            for ( glm::length_t index{}; index < parameter.mDefault.length(); ++index ) {
                parameter.mDefault[index] = entry["Default"][index].as<f32>();
            }

            layout.mParameters.push_back( eastl::move( parameter ) );
        }

        return layout;
    }

    auto WriteReflection( const ShaderReflection &reflection ) -> std::string {
        yaml::Node node{};
        node["EntryPoints"] = yaml::NodeType::eSequence;
        node["Effects"] = yaml::NodeType::eSequence;
        node["Parameters"] = WriteLayout( reflection.mParameters );

        for ( const auto &entry: reflection.mEntryPoints ) {
            yaml::Node point{};
            point["Name"] = entry.mName;
            point["Stage"] = static_cast<u32>( entry.mStage );

            for ( glm::length_t index{}; index < entry.mGroupSize.length(); ++index ) {
                point["GroupSize"].push_back( entry.mGroupSize[index] );
            }

            node["EntryPoints"].push_back( point );
        }

        for ( const auto &effect: reflection.mEffects ) {
            node["Effects"].push_back( WriteLayout( effect ) );
        }

        return YamlParser::Write( node );
    }

    auto ReadReflection( const std::string &text ) -> ShaderReflection {
        const auto node{ YamlParser::Parse( text ) };
        ShaderReflection reflection{};
        reflection.mParameters = ReadLayout( node["Parameters"] );

        for ( const auto &point: node["EntryPoints"] ) {
            ShaderEntryPoint entry{
                .mName = point["Name"].as<eastl::string>(),
                .mStage = static_cast<ShaderEntryStage>( point["Stage"].as<u32>() ),
            };

            for ( glm::length_t index{}; index < entry.mGroupSize.length(); ++index ) {
                entry.mGroupSize[index] = point["GroupSize"][index].as<u32>();
            }

            reflection.mEntryPoints.push_back( eastl::move( entry ) );
        }

        for ( const auto &effect: node["Effects"] ) {
            reflection.mEffects.push_back( ReadLayout( effect ) );
        }

        return reflection;
    }
}// namespace mikoto::shaders
