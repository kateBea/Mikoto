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

#include <cmath>
#include <cstring>
#include <limits>

#include <EASTL/algorithm.h>

#include <Assets/AssetRegistryService.hh>

#include <Core/Core.hh>
#include <Core/Exception.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Material/SkyboxMaterial.hh>

#include <Renderer/ForwardRenderer/Passes/CameraModule.hh>
#include <Renderer/ForwardRenderer/Passes/CloudsModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/PrepassModule.hh>
#include <Renderer/ForwardRenderer/Passes/PresentationModule.hh>
#include <Renderer/ForwardRenderer/Passes/ShadowMappingModule.hh>
#include <Renderer/ForwardRenderer/Passes/GrassModule.hh>
#include <Renderer/ForwardRenderer/Passes/TerrainModule.hh>
#include <Renderer/Rhi/Utility.hh>

namespace mikoto::renderer {

    using namespace mikoto::core;

    // GrassFlow's placement, cubic deformation and shading are adapted to
    // Mikoto's generated terrain, bindless resources and shared wind volumes.
    // https://github.com/Mithzzx/Project-GrassFlow (MIT; see THIRD_PARTY.md).
    // These layouts mirror base/Grass_Helpers.slang on Vulkan and D3D12.
    // Tiles by distance and 15/7-vertex strips follow the geometry LOD approach
    // in Eric Wohllaib's GDC talk, Procedural Grass in Ghost of Tsushima:
    // https://www.youtube.com/watch?v=Ibe1JBF5i5Y
    // The hierarchical rank used to hide tile transitions is Mikoto-specific.

    // Mirrored by GrassTiles_Comp ( kTerrainLodGroupSize ) and GrassArguments_Comp.
    static constexpr core::u32 kTilesGroupSize{ 64 };
    static constexpr core::u32 kArgumentsGroupSize{ 64 };

    struct TerrainGrassDescription {
        core::float4x4 mWorld{ 1.0f };
        core::float4 mTiling{};
        core::float4 mShape{};
        core::float4 mView{};
        core::float4 mWind{};
        core::float4 mRootColor{};
        core::float4 mMidColor{};
        core::float4 mTipColor{};
        core::float4 mDryColor{};
        core::float4 mLighting{};
        core::float4 mDetail{};
        core::float4 mLimits{};
        core::float4 mBudgets{};
        core::float4 mShadows{};
        core::uint4 mGrid{};
        core::uint4 mRanges{};
        core::uint4 mControl{};
        core::uint4 mMesh{};
        core::float4 mMaterialColor{};
        core::float4 mMaterialOptions{};
        core::float4 mPalette{};
        SPointer mSurface{};
        SPointer mWindField{};
        SPointer mTiles{};
        SPointer mCounter{};
    };

    struct TerrainGrassParameters {
        SPointer mDescriptions{};
        SPointer mGrids{};
        SPointer mCamera{};
        SPointer mBlades{};
        SPointer mMeshes{};
        SPointer mHiZ{};
        core::u32 mArguments{};
        core::u32 mTerrain{};
        core::u32 mLod{};
        core::u32 mFinalize{};
        core::u32 mHiZWidth{};
        core::u32 mHiZHeight{};
        core::u32 mHiZLevels{};
    };

    auto GrassSettings::GetReach() const -> core::f32 {
        // Blades vary in height and lean ( kGrassTileHeights in GrassTiles_Comp ).
        constexpr core::f32 kHeights{ 2.0f };
        core::f32 tallest{ 1.0f };

        for ( const auto &variant: mMeshVariants ) {
            tallest = glm::max( tallest, variant.mHeightScale );
        }

        const auto spacing{ 1.0f / glm::sqrt( glm::max( mDensity, 0.1f ) ) };
        return glm::max( mHeight * kHeights * ( mUseCustomMesh ? tallest : 1.0f ), spacing + glm::abs( mClumpStrength ) );
    }

    GrassModule::GrassModule( rhi::RenderResolution resolution )
        : mResolution{ resolution } {
    }

    auto GrassModule::SetScene( const scene::World *scene ) -> void {
        mScene = scene;
    }

    auto GrassModule::SetCamera( const scene::Camera *camera ) -> void {
        mCamera = camera;
    }

    auto GrassModule::SetTerrain( const TerrainModule *terrain ) -> void {
        mTerrain = terrain;
    }

    auto GrassModule::HasGrass() const -> bool {
        if ( !mScene ) {
            return false;
        }

        const auto landscapes{ mScene->GetRegistry().view<scene::LandscapeComponent>() };
        return eastl::any_of( landscapes.begin(), landscapes.end(), [&]( const entt::entity entity ) {
            return landscapes.get<scene::LandscapeComponent>( entity ).GetSurfaceSettings().mGrass.mEnabled;
        } );
    }

    auto GrassModule::UploadGrass( TransferContext &ctx, core::Blackboard &b ) -> void {
        mGrassDraws.clear();
        if ( !mScene || !mCamera ) {
            return;
        }
        const auto &info{ b.Get<GrassModuleInfo>() };
        eastl::vector<TerrainGrassDescription> descriptions{};
        eastl::vector<DrawIndirectCommand> arguments{};
        eastl::vector<GrassMeshVertex> meshVertices{};
        core::u32 bladeCount{};
        // Each mesh has its own indirect batches but shares the same seeded
        // placement grid. Disjoint weight intervals choose exactly one model
        // per root; adding varieties does not multiply the field's density.
        struct Source {
            core::u32 mTerrain{};
            GrassSettings mSettings{};
            core::float4 mPalette{ 0, 1, 1, 0 };
        };
        eastl::vector<Source> sources{};
        for ( core::u32 terrainIndex{}; terrainIndex < mTerrain->GetTerrains().size(); ++terrainIndex ) {
            const auto &grass{ mScene->GetRegistry().get<scene::LandscapeComponent>( mTerrain->GetTerrains()[terrainIndex].mEntity ).GetSurfaceSettings().mGrass };
            if ( !grass.mEnabled ) {
                continue;
            }
            eastl::vector<GrassMeshVariant> choices{};
            if ( grass.mUseCustomMesh ) {
                choices.push_back( { grass.mMesh, grass.mMeshIndex, grass.mMeshWeight } );
                for ( core::usize i{}; i < glm::min<core::usize>( grass.mMeshVariants.size(), 7 ); ++i ) {
                    choices.push_back( grass.mMeshVariants[i] );
                }
                eastl::erase_if( choices, []( const auto &choice ) {
                    return !choice.mMesh.GetID() || choice.mWeight <= 0;
                } );
            }
            float total{};
            for ( const auto &choice: choices ) {
                total += choice.mWeight;
            }
            float start{};
            if ( choices.empty() ) {
                // Zero-weight entries deliberately disable an authored palette.
                if ( grass.mUseCustomMesh && ( grass.mMesh.GetID() || !grass.mMeshVariants.empty() ) ) {
                    continue;
                }
                auto settings{ grass };
                settings.mUseCustomMesh = false;
                sources.push_back( { terrainIndex, eastl::move( settings ), { 0, 1, 1, 0 } } );
            }
            else {
                for ( const auto &choice: choices ) {
                    auto settings{ grass };
                    settings.mMesh = choice.mMesh;
                    settings.mMeshIndex = choice.mMeshIndex;
                    settings.mHeight *= glm::clamp( choice.mHeightScale, .1f, 4.0f );
                    settings.mWidth *= glm::clamp( choice.mWidthScale, .1f, 4.0f );
                    settings.mMeshVariants.clear();
                    sources.push_back( { terrainIndex, eastl::move( settings ), { start, start + choice.mWeight, total, 0 } } );
                    start += choice.mWeight;
                }
            }
        }
        mGrassMeshes.resize( sources.size() );
        const auto enabledTerrains{ glm::max( 1u, static_cast<core::u32>( sources.size() ) ) };

        for ( core::u32 index{}; index < sources.size(); ++index ) {
            const auto &source{ sources[index] };
            const auto &terrain{ mTerrain->GetTerrains()[source.mTerrain] };
            const auto &grass{ source.mSettings };
            if ( !grass.mEnabled || bladeCount >= kMaxGrassBlades ) {
                continue;
            }
            const auto world{ mScene->GetRegistry().get<scene::TransformComponent>( terrain.mEntity ).GetWorldTransform() };
            const float scale{ glm::length( core::float3{ world[1] } ) };
            if ( scale < .0001f || glm::abs( glm::determinant( world ) ) < 1e-9f ) {
                continue;
            }
            TerrainGrassDescription description{};
            auto &custom{ mGrassMeshes[index] };
            description.mMesh.z = 0xffffffffu;
            description.mMaterialColor = core::float4{ 1 };
            if ( grass.mUseCustomMesh && grass.mMesh.GetID() ) {
                if ( custom.mRequest.GetRef().GetID() != grass.mMesh.GetID() || custom.mRequest.GetState() == asset::AssetState::eUnloaded ) {
                    custom = {};
                    custom.mRequest = asset::AssetRegistryService::Get()->Load<asset::Model>( grass.mMesh );
                }
                const auto model{ custom.mRequest.GetIfReady() };
                if ( !model || model->IsSkinned() || grass.mMeshIndex >= model->GetMeshNodeCount() ) {
                    continue;
                }
                const auto &mesh{ model->GetMeshNode( grass.mMeshIndex ) };
                const auto &data{ mesh.GetRenderData() };
                if ( !data || data->IsSkinned() || data->GetIndices().size() > 8192 ) {
                    continue;
                }
                if ( custom.mSource != data.GetPtr() || custom.mRevision != data->GetRevision() || custom.mMeshIndex != grass.mMeshIndex ) {
                    custom.mVertices.clear();
                    custom.mTexture = {};
                    custom.mInlineTexture.Reset();
                    custom.mSource = data.GetPtr();
                    custom.mRevision = data->GetRevision();
                    custom.mMeshIndex = grass.mMeshIndex;
                    const auto bytes{ data->GetAttributes() };
                    const auto &offsets{ data->GetOffsets() };
                    const auto stream{ [&]<typename T>( MeshStream kind, core::u32 vertex ) {
                        T result{};
                        std::memcpy( &result, bytes.data() + offsets[static_cast<core::usize>( kind )] + vertex * sizeof( T ), sizeof( T ) );
                        return result;
                    } };
                    const auto transform{ mesh.GetTransform() };
                    const auto normalTransform{ glm::transpose( glm::inverse( core::float3x3{ transform } ) ) };
                    core::float3 minimum{ std::numeric_limits<float>::max() };
                    core::float3 maximum{ -std::numeric_limits<float>::max() };
                    for ( core::u32 vertex{}; vertex < data->GetVertexCount(); ++vertex ) {
                        const auto point{ core::float3{ transform * core::float4{ stream.template operator()<core::float3>( MeshStream::Position, vertex ), 1 } } };
                        minimum = glm::min( minimum, point );
                        maximum = glm::max( maximum, point );
                    }
                    const float height{ maximum.y - minimum.y };
                    const float width{ glm::max( maximum.x - minimum.x, maximum.z - minimum.z ) };
                    if ( height > 1e-5f && width > 1e-5f && data->GetIndices().size() % 3 == 0 ) {
                        const auto center{ ( minimum + maximum ) * .5f };
                        // The base colour map's UV set, as the model's binding gives it.
                        const auto &bindings{ mesh.GetProperties().mTextureBindings };
                        const auto baseColor{ eastl::find_if( bindings.begin(), bindings.end(), []( const auto &binding ) {
                            return binding.second.mMapType == material::MapType::eBaseColor;
                        } ) };
                        const auto uvStream{ baseColor != bindings.end() && baseColor->second.mUvSet == 1 ? MeshStream::UV1 : MeshStream::UV0 };
                        for ( const auto vertex: data->GetIndices() ) {
                            const auto point{ core::float3{ transform * core::float4{ stream.template operator()<core::float3>( MeshStream::Position, vertex ), 1 } } };
                            const auto authoredNormal{ normalTransform * stream.template operator()<core::float3>( MeshStream::Normal, vertex ) };
                            // Inverse transpose of the rest-space normalization. Instance
                            // dimensions are applied independently in the vertex shader.
                            const auto scaledNormal{ authoredNormal * core::float3{ width, height, width } };
                            const auto normal{ glm::dot( scaledNormal, scaledNormal ) > 1e-8f ? glm::normalize( scaledNormal ) : core::float3{ 0, 0, 1 } };
                            const auto uv{ stream.template operator()<core::float2>( uvStream, vertex ) };
                            const core::float3 normalized{ ( point.x - center.x ) / width, ( point.y - minimum.y ) / height, ( point.z - center.z ) / width };
                            custom.mVertices.push_back( { { normalized, uv.y }, { normal, uv.x } } );
                        }
                    }
                    // Model texture references remain asynchronous and resident for
                    // as long as this terrain uses the imported mesh.
                    for ( const auto &[path, binding]: mesh.GetProperties().mTextureBindings ) {
                        if ( binding.mMapType == material::MapType::eBaseColor ) {
                            custom.mInlineTexture = binding.mTexture;
                            if ( !path.IsEmpty() ) {
                                custom.mTexture = asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::AssetRef<asset::Texture>{ path } );
                            }
                            break;
                        }
                    }
                }
                if ( custom.mVertices.empty() ) {
                    continue;
                }
                auto resource{ custom.mInlineTexture };
                if ( custom.mTexture.GetRef().GetID() ) {
                    if ( custom.mTexture.GetState() == asset::AssetState::eUnloaded ) {
                        custom.mTexture = asset::AssetRegistryService::Get()->Load<asset::Texture>( custom.mTexture.GetRef() );
                    }
                    const auto loaded{ custom.mTexture.GetIfReady() };
                    if ( !loaded ) {
                        continue;
                    }
                    resource = loaded->GetResource();
                }
                if ( resource ) {
                    const auto &format{ rhi::GetFormatInfo( resource->GetFormat() ) };
                    description.mMesh.z = ctx.GetExternalSRV( resource );
                    description.mMesh.w = !format.mIsSRGB && format.mKind != rhi::FormatKind::Float ? 1u : 0u;
                }
                description.mMesh.x = static_cast<core::u32>( meshVertices.size() );
                description.mMesh.y = static_cast<core::u32>( custom.mVertices.size() );
                const auto &properties{ mesh.GetProperties() };
                description.mMaterialColor = { properties.mOpenPbr.mBase.mColor, properties.mOpenPbr.mGeometry.mOpacity };
                const auto alpha{ properties.mAlphaMode };
                description.mMaterialOptions = { alpha == material::AlphaMode::eBlend ? .5f : properties.mAlphaCutoff,
                    alpha == material::AlphaMode::eOpaque ? 0.0f : 1.0f, resource ? 1.0f : 0.0f, 0 };
                meshVertices.insert( meshVertices.end(), custom.mVertices.begin(), custom.mVertices.end() );
            }
            else {
                custom = {};
            }

            const auto inverse{ glm::inverse( world ) };
            const auto camera{ core::float3{ inverse * core::float4{ mCamera->GetPosition(), 1.0f } } };
            const float distance{ glm::clamp( grass.mViewDistance, 5.0f, kMaxGrassViewDistance ) };
            const float nearDistance{ glm::clamp( grass.mLodDistance, 1.0f, distance ) };
            const float midDistance{ glm::clamp( grass.mFarLodDistance, nearDistance, distance ) };

            // Bound world distance by local XZ distance. The largest singular
            // value of the inverse's planar rows handles rotated/non-uniformly
            // scaled landscapes without discarding potentially visible roots.
            const core::float3 rowX{ inverse[0][0], inverse[1][0], inverse[2][0] };
            const core::float3 rowZ{ inverse[0][2], inverse[1][2], inverse[2][2] };
            const float xx{ glm::dot( rowX, rowX ) };
            const float xz{ glm::dot( rowX, rowZ ) };
            const float zz{ glm::dot( rowZ, rowZ ) };
            const float planarScale{ 1.0f / glm::sqrt( .5f * ( xx + zz + glm::sqrt( ( xx - zz ) * ( xx - zz ) + 4 * xz * xz ) ) ) };
            const float densityDistance{ glm::min( nearDistance, midDistance * .5f ) };
            const float fineSpacing{ glm::max( 1.0f / glm::sqrt( glm::clamp( grass.mDensity, .1f, 100.0f ) ), 2.0f * nearDistance / ( planarScale * 1022.0f ) ) };
            const auto complexity{ glm::max( description.mMesh.y, kGrassHighBladeVertexCount ) };
            const auto capacity{ glm::min( glm::min( 524288u, 16777216u / complexity ), glm::min( kMaxGrassBlades / enabledTerrains / kGrassLodCount, ( kMaxGrassBlades - bladeCount ) / kGrassLodCount ) ) };
            if ( capacity == 0 ) {
                continue;
            }
            description.mWorld = world;
            description.mTiling = { fineSpacing, float( kGrassTileCapacity ), 0, 0 };
            description.mShape = { grass.mHeight, grass.mWidth, grass.mBend, glm::max( grass.mClumpSize, .2f ) };
            description.mView = { distance, nearDistance, midDistance, float( std::fmod( mScene->GetTime().mSimulationTime, 4096.0 ) ) };
            description.mWind = { grass.mWindDirection, grass.mWindSpeed, grass.mWindStrength };
            description.mRootColor = { grass.mRootColor, grass.mAmbientOcclusion };
            description.mMidColor = { grass.mMidColor, grass.mDryAmount };
            description.mTipColor = { grass.mTipColor, grass.mRoughness };
            description.mDryColor = { grass.mDryColor, grass.mColorVariation };
            description.mLighting = { grass.mTranslucency, grass.mTranslucencyPower, grass.mNormalRounding, grass.mWidthCompensation };
            description.mDetail = { grass.mMinDensity, densityDistance, grass.mWindFrequency, grass.mWindFlutter };
            description.mLimits = { grass.mMinElevation, grass.mMaxElevation, grass.mClumpStrength, glm::cos( glm::radians( grass.mMaxSlope ) ) };
            description.mBudgets.w = grass.mHeightVariation;
            description.mShadows = { grass.mCastShadows ? 1.0f : 0.0f, grass.mShadowDensity,
                grass.mContactShadows ? 1.0f : 0.0f, 0 };
            description.mGrid = { terrain.mWorld.GetResolutionX(), terrain.mWorld.GetResolutionY(), source.mTerrain, 0 };
            description.mRanges = { bladeCount, capacity, static_cast<core::u32>( descriptions.size() ) * kGrassLodCount, grass.mSeed };
            description.mControl = { glm::min( grass.mLayer, kTerrainSurfaceLayerCount - 1 ), glm::floatBitsToUint( grass.mSelfShadow ),
                grass.mOcclusionEnabled ? 1u : 0u, glm::floatBitsToUint( glm::max( grass.mWindDistance, 1.0f ) ) };
            description.mPalette = source.mPalette;
            description.mSurface = ctx.GetAddress( info.mTerrainSurfaces ) + source.mTerrain * TerrainModule::GetSurfaceRecordSize();
            description.mWindField = ctx.GetAddress( b.Get<GeometrySceneInfo>().mWindFieldBuffer );
            descriptions.push_back( description );
            for ( core::u32 lod{}; lod < kGrassLodCount; ++lod ) {
                const core::u32 vertices{ description.mMesh.y ? description.mMesh.y : ( lod == 0 ? kGrassHighBladeVertexCount : kGrassLowBladeVertexCount ) };
                arguments.push_back( DrawIndirectCommand{ vertices, 0, 0, 0 } );
            }
            mGrassDraws.push_back( GrassDraw{
                .mTerrain = terrain.mEntity,
                .mPatchCapacity = terrain.mPatchCapacity,
                .mFirstBlade = bladeCount,
                .mCapacity = capacity,
                .mCustomMesh = description.mMesh.y != 0,
                .mCastShadows = grass.mCastShadows && grass.mShadowDensity > 0,
                .mContactShadows = grass.mContactShadows,
                .mProxyVertices = ( terrain.mWorld.GetResolutionX() - 1 ) * ( terrain.mWorld.GetResolutionY() - 1 ) * 6,
            } );
            bladeCount += capacity * kGrassLodCount;
        }
        if ( descriptions.empty() ) {
            return;
        }

        // Every description has its own room for tiles and its own counter, zero each frame.
        const eastl::vector<core::ubyte> counters( descriptions.size() * kGrassCounterBytes );
        ctx.EnsureBufferCapacity( info.mGrassTiles, descriptions.size() * kGrassTileCapacity * kGrassTileBytes );
        ctx.EnsureBufferCapacity( info.mGrassCounters, counters.size() );
        ctx.EnsureBufferCapacity( info.mGrassDispatches, descriptions.size() * sizeof( core::uint4 ) );
        ctx.Upload( info.mGrassCounters, 0, counters.data(), counters.size() );

        for ( core::usize index{}; index < descriptions.size(); ++index ) {
            descriptions[index].mTiles = ctx.GetAddress( info.mGrassTiles ) + index * kGrassTileCapacity * kGrassTileBytes;
            descriptions[index].mCounter = ctx.GetAddress( info.mGrassCounters ) + index * kGrassCounterBytes;
        }

        ctx.EnsureBufferCapacity( info.mGrassDescriptions, descriptions.size() * sizeof( TerrainGrassDescription ) );
        ctx.EnsureBufferCapacity( info.mGrassArguments, arguments.size() * sizeof( DrawIndirectCommand ) );
        ctx.EnsureBufferCapacity( info.mGrassBlades, core::usize{ bladeCount } * sizeof( core::float4 ) * 4 );
        ctx.EnsureBufferCapacity( info.mGrassMeshes, glm::max<core::usize>( sizeof( GrassMeshVertex ), meshVertices.size() * sizeof( GrassMeshVertex ) ) );
        ctx.Upload( info.mGrassDescriptions, 0, descriptions.data(), descriptions.size() * sizeof( TerrainGrassDescription ) );
        ctx.Upload( info.mGrassArguments, 0, arguments.data(), arguments.size() * sizeof( DrawIndirectCommand ) );
        if ( !meshVertices.empty() ) {
            ctx.Upload( info.mGrassMeshes, 0, meshVertices.data(), meshVertices.size() * sizeof( GrassMeshVertex ) );
        }
    }

    auto GrassModule::GetDraws() const -> const eastl::vector<GrassDraw> & {
        return mGrassDraws;
    }

    auto GrassModule::RegisterTiles( FrameGraph &graph ) -> void {
        const auto &info{ graph.GetData<GrassModuleInfo>() };
        const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
        const auto camera{ graph.GetData<CameraModuleInfo>().mCameraData };

        graph.AddTask( FGTask::Compute( "Grass_Tiles" )
            .Reads( info.mGrassDescriptions )
            .Reads( terrain.mLodRecords )
            .Reads( terrain.mNodeBounds )
            .Reads( terrain.mGrids )
            .Reads( terrain.mPatches )
            .Reads( terrain.mLodCounters )
            .Reads( camera )
            .Writes( info.mGrassTiles )
            .Writes( info.mGrassCounters )
            .RunsWhen( [this] { return HasGrass(); } )
            .Executes( [this, camera]( ComputeContext &ctx, core::Blackboard &b ) {
                const auto &info{ b.Get<GrassModuleInfo>() };
                const auto &terrain{ b.Get<TerrainModuleInfo>() };

                struct Parameters {
                    SPointer mDescriptions{};
                    SPointer mRecords{};
                    SPointer mBounds{};
                    SPointer mGrids{};
                    SPointer mPatches{};
                    SPointer mLodCounters{};
                    SPointer mCamera{};
                    core::u32 mDescription{};
                } parameters{
                    .mDescriptions = ctx.GetAddress( info.mGrassDescriptions ),
                    .mRecords = ctx.GetAddress( terrain.mLodRecords ),
                    .mBounds = ctx.GetAddress( terrain.mNodeBounds ),
                    .mGrids = ctx.GetAddress( terrain.mGrids ),
                    .mPatches = ctx.GetAddress( terrain.mPatches ),
                    .mLodCounters = ctx.GetAddress( terrain.mLodCounters ),
                    .mCamera = ctx.GetAddress( camera ),
                };

                ctx.Bind( info.mGrassTilesPipeline );

                for ( core::u32 index{}; index < mGrassDraws.size(); ++index ) {
                    parameters.mDescription = index;
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( ( mGrassDraws[index].mPatchCapacity + kTilesGroupSize - 1 ) / kTilesGroupSize, 1, 1 );
                }
            } ) );

        graph.AddTask( FGTask::Compute( "Grass_Arguments" )
            .Reads( info.mGrassDescriptions )
            .Writes( info.mGrassCounters )
            .Writes( info.mGrassDispatches )
            .RunsWhen( [this] { return HasGrass(); } )
            .Executes( [this]( ComputeContext &ctx, core::Blackboard &b ) {
                if ( mGrassDraws.empty() ) {
                    return;
                }

                const auto &info{ b.Get<GrassModuleInfo>() };

                struct Parameters {
                    SPointer mDescriptions{};
                    SPointer mArguments{};
                    core::u32 mCount{};
                } parameters{
                    .mDescriptions = ctx.GetAddress( info.mGrassDescriptions ),
                    .mArguments = ctx.GetAddress( info.mGrassDispatches ),
                    .mCount = static_cast<core::u32>( mGrassDraws.size() ),
                };

                ctx.Bind( info.mGrassArgumentsPipeline );
                ctx.SetParameters( parameters );
                ctx.Dispatch( ( parameters.mCount + kArgumentsGroupSize - 1 ) / kArgumentsGroupSize, 1, 1 );
            } ) );
    }

    auto GrassModule::RegisterGrassPreparation( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<GrassModuleInfo>() };

        // Grass reads the terrain's grid, surfaces and paint weights; it names them here so
        // every grass task declares them like its own resources.
        const auto &terrain{ graph.GetData<TerrainModuleInfo>() };
        info.mTerrainGrids = terrain.mGrids;
        info.mTerrainHeights = terrain.mHeights;
        info.mTerrainHoles = terrain.mHoles;
        info.mTerrainSurfaces = terrain.mSurfaces;
        info.mTerrainPaintWeights = terrain.mPaintWeights;
        info.mGrassDescriptions = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Descriptions" )
            .SetSizeBytes( sizeof( TerrainGrassDescription ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        info.mGrassTiles = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Tiles" )
            .SetSizeBytes( kGrassTileBytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        info.mGrassCounters = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Counters" )
            .SetSizeBytes( kGrassCounterBytes )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        info.mGrassDispatches = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Dispatches" )
            .SetSizeBytes( sizeof( core::uint4 ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::IndirectDraw ) );
        info.mGrassBlades = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Blades" )
            .SetSizeBytes( 64 )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        info.mGrassArguments = graph.Create( FGBufferDescription{}
            .SetName( "Grass_Arguments" )
            .SetSizeBytes( 32 )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest | rhi::BufferUsageFlagsBits::IndirectDraw ) );
        info.mGrassMeshes = graph.Create( FGBufferDescription{}
            .SetName( "Grass_CustomMeshes" )
            .SetSizeBytes( sizeof( GrassMeshVertex ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopyDest ) );
        const auto [viewportWidth, viewportHeight]{ rhi::InferDimensions( mResolution ) };
        const auto hiZWidth{ ( static_cast<core::u32>( viewportWidth ) + 1 ) / 2 };
        const auto hiZHeight{ ( static_cast<core::u32>( viewportHeight ) + 1 ) / 2 };
        core::u32 hiZLevels{};
        core::usize hiZTexels{};
        for ( core::u32 width{ hiZWidth }, height{ hiZHeight };; ) {
            hiZTexels += core::usize{ width } * height;
            ++hiZLevels;
            if ( width == 1 && height == 1 ) {
                break;
            }
            width = glm::max( ( width + 1 ) / 2, 1u );
            height = glm::max( ( height + 1 ) / 2, 1u );
        }
        info.mGrassHiZ = graph.Create( FGBufferDescription{}
            .SetName( "Grass_HiZ" )
            .SetSizeBytes( hiZTexels * sizeof( float ) )
            .SetHeapType( rhi::HeapType::eDeviceLocal )
            .SetUsage( rhi::BufferUsageFlagsBits::Structured ) );
        info.mGrassDepthPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_DepthPyramid" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GrassDepth_Comp.slang", FGStageType::eCompute ) );
        info.mGrassTilesPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_TilesPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GrassTiles_Comp.slang", FGStageType::eCompute ) );
        info.mGrassArgumentsPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_ArgumentsPipeline" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GrassArguments_Comp.slang", FGStageType::eCompute ) );
        info.mGrassGeneratePipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_Generate" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GrassGenerate_Comp.slang", FGStageType::eCompute ) );
        info.mGrassRenderPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_Blades" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleStrip )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "Grass_Vert.slang", FGStageType::eVertex )
            .PushShader( "Grass_Frag.slang", FGStageType::ePixel ) );
        info.mGrassMeshPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_CustomMesh" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .SetBlendEnable( false )
            .AddColorFormat( rhi::Format::eRGBA16_FLOAT )
            .PushShader( "Grass_Vert.slang", FGStageType::eVertex )
            .PushShader( "Grass_Frag.slang", FGStageType::ePixel ) );

        {
            const auto &data{ graph.GetData<GrassModuleInfo>() };

            auto task{ FGTask::Transfer( "Grass_Upload" ) };

            task.CopySource( graph.GetData<GeometrySceneInfo>().mWindFieldBuffer );
            // Terrain upload/filtering must finish before recording its surface address.
            task.CopySource( data.mTerrainSurfaces )
                .CopySource( data.mTerrainGrids );

            for ( const auto buffer: { data.mGrassDescriptions, data.mGrassTiles, data.mGrassCounters, data.mGrassDispatches, data.mGrassArguments, data.mGrassBlades, data.mGrassMeshes } ) {
                task.CopyDestination( buffer );
            }

            graph.AddTask( task.Executes( [this]( TransferContext &ctx, core::Blackboard &b ) {
                UploadGrass( ctx, b );
            } ) );
        }

        // One reduction per graph pass makes every read-after-write explicit.
        // Current-frame opaque depth avoids stale occluders when the camera moves.
        core::u32 previousWidth{ static_cast<core::u32>( viewportWidth ) };
        core::u32 previousHeight{ static_cast<core::u32>( viewportHeight ) };
        core::u32 previousOffset{};
        core::u32 outputOffset{};
        for ( core::u32 level{}; level < hiZLevels; ++level ) {
            const core::u32 width{ glm::max( ( previousWidth + 1 ) / 2, 1u ) };
            const core::u32 height{ glm::max( ( previousHeight + 1 ) / 2, 1u ) };
            graph.AddTask( FGTask::Compute( string::Format( "Grass_HiZ_{}", level ) )
                .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .Writes( graph.GetData<GrassModuleInfo>().mGrassHiZ )
                // UploadGrass publishes the CPU draw list as well as these
                // descriptions; force it before a pyramid pass can early-out.
                .Reads( graph.GetData<GrassModuleInfo>().mGrassDescriptions )
                .RunsWhen( [this] { return HasGrass(); } )
                .Executes( [this, level, width, height, previousWidth, previousHeight, previousOffset, outputOffset]( ComputeContext &ctx, core::Blackboard &b ) {
                    if ( mGrassDraws.empty() ) {
                        return;
                    }
                    const auto &data{ b.Get<GrassModuleInfo>() };
                    struct Parameters {
                        core::u32 mDepth{};
                        core::u32 mOutput{};
                        core::u32 mWidth{};
                        core::u32 mHeight{};
                        core::u32 mSourceWidth{};
                        core::u32 mSourceHeight{};
                        core::u32 mSourceOffset{};
                        core::u32 mOutputOffset{};
                        core::u32 mFirstLevel{};
                    } parameters{
                        .mDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                        .mOutput = ctx.GetUAV( data.mGrassHiZ ),
                        .mWidth = width,
                        .mHeight = height,
                        .mSourceWidth = previousWidth,
                        .mSourceHeight = previousHeight,
                        .mSourceOffset = previousOffset,
                        .mOutputOffset = outputOffset,
                        .mFirstLevel = level == 0 ? 1u : 0u,
                    };
                    ctx.Bind( data.mGrassDepthPipeline );
                    ctx.SetParameters( parameters );
                    ctx.Dispatch( ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
                } ) );
            previousWidth = width;
            previousHeight = height;
            previousOffset = outputOffset;
            outputOffset += width * height;
        }

        RegisterTiles( graph );

        const auto grassTask{ [&graph]( eastl::string_view name ) {
            const auto &data{ graph.GetData<GrassModuleInfo>() };
            auto task{ FGTask::Compute( name ) };

            task.Reads( graph.GetData<GeometrySceneInfo>().mWindFieldBuffer );

            for ( const auto buffer: { data.mGrassDescriptions, data.mGrassTiles, data.mGrassCounters, data.mTerrainGrids, data.mTerrainHeights, data.mTerrainHoles, data.mTerrainSurfaces, data.mTerrainPaintWeights, data.mGrassHiZ,
                      graph.GetData<CameraModuleInfo>().mCameraData } ) {
                task.Reads( buffer );
            }

            task.IndirectArguments( data.mGrassDispatches )
                .Writes( data.mGrassArguments )
                .Writes( data.mGrassBlades );

            return task;
        } };
        const auto dispatch{ [this, viewportWidth, viewportHeight, hiZLevels]( ComputeContext &ctx, core::Blackboard &b, bool finalize ) {

            if ( mGrassDraws.empty() ) {
                return;
            }

            const auto &data{ b.Get<GrassModuleInfo>() };
            TerrainGrassParameters parameters{};
            parameters.mDescriptions = ctx.GetAddress( data.mGrassDescriptions );
            parameters.mGrids = ctx.GetAddress( data.mTerrainGrids );
            parameters.mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );
            parameters.mBlades = ctx.GetAddress( data.mGrassBlades );
            parameters.mHiZ = ctx.GetAddress( data.mGrassHiZ );
            parameters.mArguments = ctx.GetUAV( data.mGrassArguments );
            parameters.mFinalize = finalize ? 1u : 0u;
            parameters.mHiZWidth = static_cast<core::u32>( viewportWidth );
            parameters.mHiZHeight = static_cast<core::u32>( viewportHeight );
            parameters.mHiZLevels = hiZLevels;
            ctx.Bind( data.mGrassGeneratePipeline );

            for ( core::u32 index{}; index < mGrassDraws.size(); ++index ) {
                parameters.mTerrain = index;
                ctx.SetParameters( parameters );

                if ( finalize ) {
                    ctx.Dispatch( 1, 1, 1 );
                }
                else {
                    ctx.DispatchIndirect( data.mGrassDispatches, index * sizeof( core::uint4 ) );
                }
            }

        } };
        graph.AddTask( grassTask( "Grass_Generate" )
            .RunsWhen( [this] { return HasGrass(); } )
            .Executes( [dispatch]( ComputeContext &ctx, core::Blackboard &b ) {
                dispatch( ctx, b, false );
            } ) );

        // A separate dispatch provides a graph-managed UAV barrier before clamping counters.
        graph.AddTask( grassTask( "Grass_Finalize" )
            .RunsWhen( [this] { return HasGrass(); } )
            .Executes( [dispatch]( ComputeContext &ctx, core::Blackboard &b ) {
                dispatch( ctx, b, true );
            } ) );

        // Keep the opaque receiver depth intact. Grass writes a second depth
        // image plus a coverage mask, so contact rays can identify real blades.
        // Both are rebuilt every frame (copied / cleared) before the contact rays
        // read them, so they alias other per-frame memory.
        info.mGrassContactDepth = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Grass_ContactDepth" )
            .SetWidth( viewportWidth )
            .SetHeight( viewportHeight )
            .SetFormat( rhi::Format::eD32 )
            .SetUsage( rhi::TextureUsageFlagsBits::DepthTarget | rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::CopyDest ) );
        info.mGrassContactMask = graph.CreateTransient( FGTextureDescription{}
            .SetName( "Grass_ContactCoverage" )
            .SetWidth( viewportWidth )
            .SetHeight( viewportHeight )
            .SetFormat( rhi::Format::eR8_UNORM )
            .SetUsage( rhi::TextureUsageFlagsBits::RenderTarget | rhi::TextureUsageFlagsBits::ShaderResource ) );
        const auto depthPipeline{ [&]( const char *name, rhi::PrimitiveTopology topology ) {
            return graph.Create( FGPipelineDescription{}
                .SetName( name )
                .SetPipelineType( rhi::PipelineType::eGraphics )
                .SetTopology( topology )
                .SetCullMode( rhi::CullMode::eNone )
                .SetDepthTest( true )
                .SetDepthWrite( true )
                .SetDepthFormat( rhi::Format::eD32 )
                .AddColorFormat( rhi::Format::eR8_UNORM )
                .PushShader( "Grass_Vert.slang", FGStageType::eVertex )
                .PushShader( "GrassDepth_Frag.slang", FGStageType::ePixel ) );
        } };
        info.mGrassContactDepthPipeline = depthPipeline( "Grass_ContactBlades", rhi::PrimitiveTopology::eTriangleStrip );
        info.mGrassContactMeshDepthPipeline = depthPipeline( "Grass_ContactMeshes", rhi::PrimitiveTopology::eTriangleList );
        graph.AddTask( FGTask::Transfer( "Grass_CopyReceiverDepth" )
            .CopySource( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
            .CopyDestination( graph.GetData<GrassModuleInfo>().mGrassContactDepth )
            .RunsWhen( [this] { return HasGrass() && HasShadowLight( mScene, LightType::eDirectional ); } )
            .Executes( [viewportWidth, viewportHeight]( TransferContext &ctx, core::Blackboard &b ) {
                const rhi::TextureSlice slice{
                    .mWidth = core::as<core::u32>( viewportWidth ),
                    .mHeight = core::as<core::u32>( viewportHeight ),
                };
                ctx.CopyTexture( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, slice, b.Get<GrassModuleInfo>().mGrassContactDepth, slice );
            } ) );
        {
            auto task{ FGTask::Raster( "Grass_ContactDepth" ) };

            const auto &data{ graph.GetData<GrassModuleInfo>() };

            for ( const auto buffer: { data.mGrassDescriptions, data.mGrassBlades, data.mGrassMeshes, graph.GetData<CameraModuleInfo>().mCameraData } ) {
                task.Reads( FGPipelineStage::eVertexShader, buffer );
            }

            task.Reads( data.mGrassDescriptions )
                .Reads( data.mTerrainSurfaces )
                .IndirectArguments( data.mGrassArguments )
                .DepthAttachment( data.mGrassContactDepth )
                .ColorAttachment( data.mGrassContactMask );

            graph.AddTask( task.RunsWhen( [this] { return HasGrass() && HasShadowLight( mScene, LightType::eDirectional ); } )
                .Executes( [this, viewportWidth, viewportHeight]( RasterContext &ctx, core::Blackboard &b ) {
                const auto &data{ b.Get<GrassModuleInfo>() };
                ctx.BeginRender( RenderBeginDescription{}
                        .SetRenderArea( rhi::Rect{ core::as<core::i32>( viewportWidth ), core::as<core::i32>( viewportHeight ) } )
                        .AddRenderTarget( data.mGrassContactMask, rhi::Color{}, rhi::LoadOp::eClear )
                        .AddDepthTarget( data.mGrassContactDepth, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                    rhi::Viewport( core::as<float>( viewportWidth ), core::as<float>( viewportHeight ) ) ) );
                TerrainGrassParameters parameters{
                    .mDescriptions = ctx.GetAddress( data.mGrassDescriptions ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                    .mBlades = ctx.GetAddress( data.mGrassBlades ),
                    .mMeshes = ctx.GetAddress( data.mGrassMeshes ),
                };
                for ( core::u32 index{}; index < mGrassDraws.size(); ++index ) {
                    if ( !mGrassDraws[index].mCastShadows || !mGrassDraws[index].mContactShadows ) {
                        continue;
                    }
                    parameters.mTerrain = index;
                    ctx.Bind( mGrassDraws[index].mCustomMesh ? data.mGrassContactMeshDepthPipeline : data.mGrassContactDepthPipeline );
                    for ( core::u32 lod{}; lod < kGrassLodCount; ++lod ) {
                        parameters.mLod = lod;
                        ctx.SetParameters( parameters );
                        ctx.DrawIndirect( DrawIndirectState{}
                                .SetBuffer( data.mGrassArguments )
                                .SetFirstDraw( index * kGrassLodCount + lod )
                                .SetDrawCount( 1 ) );
                    }
                }
                ctx.EndRender();
            } ) );
        }
        auto &shadows{ graph.GetOrCreate<ShadowMapInfo>() };
        for ( core::u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
            // R/A retain full precision depth for opaque/grass receiver matching;
            // G/B carry their separate contact visibilities. No shadow ABI change.
            shadows.mGrassReceiverData[light] = graph.Create( FGTextureDescription{}
                .SetName( string::Format( "Grass_ReceiverData_{}", light ) )
                .SetWidth( viewportWidth )
                .SetHeight( viewportHeight )
                .SetFormat( rhi::Format::eRGBA32_FLOAT )
                .SetUsage( rhi::TextureUsageFlagsBits::ShaderResource | rhi::TextureUsageFlagsBits::UnorderedAccess ) );
        }
    }

    auto GrassModule::RegisterGrassShadows( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<GrassModuleInfo>() };
        auto &shadows{ graph.GetOrCreate<ShadowMapInfo>() };
        info.mGrassShadowPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_CanopyShadow" )
            .SetPipelineType( rhi::PipelineType::eGraphics )
            .SetTopology( rhi::PrimitiveTopology::eTriangleList )
            .SetCullMode( rhi::CullMode::eNone )
            .SetDepthTest( true )
            .SetDepthWrite( true )
            .SetDepthFormat( rhi::Format::eD32 )
            .PushShader( "GrassShadow_Vert.slang", FGStageType::eVertex )
            .PushShader( "GrassShadow_Frag.slang", FGStageType::ePixel ) );
        {
            const auto &data{ graph.GetData<GrassModuleInfo>() };
            const auto &shadow{ graph.GetData<ShadowMapInfo>() };

            auto task{ FGTask::Raster( "Grass_CanopyShadows" ) };

            for ( const auto buffer: { data.mGrassDescriptions, data.mTerrainGrids, data.mTerrainHeights, shadow.mRecordsBuffer, graph.GetData<CameraModuleInfo>().mCameraData } ) {
                task.Reads( FGPipelineStage::eVertexShader, buffer );
            }

            for ( const auto buffer: { data.mGrassDescriptions, data.mGrassCounters, data.mTerrainSurfaces, data.mTerrainPaintWeights, shadow.mRecordsBuffer, graph.GetData<CameraModuleInfo>().mCameraData } ) {
                task.Reads( buffer );
            }

            for ( const auto &light: shadow.mDirectional ) {
                for ( core::u32 face{}; face < shadow.mDirectionalCascadeCount; ++face ) {
                    task.DepthAttachment( light[face] );
                }
            }

            graph.AddTask( task.RunsWhen( [this] { return HasGrass() && HasShadowLight( mScene, LightType::eDirectional ); } )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mGrassDraws.empty() ) {
                    return;
                }
                const auto &data{ b.Get<GrassModuleInfo>() };
                const auto &shadow{ b.Get<ShadowMapInfo>() };
                struct Parameters {
                    SPointer mDescriptions{};
                    SPointer mGrids{};
                    SPointer mRecords{};
                    SPointer mCamera{};
                    core::u32 mDescription{};
                    core::u32 mRecord{};
                    core::u32 mFace{};
                    core::u32 mPadding{};
                    core::float3 mToLight{};
                    core::u32 mPadding1{};
                } parameters{
                    .mDescriptions = ctx.GetAddress( data.mGrassDescriptions ),
                    .mGrids = ctx.GetAddress( data.mTerrainGrids ),
                    .mRecords = ctx.GetAddress( shadow.mRecordsBuffer ),
                    .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                };
                for ( core::u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
                    const auto record{ shadow.mDirectionalRecords[light] };
                    if ( record >= shadow.mRecordCount ) {
                        continue;
                    }
                    parameters.mRecord = record;
                    parameters.mToLight = shadow.mDirectionalToLight[light];
                    const auto size{ shadow.mDirectionalSize };
                    for ( core::u32 face{}; face < shadow.mDirectionalCascadeCount; ++face ) {
                        // A reused cascade already holds last frame's grass. Drawing
                        // into it again would accumulate every past wind pose.
                        if ( ( shadow.mDirectionalRefreshMasks[light] & ( 1u << face ) ) == 0 ) {
                            continue;
                        }

                        parameters.mFace = face;
                        ctx.BeginRender( RenderBeginDescription{}
                                .SetRenderArea( rhi::Rect{ core::as<core::i32>( size ), core::as<core::i32>( size ) } )
                                .AddDepthTarget( shadow.mDirectional[light][face], rhi::LoadOp::eLoad ) );
                        ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect(
                            rhi::Viewport( core::as<float>( size ), core::as<float>( size ) ) ) );
                        ctx.Bind( data.mGrassShadowPipeline );
                        for ( core::u32 index{}; index < mGrassDraws.size(); ++index ) {
                            if ( !mGrassDraws[index].mCastShadows ) {
                                continue;
                            }
                            parameters.mDescription = index;
                            ctx.SetParameters( parameters );
                            ctx.Draw( mGrassDraws[index].mProxyVertices );
                        }
                        ctx.EndRender();
                    }
                }
            } ) );
        }

        info.mGrassContactPipeline = graph.Create( FGPipelineDescription{}
            .SetName( "Grass_ContactShadows" )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( "GrassContact_Comp.slang", FGStageType::eCompute ) );
        for ( core::u32 light{}; light < kMaxShadowLightsPerType; ++light ) {
            // Receiver data has its own dependencies; the bounded mMaps arena
            // continues to contain depth maps only.
            {
                const auto &data{ graph.GetData<GrassModuleInfo>() };

                graph.AddTask( FGTask::Compute( string::Format( "Grass_ContactShadows_{}", light ) )
                    .Reads( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                    .Reads( data.mGrassContactDepth )
                    .Reads( data.mGrassContactMask )
                    .Reads( data.mGrassDescriptions )
                    .Reads( graph.GetData<ShadowMapInfo>().mRecordsBuffer )
                    .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                    .Writes( graph.GetData<ShadowMapInfo>().mGrassReceiverData[light] )
                    .RunsWhen( [this, light] { return HasShadowLight( mScene, LightType::eDirectional, light ); } )
                    .Executes( [this, light]( ComputeContext &ctx, core::Blackboard &b ) {
                        const auto &data{ b.Get<GrassModuleInfo>() };
                        const auto &shadow{ b.Get<ShadowMapInfo>() };
                        if ( shadow.mDirectionalRecords[light] >= shadow.mRecordCount ) {
                            return;
                        }
                        const bool active{ eastl::any_of( mGrassDraws.begin(), mGrassDraws.end(), []( const GrassDraw &draw ) {
                            return draw.mCastShadows && draw.mContactShadows;
                        } ) };
                        struct Parameters {
                            SPointer mCamera{};
                            core::u32 mSceneDepth{};
                            core::u32 mGrassDepth{};
                            core::u32 mCoverage{};
                            core::u32 mOutput{};
                            core::u32 mActive{};
                            core::float3 mToLight{};
                        } parameters{
                            .mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData ),
                            .mSceneDepth = ctx.GetSRV( b.Get<PrepassModuleInfo>().mPrepassDepthTarget ),
                            .mGrassDepth = ctx.GetSRV( data.mGrassContactDepth ),
                            .mCoverage = ctx.GetSRV( data.mGrassContactMask ),
                            .mOutput = ctx.GetUAV( shadow.mGrassReceiverData[light] ),
                            .mActive = active ? 1u : 0u,
                            .mToLight = shadow.mDirectionalToLight[light],
                        };
                        const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                        ctx.Bind( data.mGrassContactPipeline );
                        ctx.SetParameters( parameters );
                        ctx.Dispatch( ( core::as<core::u32>( width ) + 7 ) / 8, ( core::as<core::u32>( height ) + 7 ) / 8, 1 );
                    } ) );
            }
        }
    }


    auto GrassModule::RegisterGrass( FrameGraph &graph ) -> void {
        {
            const auto &data{ graph.GetData<GrassModuleInfo>() };

            auto task{ FGTask::Raster( "Grass_Render" ) };

            for ( const auto buffer: { data.mGrassDescriptions, data.mGrassBlades, data.mGrassMeshes, graph.GetData<CameraModuleInfo>().mCameraData } ) {
                task.Reads( FGPipelineStage::eVertexShader, buffer );
            }

            task.Reads( data.mGrassDescriptions )
                .Reads( data.mTerrainSurfaces )
                .IndirectArguments( data.mGrassArguments )
                .Reads( graph.GetData<CameraModuleInfo>().mCameraData )
                .Reads( graph.GetData<PrepassModuleInfo>().mLightsBuffer );
            const auto &lighting{ graph.GetData<GeomShadingModuleInfo>() };
            task.Reads( lighting.mIrradianceCubeRT );
            const auto &shadows{ graph.GetData<ShadowMapInfo>() };
            task.Reads( shadows.mRecordsBuffer );

            for ( const auto map: shadows.mMaps ) {
                task.Reads( map );
            }

            for ( const auto receiver: shadows.mGrassReceiverData ) {
                if ( receiver.mHandle ) {
                    task.Reads( receiver );
                }
            }

            if ( const auto *clouds{ graph.TryGetData<CloudsModuleInfo>() } ) {
                DeclareCloudShadowReads( task, *clouds );
            }

            task.DepthAttachment( graph.GetData<PrepassModuleInfo>().mPrepassDepthTarget )
                .ColorAttachment( lighting.mColorImage );

            graph.AddTask( task.RunsWhen( [this] { return HasGrass(); } )
                .Executes( [this]( RasterContext &ctx, core::Blackboard &b ) {
                if ( mGrassDraws.empty() ) {
                    return;
                }
                const auto &data{ b.Get<GrassModuleInfo>() };
                const auto [width, height]{ rhi::InferDimensions( mResolution ) };
                ctx.BeginRender( RenderBeginDescription{}
                    .SetRenderArea( rhi::Rect{ core::as<core::i32>( width ), core::as<core::i32>( height ) } )
                    .AddRenderTarget( b.Get<GeomShadingModuleInfo>().mColorImage, rhi::Color{}, rhi::LoadOp::eLoad )
                    .AddDepthTarget( b.Get<PrepassModuleInfo>().mPrepassDepthTarget, rhi::LoadOp::eLoad ) );
                ctx.SetViewport( rhi::ViewportState{}.AddViewportAndScissorRect( rhi::Viewport( core::as<float>( width ), core::as<float>( height ) ) ) );
                TerrainGrassParameters parameters{};
                parameters.mDescriptions = ctx.GetAddress( data.mGrassDescriptions );
                parameters.mCamera = ctx.GetAddress( b.Get<CameraModuleInfo>().mCameraData );
                parameters.mBlades = ctx.GetAddress( data.mGrassBlades );
                parameters.mMeshes = ctx.GetAddress( data.mGrassMeshes );
                for ( core::u32 index{}; index < mGrassDraws.size(); ++index ) {
                    parameters.mTerrain = index;
                    ctx.Bind( mGrassDraws[index].mCustomMesh ? data.mGrassMeshPipeline : data.mGrassRenderPipeline );
                    for ( core::u32 lod{}; lod < kGrassLodCount; ++lod ) {
                        parameters.mLod = lod;
                        ctx.SetParameters( parameters );
                        ctx.DrawIndirect( DrawIndirectState{}.SetBuffer( data.mGrassArguments ).SetFirstDraw( index * kGrassLodCount + lod ).SetDrawCount( 1 ) );
                    }
                }
                ctx.EndRender();
            } ) );
        }
    }
}// namespace mikoto::renderer
