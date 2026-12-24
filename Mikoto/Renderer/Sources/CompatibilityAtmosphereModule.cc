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

#include <numbers>

#include <EASTL/array.h>

#include <glm/common.hpp>
#include <glm/trigonometric.hpp>

#include <Core/Profiler.hh>

#include <Scene/World.hh>

#include <Renderer/Core/AtmosphereParameters.hh>
#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphTask.hh>
#include <Renderer/CompatibilityRenderer/CompatibilityPassResources.hh>
#include <Renderer/CompatibilityRenderer/Passes/CompatibilityAtmosphereModule.hh>

namespace mikoto::renderer {
    // Match CompatibilityAtmosphere_Frag.slang.
    enum class CompatibilityAtmosphereStage : core::u32 {
        eTransmittance,
        eScattering,
        eSky,
        eCount,
    };

    // The table sizes match Atmosphere_Common.slang.
    static constexpr eastl::array<rhi::Extent2D, static_cast<core::usize>( CompatibilityAtmosphereStage::eCount )> kStageSizes{ {
        { .mWidth = 256, .mHeight = 64 },
        { .mWidth = 32, .mHeight = 32 },
        { .mWidth = 512, .mHeight = 256 },
    } };

    // The brightest value the panorama and the sun's disk hold, inside FP16 ( kAtmosMaxRadiance ).
    static constexpr core::f32 kMaxRadiance{ 60000.0f };
    static constexpr core::f32 kMinimumSolidAngle{ 1.0e-6f };

    struct alignas( 16 ) CompatibilityAtmosphereParameters {
        AtmosphereData mAtmosphere{};
        core::uint2 mSize{};
        core::u32 mStage{};
        core::u32 mPadding{};
    };

    MKT_NODISCARD static auto CreateAtmosphereTarget( FrameGraph &graph, eastl::string_view name,
        CompatibilityAtmosphereStage stage ) -> FGTextureHandle {
        const auto size{ kStageSizes[core::as<core::usize>( stage )] };

        return graph.Create( FGTextureDescription{}
            .SetName( name )
            .SetWidth( size.mWidth )
            .SetHeight( size.mHeight )
            .SetFormat( kCompatibilitySceneFormat )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
    }

    auto CompatibilityAtmosphereModule::Register( FrameGraph &graph, CompatibilityTargets &targets ) -> void {
        MKT_BEGIN_PROFILER();

        using enum CompatibilityAtmosphereStage;

        // A new graph has empty tables: everything is drawn again.
        mReady = false;

        targets.mAtmosphereTransmittance = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereTransmittance", eTransmittance );
        targets.mAtmosphereScattering = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereScattering", eScattering );
        targets.mAtmosphereSky = CreateAtmosphereTarget( graph, "Compatibility.AtmosphereSky", eSky );

        mPipeline = CreateCompatibilityFullscreenPipeline( graph, "Compatibility.AtmospherePipeline",
            "../compatibility/slang/CompatibilityAtmosphere_Frag.slang", kCompatibilitySceneFormat, true );

        RegisterPass( graph, targets, kTransmittancePass, targets.mAtmosphereTransmittance, eTransmittance );
        RegisterPass( graph, targets, kScatteringPass, targets.mAtmosphereScattering, eScattering );
        RegisterPass( graph, targets, kSkyPass, targets.mAtmosphereSky, eSky );
    }

    auto CompatibilityAtmosphereModule::RegisterPass( FrameGraph &graph, const CompatibilityTargets &targets, eastl::string_view name,
        FGTextureHandle output, CompatibilityAtmosphereStage stage ) -> void {
        using enum CompatibilityAtmosphereStage;

        // A stage reads the tables of the stages before it.
        const auto transmittance{ stage > eTransmittance ? targets.mAtmosphereTransmittance : targets.mFallback };
        const auto scattering{ stage > eScattering ? targets.mAtmosphereScattering : targets.mFallback };
        auto task{ FGTask::Raster( name ) };
        task.Samples( transmittance );

        // The first stage has the fallback in both slots; one pass declares a texture once.
        if ( stage > eTransmittance ) {
            task.Samples( scattering );
        }

        graph.AddTask( task
            .ColorAttachment( output )
            .Executes( [this, output, transmittance, scattering, stage, sampler = targets.mClampSampler]( RasterContext &context ) {
                const auto size{ kStageSizes[core::as<core::usize>( stage )] };
                BeginCompatibilityTarget( context, output, {}, size );
                context.Bind( mPipeline );
                context.BindConstants( kFullscreenParameterSlot, CompatibilityAtmosphereParameters{
                    .mAtmosphere = mData,
                    .mSize = { size.mWidth, size.mHeight },
                    .mStage = core::as<core::u32>( stage ),
                } );
                context.BindTexture( kFullscreenSourceSlot, transmittance );
                context.BindSampler( kFullscreenSamplerSlot, sampler );
                context.BindTexture( kFullscreenExtraSourceSlot, scattering );
                context.Draw( kFullscreenTriangleVertexCount );
                context.EndRender();
            } ) );
        graph.SetExecutionPolicy( name, FGExecutionPolicy::eOnWake );
        graph.DisablePass( name );
    }

    auto CompatibilityAtmosphereModule::Prepare( FrameGraph &graph, const scene::World *world ) -> void {
        MKT_BEGIN_PROFILER();

        mEnabled = world && world->GetEnvironmentLightingSource() == scene::EnvironmentLightingSource::eAtmosphere;
        mSunLight.reset();

        if ( !mEnabled ) {
            return;
        }

        auto settings{ world->GetAtmosphereSettings() };
        settings.Sanitize();

        const auto sun{ FindAtmosphereSun( *world, settings ) };
        const auto data{ MakeAtmosphereData( settings, sun ) };
        const bool mediumChanged{ !mReady || !IsSameAtmosphereMedium( settings, mSettings ) };
        const bool skyChanged{ mediumChanged || core::float3{ data.mSunDirection } != core::float3{ mData.mSunDirection } ||
                               data.mSunIlluminance != mData.mSunIlluminance };

        mSunLight = sun.mLight;
        mSettings = settings;
        mData = data;
        mReady = true;

        if ( mediumChanged ) {
            graph.EnablePass( kTransmittancePass );
            graph.EnablePass( kScatteringPass );
        }

        if ( skyChanged ) {
            graph.EnablePass( kSkyPass );
            mSunTransmittance = GetGroundSunTransmittance( mData );
            ++mRevision;
        }
    }

    auto CompatibilityAtmosphereModule::GetSunRadiance() const -> core::float3 {
        const core::f32 radius{ glm::sin( mData.mSunDirection.w ) };
        const core::f32 solidAngle{ glm::max( std::numbers::pi_v<core::f32> * radius * radius, kMinimumSolidAngle ) };
        const core::float3 radiance{ core::float3{ mData.mSunIlluminance } * mSunTransmittance / solidAngle };
        return glm::min( radiance, core::float3{ kMaxRadiance } );
    }
}// namespace mikoto::renderer
