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

#include <EASTL/array.h>
#include <EASTL/sort.h>

#include <glm/common.hpp>

#include <Core/Exception.hh>
#include <Material/ColorGradient.hh>

namespace mikoto::material {

    auto SanitizeColorGradient( ColorGradientSettings &settings ) -> void {
        settings.mOptions.x = settings.mOptions.x != 0;
        settings.mOptions.y = glm::min( settings.mOptions.y, core::as<core::u32>( ColorGradientSource::eLuminance ) );
        settings.mOptions.z = glm::clamp( settings.mOptions.z, 2u, kColorGradientStops );
        settings.mOptions.w = settings.mOptions.w != 0;
        settings.mRange.z = glm::clamp( settings.mRange.z, 0.0f, 1.0f );
        settings.mRange.y = glm::max( settings.mRange.y, settings.mRange.x + 0.0001f );

        struct GradientStop {
            core::f32 mPosition{};
            core::float4 mColor{};
        };
        eastl::array<GradientStop, kColorGradientStops> stops{};
        eastl::array<GradientStop, kColorGradientStops> scratch{};

        for ( core::u32 index{}; index < settings.mOptions.z; ++index ) {
            auto color{ glm::max( settings.mColors[index], core::float4{} ) };
            color.a = glm::min( color.a, 1.0f );
            stops[index] = GradientStop{
                .mPosition = glm::clamp( settings.mPositions[index / 4][index % 4], 0.0f, 1.0f ),
                .mColor = color,
            };
        }

        // Stable ordering preserves authored hard edges at coincident stops.
        // Caller-owned scratch keeps the library sort allocation-free.
        eastl::merge_sort_buffer( stops.begin(), stops.begin() + settings.mOptions.z, scratch.data(),
            []( const GradientStop &left, const GradientStop &right ) {
                return left.mPosition < right.mPosition;
            } );

        for ( core::u32 index{}; index < settings.mOptions.z; ++index ) {
            settings.mPositions[index / 4][index % 4] = stops[index].mPosition;
            settings.mColors[index] = stops[index].mColor;
        }
    }

    auto EvaluateColorGradient( const ColorGradientSettings &settings, core::f32 coordinate ) -> core::float4 {
        auto value{ ( coordinate - settings.mRange.x ) / glm::max( settings.mRange.y - settings.mRange.x, 0.0001f ) };
        value = settings.mOptions.w ? value - glm::floor( value ) : glm::clamp( value, 0.0f, 1.0f );
        auto color{ settings.mColors[0] };

        for ( core::u32 stop{ 1 }; stop < settings.mOptions.z; ++stop ) {
            const auto previous{ settings.mPositions[( stop - 1 ) / 4][( stop - 1 ) % 4] };
            const auto position{ settings.mPositions[stop / 4][stop % 4] };
            const auto weight{ position == previous ? ( value >= position ? 1.0f : 0.0f ) : 
                glm::clamp( ( value - previous ) / ( position - previous ), 0.0f, 1.0f ) };
            color = glm::mix( color, settings.mColors[stop], weight );
        }

        return color;
    }

    auto SerializeColorGradient( const ColorGradientSettings &settings ) -> YAML::Node {
        YAML::Node node{};
        node["Enabled"] = settings.mOptions.x != 0;
        node["Source"] = settings.mOptions.y;
        node["Repeat"] = settings.mOptions.w != 0;
        node["Minimum"] = settings.mRange.x;
        node["Maximum"] = settings.mRange.y;
        node["Strength"] = settings.mRange.z;

        for ( core::u32 stop{}; stop < settings.mOptions.z; ++stop ) {
            YAML::Node key{};
            key["Position"] = settings.mPositions[stop / 4][stop % 4];
            for ( core::u32 channel{}; channel < 4; ++channel ) {
                key["Color"].push_back( settings.mColors[stop][channel] );
            }

            node["Stops"].push_back( key );
        }

        return node;
    }

    auto DeserializeColorGradient( const YAML::Node &node, ColorGradientSettings settings ) -> ColorGradientSettings {
        if ( !node ) {
            return settings;
        }

        settings.mOptions.x = node["Enabled"].as<bool>( settings.mOptions.x != 0 );
        settings.mOptions.y = node["Source"].as<core::u32>( settings.mOptions.y );
        settings.mOptions.w = node["Repeat"].as<bool>( settings.mOptions.w != 0 );
        settings.mRange.x = node["Minimum"].as<core::f32>( settings.mRange.x );
        settings.mRange.y = node["Maximum"].as<core::f32>( settings.mRange.y );
        settings.mRange.z = node["Strength"].as<core::f32>( settings.mRange.z );

        if ( const auto stops{ node["Stops"] } ) {
            if ( !stops.IsSequence() || stops.size() < 2 || stops.size() > kColorGradientStops ) {
                MKT_THROW_INVALID_ARGUMENT( "A color gradient needs between two and eight stops." );
            }
            settings.mOptions.z = core::as<core::u32>( stops.size() );
            for ( core::u32 stop{}; stop < settings.mOptions.z; ++stop ) {
                settings.mPositions[stop / 4][stop % 4] = stops[stop]["Position"].as<core::f32>();
                if ( !stops[stop]["Color"].IsSequence() || stops[stop]["Color"].size() != 4 ) {
                    MKT_THROW_INVALID_ARGUMENT( "Gradient stop colors need four channels." );
                }
                for ( core::u32 channel{}; channel < 4; ++channel ) {
                    settings.mColors[stop][channel] = stops[stop]["Color"][channel].as<core::f32>();
                }
            }
        }

        SanitizeColorGradient( settings );
        
        return settings;
    }

}// namespace mikoto::material
