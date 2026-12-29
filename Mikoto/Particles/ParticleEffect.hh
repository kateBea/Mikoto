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

#ifndef MIKOTO_PARTICLES_PARTICLE_EFFECT_HH
#define MIKOTO_PARTICLES_PARTICLE_EFFECT_HH

#include <EASTL/span.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Assets/Asset.hh>

#include <Core/YamlParser.hh>

#include <Particles/ParticleEmitter.hh>
#include <Particles/ParticleUserParameters.hh>

namespace mikoto::particles {

    /** Which effect to load. */
    struct ParticleEffectLoadDescription {
        filesystem::Path mPath{};
        asset::LoadPriority mPriority{ asset::LoadPriority::eNormal };
    };

    // TODO: Like other assets impleemtn serialization interface (ISerializable)
    // as all assets can be serialized to disk and deserialized from disk.
    /** Emitters that belong together and the parameters they share, saved in a file. */
    class ParticleEffect final : public core::ReferenceCounted<ParticleEffect> {
    public:
        using Description = ParticleEffectLoadDescription;
        static constexpr asset::AssetType kType{ asset::AssetType::eParticle };

    public:
        explicit ParticleEffect( eastl::vector<ParticleEmitterHandle> emitters, eastl::vector<ParticleUserParameter> parameters = {} );

        /** Writes the effect file; save through AssetRegistryService::Save so loaded copies refresh. */
        auto Save( const filesystem::Path& path ) const -> void;

        auto Serialize( yaml::Emitter& out, const filesystem::Path& effectFile = {} ) const -> void;

        MKT_NODISCARD auto GetResidentMemoryUsage() const -> asset::AssetMemoryUsage;
        MKT_NODISCARD auto GetEmitters() const -> const eastl::vector<ParticleEmitterHandle>&;

        /** What the effect exposes to components and scripts. */
        MKT_NODISCARD auto GetParameters() const -> const eastl::vector<ParticleUserParameter>&;
        MKT_NODISCARD auto FindParameter( eastl::string_view name ) const -> const ParticleUserParameter*;

        /** The emitters to simulate: linked module values replaced by their user parameters',
         * from @p overrides where they name one. Emitters without links come back as they are.
         */
        MKT_NODISCARD auto ResolveEmitters( eastl::span<const ParticleParameterOverride> overrides = {} ) const -> eastl::vector<ParticleEmitterHandle>;

        MKT_NODISCARD static auto Deserialize( const yaml::Node& node, const filesystem::Path& effectFile = {} ) -> core::Ref<ParticleEffect>;

    private:
        eastl::vector<ParticleEmitterHandle> mEmitters{};
        eastl::vector<ParticleUserParameter> mParameters{};
    };

    using ParticleEffectHandle = core::Ref<ParticleEffect>;
}// namespace mikoto::particles
#endif// MIKOTO_PARTICLES_PARTICLE_EFFECT_HH
