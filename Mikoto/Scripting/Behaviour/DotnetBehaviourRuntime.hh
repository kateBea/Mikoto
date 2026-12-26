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

#ifndef MIKOTO_SCRIPTING_DOTNET_BEHAVIOUR_RUNTIME_HH
#define MIKOTO_SCRIPTING_DOTNET_BEHAVIOUR_RUNTIME_HH

#include <cstdint>
#include <filesystem>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scripting {

    /** BehaviourHost.cs's BehaviourClassAbi. */
    struct DotnetBehaviourClass {
        core::u64 mMessages{};
        core::i32 mExecutionOrder{};
        core::u8 mExecuteInEditMode{};
    };

    /** BehaviourHost.cs's BehaviourHostTable: the managed entry points, filled by Bind. */
    struct DotnetBehaviourHost {
        static constexpr core::u32 kVersion{ 5 };

        core::u32 mSize{ sizeof( DotnetBehaviourHost ) };
        core::u32 mHostVersion{ kVersion };
        void ( *mEndSession )( core::u64 world ){};
        core::i32 ( *mDescribe )( core::u64 world, const char *assembly, const char *className, DotnetBehaviourClass *info ){};
        std::intptr_t ( *mCreate )( core::u64 world, const char *assembly, const char *className, const abi::ActorRef *reference, const char *fields ){};
        void ( *mSend )( std::intptr_t instance, core::u32 message, const void *argument ){};
        void ( *mRelease )( std::intptr_t instance ){};
        core::i32 ( *mTick )( core::u64 world, core::u32 tick ){};
        char *( *mListClasses )( const char *assembly ){};
        void ( *mFreeText )( char *text ){};
        void ( *mSetFields )( std::intptr_t instance, const char *fields ){};
        char *( *mCaptureFields )( std::intptr_t instance ){};
        void ( *mReloadAssemblies )(){};
        char *( *mInvoke )( std::intptr_t instance, const char *method, const char *arguments ){};
    };

    /**
     * C# behaviours: classes deriving from Mikoto.Behaviour in a project's script assembly
     * ( the slot's source ), found by their full name. Mikoto.ScriptCore's BehaviourHost loads
     * each world's assemblies in a collectible context and finds messages by name, as Unity does.
     */
    class DotnetBehaviourRuntime final : public IBehaviourRuntime {
    public:
        auto EndSession( scene::World &world ) -> void override;
        auto BeginSession( scene::World &world ) -> void override;
        auto Tick( scene::World &world, BehaviourTick tick ) -> bool override;

        auto Reload() -> void override;

        MKT_NODISCARD auto GetLanguage() const -> ScriptLanguage override;

        MKT_NODISCARD auto GetGeneration() const -> core::u64 override;
        MKT_NODISCARD auto ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> override;
        MKT_NODISCARD auto Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> override;
        MKT_NODISCARD auto Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> override;

    private:
        // [Internal types]

        /** An assembly's classes as last read, kept until the file changes. */
        struct ClassList {
            std::filesystem::file_time_type mWritten{};
            eastl::vector<BehaviourSchema> mClasses{};
        };

    private:
        // [Internal usage]

        /** Notes the assembly's write time the first time a world uses it ( hot reload ). */
        auto Track( const eastl::string &assembly ) -> void;

        /** Binds BehaviourHost once; false when .NET or the host is unavailable. */
        MKT_NODISCARD auto Bind() -> bool;

    private:
        DotnetBehaviourHost mHost{};
        ankerl::unordered_dense::map<eastl::string, ClassList> mClassLists{};

        // The assemblies worlds run, with their write times when loaded.
        ankerl::unordered_dense::map<eastl::string, std::filesystem::file_time_type> mAssemblies{};
        core::u64 mGeneration{};
        bool mAttempted{};
        bool mBound{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_DOTNET_BEHAVIOUR_RUNTIME_HH
