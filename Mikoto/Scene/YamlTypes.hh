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

#ifndef MIKOTO_SCENE_YAML_TYPES_HH
#define MIKOTO_SCENE_YAML_TYPES_HH

// Vectors and matrices in scene documents.

#include <initializer_list>

#include <yaml-cpp/yaml.h>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

namespace YAML {
    template<>
    struct convert<mikoto::core::float3> {
        static auto encode( const mikoto::core::float3 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float3 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != mikoto::core::float3::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::float3::type::value_type>();
            rhs.y = node[1].as<mikoto::core::float3::type::value_type>();
            rhs.z = node[2].as<mikoto::core::float3::type::value_type>();

            return true;
        }
    };

    /** Large-world positions: three doubles. Also reads positions written as floats. */
    template<>
    struct convert<mikoto::core::double3> {
        static auto encode( const mikoto::core::double3 &rhs ) -> Node {
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::double3 &rhs ) -> bool {
            if ( !node.IsSequence() || node.size() != mikoto::core::double3::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::f64>();
            rhs.y = node[1].as<mikoto::core::f64>();
            rhs.z = node[2].as<mikoto::core::f64>();

            return true;
        }
    };

    template<>
    struct convert<mikoto::core::float4> {
        static auto encode( const mikoto::core::float4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            node.push_back( rhs.w );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != glm::vec4::length() ) {
                return false;
            }

            rhs.x = node[0].as<mikoto::core::float4::type::value_type>();
            rhs.y = node[1].as<mikoto::core::float4::type::value_type>();
            rhs.z = node[2].as<mikoto::core::float4::type::value_type>();
            rhs.w = node[3].as<mikoto::core::float4::type::value_type>();

            return true;
        }
    };

    template<>
    struct convert<mikoto::core::float4x4> {
        static auto encode( const mikoto::core::float4x4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs[0] );
            node.push_back( rhs[1] );
            node.push_back( rhs[2] );
            node.push_back( rhs[3] );
            return node;
        }

        static auto decode( const Node &node, mikoto::core::float4x4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != 4 ) {
                return false;
            }

            rhs[0] = node[0].as<mikoto::core::float4>();
            rhs[1] = node[1].as<mikoto::core::float4>();
            rhs[2] = node[2].as<mikoto::core::float4>();
            rhs[3] = node[3].as<mikoto::core::float4>();

            return true;
        }
    };
}// namespace YAML

namespace mikoto::scene {

    inline auto operator<<( YAML::Emitter &out, const mikoto::core::float4 &v ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << v.w << YAML::EndSeq;
        return out;
    }

    inline auto operator<<( YAML::Emitter &out, const mikoto::core::float3 &v ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
        return out;
    }

    /** yaml-cpp writes doubles with max_digits10 ( 17 ) digits, so positions round-trip exactly. */
    inline auto operator<<( YAML::Emitter &out, const mikoto::core::double3 &v ) -> YAML::Emitter & {
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
        return out;
    }

    inline auto operator<<( YAML::Emitter &emitter, const mikoto::core::float4x4 &matrix ) -> YAML::Emitter & {
        MKT_BEGIN_PROFILER();
        emitter << YAML::Flow << YAML::BeginSeq;

        emitter << matrix[0];
        emitter << matrix[1];
        emitter << matrix[2];
        emitter << matrix[3];

        emitter << YAML::EndSeq;
        return emitter;
    }

    inline auto ToYaml( const core::float3 &value ) -> YAML::Node {
        MKT_BEGIN_PROFILER();
        YAML::Node result;
        result.push_back( value.x );
        result.push_back( value.y );
        result.push_back( value.z );
        return result;
    }

    inline auto ReadVector( const YAML::Node &node ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        if ( !node.IsSequence() || node.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( "Expected a three-component vector." );
        }

        core::float3 result{ node[0].as<float>(), node[1].as<float>(), node[2].as<float>() };
        return result;
    }

    inline auto ReadScalar( const YAML::Node &node, float minimum, float maximum ) -> float {
        MKT_BEGIN_PROFILER();
        const float value = node.as<float>();

        if ( value < minimum || value > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Value is out of range." );
        }

        return value;
    }

    inline auto EmitFloats( YAML::Emitter &emitter, std::initializer_list<core::f32> values ) -> void {
        emitter << YAML::Flow << YAML::BeginSeq;

        for ( const auto value: values ) {
            emitter << value;
        }

        emitter << YAML::EndSeq;
    }

    inline auto ReadFloat4( const YAML::Node &node, core::float4 fallback ) -> core::float4 {
        if ( !node || !node.IsSequence() || node.size() != 4 ) {
            return fallback;
        }

        return { node[0].as<core::f32>(), node[1].as<core::f32>(), node[2].as<core::f32>(), node[3].as<core::f32>() };
    }
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_YAML_TYPES_HH
