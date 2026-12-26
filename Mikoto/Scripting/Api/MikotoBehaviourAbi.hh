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


#ifndef MIKOTO_BEHAVIOUR_ABI_HH
#define MIKOTO_BEHAVIOUR_ABI_HH

// The C ABI between the engine and a native script module ( one library per project, built
// from its C++ scripts ). The engine includes only this; modules include MikotoScript.hh.

#include <cstdint>

#include "MikotoScriptAbi.g.hh"

#if defined( _WIN32 )
#define MKT_MODULE_EXPORT extern "C" __declspec( dllexport )
#else
#define MKT_MODULE_EXPORT extern "C" __attribute__( ( visibility( "default" ) ) )
#endif

namespace mikoto::scripting::abi {

    /** One behaviour class of a module, as MikotoHeaderTool's reflection describes it. */
    struct BehaviourClassEntry {
        const char *mName{};

        /** The class for the editor, as JSON in BehaviourSchema.hh's form, with the defaults. */
        const char *mSchema{};

        /** Bit i: the class overrides BehaviourMessage i. */
        std::uint64_t mMessages{};

        std::int32_t mExecutionOrder{};
        std::uint8_t mExecuteInEditMode{};

        /** The module's own description of the class, passed back to mCreate. */
        const void *mContext{};

        // An instance of @p entry's class with the saved fields ( JSON ) applied; null when it
        // failed ( logged ).
        void *( *mCreate )( const BehaviourClassEntry *entry, const ActorRef *reference, const char *fields ){};
        void ( *mDestroy )( void *instance ){};

        // argument: the message's parameter, an ActorRef for objects or the value's struct.
        void ( *mSend )( void *instance, std::uint32_t message, const void *argument ){};

        /** Saved field values for a running instance ( Inspector edits in Play ). */
        void ( *mSetFields )( void *instance, const char *fields ){};

        /** The instance's fields as JSON, for hot reload; valid until the next call. */
        const char *( *mCaptureFields )( void *instance ){};

        /** Calls one of its reflected functions with a JSON array; gives the result as JSON, valid until the next call,
         * or null when there is no such function, when the arguments don't fit or when it failed ( logged ).
         */
        const char *( *mInvoke )( void *instance, const char *function, const char *arguments ){};
    };

    /** What MikotoGetBehaviourModule returns; the engine refuses another size or API hash. */
    struct BehaviourModule {
        std::uint32_t mSize{ sizeof( BehaviourModule ) };
        std::uint64_t mApiHash{ kApiHash };
        std::uint32_t mClassCount{};
        const BehaviourClassEntry *mClasses{};

        /** Resumes the coroutines of @p world due at @p tick ( BehaviourTick ); 1 when any ran. */
        std::int32_t ( *mTick )( std::uint64_t world, std::uint32_t tick ){};
    };

    /** The export's name and type. */
    inline constexpr const char *kBehaviourModuleExport{ "MikotoGetBehaviourModule" };
    using GetBehaviourModuleFunction = const BehaviourModule *( * )( const ScriptApi *api );

}// namespace mikoto::scripting::abi

#endif// MIKOTO_BEHAVIOUR_ABI_HH
