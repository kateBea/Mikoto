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
#include <EASTL/sort.h>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <FrameGraph/CommandContext.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Atmosphere/AirModule.hh>
#include <Graphics/Modules/Geometry/GeometryModule.hh>
#include <Graphics/Modules/Geometry/HairWorld.hh>
#include <Graphics/Modules/Geometry/VirtualGeometryWorld.hh>
#include <Graphics/Modules/Landscape/GrassModule.hh>
#include <Graphics/Modules/Landscape/TerrainMaps.hh>
#include <Graphics/Modules/Landscape/TerrainModule.hh>
#include <Graphics/Modules/Landscape/WaterSimulationModule.hh>
#include <Graphics/Modules/RayTracing/RayTracing.hh>
#include <Graphics/Modules/RayTracing/RayTracingModule.hh>
#include <Graphics/Modules/Surfaces/GeometryShadingModule.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Scene/Camera.hh>
#include <Scene/Components/DecalComponent.hh>
#include <Scene/Components/ScreenContent.hh>
#include <Scene/Wind.hh>
#include <Scene/World.hh>

// The shapes rays are traced against: static meshes from the raster arena, shapes deformed on the graphics
// card, those packed here, and their opacity micromaps. A shape says whether its acceleration structure
// can follow its vertices ( AccelStructureUpdate ).

// The meshes of a world as rays see them. They are kept from frame to frame, because describing every actor again takes
// far longer than finding out which ones changed:
//
//   FindChangedMeshes     actors that said so, those of the last frame once more, and those that never say it
//   FollowMesh            which actors rays meet at all, and with what material
//   PackMeshMaterials     one record per material, all again when one of them changes
//   DescribeMesh          an actor's shape, place and material
//   SumUpMeshes           what tells whether the packed scene is still the same

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;
    using namespace scene;

    // =================================================
    // Shapes
    // =================================================

    // https://github.com/nvpro-samples/vk_lod_clusters
    // https://zeux.io/2026/09/30/billions-of-triangles-redux/

    using CachedMeshGeometry = WorldRayTracingData::CachedMeshGeometry;

    // Repeat + bilinear sampling matches the material sampler's level-zero height.
    // Displacement changes traversal geometry, not just the shading normal.
    // https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-18-using-vertex-texture-displacement
    static auto SampleDisplacementHeight( const asset::Image &image, float2 uv ) -> f32 {
        const auto size{ glm::ivec2{ image.mWidth, image.mHeight } };
        const auto pixel{ uv * float2{ size } - 0.5f };
        const auto origin{ glm::ivec2{ glm::floor( pixel ) } };
        const auto blend{ glm::fract( pixel ) };
        const auto sample{ [&]( i32 x, i32 y ) {
            const auto wrappedX{ ( x % size.x + size.x ) % size.x };
            const auto wrappedY{ ( y % size.y + size.y ) % size.y };
            const auto offset{ ( as<usize>( wrappedY ) * image.mWidth + wrappedX ) * image.mChannels };
            if ( image.mFormat == asset::ImageFormat::eRGBA32_FLOAT ) {
                return static_cast<const f32 *>( image.mBufferSpan->GetData() )[offset];
            }
            return static_cast<const ubyte *>( image.mBufferSpan->GetData() )[offset] / 255.0f;
        } };
        return glm::mix( glm::mix( sample( origin.x, origin.y ), sample( origin.x + 1, origin.y ), blend.x ),
            glm::mix( sample( origin.x, origin.y + 1 ), sample( origin.x + 1, origin.y + 1 ), blend.x ), blend.y );
    }

    // Lays one shape's streams out back to back in MeshStream order, each 16-byte aligned:
    //
    //   [ float3 position | float3 normal | float4 colour | float2 UV0 | float2 UV1 ]
    //
    // which is the raster arena's layout, so shaders read both through the same offsets.
    auto BuildShapeStreams( CachedMeshGeometry &shape, eastl::span<const float3> positions,
        eastl::span<const float3> normals, eastl::span<const float4> colors,
        eastl::span<const float2> uv0, eastl::span<const float2> uv1 ) -> void {
        const eastl::array<const void *, kRayStreamCount> sources{ positions.data(), normals.data(), colors.data(), uv0.data(), uv1.data() };
        const u32 count{ as<u32>( positions.size() ) };
        usize bytes{};

        for ( u32 stream{}; stream < kRayStreamCount; ++stream ) {
            bytes = ( bytes + 15 ) & ~usize{ 15 };
            shape.mStreams[stream] = as<u32>( bytes );
            bytes += usize{ count } * kRayStreamStrides[stream];
        }

        shape.mAttributes.resize( bytes );

        for ( u32 stream{}; stream < kRayStreamCount; ++stream ) {
            std::memcpy( shape.mAttributes.data() + shape.mStreams[stream], sources[stream], usize{ count } * kRayStreamStrides[stream] );
        }

        shape.mVertexCount = count;
        shape.mMinimum = float3{ std::numeric_limits<f32>::max() };
        shape.mMaximum = float3{ std::numeric_limits<f32>::lowest() };

        for ( const auto &position: positions ) {
            shape.mMinimum = glm::min( shape.mMinimum, position );
            shape.mMaximum = glm::max( shape.mMaximum, position );
        }
    }

    // Matches base/Foliage_Helpers.slang, in world space: the stored vertices are the pose of this frame.
    MKT_NODISCARD static auto DeformFoliagePosition( const float3 &position, const MeshInstance &mesh ) -> float3 {
        if ( mesh.mFoliageMotion.x <= 0.0f ) {
            return position;
        }

        constexpr f32 referenceWindSpeed{ 12.0f };
        // Anchor the plant at its authored local root and keep that base fixed.
        const auto root{ float3{ mesh.mTransform * float4{ 0, mesh.mFoliageShape.x, 0, 1 } } };
        const auto axis{ float3{ mesh.mTransform * float4{ 0, 1, 0, 0 } } };
        const auto scale{ glm::max( glm::length( axis ), 1e-6f ) };
        const auto up{ axis / scale };
        const auto delta{ position - root };
        const auto elevation{ glm::dot( delta, up ) };
        if ( elevation <= 0.0f ) {
            return position;
        }

        const auto velocity{ float3{ mesh.mFoliageWind } };
        // Only wind perpendicular to the trunk bends the surface.
        const auto wind{ velocity - up * glm::dot( velocity, up ) };
        const auto speed{ glm::length( wind ) };
        if ( speed < 1e-5f ) {
            return position;
        }

        const auto direction{ wind / speed };
        const auto side{ glm::cross( up, direction ) };
        const auto height{ mesh.mFoliageMotion.x * scale };
        const auto weight{ glm::clamp( elevation / height, 0.0f, 1.0f ) };
        const auto strength{ glm::clamp( speed / referenceWindSpeed, 0.0f, 1.0f ) };
        const auto time{ mesh.mFoliageWind.w * mesh.mFoliageShape.y };
        const auto phase{ glm::dot( root, float3{ .173f, .137f, .291f } ) };
        // Slow trunk sway carries the branches; radial phase and faster waves
        // add branch motion and leaf flutter without moving the root.
        const auto mainWave{ 1.0f + .2f * std::sin( time * .73f + phase ) + .1f * std::sin( time * 1.31f + phase * 1.7f ) };
        const auto bend{ height * mesh.mFoliageMotion.y * weight * weight * strength };
        const auto radial{ delta - up * elevation };
        const auto branchWeight{ weight * weight * glm::clamp( glm::length( radial ) / glm::max( height * .2f, .05f ), 0.0f, 1.0f ) };
        const auto branchPhase{ glm::dot( radial, direction * .7f + side * .5f ) + phase };
        const auto branch{ std::sin( time * 2.17f + branchPhase ) * mesh.mFoliageMotion.z * scale * branchWeight * strength };
        const auto flutter{ ( std::sin( time * 7.3f + branchPhase * 2.1f ) + .35f * std::sin( time * 11.7f + branchPhase * 3.7f ) ) *
                            mesh.mFoliageMotion.w * scale * weight * strength };
        return position + direction * ( bend * mainWave + branch ) +
               side * ( bend * .15f * std::sin( time * .91f + phase ) + flutter ) -
               up * ( bend * bend / glm::max( 2.0f * elevation, .01f ) );
    }

    MKT_NODISCARD static auto DeformFoliageNormal( const float3 &rest, const float3 &deformed,
        const float3 &normal, const MeshInstance &mesh ) -> float3 {
        constexpr f32 normalSampleDistance{ .01f };
        const auto reference{ std::abs( normal.y ) < .9f ? float3{ 0, 1, 0 } : float3{ 1, 0, 0 } };
        const auto tangent{ glm::normalize( glm::cross( reference, normal ) ) };
        const auto bitangent{ glm::cross( normal, tangent ) };
        const auto a{ DeformFoliagePosition( rest + tangent * normalSampleDistance, mesh ) - deformed };
        const auto b{ DeformFoliagePosition( rest + bitangent * normalSampleDistance, mesh ) - deformed };
        const auto result{ glm::cross( a, b ) };
        return glm::dot( result, result ) > 1e-12f ? glm::normalize( result ) : normal;
    }

    auto RayTracingModule::PackSceneMeshes( GeometryData &next, const eastl::span<const MeshInstance *const> instances,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        ankerl::unordered_dense::map<const material::SurfaceMaterial *, u32> materialSlots{};

        // Shapes placed this frame, by revision. Every instance of a shape shares its
        // range and its BLAS; only the instance record differs.
        eastl::hash_map<u64, ShapeRange> placed{};
        eastl::hash_map<u64, CachedMeshGeometry> cache{};
        eastl::hash_map<u64, rhi::OpacityMicromapHandle> micromaps{};

        for ( const auto *mesh: instances ) {
            const auto &instance{ *mesh };
            u32 materialIndex{ as<u32>( materials.size() ) };

            if ( instance.mMeshEmitter ) {
                // Instances may share a surface material while carrying different light radiance.
                materials.push_back( instance.mMaterial );
                next.mMaterialSources.push_back( instance.mMaterialSource );
            }
            else {
                const auto [slot, added]{ materialSlots.try_emplace( instance.mMaterialSource.GetPtr(), materialIndex ) };
                materialIndex = slot->second;

                if ( added ) {
                    materials.push_back( instance.mMaterial );
                    next.mMaterialSources.push_back( instance.mMaterialSource );
                }
            }

            // A GPU-deformed instance owns its region of the deformed buffer: indices, colours and
            // UVs stay in the arena, while RayTracing_Deform rewrites positions and normals.
            if ( const auto *arena{ instance.mGpuDeformed && mGeometry ? mGeometry->FindMeshAllocation( instance.mMesh.GetPtr() ) : nullptr } ) {
                const auto &mesh{ *instance.mMesh };
                const auto center{ mesh.GetSortCenter() };
                const auto extent{ mesh.GetBoundsExtent() };
                const u32 vertices{ mesh.GetVertexCount() };
                const u32 region{ next.mDeformedFloat4s };
                next.mDeformedFloat4s += kRayDeformedBlocks * vertices;

                ShapeRange shape{
                    .mFirstIndex = arena->mFirstIndex,
                    .mIndexCount = arena->mIndexCount / kTriangleIndexCount * kTriangleIndexCount,
                    .mVertexCount = vertices,
                    .mHistoryVertex = region + 2 * vertices,
                    .mFlags = kRayInstanceArenaBit | kRayInstanceDeformedBit,
                    .mSurface = instance.mRasterInstance,
                    .mRevision = instance.mShapeRevision,
                    .mMinimum = center - extent,
                    .mMaximum = center + extent,
                };

                for ( u32 stream{}; stream < kRayStreamCount; ++stream ) {
                    shape.mStreams[stream] = arena->mStreamOffsets[stream];
                }

                // Positions and normals: byte offsets into the deformed buffer instead.
                shape.mStreams[as<usize>( MeshStream::Position )] = region * kRayDeformedStride;
                shape.mStreams[as<usize>( MeshStream::Normal )] = ( region + vertices ) * kRayDeformedStride;

                // Skins, wind and displacement move the vertices a mesh already has: its boxes can follow.
                shape.mShape = kRevisionHashSeed;
                Hash( shape.mShape, instance.mSlot );
                Hash( shape.mShape, vertices );
                shape.mUpdate = rhi::AccelStructureUpdate::eRefit;

                next.mDeformedShapes.push_back( WorldRayTracingData::DeformedShape{
                    .mSlot = instance.mSlot,
                    .mRegion = region,
                    .mVertexCount = vertices,
                    .mMesh = as<u32>( next.mMeshes.size() ),
                    .mRevision = instance.mShapeRevision,
                    .mFoliage = instance.mFoliage,
                } );

                // Emitters weigh rest-pose triangles: close enough for light selection. A micromap
                // lives in barycentric space, so deformation leaves it valid.
                sources.push_back( instance.mMesh.GetPtr() );
                const auto [micromapKey, micromap]{ FindOpacityMicromap( instance, micromaps ) };
                AppendInstance( next, instance.mTransform, materialIndex, instance.mMaterial, shape, instance.mDecalLayers, micromap, micromapKey );
                continue;
            }

            // Its clusters are built elsewhere, and named when the scene is.
            if ( instance.mVirtualMesh != kVirtualNoIndex ) {
                const auto &mesh{ *instance.mMesh };
                const auto center{ mesh.GetSortCenter() };
                const auto extent{ mesh.GetBoundsExtent() };
                const auto &transform{ instance.mTransform };
                const auto scale{ glm::max( glm::length( float3{ transform[0] } ), glm::max( glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) ) ) };

                next.mClusterInstances.push_back( WorldRayTracingData::ClusterInstance{
                    .mMesh = as<u32>( next.mMeshes.size() ),
                    .mVirtualMesh = instance.mVirtualMesh,
                    .mSerial = instance.mVirtualSerial,
                    .mCenter = float3{ transform * float4{ center, 1.0f } },
                    .mRadius = glm::length( extent ) * scale,
                    .mScale = glm::max( scale, std::numeric_limits<f32>::min() ),
                } );
                sources.push_back( nullptr );
                AppendInstance( next, transform, materialIndex, instance.mMaterial, ShapeRange{
                    .mFirstIndex = instance.mVirtualMesh,
                    .mFlags = kRayInstanceClusterBit,
                    .mSurface = instance.mRasterInstance,
                    .mRevision = instance.mShapeRevision,
                    .mMinimum = center - extent,
                    .mMaximum = center + extent,
                }, instance.mDecalLayers );
                next.mMeshes.back().mIsMadeElsewhere = true;

                if ( instance.mShadowOnly ) {
                    next.mMeshes.back().mMask = kRayShadowOnlyMask;
                }

                continue;
            }

            // A static mesh resident in the raster arena is traced in place. Deformed
            // shapes, and meshes the raster scene does not hold, are packed here.
            const auto *allocation{ !instance.mDeformed && mGeometry ? mGeometry->FindMeshAllocation( instance.mMesh.GetPtr() ) : nullptr };
            sources.push_back( allocation ? instance.mMesh.GetPtr() : nullptr );

            const u64 revision{ instance.mShapeRevision };
            auto range{ placed.find( revision ) };

            if ( range == placed.end() ) {
                ShapeRange shape{};

                if ( allocation ) {
                    const auto &mesh{ *instance.mMesh };
                    const auto center{ mesh.GetSortCenter() };
                    const auto extent{ mesh.GetBoundsExtent() };

                    shape = ShapeRange{
                        .mFirstIndex = allocation->mFirstIndex,
                        .mIndexCount = allocation->mIndexCount / kTriangleIndexCount * kTriangleIndexCount,
                        .mVertexCount = mesh.GetVertexCount(),
                        .mFlags = kRayInstanceArenaBit,
                        .mRevision = revision,
                        .mMinimum = center - extent,
                        .mMaximum = center + extent,
                    };

                    for ( u32 stream{}; stream < kRayStreamCount; ++stream ) {
                        shape.mStreams[stream] = allocation->mStreamOffsets[stream];
                    }
                }
                else {
                    auto cached{ cache.find( revision ) };

                    if ( cached == cache.end() ) {
                        auto previous{ mSharedRay->mPackedMeshCache.find( revision ) };
                        auto geometry{ previous != mSharedRay->mPackedMeshCache.end() && !previous->second.mAttributes.empty()
                                           ? eastl::move( previous->second )
                                           : PackShape( instance ) };
                        cached = cache.emplace( revision, eastl::move( geometry ) ).first;
                    }

                    shape = AppendPackedShape( next, cached->second );
                }

                range = placed.emplace( revision, shape ).first;
            }

            const auto [micromapKey, micromap]{ FindOpacityMicromap( instance, micromaps ) };
            AppendInstance( next, instance.mTransform, materialIndex, instance.mMaterial, range->second, instance.mDecalLayers, micromap, micromapKey );
            next.mInstances.back().mSurface = instance.mRasterInstance;

            if ( instance.mShadowOnly ) {
                next.mMeshes.back().mMask = kRayShadowOnlyMask;
            }
        }

        // Shapes and micromaps no instance uses any more are dropped with the old caches.
        mSharedRay->mPackedMeshCache = eastl::move( cache );
        mSharedRay->mOpacityMicromaps = eastl::move( micromaps );
        mSharedRay->mOpacityMicromapQueue.Submit();
    }

    auto RayTracingModule::AppendPackedShape( GeometryData &next, const CachedMeshGeometry &shape ) -> ShapeRange {
        // Each shape starts 16-byte aligned, keeping its float4 colour loads aligned.
        const usize base{ ( next.mAttributes.size() + 15 ) & ~usize{ 15 } };
        next.mAttributes.resize( base );
        next.mAttributes.insert( next.mAttributes.end(), shape.mAttributes.begin(), shape.mAttributes.end() );

        ShapeRange range{
            .mFirstIndex = as<u32>( next.mIndices.size() ),
            .mIndexCount = as<u32>( shape.mIndices.size() ),
            .mVertexCount = shape.mVertexCount,
            .mHistoryVertex = next.mPackedVertexCount,
            .mRevision = shape.mHash,
            .mMinimum = shape.mMinimum,
            .mMaximum = shape.mMaximum,
        };

        for ( u32 stream{}; stream < kRayStreamCount; ++stream ) {
            range.mStreams[stream] = as<u32>( base ) + shape.mStreams[stream];
        }

        next.mIndices.insert( next.mIndices.end(), shape.mIndices.begin(), shape.mIndices.end() );
        next.mPackedShapes.push_back( WorldRayTracingData::PackedShape{
            .mPositionOffset = range.mStreams[0],
            .mVertexCount = shape.mVertexCount,
        } );
        next.mPackedVertexCount += shape.mVertexCount;

        return range;
    }

    // Mixes a micromap's key into its shape's BLAS identity ( FNV-1a's prime ).
    static constexpr u64 kRevisionPrime{ 1099511628211ull };

    // An instance's coverage, as IntersectSurface in PathTracing_Surface evaluates it: alpha mask or
    // blend from geometry_opacity, the base colour's alpha and the vertex colour's. A graph that
    // drives opacity, or parallax that moves the UVs, is not baked. The key names the shape and
    // every input, so an edit bakes again.
    auto RayTracingModule::GetOpacityMicromapKey( const MeshInstance &instance ) -> u64 {
        const auto *source{ instance.mMaterialSource.GetPtr() };

        if ( !source || !instance.mMesh || instance.mMeshEmitter ) {
            return 0;
        }

        const auto mode{ source->GetAlphaMode() };

        if ( mode != material::AlphaMode::eMask && mode != material::AlphaMode::eBlend ) {
            return 0;
        }

        if ( const auto *graph{ source->GetGraph() }; graph && graph->IsAuthored() && graph->GetProgram().IsConnected( material::MaterialGraphOutput::eOpacity ) ) {
            return 0;
        }

        if ( source->GetHeightMapping().mMode == material::HeightMappingMode::eParallax && source->IsTextureUsed( material::MapType::eHeight ) ) {
            return 0;
        }

        const auto texture{ source->IsTextureUsed( material::MapType::eBaseColor ) ? source->GetTexture( material::MapType::eBaseColor ) : rhi::TextureHandle{} };
        u64 hash{ instance.mShapeRevision };
        Hash( hash, mode );
        Hash( hash, source->GetAlphaCutoff() );
        Hash( hash, source->GetOpenPbr().mGeometry.mOpacity );
        Hash( hash, source->GetUvSet( material::MapType::eBaseColor ) );
        Hash( hash, source->GetUvTransform() );
        Hash( hash, source->GetTextureTransformRows( material::MapType::eBaseColor ) );
        Hash( hash, texture.GetPtr() );

        return hash ? hash : 1;
    }

    auto RayTracingModule::RequestOpacityMicromap( const MeshInstance &instance, const u64 key ) const -> void {
        const auto &mesh{ *instance.mMesh };
        const auto &source{ *instance.mMaterialSource };
        const bool isTextured{ source.IsTextureUsed( material::MapType::eBaseColor ) };
        const auto path{ isTextured ? source.GetTexturePath( material::MapType::eBaseColor ) : filesystem::Path{} };

        // Only images in files can be read again. One that is still loading asks once more with its own key.
        if ( isTextured && ( path.IsEmpty() || source.GetTexture( material::MapType::eBaseColor ).IsEmpty() ) ) {
            return;
        }

        const auto bytes{ mesh.GetAttributes() };
        const auto &offsets{ mesh.GetOffsets() };
        const auto uvStream{ source.GetUvSet( material::MapType::eBaseColor ) == 0 ? MeshStream::UV0 : MeshStream::UV1 };
        const auto indices{ mesh.GetIndices() };
        const u32 count{ mesh.GetVertexCount() };

        OpacityMicromapRequest request{
            .mKey = key,
            .mImagePath = path,
            .mUvs = eastl::vector<float2>( count ),
            .mColors = eastl::vector<float4>( count ),
            .mIndices = eastl::vector<u32>( indices.begin(), indices.begin() + indices.size() / kTriangleIndexCount * kTriangleIndexCount ),
            .mInputs = {
                .mUvTransform = source.GetUvTransform(),
                .mTextureTransform = source.GetTextureTransformRows( material::MapType::eBaseColor ),
                .mOpacity = source.GetOpenPbr().mGeometry.mOpacity,
                .mCutoff = source.GetAlphaCutoff(),
                .mBlend = source.GetAlphaMode() == material::AlphaMode::eBlend,
            },
        };

        for ( u32 i{}; i < count; ++i ) {
            std::memcpy( &request.mUvs[i], bytes.data() + offsets[as<usize>( uvStream )] + i * sizeof( float2 ), sizeof( float2 ) );
            std::memcpy( &request.mColors[i], bytes.data() + offsets[as<usize>( MeshStream::Color )] + i * sizeof( float4 ), sizeof( float4 ) );
        }

        mSharedRay->mOpacityMicromapQueue.Add( eastl::move( request ) );
    }

    auto RayTracingModule::TakeOpacityMicromaps() const -> void {
        bool isChanged{};

        for ( auto &result: mSharedRay->mOpacityMicromapQueue.TakeResults() ) {
            const auto found{ mSharedRay->mOpacityMicromaps.find( result.mKey ) };

            // Its surface may be gone by now.
            if ( result.mMicromap && found != mSharedRay->mOpacityMicromaps.end() ) {
                found->second = RenderSystem::Get().GetGpuDevice()->CreateOpacityMicromap( *result.mMicromap );
                isChanged = true;
            }
        }

        // Pack again, now with them.
        if ( isChanged ) {
            mSharedRay->mPackedSceneHash = {};
        }
    }

    auto RayTracingModule::FindOpacityMicromap( const MeshInstance &instance, eastl::hash_map<u64, rhi::OpacityMicromapHandle> &used )
        -> eastl::pair<u64, rhi::OpacityMicromapHandle> {
        auto *device{ RenderSystem::Get().GetGpuDevice() };

        if ( !device->IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::OpacityMicromaps ) ||
             !device->IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::OpacityMicromaps ) ) {
            return {};
        }

        const u64 key{ GetOpacityMicromapKey( instance ) };

        if ( !key ) {
            return {};
        }

        if ( const auto found{ used.find( key ) }; found != used.end() ) {
            return { found->second ? key : 0, found->second };
        }

        const auto previous{ mSharedRay->mOpacityMicromaps.find( key ) };
        rhi::OpacityMicromapHandle micromap{};

        // A new surface is traced without one until its bake is done.
        if ( previous != mSharedRay->mOpacityMicromaps.end() ) {
            micromap = previous->second;
        }
        else {
            RequestOpacityMicromap( instance, key );
        }

        used.emplace( key, micromap );

        return { micromap ? key : 0, micromap };
    }

    // What EvaluateSurface calls double-sided, and what a ray can pass through or into: masked and
    // blended surfaces, and the bodies of glass and skin, whose far side a shadow ray may reach.
    static auto IsSolidVolume( const Material &surface ) -> bool {
        return ( surface.mFlags.w & ( material::kOpenPbrFeatureTransmission | material::kOpenPbrFeatureSubsurface ) ) != 0 &&
               ( surface.mFlags.w & material::kOpenPbrFeatureThinWalled ) == 0;
    }

    auto RayTracingModule::AppendInstance( GeometryData &next, const float4x4 &transform, u32 material, const Material &surface,
        const ShapeRange &shape, u32 decalLayers, const rhi::OpacityMicromapHandle &micromap, const u64 micromapKey ) -> void {
        const auto inverse{ glm::inverse( transform ) };
        const bool arena{ ( shape.mFlags & kRayInstanceArenaBit ) != 0 };
        const bool deformed{ ( shape.mFlags & kRayInstanceDeformedBit ) != 0 };

        // The TLAS and the instance record take row-major 3x4 matrices; GLM stores columns.
        WorldRayTracingData::Instance record{
            .mMaterial = material,
            .mTriangleOffset = next.mTriangleCount,
            .mFirstIndex = shape.mFirstIndex,
            .mFlags = shape.mFlags,
            .mStreams = shape.mStreams,
            .mHistoryVertex = shape.mHistoryVertex,
            .mSurface = shape.mSurface,
            .mDecalLayers = decalLayers,
        };

        FGAccelerationGeometry geometry{
            .mSource = deformed ? ( arena ? kRayDeformedSource : kRaySurfaceSource ) : arena ? kRayArenaSource : kRayPackedSource,
            .mFirstIndex = shape.mFirstIndex,
            .mIndexCount = shape.mIndexCount,
            .mVertexOffset = shape.mStreams[0],
            .mVertexCount = shape.mVertexCount,
            .mVertexStride = deformed ? kRayDeformedStride : as<u32>( kPositionStreamStride ),
            .mIsTubes = ( shape.mFlags & kRayInstanceTubeBit ) != 0,
            // The material: shader execution reordering groups threads by it ( TraceSurfaceRay ).
            // Global triangle ids need more than the custom index's 24 bits and come from the
            // instance record ( PathTracing_ClosestHit ).
            .mInstanceID = material,
            .mIsDoubleSided = IsSolidVolume( surface ) || ( surface.mFlags.y & ( kMaterialDoubleSidedBit | kMaterialAreaEmitterBit ) ) != 0,
            .mIsOpaque = !IsSolidVolume( surface ) && surface.mAlphaMode == as<u32>( material::AlphaMode::eOpaque ),
            // A micromap belongs to the shape and its material: their pair is the BLAS's identity.
            .mRevision = micromapKey ? ( shape.mRevision ^ micromapKey ) * kRevisionPrime : shape.mRevision,
            .mShape = shape.mShape,
            .mUpdate = shape.mUpdate,
            .mOpacityMicromap = micromap,
        };

        for ( u32 row{}; row < kInstanceTransformRows; ++row ) {
            record.mObjectToWorld[row] = float4{ transform[0][row], transform[1][row], transform[2][row], transform[3][row] };
            record.mWorldToObject[row] = float4{ inverse[0][row], inverse[1][row], inverse[2][row], inverse[3][row] };

            for ( u32 column{}; column < kInstanceTransformColumns; ++column ) {
                geometry.mTransform[row * kInstanceTransformColumns + column] = transform[column][row];
            }
        }

        // World bounds from the eight transformed corners of the local box.
        for ( u32 corner{}; corner < 8; ++corner ) {
            const float3 local{ corner & 1 ? shape.mMaximum.x : shape.mMinimum.x, corner & 2 ? shape.mMaximum.y : shape.mMinimum.y,
                corner & 4 ? shape.mMaximum.z : shape.mMinimum.z };
            const float3 world{ transform * float4{ local, 1.0f } };
            next.mWorldMinimum = glm::min( next.mWorldMinimum, world );
            next.mWorldMaximum = glm::max( next.mWorldMaximum, world );
        }

        next.mInstances.push_back( record );
        next.mMeshes.push_back( geometry );
        next.mTriangleCount += shape.mIndexCount / kTriangleIndexCount;
    }

    auto RayTracingModule::PackShape( const MeshInstance &instance ) -> CachedMeshGeometry {
        const auto &mesh{ *instance.mMesh };
        const auto bytes{ mesh.GetAttributes() };
        const auto &offsets{ mesh.GetOffsets() };
        const auto read{ [&]( MeshStream stream, u32 vertex, void *destination, usize size ) {
            std::memcpy( destination, bytes.data() + offsets[as<usize>( stream )] + vertex * size, size );
        } };

        const auto *source{ instance.mMaterialSource.GetPtr() };
        const bool displaced{ source && source->GetHeightMapping().mMode == material::HeightMappingMode::eDisplacement &&
                              source->IsTextureUsed( material::MapType::eHeight ) && source->GetTexture( material::MapType::eHeight ) };
        const auto heightImage{ displaced ? source->GetHeightImage() : asset::ImageHandle{} };

        // Shading and the BLAS both use object-space positions; instances place them.
        // Wind is evaluated in world space, so it is mapped back through the inverse.
        const bool foliage{ instance.mFoliageMotion.x > 0.0f };
        const auto inverseTransform{ glm::inverse( instance.mTransform ) };
        const auto normalMatrix{ glm::inverseTranspose( glm::mat3{ instance.mTransform } ) };
        const auto inverseNormalMatrix{ glm::transpose( glm::mat3{ instance.mTransform } ) };

        const u32 count{ mesh.GetVertexCount() };
        eastl::vector<float3> positions( count );
        eastl::vector<float3> normals( count );
        eastl::vector<float4> colors( count );
        eastl::vector<float2> uv0( count );
        eastl::vector<float2> uv1( count );

        for ( u32 i{}; i < count; ++i ) {
            float3 position{};
            float3 normal{};

            read( MeshStream::Position, i, &position, kPositionStreamStride );
            read( MeshStream::Normal, i, &normal, kPositionStreamStride );
            read( MeshStream::Color, i, &colors[i], sizeof( float4 ) );
            read( MeshStream::UV0, i, &uv0[i], sizeof( float2 ) );
            read( MeshStream::UV1, i, &uv1[i], sizeof( float2 ) );

            // Apply local displacement before skinning so traversal sees the posed surface.
            if ( heightImage ) {
                const auto &mapping{ source->GetHeightMapping() };
                const auto transform{ source->GetUvTransform() };
                const auto uv{ ( source->GetUvSet( material::MapType::eHeight ) == 0 ? uv0[i] : uv1[i] ) * float2{ transform.x, transform.y } +
                               float2{ transform.z, transform.w } };

                if ( glm::dot( normal, normal ) > 1e-12f ) {
                    position += glm::normalize( normal ) * ( SampleDisplacementHeight( *heightImage, uv ) - mapping.mMidlevel ) * mapping.mScale;
                }
            }

            if ( !instance.mPalette.empty() ) {
                float4x4 skin{ 0.0f };
                f32 total{};

                for ( u32 group{}; group < 2; ++group ) {
                    uint4 joints{};
                    float4 weights{};
                    read( group ? MeshStream::Joints1 : MeshStream::Joints0, i, &joints, sizeof( joints ) );
                    read( group ? MeshStream::Weights1 : MeshStream::Weights0, i, &weights, sizeof( weights ) );

                    for ( u32 component{}; component < 4; ++component ) {
                        if ( weights[component] > 0.0f && joints[component] < instance.mPalette.size() ) {
                            skin += instance.mPalette[joints[component]] * weights[component];
                            total += weights[component];
                        }
                    }
                }

                if ( total > 0.0f ) {
                    skin /= total;
                    position = float3{ skin * float4{ position, 1.0f } };
                    normal = glm::mat3{ skin } * normal;
                }
            }

            if ( foliage ) {
                // Deform in world space, then return to the instance's object space.
                const auto rest{ float3{ instance.mTransform * float4{ position, 1.0f } } };
                auto worldNormal{ normalMatrix * normal };
                worldNormal = glm::length( worldNormal ) > 0.000001f ? glm::normalize( worldNormal ) : float3{ 0, 1, 0 };

                const auto deformed{ DeformFoliagePosition( rest, instance ) };
                worldNormal = DeformFoliageNormal( rest, deformed, worldNormal, instance );

                position = float3{ inverseTransform * float4{ deformed, 1.0f } };
                normal = inverseNormalMatrix * worldNormal;
            }

            positions[i] = position;
            normals[i] = glm::length( normal ) > 0.000001f ? glm::normalize( normal ) : float3{ 0, 1, 0 };
        }

        // Keep the authored winding even under mirroring: hits take the geometric
        // normal through the inverse transpose, which stays outward either way.
        const auto indices{ mesh.GetIndices() };

        CachedMeshGeometry shape{ .mHash = instance.mShapeRevision };
        BuildShapeStreams( shape, positions, normals, colors, uv0, uv1 );
        shape.mIndices.assign( indices.begin(), indices.begin() + indices.size() / kTriangleIndexCount * kTriangleIndexCount );

        return shape;
    }

    // =================================================
    // Meshes
    // =================================================

    static constexpr u32 kNoPlace{ ~0u };

    // The light that a mesh is the shape of: its own, or that of the nearest parent with one.
    static auto FindMeshAreaLight( const World &scene, entt::entity entity ) -> const AreaLight * {
        const auto &registry{ scene.GetRegistry() };

        while ( entity != entt::null ) {
            if ( const auto *component{ registry.try_get<LightComponent>( entity ) }; component && component->IsTypeActive( LightType::eAreaLight ) ) {
                const auto &light{ component->Get<AreaLight>() };
                const auto *tag{ registry.try_get<TagComponent>( entity ) };
                return tag && tag->IsActive() && light.GetShape() == AreaLightShape::eMesh ? &light : nullptr;
            }

            const auto *relation{ registry.try_get<RelationComponent>( entity ) };
            const auto *parent{ relation && relation->HasParent() ? scene.FindByID( *relation->GetParent() ) : nullptr };
            entity = parent ? parent->Get() : entt::null;
        }

        return nullptr;
    }

    // Rays only know surface materials.
    static auto GetTracedMaterial( const MaterialComponent &component ) -> material::SurfaceMaterial * {
        // Packing it may resolve its textures.
        auto material{ component.GetMaterialReference() };
        return component.HasMaterial() ? dynamic_cast<material::SurfaceMaterial *>( material.GetPtr() ) : nullptr;
    }

    // Which textures a material names, whether they are there yet or not.
    auto RayTracingModule::HashTextures( const material::SurfaceMaterial &source ) -> u64 {
        u64 hash{ kRevisionHashSeed };

        for ( usize index{}; index < material::kMapTypeCount; ++index ) {
            const auto type{ static_cast<material::MapType>( index ) };

            if ( !source.IsTextureUsed( type ) ) {
                continue;
            }

            Hash( hash, index );

            if ( const auto path{ source.GetTexturePath( type ) }; !path.IsEmpty() ) {
                HashBytes( hash, path.GetC_Str(), std::strlen( path.GetC_Str() ) );
            }
            else {
                Hash( hash, source.GetTexture( type ).GetPtr() );
            }
        }

        return hash;
    }

    // What a material's record says beside what its textures are at the moment.
    auto RayTracingModule::GetLastingRecord( const Material &record ) -> Material {
        auto lasting{ record };
        lasting.mTextures = Material{}.mTextures;
        lasting.mLinearMaps = 0;
        lasting.mFlags.y &= ~( kMaterialRoughnessInRedBit | kMaterialSpecularInRedBit );
        return lasting;
    }

    // Lights whose shape is a mesh change without a word to the meshes that they are the light of.
    auto RayTracingModule::HashMeshLights( const World &scene ) const -> u64 {
        u64 hash{};

        if ( !mConfiguration.mPathTracingEnabled ) {
            return hash;
        }

        for ( const auto [entity, tag, component]: scene.GetRegistry().view<TagComponent, LightComponent>().each() ) {
            if ( !component.IsTypeActive( LightType::eAreaLight ) || component.Get<AreaLight>().GetShape() != AreaLightShape::eMesh ) {
                continue;
            }

            const auto &light{ component.Get<AreaLight>() };
            Hash( hash, entity );
            Hash( hash, tag.IsActive() );
            Hash( hash, light.GetColor() );
            Hash( hash, GetShaderIntensity( light ) );
            Hash( hash, light.IsTwoSided() );
        }

        // Other actors may have become their children.
        if ( hash != 0 ) {
            Hash( hash, scene.GetHierarchyRevision() );
        }

        return hash;
    }

    auto RayTracingModule::FindMeshPlace( const entt::entity entity ) const -> u32 {
        const auto index{ entt::to_entity( entity ) };
        return index < mTracedMeshes.mPlaces.size() ? mTracedMeshes.mPlaces[index] : kNoPlace;
    }

    auto RayTracingModule::ForgetMesh( const u32 place ) -> void {
        auto &traced{ mTracedMeshes };
        const auto &entry{ traced.mEntries[place] };
        traced.mAreMaterialsStale |= entry.mIsScreen;

        if ( const auto found{ traced.mMaterials.find( entry.mMaterial ) }; found != traced.mMaterials.end() && --found->second.mUsers == 0 ) {
            traced.mMaterials.erase( found );
            traced.mAreMaterialsStale = true;
        }

        traced.mPlaces[entt::to_entity( entry.mEntity )] = kNoPlace;

        // The last one takes its place.
        if ( const auto last{ as<u32>( traced.mEntries.size() - 1 ) }; place != last ) {
            traced.mEntries[place] = eastl::move( traced.mEntries[last] );
            traced.mInstances[place] = eastl::move( traced.mInstances[last] );
            traced.mPlaces[entt::to_entity( traced.mEntries[place].mEntity )] = place;
        }

        traced.mEntries.pop_back();
        traced.mInstances.pop_back();
        traced.mIsReordered = true;
    }

    // Whether rays meet an actor's mesh, and with what material. What it is like is read once that is known for all.
    auto RayTracingModule::FollowMesh( const World &scene, const entt::entity entity ) -> void {
        auto &traced{ mTracedMeshes };
        const auto &registry{ scene.GetRegistry() };
        material::SurfaceMaterial *material{};

        if ( registry.valid( entity ) && registry.all_of<TagComponent, TransformComponent, MeshComponent, MaterialComponent>( entity ) ) {
            const auto &mesh{ registry.get<MeshComponent>( entity ) };

            // DBuffer mesh decals change only the raster DBuffer; traced, they would be a surface of their own.
            if ( registry.get<TagComponent>( entity ).IsActive() && mesh.HasMesh() && !mesh.IsReplaced() && mesh.GetDecalMeshMode() != MeshComponent::DecalMeshMode::eBuffer ) {
                material = GetTracedMaterial( registry.get<MaterialComponent>( entity ) );
            }
        }

        auto place{ FindMeshPlace( entity ) };

        // Another actor had this number before.
        if ( place != kNoPlace && ( traced.mEntries[place].mEntity != entity || !material ) ) {
            if ( traced.mEntries[place].mEntity != entity && !material ) {
                return;
            }

            ForgetMesh( place );
            place = kNoPlace;
        }

        if ( !material ) {
            return;
        }

        if ( place == kNoPlace ) {
            const auto index{ entt::to_entity( entity ) };

            if ( index >= traced.mPlaces.size() ) {
                traced.mPlaces.resize( usize{ index } + 1, kNoPlace );
            }

            traced.mPlaces[index] = place = as<u32>( traced.mEntries.size() );
            traced.mEntries.push_back( TracedMeshes::Entry{ .mEntity = entity } );
            traced.mInstances.emplace_back();
            traced.mIsReordered = true;
        }

        auto &entry{ traced.mEntries[place] };
        entry.mIsDue = true;

        if ( entry.mMaterial == material ) {
            return;
        }

        const auto [found, isNew]{ traced.mMaterials.try_emplace( material ) };
        found->second.mSource = material::SurfaceMaterialHandle{ material };
        ++found->second.mUsers;
        traced.mAreMaterialsStale |= isNew;

        if ( const auto before{ traced.mMaterials.find( entry.mMaterial ) }; before != traced.mMaterials.end() && --before->second.mUsers == 0 ) {
            traced.mMaterials.erase( before );
            traced.mAreMaterialsStale = true;
        }

        entry.mMaterial = material;
    }

    auto RayTracingModule::FindChangedMeshes( const World &scene ) -> eastl::vector<entt::entity> {
        auto &traced{ mTracedMeshes };
        const auto lights{ HashMeshLights( scene ) };

        // What every description depends on.
        u64 setup{ kRevisionHashSeed };
        Hash( setup, &scene );
        Hash( setup, mConfiguration.mPathTracingEnabled );
        Hash( setup, UsesClusters() );
        Hash( setup, mDenoiserDataBuffer.mHandle != FGResources::kInvalidResourceHandle );
        Hash( setup, lights );

        const auto &changes{ scene.GetGeometryChanges() };
        bool isLost{};
        const auto pending{ changes->GetChangesSince( traced.mCursor, isLost ) };
        eastl::vector<entt::entity> changed{};

        if ( isLost || setup != traced.mSetup ) {
            traced = TracedMeshes{ .mSetup = setup, .mHasMeshLights = lights != 0 };

            for ( const auto entity: scene.GetRegistry().view<TagComponent, TransformComponent, MeshComponent, MaterialComponent>() ) {
                changed.push_back( entity );
            }

            // The raster scene takes in this frame's changes after this: what it holds of them is known a frame later.
            traced.mAgain = changed;
        }
        else {
            changed = eastl::move( traced.mAgain );
            traced.mAgain.clear();

            for ( const auto &change: pending ) {
                changed.push_back( change.mEntity );
                traced.mAgain.push_back( change.mEntity );
            }

            changed.insert( changed.end(), traced.mRestless.begin(), traced.mRestless.end() );

            // An actor that moves says so several times in a frame.
            eastl::sort( changed.begin(), changed.end() );
            changed.erase( eastl::unique( changed.begin(), changed.end() ), changed.end() );
        }

        traced.mCursor = changes->GetRevision();
        return changed;
    }

    // Meshes whose clusters rays could not meet yet, or no longer can.
    auto RayTracingModule::FollowMeshClusters() -> void {
        auto &traced{ mTracedMeshes };
        const auto revision{ UsesClusters() ? mGeometry->GetRayClusters()->GetMeshRevision() : u64{} };

        if ( revision == traced.mClusterRevision ) {
            return;
        }

        traced.mClusterRevision = revision;

        for ( usize place{}; place < traced.mEntries.size(); ++place ) {
            auto &entry{ traced.mEntries[place] };

            if ( !entry.mCanBeClusters ) {
                continue;
            }

            const auto &instance{ traced.mInstances[place] };
            const auto clusters{ mGeometry->FindRayClusters( entry.mFullMesh.GetPtr() ) };
            entry.mIsDue |= ( clusters ? clusters->mVirtualMesh : kVirtualNoIndex ) != instance.mVirtualMesh || ( clusters && clusters->mSerial != instance.mVirtualSerial );
        }
    }

    // The materials' records name their textures by place in one list, so all are packed again when one changes. Their
    // order is that of their addresses: every view of a world comes to the same records, and can share the packed scene.
    auto RayTracingModule::PackMeshMaterials() -> void {
        auto &traced{ mTracedMeshes };

        for ( auto &[source, material]: traced.mMaterials ) {
            material.mSource->UpdateTextureResidency();
            traced.mAreMaterialsStale |= material.mRevision != material.mSource->GetRevision() || material.mGraphRevision != material.mSource->GetGraph()->GetRevision();
        }

        // Pictures on screens join the same list, and are others each frame.
        if ( !traced.mAreMaterialsStale && !traced.mHasScreens ) {
            return;
        }

        eastl::vector<const material::SurfaceMaterial *> order{};
        order.reserve( traced.mMaterials.size() );

        for ( const auto &[source, material]: traced.mMaterials ) {
            order.push_back( source );
        }

        eastl::sort( order.begin(), order.end() );
        traced.mTables = {};

        for ( const auto *source: order ) {
            auto &material{ traced.mMaterials.find( source )->second };
            const auto record{ PackMaterial( *material.mSource, traced.mTables ) };
            const auto textures{ HashTextures( *material.mSource ) };
            material.mIsChanged = std::memcmp( &record, &material.mRecord, sizeof( record ) ) != 0 || textures != material.mTextures;
            material.mRecord = record;
            material.mTextures = textures;
            material.mRevision = material.mSource->GetRevision();
            material.mGraphRevision = material.mSource->GetGraph()->GetRevision();
        }

        for ( auto &entry: traced.mEntries ) {
            entry.mIsDue |= traced.mMaterials.find( entry.mMaterial )->second.mIsChanged;
        }

        traced.mAreMaterialsStale = false;
        traced.mIsChanged = true;
    }

    auto RayTracingModule::DescribeMesh( const World &scene, const u32 place ) -> void {
        auto &traced{ mTracedMeshes };
        auto &entry{ traced.mEntries[place] };
        entry.mIsDue = false;

        const auto &registry{ scene.GetRegistry() };
        const auto &windField{ scene.GetWindField() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle != FGResources::kInvalidResourceHandle };
        const auto entity{ entry.mEntity };
        const auto &transform{ registry.get<TransformComponent>( entity ) };
        const auto &mesh{ registry.get<MeshComponent>( entity ) };
        const auto &packed{ traced.mMaterials.find( entry.mMaterial )->second };
        const auto *physical{ packed.mSource.GetPtr() };

        MeshInstance item{};
        TracedMeshes::Entry next{ .mEntity = entity, .mMaterial = entry.mMaterial };
        const auto *node{ mesh.GetMesh() };
        // Simulated surfaces ( soft bodies, cloth ) only exist in the raster deformation cache.
        const auto *surface{ registry.try_get<DeformedMeshComponent>( entity ) };
        // So does what morph targets make of a mesh.
        const bool simulated{ ( surface && surface->mRevision != 0 ) || registry.all_of<MorphedMeshComponent>( entity ) };
        const auto fullMesh{ node ? node->GetRenderData() : MeshRenderDataHandle{} };
        // Rays meet the same version of a mesh that raster draws where it doesn't draw clusters.
        item.mMesh = mGeometry && fullMesh ? mGeometry->GetResidentMesh( fullMesh ) : fullMesh;
        item.mShadowOnly = mesh.IsShadowOnly();
        next.mFullMesh = fullMesh;
        next.mIsEmpty = !item.mMesh || item.mMesh->GetIndices().empty();
        next.mIsRestless = surface != nullptr || next.mIsEmpty || registry.all_of<MorphedMeshComponent>( entity );

        // A picture that is gone leaves the list of textures.
        const auto finish{ [&] {
            traced.mAreMaterialsStale |= entry.mIsScreen && !next.mIsScreen;
            entry = eastl::move( next );
        } };

        if ( next.mIsEmpty ) {
            traced.mIsChanged |= !entry.mIsEmpty || !entry.mIsRestless;
            finish();
            return;
        }

        item.mTransform = transform.GetWorldTransform();

        // The same decal layers raster gives the instance ( GeometryWorld ): automatic means the
        // default layer for still meshes and none for skinned ones; mesh decals take none. A mesh
        // decal is traced as the surface its material makes it, without raster's depth pull.
        const auto decalLayers{ mesh.GetDecalLayers() };
        item.mDecalLayers = decalLayers == MeshComponent::kDecalLayersAutomatic ? ( mesh.IsSkinned() ? 0u : kDecalLayerDefault )
                                                                               : decalLayers & kDecalLayersAll;
        item.mDecalLayers = mesh.IsDecalMesh() ? 0u : item.mDecalLayers;

        // Instances the raster scene holds are posed on the GPU from the same data its
        // geometry passes read ( RayTracing_Deform ), so skinning, displacement and wind
        // agree exactly and cost no CPU work. Anything else is posed here.
        const auto slot{ mGeometry ? mGeometry->FindInstanceSlot( entity ) : kGeometryInvalidIndex };
        const bool gpuCandidate{ slot != kGeometryInvalidIndex && mGeometry->FindMeshAllocation( item.mMesh.GetPtr() ) };

        // Until the raster scene has it.
        next.mIsRestless |= mGeometry && !gpuCandidate;

        const auto *skin{ registry.try_get<SkinnedMeshRenderer>( entity ) };
        const bool skinned{ skin && item.mMesh->IsSkinned() };
        next.mIsRestless |= skinned;

        // Skinning yields posed mesh-local positions for the BLAS. The palette holds the
        // skin's joints only; the animator's pose revision identifies it.
        u64 poseRevision{};

        if ( skinned && !gpuCandidate ) {
            const auto *animator{ scene.GetAnimation().Find( skin->GetAnimatorID() ) };
            const auto &binding{ node->GetSkinBinding() };

            if ( animator ) {
                const auto &pose{ animator->GetJointModelMatrices( binding.mRigIndex ) };
                item.mPalette.resize( binding.mJoints.size() );
                poseRevision = animator->GetPoseRevision( binding.mRigIndex );

                if ( !animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { item.mPalette.data(), item.mPalette.size() } ) ) {
                    item.mPalette.clear();
                }
            }
        }

        // GPU-deformed instances take the raster transform below instead.
        if ( item.mPalette.empty() ) {
            item.mTransform *= node->GetSkinBinding().mBindPoseTransform;
        }

        item.mMaterialSource = packed.mSource;
        item.mMaterial = packed.mRecord;

        // A face is lit by the way its head looks, which the raster scene knows.
        if ( physical->GetModel() == material::SurfaceModel::eAnime && physical->GetAnime().mPart == material::AnimePart::eFace ) {
            item.mRasterInstance = slot == kGeometryInvalidIndex ? 0u : slot + 1u;
            next.mIsRestless = true;
        }

        auto &materialRecord{ item.mMaterial };

        // A screen's picture goes on top of its surface material.
        if ( const auto screen{ FindScreenContent( registry, entity ) }; screen && screen->mPicture ) {
            const auto picture{ screen->mPicture->HasPicture() ? screen->mPicture->GetTexture() : rhi::TextureHandle{} };

            ApplyVideoMaterial( materialRecord, VideoMaterialPacking{
                .mMaterial = screen->mMaterial,
                .mTexture = traced.mTables.AddTexture( picture ),
                .mSize = picture ? uint2{ picture->GetWidth(), picture->GetHeight() } : uint2{},
                .mFade = screen->mFade,
            } );
            FinishMaterialInfo( materialRecord );
            next.mIsScreen = true;
            next.mIsRestless = true;
        }

        if ( const auto *area{ traced.mHasMeshLights ? FindMeshAreaLight( scene, entity ) : nullptr } ) {
            // Reuse the mesh's actual posed triangles and texture UVs. The light supplies
            // radiance; the material still supplies scattering, alpha and the emission map.
            materialRecord.mEmission = float4{ glm::max( area->GetColor() * GetShaderIntensity( *area ), float3{ 0 } ), materialRecord.mEmission.w };
            materialRecord.mFlags.y &= ~kMaterialEmissionFollowsExposureBit;
            materialRecord.mFlags.y |= kMaterialAreaEmitterBit | ( area->IsTwoSided() ? kMaterialTwoSidedEmissionBit : 0u );
            materialRecord.mFlags.w |= material::kOpenPbrFeatureEmission;
            item.mMeshEmitter = true;
        }

        // Use the same scene time, root and controls as raster foliage. Baking
        // the displaced vertices also gives shadows/reflections the moving surface.
        const auto &foliage{ physical->GetFoliageWind() };
        next.mIsRestless |= foliage.mEnabled;

        if ( foliage.mEnabled && !item.mMesh->IsSkinned() ) {
            const auto root{ float3{ item.mTransform * float4{ 0, foliage.mRootHeight, 0, 1 } } };
            const auto velocity{ windField.Sample( root ) };
            // A calm field keeps the ordinary static BLAS cached.
            if ( velocity != float3{} ) {
                item.mFoliageMotion = { glm::clamp( foliage.mHeight, .01f, 100.0f ), glm::clamp( foliage.mTrunkBend, 0.0f, .25f ),
                    glm::clamp( foliage.mBranchMotion, 0.0f, 2.0f ), glm::clamp( foliage.mLeafFlutter, 0.0f, .5f ) };
                item.mFoliageShape = { foliage.mRootHeight, glm::clamp( foliage.mFrequency, 0.0f, 10.0f ), 0.0f, 0.0f };
                item.mFoliageWind = { velocity, windField.GetTime() };
                item.mFoliage = true;
            }
        }

        const auto &height{ physical->GetHeightMapping() };
        const bool displaced{ height.mMode == material::HeightMappingMode::eDisplacement && physical->IsTextureUsed( material::MapType::eHeight ) };
        next.mIsRestless |= displaced;

        item.mDeformed = ( gpuCandidate ? skinned || simulated : !item.mPalette.empty() ) || item.mFoliage || displaced;
        item.mGpuDeformed = item.mDeformed && gpuCandidate;

        // Only what never moves its vertices and gives no light: clusters come and go, while lights are chosen by their
        // triangles. Blended meshes have none.
        const float3 emission{ materialRecord.mEmission };
        next.mCanBeClusters = UsesClusters() && !item.mDeformed && !item.mMeshEmitter && emission.x <= 0.0f && emission.y <= 0.0f && emission.z <= 0.0f &&
                              materialRecord.mAlphaMode != as<u32>( material::AlphaMode::eBlend );

        if ( const auto clusters{ next.mCanBeClusters ? mGeometry->FindRayClusters( fullMesh.GetPtr() ) : eastl::nullopt } ) {
            item.mMesh = fullMesh;
            item.mVirtualMesh = clusters->mVirtualMesh;
            item.mVirtualSerial = clusters->mSerial;
        }

        // Local shape identity excludes shading and rigid motion for static meshes.
        item.mShapeRevision = kRevisionHashSeed;
        Hash( item.mShapeRevision, item.mVirtualMesh );
        Hash( item.mShapeRevision, item.mVirtualSerial );
        Hash( item.mShapeRevision, item.mMesh.GetPtr() );
        Hash( item.mShapeRevision, item.mMesh->GetRevision() );
        Hash( item.mShapeRevision, item.mMesh->GetTopologyHash() );

        if ( item.mGpuDeformed ) {
            // One region per instance, rewritten in place: pose, wind and displacement change
            // its contents, not the packed scene. Geometry passes place it with the raster
            // transform, so the trace must too.
            item.mSlot = slot;
            item.mTransform = mGeometry->GetInstanceTransform( slot );
            Hash( item.mShapeRevision, slot );
            Hash( item.mShapeRevision, item.mFoliage );
        }
        else {
            // Wind depends on world placement, so a CPU-posed BLAS includes that state.
            if ( !item.mPalette.empty() ) {
                Hash( item.mShapeRevision, skin->GetAnimatorID() );
                Hash( item.mShapeRevision, poseRevision );
            }

            if ( item.mFoliage ) {
                Hash( item.mShapeRevision, item.mFoliageMotion );
                Hash( item.mShapeRevision, item.mFoliageShape );
                Hash( item.mShapeRevision, item.mFoliageWind );
                Hash( item.mShapeRevision, item.mTransform );
            }

            if ( displaced ) {
                Hash( item.mShapeRevision, materialRecord.mHeightMapping );
                Hash( item.mShapeRevision, materialRecord.mUvTransform );
                Hash( item.mShapeRevision, materialRecord.mUvSets );
                Hash( item.mShapeRevision, physical->GetHeightImage().GetPtr() );
            }
        }

        // Keep radiance accumulation sensitive to pose, placement and material edits.
        next.mSceneHash = kRevisionHashSeed;
        Hash( next.mSceneHash, item.mShapeRevision );
        Hash( next.mSceneHash, item.mTransform );
        Hash( next.mSceneHash, item.mShadowOnly );
        Hash( next.mSceneHash, item.mDecalLayers );
        Hash( next.mSceneHash, item.mRasterInstance );
        Hash( next.mSceneHash, materialRecord );

        // Levels of detail, clusters and streamed textures come and go without changing what is there. A mesh that moves its
        // vertices has one shape for each pose.
        const auto lasting{ GetLastingRecord( materialRecord ) };
        next.mContentHash = kRevisionHashSeed;
        Hash( next.mContentHash, fullMesh.GetPtr() );
        Hash( next.mContentHash, fullMesh->GetRevision() );
        Hash( next.mContentHash, item.mDeformed ? item.mShapeRevision : u64{} );
        Hash( next.mContentHash, item.mTransform );
        Hash( next.mContentHash, item.mShadowOnly );
        Hash( next.mContentHash, item.mDecalLayers );
        Hash( next.mContentHash, lasting );
        Hash( next.mContentHash, packed.mTextures );
        Hash( next.mContentHash, next.mIsScreen ? next.mSceneHash : u64{} );

        next.mLightingHash = kRevisionHashSeed;
        Hash( next.mLightingHash, emission );
        Hash( next.mLightingHash, lasting.mFlags.y );

        // RR and NRD both interpolate previous vertices using current triangle
        // indices. Deformation/rigid movement preserve this mapping; swaps do not.
        // A rigid mesh carries its triangles along, so another version of it is no swap.
        if ( tracksGeometryHistory ) {
            const auto &shape{ item.mDeformed ? item.mMesh : fullMesh };
            next.mTopologyHash = kRevisionHashSeed;
            Hash( next.mTopologyHash, entity );
            Hash( next.mTopologyHash, shape.GetPtr() );
            Hash( next.mTopologyHash, item.mDeformed );
            Hash( next.mTopologyHash, item.mGpuDeformed );
            Hash( next.mTopologyHash, shape->GetVertexCount() );
            Hash( next.mTopologyHash, shape->GetIndices().size() );
            // Index streams are immutable and fingerprinted at import.
            Hash( next.mTopologyHash, shape->GetTopologyHash() );
        }

        const bool isSame{ next.mSceneHash == entry.mSceneHash && next.mTopologyHash == entry.mTopologyHash && next.mLightingHash == entry.mLightingHash && !entry.mIsEmpty };
        traced.mIsChanged |= !isSame || next.mIsRestless != entry.mIsRestless || next.mIsScreen != entry.mIsScreen;
        finish();

        if ( !isSame ) {
            traced.mInstances[place] = eastl::move( item );
        }
    }

    auto RayTracingModule::SumUpMeshes() -> void {
        auto &traced{ mTracedMeshes };
        traced.mIsChanged = false;
        traced.mRestless.clear();
        traced.mHasScreens = false;
        traced.mSceneHash = traced.mTables.mHash;
        traced.mContentHash = traced.mTables.mHash;
        traced.mTopologyHash = kRevisionHashSeed;
        traced.mLightingHash = kRevisionHashSeed;

        const auto add{ []( u64 &hash, const u64 value ) { hash = ( hash ^ value ) * kRevisionHashPrime; } };

        for ( const auto place: traced.mOrder ) {
            const auto &entry{ traced.mEntries[place] };

            if ( entry.mIsRestless ) {
                traced.mRestless.push_back( entry.mEntity );
            }

            if ( entry.mIsEmpty ) {
                continue;
            }

            traced.mHasScreens |= entry.mIsScreen;
            add( traced.mSceneHash, entry.mSceneHash );
            add( traced.mContentHash, entry.mContentHash );
            add( traced.mTopologyHash, entry.mTopologyHash );
            add( traced.mLightingHash, entry.mLightingHash );
        }
    }

    auto RayTracingModule::CollectMeshes( const World &scene ) -> void {
        MKT_BEGIN_PROFILER();

        auto &traced{ mTracedMeshes };

        for ( const auto entity: FindChangedMeshes( scene ) ) {
            FollowMesh( scene, entity );
        }

        FollowMeshClusters();
        PackMeshMaterials();

        // By actor, so that every view of a world has them in the same order.
        if ( traced.mIsReordered ) {
            traced.mOrder.resize( traced.mEntries.size() );

            for ( u32 place{}; place < traced.mOrder.size(); ++place ) {
                traced.mOrder[place] = place;
            }

            eastl::sort( traced.mOrder.begin(), traced.mOrder.end(), [&]( const u32 left, const u32 right ) {
                return traced.mEntries[left].mEntity < traced.mEntries[right].mEntity;
            } );
            traced.mIsReordered = false;
            traced.mIsChanged = true;
        }

        for ( const auto place: traced.mOrder ) {
            if ( traced.mEntries[place].mIsDue ) {
                DescribeMesh( scene, place );
            }
        }

        if ( traced.mIsChanged ) {
            SumUpMeshes();
        }
    }

}// namespace mikoto::graphics
