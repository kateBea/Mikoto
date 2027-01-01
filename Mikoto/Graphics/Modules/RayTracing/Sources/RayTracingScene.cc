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
#include <cstring>
#include <exception>
#include <limits>

#include <ankerl/unordered_dense.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <EASTL/array.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/HairModule.hh>
#include <Graphics/Modules/Geometry/HairWorld.hh>
#include <Graphics/Modules/Landscape/GrassModule.hh>
#include <Graphics/Modules/Landscape/TerrainMaps.hh>
#include <Graphics/Modules/Landscape/TerrainModule.hh>
#include <Graphics/Modules/Landscape/WaterSimulationModule.hh>
#include <Graphics/Modules/PostProcessing/CameraLens.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Memory/HeapAllocator.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/ScreenContent.hh>
#include <Scene/Wind.hh>
#include <Scene/World.hh>

// What rays may meet, collected from the world and packed for the GPU: instances, materials, lights,
// emitters and the light tree. Their shapes are in RayTracingGeometry.cc.

// Per-frame ray tracing state: view constants, frame/denoiser/reconstruction
// uploads, previous-pose history and the bindless resource table.

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;
    using namespace scene;

    // =================================================
    // The scene
    // =================================================

    // Least vertical and horizontal room, in metres, kept around a traced water plane's grid for
    // its waves; the water's own wave depth widens it.
    static constexpr f32 kWaterTraceBoundsMargin{ 2.0f };
    // How far an infinite ocean's traced grid reaches ( RayTracingWaterSurface_Comp ).
    static constexpr f32 kOceanTraceReach{ 8000.0f };

    // Near ( LOD 0 ) blade slots traced per terrain: 7 vertices and 5 triangles each. Slots no
    // blade fills this frame are inactive; blades past the budget are not traced.
    static constexpr u32 kRayGrassBladeBudget{ 65536 };

    // Strands traced per groom. A larger groom traces a subset spread over it ( GetHairStrandStride ),
    // each strand as much wider as it stands for more ( RayTracingHairSurface_Comp ).
    static constexpr u32 kRayHairStrandBudget{ 16384 };

    // DOTS: two crossed strips per traced strand.
    static constexpr u32 kRayHairStripsPerStrand{ 2 };

    // Tubes hold a point where strips need four vertices, so as much memory traces four times the strands.
    static constexpr u32 kRayHairTubeBudget{ 4 * kRayHairStrandBudget };

    // Hair traced outside path tracing ( hybrid reflections ) is a rough surface of its colour.
    static constexpr f32 kRayHairHybridRoughness{ 0.5f };

    using CachedMeshGeometry = WorldRayTracingData::CachedMeshGeometry;

    WorldRayTracingData::WorldRayTracingData() {
        // Packed shape streams: shading reads them and bottom levels build from their positions.
        mAttributes->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Attributes" )
            .SetByteSize( 65'536 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetCpuAccessType( AccessType::eRead );
        mIndices->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Indices" )
            .SetByteSize( kTriangleIndexCount * sizeof( u32 ) )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal )
            .SetCpuAccessType( AccessType::eRead );
        // GPU-deformed shapes: written by RayTracing_Deform, read by builds and shading.
        mDeformed->mDescription = rhi::BufferCreateDescription{}
            .SetName( "RayTracing_Deformed" )
            .SetByteSize( 65'536 )
            .SetBufferUsage( BufferUsageFlagsBits::Structured | BufferUsageFlagsBits::CopySource |
                BufferUsageFlagsBits::CopyDest | BufferUsageFlagsBits::AccelStructureBuildInput )
            .SetHeapType( HeapType::eDeviceLocal );
    }

    // Looks that only show where the eye sees them ( PathTracing_Drawn.slang ).
    static auto IsDrawnModel( const u32 model ) -> bool {
        return model == as<u32>( material::SurfaceModel::eAnime ) || model == as<u32>( material::SurfaceModel::eToon ) ||
               model == as<u32>( material::SurfaceModel::eCell );
    }

    // Each test covers its gate in the shaders: a material a gate would skip always sets the gate's feature here.
    // Emission has no gate, so nothing has to be compiled for it.
    auto RayTracingModule::GetMaterialFeatures( const MeshMaterialInfo &material ) -> u32 {
        static constexpr u32 kLobes{ ( kPathFeatureCutout | ( kPathFeatureCutout - 1u ) ) & ~kPathFeatureEmission };

        u32 features{ material.mFlags.w & kLobes };
        features |= material.mFlags.x == kHairMaterialModel ? kPathFeatureHair : 0u;
        features |= material.mGraph.mProgram != 0 ? kPathFeatureMaterialGraph : 0u;
        features |= material.mSurface.w > 0.0f ? kPathFeatureDiffuseRoughness : 0u;
        features |= material.mConductorEta.w != 0.0f ? kPathFeatureMeasuredConductor : 0u;
        features |= IsDrawnModel( material.mFlags.x ) ? kPathFeatureDrawn : 0u;
        features |= material.mFlags.x == as<u32>( material::SurfaceModel::eAnime ) && material.mAnimeExtra.y > 0.0f ? kPathFeatureBehindHair : 0u;
        return features;
    }

    // What a scene's materials and surfaces need ( kPathFeature* ).
    static auto GetScenePathFeatures( eastl::span<const Material> materials, eastl::span<const SurfaceInstance> surfaces ) -> u32 {
        u32 features{};

        for ( const auto &material: materials ) {
            features |= RayTracingModule::GetMaterialFeatures( material );
        }

        for ( const auto &surface: surfaces ) {
            features |= surface.mKind == RaySurfaceKind::eTerrain ? kPathFeatureTerrain : 0u;
            features |= surface.mKind == RaySurfaceKind::eWater ? kPathFeatureWater : 0u;
            features |= surface.mKind == RaySurfaceKind::eHair ? kPathFeatureHair : 0u;
        }

        return features;
    }

    static constexpr f32 kPi{ 3.14159265358979323846f };

    // Emitted radiance of a packed material in shader units: OpenPBR's colour × luminance, or an
    // area emitter's light radiance.
    MKT_NODISCARD static auto GetMaterialEmission( const Material &material ) -> float3 {
        return float3{ material.mEmission };
    }

    // Area lights choose their own sidedness; emissive materials emit from both faces
    // exactly when they are double-sided.
    MKT_NODISCARD static auto IsEmissionTwoSided( const Material &material ) -> bool {
        const auto flags{ material.mFlags.y };

        if ( flags & kMaterialAreaEmitterBit ) {
            return ( flags & kMaterialTwoSidedEmissionBit ) != 0;
        }

        return ( flags & kMaterialDoubleSidedBit ) != 0;
    }

    // PBRT attaches radiance to the shape, independently of its scattering material.
    // A model-root light covers its descendant meshes; a nearer light overrides that binding.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    /** An IES profile on a point or spot light: its axes, and one plus its index in @p profiles in mProfileTangent.w until packed. */
    static auto AttachLightProfile( const LightObject &source, const float3 &axis, const float4x4 &world, Light &light,
        eastl::vector<const IesProfile *> &profiles ) -> void {
        const auto *profile{ source.GetIesProfile().get() };
        const f32 axisLength{ glm::length( axis ) };

        if ( !profile || axisLength <= 0.0f ) {
            return;
        }

        const float3 nadir{ axis / axisLength };
        float3 tangent{ float3{ world[0] } - nadir * glm::dot( float3{ world[0] }, nadir ) };
        tangent = glm::dot( tangent, tangent ) > 0.0f ? glm::normalize( tangent ) : glm::normalize( glm::cross( nadir, glm::abs( nadir.y ) < 0.9f ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } ) );

        profiles.push_back( profile );
        light.mProfileNadir = float4{ nadir, 0.0f };
        light.mProfileTangent = float4{ tangent, std::bit_cast<f32>( as<u32>( profiles.size() ) ) };
    }

    // PBRT DiffuseAreaLight: constant emitted radiance on a finite shape.
    // Use a local XY rectangle facing +Z; two triangles share the existing emitter sampler.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    // https://pbr-book.org/4ed/Shapes/Triangle_Meshes
    static auto BuildRectangleEmitter( const AreaLight &light, const float4x4 &world,
        RectangleEmitter &shape ) -> bool {
        const auto halfSize{ 0.5f * light.GetSize() };
        const float3 radiance{ light.GetColor() * GetShaderIntensity( light ) };

        if ( halfSize.x <= 0.0f || halfSize.y <= 0.0f ) {
            return false;
        }

        const eastl::array<float2, 4> corners{
            float2{ -halfSize.x, -halfSize.y }, float2{ halfSize.x, -halfSize.y },
            float2{ halfSize.x, halfSize.y }, float2{ -halfSize.x, halfSize.y }
        };

        for ( usize index{}; index < corners.size(); ++index ) {
            shape.mCorners[index] = world * float4{ corners[index], 0, 1 };
        }

        // Keep the local +Z emission side under reflections, just as PBRT transforms normals.
        if ( glm::determinant( glm::mat3{ world } ) < 0.0f ) {
            eastl::swap( shape.mCorners[1], shape.mCorners[3] );
        }

        const auto normal{ glm::cross( shape.mCorners[1] - shape.mCorners[0], shape.mCorners[3] - shape.mCorners[0] ) };
        const f32 area{ glm::length( normal ) };

        if ( area <= 0.0f ) {
            return false;
        }

        shape.mNormal = normal / area;
        shape.mRadiance = glm::max( radiance, float3{ 0 } );
        shape.mTwoSided = light.IsTwoSided();
        return true;
    }

    auto RayTracingModule::PrepareScene( const scene::World *scene, const TextureHandle &environment ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        const bool hasMeshes{ scene != nullptr && mMeshesVisible };
        SceneInputs inputs{};

        if ( hasMeshes ) {
            CollectMeshes( *scene );
            inputs = mTracedMeshes.mTables;
            Hash( inputs.mHash, mTracedMeshes.mContentHash );
            Hash( inputs.mTopologyHash, mTracedMeshes.mTopologyHash );
            Hash( inputs.mLightingHash, mTracedMeshes.mLightingHash );
        }

        CollectEnvironment( environment, inputs );

        // Camera changes reset accumulation independently of the packed scene.
        Hash( inputs.mHash, scene );
        Hash( inputs.mHash, mMeshesVisible );
        Hash( inputs.mHash, mConfiguration.mPathTracingEnabled );
        mSharedRay->mAreEmittersSampled |= SamplesEmitters( mConfiguration );
        Hash( inputs.mHash, mSharedRay->mAreEmittersSampled );
        Hash( inputs.mHash, environment.GetPtr() );
        Hash( inputs.mHash, inputs.mCubeEnvironment );
        Hash( inputs.mHash, mViewEffects.mControl.x );
        if ( mViewEffects.mControl.x != 0 ) {
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunDirection );
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunIlluminance );
        }

        if ( scene ) {
            CollectSurfaces( *scene, inputs );
            CollectLights( *scene, inputs );
        }

        // Membership, mesh replacement and index ordering can change while the
        // total vertex count stays the same. Include correspondence in the cache key.
        Hash( inputs.mHash, inputs.mTopologyHash );

        // Lighting changes need responsive histories, not new vertex/index data.
        Hash( inputs.mLightingHash, scene );
        Hash( inputs.mLightingHash, mViewEffects.mBackground.w );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunDirection );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunIlluminance );
        for ( const auto &light: inputs.mLights ) {
            Hash( inputs.mLightingHash, light );
        }
        if ( mLightingRevision != inputs.mLightingHash ) {
            ResetAccumulation();
            mLightingRevision = inputs.mLightingHash;
        }

        // The meshes' textures come first ( TracedMeshes::mTables ). They and the meshes get finer as they are streamed,
        // which packs the scene anew but shows no other one.
        const auto streamed{ hasMeshes ? mTracedMeshes.mTables.mTextures.size() : 0 };

        for ( auto index{ streamed }; index < inputs.mTextures.size(); ++index ) {
            Hash( inputs.mHash, inputs.mTextures[index].GetPtr() );
        }

        const auto content{ inputs.mHash };

        // These are numbered after the meshes' textures, so their places change while those arrive.
        Hash( inputs.mHash, inputs.mEnvironmentIndex );

        for ( const auto &surface: inputs.mSurfaces ) {
            Hash( inputs.mHash, surface.mMaterial );
        }

        for ( usize index{}; index < streamed; ++index ) {
            Hash( inputs.mHash, inputs.mTextures[index].GetPtr() );
        }

        Hash( inputs.mHash, mTracedMeshes.mSceneHash );

        // Arena repacking moves static meshes: their instance records hold the old offsets.
        Hash( inputs.mHash, mGeometry ? mGeometry->GetGeometryLayoutRevision() : u64{} );

        TakeOpacityMicromaps();

        if ( mSharedRay->mPackedScene.mInstances.empty() || inputs.mHash != mSharedRay->mPackedSceneHash ) {
            if ( hasMeshes ) {
                inputs.mMeshes.reserve( mTracedMeshes.mOrder.size() );

                for ( const auto place: mTracedMeshes.mOrder ) {
                    if ( !mTracedMeshes.mEntries[place].mIsEmpty ) {
                        inputs.mMeshes.push_back( MKT_ADDRESSOF( mTracedMeshes.mInstances[place] ) );
                    }
                }
            }

            auto next{ PackScene( inputs ) };

            // Shapes are object-space and packed in instance order, so moving objects
            // leaves the shape buffers byte-identical: only instance records (part of
            // the per-frame scene data) and the TLAS change. Keep the uploaded geometry
            // and rebuild just the acceleration structure.
            const auto &previous{ mSharedRay->mPackedScene };
            const bool sameBytes{ next.mAttributes == previous.mAttributes };

            // GPU-deformed regions keep their contents, and their BLAS, while the layout is
            // unchanged ( rigid motion repacks only instance records ). Anything else is
            // rewritten before the next build, its previous rows starting from the new pose.
            auto &deformed{ next.mDeformedShapes };
            bool sameDeformed{ mSharedRay->mDeformedValid && deformed.size() == previous.mDeformedShapes.size() };

            for ( usize index{}; sameDeformed && index < deformed.size(); ++index ) {
                sameDeformed = deformed[index].SameRegion( previous.mDeformedShapes[index] );
            }

            if ( sameDeformed ) {
                for ( usize index{}; index < deformed.size(); ++index ) {
                    const auto &old{ previous.mDeformedShapes[index] };
                    deformed[index].mRevision = old.mRevision;
                    deformed[index].mInputs = old.mInputs;
                    deformed[index].mSettle = old.mSettle;
                    next.mMeshes[deformed[index].mMesh].mRevision = old.mRevision;
                }
            }
            else {
                mSharedRay->mDeformedValid = false;
            }

            // Surface regions keep their contents the same way.
            auto &surfaces{ next.mSurfaceShapes };
            bool sameSurfaces{ mSharedRay->mSurfacesValid && surfaces.size() == previous.mSurfaceShapes.size() };

            for ( usize index{}; sameSurfaces && index < surfaces.size(); ++index ) {
                sameSurfaces = surfaces[index].SameRegion( previous.mSurfaceShapes[index] );
            }

            if ( sameSurfaces ) {
                for ( usize index{}; index < surfaces.size(); ++index ) {
                    const auto &old{ previous.mSurfaceShapes[index] };
                    surfaces[index].mRevision = old.mRevision;
                    surfaces[index].mInputs = old.mInputs;
                    surfaces[index].mSettle = old.mSettle;
                    next.mMeshes[surfaces[index].mMesh].mRevision = old.mRevision;
                }
            }
            else {
                mSharedRay->mSurfacesValid = false;
            }

            // The deformed buffer is sized by the geometry upload ( PrepareGeometryUpload ). GPU-deformed
            // arena shapes and surfaces add regions without packed bytes, so a layout that grew them
            // must go through that upload even when the packed buffers are byte-identical: skipping
            // it left the regions past the end of the buffer ( device lost in RayTracing_Deform ).
            const bool sameDeformedLayout{ next.mDeformedFloat4s == previous.mDeformedFloat4s };
            const bool shapesUnchanged{ sameBytes && next.mIndices == previous.mIndices && sameDeformedLayout &&
                                        mSharedRay->mUploadedRevision == mSharedRay->mGeometryRevision };

            mSharedRay->mPackedScene = eastl::move( next );
            ++mSharedRay->mGeometryRevision;
            mSharedRay->mPackedSceneHash = inputs.mHash;

            if ( shapesUnchanged ) {
                mSharedRay->mUploadedRevision = mSharedRay->mGeometryRevision;
            }
        }

        for ( usize index{}; index < mSharedRay->mPackedScene.mMaterialSources.size(); ++index ) {
            if ( const auto size{ mTextureRequests.GetSize( as<u32>( index ) ) }; size > 0 ) {
                mSharedRay->mPackedScene.mMaterialSources[index]->RequestTextures( size );
            }
        }

        // A newly executing view must observe current geometry even when another
        // view already packed/uploaded it. Previous-position history remains local.
        if ( mGeometryRevision == mSharedRay->mGeometryRevision ) {
            return;
        }
        const bool topologyChanged{ inputs.mTopologyHash != mTopologyHash || scene != mDenoiserScene };
        mGeometryRevision = mSharedRay->mGeometryRevision;
        if ( topologyChanged ) {
            ++mTopologyRevision;
        }
        mTopologyHash = inputs.mTopologyHash;
        mDenoiserScene = scene;

        if ( content == mContentHash ) {
            RefineAccumulation();
        }
        else {
            ResetAccumulation();
        }

        mContentHash = content;
    }

    auto RayTracingModule::CollectEnvironment( const TextureHandle &environment, SceneInputs &inputs ) const -> void {
        inputs.mEnvironmentIndex = inputs.AddTexture( environment );
        inputs.mCubeEnvironment = !environment;

        for ( const auto &face: mEnvironmentFaces ) {
            inputs.mCubeEnvironment &= face && face->GetDimension() == TextureDimension::eTexture2D;
        }

        inputs.mEnvironmentFaceBase = as<u32>( inputs.mTextures.size() );

        if ( inputs.mCubeEnvironment ) {
            // Raygen expects six contiguous entries, including duplicate face textures.
            for ( const auto &face: mEnvironmentFaces ) {
                inputs.mTextureIndices.try_emplace( face.GetPtr(), as<i32>( inputs.mTextures.size() ) );
                inputs.mTextures.push_back( face );
            }
        }
    }

    auto RayTracingModule::GetTracedWaterMaterial( u32 entity, const scene::WaterRenderComponent &water,
        const material::SurfaceMaterial &source ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, &source );
        Hash( revision, source.GetRevision() );
        Hash( revision, water.GetRevision() );

        auto &traced{ mTracedWaterMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            // Water is a volume: OpenPBR transmission with the appearance's scattering inside.
            const auto &appearance{ water.GetAppearance() };
            auto parameters{ source.GetOpenPbr() };
            parameters.mTransmission.mWeight = 1.0f;
            parameters.mTransmission.mScatter = appearance.mScattering;
            parameters.mTransmission.mScatterAnisotropy = appearance.mAnisotropy;
            parameters.mGeometry.mThinWalled = false;

            traced.mMaterial = material::SurfaceMaterialHandle::New( source );
            traced.mMaterial->SetModel( material::SurfaceModel::eOpenPbr );
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::GetTracedGrassMaterial( u32 entity, const scene::LandscapeComponent &landscape ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, landscape.GetRevision() );

        auto &traced{ mTracedGrassMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            traced.mMaterial = material::SurfaceMaterialHandle::New( "RayTracedGrass" );
            traced.mMaterial->SetDoubleSided( true );
            auto parameters{ traced.mMaterial->GetOpenPbr() };
            parameters.mSpecular.mRoughness = landscape.GetSurfaceSettings().mGrass.mRoughness;
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::GetTracedHairMaterial( u32 entity, const scene::GroomComponent &groom ) -> material::SurfaceMaterial & {
        u64 revision{ kRevisionHashSeed };
        Hash( revision, groom.GetRevision() );

        auto &traced{ mTracedHairMaterials[entity] };

        if ( !traced.mMaterial || traced.mInputs != revision ) {
            // The single-pass colour's square root approximates the fibres' multiple scattering.
            const auto optics{ ComputeHairOptics( groom.GetAppearance() ) };
            traced.mMaterial = material::SurfaceMaterialHandle::New( "RayTracedHair" );
            traced.mMaterial->SetDoubleSided( true );
            auto parameters{ traced.mMaterial->GetOpenPbr() };
            parameters.mBase.mColor = glm::sqrt( optics.mColor );
            parameters.mBase.mMetalness = 0.0f;
            parameters.mSpecular.mRoughness = kRayHairHybridRoughness;
            traced.mMaterial->SetOpenPbr( parameters );
            traced.mInputs = revision;
        }

        return *traced.mMaterial;
    }

    auto RayTracingModule::CollectSurfaces( const scene::World &scene, SceneInputs &inputs ) -> void {
        if ( !mMeshesVisible ) {
            return;
        }

        const auto &registry{ scene.GetRegistry() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle != FGResources::kInvalidResourceHandle };

        // Surfaces never seen again drop their state: rebuilt below as each is found.
        auto previousWater{ eastl::move( mTracedWaterMaterials ) };
        mTracedWaterMaterials.clear();
        auto previousGrass{ eastl::move( mTracedGrassMaterials ) };
        mTracedGrassMaterials.clear();
        auto previousHair{ eastl::move( mTracedHairMaterials ) };
        mTracedHairMaterials.clear();

        const auto add{ [&]( const SurfaceInstance &surface ) {
            // Contents ( sculpting, waves ) are rewritten by RayTracing_Surfaces, not the packed scene.
            Hash( inputs.mHash, surface.mKind );
            Hash( inputs.mHash, surface.mEntity );
            Hash( inputs.mHash, surface.mRecord );
            Hash( inputs.mHash, surface.mColumns );
            Hash( inputs.mHash, surface.mRows );
            Hash( inputs.mHash, surface.mTransform );
            Hash( inputs.mHash, GetLastingRecord( surface.mMaterial ) );
            Hash( inputs.mHash, surface.mHasHoles );
            Hash( inputs.mHash, surface.mIsTubes );

            if ( tracksGeometryHistory ) {
                Hash( inputs.mTopologyHash, surface.mKind );
                Hash( inputs.mTopologyHash, surface.mEntity );
                Hash( inputs.mTopologyHash, surface.mColumns );
                Hash( inputs.mTopologyHash, surface.mRows );
                Hash( inputs.mTopologyHash, surface.mIsTubes );
            }

            inputs.mSurfaces.push_back( surface );
        } };

        // The world packed here is shared by every view of it, so what is traced must not depend
        // on the view: surfaces come from the scene's components, and each view's writer finds its
        // own record for them by entity ( RayTracingModule::WriteSurfaces ). Water and grass
        // records are never stored in the packed scene.
        //
        // Water: planes on the uniform local grid of their resolution, an infinite ocean on a grid
        // around the camera, rivers on their strip. Only graphs that simulate the water before
        // tracing it ( path tracing ) can write them. Every view lists its waters in this order
        // ( WaterSimulationModule ), so the place in it is the water's record.
        if ( mWater && mHasWater ) {
            u32 next{};

            for ( const auto [entity, water, tag, transform]:
                registry.view<scene::WaterRenderComponent, scene::TagComponent, scene::TransformComponent>().each() ) {
                const auto grid{ WaterSimulationModule::GetTracedGrid( scene, entity ) };

                if ( !tag.IsActive() || grid.x < 2 || grid.y < 2 ) {
                    continue;
                }

                const u32 record{ next++ };
                const auto source{ water.GetMaterial() };

                if ( !source ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousWater.find( id ) }; found != previousWater.end() ) {
                    mTracedWaterMaterials[id] = eastl::move( found->second );
                }

                // Waves and interactions displace the surface by at most about its wave depth.
                const f32 margin{ glm::max( water.GetAppearance().mWaveDepth, kWaterTraceBoundsMargin ) };
                const auto dimensions{ water.GetPlaneDimensions() };
                SurfaceInstance surface{
                    .mMaterial = PackWholeMaterial( GetTracedWaterMaterial( id, water, *source ), inputs ),
                    .mTransform = transform.GetWorldTransform(),
                    .mMinimum = { -margin, -margin, -margin },
                    .mMaximum = { dimensions.x + margin, margin, dimensions.y + margin },
                    .mEntity = id,
                    .mRecord = record,
                    .mColumns = grid.x,
                    .mRows = grid.y,
                    .mKind = RaySurfaceKind::eWater,
                };

                if ( water.GetShape() == scene::WaterShape::eRiver ) {
                    // The strip is in world space already.
                    const auto &sections{ registry.get<scene::RiverState>( entity ).mCourse->GetSections() };
                    surface.mTransform = float4x4{ 1.0f };
                    surface.mMinimum = surface.mMaximum = sections.front().mPosition;

                    for ( const auto &section: sections ) {
                        const f32 reach{ section.mHalfWidth * scene::RiverCourse::kOverhang + margin };
                        surface.mMinimum = glm::min( surface.mMinimum, section.mPosition - reach );
                        surface.mMaximum = glm::max( surface.mMaximum, section.mPosition + reach );
                    }
                }
                else if ( water.GetAppearance().mInfiniteOcean ) {
                    surface.mMinimum = { -kOceanTraceReach, -margin, -kOceanTraceReach };
                    surface.mMaximum = { kOceanTraceReach, margin, kOceanTraceReach };
                }

                add( surface );
            }
        }

        // Each terrain's near grass blades, world-space strips written every frame into a fixed
        // number of slots ( blades change with the camera; the slots do not ). Imported tuft
        // meshes are not traced yet.
        if ( mGrass && mHasGrass ) {
            for ( const auto [entity, tag, transform, landscape]:
                registry.view<scene::TagComponent, scene::TransformComponent, scene::LandscapeComponent>().each() ) {
                const auto &settings{ landscape.GetSurfaceSettings().mGrass };

                if ( !tag.IsActive() || !settings.mEnabled || settings.mUseCustomMesh ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousGrass.find( id ) }; found != previousGrass.end() ) {
                    mTracedGrassMaterials[id] = eastl::move( found->second );
                }

                // World bounds: the landscape's box, raised by the tallest blade.
                const auto &world{ landscape.GetWorldDescription() };
                const f32 bottom{ world.mBaseElevation };
                const f32 top{ world.mBaseElevation + world.mHeightScale };
                const float3 low{ world.mOrigin.x, glm::min( bottom, top ), world.mOrigin.y };
                const float3 high{ world.mOrigin.x + as<f32>( world.GetResolutionX() - 1 ) * world.mVertexSpacing,
                    glm::max( bottom, top ) + glm::abs( settings.mHeight ) * ( 1.0f + glm::abs( settings.mHeightVariation ) ),
                    world.mOrigin.y + as<f32>( world.GetResolutionY() - 1 ) * world.mVertexSpacing };
                const auto landscapeWorld{ transform.GetWorldTransform() };
                float3 minimum{ std::numeric_limits<f32>::max() };
                float3 maximum{ std::numeric_limits<f32>::lowest() };

                for ( u32 corner{}; corner < 8; ++corner ) {
                    const float3 local{ corner & 1 ? high.x : low.x, corner & 2 ? high.y : low.y, corner & 4 ? high.z : low.z };
                    const float3 point{ landscapeWorld * float4{ local, 1.0f } };
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }

                add( SurfaceInstance{
                    .mMaterial = PackWholeMaterial( GetTracedGrassMaterial( id, landscape ), inputs ),
                    .mTransform = float4x4{ 1.0f },
                    .mMinimum = minimum,
                    .mMaximum = maximum,
                    .mEntity = id,
                    .mColumns = kGrassLowBladeVertexCount,
                    .mRows = kRayGrassBladeBudget,
                    .mKind = RaySurfaceKind::eGrass,
                } );
            }
        }

        // Each groom's strands as DOTS, rewritten every frame from the world's simulated strands
        // ( HairWorld ) in world space. Bounds are the rest box in the entity's pose, widened by
        // the groom's size, which bounds where simulation can carry a strand.
        if ( mHair && mHasHair ) {
            for ( const auto [entity, tag, transform, component, strands]:
                registry.view<scene::TagComponent, scene::TransformComponent, scene::GroomComponent, scene::GroomStrands>().each() ) {
                if ( !tag.IsActive() ) {
                    continue;
                }

                const auto &groom{ strands.GetGroom() };

                if ( !groom || !groom->IsValid() || groom->mPointsPerStrand < 2 ) {
                    continue;
                }

                const u32 id{ entt::to_integral( entity ) };

                if ( auto found{ previousHair.find( id ) }; found != previousHair.end() ) {
                    mTracedHairMaterials[id] = eastl::move( found->second );
                }

                const auto world{ transform.GetWorldTransform() };
                const f32 scale{ glm::max( glm::length( float3{ world[0] } ), glm::max( glm::length( float3{ world[1] } ), glm::length( float3{ world[2] } ) ) ) };
                const f32 reach{ glm::length( groom->mMaximum - groom->mMinimum ) * scale };
                float3 minimum{ std::numeric_limits<f32>::max() };
                float3 maximum{ std::numeric_limits<f32>::lowest() };

                for ( u32 corner{}; corner < 8; ++corner ) {
                    const float3 local{ corner & 1 ? groom->mMaximum.x : groom->mMinimum.x, corner & 2 ? groom->mMaximum.y : groom->mMinimum.y,
                        corner & 4 ? groom->mMaximum.z : groom->mMinimum.z };
                    const float3 point{ world * float4{ local, 1.0f } };
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }

                auto material{ PackWholeMaterial( GetTracedHairMaterial( id, component ), inputs ) };

                if ( mConfiguration.mPathTracingEnabled ) {
                    const auto optics{ ComputeHairOptics( component.GetAppearance() ) };
                    material.mFlags.x = kHairMaterialModel;
                    material.mTransmission = optics.mTrace;
                    // w: the strands bring their own color ( EvaluateHairSurface ).
                    const auto *drawn{ mHair->GetWorld() ? mHair->GetWorld()->FindGroom( id ) : nullptr };
                    material.mTransmissionScatter = float4{ optics.mAbsorption, drawn && drawn->mHasMaterial ? 1.0f : 0.0f };
                    material.mFeatures |= kMaterialFeatureVolume;
                }

                const bool tubes{ mConfiguration.mHairTubesEnabled && CanTraceTubes() };
                const u32 traced{ glm::min( groom->GetStrandCount(), tubes ? kRayHairTubeBudget : kRayHairStrandBudget ) };

                add( SurfaceInstance{
                    .mMaterial = material,
                    .mTransform = float4x4{ 1.0f },
                    .mMinimum = minimum - reach,
                    .mMaximum = maximum + reach,
                    .mEntity = id,
                    .mColumns = tubes ? groom->mPointsPerStrand : 2 * ( groom->mPointsPerStrand - 1 ) + 1,
                    .mRows = tubes ? traced : kRayHairStripsPerStrand * traced,
                    .mKind = RaySurfaceKind::eHair,
                    .mIsTubes = tubes,
                } );
            }
        }

        if ( !mTerrain || !mTerrainMaterial || !mHasTerrain ) {
            return;
        }

        // Only grids the terrain module generated: a landscape it skipped has no vertices to copy.
        // Its index is also its record in TerrainModuleInfo::mSurfaces.
        const auto &terrains{ mTerrain->GetTerrains() };

        for ( u32 record{}; record < terrains.size(); ++record ) {
            const auto &terrain{ terrains[record] };
            const auto *tag{ registry.valid( terrain.mEntity ) ? registry.try_get<scene::TagComponent>( terrain.mEntity ) : nullptr };
            const auto *transform{ tag ? registry.try_get<scene::TransformComponent>( terrain.mEntity ) : nullptr };

            if ( !tag || !tag->IsActive() || !transform ) {
                continue;
            }

            const auto &world{ terrain.mWorld };
            const u32 columns{ world.GetResolutionX() };
            const u32 rows{ world.GetResolutionY() };

            if ( columns < 2 || rows < 2 ) {
                continue;
            }

            const auto range{ terrain.mHeights->GetRange() };
            const f32 bottom{ world.mBaseElevation + range.x * world.mHeightScale };
            const f32 top{ world.mBaseElevation + range.y * world.mHeightScale };

            SurfaceInstance surface{
                .mMaterial = PackWholeMaterial( *mTerrainMaterial, inputs ),
                .mTransform = transform->GetWorldTransform(),
                .mMinimum = { world.mOrigin.x, glm::min( bottom, top ), world.mOrigin.y },
                .mMaximum = { world.mOrigin.x + as<f32>( columns - 1 ) * world.mVertexSpacing, glm::max( bottom, top ),
                    world.mOrigin.y + as<f32>( rows - 1 ) * world.mVertexSpacing },
                .mEntity = entt::to_integral( terrain.mEntity ),
                .mRecord = record,
                .mColumns = columns,
                .mRows = rows,
                .mKind = RaySurfaceKind::eTerrain,
                .mHasHoles = terrain.mHoles != nullptr,
            };

            // So is ground its material graph cuts out.
            surface.mHasHoles |= ( surface.mMaterial.mFlags.w & material::kOpenPbrFeatureCutout ) != 0;

            add( surface );
        }
    }

    auto RayTracingModule::AppendBladeStrips( GeometryData &next, u32 bladeVertices, u32 blades ) -> ShapeRange {
        // Strip vertex k of a blade sits at height t = row / pairs on side s = -1, +1 ( the
        // tip at s = 0 ), as GrassBladeCoordinates; its UV is ( ( s + 1 ) / 2, t ).
        const u32 pairs{ ( bladeVertices - 1 ) / 2 };
        const u32 vertices{ bladeVertices * blades };
        const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
        next.mAttributes.resize( base + usize{ vertices } * sizeof( float2 ) );

        for ( u32 vertex{}; vertex < vertices; ++vertex ) {
            const u32 strip{ vertex % bladeVertices };
            const bool tip{ strip == pairs * 2 };
            const f32 side{ tip ? 0.0f : ( strip & 1 ) != 0 ? 1.0f : -1.0f };
            const float2 uv{ ( side + 1.0f ) * 0.5f, tip ? 1.0f : as<f32>( strip / 2 ) / as<f32>( pairs ) };
            std::memcpy( next.mAttributes.data() + base + usize{ vertex } * sizeof( float2 ), &uv, sizeof( uv ) );
        }

        const u32 trianglesPerBlade{ bladeVertices - 2 };

        ShapeRange shape{
            .mFirstIndex = as<u32>( next.mIndices.size() ),
            .mIndexCount = blades * trianglesPerBlade * kTriangleIndexCount,
            .mVertexCount = vertices,
        };

        shape.mStreams[as<usize>( MeshStream::UV0 )] = as<u32>( base );
        shape.mStreams[as<usize>( MeshStream::UV1 )] = as<u32>( base );

        // The strip as a list: every other triangle swaps its first two corners to keep one winding.
        next.mIndices.reserve( next.mIndices.size() + shape.mIndexCount );

        for ( u32 blade{}; blade < blades; ++blade ) {
            const u32 first{ blade * bladeVertices };

            for ( u32 triangle{}; triangle < trianglesPerBlade; ++triangle ) {
                const u32 corner{ first + triangle };
                const bool odd{ ( triangle & 1 ) != 0 };
                next.mIndices.insert( next.mIndices.end(), { odd ? corner + 1 : corner, odd ? corner : corner + 1, corner + 2 } );
            }
        }

        return shape;
    }

    auto RayTracingModule::AppendTubes( GeometryData &next, const u32 pointsPerStrand, const u32 strands ) -> ShapeRange {
        const u32 vertices{ pointsPerStrand * strands };
        const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
        next.mAttributes.resize( base + usize{ vertices } * sizeof( float2 ) );

        for ( u32 vertex{}; vertex < vertices; ++vertex ) {
            const float2 uv{ 0.5f, as<f32>( vertex % pointsPerStrand ) / as<f32>( pointsPerStrand - 1 ) };
            std::memcpy( next.mAttributes.data() + base + usize{ vertex } * sizeof( float2 ), &uv, sizeof( uv ) );
        }

        ShapeRange shape{
            .mFirstIndex = as<u32>( next.mIndices.size() ),
            .mIndexCount = strands * ( pointsPerStrand - 1 ) * kTriangleIndexCount,
            .mVertexCount = vertices,
        };

        shape.mStreams[as<usize>( MeshStream::UV0 )] = as<u32>( base );
        shape.mStreams[as<usize>( MeshStream::UV1 )] = as<u32>( base );

        // Three indices each, as a triangle has: a hit reads them the same way.
        next.mIndices.reserve( next.mIndices.size() + shape.mIndexCount );

        for ( u32 strand{}; strand < strands; ++strand ) {
            for ( u32 segment{}; segment + 1 < pointsPerStrand; ++segment ) {
                const u32 start{ strand * pointsPerStrand + segment };
                next.mIndices.insert( next.mIndices.end(), { start, start + 1, start + 1 } );
            }
        }

        return shape;
    }

    auto RayTracingModule::PackSceneSurfaces( GeometryData &next, eastl::span<const SurfaceInstance> surfaces,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        // One static grid ( UVs and indices ) per size, shared by every surface of that size.
        // Positions, normals and colours live in each surface's own region of the deformed buffer.
        eastl::hash_map<u64, ShapeRange> grids{};

        for ( const auto &surface: surfaces ) {
            const u32 columns{ surface.mColumns };
            const u32 rows{ surface.mRows };
            const u32 vertices{ columns * rows };
            u64 gridKey{ kRevisionHashSeed };
            // Grass and hair share the strip topology.
            const bool strips{ surface.mKind == RaySurfaceKind::eGrass || surface.mKind == RaySurfaceKind::eHair };
            Hash( gridKey, strips );
            Hash( gridKey, surface.mIsTubes );
            Hash( gridKey, columns );
            Hash( gridKey, rows );

            auto grid{ grids.find( gridKey ) };

            if ( grid == grids.end() && strips ) {
                grid = grids.emplace( gridKey, surface.mIsTubes ? AppendTubes( next, columns, rows ) : AppendBladeStrips( next, columns, rows ) ).first;
            }

            if ( grid == grids.end() ) {
                // UVs span the grid, as the raster terrain's do; both UV sets share them. Not a
                // packed shape: it has no position stream for the history capture to read.
                const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
                next.mAttributes.resize( base + usize{ vertices } * sizeof( float2 ) );

                for ( u32 row{}; row < rows; ++row ) {
                    for ( u32 column{}; column < columns; ++column ) {
                        const float2 uv{ as<f32>( column ) / as<f32>( columns - 1 ), as<f32>( row ) / as<f32>( rows - 1 ) };
                        std::memcpy( next.mAttributes.data() + base + usize{ row * columns + column } * sizeof( float2 ), &uv, sizeof( uv ) );
                    }
                }

                ShapeRange shape{
                    .mFirstIndex = as<u32>( next.mIndices.size() ),
                    .mIndexCount = ( columns - 1 ) * ( rows - 1 ) * 2 * kTriangleIndexCount,
                    .mVertexCount = vertices,
                };

                shape.mStreams[as<usize>( MeshStream::UV0 )] = as<u32>( base );
                shape.mStreams[as<usize>( MeshStream::UV1 )] = as<u32>( base );

                // Two triangles per cell, wound so the geometric normal faces +Y ( up the grid ).
                next.mIndices.reserve( next.mIndices.size() + shape.mIndexCount );

                for ( u32 row{}; row + 1 < rows; ++row ) {
                    for ( u32 column{}; column + 1 < columns; ++column ) {
                        const u32 corner{ row * columns + column };
                        const u32 below{ corner + columns };
                        next.mIndices.insert( next.mIndices.end(), { corner, below, corner + 1, below, below + 1, corner + 1 } );
                    }
                }

                grid = grids.emplace( gridKey, shape ).first;
            }

            const u32 region{ next.mDeformedFloat4s };
            next.mDeformedFloat4s += kRaySurfaceBlocks * vertices;

            ShapeRange shape{ grid->second };
            shape.mHistoryVertex = region + 2 * vertices;
            shape.mFlags = kRayInstanceDeformedBit | kRayInstanceSurfaceBit | ( surface.mIsTubes ? kRayInstanceTubeBit : 0u );
            shape.mSurface = ( as<u32>( surface.mKind ) << kRaySurfaceKindShift ) | ( surface.mRecord & kRaySurfaceRecordMask );
            shape.mMinimum = surface.mMinimum;
            shape.mMaximum = surface.mMaximum;
            shape.mRevision = kRevisionHashSeed;
            Hash( shape.mRevision, surface.mEntity );
            Hash( shape.mRevision, region );

            // Water and hair move their own vertices. Grass puts other blades into its slots all the time,
            // and boxes that followed them would span the field. Terrain stays as it is until it is edited.
            if ( surface.mKind != RaySurfaceKind::eTerrain ) {
                shape.mShape = shape.mRevision;
                Hash( shape.mShape, surface.mKind );
                Hash( shape.mShape, surface.mIsTubes );
                shape.mUpdate = surface.mKind == RaySurfaceKind::eGrass ? rhi::AccelStructureUpdate::eNever : rhi::AccelStructureUpdate::eRefit;
            }

            // Region blocks: positions, normals, previous positions, colours ( kRaySurfaceBlocks ).
            shape.mStreams[as<usize>( MeshStream::Position )] = region * kRayDeformedStride;
            shape.mStreams[as<usize>( MeshStream::Normal )] = ( region + vertices ) * kRayDeformedStride;
            shape.mStreams[as<usize>( MeshStream::Color )] = ( region + 3 * vertices ) * kRayDeformedStride;

            next.mSurfaceShapes.push_back( WorldRayTracingData::SurfaceShape{
                .mEntity = surface.mEntity,
                .mRecord = surface.mRecord,
                .mRegion = region,
                .mColumns = columns,
                .mRows = rows,
                .mMesh = as<u32>( next.mMeshes.size() ),
                .mKind = surface.mKind,
                .mIsTubes = surface.mIsTubes,
                .mRevision = shape.mRevision,
            } );

            const u32 materialIndex{ as<u32>( materials.size() ) };
            materials.push_back( surface.mMaterial );
            sources.push_back( nullptr );
            AppendInstance( next, surface.mTransform, materialIndex, surface.mMaterial, shape );

            // Holes, and the water a boat's hull keeps out, are open where a ray meets them.
            next.mMeshes.back().mIsOpaque &= !surface.mHasHoles && surface.mKind != RaySurfaceKind::eWater;
        }
    }

    auto RayTracingModule::PackWholeMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material {
        source.RequestTextures();
        return PackMaterial( source, inputs );
    }

    auto RayTracingModule::PackMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material {
        // Resolve streamed textures before building the material's descriptor indices.
        source.UpdateTextureResidency();

        auto result{ PackMaterialInfo( source ) };

        // Every map OpenPBR reads enters the scene's texture list; ambient occlusion is raster's.
        PackMaterialTextures( source, result, [&]( material::MapType type ) -> i32 {
            return type == material::MapType::eOcclusion ? kInvalidTextureID : inputs.AddTexture( source.GetTexture( type ) );
        } );

        // Unconnected constants have already updated the native factors. Only
        // connected expressions need a binding lookup in the ray hit shader.
        const auto &program{ source.GetGraph()->GetProgram() };

        if ( program.mHeader.mOptions.w != 0 ) {
            const auto [graphIndex, added]{ inputs.mGraphIndices.try_emplace( &source, as<u32>( inputs.mGraphPrograms.size() ) ) };

            if ( added ) {
                inputs.mGraphPrograms.push_back( &program );
                Hash( inputs.mHash, source.GetGraph()->GetRevision() );
            }

            // CPU-only token, resolved to a view-local binding before frame upload.
            result.mGraph.mProgram = graphIndex->second + 1;
        }

        // Transmission and subsurface belong to full path tracing: hybrid reflection rays shade
        // the opaque lobes only.
        if ( !mConfiguration.mPathTracingEnabled ) {
            result.mTransmissionColorWeight.w = 0.0f;
            result.mSubsurfaceColorWeight.w = 0.0f;
            result.mFlags.w &= ~( material::kOpenPbrFeatureTransmission | material::kOpenPbrFeatureSubsurface | material::kOpenPbrFeatureDispersion );
        }

        // A drawn character has her texture's colors and nothing else, also where light bounces off her.
        if ( source.GetModel() == material::SurfaceModel::eAnime ) {
            result.mSurface.x = 0.0f;
            result.mSpecularColorWeight.w = 0.0f;
            result.mCoatColorWeight.w = 0.0f;
            result.mFuzzColorWeight.w = 0.0f;
            result.mFuzzFilm.y = 0.0f;
            result.mTransmissionColorWeight.w = 0.0f;
            result.mSubsurfaceColorWeight.w = 0.0f;
            result.mConductorEta.w = 0.0f;
            result.mFlags.w &= material::kOpenPbrFeatureEmission | material::kOpenPbrFeatureCutout;
        }

        FinishMaterialInfo( result );
        return result;
    }

    auto RayTracingModule::CollectLights( const scene::World &scene, SceneInputs &inputs ) const -> void {
        const auto &registry{ scene.GetRegistry() };

        for ( const auto [entity, tag, transform, component]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::LightComponent>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            Light light{};
            const auto type{ component.GetActiveType() };
            const auto &world{ transform.GetWorldTransform() };
            light.mPositionType = core::float4{ core::float3{ world[3] }, static_cast<float>( type ) };

            if ( type == LightType::eAreaLight ) {
                // Explicit area lights belong only to path tracing, including their visible surfaces.
                RectangleEmitter shape{};

                const auto &area{ component.Get<AreaLight>() };

                if ( mConfiguration.mPathTracingEnabled && mMeshesVisible && area.GetShape() == AreaLightShape::eRectangle &&
                     BuildRectangleEmitter( area, world, shape ) ) {
                    HashBytes( inputs.mHash, shape.mCorners.data(), sizeof( shape.mCorners ) );
                    Hash( inputs.mHash, shape.mRadiance );
                    Hash( inputs.mHash, shape.mTwoSided );
                    inputs.mRectangleEmitters.push_back( shape );
                    if ( mDenoiserDataBuffer.mHandle ) {
                        // Rectangle vertices follow mesh vertices in the packed scene.
                        Hash( inputs.mTopologyHash, entity );
                    }
                }

                continue;
            }
            else if ( type == LightType::eDirectional ) {
                const auto &source{ component.Get<DirectionalLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), 0.0f };
                // Intensities in shader units ( GetShaderIntensity, LightUnits.hh ), as raster takes them.
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                // Preserve emitter size for hybrid rays too. Zeroing it here
                // made the shader see a delta light regardless of the Inspector.
                // Hashing the complete light below also invalidates its shadow
                // average immediately when angular/source radius changes.
                light.mSpot.z = glm::radians( source.GetAngularRadius() );
            }
            else if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mDirectionRadius.w = source.GetRadius();
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mSpot.z = source.GetSourceRadius();
                // As raster's ( PrepassModule ): a point light's profile hangs along the entity's down.
                AttachLightProfile( source, -float3{ world[1] }, world, light, inputs.mLightProfiles );
            }
            else if ( type == LightType::eSpot ) {
                const auto &source{ component.Get<SpotLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), source.GetRadius() };
                light.mColorIntensity = core::float4{ source.GetColor(), GetShaderIntensity( source ) };
                light.mSpot = core::float4{ source.GetCutOff(), source.GetOuterCutOff(), 0.0f, 0.0f };
                AttachLightProfile( source, source.GetWorldDirection( world ), world, light, inputs.mLightProfiles );
            }
            else {
                continue;
            }

            inputs.mLights.push_back( light );
            Hash( inputs.mHash, light );

            // Another profile under the same index is another scene.
            if ( std::bit_cast<u32>( light.mProfileTangent.w ) != 0 ) {
                Hash( inputs.mHash, inputs.mLightProfiles.back() );
            }
        }
    }

    auto RayTracingModule::PackScene( SceneInputs &inputs ) -> GeometryData {
        GeometryData next{};
        next.mTextures = eastl::move( inputs.mTextures );

        eastl::vector<Material> materials{};
        eastl::vector<const MeshRenderData *> sources{};
        PackSceneMeshes( next, inputs.mMeshes, materials, sources );
        PackSceneSurfaces( next, inputs.mSurfaces, materials, sources );
        AppendRectangleEmitters( next, inputs, materials, sources );

        // Keep the TLAS bindable for sky-only scenes using a masked-out triangle.
        if ( next.mInstances.empty() ) {
            const eastl::array<float3, kTriangleIndexCount> zeros{};
            const eastl::array<float4, kTriangleIndexCount> colors{};
            const eastl::array<float2, kTriangleIndexCount> uvs{};

            CachedMeshGeometry triangle{};
            BuildShapeStreams( triangle, zeros, zeros, colors, uvs, uvs );
            triangle.mIndices = { 0, 1, 2 };
            materials.resize( 1 );

            AppendInstance( next, float4x4{ 1.0f }, 0, materials.back(), AppendPackedShape( next, triangle ) );
            next.mMeshes.back().mMask = 0;
            sources.push_back( nullptr );
        }

        const auto triangleCount{ next.mTriangleCount };

        // Directional lights first: the shader samples them as infinite lights by index.
        eastl::stable_partition( inputs.mLights.begin(), inputs.mLights.end(), []( const Light &light ) {
            return light.mPositionType.w == as<f32>( LightType::eDirectional );
        } );

        auto &light{ mSharedRay->mLightSources };

        // The exposure only weighs what follows it against real lamps: that may be from an earlier frame.
        auto hash{ HashLightSources( next, inputs, materials ) };
        Hash( hash, mSharedRay->mAreEmittersSampled );

        if ( light.mHash != hash ) {
            eastl::vector<LightBounds> bounds{};
            light = {};
            light.mEmitters = mSharedRay->mAreEmittersSampled ? CollectTriangleEmitters( next, materials, sources, triangleCount, 1.0f / mExposure, bounds )
                                                             : eastl::vector<Emitter>{};
            light.mTree = BuildSceneLightTree( inputs.mLights, light.mEmitters, bounds );
            light.mHash = hash;
        }

        next.mSceneData.reserve( mSharedRay->mPackedScene.mSceneData.size() );
        PackSceneData( next, inputs, materials, light.mEmitters );
        AppendLightTree( next, light.mTree );

        return next;
    }

    auto RayTracingModule::HashLightSources( const GeometryData &next, const SceneInputs &inputs, const eastl::span<const Material> materials ) -> u64 {
        u64 hash{ kRevisionHashSeed };

        for ( const auto &light: inputs.mLights ) {
            Hash( hash, light );
        }

        // Their corners are in no revision.
        for ( const auto &shape: inputs.mRectangleEmitters ) {
            HashBytes( hash, shape.mCorners.data(), sizeof( shape.mCorners ) );
        }

        for ( u32 index{}; index < next.mInstances.size(); ++index ) {
            const auto &instance{ next.mInstances[index] };
            const auto &material{ materials[instance.mMaterial] };
            const auto emission{ GetMaterialEmission( material ) };

            if ( glm::max( emission.x, glm::max( emission.y, emission.z ) ) <= 0.0f ) {
                continue;
            }

            Hash( hash, index );
            Hash( hash, instance.mTriangleOffset );
            Hash( hash, instance.mObjectToWorld );
            Hash( hash, next.mMeshes[index].mRevision );
            Hash( hash, emission );
            Hash( hash, material.mFlags.y );
        }

        return hash;
    }

    auto RayTracingModule::AppendRectangleEmitters( GeometryData &next, const SceneInputs &inputs,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        // Bake rectangular lights into the path-only BLAS so camera, reflection and shadow
        // rays see the same surface sampled by next-event estimation. Radiance has no range cutoff.
        for ( const auto &shape: inputs.mRectangleEmitters ) {
            // A black, rough pure emitter: sided emission is independent of opaque visibility.
            const u32 sides{ shape.mTwoSided ? kMaterialDoubleSidedBit | kMaterialTwoSidedEmissionBit : 0u };

            Material material{};
            material.mBaseColorWeight = float4{ 0.0f, 0.0f, 0.0f, 1.0f };
            material.mSpecularColorWeight = float4{ 0.0f };
            material.mEmission = float4{ shape.mRadiance, 1.0f };
            material.mSurface.y = 1.0f;
            material.mFlags.y = kMaterialAreaEmitterBit | kMaterialPureEmitterBit | sides;
            material.mFlags.w = material::kOpenPbrFeatureEmission;
            const u32 materialIndex{ as<u32>( materials.size() ) };
            materials.push_back( material );

            // The quad's corners are already in world space: an identity-placed shape.
            const eastl::array<float3, 4> normals{ shape.mNormal, shape.mNormal, shape.mNormal, shape.mNormal };
            const eastl::array<float4, 4> colors{ float4{ 1 }, float4{ 1 }, float4{ 1 }, float4{ 1 } };
            const eastl::array<float2, 4> uvs{};

            CachedMeshGeometry quad{};
            BuildShapeStreams( quad, shape.mCorners, normals, colors, uvs, uvs );
            quad.mIndices = { 0, 1, 2, 0, 2, 3 };

            AppendInstance( next, float4x4{ 1.0f }, materialIndex, material, AppendPackedShape( next, quad ) );
            sources.push_back( nullptr );
        }
    }

    auto RayTracingModule::CollectTriangleEmitters( const GeometryData &next, eastl::span<const Material> materials,
        eastl::span<const MeshRenderData *const> sources, u32 triangleCount, const f32 unlitLight, eastl::vector<LightBounds> &bounds ) -> eastl::vector<Emitter> {
        // Every emissive triangle is a DiffuseAreaLight ( PBRT v4 12.5.1 ). Its bounds for the light
        // tree ( DiffuseAreaLight::Bounds ) are the triangle's box, power
        //   phi = max( L_e ) A pi ( x2 when two-sided ),
        // and the emission cones of a diffuse surface: theta_o = 0 around the normal, theta_e = pi / 2.
        // Ids follow instance order, so the list stays sorted by global triangle id for the
        // shader's binary search.
        eastl::vector<Emitter> emitters{};
        bounds.clear();

        for ( u32 instanceIndex{}; instanceIndex < next.mInstances.size(); ++instanceIndex ) {
            const auto &instance{ next.mInstances[instanceIndex] };
            const auto &material{ materials[instance.mMaterial] };
            const auto emission{ GetMaterialEmission( material ) };
            const f32 scale{ ( material.mFlags.y & kMaterialEmissionFollowsExposureBit ) != 0 ? unlitLight : 1.0f };
            const f32 radiance{ glm::max( emission.x, glm::max( emission.y, emission.z ) ) * scale };
            const bool twoSided{ IsEmissionTwoSided( material ) };

            if ( radiance <= 0.0f ) {
                continue;
            }

            // The shader's geometric normal is the object-space winding normal carried by the
            // inverse transpose; for world-space edges that is their cross product times sign( det ).
            const float3x3 linear{ float3{ instance.mObjectToWorld[0] }, float3{ instance.mObjectToWorld[1] }, float3{ instance.mObjectToWorld[2] } };
            const f32 winding{ glm::determinant( linear ) < 0.0f ? -1.0f : 1.0f };

            // An arena shape reads the mesh's own CPU streams; the GPU holds the same bytes.
            const auto *mesh{ sources[instanceIndex] };
            const auto *positions{ mesh ? mesh->GetAttributes().data() + mesh->GetOffsets()[as<usize>( MeshStream::Position )]
                                        : next.mAttributes.data() + instance.mStreams[0] };
            const auto *indices{ mesh ? mesh->GetIndices().data() : next.mIndices.data() + instance.mFirstIndex };

            const auto toWorld{ [&]( u32 vertex ) {
                float3 position{};
                std::memcpy( &position, positions + usize{ vertex } * kPositionStreamStride, sizeof( position ) );

                const float4 local{ position, 1.0f };
                return float3{ glm::dot( instance.mObjectToWorld[0], local ), glm::dot( instance.mObjectToWorld[1], local ),
                    glm::dot( instance.mObjectToWorld[2], local ) };
            } };

            const u32 nextOffset{ instanceIndex + 1 < next.mInstances.size() ? next.mInstances[instanceIndex + 1].mTriangleOffset : triangleCount };

            for ( u32 primitive{}; instance.mTriangleOffset + primitive < nextOffset; ++primitive ) {
                const u32 first{ primitive * kTriangleIndexCount };
                const auto a{ toWorld( indices[first] ) };
                const auto b{ toWorld( indices[first + 1] ) };
                const auto c{ toWorld( indices[first + 2] ) };
                const auto cross{ glm::cross( b - a, c - a ) };
                const f32 area{ 0.5f * glm::length( cross ) };

                if ( area <= 0.0f ) {
                    continue;
                }

                emitters.push_back( Emitter{
                    .mTriangle = instance.mTriangleOffset + primitive,
                    .mArea = area,
                    .mInstance = instanceIndex } );

                bounds.push_back( LightBounds{
                    .mMinimum = glm::min( a, glm::min( b, c ) ),
                    .mMaximum = glm::max( a, glm::max( b, c ) ),
                    .mPhi = radiance * area * kPi * ( twoSided ? 2.0f : 1.0f ),
                    .mDirection = glm::normalize( cross ) * winding,
                    .mCosThetaO = 1.0f,
                    .mCosThetaE = 0.0f,
                    .mTwoSided = twoSided } );
            }
        }

        return emitters;
    }

    auto RayTracingModule::BuildSceneLightTree( eastl::span<const Light> lights, eastl::span<Emitter> emitters,
        eastl::span<const LightBounds> emitterBounds ) -> LightTree {
        // Point and spot lights ( 12.6.1, PointLight / SpotLight::Bounds ): a box around the
        // emitting sphere, phi = 4 pi max( I ). Points emit everywhere ( theta_o = pi, theta_e = pi / 2 );
        // spots within their full-intensity cone, falling off over theta_e = theta_end - theta_start.
        // The engine's range window only lowers what a light delivers, so the bounds stay valid.
        eastl::vector<LightBounds> bounds{};
        eastl::vector<u32> payloads{};

        for ( u32 index{}; index < lights.size(); ++index ) {
            const auto &light{ lights[index] };
            const auto type{ static_cast<LightType>( static_cast<i32>( light.mPositionType.w ) ) };

            if ( type != LightType::ePoint && type != LightType::eSpot ) {
                continue;
            }

            const float3 color{ float3{ light.mColorIntensity } * light.mColorIntensity.w };
            const float3 center{ light.mPositionType };
            const f32 radius{ type == LightType::ePoint ? glm::max( light.mSpot.z, 0.0f ) : 0.0f };
            LightBounds lightBounds{
                .mMinimum = center - radius,
                .mMaximum = center + radius,
                .mPhi = 4.0f * kPi * glm::max( color.x, glm::max( color.y, color.z ) ),
                .mDirection = float3{ 0.0f, 0.0f, 1.0f },
                .mCosThetaO = -1.0f,
                .mCosThetaE = 0.0f,
            };

            if ( type == LightType::eSpot ) {
                const f32 cosStart{ glm::max( light.mSpot.x, light.mSpot.y ) };
                const f32 cosEnd{ glm::min( light.mSpot.x, light.mSpot.y ) };
                lightBounds.mDirection = glm::normalize( float3{ light.mDirectionRadius } );
                lightBounds.mCosThetaO = cosStart;
                lightBounds.mCosThetaE = std::cos( std::acos( glm::clamp( cosEnd, -1.0f, 1.0f ) ) - std::acos( glm::clamp( cosStart, -1.0f, 1.0f ) ) );
            }

            bounds.push_back( lightBounds );
            payloads.push_back( index );
        }

        const auto firstEmitter{ bounds.size() };

        for ( u32 index{}; index < emitters.size(); ++index ) {
            bounds.push_back( emitterBounds[index] );
            payloads.push_back( kLightTreeEmitterBit | index );
        }

        auto tree{ BuildLightTree( bounds, payloads ) };

        for ( u32 index{}; index < emitters.size(); ++index ) {
            emitters[index].mBitTrail = tree.mBitTrails.empty() ? 0u : tree.mBitTrails[firstEmitter + index];
        }

        return tree;
    }

    auto RayTracingModule::AppendLightTree( GeometryData &next, const LightTree &tree ) -> void {
        next.mLightTree = 0;

        if ( tree.mNodes.empty() ) {
            return;
        }

        // Node loads are 16-byte aligned.
        next.mSceneData.resize( ( next.mSceneData.size() + 15 ) & ~usize{ 15 } );
        next.mLightTree = as<u32>( next.mSceneData.size() );
        AppendSceneBytes( next.mSceneData, &tree.mHeader, sizeof( tree.mHeader ) );
        AppendSceneBytes( next.mSceneData, tree.mNodes.data(), tree.mNodes.size() * sizeof( LightTreeNode ) );
    }

    auto RayTracingModule::PackSceneData( GeometryData &next, const SceneInputs &inputs, eastl::span<Material> materials,
        eastl::span<const Emitter> emitters ) -> void {
        const auto lights{ eastl::span<const Light>{ inputs.mLights } };
        const auto lightOffset{ sizeof( SceneHeader ) + materials.size_bytes() };
        const auto emitterOffset{ lightOffset + lights.size_bytes() };

        // Profiles belong to the material upload, so camera motion never rebuilds diffusion tables.
        // Each subsurface material's record: its RGB profile, then its spectral table ( PathTracing_Bssrdf ).
        eastl::vector<material::BssrdfRecord> profiles{};
        const auto profileBase{ emitterOffset + emitters.size() * sizeof( Emitter ) };
        // OpenPBR's subsurface colour is the albedo the surface shows; the profile is built for the
        // single-scattering albedo that diffuses to it, in optical units the shader scales by the
        // mean free path ( mSubsurfaceRadius ).
        for ( auto &record: materials ) {
            if ( record.mFlags.x == kHairMaterialModel || ( record.mFlags.w & material::kOpenPbrFeatureSubsurface ) == 0 ) {
                continue;
            }

            const auto anisotropy{ record.mSubsurfaceRadius.w };
            const auto ior{ record.mSurface.z };
            const auto rho{ material::GetSingleScatteringAlbedo( float3{ record.mSubsurfaceColorWeight }, anisotropy, ior ) };
            record.mFlags.z = as<u32>( profileBase + profiles.size() * sizeof( material::BssrdfRecord ) );
            profiles.push_back( material::BssrdfRecord{
                .mRgb = material::BuildBssrdfProfile( rho, anisotropy, ior ),
                .mSpectral = material::BuildSpectralBssrdfTable( anisotropy, ior ),
            } );
        }

        // IES profiles follow the BSSRDF profiles, each light's index becoming its byte offset; the
        // instance records follow them, rounded up to 16 bytes for float4 loads.
        const auto profileBytes{ profiles.size() * sizeof( material::BssrdfRecord ) };
        const auto lightProfileBase{ ( profileBase + profileBytes + 15 ) & ~usize{ 15 } };
        constexpr usize kLightProfileBytes{ kIesSampleCount * sizeof( f32 ) };
        eastl::vector<Light> packedLights{ lights.begin(), lights.end() };

        for ( auto &light: packedLights ) {
            if ( const auto index{ std::bit_cast<u32>( light.mProfileTangent.w ) }; index != 0 ) {
                light.mProfileTangent.w = std::bit_cast<f32>( as<u32>( lightProfileBase + ( index - 1 ) * kLightProfileBytes ) );
            }
        }

        const auto lightProfileBytes{ inputs.mLightProfiles.size() * kLightProfileBytes };
        const auto instanceOffset{ ( lightProfileBase + lightProfileBytes + 15 ) & ~usize{ 15 } };

        // Matches SceneRecord and the byte offsets consumed by the Slang shaders.
        const SceneHeader header{
            .mMaterialCount = as<u32>( materials.size() ),
            .mLightCount = as<u32>( lights.size() ),
            .mEmitterCount = as<u32>( emitters.size() ),
            .mLightOffset = as<u32>( lightOffset ),
            .mEmitterOffset = as<u32>( emitterOffset ),
            .mEnvironmentIndex = inputs.mEnvironmentIndex,
            .mFaceOffset = inputs.mEnvironmentFaceBase,
            .mHasFaces = as<u32>( inputs.mCubeEnvironment ),
            .mInstanceOffset = as<u32>( instanceOffset ),
            .mInstanceCount = as<u32>( next.mInstances.size() ),
            .mDirectionalLightCount = as<u32>( eastl::count_if( lights.begin(), lights.end(), []( const Light &light ) {
                return light.mPositionType.w == as<f32>( LightType::eDirectional );
            } ) ),
        };

        for ( const auto* graph: inputs.mGraphPrograms ) {
            next.mGraphPrograms.push_back( *graph );
        }

        next.mLightCount = header.mLightCount;
        next.mPathFeatures = GetScenePathFeatures( materials, inputs.mSurfaces );
        next.mHasLamps = eastl::any_of( inputs.mLights.begin(), inputs.mLights.end(),
            []( const auto &light ) { return light.mPositionType.w != static_cast<f32>( LightType::eDirectional ); } );

        AppendSceneBytes( next.mSceneData, &header, sizeof( header ) );
        AppendSceneBytes( next.mSceneData, materials.data(), materials.size_bytes() );
        AppendSceneBytes( next.mSceneData, packedLights.data(), packedLights.size() * sizeof( Light ) );
        AppendSceneBytes( next.mSceneData, emitters.data(), emitters.size_bytes() );
        AppendSceneBytes( next.mSceneData, profiles.data(), profileBytes );
        next.mSceneData.resize( lightProfileBase );
        for ( const auto *profile: inputs.mLightProfiles ) {
            AppendSceneBytes( next.mSceneData, profile->mValues.data(), kLightProfileBytes );
        }

        next.mSceneData.resize( instanceOffset );
        AppendSceneBytes( next.mSceneData, next.mInstances.data(), next.mInstances.size() * sizeof( WorldRayTracingData::Instance ) );
    }

    // =================================================
    // The frame
    // =================================================

    // How far the exposure moves before path tracing starts over for unlit surfaces.
    static constexpr f32 kUnlitToleranceStops{ 0.1f };

    auto RayTracingModule::AppendSceneBytes( eastl::vector<ubyte> &data, const void *source, usize size ) -> void {
        if ( size == 0 ) {
            return;
        }

        const auto offset{ data.size() };
        data.resize( offset + size );
        std::memcpy( data.data() + offset, source, size );
    }

    auto RayTracingModule::IsOcclusionActive() const -> bool {
        return mTracePassTracesOcclusion && ( ( !mTracePassUsesPathTracing && mConfiguration.mAmbientOcclusionEnabled ) || mAmbientOcclusionDebugEnabled );
    }

    auto RayTracingModule::PrepareGeometryUpload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        // Reuse device-local storage; graph read/write barriers protect earlier ray consumers.
        // Only packed shapes are uploaded here: arena meshes are already on the GPU.
        const auto upload{ [&]( FGBufferHandle handle, const auto &values ) {
            const usize bytes{ values.size() * sizeof( values[0] ) };

            if ( bytes == 0 ) {
                return;
            }

            context.EnsureBufferCapacity( handle, bytes );
            mGeometryUploads.Upload( handle, 0, values.data(), bytes );
        } };

        upload( mAttributeBuffer, mSharedRay->mPackedScene.mAttributes );
        upload( mIndexBuffer, mSharedRay->mPackedScene.mIndices );

        // Deformed regions follow the packed layout. New storage starts empty, so every
        // region is written again, its previous rows included.
        constexpr usize kMinimumDeformedBytes{ 64 };
        const usize deformedBytes{ eastl::max<usize>( usize{ mSharedRay->mPackedScene.mDeformedFloat4s } * sizeof( float4 ), kMinimumDeformedBytes ) };

        if ( context.EnsureBufferCapacity( mDeformedBuffer, deformedBytes ) ) {
            mSharedRay->mDeformedValid = false;
            mSharedRay->mSurfacesValid = false;
        }
    }

    auto RayTracingModule::PrepareSceneUpload( TransferContext &context ) -> void {
        const memory::AllocationScope memoryOwner{ "Renderer/Ray tracing" };

        const auto &scene{ mSharedRay->mPackedScene };
        eastl::vector<u32> textures{};
        textures.reserve( scene.mTextures.size() );

        for ( const auto &texture: scene.mTextures ) {
            textures.push_back( context.GetExternalSRV( texture ) );
        }

        // Graphs load textures of their own, which may arrive in any frame.
        if ( !mSceneUpload.mIsPending && scene.mGraphPrograms.empty() && mSceneUpload.mGeometryRevision == mSharedRay->mGeometryRevision &&
             mSceneUpload.mAddress == context.GetAddress( mSceneDataBuffer ) && mSceneUpload.mTextures == textures ) {
            return;
        }

        auto data{ ResolveSceneTextures( textures ) };
        mGraphParameterBytes = data.size();
        mGraphPayload.Begin();
        eastl::vector<material::MaterialGraphBinding> bindings{};
        for ( const auto& graph: mSharedRay->mPackedScene.mGraphPrograms ) {
            auto binding{ mGraphPayload.Append( context, graph ) };
            // Unconnected surface constants already live in the native factors.
            binding.mConstantMask &= binding.mConnectedMask;
            bindings.push_back( binding );
        }
        const auto address{ mGraphPayload.Prepare( context, mSceneDataBuffer, data.size() ) };
        for ( auto& binding: bindings ) {
            if ( binding.mProgram != 0 ) {
                binding.mProgram += address - 1;
            }
        }
        SceneHeader header{};
        std::memcpy( &header, data.data(), sizeof( header ) );
        for ( u32 index{}; index < header.mMaterialCount; ++index ) {
            const auto offset{ sizeof( header ) + index * sizeof( Material ) + offsetof( Material, mGraph ) };
            material::MaterialGraphBinding token{};
            std::memcpy( &token, data.data() + offset, sizeof( token ) );
            if ( token.mProgram != 0 ) {
                const auto& binding{ bindings.at( token.mProgram - 1 ) };
                std::memcpy( data.data() + offset, &binding, sizeof( binding ) );
            }
        }
        if ( mGraphPayload.HasChanges() ) {
            ResetAccumulation();
        }

        mFrameUploads.Upload( mSceneDataBuffer, 0, data.data(), data.size() );
        mSceneUpload = SceneUpload{
            .mGeometryRevision = mSharedRay->mGeometryRevision,
            .mAddress = context.GetAddress( mSceneDataBuffer ),
            .mTextures = eastl::move( textures ),
            .mIsPending = true,
        };
    }

    auto RayTracingModule::PrepareFrameUpload( TransferContext &context ) -> void {
        MKT_BEGIN_PROFILER();

        PrepareSceneUpload( context );
        mFrameUploads.UploadValue( mViewEffectsBuffer, 0, mViewEffects );
        PrepareDenoiserUpload( context );
        PrepareRestirUpload( context );
        PrepareRadianceCacheUpload( context );
        PreparePathGuidingUpload( context );
        BindFrameResources( context );
        mFrameUploads.UploadValue( mFrameConstantsBuffer, 0, mFrameConstants );
    }

    auto RayTracingModule::CapturePositionHistory( PositionHistory &history ) -> void {
        if ( history.mGeometryRevision == mGeometryRevision ) {
            return;
        }

        // Camera movement never repacks the scene. Avoid gathering millions of
        // unchanged positions just to update the previous camera matrix.
        //
        // Layout (read by GetPreviousHitPosition in PathTracing_Common.slang):
        //   [ object-to-world rows, 3 float4 per instance ][ object-space position per packed vertex ]
        // Previous world position = previous rows * previous local position. Arena
        // shapes never deform, so their current positions are also the previous ones.
        const auto &scene{ mSharedRay->mPackedScene };
        const usize rows{ scene.mInstances.size() * 3 };

        history.mPositions.resize( rows + scene.mPackedVertexCount );

        for ( usize instance{}; instance < scene.mInstances.size(); ++instance ) {
            for ( usize row{}; row < 3; ++row ) {
                history.mPositions[instance * 3 + row] = scene.mInstances[instance].mObjectToWorld[row];
            }
        }

        usize slot{ rows };

        for ( const auto &shape: scene.mPackedShapes ) {
            for ( u32 vertex{}; vertex < shape.mVertexCount; ++vertex ) {
                float3 position{};
                std::memcpy( &position, scene.mAttributes.data() + shape.mPositionOffset + usize{ vertex } * kPositionStreamStride, sizeof( position ) );
                history.mPositions[slot++] = float4{ position, 0.0f };
            }
        }
        history.mGeometryRevision = mGeometryRevision;
        history.mTopologyRevision = mTopologyRevision;
        history.mUploadPending = true;
    }

    auto RayTracingModule::PreparePositionHistoryUpload( TransferContext &context, FGBufferHandle buffer, PositionHistory &history ) -> void {
        // Replaced/reordered geometry has no valid previous vertex correspondence,
        // even when its vertex count is unchanged. Start it at its current pose.
        // A different record count means instances started or stopped sharing a
        // shape: positions no longer correspond, so restart at the current pose.
        const auto &scene{ mSharedRay->mPackedScene };
        const bool sameLayout{ history.mPositions.size() == scene.mInstances.size() * 3 + scene.mPackedVertexCount };

        if ( history.mGeometryRevision == 0 || history.mTopologyRevision != mTopologyRevision || !sameLayout ) {
            history.mGeometryRevision = 0;
            CapturePositionHistory( history );
        }

        const auto bytes{ history.mPositions.size() * sizeof( core::float4 ) };
        const bool replaced{ context.EnsureBufferCapacity( buffer, bytes ) };
        history.mUploadPending |= replaced;
        if ( history.mUploadPending ) {
            // Upload once per captured pose (or fresh storage), not once per view
            // update. Transfer and ray-read dependencies remain owned by the graph.
            mFrameUploads.Upload( buffer, 0, history.mPositions.data(), bytes );
        }
    }

    auto RayTracingModule::PrepareDenoiserUpload( TransferContext &context ) -> void {
        if ( !mTracePassWritesFrame ) {
            return;
        }

        // After a cut nothing has moved: the last pose is this one.
        if ( !mHasLastFrame ) {
            CapturePositionHistory( mPreviousPositions );
        }

        PreparePositionHistoryUpload( context, mPreviousPositionsBuffer, mPreviousPositions );

        const auto getImage{ [&context]( const FGTextureHandle texture ) {
            return texture.mHandle ? context.GetUAV( texture ) : 0u;
        } };

        mDenoiserData.mSignalImages = { getImage( mSignals.mColor ), getImage( mSignals.mDiffuse ), getImage( mSignals.mSpecular ), getImage( mSignals.mBase ) };
        mDenoiserData.mGuideImages = { getImage( mGuides.mDiffuseAlbedo ), getImage( mGuides.mSpecularAlbedo ), getImage( mGuides.mNormalRoughness ), getImage( mGuides.mDepth ) };
        mDenoiserData.mMotionImages = { getImage( mGuides.mMotion ), getImage( mGuides.mSpecularHitDistance ), getImage( mLightChange ), 0u };
        mDenoiserData.mPreviousPositions = context.GetAddress( mPreviousPositionsBuffer );
        mDenoiserData.mSize = GetFrameDimensions();
        mDenoiserData.mFrameIndex = mTraceFrameIndex;

        // The matrices stay without jitter, so motion describes motion and not where in the pixel rays go.
        mDenoiserData.mPreviousViewProjection = mHasLastFrame ? mLastViewProjection : mDenoiserData.mViewProjection;
        mDenoiserData.mPreviousViewDepth = mHasLastFrame ? mLastViewDepth : mDenoiserData.mViewDepth;
        mDenoiserData.mJitter = float4{ mTracePassUsesPathTracing ? GetFilmJitter() : float2{}, mHasLastFrame ? 1.0f : 0.0f, 0.0f };
        mDenoiserData.mOptions = uint4{ mDenoiserSettings.mFollowsClearSurfaces ? 1u : 0u, GetSparsePattern(), 0u, 0u };
        mDenoiserData.mLightProbes = mTracePassFindsLightChange ? context.GetAddress( mLightProbes ) : 0;
        mDenoiserData.mHasLightProbes = mHasLightProbes && mHasLastFrame ? 1u : 0u;
        mFrameUploads.UploadValue( mDenoiserDataBuffer, 0, mDenoiserData );
    }

    auto RayTracingModule::ResolveSceneTextures( const eastl::span<const u32> textures ) const -> eastl::vector<ubyte> {
        auto data{ mSharedRay->mPackedScene.mSceneData };
        SceneHeader header{};
        std::memcpy( &header, data.data(), sizeof( header ) );

        const auto resolve{ [&]( i32 index ) -> i32 {
            return index < 0 ? kInvalidTextureIndex : as<i32>( textures[as<usize>( index )] );
        } };

        header.mEnvironmentIndex = resolve( header.mEnvironmentIndex );

        // The CPU header stores the first face slot. Raygen expects a byte offset.
        if ( header.mHasFaces ) {
            const auto firstFace{ header.mFaceOffset };
            header.mFaceOffset = as<u32>( data.size() );

            for ( usize face{}; face < mEnvironmentFaces.size(); ++face ) {
                const auto descriptor{ textures[firstFace + face] };
                AppendSceneBytes( data, &descriptor, sizeof( descriptor ) );
            }
        }

        std::memcpy( data.data(), &header, sizeof( header ) );

        for ( u32 index{}; index < header.mMaterialCount; ++index ) {
            Material material{};
            const usize offset{ sizeof( header ) + index * sizeof( Material ) };
            std::memcpy( &material, data.data() + offset, sizeof( material ) );

            VisitMaterialTextures( material, [&]( material::MapType, i32 &texture ) {
                texture = resolve( texture );
            } );

            std::memcpy( data.data() + offset, &material, sizeof( material ) );
        }

        return data;
    }

    auto RayTracingModule::BindFrameResources( TransferContext &context ) -> void {
        // Scene arrays use buffer addresses. Textures, samplers and the TLAS use descriptor indices.
        mFrameConstants.mDenoiser = mTracePassWritesFrame ? context.GetAddress( mDenoiserDataBuffer ) : 0;
        mFrameConstants.mAttributes = context.GetAddress( mAttributeBuffer );
        mFrameConstants.mIndices = context.GetAddress( mIndexBuffer );
        mFrameConstants.mArenaAttributes = context.GetAddress( mArenaAttributeBuffer );
        mFrameConstants.mArenaIndices = context.GetAddress( mArenaIndexBuffer );
        mFrameConstants.mDeformed = context.GetAddress( mDeformedBuffer );
        mFrameConstants.mData = context.GetAddress( mSceneDataBuffer );
        mFrameConstants.mViewEffects = context.GetAddress( mViewEffectsBuffer );

        mFrameConstants.mOutput = context.GetUAV( mRadianceOutput );
        mFrameConstants.mAuxiliary = context.GetUAV( mAccumulatedLightingOutput );
        mFrameConstants.mHistory = mLightingHistory.mHandle ? context.GetSRV( mLightingHistory ) : 0;
        mFrameConstants.mOcclusionOutput = context.GetUAV( mOcclusionOutput );
        mFrameConstants.mOcclusionHistory = context.GetSRV( mOcclusionHistory );
        mFrameConstants.mOcclusion = glm::uvec4{ IsOcclusionActive(),
            mConfiguration.mAoSamplesPerFrame, mAccumulatedOcclusionSamples, mConfiguration.mUseCosineWeightedAoSampling };
        mFrameConstants.mOcclusionMaxDistance = mConfiguration.mAoMaxDistance > 0.0f ? mConfiguration.mAoMaxDistance : 1e30f;
        mFrameConstants.mLightTree = mSharedRay->mPackedScene.mLightTree;
        mFrameConstants.mMaterialSampler = context.GetSampler( mMaterialSampler );
        mFrameConstants.mAtmosphereSampler = context.GetSampler( mAtmosphereSampler );
        mFrameConstants.mScene = context.GetRayScene( mSceneAccelerationStructure );
        mFrameConstants.mClusterDetail = mGeometry ? core::float4{ mGeometry->GetAllowedError() * mGeometry->GetClusterErrorScale(), 0.0f, 0.0f } : core::float4{};
        for ( usize table{}; table < mOpenPbrTables.mTables.size(); ++table ) {
            mFrameConstants.mOpenPbrTables[table] = context.GetSRV( mOpenPbrTables.mTables[table] );
        }
        mFrameConstants.mOpenPbrSampler = context.GetSampler( mOpenPbrTables.mSampler );

        for ( usize index{}; index < mAtmosphereTextures.size(); ++index ) {
            const auto &texture{ mAtmosphereTextures[index] };
            mFrameConstants.mAtmosphereTextures[index] = texture
                                                             ? context.GetExternalSRV( texture )
                                                             : 0;
        }

        mFrameConstants.mFrame = glm::uvec4{
            mTraceFrameIndex,
            mTracePassUsesPathTracing ? mActivePathSamples : mConfiguration.mRayGiSamplesPerFrame,
            mTracePassUsesPathTracing ? mConfiguration.mPathMaxBounces : mConfiguration.mRayGiMaxBounces,
            mTracePassUsesPathTracing ? 1u : 0u
        };
        // Spectral transport is a path-tracing mode; hybrid lighting stays RGB.
        mFrameConstants.mSpectral = mTracePassUsesPathTracing && mConfiguration.mSpectralRenderingEnabled ? 1u : 0u;
        mFrameConstants.mDispatchSize = mDimensions;
        mFrameConstants.mRasterDistances = mRasterDistances.mHandle ? context.GetSRV( mRasterDistances ) : 0;
        mFrameConstants.mUpscaleGuides = mTracePassUsesHalfResolution
                                             ? core::uint2{ context.GetUAV( mUpscaleAlbedos ), context.GetUAV( mUpscaleNormals ) }
                                             : core::uint2{};
        mFrameConstants.mIndirectScale = mTracePassUsesHalfResolution ? kIndirectScale : 1u;
        mFrameConstants.mAovImages = mTracePassUsesAovs
                                         ? glm::uvec4{ context.GetUAV( mAovs.mAlbedoDepth ), context.GetUAV( mAovs.mNormal ), context.GetUAV( mAovs.mSpecular ), 1u }
                                         : glm::uvec4{};

        // Offline polish ( PathTracing_Pixel.slang ): path tracing only, and adaptive sampling only while
        // the image accumulates ( a denoiser restarts every frame ).
        const bool progressive{ mTracePassUsesPathTracing && !mTracePassWritesFrame };
        const bool adaptive{ progressive && mTracePassUsesAdaptiveSampling && mConfiguration.mAdaptiveSamplingEnabled };
        mFrameConstants.mSampling = glm::vec4{
            mTracePassUsesPathTracing && mConfiguration.mFireflyClamp == PathFireflyClamp::eUser ? LuminanceToShader( mConfiguration.mFireflyClampNits ) : 0.0f,
            mTracePassUsesPathTracing && mConfiguration.mFireflyClamp == PathFireflyClamp::eAuto ? kAutoFireflyClampRatio : 0.0f,
            adaptive ? mConfiguration.mAdaptiveSamplingThreshold : 0.0f,
            mTracePassUsesPathTracing && !mConfiguration.mCausticsEnabled ? kCausticsOffRoughness : 0.0f,
        };
        mFrameConstants.mSamplingImages = glm::uvec4{ adaptive ? context.GetUAV( mSampleStatistics ) : 0u, progressive ? mFadedSamples : 0u, 0u, 0u };
        mFrameConstants.mShadowCatcher = glm::vec4{ mTracePassUsesPathTracing && mConfiguration.mShadowCatcherEnabled ? 1.0f : 0.0f,
            mConfiguration.mShadowCatcherHeight, 0.0f, 0.0f };
        mFrameConstants.mOptions = glm::uvec4{ mTracePassWritesFrame ? 0u : mAccumulatedRadianceSamples, TracesDirectLight( mConfiguration ) && !SamplesLamps() ? mConfiguration.mShadowSamplesPerFrame : 0u,
            ( mConfiguration.mReflectionsEnabled ? kHybridReflectionsOption : 0u ) |
                ( mConfiguration.TracesIndirectLight() ? kHybridGiOption : 0u ) |
                ( mHybridShadowHistoryValid ? kHybridShadowHistoryOption : 0u ) |
                ( mSunShadowPipeline.mHandle != 0 ? kHybridWithoutSunsOption : 0u ),
            mTracePassUsesPathTracing ? mConfiguration.mPathMaxSamples : mConfiguration.mReflectionMaxBounces };
    }

    auto RayTracingModule::PrepareView( const scene::Camera &camera, f32 environmentScale ) -> void {
        if ( mConfiguration.mPathTracingEnabled && mAccumulatedRadianceSamples > mConfiguration.mPathMaxSamples ) {
            mAccumulatedRadianceSamples = 0;
        }

        const auto inverse{ glm::inverse( camera.GetViewProjection() ) };

        // Motion blur: camera samples spread between the shutter's opening and this pose.
        const bool blurred{ mConfiguration.mPathTracingEnabled && mHasShutter };
        mFrameConstants.mShutterInverseViewProjection = blurred ? glm::inverse( mShutterViewProjection ) : inverse;
        mFrameConstants.mShutter = core::float4{ mShutterPosition, blurred ? 1.0f : 0.0f };

        // PBRT's perspective camera samples a finite aperture and aims at a focus plane.
        // https://pbr-book.org/4ed/Cameras_and_Film/Projective_Camera_Models
        // Denoisers with a memory follow sharp surfaces: their pictures are blurred after ( DepthOfFieldModule ).
        // The shader tells a pinhole by its radius; hybrid lighting reads the forward axis without a lens too.
        const auto pose{ glm::inverse( camera.GetViewMatrix() ) };
        const auto forward{ float4{ -glm::normalize( float3{ pose[2] } ), 0.0f } };
        mViewEffects.mLens = { .mForward = forward };

        if ( const auto &settings{ camera.GetDepthOfFieldSettings() };
             mConfiguration.mPathTracingEnabled && settings.mEnabled && !camera.IsOrthographic() && !mDenoiserSettings.HasMemory() ) {
            const auto lens{ GetCameraLens( settings, mFocusDistance ) };
            mViewEffects.mLens = {
                .mRight = float4{ glm::normalize( float3{ pose[0] } ), lens.mApertureRadius },
                .mUp = float4{ glm::normalize( float3{ pose[1] } ), lens.mFocusDistance },
                .mForward = forward,
                .mAperture = float4{ lens.mBladeCount, lens.mBladeCurvature, lens.mBladeRotation, 0.0f },
            };
        }

        // Path tracing averages frames: what follows the exposure keeps its light until the exposure is visibly another one.
        const f32 unlitLight{ 1.0f / mExposure };
        const bool averages{ mConfiguration.mPathTracingEnabled && mGeometry && mGeometry->FollowsExposure() };

        if ( !averages || std::abs( std::log2( unlitLight / mFrameConstants.mUnlitLight ) ) > kUnlitToleranceStops ) {
            mFrameConstants.mUnlitLight = unlitLight;
        }

        // Camera, lens and transport changes invalidate the radiance averaged into this view.
        u64 viewHash{ kRevisionHashSeed };
        Hash( viewHash, inverse );
        Hash( viewHash, mConfiguration.mPathMaxBounces );
        Hash( viewHash, mConfiguration.mPathTracingEnabled );
        Hash( viewHash, mConfiguration.mSpectralRenderingEnabled );
        Hash( viewHash, mConfiguration.mShadowsEnabled );
        Hash( viewHash, SamplesLamps() );
        Hash( viewHash, mConfiguration.mReflectionsEnabled );
        Hash( viewHash, mConfiguration.TracesIndirectLight() );
        Hash( viewHash, mConfiguration.mShadowSamplesPerFrame );
        Hash( viewHash, mConfiguration.mReflectionMaxBounces );
        Hash( viewHash, mConfiguration.mRayGiSamplesPerFrame );
        Hash( viewHash, mConfiguration.mRayGiMaxBounces );
        Hash( viewHash, environmentScale );
        Hash( viewHash, core::float3{ mViewEffects.mBackground } );
        Hash( viewHash, mViewEffects.mLens );
        Hash( viewHash, mFrameConstants.mShutterInverseViewProjection );
        Hash( viewHash, mFrameConstants.mShutter );

        if ( averages ) {
            Hash( viewHash, mFrameConstants.mUnlitLight );
        }

        // A denoiser with a memory gathers samples over frames: while the view moves, one per pixel is enough.
        const bool temporalDenoising{ mDenoiserSettings.HasMemory() };
        const bool moving{ viewHash != mAccumulationViewHash };

        if ( mConfiguration.mPathSampleBudget == PathSampleBudget::eFixed ) {
            mActivePathSamples = temporalDenoising && mDenoiserSettings.mAdaptiveSampling && moving ? 1u : mConfiguration.mPathSamplesPerFrame;
        }
        else if ( moving ) {
            // An automatic budget keeps a moving view responsive and climbs again once it holds still.
            mBudgetPathSamples = 1;
            mActivePathSamples = 1;
        }
        else {
            // Scaled by the frame time the budget leaves, once per new measurement: down at once, up by at
            // most kBudgetMaxGrowth a step, since the GPU's timing arrives a few frames late.
            static constexpr f64 kBudgetMaxGrowth{ 2.0 };

            if ( mMeasuredSubmission != mBudgetSubmission && mMeasuredFrameMilliseconds > 0.0 ) {
                mBudgetSubmission = mMeasuredSubmission;
                const auto current{ static_cast<f64>( mBudgetPathSamples ) };
                const auto scaled{ current * GetPathFrameBudget( mConfiguration.mPathSampleBudget ) / mMeasuredFrameMilliseconds };
                mBudgetPathSamples = glm::clamp( static_cast<u32>( std::floor( glm::min( scaled, current * kBudgetMaxGrowth ) ) ), 1u,
                    RayTracingConfiguration::kMaxPathSamplesPerFrame );
            }

            mActivePathSamples = mBudgetPathSamples;
        }

        if ( viewHash != mAccumulationViewHash ) {
            ResetAccumulation();
            mAccumulationViewHash = viewHash;
        }

        // The film's shift doesn't move the view: what was gathered stays.
        mFrameConstants.mInverseViewProjection = inverse * glm::inverse( mFilmShift );
        mFrameConstants.mCamera = core::float4{ camera.GetPosition(), camera.GetProjectionType() == scene::ProjectionType::eOrthographic ? 1.0f : 0.0f };

        // The view looks down its negative z axis.
        const auto viewRows{ glm::transpose( camera.GetViewMatrix() ) };
        mDenoiserData.mViewProjection = camera.GetViewProjection();
        mDenoiserData.mViewDepth = -viewRows[2];

        mIsPictureFinished = mTracePassUsesPathTracing && mTracePassWritesFrame && !mDenoiserSettings.HasMemory() &&
                             mStillPathSamples >= mConfiguration.mPathMaxSamples;

        mViewEffects.mBackground.w = environmentScale;

        mViewEffects.mControl.z = camera.GetNearPlane();
        mViewEffects.mControl.w = camera.GetFarPlane();
    }

}// namespace mikoto::graphics
