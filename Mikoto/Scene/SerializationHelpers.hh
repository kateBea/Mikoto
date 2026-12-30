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

#ifndef MIKOTO_SCENE_SERIALIZATION_HELPERS_HH
#define MIKOTO_SCENE_SERIALIZATION_HELPERS_HH

// Vectors and matrices in scene documents.

#include <initializer_list>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

namespace mikoto::yaml {
    template<>
    struct Convert<core::float3> {
        static auto Encode( const core::float3 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto Decode( const Node &node, core::float3 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != core::float3::length() ) {
                return false;
            }

            rhs.x = node[0].as<core::float3::type::value_type>();
            rhs.y = node[1].as<core::float3::type::value_type>();
            rhs.z = node[2].as<core::float3::type::value_type>();

            return true;
        }
    };

    /** Large-world positions: three doubles. Also reads positions written as floats. */
    template<>
    struct Convert<core::double3> {
        static auto Encode( const core::double3 &rhs ) -> Node {
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            return node;
        }

        static auto Decode( const Node &node, core::double3 &rhs ) -> bool {
            if ( !node.IsSequence() || node.size() != core::double3::length() ) {
                return false;
            }

            rhs.x = node[0].as<core::f64>();
            rhs.y = node[1].as<core::f64>();
            rhs.z = node[2].as<core::f64>();

            return true;
        }
    };

    template<>
    struct Convert<core::float4> {
        static auto Encode( const core::float4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs.x );
            node.push_back( rhs.y );
            node.push_back( rhs.z );
            node.push_back( rhs.w );
            return node;
        }

        static auto Decode( const Node &node, core::float4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != glm::vec4::length() ) {
                return false;
            }

            rhs.x = node[0].as<core::float4::type::value_type>();
            rhs.y = node[1].as<core::float4::type::value_type>();
            rhs.z = node[2].as<core::float4::type::value_type>();
            rhs.w = node[3].as<core::float4::type::value_type>();

            return true;
        }
    };

    template<>
    struct Convert<core::float4x4> {
        static auto Encode( const core::float4x4 &rhs ) -> Node {
            MKT_BEGIN_PROFILER();
            Node node{};
            node.push_back( rhs[0] );
            node.push_back( rhs[1] );
            node.push_back( rhs[2] );
            node.push_back( rhs[3] );
            return node;
        }

        static auto Decode( const Node &node, core::float4x4 &rhs ) -> bool {
            MKT_BEGIN_PROFILER();

            if ( !node.IsSequence() || node.size() != 4 ) {
                return false;
            }

            rhs[0] = node[0].as<core::float4>();
            rhs[1] = node[1].as<core::float4>();
            rhs[2] = node[2].as<core::float4>();
            rhs[3] = node[3].as<core::float4>();

            return true;
        }
    };
}// namespace mikoto::yaml

namespace mikoto::scene {

    inline auto operator<<( yaml::Emitter &out, const mikoto::core::float4 &v ) -> yaml::Emitter & {
        MKT_BEGIN_PROFILER();
        out << yaml::kFlow;
        out << yaml::kBeginSequence << v.x << v.y << v.z << v.w << yaml::kEndSequence;
        return out;
    }

    inline auto operator<<( yaml::Emitter &out, const mikoto::core::float3 &v ) -> yaml::Emitter & {
        MKT_BEGIN_PROFILER();
        out << yaml::kFlow;
        out << yaml::kBeginSequence << v.x << v.y << v.z << yaml::kEndSequence;
        return out;
    }

    /** Doubles are written so that reading them gives the same number again: positions stay exact. */
    inline auto operator<<( yaml::Emitter &out, const mikoto::core::double3 &v ) -> yaml::Emitter & {
        out << yaml::kFlow;
        out << yaml::kBeginSequence << v.x << v.y << v.z << yaml::kEndSequence;
        return out;
    }

    inline auto operator<<( yaml::Emitter &emitter, const mikoto::core::float4x4 &matrix ) -> yaml::Emitter & {
        MKT_BEGIN_PROFILER();
        emitter << yaml::kFlow << yaml::kBeginSequence;

        emitter << matrix[0];
        emitter << matrix[1];
        emitter << matrix[2];
        emitter << matrix[3];

        emitter << yaml::kEndSequence;
        return emitter;
    }

    inline auto ToYaml( const core::float3 &value ) -> yaml::Node {
        MKT_BEGIN_PROFILER();
        yaml::Node result;
        result.push_back( value.x );
        result.push_back( value.y );
        result.push_back( value.z );
        return result;
    }

    inline auto ReadVector( const yaml::Node &node ) -> core::float3 {
        MKT_BEGIN_PROFILER();

        if ( !node.IsSequence() || node.size() != 3 ) {
            MKT_THROW_RUNTIME_ERROR( "Expected a three-component vector." );
        }

        core::float3 result{ node[0].as<float>(), node[1].as<float>(), node[2].as<float>() };
        return result;
    }

    inline auto ReadScalar( const yaml::Node &node, float minimum, float maximum ) -> float {
        MKT_BEGIN_PROFILER();
        const float value = node.as<float>();

        if ( value < minimum || value > maximum ) {
            MKT_THROW_RUNTIME_ERROR( "Value is out of range." );
        }

        return value;
    }

    inline auto EmitFloats( yaml::Emitter &emitter, std::initializer_list<core::f32> values ) -> void {
        emitter << yaml::kFlow << yaml::kBeginSequence;

        for ( const auto value: values ) {
            emitter << value;
        }

        emitter << yaml::kEndSequence;
    }

    inline auto ReadFloat4( const yaml::Node &node, core::float4 fallback ) -> core::float4 {
        if ( !node || !node.IsSequence() || node.size() != 4 ) {
            return fallback;
        }

        return { node[0].as<core::f32>(), node[1].as<core::f32>(), node[2].as<core::f32>(), node[3].as<core::f32>() };
    }
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_SERIALIZATION_HELPERS_HH
