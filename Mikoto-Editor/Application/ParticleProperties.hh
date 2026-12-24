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

#ifndef MIKOTO_APPLICATION_PARTICLE_PROPERTIES_HH
#define MIKOTO_APPLICATION_PARTICLE_PROPERTIES_HH

#include <EASTL/optional.h>
#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleSimulatorComponent.hh>
#include <Particles/ParticleUserParameters.hh>

namespace mikoto::editor {

    MKT_NODISCARD auto BeginParticleSettingsRows( core::cstr id ) -> bool;
    MKT_NODISCARD auto ParticleControlRow( core::cstr key ) -> eastl::string;

    /** A part of an emitter the editor can point at: the particle graph selects one, the properties open it. */
    struct ParticleItem {
        /** What kind of thing is selected. */
        enum class Kind : core::u8 {
            eEmitter,
            eStage,
            eModule,
            eRenderer,
        };

        Kind mKind{};
        particles::ParticleStage mStage{};
        core::u32 mModule{};

        auto operator==( const ParticleItem &other ) const -> bool = default;
    };

    /** A user parameter that got another name, or was removed ( no new name ): links follow it. */
    struct ParticleParameterRename {
        eastl::string mFrom{};
        eastl::string mTo{};
    };

    /** The effect's user parameters: add, name, kind, default, range, remove.
     * @param rename Set when module links must follow a new name or a removal ( RenameParticleLinks ).
     */
    auto DrawParticleUserParameters( eastl::vector<particles::ParticleUserParameter> &parameters, eastl::optional<ParticleParameterRename> &rename ) -> bool;

    /** An actor's own values for its effect's user parameters, each with a button back to the default. */
    auto DrawParticleOverrides( particles::ParticleSimulatorComponent &simulator ) -> void;

    /** Points the description's links at the new name, or drops them when it is empty.
     * @return True when a link changed.
     */
    auto RenameParticleLinks( particles::ParticleEmitterDescription &description, const ParticleParameterRename &rename ) -> bool;

    /** Shared by the particle workspace and the inspector: emitter properties and the four module stacks.
     * @param parameters The effect's user parameters, which module values can link to.
     * @param focus Opens that section ( and module ) and scrolls it into view, for one frame.
     */
    auto DrawParticleEmitterDescription( particles::ParticleEmitterDescription &description, eastl::span<const particles::ParticleUserParameter> parameters,
        const ParticleItem *focus = nullptr ) -> bool;
    auto DrawParticleEmitterMaterial( particles::ParticleMaterialHandle& material, bool readOnly ) -> bool;

    auto DrawParticleMaterial( particles::ParticleMaterial& material ) -> bool;

}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_PARTICLE_PROPERTIES_HH
