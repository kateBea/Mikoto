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
#include <string>

#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>

#include <Logging/Logger.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptApiBridge.hh>

namespace mikoto::scripting::api {

    auto CopyString( const eastl::string &text, char *buffer, std::uint32_t capacity, std::uint32_t *length ) -> void {
        *length = static_cast<std::uint32_t>( text.size() );

        if ( buffer == nullptr || capacity == 0 ) {
            return;
        }

        const auto copied{ eastl::min<std::uint32_t>( *length, capacity - 1 ) };
        eastl::copy_n( text.data(), copied, buffer );
        buffer[copied] = '\0';
    }

    auto CopyBytes( const eastl::vector<core::ubyte> &bytes, void *buffer, std::uint32_t capacity, std::uint32_t *length ) -> void {
        *length = static_cast<std::uint32_t>( bytes.size() );

        if ( buffer != nullptr && capacity != 0 ) {
            std::memcpy( buffer, bytes.data(), eastl::min( *length, capacity ) );
        }
    }

    auto CopyList( const eastl::vector<scene::Actor *> &actors, abi::ActorRef *buffer, std::uint32_t capacity, std::uint32_t *count ) -> void {
        *count = static_cast<std::uint32_t>( actors.size() );

        for ( std::uint32_t index{}; buffer != nullptr && index < eastl::min( *count, capacity ); ++index ) {
            buffer[index] = MakeRef( actors[index] );
        }
    }

    auto ResolveOptional( const abi::ActorRef *reference ) -> scene::Actor * {
        if ( reference == nullptr || reference->mActor == 0 ) {
            return nullptr;
        }

        auto *world{ ScriptContext::FindWorld( reference->mWorld ) };
        return world ? world->FindByID( reference->mActor ) : nullptr;
    }

    auto RequireActor( const abi::ActorRef &reference ) -> scene::Actor & {
        auto *actor{ ResolveOptional( &reference ) };

        if ( actor == nullptr ) {
            ThrowScriptError( "the actor is gone ( destroyed, or its world closed )" );
        }

        return *actor;
    }

    auto MakeRef( const scene::Actor *actor ) -> abi::ActorRef {
        if ( actor == nullptr ) {
            return {};
        }

        return { .mWorld = ScriptContext::GetWorldId( ScriptContext::RequireCurrent() ), .mActor = ScriptContext::GetActorId( *actor ) };
    }

    // A script that fails every frame would flood the Console: each distinct message is logged
    // once per run of the editor.
    auto ReportFailure( const char *member, const char *message ) -> std::int32_t {
        static ankerl::unordered_dense::set<std::string> sReported{};
        auto text{ std::string{ member } + ": " + message };

        if ( sReported.insert( text ).second ) {
            MKT_CORE_LOGGER_ERROR( "Script API: {}", text.c_str() );
        }

        return abi::kFailed;
    }

}// namespace mikoto::scripting::api
