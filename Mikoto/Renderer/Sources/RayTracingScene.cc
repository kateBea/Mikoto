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

// CPU scene packing for ray tracing: instances (static meshes traced from the raster
// arena, deformed shapes packed here), materials, lights, emitters and the light distribution.

#include <cmath>
#include <cstring>
#include <exception>
#include <limits>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Core/Exception.hh>

#include <Logging/Logger.hh>

#include <Material/Bssrdf.hh>
#include <Material/SurfaceMaterial.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryModule.hh>
#include <Renderer/ForwardRenderer/Passes/GeometryShadingModule.hh>
#include <Renderer/ForwardRenderer/Passes/RayTracingModule.hh>
#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/WorldRenderState.hh>
#include <Renderer/ForwardRenderer/Passes/SheenModule.hh>
#include <Renderer/ForwardRenderer/Passes/VolumeModule.hh>
#include <Renderer/RayTracing/RayTracing.hh>
#include <Renderer/Video/Video.hh>

#include <Scene/Camera.hh>
#include <Scene/World.hh>
#include <Scene/Wind.hh>

namespace mikoto::renderer {
    using namespace core;
    using namespace rhi;
    using namespace scene;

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
    static auto BuildShapeStreams( CachedMeshGeometry &shape, eastl::span<const float3> positions,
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

    // Match base/Foliage_Helpers.slang in world space. The stored vertices are
    // the actual current pose; the RR snapshot retains the preceding rendered
    // pose, covering wind deformation together with camera and instance movement.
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

    // Emitted radiance of a packed material, L_e = factor * strength. Area emitters
    // store their light's radiance as the factor, with strength 1.
    MKT_NODISCARD static auto GetMaterialEmission( const Material &material ) -> float3 {
        return float3{ material.mEmissiveFactor } * material.mEmissiveStrength;
    }

    // Area lights choose their own sidedness; emissive materials emit from both faces
    // exactly when they are double-sided.
    MKT_NODISCARD static auto IsEmissionTwoSided( const Material &material ) -> bool {
        const auto flags{ material.mOpticalProperties.w };

        if ( flags & kMaterialAreaEmitterBit ) {
            return ( flags & kMaterialTwoSidedEmissionBit ) != 0;
        }

        return ( flags & kMaterialDoubleSidedBit ) != 0;
    }

    // PBRT attaches radiance to the shape, independently of its scattering material.
    // A model-root light covers its descendant meshes; a nearer light overrides that binding.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    static auto FindMeshAreaLight( const World &scene, entt::entity entity ) -> const AreaLight * {
        const auto &registry{ scene.GetRegistry() };

        while ( entity != entt::null ) {
            if ( const auto *component{ registry.try_get<LightComponent>( entity ) };
                component && component->IsTypeActive( LightType::eAreaLight ) ) {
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

    // PBRT DiffuseAreaLight: constant emitted radiance on a finite shape.
    // Use a local XY rectangle facing +Z; two triangles share the existing emitter sampler.
    // https://pbr-book.org/4ed/Light_Sources/Area_Lights
    // https://pbr-book.org/4ed/Shapes/Triangle_Meshes
    static auto BuildRectangleEmitter( const AreaLight &light, const float4x4 &world,
        RectangleEmitter &shape ) -> bool {
        const auto halfSize{ 0.5f * light.GetSize() };
        const float3 radiance{ light.GetColor() * light.GetIntensity() };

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
        SceneInputs inputs{};
        CollectEnvironment( environment, inputs );

        // Camera changes reset accumulation independently of the packed scene.
        Hash( inputs.mHash, scene );
        Hash( inputs.mHash, mMeshesVisible );
        Hash( inputs.mHash, mConfiguration.mPathTracingEnabled );
        Hash( inputs.mHash, inputs.mEnvironmentIndex );
        Hash( inputs.mHash, inputs.mCubeEnvironment );
        Hash( inputs.mHash, mViewEffects.mControl.x );
        if ( mViewEffects.mControl.x != 0 ) {
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunDirection );
            Hash( inputs.mHash, mViewEffects.mAtmosphere.mSunIlluminance );
        }

        if ( scene ) {
            CollectMeshes( *scene, inputs );
            CollectLights( *scene, inputs );
        }

        // Membership, mesh replacement and index ordering can change while the
        // total vertex count stays the same. Include correspondence in the cache key.
        Hash( inputs.mHash, inputs.mTopologyHash );

        // Arena repacking moves static meshes: their instance records hold the old offsets.
        Hash( inputs.mHash, mGeometry ? mGeometry->GetGeometryLayoutRevision() : u64{} );

        // Lighting changes need responsive histories, not new vertex/index data.
        Hash( inputs.mLightingHash, scene );
        Hash( inputs.mLightingHash, mViewEffects.mBackground.w );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunDirection );
        Hash( inputs.mLightingHash, mViewEffects.mAtmosphere.mSunIlluminance );
        for ( const auto &light: inputs.mLights ) {
            Hash( inputs.mLightingHash, light );
        }
        for ( const auto &mesh: inputs.mMeshes ) {
            Hash( inputs.mLightingHash, GetMaterialEmission( mesh.mMaterial ) );
            Hash( inputs.mLightingHash, mesh.mMaterial.mOpticalProperties.w );
        }
        if ( mLightingRevision != inputs.mLightingHash ) {
            ResetAccumulation();
            mLightingRevision = inputs.mLightingHash;
        }

        for ( const auto &texture: inputs.mTextures ) {
            Hash( inputs.mHash, texture.GetPtr() );
        }

        if ( mSharedRay->mPackedScene.mInstances.empty() || inputs.mHash != mSharedRay->mPackedSceneHash ) {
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
            const bool shapesUnchanged{ sameBytes && next.mIndices == previous.mIndices &&
                                        mSharedRay->mUploadedRevision == mSharedRay->mGeometryRevision };

            mSharedRay->mPackedScene = eastl::move( next );
            ++mSharedRay->mGeometryRevision;
            mSharedRay->mPackedSceneHash = inputs.mHash;

            if ( shapesUnchanged ) {
                mSharedRay->mUploadedRevision = mSharedRay->mGeometryRevision;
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
            mReconstructionHistoryValid = false;
            ++mTopologyRevision;
        }
        mTopologyHash = inputs.mTopologyHash;
        mDenoiserScene = scene;

        ResetAccumulation();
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

    auto RayTracingModule::CollectMeshes( const scene::World &scene, SceneInputs &inputs ) const -> void {
        if ( !mMeshesVisible ) {
            return;
        }

        const auto &registry{ scene.GetRegistry() };
        const auto &windField{ scene.GetWindField() };
        const bool tracksGeometryHistory{ mDenoiserDataBuffer.mHandle || mReconstructionDataBuffer.mHandle };

        for ( const auto [entity, tag, transform, mesh, material]:
            registry.view<scene::TagComponent, scene::TransformComponent, scene::MeshComponent, scene::MaterialComponent>().each() ) {
            if ( !tag.IsActive() || !mesh.HasMesh() || !material.HasMaterial() ) {
                continue;
            }

            // A camera capture takes precedence over video and the authored material.
            const auto *videoComponent{ registry.try_get<scene::VideoComponent>( entity ) };
            const auto videoData{ videoComponent ? videoComponent->GetRenderData() : VideoRenderDataHandle{} };
            const auto videoMaterial{ videoData ? videoData->GetMaterial() : material::MaterialHandle{} };
            const auto *capture{ registry.try_get<scene::TextureRenderComponent>( entity ) };
            const auto capturedMaterial{ capture ? capture->GetViewMaterial() : material::MaterialHandle{} };
            auto renderMaterial{ capturedMaterial ? capturedMaterial : videoMaterial ? videoMaterial
                                                                                     : material.GetMaterialReference() };
            auto *physical{ dynamic_cast<material::SurfaceMaterial *>( renderMaterial.GetPtr() ) };

            if ( !physical ) {
                continue;
            }

            MeshInstance item{};
            const auto *node{ mesh.GetMesh() };
            const auto *deformed{ registry.try_get<scene::DeformedMeshComponent>( entity ) };
            item.mMesh = deformed && deformed->mMesh ? MeshRenderDataHandle{ deformed->mMesh } : node->GetRenderData();

            if ( !item.mMesh || item.mMesh->GetIndices().empty() ) {
                continue;
            }

            item.mTransform = transform.GetWorldTransform();

            // Instances the raster scene holds are posed on the GPU from the same data its
            // geometry passes read ( RayTracing_Deform ), so skinning, displacement and wind
            // agree exactly and cost no CPU work. Anything else is posed here.
            const auto slot{ mGeometry ? mGeometry->FindInstanceSlot( entity ) : kGeometryInvalidIndex };
            const bool gpuCandidate{ slot != kGeometryInvalidIndex && mGeometry->FindMeshAllocation( item.mMesh.GetPtr() ) };

            const auto *skin{ registry.try_get<scene::SkinnedMeshRenderer>( entity ) };
            const bool skinned{ skin && item.mMesh->IsSkinned() };

            // Skinning yields posed mesh-local positions for the BLAS.
            if ( skinned && !gpuCandidate ) {
                const auto *animator{ scene.GetAnimation().Find( skin->GetAnimatorID() ) };

                if ( animator ) {
                    const auto &pose{ animator->GetJointModelMatrices( node->GetSkinBinding().mRigIndex ) };
                    item.mPalette.resize( asset::kMaxBonesPerMesh );

                    if ( !animation::BuildSkinningPalette( node->GetSkinBinding(), { pose.data(), pose.size() },
                             { item.mPalette.data(), item.mPalette.size() } ) ) {
                        item.mPalette.clear();
                    }
                }
            }

            // GPU-deformed instances take the raster transform below instead.
            if ( item.mPalette.empty() ) {
                item.mTransform *= node->GetSkinBinding().mBindPoseTransform;
            }

            item.mMaterialSource = physical;
            item.mMaterial = PackMaterial( *physical, inputs );
            auto &materialRecord{ item.mMaterial };

            if ( const auto *area{ mConfiguration.mPathTracingEnabled ? FindMeshAreaLight( scene, entity ) : nullptr } ) {
                // Reuse the mesh's actual posed triangles and texture UVs. The light supplies
                // radiance; the material still supplies scattering, alpha and the emission map.
                materialRecord.mEmissiveFactor = float4{ glm::max( area->GetColor() * area->GetIntensity(), float3{ 0 } ), 1.0f };
                materialRecord.mEmissiveStrength = 1.0f;
                materialRecord.mOpticalProperties.w |= kMaterialAreaEmitterBit | ( area->IsTwoSided() ? kMaterialTwoSidedEmissionBit : 0u );
                item.mMeshEmitter = true;
            }

            // Use the same scene time, root and controls as raster foliage. Baking
            // the displaced vertices also gives shadows/reflections the moving surface.
            const auto &foliage{ physical->GetFoliageWind() };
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

            item.mDeformed = ( gpuCandidate ? skinned : !item.mPalette.empty() ) || item.mFoliage || displaced;
            item.mGpuDeformed = item.mDeformed && gpuCandidate;

            // Local shape identity excludes shading and rigid motion for static meshes.
            item.mShapeRevision = kRevisionHashSeed;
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
                HashBytes( item.mShapeRevision, item.mPalette.data(), item.mPalette.size() * sizeof( float4x4 ) );

                if ( item.mFoliage ) {
                    Hash( item.mShapeRevision, item.mFoliageMotion );
                    Hash( item.mShapeRevision, item.mFoliageShape );
                    Hash( item.mShapeRevision, item.mFoliageWind );
                    Hash( item.mShapeRevision, item.mTransform );
                }

                if ( displaced ) {
                    Hash( item.mShapeRevision, materialRecord.mHeightMapping );
                    Hash( item.mShapeRevision, materialRecord.mUvTransform );
                    Hash( item.mShapeRevision, materialRecord.mHeightUVSet );
                    Hash( item.mShapeRevision, physical->GetHeightImage().GetPtr() );
                }
            }

            // Keep radiance accumulation sensitive to pose, placement and material edits.
            Hash( inputs.mHash, item.mShapeRevision );
            Hash( inputs.mHash, item.mTransform );
            Hash( inputs.mHash, materialRecord );

            if ( capturedMaterial ) {
                // A capture can update pixels without changing its bindless texture index.
                Hash( inputs.mLightingHash, capture->GetTextureRevision() );
            }

            // RR and NRD both interpolate previous vertices using current triangle
            // indices. Deformation/rigid movement preserve this mapping; swaps do not.
            if ( tracksGeometryHistory ) {
                Hash( inputs.mTopologyHash, entity );
                Hash( inputs.mTopologyHash, item.mMesh.GetPtr() );
                Hash( inputs.mTopologyHash, item.mDeformed );
                Hash( inputs.mTopologyHash, item.mGpuDeformed );
                Hash( inputs.mTopologyHash, item.mMesh->GetVertexCount() );
                Hash( inputs.mTopologyHash, item.mMesh->GetIndices().size() );
                // Index streams are immutable and fingerprinted at import. Hashing
                // their bytes here used to rescan each dragon for every instance,
                // every view, before even reaching the unchanged-scene cache.
                Hash( inputs.mTopologyHash, item.mMesh->GetTopologyHash() );
            }
            inputs.mMeshes.push_back( eastl::move( item ) );
        }
    }

    auto RayTracingModule::PackMaterial( material::SurfaceMaterial &source, SceneInputs &inputs ) const -> Material {
        // Resolve streamed textures before building the material's descriptor indices.
        source.UpdateTextureResidency();

        auto result{ PackMaterialInfo( source ) };
        const auto model{ source.GetShadingModel() };

        // Only the maps this BSDF samples enter the scene's texture list: one base and
        // one factor map for the active workflow, plus emission, normal, height and the
        // glTF extensions. Occlusion, split metal/roughness and coat normals stay raster-only.
        const bool specularWorkflow{ source.GetWorkflow() == material::Workflow::eSpecularGlossiness &&
                                     model != material::ShadingModel::eConductor && model != material::ShadingModel::eUnlit };

        PackMaterialTextures( source, result, [&]( material::MapType type ) -> i32 {
            switch ( type ) {
                case material::MapType::eAmbientOcclusion:
                case material::MapType::eMetallic:
                case material::MapType::eRoughness:
                case material::MapType::eClearCoatNormal:
                    return kInvalidTextureID;

                case material::MapType::eBaseColor:
                case material::MapType::eMetallicRoughness:
                    return specularWorkflow ? kInvalidTextureID : inputs.AddTexture( source.GetTexture( type ) );

                case material::MapType::eDiffuse:
                case material::MapType::eSpecularGlossiness:
                    return specularWorkflow ? inputs.AddTexture( source.GetTexture( type ) ) : kInvalidTextureID;

                default:
                    return inputs.AddTexture( source.GetTexture( type ) );
            }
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

        // Transmissive models belong to full path tracing. Opaque conductor/unlit
        // responses also apply to surfaces encountered by hybrid reflection rays.
        if ( !mConfiguration.mPathTracingEnabled && model != material::ShadingModel::eConductor && model != material::ShadingModel::eUnlit ) {
            result.mOpticalProperties.x = 0;
        }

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
                    if ( mDenoiserDataBuffer.mHandle || mReconstructionDataBuffer.mHandle ) {
                        // Rectangle vertices follow mesh vertices in the packed scene.
                        Hash( inputs.mTopologyHash, entity );
                    }
                }

                continue;
            }
            else if ( type == LightType::eDirectional ) {
                const auto &source{ component.Get<DirectionalLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), 0.0f };
                light.mColorIntensity = core::float4{ source.GetColor(), source.GetIntensity() };
                // Preserve emitter size for hybrid rays too. Zeroing it here
                // made the shader see a delta light regardless of the Inspector.
                // Hashing the complete light below also invalidates its shadow
                // average immediately when angular/source radius changes.
                light.mSpot.z = glm::radians( source.GetAngularRadius() );
            }
            else if ( type == LightType::ePoint ) {
                const auto &source{ component.Get<PointLight>() };
                light.mDirectionRadius.w = source.GetRadius();
                light.mColorIntensity = core::float4{ source.GetColor(), source.GetIntensity() };
                light.mSpot.z = source.GetSourceRadius();
            }
            else if ( type == LightType::eSpot ) {
                const auto &source{ component.Get<SpotLight>() };
                light.mDirectionRadius = core::float4{ source.GetWorldDirection( world ), source.GetRadius() };
                light.mColorIntensity = core::float4{ source.GetColor(), source.GetIntensity() };
                light.mSpot = core::float4{ source.GetCutOff(), source.GetOuterCutOff(), 0.0f, 0.0f };
            }
            else {
                continue;
            }

            inputs.mLights.push_back( light );
            Hash( inputs.mHash, light );
        }
    }

    auto RayTracingModule::PackScene( SceneInputs &inputs ) -> GeometryData {
        GeometryData next{};
        next.mTextures = eastl::move( inputs.mTextures );

        eastl::vector<Material> materials{};
        eastl::vector<const MeshRenderData *> sources{};
        PackSceneMeshes( next, inputs.mMeshes, materials, sources );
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

            AppendInstance( next, float4x4{ 1.0f }, 0, AppendPackedShape( next, triangle ) );
            next.mMeshes.back().mMask = 0;
            sources.push_back( nullptr );
        }

        const auto triangleCount{ next.mTriangleCount };

        const auto emitters{ CollectTriangleEmitters( next, materials, sources, triangleCount ) };
        PackSceneData( next, inputs, materials, emitters );
        AppendLightDistribution( next, inputs.mLights, materials, emitters );

        return next;
    }

    auto RayTracingModule::PackSceneMeshes( GeometryData &next, eastl::span<const MeshInstance> instances,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        ankerl::unordered_dense::map<const material::SurfaceMaterial *, u32> materialSlots{};

        // Shapes placed this frame, by revision. Every instance of a shape shares its
        // range and its BLAS; only the instance record differs.
        eastl::hash_map<u64, ShapeRange> placed{};
        eastl::hash_map<u64, CachedMeshGeometry> cache{};

        for ( const auto &instance: instances ) {
            u32 materialIndex{ as<u32>( materials.size() ) };

            if ( instance.mMeshEmitter ) {
                // Instances may share a surface material while carrying different light radiance.
                materials.push_back( instance.mMaterial );
            }
            else {
                const auto [slot, added]{ materialSlots.try_emplace( instance.mMaterialSource, materialIndex ) };
                materialIndex = slot->second;

                if ( added ) {
                    materials.push_back( instance.mMaterial );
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
                next.mDeformedFloat4s += 3 * vertices;

                ShapeRange shape{
                    .mFirstIndex = arena->mFirstIndex,
                    .mIndexCount = arena->mIndexCount / kTriangleIndexCount * kTriangleIndexCount,
                    .mVertexCount = vertices,
                    .mHistoryVertex = region + 2 * vertices,
                    .mFlags = kRayInstanceArenaBit | kRayInstanceDeformedBit,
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

                next.mDeformedShapes.push_back( WorldRayTracingData::DeformedShape{
                    .mSlot = instance.mSlot,
                    .mRegion = region,
                    .mVertexCount = vertices,
                    .mMesh = as<u32>( next.mMeshes.size() ),
                    .mRevision = instance.mShapeRevision,
                    .mFoliage = instance.mFoliage,
                } );

                // Emitters weigh rest-pose triangles: close enough for light selection.
                sources.push_back( instance.mMesh.GetPtr() );
                AppendInstance( next, instance.mTransform, materialIndex, shape );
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

            AppendInstance( next, instance.mTransform, materialIndex, range->second );
        }

        // Shapes no instance uses any more are dropped with the old cache.
        mSharedRay->mPackedMeshCache = eastl::move( cache );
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

    auto RayTracingModule::AppendInstance( GeometryData &next, const float4x4 &transform, u32 material, const ShapeRange &shape ) -> void {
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
        };

        FGAccelerationGeometry geometry{
            .mSource = deformed ? kRayDeformedSource : arena ? kRayArenaSource : kRayPackedSource,
            .mFirstIndex = shape.mFirstIndex,
            .mIndexCount = shape.mIndexCount,
            .mVertexOffset = shape.mStreams[0],
            .mVertexCount = shape.mVertexCount,
            .mVertexStride = deformed ? kRayDeformedStride : as<u32>( kPositionStreamStride ),
            .mInstanceID = next.mTriangleCount,
            .mRevision = shape.mRevision,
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

        const auto *source{ instance.mMaterialSource };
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
                const auto uv{ ( mapping.mUVSet == 0 ? uv0[i] : uv1[i] ) * float2{ transform.x, transform.y } +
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

    auto RayTracingModule::AppendRectangleEmitters( GeometryData &next, const SceneInputs &inputs,
        eastl::vector<Material> &materials, eastl::vector<const MeshRenderData *> &sources ) -> void {
        // Bake rectangular lights into the path-only BLAS so camera, reflection and shadow
        // rays see the same surface sampled by next-event estimation. Radiance has no range cutoff.
        for ( const auto &shape: inputs.mRectangleEmitters ) {
            // A black, rough pure emitter: sided emission is independent of opaque visibility.
            const u32 sides{ shape.mTwoSided ? kMaterialDoubleSidedBit | kMaterialTwoSidedEmissionBit : 0u };

            Material material{};
            material.mBaseColorFactor = float4{ 0, 0, 0, 1 };
            material.mEmissiveFactor = float4{ shape.mRadiance, 1.0f };
            material.mEmissiveStrength = 1.0f;
            material.mRoughnessFactor = 1.0f;
            material.mOpticalProperties.w = kMaterialAreaEmitterBit | kMaterialPureEmitterBit | sides;
            const u32 materialIndex{ as<u32>( materials.size() ) };
            materials.push_back( material );

            // The quad's corners are already in world space: an identity-placed shape.
            const eastl::array<float3, 4> normals{ shape.mNormal, shape.mNormal, shape.mNormal, shape.mNormal };
            const eastl::array<float4, 4> colors{ float4{ 1 }, float4{ 1 }, float4{ 1 }, float4{ 1 } };
            const eastl::array<float2, 4> uvs{};

            CachedMeshGeometry quad{};
            BuildShapeStreams( quad, shape.mCorners, normals, colors, uvs, uvs );
            quad.mIndices = { 0, 1, 2, 0, 2, 3 };

            AppendInstance( next, float4x4{ 1.0f }, materialIndex, AppendPackedShape( next, quad ) );
            sources.push_back( nullptr );
        }
    }

    auto RayTracingModule::CollectTriangleEmitters( const GeometryData &next, eastl::span<const Material> materials,
        eastl::span<const MeshRenderData *const> sources, u32 triangleCount ) -> eastl::vector<Emitter> {
        // Weight emissive triangles by world-space area times emitted luminance,
        //   w = A * ( 0.2126 R + 0.7152 G + 0.0722 B ),
        // then normalize the selection CDF. Ids follow instance order, so the list
        // stays sorted by global triangle id for the shader's binary search.
        eastl::vector<Emitter> emitters{};
        f32 totalWeight{};

        for ( u32 instanceIndex{}; instanceIndex < next.mInstances.size(); ++instanceIndex ) {
            const auto &instance{ next.mInstances[instanceIndex] };
            const auto emission{ GetMaterialEmission( materials[instance.mMaterial] ) };
            const f32 luminance{ glm::dot( emission, float3{ 0.2126f, 0.7152f, 0.0722f } ) };

            if ( luminance <= 0.0f ) {
                continue;
            }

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
                const f32 area{ 0.5f * glm::length( glm::cross( b - a, c - a ) ) };
                const f32 weight{ area * luminance };

                if ( weight > 0.0f ) {
                    totalWeight += weight;
                    emitters.push_back( Emitter{
                        .mTriangle = instance.mTriangleOffset + primitive,
                        .mCDF = totalWeight,
                        .mArea = area,
                        .mWeight = weight,
                        .mInstance = instanceIndex } );
                }
            }
        }

        for ( auto &emitter: emitters ) {
            emitter.mCDF /= totalWeight;
            emitter.mWeight /= totalWeight;
        }

        return emitters;
    }

    auto RayTracingModule::PackSceneData( GeometryData &next, const SceneInputs &inputs, eastl::span<Material> materials,
        eastl::span<const Emitter> emitters ) -> void {
        const auto lights{ eastl::span<const Light>{ inputs.mLights } };
        const auto lightOffset{ sizeof( SceneHeader ) + materials.size_bytes() };
        const auto emitterOffset{ lightOffset + lights.size_bytes() };

        // Profiles belong to the material upload, so camera motion never rebuilds diffusion tables.
        eastl::vector<material::BssrdfProfile> profiles{};
        const auto profileBase{ emitterOffset + emitters.size() * sizeof( Emitter ) };
        for ( auto &record: materials ) {
            if ( record.mOpticalProperties.x != as<u32>( material::ShadingModel::eSubsurfaceScattering ) ) {
                continue;
            }
            material::SubsurfaceSettings settings{};
            settings.mIndexOfRefraction = record.mOptical.x;
            settings.mAnisotropy = record.mAbsorption.w;
            settings.mAbsorption = float3{ record.mAbsorption };
            settings.mScattering = float3{ record.mScattering };
            record.mOpticalProperties.z = as<u32>( profileBase + profiles.size() * sizeof( material::BssrdfProfile ) );
            profiles.push_back( material::BuildBssrdfProfile( settings ) );
        }

        // Instance records follow the profiles, rounded up to 16 bytes for float4 loads.
        const auto profileBytes{ profiles.size() * sizeof( material::BssrdfProfile ) };
        const auto instanceOffset{ ( profileBase + profileBytes + 15 ) & ~usize{ 15 } };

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
        };

        for ( const auto* graph: inputs.mGraphPrograms ) {
            next.mGraphPrograms.push_back( *graph );
        }

        AppendSceneBytes( next.mSceneData, &header, sizeof( header ) );
        AppendSceneBytes( next.mSceneData, materials.data(), materials.size_bytes() );
        AppendSceneBytes( next.mSceneData, lights.data(), lights.size_bytes() );
        AppendSceneBytes( next.mSceneData, emitters.data(), emitters.size_bytes() );
        AppendSceneBytes( next.mSceneData, profiles.data(), profileBytes );

        next.mSceneData.resize( instanceOffset );
        AppendSceneBytes( next.mSceneData, next.mInstances.data(), next.mInstances.size() * sizeof( WorldRayTracingData::Instance ) );
    }

    auto RayTracingModule::AppendLightDistribution( GeometryData &next, eastl::span<const Light> lights,
        eastl::span<const Material> materials, eastl::span<const Emitter> emitters ) const -> void {
        // PBRT PowerLightSampler: use emitted-power estimates to select a light,
        // and retain the exact PMF for both next-event estimation and emitter-hit MIS.
        // https://pbr-book.org/4ed/Light_Sources/Light_Sampling#PowerLightSampler
        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };

        // World bounds of every placed shape (vertices are in object space).
        if ( !next.mInstances.empty() ) {
            minimum = next.mWorldMinimum;
            maximum = next.mWorldMaximum;
        }

        constexpr f64 pi{ 3.14159265358979323846 };
        const f64 radius2{ glm::max( glm::dot( maximum - minimum, maximum - minimum ) * .25f, .0001f ) };
        const auto luminance{ []( const float3 &color ) -> f64 {
            return glm::dot( glm::max( color, float3{ 0 } ), float3{ .2126f, .7152f, .0722f } );
        } };
        eastl::vector<f64> powers{};
        for ( const auto &light: lights ) {
            float3 illumination{ float3{ light.mColorIntensity } * light.mColorIntensity.w };
            const bool directional{ light.mPositionType.w == as<f32>( LightType::eDirectional ) };
            const bool spotlight{ light.mPositionType.w == as<f32>( LightType::eSpot ) };

            if ( directional && mViewEffects.mControl.x != 0 &&
                 glm::dot( -glm::normalize( float3{ light.mDirectionRadius } ), float3{ mViewEffects.mAtmosphere.mSunDirection } ) > .9999f ) {
                // Match the explicit atmospheric sun used by the ray shader's light sample.
                illumination = float3{ mViewEffects.mAtmosphere.mSunIlluminance };
            }

            const f64 intensity{ luminance( illumination ) };
            const f64 solidAngle{ directional ? pi * radius2
                                  : spotlight ? 2 * pi * ( 1 - .5 * ( light.mSpot.x + light.mSpot.y ) )
                                              : 4 * pi };
            powers.push_back( glm::max( intensity * solidAngle, 0.0 ) );
        }

        if ( !emitters.empty() ) {
            f64 power{};
            for ( const auto &emitter: emitters ) {
                const auto &material{ materials[next.mInstances[emitter.mInstance].mMaterial] };
                power += pi * emitter.mArea * luminance( GetMaterialEmission( material ) ) * ( IsEmissionTwoSided( material ) ? 2 : 1 );
            }
            powers.push_back( power );
        }

        // Keep the sky slot even when disabled. The shader conditions the distribution
        // on the active light range; a unit-radiance sky is a proposal estimate only.
        powers.push_back( 4 * pi * pi * radius2 );

        // A uniform component gives every active light a nonzero selection probability.
        constexpr f64 uniformWeight{ 0.05 };
        constexpr f64 powerWeight{ 0.95 };

        f64 total{};
        for ( const auto power: powers ) {
            total += power;
        }

        eastl::vector<float2> distribution{};
        f64 cumulative{};
        f32 previousCDF{};

        for ( usize i{}; i < powers.size(); ++i ) {
            cumulative += powerWeight * powers[i] / total + uniformWeight / powers.size();
            const f32 nextCDF{ i + 1 == powers.size() ? 1.f : as<f32>( cumulative ) };
            distribution.emplace_back( nextCDF, nextCDF - previousCDF );
            previousCDF = nextCDF;
        }

        next.mLightDistribution = as<u32>( next.mSceneData.size() );
        AppendSceneBytes( next.mSceneData, distribution.data(), distribution.size() * sizeof( float2 ) );
    }

}// namespace mikoto::renderer
