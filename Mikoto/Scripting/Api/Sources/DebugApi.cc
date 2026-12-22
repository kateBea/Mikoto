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

#include <cmath>

#include <EASTL/array.h>

#include <glm/gtc/constants.hpp>

#include <Engine/RuntimeConsole.hh>

#include <Scene/World.hh>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // The Console's filter for script output, whichever language wrote it.
    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // Segments per circle of DrawSphere: smooth at the sizes triggers usually have.
    static constexpr core::u32 kSphereSegments{ 32 };

    // A box has 8 corners; corner bit k set means +half along axis k.
    static constexpr core::u32 kBoxCorners{ 8 };
    static constexpr core::u32 kBoxAxes{ 3 };

    static auto Write( engine::ConsoleLogLevel level, eastl::string_view message ) -> void {
        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            console->AddLog( level, message, kConsoleCategory );
        }
    }

    auto Debug::Log( eastl::string_view message ) -> void {
        Write( engine::ConsoleLogLevel::eInfo, message );
    }

    auto Debug::LogWarning( eastl::string_view message ) -> void {
        Write( engine::ConsoleLogLevel::eWarning, message );
    }

    auto Debug::LogError( eastl::string_view message ) -> void {
        Write( engine::ConsoleLogLevel::eError, message );
    }

    template<glm::length_t Length, glm::qualifier Qualifier>
    static auto IsFinite( const glm::vec<Length, core::f32, Qualifier> &value ) -> bool {
        for ( glm::length_t axis{}; axis < Length; ++axis ) {
            if ( !std::isfinite( value[axis] ) ) {
                return false;
            }
        }

        return true;
    }

    // Lines go to the current world's list, timed in its gameplay clock; a built game draws none.
    static auto AddLine( const core::float3 &from, const core::float3 &to, const core::float4 &color, core::f32 duration ) -> void {
        if ( !ProjectScripts::IsEditor() || !IsFinite( from ) || !IsFinite( to ) ) {
            return;
        }

        auto &world{ ScriptContext::RequireCurrent() };
        const auto &time{ world.GetTime() };
        world.GetDebugDraw().AddLine( from, to, color, std::isfinite( duration ) ? duration : 0.0f, time.mSimulationTime, time.mFrame );
    }

    auto Debug::DrawLine( const core::float3 &start, const core::float3 &end, const core::float4 &color, core::f32 duration ) -> void {
        AddLine( start, end, color, duration );
    }

    auto Debug::DrawRay( const core::float3 &start, const core::float3 &direction, const core::float4 &color, core::f32 duration ) -> void {
        AddLine( start, start + direction, color, duration );
    }

    auto Debug::DrawBox( const core::float3 &center, const core::float3 &size, const core::quat &rotation, const core::float4 &color, core::f32 duration ) -> void {
        const auto half{ size * 0.5f };
        const auto turn{ glm::normalize( rotation ) };
        eastl::array<core::float3, kBoxCorners> corners{};

        for ( core::u32 corner{}; corner < kBoxCorners; ++corner ) {
            const core::float3 local{ ( corner & 1u ) ? half.x : -half.x, ( corner & 2u ) ? half.y : -half.y, ( corner & 4u ) ? half.z : -half.z };
            corners[corner] = center + turn * local;
        }

        // Each edge joins a corner to the one that differs in a single axis, taken once.
        for ( core::u32 corner{}; corner < kBoxCorners; ++corner ) {
            for ( core::u32 axis{}; axis < kBoxAxes; ++axis ) {
                const auto bit{ 1u << axis };

                if ( ( corner & bit ) == 0 ) {
                    AddLine( corners[corner], corners[corner | bit], color, duration );
                }
            }
        }
    }

    auto Debug::DrawSphere( const core::float3 &center, core::f32 radius, const core::float4 &color, core::f32 duration ) -> void {
        // One circle in each axis plane:  p( t ) = center + radius ( cos t u + sin t v ).
        constexpr eastl::array<eastl::array<core::float3, 2>, kBoxAxes> planes{ {
            { core::float3{ 1, 0, 0 }, core::float3{ 0, 1, 0 } },
            { core::float3{ 0, 1, 0 }, core::float3{ 0, 0, 1 } },
            { core::float3{ 0, 0, 1 }, core::float3{ 1, 0, 0 } },
        } };
        const auto step{ glm::two_pi<core::f32>() / core::f32{ kSphereSegments } };

        for ( const auto &[u, v]: planes ) {
            for ( core::u32 segment{}; segment < kSphereSegments; ++segment ) {
                const auto a{ step * core::f32( segment ) };
                const auto b{ step * core::f32( segment + 1 ) };
                AddLine( center + radius * ( std::cos( a ) * u + std::sin( a ) * v ), center + radius * ( std::cos( b ) * u + std::sin( b ) * v ), color, duration );
            }
        }
    }

}// namespace mikoto::scripting::api
