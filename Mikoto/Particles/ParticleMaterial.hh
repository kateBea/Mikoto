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

#ifndef MIKOTO_PARTICLES_PARTICLE_MATERIAL_HH
#define MIKOTO_PARTICLES_PARTICLE_MATERIAL_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Assets/AssetLoadRegistry.hh>
#include <Assets/AssetTexture.hh>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>
#include <Filesystem/Path.hh>

#include <Material/ColorGradient.hh>
#include <Material/Material.hh>
#include <Material/Graph/MaterialGraphState.hh>

namespace mikoto::particles {

    /** How a particle material starts. */
    struct ParticleMaterialDescription {
        core::float4 mColor{ 1.0f };
        eastl::string mName{ "ParticleMaterial" };
        bool mBloomEnabled{};
        core::f32 mBloomIntensity{ 4.0f };
    };

    /** What particles look like: color, texture, blending and glow. */
    class ParticleMaterial final : public material::IMaterial {
    public:
        explicit ParticleMaterial( eastl::string_view name = "ParticleMaterial" );
        explicit ParticleMaterial( const ParticleMaterialDescription &description );

        ParticleMaterial( const ParticleMaterial &other );

        auto ApplyGraph() -> void override;

        auto SetBloomEnabled( bool enabled ) -> void;
        auto SetColor( const core::float4 &value ) -> void;
        auto SetBloomIntensity( core::f32 intensity ) -> void;
        auto SetName( eastl::string_view newName ) -> void override;
        auto SetTexture( asset::AssetHandle<asset::Texture> texture ) -> void;

        auto SetCompressionEnabled( bool enabled ) -> void override;
        auto SetColorGradient( const material::ColorGradientSettings &settings ) -> void;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        auto Deserialize( const filesystem::Path &filename ) -> void override;
        auto Serialize( const filesystem::Path &filename ) const -> void override;

        MKT_NODISCARD auto IsBloomEnabled() const -> bool;
        MKT_NODISCARD auto GetBloomIntensity() const -> core::f32;
        MKT_NODISCARD auto GetColor() const -> const core::float4 &;
        MKT_NODISCARD auto GetTexturePath() const -> filesystem::Path;
        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;
        MKT_NODISCARD auto GetTexture() const -> renderer::rhi::TextureHandle;
        MKT_NODISCARD auto GetColorGradient() const -> const material::ColorGradientSettings &;

        MKT_NODISCARD auto GetName() const -> const eastl::string & override;

        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path &;

        MKT_NODISCARD auto GetGraph() -> material::graph::MaterialGraphState * override;
        MKT_NODISCARD auto GetGraph() const -> const material::graph::MaterialGraphState * override;

    private:
        // [Internal usage]
        auto RestoreProperties( const yaml::Node &node ) -> void;

        MKT_NODISCARD auto SerializeProperties( bool includeGraph = true ) const -> yaml::Node;

    private:
        eastl::string mName{};
        material::ColorGradientSettings mColorGradient{ .mOptions = core::uint4{ 0u, 5u, 2u, 0u } };
        core::float4 mColor{ 1.0f };
        bool mBloomEnabled{};
        core::f32 mBloomIntensity{ 4.0f };
        material::graph::MaterialGraphState mGraph{ material::graph::MaterialDomain::eParticle };

        // The bilboarded texture.
        asset::AssetHandle<asset::Texture> mTexture{};

        mutable filesystem::Path mSourcePath{};
    };

    using ParticleMaterialHandle = core::Ref<ParticleMaterial>;
}// namespace mikoto::particles
#endif
