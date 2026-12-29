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


#include <string>

#include <EASTL/algorithm.h>

#include <Core/Core.hh>

#include <Filesystem/SavedPath.hh>

#include <Material/ScreenEffect.hh>

namespace mikoto::material {

    using namespace mikoto::core;

    static constexpr glm::length_t kNumberCount{ 4 };

    static auto SavePath( const filesystem::Path &path, const std::filesystem::path &directory ) -> std::string {
        return path.IsEmpty() ? std::string{} : filesystem::MakeSavedPath( std::filesystem::u8path( path.GetC_Str() ), directory );
    }

    static auto LoadPath( const yaml::Node &node, const std::filesystem::path &directory ) -> filesystem::Path {
        const auto saved{ node.as<std::string>( "" ) };
        return saved.empty() ? filesystem::Path{} : filesystem::Path{ filesystem::ResolveSavedPath( saved, directory ) };
    }

    auto ScreenEffectValue::operator==( const ScreenEffectValue &other ) const -> bool {
        return mName == other.mName && mNumbers == other.mNumbers && mTexture == other.mTexture;
    }

    auto ScreenEffectSettings::operator==( const ScreenEffectSettings &other ) const -> bool {
        return mShader == other.mShader && mEffect == other.mEffect && mValues == other.mValues;
    }

    auto ScreenEffectSettings::FindValue( eastl::string_view name ) const -> const ScreenEffectValue * {
        const auto found{ eastl::find_if( mValues.begin(), mValues.end(), [name]( const ScreenEffectValue &value ) {
            return value.mName == name;
        } ) };

        return found != mValues.end() ? found : nullptr;
    }

    auto ScreenEffectSettings::SetValue( const ScreenEffectValue &value ) -> void {
        if ( const auto *known{ FindValue( value.mName ) } ) {
            mValues[as<usize>( known - mValues.data() )] = value;
        }
        else {
            mValues.push_back( value );
        }
    }

    auto ScreenEffectSettings::RemoveValue( eastl::string_view name ) -> void {
        eastl::erase_if( mValues, [name]( const ScreenEffectValue &value ) {
            return value.mName == name;
        } );
    }

    auto SerializeScreenEffect( const ScreenEffectSettings &settings, const std::filesystem::path &directory ) -> yaml::Node {
        yaml::Node node{ yaml::NodeType::eMap };
        node["Shader"] = SavePath( settings.mShader, directory );
        node["Effect"] = settings.mEffect.c_str();

        for ( const auto &value: settings.mValues ) {
            yaml::Node entry{ yaml::NodeType::eMap };
            entry["Name"] = value.mName.c_str();

            if ( !value.mTexture.IsEmpty() ) {
                entry["Texture"] = SavePath( value.mTexture, directory );
            }
            else {
                for ( glm::length_t component{}; component < kNumberCount; ++component ) {
                    entry["Numbers"].push_back( value.mNumbers[component] );
                }
            }

            node["Values"].push_back( entry );
        }

        return node;
    }

    auto DeserializeScreenEffect( const yaml::Node &node, const std::filesystem::path &directory ) -> ScreenEffectSettings {
        if ( !node || !node.IsMap() ) {
            return {};
        }

        ScreenEffectSettings settings{
            .mShader = LoadPath( node["Shader"], directory ),
            .mEffect = node["Effect"].as<std::string>( "" ).c_str(),
        };

        for ( const auto &entry: node["Values"] ) {
            ScreenEffectValue value{
                .mName = entry["Name"].as<std::string>( "" ).c_str(),
                .mTexture = LoadPath( entry["Texture"], directory ),
            };

            for ( glm::length_t component{}; component < kNumberCount && component < as<glm::length_t>( entry["Numbers"].size() ); ++component ) {
                value.mNumbers[component] = entry["Numbers"][component].as<f32>( 0.0f );
            }

            settings.mValues.push_back( eastl::move( value ) );
        }

        return settings;
    }
}// namespace mikoto::material
