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
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

#include <ankerl/unordered_dense.h>

#include <glm/common.hpp>
#include <glm/gtx/compatibility.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/sort.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/TimeService.hh>
#include <Core/Types.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/Light.hh>
#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Forward/ViewFrame.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/PrepassModule.hh>
#include <Graphics/Modules/PostProcessing/CameraModule.hh>
#include <Graphics/Modules/PostProcessing/DepthOfFieldModule.hh>
#include <Graphics/Modules/PostProcessing/PostProcessModule.hh>
#include <Graphics/Modules/PostProcessing/PresentationModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Logging/Logger.hh>

#include <Material/PostProcessMaterial.hh>

#include <Math/Math.hh>
#include <Math/Random.hh>

#include <Scene/Camera.hh>
#include <Scene/Component.hh>
#include <Scene/PostProcessVolume.hh>
#include <Scene/SceneCamera.hh>
#include <Scene/World.hh>

namespace mikoto::graphics {

    using namespace mikoto::core;
    using namespace mikoto::scene;
    using namespace mikoto::rhi;

    // =================================================
    // Effects of the scene
    // =================================================

    static auto GetEffectMaterial( const material::MaterialHandle &handle ) -> const material::PostProcessMaterial * {
        const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( handle.GetPtr() ) };
        const bool hasEffect{ material && material->GetCategory() == material::PostProcessMaterialCategory::eCustom && !material->GetScreenEffect().mShader.IsEmpty() };

        return hasEffect ? material : nullptr;
    }

    auto ScreenEffects::HasAny( const scene::World &world ) -> bool {
        const auto &registry{ world.GetRegistry() };

        for ( const auto [entity, component]: registry.view<scene::PostProcessMaterialComponent>().each() ) {
            if ( GetEffectMaterial( component.GetMaterial() ) ) {
                return true;
            }
        }

        for ( const auto [entity, component]: registry.view<scene::PostProcessVolumeComponent>().each() ) {
            auto handle{ component.GetMaterial() };

            if ( const auto *owner{ component.GetSceneMaterialEntityID() != 0 ? world.FindByID( component.GetSceneMaterialEntityID() ) : nullptr };
                 owner && owner->HasComponent<scene::PostProcessMaterialComponent>() ) {
                handle = owner->GetComponent<scene::PostProcessMaterialComponent>().GetMaterial();
            }

            if ( GetEffectMaterial( handle ) ) {
                return true;
            }
        }

        return false;
    }

    auto ScreenEffects::ReportOnce( const eastl::string &message ) -> void {
        if ( eastl::find( mReported.begin(), mReported.end(), message ) == mReported.end() ) {
            mReported.push_back( message );
            MKT_CORE_LOGGER_ERROR( "{}", message.c_str() );
        }
    }

    auto ScreenEffects::Collect( const scene::World *world, const scene::Camera *camera, material::PostProcessStage stage ) -> eastl::vector<ScreenEffect> {
        MKT_BEGIN_PROFILER();

        eastl::vector<ScreenEffect> effects{};

        if ( !world || !RenderSystem::Get().GetUserShaders() ) {
            return effects;
        }

        struct SceneMaterial {
            const material::PostProcessMaterial *mMaterial{};
            u64 mEntity{};
        };

        eastl::vector<SceneMaterial> materials{};

        for ( const auto [entity, tag, component]: world->GetRegistry().view<scene::TagComponent, scene::PostProcessMaterialComponent>().each() ) {
            if ( const auto *material{ tag.IsActive() ? GetEffectMaterial( component.GetMaterial() ) : nullptr }; material && material->GetStage() == stage ) {
                materials.push_back( SceneMaterial{
                    .mMaterial = material,
                    .mEntity = tag.GetGuid(),
                } );
            }
        }

        eastl::sort( materials.begin(), materials.end(), []( const SceneMaterial &left, const SceneMaterial &right ) {
            return left.mEntity < right.mEntity;
        } );

        for ( const auto &item: materials ) {
            Add( *item.mMaterial, 1.0f, effects );
        }

        for ( const auto &volume: scene::GetPostProcessVolumes( world, camera, stage ) ) {
            if ( const auto *material{ volume.mWeight > 0.0f ? GetEffectMaterial( volume.mMaterial ) : nullptr } ) {
                Add( *material, volume.mWeight, effects );
            }
        }

        return effects;
    }

    auto ScreenEffects::LoadTexture( const filesystem::Path &path ) -> rhi::TextureHandle {
        const eastl::string key{ path.GetPath() };
        auto found{ mTextures.find( key ) };

        if ( found == mTextures.end() ) {
            found = mTextures.emplace( key, asset::AssetHandle<asset::Texture>{} ).first;

            try {
                found->second = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                    .mPath = path,
                    .mKind = asset::TextureKind::eColor,
                } );
            } catch ( const std::exception &error ) {
                ReportOnce( string::Format( "The texture '{}' of a screen effect: {}", path.GetC_Str(), error.what() ) );
            }
        }

        const auto texture{ found->second.GetIfReady() };
        return texture ? rhi::TextureHandle{ texture->GetResource() } : rhi::TextureHandle{};
    }

    auto ScreenEffects::Add( const material::PostProcessMaterial &material, f32 weight, eastl::vector<ScreenEffect> &effects ) -> void {
        const auto &settings{ material.GetScreenEffect() };
        auto shader{ RenderSystem::Get().GetUserShaders()->Load( settings.mShader ) };
        const auto &reflection{ shader->GetReflection() };

        // Still compiling, or never compiled.
        if ( shader->GetRevision() == 0 ) {
            return;
        }

        const auto *layout{ settings.mEffect.empty() ? ( reflection.mEffects.empty() ? nullptr : &reflection.mEffects.front() ) : reflection.FindEffect( settings.mEffect ) };

        if ( !layout ) {
            ReportOnce( settings.mEffect.empty()
                ? string::Format( "'{}' has no struct that implements IScreenEffect, so the material '{}' does nothing.", settings.mShader.GetC_Str(), material.GetName().c_str() )
                : string::Format( "'{}' has no screen effect '{}', which the material '{}' names.", settings.mShader.GetC_Str(), settings.mEffect.c_str(), material.GetName().c_str() ) );
            return;
        }

        UserShaderParameters values{};

        for ( const auto &value: settings.mValues ) {
            const auto *parameter{ layout->Find( value.mName ) };

            // The shader lost it; the material keeps the value in case it comes back.
            if ( !parameter ) {
                continue;
            }

            if ( parameter->mType == shaders::ShaderValueType::eTexture ) {
                values.SetTexture( value.mName, value.mTexture.IsEmpty() ? rhi::TextureHandle{} : LoadTexture( value.mTexture ) );
            }
            else if ( !parameter->IsResource() ) {
                const f64 numbers[]{ value.mNumbers.x, value.mNumbers.y, value.mNumbers.z, value.mNumbers.w };
                values.SetNumbers( value.mName, numbers );
            }
        }

        effects.push_back( ScreenEffect{
            .mShader = eastl::move( shader ),
            .mLayout = layout,
            .mValues = eastl::move( values ),
            .mMaterial = &material,
            .mWeight = weight,
        } );
    }

    auto DescribeEffectProblem( const ScreenEffect &effect, const eastl::string &problem ) -> eastl::string {
        return string::Format( "The screen effect '{}' of the material '{}': {}.", effect.mLayout->mStruct.c_str(), effect.mMaterial->GetName().c_str(), problem.c_str() );
    }

    // =================================================
    // Bloom of the scene
    // =================================================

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

    auto GetViewBloom( const World *scene, const Camera *camera, const BloomSettings &fallback,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes ) -> eastl::optional<BloomSettings> {
        const auto *sceneBloom{ GetSceneMaterialBloom( scene ) };
        const auto &base{ sceneBloom ? *sceneBloom : fallback };

        scene::CollectPostProcessVolumes( scene, camera, volumes );

        core::f32 coverage{};
        core::f32 largestWeight{};
        BloomMethod method{ base.mMethod };

        for ( const auto &volume: volumes ) {
            if ( const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) } ) {
                coverage += volume.mWeight;

                if ( volume.mWeight > largestWeight ) {
                    largestWeight = volume.mWeight;
                    method = material->GetBloomSettings().mMethod;
                }
            }
        }

        if ( largestWeight <= 0.0f ) {
            return sceneBloom ? eastl::optional<BloomSettings>{ base } : eastl::nullopt;
        }

        const auto remaining{ glm::max( 1.0f - coverage, 0.0f ) };

        // One chain serves the view: the method with the most weight, to which the other one adds no light.
        method = remaining > largestWeight ? base.mMethod : method;
        BloomSettings blended{ BloomLook{
            .mMethod = method,
            .mSpread = 0.0f,
            .mIntensity = 0.0f,
            .mScatter = 0.0f,
            .mRadius = 0.0f,
        } };

        const auto add{ [&blended]( const BloomSettings &settings, const core::f32 weight ) -> void {
            const bool adds{ settings.mEnabled && settings.mMethod == blended.mMethod };
            blended.mSpread += adds ? settings.mSpread * weight : 0.0f;
            blended.mIntensity += adds ? settings.mIntensity * weight : 0.0f;
            blended.mThreshold += settings.mThreshold * weight;
            blended.mScatter += settings.mScatter * weight;
            blended.mRadius += settings.mRadius * weight;
        } };

        for ( const auto &volume: volumes ) {
            if ( const auto *material{ dynamic_cast<const material::PostProcessMaterial *>( volume.mMaterial.GetPtr() ) } ) {
                add( material->GetBloomSettings(), volume.mWeight );
            }
        }

        add( base, remaining );
        blended.mEnabled = GetBloomStrength( blended ) > 0.0f;
        return blended;
    }

    // =================================================
    // The module
    // =================================================

    static auto GetMaterialUsesSceneNormal( const material::MaterialGraphProgram& program ) -> bool {
        return program.ReadsInput( material::graph::MaterialInput::eSceneNormal ) || program.ReadsInput( material::graph::MaterialInput::eWorldNormal );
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

    MKT_NODISCARD static auto GetMaterialStage(
        const PostProcessModuleInfo& info,
        material::PostProcessStage stage ) -> const PostProcessMaterialStageInfo& {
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
            .mWhiteBalance = core::float4{ correction.mTemperature, correction.mTint, 0.0f, correction.mEnabled ? 1.0f : 0.0f },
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

    // A material's lens as the shader reads it: x the fringe's width ( percent ), y its start offset.
    MKT_NODISCARD static auto GetChromaticAberration( const material::PostProcessMaterial& material ) -> core::float2 {
        if ( !material.IsChromaticAberrationEnabled() ) {
            return {};
        }

        const auto& settings{ material.GetChromaticAberrationSettings() };
        return core::float2{ settings.mIntensity, settings.mStartOffset };
    }

    static auto CollectPostProcessMaterials( 
        const World* scene,
        const Camera *camera,
        material::PostProcessStage stage,
        core::f32 aspectRatio,
        eastl::vector<PostProcessMaterialData> &materials, core::float2 &chromaticAberration,
        eastl::vector<scene::PostProcessVolumeContribution> &volumes, TransferContext& context, MaterialGraphPayload& payload ) -> void
    {
        materials.clear();
        chromaticAberration = {};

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

            // One lens per stage: the first in stable entity order, as with bloom.
            if ( chromaticAberration == core::float2{} ) {
                chromaticAberration = GetChromaticAberration( *item.mMaterial );
            }

            auto record{ GetMaterialData( *item.mMaterial, aspectRatio, item.mGrain ) };
            record.mGraph = payload.Append( context, item.mMaterial->GetGraph()->GetProgram() );
            materials.push_back( record );
        }
        // Volume contributions evaluate the ungraded input over the scene stack.
        // Higher-priority coverage removes lower-priority coverage before upload,
        // rather than applying the global grade and grading it again locally.
        // Volumes blend the fringe's width and start offset by their weights.
        const auto sceneChromatic{ chromaticAberration };
        chromaticAberration = {};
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
            chromaticAberration += GetChromaticAberration( *material ) * volume.mWeight;
            coverage += volume.mWeight;
        }
        chromaticAberration += sceneChromatic * glm::max( 1.0f - coverage, 0.0f );
    }

    PostEffectsPass::PostEffectsPass( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto PostEffectsPass::Prepare( const ViewFrame &frame, core::Blackboard &blackboard ) -> void {
        mResetExposure |= mScene != frame.mWorld || mCamera != frame.mCamera;

        if ( mScene != frame.mWorld ) {
            mVolumeContributions.clear();
        }

        mScene = frame.mWorld;
        mCamera = frame.mCamera;
        mExposure = frame.mExposure;
        mFrameIndex = frame.mIndex;

        const auto &settings{ frame.mSettings };
        mGtaoSettings = settings.mAmbientOcclusion.mGtao;
        mCortaoSettings = settings.mAmbientOcclusion.mCortao;
        mSsaoSettings = settings.mAmbientOcclusion.mSsao;
        mBloomSettings = BloomSettings{ settings.mBloom, settings.mQuality.mBloom };
        mInfiniteGrid = settings.mInfiniteGrid;
        mInfiniteGridPlane = settings.mView.mInfiniteGridPlane;

        Prepare( blackboard );
    }

    auto PostEffectsPass::SetPreviewMaterial( const material::PostProcessMaterial& material ) -> void {
        const auto [width, height]{ InferDimensions( mResolution ) };
        mPreviewGraph = material.GetGraph()->GetProgram();
        mPreviewMaterial = GetMaterialData( material, core::as<core::f32>( width ) / core::as<core::f32>( height ) );

        mPreviewChromaticAberration = GetChromaticAberration( material );
        mBloomSettings = material.GetBloomSettings();
        mBloomSettings.mEnabled = material.IsBloomEnabled();
    }

    auto PostEffectsPass::SetEnableBloom( bool value ) -> void {
        MKT_BEGIN_PROFILER();
        mBloomSettings.mEnabled = value;
    }

    auto PostEffectsPass::RegisterInfiniteGrid( FrameGraph& graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<PostProcessModuleInfo>() };

        auto pipelineBuilder{ FGPipelineDescription{}
            .SetName( "InfiniteGrid_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetPolygonMode( rhi::PolygonMode::eFill )
            .SetDepthTest( true )
            .SetDepthWrite( false )
            .SetBlendEnable( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .AddColorFormat( rhi::Format::eRGBA8_UNORM )
            .PushShader( "InfiniteGrid_Vert.slang", FGStageType::eVertex )
            .PushShader( "InfiniteGrid_Frag.slang", FGStageType::ePixel ) };
        info.mInfiniteGridPipeline = graph.Create( pipelineBuilder );

        const auto& cameraData{ graph.GetData<CameraModuleInfo>() };
        const auto& finalCompData{ graph.GetData<GeomShadingModuleInfo>() };
        const auto& prePassData{ graph.GetData<PrepassModuleInfo>() };

        graph.AddTask( FGTask::Raster( "InfiniteGrid", kDebugPassGroup )
            .Reads( cameraData.mCameraData )
            .DepthAttachment( prePassData.mPrepassDepthTarget, FGResourceAccess::eRead )
            .ColorAttachment( finalCompData.mTonemapColor )
            .Executes( [this]( RasterContext& ctx, core::Blackboard& b ) {
                const auto& cameraData{ b.Get<CameraModuleInfo>() };
                const auto& prePassData{ b.Get<PrepassModuleInfo>() };
                const auto& finalCompData{ b.Get<GeomShadingModuleInfo>() };
                const auto& postProcessData{ b.Get<PostProcessModuleInfo>() };

                const auto dimensions{ InferDimensions( mResolution ) };
                const auto graphicsState{ RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ), core::as<core::i32>( dimensions.second ) } )
                    .AddDepthTarget( prePassData.mPrepassDepthTarget, rhi::LoadOp::eLoad )
                    .AddRenderTarget( finalCompData.mTonemapColor, rhi::kColorGreen, rhi::LoadOp::eLoad ) };
                ctx.BeginRender( graphicsState );

                struct DrawParams {
                    core::u32 mCameraBufferID{};
                    core::u32 mOriginBits[3]{};// The world origin as float bits ( GridDrawParams::mCamera.yzw ).
                    core::float4 mMinorColor{ 0.45f, 0.45f, 0.45f, 0.35f };
                    core::float4 mMajorColor{ 0.55f, 0.55f, 0.55f, 0.55f };
                    core::float4 mXAxisColor{ 0.9f, 0.12f, 0.10f, 1.0f };
                    core::float4 mZAxisColor{ 0.12f, 0.35f, 0.95f, 1.0f };
                    core::float4 mWidths{};
                    core::float4 mYAxisColor{ 0.12f, 0.8f, 0.22f, 1.0f };
                    core::float4 mGrid{};// Cell size, opacity, vertical-axis draw, on X and Y instead of X and Z.
                } params{
                    .mCameraBufferID = ctx.GetSRV( cameraData.mCameraData )
                };

                params.mWidths = { mInfiniteGrid.mLineWidth, mInfiniteGrid.mLineWidth * 1.3f,
                    mInfiniteGrid.mAxisWidth, mInfiniteGrid.mAxisWidth };
                const bool isFront{ mInfiniteGridPlane == InfiniteGridPlane::eFront };
                params.mGrid = { mInfiniteGrid.mCellSize, mInfiniteGrid.mOpacity, 0.0f, isFront ? 1.0f : 0.0f };
                params.mXAxisColor.a = mInfiniteGrid.mShowXAxis ? 1.0f : 0.0f;

                // The line that runs up the picture is the Y axis there.
                if ( isFront ) {
                    params.mZAxisColor = params.mYAxisColor;
                }

                params.mZAxisColor.a = mInfiniteGrid.mShowZAxis ? 1.0f : 0.0f;

                // The grid is drawn in the world's origin-relative space. Its plane,
                // axes and lines belong to absolute coordinates, so the shader needs the origin.
                // A multiple of World::kOriginGrid, it is exact in float.
                const core::float3 origin{ mScene ? core::float3{ mScene->GetOrigin() } : core::float3{ 0.0f } };

                for ( core::i32 axis{}; axis < 3; ++axis ) {
                    params.mOriginBits[axis] = std::bit_cast<core::u32>( origin[axis] );
                }

                ctx.SetParameters( params );

                ctx.SetViewport( rhi::ViewportState{}
                    .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) ) ) );

                ctx.Bind( postProcessData.mInfiniteGridPipeline );
                ctx.Draw( 3 );

                // The vertical axis has its own depth. A second draw in the same
                // pass lets scene geometry occlude it independently of the XZ plane.
                if ( mInfiniteGrid.mShowYAxis && !isFront ) {
                    params.mGrid.z = 1.0f;
                    ctx.SetParameters( params );
                    ctx.Draw( 3 );
                }

                ctx.EndRender();
            } ) );
    }

    auto PostEffectsPass::Configure( const RenderGraphKey &key, const AmbientOcclusionSettings &occlusion ) -> void {
        mIsAveraged = key.mTemporal;
        mGtaoSettings = occlusion.mGtao;
        mCortaoSettings = occlusion.mCortao;
        mSsaoSettings = occlusion.mSsao;
    }

    auto PostEffectsPass::GetNoiseFrame() const -> core::u32 {
        constexpr core::u32 kNoiseFrames{ 64 };
        return mIsAveraged ? core::as<core::u32>( mFrameIndex % kNoiseFrames ) : 0u;
    }

    // Lookup tables shipped beside the vendored headers. The occluder table is 24 x 24 x 16
    // R16_UINT texels for 16 rays; the bent-normal table 2^16 R8G8_SNORM entries.
    static constexpr eastl::string_view kCortaoOccluderTablePath{ "Resources/Shaders/slang/vendor/CORTAO/tables/24x24x16x16_R16_UINT.bin" };
    static constexpr eastl::string_view kCortaoBentNormalTablePath{ "Resources/Shaders/slang/vendor/CORTAO/tables/BentNormal16Rays_R8G8_SNORM.bin" };
    static constexpr core::uint3 kCortaoOccluderTableSize{ 24, 24, 16 };
    static constexpr core::usize kCortaoOccluderTableBytes{ 24 * 24 * 16 * sizeof( core::u16 ) };
    static constexpr core::usize kCortaoBentNormalTableBytes{ ( 1u << 16 ) * 2 };

    // Mirrors CortaoSettings in base/Cortao_Helpers.slang: the shader's copy of the user settings.
    struct CortaoShaderSettings {
        core::f32 mMaxScreenRadius{};
        core::f32 mMipBias{};
        core::f32 mMaxSlopeCompensation{};
        core::f32 mBackfaceThreshold{};
        core::f32 mBackfaceBoost{};
        core::f32 mFilterDepthSensitivity{};
        core::f32 mFilterNormalSensitivity{};
        core::u32 mRandomSeed{};
    };

    MKT_NODISCARD static auto ToShaderSettings( const CortaoSettings &settings, const core::u32 noiseFrame ) -> CortaoShaderSettings {
        return CortaoShaderSettings{
            .mMaxScreenRadius = settings.mMaxScreenRadius,
            .mMipBias = settings.mMipBias,
            .mMaxSlopeCompensation = settings.mMaxSlopeCompensation,
            .mBackfaceThreshold = settings.mBackfaceThreshold,
            .mBackfaceBoost = settings.mBackfaceBoost,
            .mFilterDepthSensitivity = settings.mFilterDepthSensitivity,
            .mFilterNormalSensitivity = settings.mFilterNormalSensitivity,
            .mRandomSeed = noiseFrame,
        };
    }

    static auto ReadCortaoTable( const eastl::string_view path, const core::usize bytes ) -> eastl::vector<core::ubyte> {
        std::ifstream file{ std::string{ path.data(), path.size() }, std::ios::binary };
        eastl::vector<core::ubyte> data( bytes );

        if ( !file.read( reinterpret_cast<char *>( data.data() ), static_cast<std::streamsize>( bytes ) ) ) {
            MKT_THROW_RUNTIME_ERROR( "CORTAO lookup table is missing or truncated." );
        }

        return data;
    }

    auto PostEffectsPass::RegisterCortao( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Circular Occluder Ray-Traced Ambient Occlusion: https://github.com/carbonengine/CORTAO
        // The vendored headers do the work; base/Cortao_Helpers.slang and CORTAO*_Comp.slang
        // implement their input and output callbacks on Mikoto's G-buffer.
        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        const auto dimensions{ InferDimensions( mResolution ) };
        const core::uint2 size{ dimensions.first, dimensions.second };

        if ( mCortaoOccluderData.empty() ) {
            mCortaoOccluderData = ReadCortaoTable( kCortaoOccluderTablePath, kCortaoOccluderTableBytes );
            mCortaoBentNormalData = ReadCortaoTable( kCortaoBentNormalTablePath, kCortaoBentNormalTableBytes );
        }

        mCortaoTablesUploaded = false;

        const auto image{ [&]( eastl::string_view name, core::uint2 extent, rhi::Format format, bool persistent ) {
            const auto description{ FGTextureDescription{}
                .SetName( name )
                .SetWidth( extent.x )
                .SetHeight( extent.y )
                .SetFormat( format )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) };

            return graph.Create( description, persistent );
        } };

        // Packed depth and normal, one image per mip so each is a plain graph resource.
        eastl::array<FGTextureHandle, kCortaoMipCount> packed{};

        for ( core::u32 level{}; level < kCortaoMipCount; ++level ) {
            packed[level] = image( string::Format( "Cortao_Packed{}", level ), glm::max( size >> level, core::uint2{ 1 } ), rhi::Format::eR32_UINT, false );
        }

        const auto occlusion{ image( "Cortao_Occlusion", size, rhi::Format::eR32_UINT, false ) };
        const auto output{ image( "Cortao_Output", size, rhi::Format::eRGBA16_FLOAT, true ) };
        info.mScreenSpaceAoTarget = output;
        info.mScreenSpaceAoHasBentNormals = true;

        info.mCortaoOccluderTable = graph.Create( FGTextureDescription{}
            .SetName( "Cortao_OccluderTable" )
            .SetWidth( kCortaoOccluderTableSize.x )
            .SetHeight( kCortaoOccluderTableSize.y )
            .SetDepth( kCortaoOccluderTableSize.z )
            .SetDimensions( rhi::TextureDimension::eTexture3D )
            .SetFormat( rhi::Format::eR16_UINT )
            .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );

        info.mCortaoBentNormalTable = graph.Create( FGBufferDescription{}
            .SetName( "Cortao_BentNormalTable" )
            .SetSizeBytes( kCortaoBentNormalTableBytes )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal ) );

        graph.AddTask( FGTask::Transfer( "Cortao_UploadTables", kOcclusionPassGroup )
            .CopyDestination( info.mCortaoOccluderTable )
            .CopyDestination( info.mCortaoBentNormalTable )
            .RunsWhen( [this] { return !mCortaoTablesUploaded; } )
            .Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                const auto &info{ b.Get<PostProcessModuleInfo>() };
                ctx.UploadTexture( info.mCortaoOccluderTable, mCortaoOccluderData.data(), mCortaoOccluderData.size() );
                ctx.Upload( info.mCortaoBentNormalTable, 0, mCortaoBentNormalData.data(), mCortaoBentNormalData.size() );
                mCortaoTablesUploaded = true;
            } ) );

        const auto prepassPipeline{ graph.CreateCompute( "Cortao_Prepass", "CORTAOPrepass_Comp.slang" ) };
        const auto mainPipeline{ graph.CreateCompute( "Cortao_Main", "CORTAOMain_Comp.slang" ) };
        const auto filterPipeline{ graph.CreateCompute( "Cortao_Filter", "CORTAOFilter_Comp.slang" ) };

        const auto groups{ [size]( core::u32 group, core::u32 pixelsPerThread = 1 ) {
            const auto span{ group * pixelsPerThread };

            return core::uint2{ ( size.x + span - 1 ) / span, ( size.y + span - 1 ) / span };
        } };

        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        {
            auto task{ FGTask::Compute( "Cortao_Prepass", kOcclusionPassGroup ) };
            task.Reads( prepass.mGBufferDistanceTarget )
                .Reads( prepass.mGBufferNormalTarget )
                .Reads( camera );

            for ( const auto target: packed ) {
                task.Writes( target );
            }

            graph.AddTask( task.Executes( [this, packed, camera, prepassPipeline, size, groups]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto &prepass{ b.Get<PrepassModuleInfo>() };

                struct Parameters {
                    SPointer mCamera{};
                    core::uint2 mResolution{};
                    core::u32 mDistances{};
                    core::u32 mNormals{};
                    core::u32 mMipCount{};
                    core::u32 mRandomSeed{};
                    eastl::array<core::u32, kCortaoMaxMips> mTargets{};
                } parameters{
                    .mCamera = ctx.GetAddress( camera ),
                    .mResolution = size,
                    .mDistances = ctx.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mNormals = ctx.GetSRV( prepass.mGBufferNormalTarget ),
                    .mMipCount = kCortaoMipCount,
                    .mRandomSeed = GetNoiseFrame(),
                };

                for ( core::u32 level{}; level < kCortaoMipCount; ++level ) {
                    parameters.mTargets[level] = ctx.GetUAV( packed[level] );
                }

                const auto count{ groups( kCortaoGroupSize ) };
                ctx.Bind( prepassPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( count.x, count.y, 1 );
            } ) );
        }

        {
            auto task{ FGTask::Compute( "Cortao_Main", kOcclusionPassGroup ) };
            task.Reads( prepass.mGBufferNormalTarget )
                .Reads( camera )
                .Reads( info.mCortaoOccluderTable )
                .Reads( info.mCortaoBentNormalTable )
                .Writes( occlusion );

            for ( const auto source: packed ) {
                task.Reads( source );
            }

            graph.AddTask( task.Executes( [this, packed, occlusion, camera, mainPipeline, size, groups]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto &info{ b.Get<PostProcessModuleInfo>() };

                struct Parameters {
                    SPointer mCamera{};
                    SPointer mBentNormalTable{};
                    core::uint2 mResolution{};
                    core::u32 mNormals{};
                    core::u32 mOccluderTable{};
                    core::u32 mOutput{};
                    core::u32 mMipCount{};
                    eastl::array<core::u32, kCortaoMaxMips> mPacked{};
                    CortaoShaderSettings mSettings{};
                } parameters{
                    .mCamera = ctx.GetAddress( camera ),
                    .mBentNormalTable = ctx.GetAddress( info.mCortaoBentNormalTable ),
                    .mResolution = size,
                    .mNormals = ctx.GetSRV( b.Get<PrepassModuleInfo>().mGBufferNormalTarget ),
                    .mOccluderTable = ctx.GetSRV( info.mCortaoOccluderTable ),
                    .mOutput = ctx.GetUAV( occlusion ),
                    .mMipCount = kCortaoMipCount,
                    .mSettings = ToShaderSettings( mCortaoSettings, GetNoiseFrame() ),
                };

                for ( core::u32 level{}; level < kCortaoMipCount; ++level ) {
                    parameters.mPacked[level] = ctx.GetSRV( packed[level] );
                }

                const auto count{ groups( kCortaoMainGroupSize ) };
                ctx.Bind( mainPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( count.x, count.y, 1 );
            } ) );
        }

        // The filter writes 2 x 2 pixels per thread.
        graph.AddTask( FGTask::Compute( "Cortao_Filter", kOcclusionPassGroup )
            .Reads( packed[0] )
            .Reads( occlusion )
            .Reads( camera )
            .Writes( output )
            .Executes( [this, packed, occlusion, output, camera, filterPipeline, size, groups]( ComputeContext &ctx ) {
                struct Parameters {
                    SPointer mCamera{};
                    core::uint2 mResolution{};
                    core::u32 mPacked{};
                    core::u32 mOcclusion{};
                    core::u32 mOutput{};
                    core::f32 mDepthSensitivity{};
                    core::f32 mNormalSensitivity{};
                } parameters{
                    .mCamera = ctx.GetAddress( camera ),
                    .mResolution = size,
                    .mPacked = ctx.GetSRV( packed[0] ),
                    .mOcclusion = ctx.GetSRV( occlusion ),
                    .mOutput = ctx.GetUAV( output ),
                    .mDepthSensitivity = mCortaoSettings.mFilterDepthSensitivity,
                    .mNormalSensitivity = mCortaoSettings.mFilterNormalSensitivity,
                };

                const auto count{ groups( kCortaoGroupSize, 2 ) };
                ctx.Bind( filterPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( count.x + 1, count.y + 1, 1 );
            } ) );
    }

    auto PostEffectsPass::RegisterSsao( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        // Hemisphere-kernel SSAO ( SSAO_Comp.slang ), then a depth-aware blur
        // ( SSAOBlur_Comp.slang ). Only the blurred visibility outlives the frame.
        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        const core::uint2 size{ dimensions.first, dimensions.second };

        const auto image{ [&]( eastl::string_view name, bool persistent ) {
            const auto description{ FGTextureDescription{}
                .SetName( name )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) };

            return graph.Create( description, persistent );
        } };

        const auto occlusion{ image( "Ssao_Occlusion", false ) };
        const auto output{ image( "Ssao_Output", true ) };
        info.mScreenSpaceAoTarget = output;
        info.mScreenSpaceAoHasBentNormals = false;

        const auto occlusionPipeline{ graph.CreateCompute( "Ssao_Occlusion", "SSAO_Comp.slang" ) };
        const auto blurPipeline{ graph.CreateCompute( "Ssao_Blur", "SSAOBlur_Comp.slang" ) };
        const core::uint2 groups{ ( size.x + kSsaoGroupSize - 1 ) / kSsaoGroupSize, ( size.y + kSsaoGroupSize - 1 ) / kSsaoGroupSize };
        const auto &prepass{ graph.GetData<PrepassModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        graph.AddTask( FGTask::Compute( "Ssao_Occlusion", kOcclusionPassGroup )
            .Reads( prepass.mGBufferDistanceTarget )
            .Reads( prepass.mGBufferNormalTarget )
            .Reads( camera )
            .Writes( occlusion )
            .Executes( [this, occlusion, camera, occlusionPipeline, size, groups]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto &prepass{ b.Get<PrepassModuleInfo>() };

                struct Parameters {
                    SPointer mCamera{};
                    core::uint2 mResolution{};
                    core::u32 mDistances{};
                    core::u32 mNormals{};
                    core::u32 mOutput{};
                    core::u32 mSampleCount{};
                    core::f32 mRadius{};
                    core::f32 mBias{};
                    core::u32 mNoiseFrame{};
                } parameters{
                    .mCamera = ctx.GetAddress( camera ),
                    .mResolution = size,
                    .mDistances = ctx.GetSRV( prepass.mGBufferDistanceTarget ),
                    .mNormals = ctx.GetSRV( prepass.mGBufferNormalTarget ),
                    .mOutput = ctx.GetUAV( occlusion ),
                    .mSampleCount = mSsaoSettings.mSamples,
                    .mRadius = mSsaoSettings.mRadius,
                    .mBias = mSsaoSettings.mBias,
                    .mNoiseFrame = GetNoiseFrame(),
                };

                ctx.Bind( occlusionPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( groups.x, groups.y, 1 );
            } ) );

        graph.AddTask( FGTask::Compute( "Ssao_Blur", kOcclusionPassGroup )
            .Reads( prepass.mGBufferDistanceTarget )
            .Reads( occlusion )
            .Writes( output )
            .Executes( [this, occlusion, output, blurPipeline, size, groups]( ComputeContext &ctx, core::Blackboard &b ) {
                struct Parameters {
                    core::uint2 mResolution{};
                    core::u32 mDistances{};
                    core::u32 mSource{};
                    core::u32 mOutput{};
                    core::i32 mRadius{};
                    core::f32 mDepthSigma{};
                } parameters{
                    .mResolution = size,
                    .mDistances = ctx.GetSRV( b.Get<PrepassModuleInfo>().mGBufferDistanceTarget ),
                    .mSource = ctx.GetSRV( occlusion ),
                    .mOutput = ctx.GetUAV( output ),
                    .mRadius = core::as<core::i32>( mSsaoSettings.mBlurRadius ),
                    .mDepthSigma = mSsaoSettings.mBlurDepthSigma,
                };

                ctx.Bind( blurPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( groups.x, groups.y, 1 );
            } ) );
    }

    auto PostEffectsPass::RegisterGtao( FrameGraph &graph ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        const auto dimensions{ rhi::InferDimensions( mResolution ) };
        const core::uint2 size{ dimensions.first, dimensions.second };

        // Depth levels, raw visibility, edges and intermediate denoise steps live for
        // one frame and alias other per-frame memory. Only the final visibility,
        // which shading and presentation read, is a persistent image.
        const auto createTexture{ [&]( eastl::string_view name, core::uint2 extent, bool persistent = false ) {
            const auto description{ FGTextureDescription{}
                .SetName( name )
                .SetWidth( extent.x )
                .SetHeight( extent.y )
                .SetFormat( rhi::Format::eR32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) };

            return graph.Create( description, persistent );
        } };

        const auto depthPipeline{ graph.CreateCompute( "GTAO_Depth_Pipeline", "GTAODepth_Comp.slang" ) };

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
            const auto source{ level == 0 ? graph.GetOrCreate<PrepassModuleInfo>().mGBufferDistanceTarget : info.mGtaoDepthLevels[level - 1] };

            graph.AddTask( FGTask::Compute( string::Format( "GTAO_Depth{}", level ), kOcclusionPassGroup )
                .Reads( source )
                .Writes( target )
                .Executes( [this, depthPipeline, source, target, sourceSize, targetSize, level]( ComputeContext &context ) {
                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::uint2 mSourceSize{};
                        core::uint2 mTargetSize{};
                        core::u32 mCopyLinearDepth{};
                        core::f32 mEffectRadius{};
                        core::f32 mFalloffRange{};
                    } parameters{
                        .mSource = context.GetSRV( source ),
                        .mTarget = context.GetUAV( target ),
                        .mSourceSize = sourceSize,
                        .mTargetSize = targetSize,
                        .mCopyLinearDepth = level == 0 ? 1u : 0u,
                        .mEffectRadius = mGtaoSettings.mRadius * mGtaoSettings.mRadiusMultiplier,
                        .mFalloffRange = mGtaoSettings.mFalloffRange,
                    };

                    context.Bind( depthPipeline );
                    context.SetParameters( parameters );
                    context.DispatchThreads( targetSize, kGtaoGroupSize );
                } ) );

            sourceSize = targetSize;
            targetSize = glm::max( ( targetSize + 1u ) / 2u, core::uint2{ 1 } );
        }

        info.mGtaoRawVisibility = createTexture( "GTAO_RawVisibility", size, mGtaoSettings.mDenoisePasses == 0 );
        info.mGtaoEdges = createTexture( "GTAO_Edges", size );
        const auto mainPipeline{ graph.CreateCompute( "GTAO_Main_Pipeline", "GTAO_Comp.slang" ) };

        auto task{ FGTask::Compute( "GTAO_Main", kOcclusionPassGroup ) };

        task.Reads( graph.GetData<CameraModuleInfo>().mCameraData )
            .Reads( graph.GetData<PrepassModuleInfo>().mGBufferNormalTarget );

        for ( const auto depth: info.mGtaoDepthLevels ) {
            task.Reads( depth );
        }

        task.Writes( info.mGtaoRawVisibility )
            .Writes( info.mGtaoEdges );

        graph.AddTask( task.Executes( [this, mainPipeline, size]( ComputeContext &context, core::Blackboard &blackboard ) {
            const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
            eastl::array<core::u32, kGtaoDepthLevelCount> levels{};
            for ( core::u32 level{}; level < kGtaoDepthLevelCount; ++level ) {
                levels[level] = context.GetSRV( data.mGtaoDepthLevels[level] );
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
                core::u32 mNoiseFrame{};
            } parameters{
                .mCamera = context.GetAddress( blackboard.Get<CameraModuleInfo>().mCameraData ),
                .mDimensions = size,
                .mNormals = context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferNormalTarget ),
                .mTarget = context.GetUAV( data.mGtaoRawVisibility ),
                .mEdges = context.GetUAV( data.mGtaoEdges ),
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
                .mNoiseFrame = GetNoiseFrame(),
            };

            context.Bind( mainPipeline );
            context.SetParameters( parameters );
            context.DispatchThreads( size, kGtaoGroupSize );
        } ) );

        // Filtered over neighbors only. Over time it's anti-aliasing that averages, when it's on; the
        // pattern stands still otherwise, or it would flicker.
        const auto denoisePipeline{ graph.CreateCompute( "GTAO_Denoise_Pipeline", "GTAODenoise_Comp.slang" ) };
        auto source{ info.mGtaoRawVisibility };
        for ( core::u32 pass{}; pass < mGtaoSettings.mDenoisePasses; ++pass ) {
            const bool last{ pass + 1 == mGtaoSettings.mDenoisePasses };
            const auto target{ createTexture( string::Format( "GTAO_Denoised{}", pass ), size, last ) };
            const auto edges{ info.mGtaoEdges };
            graph.AddTask( FGTask::Compute( string::Format( "GTAO_Denoise{}", pass ), kOcclusionPassGroup )
                .Reads( source )
                .Reads( edges )
                .Writes( target )
                .Executes( [this, denoisePipeline, source, target, edges, size]( ComputeContext &context ) {
                    struct Parameters {
                        core::u32 mSource{};
                        core::u32 mTarget{};
                        core::u32 mEdges{};
                        core::uint2 mDimensions{};
                        core::f32 mStrength{};
                    } parameters{
                        .mSource = context.GetSRV( source ),
                        .mTarget = context.GetUAV( target ),
                        .mEdges = context.GetSRV( edges ),
                        .mDimensions = size,
                        .mStrength = mGtaoSettings.mDenoiseStrength,
                    };

                    context.Bind( denoisePipeline );
                    context.SetParameters( parameters );
                    context.DispatchThreads( size, kGtaoGroupSize );
                } ) );
            source = target;
        }
        info.mScreenSpaceAoTarget = source;
        info.mScreenSpaceAoHasBentNormals = false;
    }

    static auto HasBloom( const FrameGraph &graph ) -> bool {
        return GetBloomStrength( graph.GetData<PostProcessModuleInfo>().mBloomSettings ) > 0.0f;
    }

    auto PostEffectsPass::RegisterBloom( FrameGraph &graph, FGTextureHandle picture, FGTextureHandle emission ) -> void {
        // https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/
        MKT_BEGIN_PROFILER_NAMED();

        auto& info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        info.mBloomSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Bloom_LinearClamp" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eClampToEdge ) );

        info.mBloomDownSamplePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "BloomDownSample_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( false )
            .SetDepthWrite( false )
            .SetBlendEnable( false )
            .PushShader( "BloomDown_Vert.slang", FGStageType::eVertex )
            .PushShader( "BloomDown_Frag.slang", FGStageType::ePixel ) );

        info.mBloomUpSamplePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "BloomUpSample_Pipeline" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .SetCullMode( rhi::CullMode::eNone )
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
                .SetDimensions( rhi::TextureDimension::eTexture2D )
                .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
                .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) };

            // Every level except the final result only lives inside the bloom passes,
            // so its memory aliases other transients (and the other bloom levels).
            const auto down{ graph.CreateTransient( image ) };
            const bool isLast{ mip + 1 == kMaxBloomChainImages };
            image.SetName( string::Format( "Bloom Reconstructed Mip {}", mip ) );

            // The smallest level is already reconstructed. All other levels
            // combine their original detail with the lower-resolution result.
            // Mip 0's reconstruction is the bloom result read by tone mapping, and it
            // must survive frames where bloom is disabled, so it is not transient.
            FGTextureHandle reconstructed{ down };

            if ( mip == 0 && !isLast ) {
                reconstructed = graph.Create( image );
            }
            else if ( !isLast ) {
                reconstructed = graph.CreateTransient( image );
            }

            info.mBloomChainImages.emplace_back( PostProcessModuleInfo::ImageDescription{
                .mWidth = width,
                .mHeight = height,
                .mImage = down,
                .mReconstructed = reconstructed } );
        }

        info.mBloomResult = info.mBloomChainImages.front().mReconstructed;

        for ( core::u32 mip{}; mip < kMaxBloomChainImages; ++mip ) {
            auto downSample{ FGTask::Raster( string::Format( "BloomDownSample Mip {}", mip ), kPassGroup )
                .Reads( mip == 0 ? picture : info.mBloomChainImages[mip - 1].mImage )
                .ColorAttachment( info.mBloomChainImages[mip].mImage ) };

            if ( mip == 0 && emission.mHandle ) {
                downSample.Reads( emission );
            }

            graph.AddTask( downSample
                .RunsWhen( [&graph] { return HasBloom( graph ); } )
                .Executes( [this, mip]( RasterContext& ctx, core::Blackboard& blackboard ) {
                    const auto& post{ blackboard.Get<PostProcessModuleInfo>() };
                    const auto input{ mip == 0 ? post.mBloomSource : post.mBloomChainImages[mip - 1].mImage };
                    const auto& target{ post.mBloomChainImages[mip] };
                    struct DrawParams {
                        core::u32 mSamplerID;
                        core::u32 mTargetImageID;
                        core::f32 mThreshold;
                        core::f32 mLimit;
                        core::u32 mPrefilter;
                    } params{
                        .mSamplerID = ctx.GetSampler( post.mBloomSampler ),
                        .mTargetImageID = ctx.GetSRV( input ),
                        .mThreshold = GetBloomThreshold( post.mBloomSettings, mExposure ),
                        .mLimit = kBrightestBloom / mExposure,
                        .mPrefilter = mip == 0 ? 1u : 0u,
                    };

                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( rhi::Rect{ core::as<core::i32>( target.mWidth ), core::as<core::i32>( target.mHeight ) } )
                        .AddRenderTarget( target.mImage, rhi::kColorBlack, rhi::LoadOp::eClear ) );

                    ctx.SetViewport( rhi::ViewportState{}
                        .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( target.mWidth ), core::as<core::f32>( target.mHeight ) ) ) );

                    ctx.SetParameters( params );

                    ctx.Bind( post.mBloomDownSamplePipeline );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } ) );
        }
        
        mBloomPicture = picture;
        mBloomEmission = emission;

        for ( core::i32 mip{ core::as<core::i32>( kMaxBloomChainImages ) - 2 }; mip >= 0; --mip ) {
            graph.AddTask( FGTask::Raster( string::Format( "BloomUpSample Mip {} to {}", mip + 1, mip ), kPassGroup )
                .Reads( info.mBloomChainImages[mip + 1].mReconstructed )
                .Reads( info.mBloomChainImages[mip].mImage )
                .ColorAttachment( info.mBloomChainImages[mip].mReconstructed )
                .RunsWhen( [&graph] { return HasBloom( graph ); } )
                .Executes( [mip]( RasterContext& ctx, core::Blackboard& blackboard ) {
                    const auto& post{ blackboard.Get<PostProcessModuleInfo>() };

                    const auto& target{ post.mBloomChainImages[mip] };
                    struct DrawParams {
                        core::u32 mSamplerID{};
                        core::u32 mLowerImageID{};
                        core::u32 mDetailImageID{};
                        core::f32 mScatter{};
                        core::f32 mRadius{};
                    } params{
                        .mSamplerID = ctx.GetSampler( post.mBloomSampler ),
                        .mLowerImageID = ctx.GetSRV( post.mBloomChainImages[mip + 1].mReconstructed ),
                        .mDetailImageID = ctx.GetSRV( target.mImage ),
                        .mScatter = post.mBloomSettings.mScatter,
                        .mRadius = post.mBloomSettings.mRadius,
                    };

                    ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( rhi::Rect{ core::as<core::i32>( target.mWidth ), core::as<core::i32>( target.mHeight ) } )
                        .AddRenderTarget( target.mReconstructed, rhi::kColorBlack, rhi::LoadOp::eClear ) );

                    ctx.SetViewport( rhi::ViewportState{}
                        .AddViewportAndScissorRect( rhi::Viewport( core::as<core::f32>( target.mWidth ), core::as<core::f32>( target.mHeight ) ) ) );

                    ctx.SetParameters( params );

                    ctx.Bind( post.mBloomUpSamplePipeline );
                    ctx.Draw( 3 );
                    ctx.EndRender();
                } ) );
        }
    }

    auto PostEffectsPass::RegisterPostProcess( FrameGraph& graph, material::PostProcessStage stage, FGTextureHandle source ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( stage != material::PostProcessStage::eBeforeToneMapping && stage != material::PostProcessStage::eAfterToneMapping ) {
            MKT_THROW_INVALID_ARGUMENT( "Invalid post-process material stage." );
        }

        const bool before{ stage == material::PostProcessStage::eBeforeToneMapping };
        const core::cstr prefix{ before ? "PostProcessMaterials_BeforeToneMapping" : "PostProcessMaterials_AfterToneMapping" };

        // Both kinds of view read these, also when nothing wrote them.
        const auto depthOfFieldColor{ graph.GetOrCreate<DepthOfFieldModuleInfo>().mColor };
        const auto tonemapColor{ graph.GetOrCreate<GeomShadingModuleInfo>().mTonemapColor };
        graph.GetOrCreate<DisplayEffectsModuleInfo>();
        const bool fixedSource{ source.mHandle != FGResources::kInvalidResourceHandle };

        if ( !fixedSource ) {
            source = before ? depthOfFieldColor : tonemapColor;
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
            .SetFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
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
            .AddColorFormat( graph.GetOrCreate<GeomShadingModuleInfo>().mLightFormat )
            .PushShader( "FullQuad_Vert.slang", FGStageType::eVertex )
            .PushShader( "PostProcessMaterial_Frag.slang", FGStageType::ePixel ) );

        // Select active component owners, filter their materials by stage,
        // and upload their packed records. The graph transitions the buffer.
        graph.AddTask( FGTask::Transfer( string::Format( "{}_Filter", prefix ), kPassGroup )
            .CopyDestination( GetMaterialStage( graph.GetData<PostProcessModuleInfo>(), stage ).mMaterials )
            .Executes( [this, stage]( TransferContext& ctx, core::Blackboard& b ) {
                SetupPostProcessMaterials( ctx, b, stage );
            } ) );

        // Compose materials in order so each application consumes the previous color.
        // Copy the source even with no materials to keep removal and stage changes immediate.
        auto task{ FGTask::Raster( string::Format( "{}_Graphics", prefix ), kPassGroup ) };

        task.Reads( source );
        // Image-only material previews intentionally have no scene camera/depth.
        const auto *camera{ graph.TryGetData<CameraModuleInfo>() };
        const auto *prepass{ graph.TryGetData<PrepassModuleInfo>() };

        if ( camera && prepass && camera->mCameraData.mHandle && prepass->mPrepassDepthTarget.mHandle ) {
            task.Reads( camera->mCameraData )
                .Reads( prepass->mPrepassDepthTarget );

            // Only some materials look at it ( mNeedsSceneNormals ).
            if ( prepass->mGBufferNormalTarget.mHandle ) {
                task.Reads( prepass->mGBufferNormalTarget );
            }
        }

        task.Reads( info.mMaterials )
            .ColorAttachment( info.mColorImage );

        if ( !before && !fixedSource ) {
            const auto& effects{ graph.GetData<DisplayEffectsModuleInfo>() };
            // Camera effects can be toggled without rebuilding the graph.
            task.Reads( effects.mVignetteCompositeTarget );
        }

        graph.AddTask( task.Executes( [this, stage, source, before, fixedSource]( RasterContext& ctx, core::Blackboard& b ) {
            const auto& info{ GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ) };
            const auto& effects{ b.Get<DisplayEffectsModuleInfo>() };
            // The visualized blur amounts are shown as they are.
            const bool visualized{ b.Get<DepthOfFieldModuleInfo>().mVisualized };
            const auto dimensions{ InferDimensions( mResolution ) };

            auto input{ source };

            if ( !before && !fixedSource ) {
                if ( effects.mVignetteEnabled ) {
                    input = effects.mVignetteCompositeTarget;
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
                core::float2 mChromaticAberration{};
                core::u64 mCamera{};
                core::u32 mDepth{};
                core::u32 mHasDepth{};
                core::u32 mNormal{};
                core::u32 mHasNormal{};
            } parameters{
                .mMaterials = ctx.GetAddress( info.mMaterials ),
                .mSceneImage = ctx.GetSRV( input ),
                .mSampler = ctx.GetSampler( info.mSampler ),
                .mMaterialCount = visualized ? 0u : info.mMaterialCount,
                .mStage = core::as<core::u32>( stage ),
                .mElapsedSeconds = core::as<core::f32>( core::TimeService::Get()->GetTime() ),
                .mChromaticAberration = visualized ? core::float2{} : info.mChromaticAberration,
                .mCamera = hasDepth ? ctx.GetAddress( camera->mCameraData ) : 0u,
                .mDepth = hasDepth ? ctx.GetSRV( prepass->mPrepassDepthTarget ) : 0u,
                .mHasDepth = hasDepth ? 1u : 0u,
                .mNormal = hasDepth && mNeedsSceneNormals[before ? 0 : 1] ? ctx.GetSRV( prepass->mGBufferNormalTarget ) : 0u,
                .mHasNormal = hasDepth && mNeedsSceneNormals[before ? 0 : 1] ? 1u : 0u
            };

            ctx.BeginRender( RenderBeginDescription{}
                .SetRenderArea( rhi::Rect{ core::as<core::i32>( dimensions.first ),
                        core::as<core::i32>( dimensions.second ) } )
                .AddRenderTarget( info.mColorImage, rhi::kColorTransparent, rhi::LoadOp::eClear ) );

            ctx.Bind( info.mPipeline );
            ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                rhi::Viewport{ core::as<core::f32>( dimensions.first ), core::as<core::f32>( dimensions.second ) } ) );
            ctx.SetParameters( parameters );
            ctx.Draw( 3 );

            ctx.EndRender();
        } ) );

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

    auto PostEffectsPass::SetupPostProcessMaterials( TransferContext& ctx, core::Blackboard& b, material::PostProcessStage stage ) -> void {
        MKT_BEGIN_PROFILER();

        auto& info{ GetMaterialStage( b.Get<PostProcessModuleInfo>(), stage ) };

        info.mGraphPayload.Begin();

        if ( mPreviewMaterial ) {
            mPostProcessMaterials.clear();
            info.mChromaticAberration = {};

            if ( mPreviewMaterial->mStage == core::as<core::u32>( stage ) ) {
                mPostProcessMaterials.push_back( *mPreviewMaterial );
                mPostProcessMaterials.back().mGraph = info.mGraphPayload.Append( ctx, mPreviewGraph );
                info.mChromaticAberration = mPreviewChromaticAberration;
            }
        }
        else {
            const auto [width, height]{ InferDimensions( mResolution ) };
            CollectPostProcessMaterials( mScene, mCamera, stage,
                core::as<core::f32>( width ) / core::as<core::f32>( height ), mPostProcessMaterials,
                info.mChromaticAberration, mVolumeContributions, ctx, info.mGraphPayload );
        }

        info.mMaterialCount = core::as<core::u32>( mPostProcessMaterials.size() );

        // The ABI record is fully initialized, including explicit padding. Keep
        // unchanged grades resident rather than allocating/uploading staging data
        // every frame; a new graph has an empty cache and uploads on first use.
        const auto bytes{ MKT_VECTOR_SIZE_BYTES( mPostProcessMaterials ) };
        const auto previousAddress{ ctx.GetAddress( info.mMaterials ) };
        const auto programAddress{ info.mGraphPayload.Prepare( ctx, info.mMaterials, bytes ) };
        for ( auto& material: mPostProcessMaterials ) {
            if ( material.mGraph.mProgram != 0 ) {
                material.mGraph.mProgram += programAddress - 1;
            }
        }
        if ( previousAddress != ctx.GetAddress( info.mMaterials ) ) {
            info.mUploadedMaterials.clear();
        }
        info.mGraphPayload.Upload( ctx, info.mMaterials, bytes );
        const bool changed{ info.mUploadedMaterials.size() != mPostProcessMaterials.size() ||
            ( bytes != 0 && std::memcmp( info.mUploadedMaterials.data(), mPostProcessMaterials.data(), bytes ) != 0 ) };
        if ( changed ) {
            if ( bytes != 0 ) {
                ctx.Upload( info.mMaterials, 0, mPostProcessMaterials.data(), bytes );
            }
            info.mUploadedMaterials = mPostProcessMaterials;
        }
    }

    auto PostEffectsPass::RegisterExposureHistory( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };

        if ( !info.mExposureHistory.mHandle ) {
            info.mExposureHistory = graph.Create( FGBufferDescription{}
                .SetName( "Exposure_History" )
                .SetSizeBytes( sizeof( core::float4 ) )
                .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource ) );
        }
    }

    auto PostEffectsPass::RegisterEyeAdaptationPass( FrameGraph &graph, FGTextureHandle hdrSource ) -> void {
        auto &info{ graph.GetOrCreate<PostProcessModuleInfo>() };
        constexpr core::u32 histogramBins{ 256 };
        info.mExposureHistogram = graph.Create( FGBufferDescription{}
            .SetName( "Exposure_Histogram" )
            .SetSizeBytes( histogramBins * sizeof( core::u32 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        RegisterExposureHistory( graph );

        info.mExposureReadback = graph.Create( FGBufferDescription{}
            .SetName( "Exposure_Readback" )
            .SetSizeBytes( sizeof( core::float4 ) )
            .SetUsage( rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eReadback ) );

        const eastl::array<core::cstr, 3> names{ "Exposure_ResetHistogram", "Exposure_BuildHistogram", "Exposure_Adaptation" };
        const eastl::array<core::cstr, 3> shaders{ "ExposureHistogramReset_Comp.slang", "ExposureHistogram_Comp.slang", "ExposureAdaptation_Comp.slang" };
        for ( core::u32 stage{}; stage < names.size(); ++stage ) {
            const auto pipeline{ graph.CreateCompute( string::Format( "{}_Pipeline", names[stage] ), shaders[stage] ) };

            auto task{ FGTask::Compute( names[stage], kPassGroup ) };

            task.Uses( FGPipelineStage::eComputeShader, info.mExposureHistogram, stage == 2 ? FGResourceAccess::eRead : FGResourceAccess::eWrite );

            if ( stage == 1 ) {
                task.Reads( hdrSource )
                    .Reads( graph.GetData<PrepassModuleInfo>().mGBufferColorTarget );
            }

            if ( stage == 2 ) {
                task.Writes( info.mExposureHistory );
            }

            // Other modes know their exposure without looking at the picture, and the colors of the
            // depth of field view have no brightness to measure.
            task.RunsWhen( [&graph] {
                return graph.GetData<PostProcessModuleInfo>().mExposureSettings.mMode == scene::ExposureMode::eAutomatic &&
                       !graph.GetData<DepthOfFieldModuleInfo>().mVisualized;
            } );

            graph.AddTask( task.Executes( [this, stage, pipeline, hdrSource]( ComputeContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                const auto dimensions{ InferDimensions( mResolution ) };
                const auto &settings{ data.mExposureSettings };

                // Matches Exposure_Helpers.slang.
                struct Parameters {
                    core::u64 mHistogram{};
                    core::u64 mHistory{};

                    core::u32 mSource{};
                    core::u32 mWidth{};
                    core::u32 mHeight{};
                    core::u32 mReset{};

                    core::u32 mCenterWeighted{};
                    core::f32 mLowPercentile{};
                    core::f32 mHighPercentile{};
                    core::f32 mPerceivedLightness{};

                    core::f32 mMinimumEv{};
                    core::f32 mMaximumEv{};
                    core::f32 mCompensation{};
                    core::f32 mPreExposure{};

                    core::f32 mDeltaTime{};
                    core::f32 mSpeedUp{};
                    core::f32 mSpeedDown{};
                    core::u32 mSurfaceColors{};

                    eastl::array<core::f32, scene::kNightAndDayPoints> mNightAndDay{};
                } parameters{
                    .mHistogram = context.GetAddress( data.mExposureHistogram ),
                    .mHistory = stage == 2 ? context.GetAddress( data.mExposureHistory ) : 0u,
                    .mSource = stage == 1 ? context.GetSRV( hdrSource ) : 0u,
                    .mWidth = core::as<core::u32>( dimensions.first ),
                    .mHeight = core::as<core::u32>( dimensions.second ),
                    .mReset = data.mResetExposure ? 1u : 0u,
                    .mCenterWeighted = settings.mCenterWeighted ? 1u : 0u,
                    .mLowPercentile = settings.mLowPercentile,
                    .mHighPercentile = settings.mHighPercentile,
                    .mPerceivedLightness = settings.mPerceivedLightness,
                    .mMinimumEv = settings.mMinimumEv,
                    .mMaximumEv = settings.mMaximumEv,
                    .mCompensation = settings.mCompensation,
                    .mPreExposure = kPhotometricScale,
                    .mDeltaTime = data.mExposureDeltaTime,
                    .mSpeedUp = settings.mSpeedUp,
                    .mSpeedDown = settings.mSpeedDown,
                    .mSurfaceColors = stage == 1 ? context.GetSRV( blackboard.Get<PrepassModuleInfo>().mGBufferColorTarget ) : 0u,
                    .mNightAndDay = settings.mNightAndDay,
                };
                context.Bind( pipeline );
                context.SetParameters( parameters );
                constexpr core::u32 groupSize{ 16 };
                context.Dispatch( stage == 1 ? ( dimensions.first + groupSize - 1 ) / groupSize : 1,
                    stage == 1 ? ( dimensions.second + groupSize - 1 ) / groupSize : 1, 1 );
            } ) );
        }

        // The measured brightness for the editor, a few frames late. Nothing in the graph reads the copy.
        graph.AddTask( FGTask::Transfer( "Exposure_Copy", kPassGroup )
            .CopySource( info.mExposureHistory )
            .CopyDestination( info.mExposureReadback )
            .KeepAlive()
            .RunsWhen( [&graph] {
                return graph.GetData<PostProcessModuleInfo>().mExposureSettings.mMode == scene::ExposureMode::eAutomatic;
            } )
            .Executes( []( TransferContext &context, core::Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<PostProcessModuleInfo>() };
                context.CopyBuffer( data.mExposureHistory, data.mExposureReadback );
            } ) );

        graph.RegisterReadback( []( core::Blackboard &blackboard, const FGResources &manager ) {
            auto &data{ blackboard.Get<PostProcessModuleInfo>() };
            const auto *history{ static_cast<const core::float4 *>( manager.GetBufferMappedAddress( data.mExposureReadback ) ) };
            data.mMeteredEv.reset();
            data.mMeteredExposure.reset();

            if ( history && data.mExposureSettings.mMode == scene::ExposureMode::eAutomatic ) {
                data.mMeteredEv = history->x;

                // Nothing is measured before the first frame is through.
                if ( std::isfinite( history->z ) && history->z > 0.0f ) {
                    data.mMeteredExposure = history->z;
                }
            }
        }, true );

        mAdaptsExposure = true;
    }

    auto PostEffectsPass::Prepare( core::Blackboard &blackboard ) -> void {
        if ( !blackboard.Contains<PostProcessModuleInfo>() ) {
            return;
        }

        auto &post{ blackboard.Get<PostProcessModuleInfo>() };

        UpdateGraphInputs( material::PostProcessStage::eBeforeToneMapping );
        UpdateGraphInputs( material::PostProcessStage::eAfterToneMapping );

        if ( mBloomPicture.mHandle ) {
            PrepareBloom( post );
        }

        if ( mAdaptsExposure ) {
            PrepareExposure( post );
        }
    }

    auto PostEffectsPass::PrepareBloom( PostProcessModuleInfo &post ) -> void {
        const auto materialBloom{ GetViewBloom( mScene, mCamera, mBloomSettings, mVolumeContributions ) };
        post.mBloomSettings = materialBloom ? *materialBloom : mBloomSettings;

        // The project's glow is for materials that ask for it; everything else starts from the whole picture.
        const bool isPerMaterial{ !materialBloom && post.mBloomSettings.mMethod == BloomMethod::eGlow && mBloomEmission.mHandle };
        post.mBloomSource = isPerMaterial ? mBloomEmission : mBloomPicture;
    }

    auto PostEffectsPass::PrepareExposure( PostProcessModuleInfo &post ) -> void {
        const bool wasAutomatic{ mExposureWasActive };
        const auto time{ core::TimeService::Get()->GetTime() };
        const auto revision{ mCamera ? mCamera->GetExposureRevision() : 0 };
        const auto projection{ mCamera ? mCamera->GetProjection() : core::float4x4{ 1.0f } };

        post.mExposureSettings = scene::GetViewExposure( mScene, mCamera );
        post.mExposureDeltaTime = core::as<core::f32>( glm::clamp( time - mLastExposureTime, 0.0, 0.25 ) );
        post.mResetExposure = mResetExposure || !wasAutomatic || revision != mExposureRevision ||
            projection != mExposureProjection || time - mLastExposureTime > 1.0;

        mExposureProjection = projection;
        mExposureRevision = revision;
        mLastExposureTime = time;
        mExposureWasActive = post.mExposureSettings.mMode == scene::ExposureMode::eAutomatic;
        mResetExposure = false;
    }

}// namespace mikoto::graphics
