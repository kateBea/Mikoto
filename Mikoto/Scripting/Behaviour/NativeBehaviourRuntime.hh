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

#ifndef MIKOTO_SCRIPTING_NATIVE_BEHAVIOUR_RUNTIME_HH
#define MIKOTO_SCRIPTING_NATIVE_BEHAVIOUR_RUNTIME_HH

#include <EASTL/shared_ptr.h>
#include <EASTL/unique_ptr.h>

#include <Scripting/Behaviour/BehaviourRuntime.hh>

namespace mikoto::scripting {

    struct NativeModule;
    struct NativeModules;

    /**
     * C++ behaviours: classes of a project's script module ( the slot's source: the library
     * ScriptBuilder builds from the project's C++ scripts, with MikotoHeaderTool's
     * reflection ), found by name. A module loads once for every world. When its file changes,
     * Reload loads the new build beside the old one; instances keep the module they came from
     * until the behaviour system recreates them, so the old one unloads with its last instance.
     */
    class NativeBehaviourRuntime final : public IBehaviourRuntime {
    public:
        NativeBehaviourRuntime();

        auto EndSession( scene::World &world ) -> void override;
        auto BeginSession( scene::World &world ) -> void override;

        auto Reload() -> void override;
        auto Tick( scene::World &world, BehaviourTick tick ) -> bool override;

        MKT_NODISCARD auto GetLanguage() const -> ScriptLanguage override;

        MKT_NODISCARD auto GetGeneration() const -> core::u64 override;

        MKT_NODISCARD auto ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> override;
        MKT_NODISCARD auto Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> override;
        MKT_NODISCARD auto Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> override;

        ~NativeBehaviourRuntime() override;

    private:
        // [Internal usage]

        /** The newest load of @p source, loading it the first time; null when it failed. */
        MKT_NODISCARD auto GetModule( const filesystem::Path &source ) -> eastl::shared_ptr<NativeModule>;

    private:
        eastl::unique_ptr<NativeModules> mModules;
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_NATIVE_BEHAVIOUR_RUNTIME_HH
