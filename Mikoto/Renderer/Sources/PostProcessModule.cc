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

#include <bit>
#include <cstdint>
#include <cstring>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>

#include <ankerl/unordered_dense.h>

#include <glm/gtx/compatibility.hpp>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Profiler.hh>
#include <Core/Exception.hh>
#include <Core/TimeService.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PostProcessModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryCullModule.hh>
#include <Renderer/ForwardRenderer/Passes/DisplayEffectsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>

#include <Scene/World.hh>
#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/SceneCamera.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::renderer::rhi;

    static auto GetMaterialUsesSceneNormal( const material::MaterialGraphProgram& program ) -> bool {
        return eastl::any_of( program.mInstructions.begin(), program.mInstructions.end(), []( const auto& instruction ) {
            return instruction.mOperation.x == core::as<core::u32>( material::MaterialGraphOperation::eWorldNormal );
        } );
    }

    auto PostEffectsPass::GetSceneNormalsRequired( const scene::World* world ) const -> bool {
        if ( !world || mPreviewMaterial ) {
            return false;
        }
        const auto usesNormal{ []( material::MaterialHandle handle ) {
            const auto* material{ dynamic_cast<const material::PostProcessMaterial*>( handle.GetPtr() ) };
            return material && GetMaterialUsesSceneNormal( material->GetGraph()->GetProgram() );
        } };
        for ( const auto [entity, tag, component]: world->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            if ( tag.IsActive() && usesNormal( component.GetMaterial() ) ) {
                return true;
            }
        }
        for ( const auto [entity, tag, component]: world->GetRegistry().view<scene::TagComponent, scene::PostProcessVolumeComponent>().each() ) {
            if ( tag.IsActive() && usesNormal( component.GetMaterial() ) ) {
                return true;
            }
        }
        return false;
    }

    MKT_NODISCARD static auto GetMaterialStage(
        PostProcessModuleInfo& info, 
        material::PostProcessStage stage ) -> PostProcessMaterialStageInfo& {
        return stage == material::PostProcessStage::eBeforeToneMapping
            ? info.mBeforeToneMapping : info.mAfterToneMapping;
    }

    MKT_NODISCARD static auto GetMaterialData( const material::PostProcessMaterial &material,
        core::f32 aspectRatio, const scene::FilmGrainSettings *cameraGrain = nullptr ) -> PostProcessMaterialData {
        const auto &correction{ material.GetColorCorrectionSettings() };
        const auto &grading{ material.GetColorGradingSettings() };
        const auto &grain{ cameraGrain ? *cameraGrain : material.GetFilmGrainSettings() };
        const auto &lens{ material.GetLensDistortionSettings() };
        return PostProcessMaterialData{
            .mTintColor = material.GetTintColor(),
            .mContrast = material.GetContrast(),
            .mSaturation = material.GetSaturation(),
            .mStage = core::as<core::u32>( material.GetStage() ),
            .mGradient = material.GetColorGradient(),
            .mWhiteBalance = core::float4{ correction.mTemperature, correction.mTint, correction.mExposure, correction.mEnabled ? 1.0f : 0.0f },
            .mRed = core::float4{ correction.mRed, 0.0f },
            .mGreen = core::float4{ correction.mGreen, 0.0f },
            .mBlue = core::float4{ correction.mBlue, 0.0f },
            .mSlope = core::float4{ grading.mSlope, 0.0f },
            .mOffset = core::float4{ grading.mOffset, 0.0f },
            .mPower = core::float4{ grading.mPower, 0.0f },
            .mShadows = core::float4{ grading.mShadows, 0.0f },
            .mMidtones = core::float4{ grading.mMidtones, 0.0f },
            .mHighlights = core::float4{ grading.mHighlights, 0.0f },
            .mRanges = grading.mRanges,
            .mGradingControls = core::float4{ grading.mContrast, grading.mVibrance, grading.mSaturation, grading.mEnabled ? 1.0f : 0.0f },
            .mGrainShape = core::float4{ material.IsFilmGrainEnabled() ? grain.mAmount : 0.0f, grain.mRadius, grain.mRadiusVariation, grain.mFilterSigma },
            .mGrainSampling = core::float4{ grain.mChromaticity, grain.mFrameRate, core::as<core::f32>( grain.mSamples ), std::bit_cast<core::f32>( grain.mSeed ) },
            .mLens = GetLensDistortionParameters( lens, aspectRatio ),
        };
    }

    MKT_NODISCARD static auto GetSceneMaterialBloom( const World* scene ) -> const BloomSettings* {
        if ( !scene ) {
            return nullptr;
        }

        const BloomSettings* selected{};
        core::u64 selectedOwner{};

        for ( const auto [entity, tag, component]:
            scene->GetRegistry().view<TagComponent, PostProcessMaterialComponent>().each() ) {
            if ( !tag.IsActive() || ( selected && selectedOwner <= tag.GetGuid() ) ) {
                continue;
            }

            const auto handle{ component.GetMaterial() };
            const auto* material{ dynamic_cast<const material::PostProcessMaterial*>( handle.GetPtr() ) };

            // One HDR bloom chain serves the scene. Use the same entity order as grading.
            if ( material && material->IsBloomEnabled() ) {
                selected = &material->GetBloomSettings();
                selectedOwner = tag.GetGuid();
            }
        }

        return selected;
    }

    MKT_NODISCARD static auto GetViewBloom( const World *scene, const Camera *camera, const BloomSettings &fallback,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes ) -> eastl::optional<BloomSettings> {
        const auto *sceneBloom{ GetSceneMaterialBloom( scene ) };
        auto base{ sceneBloom ? *sceneBloom : fallback };
        BloomSettings blended{};
        blended.mThreshold = 0.0f;
        blended.mIntensity = 0.0f;
        blended.mScatter = 0.0f;
        blended.mRadius = 0.0f;
        float coverage{};
        bool hasVolumes{};
        scene::CollectPostProcessVolumes( scene, camera, volumes );
        for ( const auto &volume: volumes ) {
            const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) };
            if ( !material ) {
                continue;
            }
            const auto &settings{ material->GetBloomSettings() };
            blended.mThreshold += settings.mThreshold * volume.mWeight;
            blended.mIntensity += ( material->IsBloomEnabled() ? settings.mIntensity : 0.0f ) * volume.mWeight;
            blended.mScatter += settings.mScatter * volume.mWeight;
            blended.mRadius += settings.mRadius * volume.mWeight;
            coverage += volume.mWeight;
            hasVolumes |= volume.mWeight > 0.0f;
        }
        if ( !hasVolumes ) {
            return sceneBloom ? eastl::optional<BloomSettings>{ base } : eastl::nullopt;
        }
        const auto remaining{ glm::max( 1.0f - coverage, 0.0f ) };
        blended.mThreshold += base.mThreshold * remaining;
        blended.mIntensity += ( base.mEnabled ? base.mIntensity : 0.0f ) * remaining;
        blended.mScatter += base.mScatter * remaining;
        blended.mRadius += base.mRadius * remaining;
        blended.mEnabled = blended.mIntensity > 0.0f;
        return blended;
    }

    MKT_NODISCARD static auto GetChromaticOffsetPixels( const material::PostProcessMaterial& material ) -> core::float2 {
        if ( !material.IsChromaticAberrationEnabled() ) {
            return {};
        }

        const auto& settings{ material.GetChromaticAberrationSettings() };
        const auto radians{ glm::radians( settings.mDirection ) };
        const core::float2 direction{ glm::cos( radians ), glm::sin( radians ) };
        return direction * ( settings.mIntensity / glm::max( glm::abs( direction.x ), glm::abs( direction.y ) ) );
    }

    static auto CollectPostProcessMaterials( 
        const World* scene,
        const Camera *camera,
        material::PostProcessStage stage,
        core::f32 aspectRatio,
        eastl::vector<PostProcessMaterialData> &materials, core::float2 &chromaticOffsetPixels,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes, CommandContext& context, MaterialGraphPayload& payload ) -> void
    {
        materials.clear();
        chromaticOffsetPixels = {};

        if ( !scene ) {
            return;
        }

        struct Item {
            const material::PostProcessMaterial* mMaterial{};
            core::u64 mEntity{};
            const scene::FilmGrainSettings *mGrain{};
        };

        // Most views have a handful of scene effects. Keep their ordering
        // scratch on the stack, with overflow available for larger stacks.
        eastl::fixed_vector<Item, 16> items{};

        for ( const auto [entity, tag, component]:
            scene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            const auto handle{ component.GetMaterial() };
            const auto* material{ dynamic_cast<const material::PostProcessMaterial*>( handle.GetPtr() ) };

            if ( tag.IsActive() && material && material->GetStage() == stage ) {
                const auto *owner{ scene->FindByID( component.GetCameraEntityID() ) };
                const scene::FilmGrainSettings *grain{};
                if ( owner && owner->HasComponent<CameraComponent>() && owner->GetComponent<CameraComponent>().HasCamera() ) {
                    grain = &owner->GetComponent<CameraComponent>().GetCamera().GetFilmGrainSettings();
                }
                items.push_back( Item{
                    .mMaterial = material,
                    .mEntity = tag.GetGuid(),
                    .mGrain = grain,
                } );
            }
        }

        // Keep effect order stable when the registry rearranges its component storage.
        eastl::sort( items.begin(), items.end(),
            []( const Item& left, const Item& right ) {
            return left.mEntity < right.mEntity;
        } );

        // Every component applies its effect, including repeated material instances.
        for ( const auto& item: items ) {
            if ( materials.size() == PostEffectsPass::kMaxPostProcessMaterials ) {
                MKT_THROW_RUNTIME_ERROR( "Post-process material stage exceeds its 4096-material buffer capacity." );
            }

            // Sample the scene image once per stage, using stable entity order as with bloom.
            if ( chromaticOffsetPixels == core::float2{} ) {
                chromaticOffsetPixels = GetChromaticOffsetPixels( *item.mMaterial );
            }

            auto record{ GetMaterialData( *item.mMaterial, aspectRatio, item.mGrain ) };
            record.mGraph = payload.Append( context, item.mMaterial->GetGraph()->GetProgram() );
            materials.push_back( record );
        }
        // Volume contributions evaluate the ungraded input over the scene stack.
        // Higher-priority coverage removes lower-priority coverage before upload,
        // rather than applying the global grade and grading it again locally.
        const auto sceneChromatic{ chromaticOffsetPixels };
        chromaticOffsetPixels = {};
        float coverage{};
        scene::CollectPostProcessVolumes( scene, camera, volumes, stage );
        for ( const auto &volume: volumes ) {
            const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) };
            if ( !material || material->GetStage() != stage || volume.mWeight == 0.0f ) {
                continue;
            }
            if ( materials.size() == PostEffectsPass::kMaxPostProcessMaterials ) {
                MKT_THROW_RUNTIME_ERROR( "Post-process volume material capacity exceeded." );
            }
            auto record{ GetMaterialData( *material, aspectRatio ) };
            record.mBlend = core::float4{ volume.mWeight, 1.0f, 0.0f, 0.0f };
            record.mGraph = payload.Append( context, material->GetGraph()->GetProgram() );
            materials.push_back( record );
            chromaticOffsetPixels += GetChromaticOffsetPixels( *material ) * volume.mWeight;
            coverage += volume.mWeight;
        }
        chromaticOffsetPixels += sceneChromatic * glm::max( 1.0f - coverage, 0.0f );
    }

    PostEffectsPass::PostEffectsPass( renderer::rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto PostEffectsPass::SetScene( const scene::World* scene ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        mResetExposure |= mScene != scene;
        if ( mScene != scene ) {
            mVolumeContributions.clear();
        }
        mScene = scene;
    }

    auto PostEffectsPass::SetCamera( const scene::Camera* camera ) -> void {
        MKT_BEGIN_PROFILER_NAMED();
        mResetExposure |= mCamera != camera;
        mCamera = camera;
    }

    auto PostEffectsPass::SetPreviewMaterial( const material::PostProcessMaterial& material ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        mPreviewGraph = material.GetGraph()->GetProgram();
        mPreviewMaterial = GetMaterialData( material, core::as<core::f32>( width ) / core::as<core::f32>( height ) );

        mPreviewChromaticOffsetPixels = GetChromaticOffsetPixels( material );
        mBloomSettings = material.GetBloomSettings();
        mBloomSettings.mEnabled = material.IsBloomEnabled();
    }

    auto PostEffectsPass::SetEnableBloom( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mBloomSettings.mEnabled = value;
    }

    auto PostEffectsPass::SetGamma( core::f32 gamma ) -> void {
        MKT_BEGIN_PROFILER();
        mGamma = gamma;
    }

    auto PostEffectsPass::SetExposure( core::f32 exposure ) -> void {
        MKT_BEGIN_PROFILER();
        mExposure = exposure;
    }

    auto PostEffectsPass::SetInfiniteGridSettings( const InfiniteGridSettings &settings ) -> void {
        mInfiniteGrid = settings;
    }

    auto PostEffectsPass::RegisterInfiniteGrid( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<PostProcessModuleInfo>() };

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "InfiniteGrid_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .SetPolygonMode( renderer::rhi::PolygonMode::eFill )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetDepthFormat( renderer::rhi::Format::eD32 )
            .AddColorFormat( renderer::rhi::Format::eRGBA8_UNORM )
            .PushShader( "InfiniteGrid_Vert.slang", FGStageType::eVertex )
            .PushShader( "InfiniteGrid_Frag.slang", FGStageType::ePixel ) };
        info.mInfiniteGridPipeline = graph.Create( pipelineBuilder );

        graph.RegisterPass(
            "InfiniteGrid",
            FGPassType::eGraphics,
            []( FGNodeBuilder& builder, core::Blackboard& blackboard ) {
                const auto& cameraData{ blackboard.Get<CameraModuleInfo>() };
                const auto& finalCompData{ blackboard.Get<GeomShadingModuleInfo>() };
                const auto& prePassData{ blackboard.Get<PrepassModuleInfo>() };

                builder.UseResource( cameraData.mCameraData, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( prePassData.mPrepassDepthTarget, FGPipelineStage::eDepthTarget, FGResourceAccess::eRead );
                builder.UseResource( finalCompData.mTonemapColor, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this]( CommandContext& ctx, core::Blackboard& b ) {
                const auto& cameraData{ b.Get<CameraModuleInfo>() };
                const auto& prePassData{ b.Get<PrepassModuleInfo>() };
                const auto& finalCompData{ b.Get<GeomShadingModuleInfo>() };
                const auto& postProcessData{ b.Get<PostProcessModuleInfo>() };

                const auto dimensions{ InferDimensions( mResolution ) };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( prePassData.mPrepassDepthTarget, renderer::rhi::LoadOp::eLoad )
                    .AddRenderTarget( finalCompData.mTonemapColor, renderer::rhi::kColorGreen, renderer::rhi::LoadOp::eLoad ) };
                ctx.BeginRender( graphicsState );

                struct DrawParams {
                    core::u32 mCameraBufferID{};
                    core::u32 mPadding[3]{};
                    core::float4 mMinorColor{ 0.45f, 0.45f, 0.45f, 0.35f };
                    core::float4 mMajorColor{ 0.55f, 0.55f, 0.55f, 0.55f };
                    core::float4 mXAxisColor{ 0.9f, 0.12f, 0.10f, 1.0f };
                    core::float4 mZAxisColor{ 0.12f, 0.35f, 0.95f, 1.0f };
                    core::float4 mWidths{};
                    core::float4 mYAxisColor{ 0.12f, 0.8f, 0.22f, 1.0f };
                    core::float4 mGrid{};// Cell size, opacity, vertical-axis draw, reserved.
                } params{
                    .mCameraBufferID = ctx.PushSRV( cameraData.mCameraData )
                };

                static_assert( sizeof( DrawParams ) == 128 );
                params.mWidths = { mInfiniteGrid.mLineWidth, mInfiniteGrid.mLineWidth * 1.3f,
                    mInfiniteGrid.mAxisWidth, mInfiniteGrid.mAxisWidth };
                params.mGrid = { mInfiniteGrid.mCellSize, mInfiniteGrid.mOpacity, 0.0f, 0.0f };
                params.mXAxisColor.a = mInfiniteGrid.mShowXAxis ? 1.0f : 0.0f;
                params.mZAxisColor.a = mInfiniteGrid.mShowZAxis ? 1.0f : 0.0f;

                ctx.PushConstants( params );

                ctx.SetViewportState( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                ctx.BindPipeline( postProcessData.mInfiniteGridPipeline );
                ctx.Draw( 3 );

                // The vertical axis has its own depth. A second draw in the same
                // pass lets scene geometry occlude it independently of the XZ plane.
                if ( mInfiniteGrid.mShowYAxis ) {
                    params.mGrid.z = 1.0f;
                    ctx.PushConstants( params );
                    ctx.Draw( 3 );
                }

                ctx.EndRender();
            } );
    }

    auto PostEffectsPass::SetGtaoSettings( const GtaoSettings &settings ) -> void {
        mGtaoSettings = settings;
    }

    auto PostEffectsPass::RegisterSsao( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // https://learnopengl.com/Advanced-Lighting/SSAO
        // https://john-chapman-graphics.blogspot.com/2013/01/ssao-tutorial.html
        auto& info{ graph.GetOrCreate<PostProcessModuleInfo>() };

        auto ssaoSamplerDesc{ FGSamplerDescription{}
            .SetName( "Ssao_Sampler01" )
            .SetFilter( rhi::SamplerFilter::eNearest )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge )
            .SetBorderColor( renderer::rhi::kColorBlack ) };
        info.mSsaoSampler = graph.Create( ssaoSamplerDesc );

        const auto dimensions{ InferDimensions( mResolution ) };
        const auto colorImage{ FGTextureDescription{}
            .SetName( "Ssao_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eR8_UNORM ) };
        info.mSsaoColorTarget = graph.Create( colorImage );

        const auto blurColorImage{ FGTextureDescription{}
            .SetName( "SsaoBlur_ColorImage01" )
            .SetWidth( core::as<core::i32>( dimensions.first ) )
            .SetHeight( core::as<core::i32>( dimensions.second ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource )
            .SetFormat( renderer::rhi::Format::eR8_UNORM ) };
        info.mSsaoBlurColorTarget = graph.Create( blurColorImage );
        info.mScreenSpaceAoTarget = info.mSsaoBlurColorTarget;

        const auto noiseTexture{ FGTextureDescription{}
            .SetName( "SSAO_NoiseImage01" )
            .SetWidth( core::as<core::i32>( kSsaoNoiseDimensions ) )
            .SetHeight( core::as<core::i32>( kSsaoNoiseDimensions ) )
            .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
            .SetMultisampling( renderer::rhi::Multisampling::eMsaaX1 )
            .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | 
                renderer::rhi::TextureUsageFlagsBits::ShaderResource | 
                renderer::rhi::TextureUsageFlagsBits::CopyDest )
            .SetFormat( renderer::rhi::Format::eRGBA32_FLOAT ) };
        info.mSsaoNoiseTexture = graph.Create( noiseTexture );

        const auto kernelBufferDesc{ FGBufferDescription{}
            .SetName( "SSAO_KernelBuffer" )
            .SetUsage( renderer::rhi::BufferUsageFlagsBits::Structured | 
                renderer::rhi::BufferUsageFlagsBits::CopyDest )
            .SetSizeBytes( MKT_VECTOR_SIZE_BYTES( mSsaoKernelSamples ) )
            .SetHeapType( renderer::rhi::HeapType::eDeviceLocal ) };
        info.mSsaoKernelBuffer = graph.Create( kernelBufferDesc );

        mSsaoNoiseData.clear();

        // Generate noise
        for ( core::u32 i{}; i < kSsaoNoiseDimensions * kSsaoNoiseDimensions; i++ ) {
            // rotate around z-axis (in tangent space)
            mSsaoNoiseData.emplace_back(
                math::random::GetRandomReal( 0.0, 1.0 ) * 2.0f - 1.0f,
                math::random::GetRandomReal( 0.0, 1.0 ) * 2.0f - 1.0f, 0.0f, 0.0f );
        }

        // Generate samples
        for ( core::u32 i{}; i < kSsaoKernelSize; ++i ) {
            core::float4 sample{
                core::as<core::f32>( math::random::GetRandomReal( 0.0, 1.0 ) ) * 2.0 - 1.0,
                core::as<core::f32>( math::random::GetRandomReal( 0.0, 1.0 ) ) * 2.0 - 1.0,
                core::as<core::f32>( math::random::GetRandomReal( 0.0, 1.0 ) ), 0.0
            };

            sample = glm::normalize( sample );
            sample *= math::random::GetRandomReal( 0.0, 1.0 );

            core::f32 scale{ core::as<core::f32>( i ) / 64.0f };

            // scale samples s.t. they're more aligned to center of kernel
            scale = core::as<core::f32>( math::Lerp( 0.1f, 1.0f, scale * scale ) );
            sample *= scale;

            mSsaoKernelSamples[i] = sample;
        }

        // Pass to upload Data for SSAO
        graph.RegisterPass<PostProcessModuleInfo>(
            "SSAO_DataUpload",
            FGPassType::eTransfer,
            []( FGNodeBuilder& b, PostProcessModuleInfo& data ) {
                b.UseResource( data.mSsaoNoiseTexture, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
                b.UseResource( data.mSsaoKernelBuffer, FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this]( CommandContext& ctx, core::Blackboard& blackboard ) {
                const auto& data{ blackboard.Get<PostProcessModuleInfo>() };

                ctx.Copy( data.mSsaoNoiseTexture, mSsaoNoiseData.data(), MKT_VECTOR_SIZE_BYTES( mSsaoNoiseData ) );
                ctx.Copy( data.mSsaoKernelBuffer, 0, mSsaoKernelSamples.data(), MKT_VECTOR_SIZE_BYTES( mSsaoKernelSamples ) );
            } );

        graph.SetExecutionPolicy( "SSAO_DataUpload", FGExecutionPolicy::eOnWake );

        // AO is visibility data, not translucent color. Both shaders output
        // only red, so alpha blending would depend on an unwritten alpha
        // component. Replace each texel directly; white means unoccluded.
        const auto ssaoRenderPipelineDesc{ FGPipelineDescription{}
            .SetName( "SsaoRender_Pipeline01" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eR8_UNORM )
            .SetBlendEnable( false )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "SSAO_Frag.slang", FGStageType::ePixel ) };
        info.mSsaoRenderPipeline = graph.Create( ssaoRenderPipelineDesc );

        graph.RegisterPass(
            "Ssao_Render",
            FGPassType::eGraphics,
            []( FGNodeBuilder& builder, core::Blackboard& blackboard ) {
                const auto& ssaoData{ blackboard.Get<PostProcessModuleInfo>() };
                const auto& prePassData{ blackboard.Get<PrepassModuleInfo>() };

                builder.UseResource( blackboard.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( ssaoData.mSsaoColorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                builder.UseResource( ssaoData.mSsaoNoiseTexture, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( ssaoData.mSsaoKernelBuffer, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );

                builder.UseResource( prePassData.mGBufferPositionTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( prePassData.mGBufferNormalTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
            },
            [this]( CommandContext& ctx, core::Blackboard& blackboard ) {
                const auto& ssaoData{ blackboard.Get<PostProcessModuleInfo>() };
                const auto& prePassData{ blackboard.Get<PrepassModuleInfo>() };

                const auto renderDimensions{ InferDimensions( mResolution ) };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( renderDimensions.first ), core::as<core::i32>( renderDimensions.second ) } )
                    .AddRenderTarget( ssaoData.mSsaoColorTarget, renderer::rhi::kColorWhite, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                struct DrawParams {
                    core::u32 mSamplerID{};

                    core::u32 mKernelBufferID{};
                    core::u32 mNoiseTextureID{};
                    core::u32 mGBufferNormalsID{};
                    core::u32 mGBufferPositionsID{};

                    core::u32 mCameraBufferID{};
                } params{
                    .mSamplerID = ctx.PushSampler( ssaoData.mSsaoSampler ),

                    .mKernelBufferID = ctx.PushSRV( ssaoData.mSsaoKernelBuffer ),
                    .mNoiseTextureID = ctx.PushSRV( ssaoData.mSsaoNoiseTexture ),
                    .mGBufferNormalsID = ctx.PushSRV( prePassData.mGBufferNormalTarget ),
                    .mGBufferPositionsID = ctx.PushSRV( prePassData.mGBufferPositionTarget ),

                    .mCameraBufferID = ctx.PushSRV( blackboard.Get<CameraModuleInfo>().mCameraData )
                };

                ctx.PushConstants( params );

                ctx.SetViewportState( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( renderDimensions.first ), core::as<core::f32>( renderDimensions.second ) ) ) );

                ctx.BindPipeline( ssaoData.mSsaoRenderPipeline );
                ctx.Draw( 3 );

                ctx.EndRender();
            } );

        const auto ssaoBlurPipelineDesc{ FGPipelineDescription{}
            .SetName( "SsaoBlur_Pipeline01" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eR8_UNORM )
            .SetBlendEnable( false )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "SSAOBlur_Frag.slang", FGStageType::ePixel ) };
        info.mSsaoBlurPipeline = graph.Create( ssaoBlurPipelineDesc );

        graph.RegisterPass(
            "Ssao_Blur",
            FGPassType::eGraphics,
            []( FGNodeBuilder& b, core::Blackboard& blackboard ) {
                const auto& ssaoData{ blackboard.Get<PostProcessModuleInfo>() };

                b.UseResource( blackboard.Get<PrepassModuleInfo>().mGBufferPositionTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                b.UseResource( ssaoData.mSsaoColorTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                b.UseResource( ssaoData.mSsaoBlurColorTarget, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
            },
            [this]( CommandContext& ctx, core::Blackboard& blackboard ) {
                const auto& ssaoData{ blackboard.Get<PostProcessModuleInfo>() };

                const auto renderDimensions{ InferDimensions( mResolution ) };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( renderDimensions.first ), core::as<core::i32>( renderDimensions.second ) } )
                    .AddRenderTarget( ssaoData.mSsaoBlurColorTarget, renderer::rhi::kColorWhite, renderer::rhi::LoadOp::eClear ) };
                ctx.BeginRender( graphicsState );

                struct DrawParams {
                    core::u32 mSamplerID{};
                    core::u32 mSsaoColorTargetID{};
                    core::u32 mPositionID{};
                } params{
                    .mSamplerID = ctx.PushSampler( ssaoData.mSsaoSampler ),
                    .mSsaoColorTargetID = ctx.PushSRV( ssaoData.mSsaoColorTarget ),
                    .mPositionID = ctx.PushSRV( blackboard.Get<PrepassModuleInfo>().mGBufferPositionTarget )
                };
                ctx.PushConstants( params );

                ctx.SetViewportState( renderer::rhi::ViewportState{}
                    .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( renderDimensions.first ), core::as<core::f32>( renderDimensions.second ) ) ) );

                ctx.BindPipeline( ssaoData.mSsaoBlurPipeline );
                ctx.Draw( 3 );

                ctx.EndRender();
            } );
    }

    auto PostEffectsPass::RegisterGtao( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        const core::uint2 size{ dimensions.first, dimensions.second };

        const auto createTexture{ [&]( eastl::string_view name, core::uint2 extent ) {
            return graph.Create( FGTextureDescription{}
                .SetName( name )
                .SetWidth( extent.x )
                .SetHeight( extent.y )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        } };

        const auto depthPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GTAO_Depth_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GTAODepth_Comp.slang", FGStageType::eCompute ) ) };

        // XeGTAO prefilters linear depth, then searches coarser levels farther
        // from the receiver. Mikoto already has linear depth in the G-buffer.
        // Individual graph nodes replace the upstream multi-mip UAV dispatch:
        // every read/write and its compute barrier remains visible to the graph.
        // https://github.com/GameTechDev/XeGTAO/blob/a5b1686c7ea37788eeb3576b5be47f7c03db532c/Source/Rendering/Shaders/XeGTAO.hlsli#L579
        auto sourceSize{ size };
        auto targetSize{ size };
        for ( core::u32 level{}; level < kGtaoDepthLevelCount; ++level ) {
            const auto target{ createTexture( string::Format( "GTAO_Depth{}", level ), targetSize ) };
            info.mGtaoDepthLevels[level] = target;
            const auto source{ level == 0 ? graph.GetOrCreate<PrepassModuleInfo>().mGBufferPositionTarget : info.mGtaoDepthLevels[level - 1] };

            graph.RegisterPass(
                string::Format( "GTAO_Depth{}", level ),
                FGPassType::eCompute,
                [source, target]( FGNodeBuilder &builder, core::Blackboard & ) {
                    builder.UseResource( source, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( target, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                },
                [this, depthPipeline, source, target, sourceSize, targetSize, level]( CommandContext &context, core::Blackboard & ) {
                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::uint2 mSourceSize{};
                        core::uint2 mTargetSize{};
                        core::u32 mCopyLinearDepth{};
                        core::f32 mEffectRadius{};
                        core::f32 mFalloffRange{};
                    } parameters{
                        .mSource = context.PushSRV( source ),
                        .mTarget = context.PushUAV( target ),
                        .mSourceSize = sourceSize,
                        .mTargetSize = targetSize,
                        .mCopyLinearDepth = level == 0 ? 1u : 0u,
                        .mEffectRadius = mGtaoSettings.mRadius * mGtaoSettings.mRadiusMultiplier,
                        .mFalloffRange = mGtaoSettings.mFalloffRange,
                    };

                    context.BindPipeline( depthPipeline );
                    context.PushConstants( parameters );
                    context.Dispatch( ( targetSize.x + kGtaoGroupSize - 1 ) / kGtaoGroupSize,
                        ( targetSize.y + kGtaoGroupSize - 1 ) / kGtaoGroupSize, 1 );
                } );

            sourceSize = targetSize;
            targetSize = glm::max( ( targetSize + 1u ) / 2u, core::uint2{ 1 } );
        }

        info.mGtaoRawVisibility = createTexture( "GTAO_RawVisibility", size );
        info.mGtaoEdges = createTexture( "GTAO_Edges", size );
        const auto mainPipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GTAO_Main_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GTAO_Comp.slang", FGStageType::eCompute ) ) };

        graph.RegisterPass(
            "GTAO_Main",
            FGPassType::eCompute,
            []( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                builder.UseResource( blackboard.Get<CameraModuleInfo>().mCameraData, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                builder.UseResource( blackboard.Get<PrepassModuleInfo>().mGBufferNormalTarget, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                for ( const auto depth: data.mGtaoDepthLevels ) {
                    builder.UseResource( depth, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                }
                builder.UseResource( data.mGtaoRawVisibility, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                builder.UseResource( data.mGtaoEdges, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
            },
            [this, mainPipeline, size]( CommandContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                eastl::array<core::u32, kGtaoDepthLevelCount> levels{};
                for ( core::u32 level{}; level < kGtaoDepthLevelCount; ++level ) {
                    levels[level] = context.PushSRV( data.mGtaoDepthLevels[level] );
                }

                struct Parameters {
                    core::u64 mCamera{};
                    core::uint2 mDimensions{};
                    core::u32 mNormals{};
                    core::u32 mTarget{};
                    core::u32 mEdges{};
                    eastl::array<core::u32, kGtaoDepthLevelCount> mDepthLevels{};
                    core::u32 mSlices{};
                    core::u32 mStepsPerSlice{};
                    core::f32 mRadius{};
                    core::f32 mRadiusMultiplier{};
                    core::f32 mFalloffRange{};
                    core::f32 mSampleDistributionPower{};
                    core::f32 mThinOccluderCompensation{};
                    core::f32 mDepthMipOffset{};
                    core::f32 mFinalValuePower{};
                } parameters{
                    .mCamera = context.GetDeviceBufferAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                    .mDimensions = size,
                    .mNormals = context.PushSRV( blackboard.Get<PrepassModuleInfo>().mGBufferNormalTarget ),
                    .mTarget = context.PushUAV( data.mGtaoRawVisibility ),
                    .mEdges = context.PushUAV( data.mGtaoEdges ),
                    .mDepthLevels = levels,
                    .mSlices = mGtaoSettings.mSlices,
                    .mStepsPerSlice = mGtaoSettings.mStepsPerSlice,
                    .mRadius = mGtaoSettings.mRadius,
                    .mRadiusMultiplier = mGtaoSettings.mRadiusMultiplier,
                    .mFalloffRange = mGtaoSettings.mFalloffRange,
                    .mSampleDistributionPower = mGtaoSettings.mSampleDistributionPower,
                    .mThinOccluderCompensation = mGtaoSettings.mThinOccluderCompensation,
                    .mDepthMipOffset = mGtaoSettings.mDepthMipOffset,
                    .mFinalValuePower = mGtaoSettings.mFinalValuePower,
                };

                context.BindPipeline( mainPipeline );
                context.PushConstants( parameters );
                context.Dispatch( ( size.x + kGtaoGroupSize - 1 ) / kGtaoGroupSize,
                    ( size.y + kGtaoGroupSize - 1 ) / kGtaoGroupSize, 1 );
            } );

        // Spatial filtering only: a fixed Hilbert/R2 pattern avoids flicker when
        // raster TAA is absent. No un-reprojected temporal AO history is retained.
        const auto denoisePipeline{ graph.Create( FGPipelineDescription{}
            .SetName( "GTAO_Denoise_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GTAODenoise_Comp.slang", FGStageType::eCompute ) ) };
        auto source{ info.mGtaoRawVisibility };
        for ( core::u32 pass{}; pass < mGtaoSettings.mDenoisePasses; ++pass ) {
            const auto target{ createTexture( string::Format( "GTAO_Denoised{}", pass ), size ) };
            const auto edges{ info.mGtaoEdges };
            graph.RegisterPass(
                string::Format( "GTAO_Denoise{}", pass ),
                FGPassType::eCompute,
                [source, target, edges]( FGNodeBuilder &builder, core::Blackboard & ) {
                    builder.UseResource( source, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( edges, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    builder.UseResource( target, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                },
                [this, denoisePipeline, source, target, edges, size]( CommandContext &context, core::Blackboard & ) {
                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::u32 mEdges{};
                        core::uint2 mDimensions{};
                        core::f32 mStrength{};
                    } parameters{
                        .mSource = context.PushSRV( source ),
                        .mTarget = context.PushUAV( target ),
                        .mEdges = context.PushSRV( edges ),
                        .mDimensions = size,
                        .mStrength = mGtaoSettings.mDenoiseStrength,
                    };

                    context.BindPipeline( denoisePipeline );
                    context.PushConstants( parameters );
                    context.Dispatch( ( size.x + kGtaoGroupSize - 1 ) / kGtaoGroupSize,
                        ( size.y + kGtaoGroupSize - 1 ) / kGtaoGroupSize, 1 );
                } );
            source = target;
        }
        info.mScreenSpaceAoTarget = source;
    }

    auto PostEffectsPass::RegisterBloom( FrameGraph& graph, FGTextureHandle source,
        FGTextureHandle materialSource ) -> void {
        // https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        info.mBloomSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Bloom_LinearClamp" )
            .SetFilter( renderer::rhi::SamplerFilter::eLinear )
            .SetWrap( renderer::rhi::SamplerWrapMode::eClampToEdge ) );

        info.mBloomDownSamplePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "BloomDownSample_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .PushShader( "BloomDown_Vert.slang", FGStageType::eVertex )
            .PushShader( "BloomDown_Frag.slang", FGStageType::ePixel ) );

        info.mBloomUpSamplePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "BloomUpSample_Pipeline" )
            .SetPipelineType( renderer::rhi::PipelineType::eGraphics )
            .SetTopology( renderer::rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( renderer::rhi::Format::eRGBA16_FLOAT )
            .SetCullMode( renderer::rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .PushShader( "BloomUp_Vert.slang", FGStageType::eVertex )
            .PushShader( "BloomUp_Frag.slang", FGStageType::ePixel ) );

        auto dimensions{ InferDimensions( mResolution ) };
        core::u32 width{ core::as<core::u32>( dimensions.first ) };
        core::u32 height{ core::as<core::u32>( dimensions.second ) };
        info.mBloomChainImages.clear();

        for ( core::u32 mip{}; mip < kMaxBloomChainImages; ++mip ) {
            width = eastl::max( 1u, width / 2 );
            height = eastl::max( 1u, height / 2 );

            auto image{ FGTextureDescription{}
                .SetName( string::Format( "Bloom Down Mip {}", mip ) )
                .SetWidth( width )
                .SetHeight( height )
                .SetDimensions( renderer::rhi::TextureDimension::eTexture2D )
                .SetFormat( renderer::rhi::Format::eRGBA16_FLOAT )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::RenderTarget | renderer::rhi::TextureUsageFlagsBits::ShaderResource ) };
            const auto down{ graph.Create( image ) };

            // The smallest level is already reconstructed. All other levels
            // combine their original detail with the lower-resolution result.
            const auto reconstructed{ mip + 1 == kMaxBloomChainImages ? down : graph.Create( image.SetName( string::Format( "Bloom Reconstructed Mip {}", mip ) ) ) };

            info.mBloomChainImages.emplace_back( PostProcessModuleInfo::ImageDescription{
                .mWidth = width,
                .mHeight = height,
                .mImage = down,
                .mReconstructed = reconstructed } );
        }

        info.mBloomResult = info.mBloomChainImages.front().mReconstructed;

        for ( core::u32 mip{}; mip < kMaxBloomChainImages; ++mip ) {
            graph.RegisterPass(
                string::Format( "BloomDownSample Mip {}", mip ),
                FGPassType::eGraphics,
                [mip, source, materialSource]( FGNodeBuilder& builder, core::Blackboard& blackboard ) {
                    const auto& post{ blackboard.Get<PostProcessModuleInfo>() };
                    const auto input{ mip == 0 ? source : post.mBloomChainImages[mip - 1].mImage };
                    builder.UseResource( input, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    if ( mip == 0 && materialSource.mHandle ) {
                        builder.UseResource( materialSource, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    }

                    builder.UseResource( post.mBloomChainImages[mip].mImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                },
                [this, mip, source, materialSource]( CommandContext& ctx, core::Blackboard& blackboard ) {
                    auto& post{ blackboard.Get<PostProcessModuleInfo>() };
                    auto input{ mip == 0 ? source : post.mBloomChainImages[mip - 1].mImage };

                    // Snapshot the settings and source together before running the filter chain.
                    if ( mip == 0 ) {
                        const auto materialBloom{ GetViewBloom( mScene, mCamera, mBloomSettings, mVolumeContributions ) };
                        post.mBloomSettings = materialBloom ? *materialBloom : mBloomSettings;

                        if ( materialBloom && materialSource.mHandle ) {
                            input = materialSource;
                        }
                    }

                    if ( !post.mBloomSettings.mEnabled || post.mBloomSettings.mIntensity == 0.0f ) {
                        return;
                    }

                    const auto& target{ post.mBloomChainImages[mip] };
                    struct DrawParams {
                        core::u32 mSamplerID;
                        core::u32 mTargetImageID;
                        core::f32 mThreshold;
                        core::u32 mPrefilter;
                    } params{
                        .mSamplerID = ctx.PushSampler( post.mBloomSampler ),
                        .mTargetImageID = ctx.PushSRV( input ),
                        .mThreshold = post.mBloomSettings.mThreshold,
                        .mPrefilter = mip == 0 ? 1u : 0u,
                    };

                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( target.mWidth ), core::as<core::i32>( target.mHeight ) } )
                        .AddRenderTarget( target.mImage, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear ) );

                    ctx.SetViewportState( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( target.mWidth ), core::as<core::f32>( target.mHeight ) ) ) );

                    ctx.PushConstants( params );

                    ctx.BindPipeline( post.mBloomDownSamplePipeline );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } );
        }
        
        for ( core::i32 mip{ core::as<core::i32>( kMaxBloomChainImages ) - 2 }; mip >= 0; --mip ) {
            graph.RegisterPass(
                string::Format( "BloomUpSample Mip {} to {}", mip + 1, mip ),
                FGPassType::eGraphics,
                [mip]( FGNodeBuilder& builder, core::Blackboard& blackboard ) {
                    const auto& post{ blackboard.Get<PostProcessModuleInfo>() };
                    builder.UseResource( post.mBloomChainImages[mip + 1].mReconstructed, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( post.mBloomChainImages[mip].mImage, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( post.mBloomChainImages[mip].mReconstructed, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );
                },
                [mip]( CommandContext& ctx, core::Blackboard& blackboard ) {
                    const auto& post{ blackboard.Get<PostProcessModuleInfo>() };

                    if ( !post.mBloomSettings.mEnabled || post.mBloomSettings.mIntensity == 0.0f ) {
                        return;
                    }

                    const auto& target{ post.mBloomChainImages[mip] };
                    struct DrawParams {
                        core::u32 mSamplerID{};
                        core::u32 mLowerImageID{};
                        core::u32 mDetailImageID{};
                        core::f32 mScatter{};
                        core::f32 mRadius{};
                    } params{
                        .mSamplerID = ctx.PushSampler( post.mBloomSampler ),
                        .mLowerImageID = ctx.PushSRV( post.mBloomChainImages[mip + 1].mReconstructed ),
                        .mDetailImageID = ctx.PushSRV( target.mImage ),
                        .mScatter = post.mBloomSettings.mScatter,
                        .mRadius = post.mBloomSettings.mRadius,
                    };

                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( renderer::rhi::Rect{ core::as<core::i32>( target.mWidth ), core::as<core::i32>( target.mHeight ) } )
                        .AddRenderTarget( target.mReconstructed, renderer::rhi::kColorBlack, renderer::rhi::LoadOp::eClear ) );

                    ctx.SetViewportState( renderer::rhi::ViewportState{}
                        .AddViewportAndScissorRect( renderer::rhi::Viewport( core::as<core::f32>( target.mWidth ), core::as<core::f32>( target.mHeight ) ) ) );

                    ctx.PushConstants( params );

                    ctx.BindPipeline( post.mBloomUpSamplePipeline );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } );
        }
    }
    
    auto PostEffectsPass::RegisterPostProcess( FrameGraph& graph, material::PostProcessStage stage, FGTextureHandle source ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( stage != material::PostProcessStage::eBeforeToneMapping && stage != material::PostProcessStage::eAfterToneMapping ) {
            MKT_THROW_INVALID_ARGUMENT( "Invalid post-process material stage." );
        }

        const bool before{ stage == material::PostProcessStage::eBeforeToneMapping };
        const core::cstr prefix{ before ? "PostProcessMaterials_BeforeToneMapping" : "PostProcessMaterials_AfterToneMapping" };

        const auto& geometry{ graph.GetOrCreate<GeomShadingModuleInfo>() };
        const auto& effects{ graph.GetOrCreate<DisplayEffectsModuleInfo>() };
        const bool fixedSource{ source.mHandle != FGResourceManager::kInvalidResourceHandle };

        if ( !fixedSource ) {
            source = before ? effects.mDepthOfFieldColor : geometry.mTonemapColor;
        }

        auto &post{ graph.GetOrCreate<PostProcessModuleInfo>() };
        auto& info{ GetMaterialStage( post, stage ) };
        const auto dimensions{ InferDimensions( mResolution ) };

        info.mMaterials = graph.Create( FGBufferDescription{}
            .SetName( string::Format( "{}_Materials", prefix ) )
            .SetSizeBytes( kMaxPostProcessMaterials * sizeof( PostProcessMaterialData ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        // Registering/replacing this stage's storage invalidates its CPU mirror.
        info.mUploadedMaterials.clear();

        info.mColorImage = graph.Create( FGTextureDescription{}
            .SetName( before ? "PostProcessMaterial_ColorImage01" : "PostProcessMaterial_ColorImage02" )
            .SetWidth( dimensions.first )
            .SetHeight( dimensions.second )
            .SetDimensions( rhi::TextureDimension::eTexture2D )
            .SetFormat( rhi::Format::eRGBA16_FLOAT )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );

        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( string::Format( "{}_Sampler", prefix ) )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        info.mPipeline = graph.Create( FGPipelineDescription{}
            .SetName( string::Format( "{}_Pipeline", prefix ) )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "PostProcessMaterial_Frag.slang", FGStageType::ePixel ) );

        // Select active component owners, filter their materials by stage,
        // and upload their packed records. The graph transitions the buffer.
        graph.RegisterPass(
            string::Format( "{}_Filter", prefix ),
            FGPassType::eTransfer,
            [stage]( FGNodeBuilder& builder, core::Blackboard& b ) {
                builder.UseResource( GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ).mMaterials,
                    FGPipelineStage::eCopy, FGResourceAccess::eWrite );
            },
            [this, stage]( CommandContext& ctx, core::Blackboard& b ) {
                SetupPostProcessMaterials( ctx, b, stage );
            } );

        // Compose materials in order so each application consumes the previous color.
        // Copy the source even with no materials to keep removal and stage changes immediate.
        graph.RegisterPass(
            string::Format( "{}_Graphics", prefix ),
            FGPassType::eGraphics,
            [stage, source, before, fixedSource]( FGNodeBuilder& builder, core::Blackboard& b ) {
                const auto& info{ GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ) };
                builder.UseResource( source, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                // Image-only material previews intentionally have no scene camera/depth.
                const auto *camera{ b.TryGet<CameraModuleInfo>() };
                const auto *prepass{ b.TryGet<PrepassModuleInfo>() };
                if ( camera && prepass && camera->mCameraData.mHandle && prepass->mPrepassDepthTarget.mHandle ) {
                    builder.UseResource( camera->mCameraData, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( prepass->mPrepassDepthTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                }
                builder.UseResource( info.mMaterials, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                builder.UseResource( info.mColorImage, FGPipelineStage::eRenderTarget, FGResourceAccess::eWrite );

                if ( !before && !fixedSource ) {
                    const auto& effects{ b.Get<DisplayEffectsModuleInfo>() };
                    // Camera effects can be toggled without rebuilding the graph.
                    builder.UseResource( effects.mChromaAbRenderTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                    builder.UseResource( effects.mVignetteCompositeTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                }
            },
            [this, stage, source, before, fixedSource]( CommandContext& ctx, core::Blackboard& b ) {
                const auto& info{ GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ) };
                const auto& effects{ b.Get<DisplayEffectsModuleInfo>() };
                const auto dimensions{ InferDimensions( mResolution ) };

                auto input{ source };

                if ( !before && !fixedSource ) {
                    if ( effects.mVignetteEnabled ) {
                        input = effects.mVignetteCompositeTarget;
                    }
                    else if ( effects.mChromaticAberrationEnabled ) {
                        input = effects.mChromaAbRenderTarget;
                    }
                }

                const auto *camera{ b.TryGet<CameraModuleInfo>() };
                const auto *prepass{ b.TryGet<PrepassModuleInfo>() };
                const bool hasDepth{ camera && prepass && camera->mCameraData.mHandle && prepass->mPrepassDepthTarget.mHandle };

                struct DrawParams {
                    core::u64 mMaterials{};
                    core::u32 mSceneImage{};
                    core::u32 mSampler{};
                    core::u32 mMaterialCount{};
                    core::u32 mStage{};
                    core::f32 mElapsedSeconds{};
                    core::u32 mPadding{};
                    core::float2 mChromaticOffsetPixels{};
                    core::u64 mCamera{};
                    core::u32 mDepth{};
                    core::u32 mHasDepth{};
                    core::u32 mNormal{};
                    core::u32 mHasNormal{};
                } parameters{
                    .mMaterials = ctx.GetDeviceBufferAddress( info.mMaterials ),
                    .mSceneImage = ctx.PushSRV( input ),
                    .mSampler = ctx.PushSampler( info.mSampler ),
                    .mMaterialCount = effects.mVisualizeDepthOfField ? 0u : info.mMaterialCount,
                    .mStage = core::as<core::u32>( stage ),
                    .mElapsedSeconds = core::as<core::f32>( core::TimeService::Get()->GetTime() ),
                    .mChromaticOffsetPixels = effects.mVisualizeDepthOfField ? core::float2{} : info.mChromaticOffsetPixels,
                    .mCamera = hasDepth ? ctx.GetDeviceBufferAddress( camera->mCameraData ) : 0u,
                    .mDepth = hasDepth ? ctx.PushSRV( prepass->mPrepassDepthTarget ) : 0u,
                    .mHasDepth = hasDepth ? 1u : 0u,
                    .mNormal = hasDepth && mNeedsSceneNormals[before ? 0 : 1] ? ctx.PushSRV( prepass->mGBufferNormalTarget ) : 0u,
                    .mHasNormal = hasDepth && mNeedsSceneNormals[before ? 0 : 1] ? 1u : 0u
                };

                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ),
                            core::as<core::i32>( dimensions.second ) } )
                    .AddRenderTarget( info.mColorImage, rhi::kColorTransparent, rhi::LoadOp::eClear ) );

                ctx.BindPipeline( info.mPipeline );
                ctx.SetViewportState( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport{ core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) } ) );
                ctx.PushConstants( parameters );
                ctx.Draw( 3 );

                ctx.EndRender();
            } );
        graph.AddFrameResourceSetup( string::Format( "{}_Graphics", prefix ),
            [this, stage]( FGNodeBuilder& builder, core::Blackboard& blackboard ) {
                UpdateGraphInputs( stage );
                const auto* prepass{ blackboard.TryGet<PrepassModuleInfo>() };
                if ( mNeedsSceneNormals[stage == material::PostProcessStage::eBeforeToneMapping ? 0 : 1] && prepass && prepass->mGBufferNormalTarget.mHandle ) {
                    builder.UseResource( prepass->mGBufferNormalTarget, FGPipelineStage::ePixelShader, FGResourceAccess::eRead );
                }
            } );
    }

    auto PostEffectsPass::UpdateGraphInputs( material::PostProcessStage stage ) -> void {
        auto& needed{ mNeedsSceneNormals[stage == material::PostProcessStage::eBeforeToneMapping ? 0 : 1] };
        needed = false;
        if ( mPreviewMaterial ) {
            // Image previews have no geometric normal buffer.
            return;
        }
        if ( !mScene ) {
            return;
        }
        const auto usesNormal{ [&]( material::MaterialHandle handle ) {
            const auto* material{ dynamic_cast<const material::PostProcessMaterial*>( handle.GetPtr() ) };
            return material && material->GetStage() == stage && GetMaterialUsesSceneNormal( material->GetGraph()->GetProgram() );
        } };
        for ( const auto [entity, tag, component]: mScene->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            needed |= tag.IsActive() && usesNormal( component.GetMaterial() );
        }
        for ( const auto [entity, tag, component]: mScene->GetRegistry().view<scene::TagComponent, scene::PostProcessVolumeComponent>().each() ) {
            needed |= tag.IsActive() && usesNormal( component.GetMaterial() );
        }
    }

    auto PostEffectsPass::SetupPostProcessMaterials( CommandContext& ctx, core::Blackboard& b, material::PostProcessStage stage ) -> void {
        MKT_BEGIN_PROFILER();

        auto& info{ GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ) };

        info.mGraphPayload.Begin();

        if ( mPreviewMaterial ) {
            mPostProcessMaterials.clear();
            info.mChromaticOffsetPixels = {};

            if ( mPreviewMaterial->mStage == core::as<core::u32>( stage ) ) {
                mPostProcessMaterials.push_back( *mPreviewMaterial );
                mPostProcessMaterials.back().mGraph = info.mGraphPayload.Append( ctx, mPreviewGraph );
                info.mChromaticOffsetPixels = mPreviewChromaticOffsetPixels;
            }
        }
        else {
            const auto [width, height]{ InferDimensions( mResolution ) };
            CollectPostProcessMaterials( mScene, mCamera, stage,
                core::as<core::f32>( width ) / core::as<core::f32>( height ), mPostProcessMaterials,
                info.mChromaticOffsetPixels, mVolumeContributions, ctx, info.mGraphPayload );
        }

        info.mMaterialCount = core::as<core::u32>( mPostProcessMaterials.size() );

        // The ABI record is fully initialized, including explicit padding. Keep
        // unchanged grades resident rather than allocating/uploading staging data
        // every frame; a new graph has an empty cache and uploads on first use.
        const auto bytes{ MKT_VECTOR_SIZE_BYTES( mPostProcessMaterials ) };
        const auto previousAddress{ ctx.GetDeviceBufferAddress( info.mMaterials ) };
        const auto programAddress{ info.mGraphPayload.Prepare( ctx, info.mMaterials, bytes ) };
        for ( auto& material: mPostProcessMaterials ) {
            if ( material.mGraph.mProgram != 0 ) {
                material.mGraph.mProgram += programAddress - 1;
            }
        }
        if ( previousAddress != ctx.GetDeviceBufferAddress( info.mMaterials ) ) {
            info.mUploadedMaterials.clear();
        }
        info.mGraphPayload.Upload( ctx, info.mMaterials, bytes );
        const bool changed{ info.mUploadedMaterials.size() != mPostProcessMaterials.size() ||
            ( bytes != 0 && std::memcmp( info.mUploadedMaterials.data(), mPostProcessMaterials.data(), bytes ) != 0 ) };
        if ( changed ) {
            if ( bytes != 0 ) {
                ctx.Copy( info.mMaterials, 0, mPostProcessMaterials.data(), bytes );
            }
            info.mUploadedMaterials = mPostProcessMaterials;
        }
    }

    auto PostEffectsPass::RegisterEyeAdaptationPass( FrameGraph &graph, FGTextureHandle hdrSource ) -> void {
        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        constexpr core::u32 histogramBins{ 256 };
        info.mExposureHistogram = graph.Create( FGBufferDescription{}
            .SetName( "Exposure_Histogram" )
            .SetSizeBytes( histogramBins * sizeof( core::u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        // Persistent per-view history; no CPU luminance readback or frame wait.
        info.mExposureHistory = graph.Create( FGBufferDescription{}
            .SetName( "Exposure_History" )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );

        const eastl::array<core::cstr, 3> names{ "Exposure_ResetHistogram", "Exposure_BuildHistogram", "Exposure_Adaptation" };
        const eastl::array<core::cstr, 3> shaders{ "ExposureHistogramReset_Comp.slang", "ExposureHistogram_Comp.slang", "ExposureAdaptation_Comp.slang" };
        for ( core::u32 stage{}; stage < names.size(); ++stage ) {
            const auto pipeline{ graph.Create( FGPipelineDescription{}
                .SetName( string::Format( "{}_Pipeline", names[stage] ) )
                .SetPipelineType( rhi::PipelineType::eCompute )
                .PushShader( shaders[stage], FGStageType::eCompute ) ) };
            graph.RegisterPass(
                names[stage],
                FGPassType::eCompute,
                [stage, hdrSource]( FGNodeBuilder &builder, core::Blackboard &blackboard ) {
                    const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                    builder.UseResource( data.mExposureHistogram, FGPipelineStage::eComputeShader,
                        stage == 2 ? FGResourceAccess::eRead : FGResourceAccess::eWrite );
                    if ( stage == 1 ) {
                        builder.UseResource( hdrSource, FGPipelineStage::eComputeShader, FGResourceAccess::eRead );
                    }
                    if ( stage == 2 ) {
                        builder.UseResource( data.mExposureHistory, FGPipelineStage::eComputeShader, FGResourceAccess::eWrite );
                    }
                },
                [this, stage, pipeline, hdrSource]( CommandContext &context, core::Blackboard &blackboard ) {
                    auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                    const auto dimensions{ InferDimensions( mResolution ) };
                    if ( stage == 0 ) {
                        const auto previousMetering{ data.mExposureSettings.mMetering };
                        data.mExposureSettings = scene::GetViewAutoExposure( mScene, mCamera );
                        const auto time{ core::TimeService::Get()->GetTime() };
                        data.mExposureDeltaTime = core::as<core::f32>( glm::clamp( time - mLastExposureTime, 0.0, 0.25 ) );
                        const auto revision{ mCamera ? mCamera->GetAutoExposureRevision() : 0 };
                        const auto projection{ mCamera ? mCamera->GetProjection() : core::float4x4{ 1.0f } };
                        data.mResetExposure = mResetExposure || !mExposureWasActive || revision != mExposureRevision ||
                            previousMetering != data.mExposureSettings.mMetering ||
                            projection != mExposureProjection || time - mLastExposureTime > 1.0;
                        mExposureProjection = projection;
                        mExposureRevision = revision;
                        mLastExposureTime = time;
                        mExposureWasActive = data.mExposureSettings.mEnabled;
                        mResetExposure = false;
                    }
                    const auto &settings{ data.mExposureSettings };
                    // Disabled metering uses manual exposure in tone mapping.
                    // Physical metering only needs the adaptation/history write.
                    if ( !settings.mEnabled ||
                         ( stage < 2 && settings.mMetering == scene::ExposureMetering::ePhysicalCamera ) ) {
                        return;
                    }
                    struct Parameters {
                        core::u64 mHistogram{};
                        core::u64 mHistory{};
                        core::u32 mSource{};
                        core::u32 mWidth{};
                        core::u32 mHeight{};
                        core::u32 mEnabled{};
                        core::u32 mMetering{};
                        core::u32 mReset{};
                        core::f32 mMinimumLog{};
                        core::f32 mLogRange{};
                        core::f32 mLowPercentile{};
                        core::f32 mHighPercentile{};
                        core::f32 mMinimumEv{};
                        core::f32 mMaximumEv{};
                        core::f32 mCompensation{};
                        core::f32 mMiddleGrey{};
                        core::f32 mDeltaTime{};
                        core::f32 mSpeedUp{};
                        core::f32 mSpeedDown{};
                        core::f32 mAperture{};
                        core::f32 mShutterSeconds{};
                        core::f32 mIso{};
                        core::f32 mLensTransmission{};
                        core::u32 mPadding{};
                    } parameters{
                        .mHistogram = context.GetDeviceBufferAddress( data.mExposureHistogram ),
                        .mHistory = context.GetDeviceBufferAddress( data.mExposureHistory ),
                        .mSource = stage == 1 ? context.PushSRV( hdrSource ) : 0u,
                        .mWidth = core::as<core::u32>( dimensions.first ),
                        .mHeight = core::as<core::u32>( dimensions.second ),
                        .mEnabled = settings.mEnabled ? 1u : 0u,
                        .mMetering = core::as<core::u32>( settings.mMetering ),
                        .mReset = data.mResetExposure ? 1u : 0u,
                        .mMinimumLog = settings.mHistogramMinimum,
                        .mLogRange = settings.mHistogramMaximum - settings.mHistogramMinimum,
                        .mLowPercentile = settings.mLowPercentile,
                        .mHighPercentile = settings.mHighPercentile,
                        .mMinimumEv = settings.mMinimumEv,
                        .mMaximumEv = settings.mMaximumEv,
                        .mCompensation = settings.mCompensation,
                        .mMiddleGrey = settings.mMiddleGrey,
                        .mDeltaTime = data.mExposureDeltaTime,
                        .mSpeedUp = settings.mSpeedUp,
                        .mSpeedDown = settings.mSpeedDown,
                        .mAperture = mCamera ? mCamera->GetDepthOfFieldSettings().mAperture : 2.8f,
                        .mShutterSeconds = settings.mShutterSeconds,
                        .mIso = settings.mIso,
                        .mLensTransmission = settings.mLensTransmission,
                    };
                    context.BindPipeline( pipeline );
                    context.PushConstants( parameters );
                    constexpr core::u32 groupSize{ 16 };
                    context.Dispatch( stage == 1 ? ( dimensions.first + groupSize - 1 ) / groupSize : 1,
                        stage == 1 ? ( dimensions.second + groupSize - 1 ) / groupSize : 1, 1 );
                } );
        }
    }

    auto PostEffectsPass::GetBloomSettings() -> BloomSettings& {
        MKT_BEGIN_PROFILER();
        return mBloomSettings;
    }

}// namespace mikoto::renderer
