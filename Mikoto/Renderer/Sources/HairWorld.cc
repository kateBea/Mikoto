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
#include <limits>

#include <cstring>
#include <random>

#include <EASTL/algorithm.h>
#include <EASTL/hash_map.h>
#include <EASTL/sort.h>

#include <glm/gtc/matrix_inverse.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/SkinningPalette.hh>
#include <Animation/Utility.hh>

#include <Assets/AssetModel.hh>

#include <Core/Profiler.hh>

#include <Memory/HeapAllocator.hh>

#include <Renderer/Core/CommandContext.hh>
#include <Renderer/Core/FrameGraph.hh>
#include <Renderer/Core/FrameGraphResourceManager.hh>
#include <Renderer/Hair/HairWorld.hh>

#include <Scene/Component.hh>
#include <Scene/Wind.hh>
#include <Scene/World.hh>

namespace mikoto::renderer {
    using namespace core;

    // Steps outside this range are clamped: a hitch must not launch the strands, and a frame
    // faster than 240 Hz gains nothing.
    static constexpr f32 kHairMinimumStep{ 1.0f / 240.0f };
    static constexpr f32 kHairMaximumStep{ 1.0f / 30.0f };
    static constexpr f32 kHairMaximumStepRatio{ 2.0f };

    static constexpr f32 kStandardGravity{ 9.81f };

    // Wind acts as linear drag toward the air's velocity, a = k ( w - v ): k is how fast a strand
    // takes up the wind ( 1/s ).
    static constexpr f32 kHairWindDrag{ 3.0f };

    // A root that moves farther than this in one frame was teleported: the groom restarts from
    // its pose instead of stretching across the gap.
    static constexpr f32 kHairTeleportDistance{ 1.0f };

    // Frames a simulated groom keeps moving after its pose or wind last changed: damped strands
    // settle well within this, after which traced strips stop being rewritten and path tracing
    // can accumulate.
    static constexpr u32 kHairSettleFrames{ 300 };

    // Skinned roots search the skinned vertices in a grid of about this many vertices per cell.
    static constexpr u32 kBindVerticesPerCell{ 4 };
    static constexpr u32 kBindMaximumResolution{ 64 };
    static constexpr u32 kSkinInfluences{ 4 };

    // Absorption of the two melanins per unit fibre radius ( d'Eon et al. 2011; PBRT v4, 9.9.6 ).
    static constexpr float3 kEumelaninAbsorption{ 0.419f, 0.697f, 1.37f };
    static constexpr float3 kPheomelaninAbsorption{ 0.187f, 0.4f, 1.05f };
    static constexpr f32 kMinimumReflectance{ 1e-4f };

    // Raster colour: one pass across the fibre at normal incidence covers two radii ( Karis 2016
    // writes the absorption per half pass as a colour, Tp = colour ^ ( 0.5 ... ) ).
    static constexpr f32 kRasterColorPath{ 4.0f };

    static auto CreateStorage( cstr name ) -> eastl::shared_ptr<FGSharedBufferStorage> {
        // Never empty: zero-sized buffers are invalid, and the graph grows these as grooms arrive.
        static constexpr usize kInitialBytes{ 256 };

        auto storage{ eastl::make_shared<FGSharedBufferStorage>() };
        storage->mDescription = rhi::BufferCreateDescription{}
            .SetName( name )
            .SetByteSize( kInitialBytes )
            .SetBufferUsage( rhi::BufferUsageFlagsBits::Structured | rhi::BufferUsageFlagsBits::CopySource | rhi::BufferUsageFlagsBits::CopyDest )
            .SetHeapType( rhi::HeapType::eDeviceLocal );
        return storage;
    }

    static auto CreatePipeline( FrameGraph &graph, eastl::string_view name, eastl::string_view shader ) -> FGPipelineHandle {
        return graph.Create( FGPipelineDescription{}
            .SetName( name )
            .SetPipelineType( rhi::PipelineType::eCompute )
            .PushShader( shader, FGStageType::eCompute ) );
    }

    static auto GetGroupCount( u32 count ) -> u32 {
        return ( count + kHairGroupSize - 1 ) / kHairGroupSize;
    }

    // sigma_a from melanin concentrations ( PBRT v4 HairBxDF::SigmaAFromConcentration ).
    static auto AbsorptionFromMelanin( f32 eumelanin, f32 pheomelanin ) -> float3 {
        return glm::max( eumelanin, 0.0f ) * kEumelaninAbsorption + glm::max( pheomelanin, 0.0f ) * kPheomelaninAbsorption;
    }

    // sigma_a whose multiple scattering reaches colour c for azimuthal roughness beta_n
    // ( Chiang et al. 2016, eq. 9; PBRT v4 HairBxDF::SigmaAFromReflectance ).
    static auto AbsorptionFromColor( const float3 &color, f32 betaN ) -> float3 {
        const f32 b{ betaN };
        const f32 denominator{ 5.969f - 0.215f * b + 2.532f * b * b - 10.73f * b * b * b + 5.574f * b * b * b * b + 0.245f * b * b * b * b * b };
        const float3 logarithm{ glm::log( glm::max( color, float3{ kMinimumReflectance } ) ) / denominator };
        return logarithm * logarithm;
    }

    auto ComputeHairOptics( const scene::GroomAppearance &appearance ) -> HairOptics {
        const f32 betaN{ glm::clamp( appearance.mAzimuthalRoughness, 0.0f, 1.0f ) };
        const float3 absorption{ appearance.mUseColor ? AbsorptionFromColor( appearance.mColor, betaN )
                                                      : AbsorptionFromMelanin( appearance.mEumelanin, appearance.mPheomelanin ) };

        return HairOptics{
            .mAbsorption = absorption,
            .mColor = glm::exp( -kRasterColorPath * absorption ),
            .mTrace = { appearance.mIndexOfRefraction, glm::clamp( appearance.mLongitudinalRoughness, 0.0f, 1.0f ), betaN, glm::radians( appearance.mCuticleTilt ) },
        };
    }

    static auto GetMaximumScale( const float4x4 &transform ) -> f32 {
        return glm::max( glm::length( float3{ transform[0] } ), glm::max( glm::length( float3{ transform[1] } ), glm::length( float3{ transform[2] } ) ) );
    }

    // Root binding: the nearest skinned vertex's strongest influences, found in a grid.
    struct VertexGrid {
        float3 mMinimum{};
        float3 mCell{ 1.0f };
        u32 mResolution{ 1 };
        eastl::vector<u32> mStarts{};
        eastl::vector<u32> mVertices{};

        auto Build( eastl::span<const animation::SkinningVertex> vertices ) -> void {
            float3 minimum{ std::numeric_limits<f32>::max() };
            float3 maximum{ std::numeric_limits<f32>::lowest() };

            for ( const auto &vertex: vertices ) {
                minimum = glm::min( minimum, vertex.mPosition );
                maximum = glm::max( maximum, vertex.mPosition );
            }

            const auto cells{ eastl::max<usize>( vertices.size() / kBindVerticesPerCell, 1 ) };
            mResolution = glm::clamp( as<u32>( std::cbrt( as<f64>( cells ) ) ), 1u, kBindMaximumResolution );
            mMinimum = minimum;
            mCell = glm::max( ( maximum - minimum ) / as<f32>( mResolution ), float3{ std::numeric_limits<f32>::epsilon() } );

            // Counting sort of the vertices by cell.
            const u32 count{ mResolution * mResolution * mResolution };
            mStarts.assign( count + 1, 0 );

            for ( const auto &vertex: vertices ) {
                ++mStarts[GetCell( vertex.mPosition ) + 1];
            }

            for ( u32 cell{}; cell < count; ++cell ) {
                mStarts[cell + 1] += mStarts[cell];
            }

            auto cursor{ mStarts };
            mVertices.resize( vertices.size() );

            for ( u32 index{}; index < vertices.size(); ++index ) {
                mVertices[cursor[GetCell( vertices[index].mPosition )]++] = index;
            }
        }

        MKT_NODISCARD auto GetCoordinates( const float3 &position ) const -> glm::ivec3 {
            return glm::clamp( glm::ivec3{ glm::floor( ( position - mMinimum ) / mCell ) }, glm::ivec3{ 0 }, glm::ivec3{ as<i32>( mResolution ) - 1 } );
        }

        MKT_NODISCARD auto GetCell( const float3 &position ) const -> u32 {
            const auto c{ GetCoordinates( position ) };
            return ( as<u32>( c.z ) * mResolution + as<u32>( c.y ) ) * mResolution + as<u32>( c.x );
        }

        // Rings of cells grow until a vertex is found, then one more ring settles ties across cells.
        MKT_NODISCARD auto FindNearest( eastl::span<const animation::SkinningVertex> vertices, const float3 &position ) const -> u32 {
            const auto centre{ GetCoordinates( position ) };
            u32 best{ ~0u };
            f32 bestDistance{ std::numeric_limits<f32>::max() };
            i32 lastRing{ as<i32>( mResolution ) };

            for ( i32 ring{}; ring <= lastRing; ++ring ) {
                for ( i32 z{ centre.z - ring }; z <= centre.z + ring; ++z ) {
                    for ( i32 y{ centre.y - ring }; y <= centre.y + ring; ++y ) {
                        for ( i32 x{ centre.x - ring }; x <= centre.x + ring; ++x ) {
                            const bool shell{ glm::abs( x - centre.x ) == ring || glm::abs( y - centre.y ) == ring || glm::abs( z - centre.z ) == ring };
                            const bool inside{ x >= 0 && y >= 0 && z >= 0 && x < as<i32>( mResolution ) && y < as<i32>( mResolution ) && z < as<i32>( mResolution ) };

                            if ( !shell || !inside ) {
                                continue;
                            }

                            const u32 cell{ ( as<u32>( z ) * mResolution + as<u32>( y ) ) * mResolution + as<u32>( x ) };

                            for ( u32 slot{ mStarts[cell] }; slot < mStarts[cell + 1]; ++slot ) {
                                const f32 distance{ glm::distance( vertices[mVertices[slot]].mPosition, position ) };

                                if ( distance < bestDistance ) {
                                    bestDistance = distance;
                                    best = mVertices[slot];
                                }
                            }
                        }
                    }
                }

                if ( best != ~0u && lastRing > ring + 1 ) {
                    lastRing = ring + 1;
                }
            }

            return best;
        }
    };

    HairWorld::HairWorld( const scene::World *world )
        : mWorld{ world } {
        for ( u32 index{}; index < kHairStorageCount; ++index ) {
            mStorages[index] = CreateStorage( kHairStorageNames[index] );
        }

        if ( mWorld ) {
            mOrigin = mWorld->GetOrigin();
        }
    }

    auto HairWorld::GetGrooms() const -> const eastl::vector<Groom> & {
        return mGrooms;
    }

    auto HairWorld::FindGroom( u32 entity ) const -> const Groom * {
        for ( const auto &groom: mGrooms ) {
            if ( entt::to_integral( groom.mEntity ) == entity ) {
                return &groom;
            }
        }

        return nullptr;
    }

    auto HairWorld::GetStorage( HairStorage storage ) const -> const eastl::shared_ptr<FGSharedBufferStorage> & {
        return mStorages[static_cast<u32>( storage )];
    }

    auto HairWorld::GetPointCount() const -> u32 {
        return as<u32>( mRest.size() );
    }

    auto HairWorld::GetStrandCount() const -> u32 {
        return as<u32>( mStrands.size() );
    }

    auto HairWorld::GetGuideCount() const -> u32 {
        return as<u32>( mGuides.size() );
    }

    auto HairWorld::Invalidate() -> void {
        mReset = true;
    }

    auto HairWorld::BindRoots( u32 firstFrame, const asset::MeshNode &mesh ) -> void {
        const auto &skin{ mesh.GetSkinningVertices() };
        const eastl::span<const animation::SkinningVertex> vertices{ skin.data(), skin.size() };

        VertexGrid grid{};
        grid.Build( vertices );

        for ( u32 frame{ firstFrame }; frame < mBindingRoots.size(); ++frame ) {
            const auto nearest{ grid.FindNearest( vertices, mBindingRoots[frame] ) };
            RootBinding binding{};

            if ( nearest != ~0u ) {
                // The strongest four of the vertex's eight influences, renormalised.
                const auto &vertex{ vertices[nearest] };
                eastl::array<eastl::pair<f32, u32>, 2 * kSkinInfluences> influences{};

                for ( u32 index{}; index < kSkinInfluences; ++index ) {
                    influences[index] = { vertex.mWeights0[index], vertex.mJoints0[index] };
                    influences[kSkinInfluences + index] = { vertex.mWeights1[index], vertex.mJoints1[index] };
                }

                eastl::sort( influences.begin(), influences.end(), []( const auto &a, const auto &b ) {
                    return a.first > b.first;
                } );

                f32 total{};

                for ( u32 index{}; index < kSkinInfluences; ++index ) {
                    binding.mJoints[index] = influences[index].second;
                    binding.mWeights[index] = glm::max( influences[index].first, 0.0f );
                    total += binding.mWeights[index];
                }

                binding.mWeights = total > 0.0f ? binding.mWeights / total : float4{ 0.0f };
            }

            mBindings[frame] = binding;
        }
    }

    // Capsules from the skin ( the user's choice over a signed distance field: they follow the
    // animation for free ). Each joint's capsule is fitted to the vertices it moves most: their
    // mean, their principal axis by power iteration on the covariance, the axis extent, and a
    // radius at a high percentile of their distance to the axis, so stray vertices do not inflate
    // it. Only capsules within the groom's reach of its roots are kept, nearest first.
    auto HairWorld::BuildCapsules( Groom &groom, const asset::MeshNode &mesh ) -> void {
        static constexpr u32 kMinimumVertices{ 16 };
        static constexpr u32 kPowerIterations{ 16 };
        static constexpr f32 kRadiusPercentile{ .75f };

        groom.mFirstCapsule = as<u32>( mCapsules.size() );
        groom.mCapsuleCount = 0;

        if ( groom.mFrameCount == 0 ) {
            return;
        }

        const auto &skin{ mesh.GetSkinningVertices() };

        // Vertices by their strongest joint.
        eastl::hash_map<u32, eastl::vector<float3>> clusters{};

        for ( const auto &vertex: skin ) {
            u32 joint{ vertex.mJoints0.x };
            f32 strongest{ vertex.mWeights0.x };

            for ( u32 index{}; index < kSkinInfluences; ++index ) {
                if ( vertex.mWeights0[index] > strongest ) {
                    strongest = vertex.mWeights0[index];
                    joint = vertex.mJoints0[index];
                }

                if ( vertex.mWeights1[index] > strongest ) {
                    strongest = vertex.mWeights1[index];
                    joint = vertex.mJoints1[index];
                }
            }

            clusters[joint].push_back( vertex.mPosition );
        }

        // The roots' box in rest space: capsules farther than the reach cannot be touched.
        float3 lower{ std::numeric_limits<f32>::max() };
        float3 upper{ std::numeric_limits<f32>::lowest() };

        for ( u32 frame{ groom.mFirstFrame }; frame < groom.mFirstFrame + groom.mFrameCount; ++frame ) {
            lower = glm::min( lower, mBindingRoots[frame] );
            upper = glm::max( upper, mBindingRoots[frame] );
        }

        const float3 centre{ 0.5f * ( lower + upper ) };
        eastl::vector<eastl::pair<f32, Capsule>> candidates{};

        for ( auto &[joint, points]: clusters ) {
            if ( points.size() < kMinimumVertices ) {
                continue;
            }

            float3 mean{};

            for ( const auto &point: points ) {
                mean += point;
            }

            mean /= as<f32>( points.size() );

            float3x3 covariance{ 0.0f };

            for ( const auto &point: points ) {
                const auto offset{ point - mean };
                covariance += glm::outerProduct( offset, offset );
            }

            float3 axis{ 0.0f, 1.0f, 0.0f };

            for ( u32 iteration{}; iteration < kPowerIterations; ++iteration ) {
                const auto next{ covariance * axis };
                axis = glm::dot( next, next ) > 1e-20f ? glm::normalize( next ) : axis;
            }

            f32 first{ std::numeric_limits<f32>::max() };
            f32 last{ std::numeric_limits<f32>::lowest() };
            eastl::vector<f32> distances{};
            distances.reserve( points.size() );

            for ( const auto &point: points ) {
                const auto along{ glm::dot( point - mean, axis ) };
                first = glm::min( first, along );
                last = glm::max( last, along );
                distances.push_back( glm::length( point - mean - axis * along ) );
            }

            const auto rank{ distances.begin() + as<usize>( kRadiusPercentile * as<f32>( distances.size() - 1 ) ) };
            eastl::nth_element( distances.begin(), rank, distances.end() );
            const auto radius{ *rank };

            // The segment stops a radius short of the cluster's ends, so the caps cover them.
            const auto shrink{ glm::min( radius, 0.5f * ( last - first ) ) };
            const Capsule capsule{
                .mJoint = joint,
                .mA = mean + axis * ( first + shrink ),
                .mB = mean + axis * ( last - shrink ),
                .mRadius = radius,
            };

            // Distance from the capsule to the roots' box, against the reach.
            const auto axisSegment{ capsule.mB - capsule.mA };
            const auto t{ glm::clamp( glm::dot( centre - capsule.mA, axisSegment ) / glm::max( glm::dot( axisSegment, axisSegment ), 1e-12f ), 0.0f, 1.0f ) };
            const auto nearest{ capsule.mA + t * axisSegment };
            const auto gap{ glm::length( glm::max( glm::abs( nearest - centre ) - 0.5f * ( upper - lower ), float3{ 0.0f } ) ) - radius };

            if ( gap <= groom.mReach ) {
                candidates.emplace_back( gap, capsule );
            }
        }

        eastl::sort( candidates.begin(), candidates.end(), []( const auto &a, const auto &b ) {
            return a.first < b.first;
        } );

        for ( u32 index{}; index < candidates.size() && index < kHairMaxCapsules; ++index ) {
            mCapsules.push_back( candidates[index].second );
        }

        groom.mCapsuleCount = as<u32>( mCapsules.size() ) - groom.mFirstCapsule;
    }

    auto HairWorld::BuildLayout( const eastl::vector<Layout> &layout, eastl::span<const asset::MeshNode *const> meshes ) -> void {
        MKT_BEGIN_PROFILER();

        mLayout = layout;
        mGrooms.clear();
        mRest.clear();
        mStrands.clear();
        mGuides.clear();
        mBindings.clear();
        mBindingRoots.clear();
        mCapsules.clear();
        mPreviousTranslations.assign( layout.size(), float3{ std::numeric_limits<f32>::quiet_NaN() } );
        mPreviousTransforms.assign( layout.size(), float4x4{ 0.0f } );
        mSettleFrames.assign( layout.size(), kHairSettleFrames );
        mMaterials.assign( layout.size(), Material{} );
        mLookInputs.assign( layout.size(), u64{} );
        mIsLookDirty.assign( layout.size(), true );

        for ( u32 index{}; index < layout.size(); ++index ) {
            const auto &source{ *layout[index].mSource };
            const u32 strands{ source.GetStrandCount() };
            const u32 points{ source.mPointsPerStrand };

            Groom groom{
                .mEntity = layout[index].mEntity,
                .mSource = layout[index].mSource,
                .mFirstStrand = as<u32>( mStrands.size() ),
                .mStrandCount = strands,
                .mPointsPerStrand = points,
                .mFirstPoint = as<u32>( mRest.size() ),
                .mFirstFrame = as<u32>( mBindings.size() ),
            };
            const u32 firstGuide{ as<u32>( mGuides.size() ) };

            mRest.insert( mRest.end(), source.mPoints.begin(), source.mPoints.end() );

            // Guides first, so a follower can name its guide's frame wherever the guide lies.
            eastl::vector<u32> frames( strands, kHairNoFrame );

            for ( u32 strand{}; strand < strands; ++strand ) {
                const auto &root{ source.mPoints[strand * points] };
                groom.mRootRadius = glm::max( groom.mRootRadius, root.w );

                // The farthest a point reaches from its root bounds where simulation can carry it.
                for ( u32 point{ 1 }; point < points; ++point ) {
                    groom.mReach = glm::max( groom.mReach, glm::distance( float3{ source.mPoints[strand * points + point] }, float3{ root } ) );
                }

                if ( source.mGuides[strand] != strand ) {
                    continue;
                }

                mGuides.push_back( groom.mFirstStrand + strand );

                if ( layout[index].mSkinned ) {
                    frames[strand] = as<u32>( mBindings.size() );
                    mBindings.emplace_back();
                    mBindingRoots.push_back( float3{ root } );
                }
            }

            groom.mGuideCount = as<u32>( mGuides.size() ) - firstGuide;
            groom.mFrameCount = as<u32>( mBindings.size() ) - groom.mFirstFrame;

            if ( layout[index].mSkinned && meshes[index] ) {
                BindRoots( groom.mFirstFrame, *meshes[index] );
                BuildCapsules( groom, *meshes[index] );
            }

            std::minstd_rand random{ index + 1 };
            std::uniform_real_distribution<f32> uniform{ 0.0f, 1.0f };

            for ( u32 strand{}; strand < strands; ++strand ) {
                const u32 guide{ source.mGuides[strand] };
                f32 length{};

                for ( u32 point{ 1 }; point < points; ++point ) {
                    length += glm::distance( float3{ source.mPoints[strand * points + point] }, float3{ source.mPoints[strand * points + point - 1] } );
                }

                mStrands.push_back( HairStrandRecord{
                    .mGroom = index,
                    .mGuide = groom.mFirstStrand + guide,
                    .mFrame = frames[guide],
                    .mLength = length,
                    .mRootUv = strand < source.mRootUVs.size() ? source.mRootUVs[strand] : float2{ 0.0f },
                    .mRandom = uniform( random ),
                } );
            }

            mGrooms.push_back( groom );
        }

        mUploadLayout = true;
        mReset = true;
    }

    auto HairWorld::BuildCards() -> void {
        mCards.clear();
        mCardRest.clear();

        for ( auto &groom: mGrooms ) {
            groom.mFirstCard = as<u32>( mCards.size() );
            groom.mFirstCardPoint = as<u32>( mCardRest.size() / 2 );

            if ( !groom.mCards ) {
                continue;
            }

            for ( const auto &card: groom.mCards->mCards ) {
                mCards.push_back( HairCardRecord{ .mStrand = groom.mFirstStrand + card.mStrand, .mPicture = card.mPicture } );
            }

            for ( usize point{}; point < groom.mCards->mPoints.size(); ++point ) {
                mCardRest.push_back( groom.mCards->mPoints[point] );
                mCardRest.push_back( groom.mCards->mSides[point] );
            }
        }

        mUploadCards = true;
    }

    auto HairWorld::FollowMaterial( const u32 groom, const filesystem::Path &path ) -> const material::SurfaceMaterial * {
        auto &material{ mMaterials[groom] };

        if ( path.GetPath() != material.mPath.GetPath() ) {
            material = { .mPath = path };

            if ( !path.IsEmpty() ) {
                material.mAsset = asset::AssetRegistryService::Get()->Load<asset::Material>( asset::AssetRef<asset::Material>{ path } );
            }
        }

        if ( !material.mSource && material.mAsset ) {
            const auto loaded{ material.mAsset.GetResource() };
            const bool isSurface{ loaded && dynamic_cast<const material::SurfaceMaterial *>( loaded.GetPtr() ) };
            material.mSource = isSurface ? loaded.As<material::SurfaceMaterial>() : material::SurfaceMaterialHandle{};
        }

        return material.mSource.GetPtr();
    }

    // As DecalModule packs them: rows, then the graphs' programs behind them.
    auto HairWorld::UploadMaterials( TransferContext &context, const HairWorldInfo &info ) -> void {
        const auto buffer{ info.Get( HairStorage::eMaterials ) };
        mGraphPayload.Begin();
        mMaterialRows.clear();

        for ( auto &material: mMaterials ) {
            if ( !material.mSource ) {
                continue;
            }

            auto &source{ *material.mSource };
            auto &row{ mMaterialRows.emplace_back( PackMaterialInfo( source ) ) };
            source.RequestTextures();

            if ( !source.GetGraph()->GetProgram().mInstructions.empty() ) {
                row.mGraph = mGraphPayload.Append( context, source.GetGraph()->GetProgram() );
                row.mGraph.mConstantMask &= row.mGraph.mConnectedMask;
            }

            PackMaterialTextures( source, row, [&]( const material::MapType type ) {
                const auto texture{ source.GetTexture( type ) };
                return texture ? static_cast<i32>( context.GetExternalSRV( texture ) ) : kInvalidTextureID;
            } );
            FinishMaterialInfo( row );
        }

        if ( mMaterialRows.empty() ) {
            mUploadedRows.clear();
            return;
        }

        const auto rowBytes{ mMaterialRows.size() * sizeof( MeshMaterialInfo ) };
        const auto programs{ mGraphPayload.Prepare( context, buffer, rowBytes ) };

        for ( auto &row: mMaterialRows ) {
            if ( row.mGraph.mProgram ) {
                row.mGraph.mProgram += programs - 1;
            }
        }

        const bool isChanged{ mGraphPayload.HasChanges() || mUploadedRows.size() != mMaterialRows.size() ||
                              std::memcmp( mUploadedRows.data(), mMaterialRows.data(), rowBytes ) != 0 };

        if ( isChanged ) {
            context.UploadArray( buffer, 0, mMaterialRows );
            mUploadedRows = mMaterialRows;
        }

        mGraphPayload.Upload( context, buffer, rowBytes );

        for ( u32 index{}; index < mGrooms.size(); ++index ) {
            if ( !mGrooms[index].mHasMaterial ) {
                continue;
            }

            // Graphs that follow the time or the place of the hair have no last answer.
            const auto &program{ mMaterials[index].mSource->GetGraph()->GetProgram() };
            mIsLookDirty[index] = mIsLookDirty[index] || isChanged || program.ReadsInput( material::graph::MaterialInput::eTime ) ||
                                  program.ReadsInput( material::graph::MaterialInput::eWorldPosition );
        }
    }

    auto HairWorld::Prepare( FGResourcePreparationContext &context, Blackboard &blackboard ) -> void {
        MKT_BEGIN_PROFILER();
        const memory::AllocationScope memoryOwner{ "Renderer/Hair" };

        mRecords.clear();
        mFrames.clear();

        if ( !mWorld ) {
            return;
        }

        const auto &registry{ mWorld->GetRegistry() };

        // Positions are relative to the origin: when it moves, every groom restarts from its pose.
        if ( mWorld->GetOrigin() != mOrigin ) {
            mOrigin = mWorld->GetOrigin();
            mReset = true;
        }

        struct Source {
            const scene::GroomComponent *mGroom{};
            const scene::TransformComponent *mTransform{};
            const asset::MeshNode *mMesh{};
            u64 mAnimator{};
            asset::GroomCardsHandle mCards{};
        };

        eastl::vector<Layout> layout{};
        eastl::vector<Source> sources{};
        eastl::vector<const asset::MeshNode *> meshes{};

        for ( const auto [entity, tag, transform, component, strands]: registry.view<scene::TagComponent, scene::TransformComponent, scene::GroomComponent, scene::GroomStrands>().each() ) {
            if ( !tag.IsActive() ) {
                continue;
            }

            const auto *mesh{ registry.try_get<scene::MeshComponent>( entity ) };
            const auto &groom{ strands.GetGroom() };

            if ( !groom || !groom->IsValid() ) {
                continue;
            }

            const auto *node{ mesh && mesh->HasMesh() ? mesh->GetMesh() : nullptr };
            const auto *skinned{ registry.try_get<scene::SkinnedMeshRenderer>( entity ) };
            const bool bound{ node && skinned && component.GetSource() == scene::GroomSource::eFur &&
                              !node->GetSkinningVertices().empty() && !node->GetSkinBinding().mJoints.empty() };

            layout.push_back( Layout{ .mEntity = entity, .mSource = groom, .mSkinned = bound } );
            sources.push_back( Source{ .mGroom = &component, .mTransform = &transform, .mMesh = node, .mAnimator = bound ? skinned->GetAnimatorID() : 0, .mCards = strands.GetCards() } );
            meshes.push_back( node );
        }

        const bool sameLayout{ layout.size() == mLayout.size() &&
                               eastl::equal( layout.begin(), layout.end(), mLayout.begin(), []( const Layout &a, const Layout &b ) {
                                   return a.mEntity == b.mEntity && a.mSource == b.mSource && a.mSkinned == b.mSkinned;
                               } ) };

        if ( !sameLayout ) {
            BuildLayout( layout, { meshes.data(), meshes.size() } );
        }

        bool hasNewCards{ !sameLayout };

        for ( usize index{}; index < mGrooms.size(); ++index ) {
            hasNewCards = hasNewCards || mGrooms[index].mCards != sources[index].mCards;
            mGrooms[index].mCards = sources[index].mCards;
        }

        if ( hasNewCards ) {
            BuildCards();
        }

        // Storage follows the layout; contents do not survive growth, so the grooms restart.
        const auto &info{ blackboard.Get<HairWorldInfo>() };
        const u32 points{ eastl::max( GetPointCount(), 1u ) };
        const u32 strands{ eastl::max( GetStrandCount(), 1u ) };
        bool grown{};

        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::eRest ), usize{ points } * sizeof( float4 ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::ePositions ), usize{ points } * sizeof( float4 ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::ePrevious ), usize{ points } * sizeof( float4 ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::ePreviousFrame ), usize{ points } * sizeof( float4 ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::eLooks ), usize{ points } * sizeof( uint2 ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::eStrands ), usize{ strands } * sizeof( HairStrandRecord ) );
        grown |= context.EnsureBufferCapacity( info.Get( HairStorage::eGuides ), usize{ eastl::max( GetGuideCount(), 1u ) } * sizeof( u32 ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eGrooms ), eastl::max<usize>( mGrooms.size(), 1 ) * sizeof( HairGroomRecord ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eFrames ), eastl::max<usize>( mBindings.size(), 1 ) * sizeof( float4x4 ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eDensity ), eastl::max<usize>( mGrooms.size(), 1 ) * kHairDensityWords * sizeof( u32 ) );

        const auto cardPoints{ eastl::max<usize>( mCardRest.size() / 2, 1 ) };
        mUploadCards |= context.EnsureBufferCapacity( info.Get( HairStorage::eCards ), eastl::max<usize>( mCards.size(), 1 ) * sizeof( HairCardRecord ) );
        mUploadCards |= context.EnsureBufferCapacity( info.Get( HairStorage::eCardRest ), cardPoints * 2 * sizeof( float4 ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eCardPositions ), cardPoints * sizeof( float4 ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eCardSides ), cardPoints * sizeof( float4 ) );
        (void)context.EnsureBufferCapacity( info.Get( HairStorage::eCardLooks ), cardPoints * sizeof( uint2 ) );

        if ( grown ) {
            mUploadLayout = true;
            mReset = true;
            mIsLookDirty.assign( mGrooms.size(), true );
        }

        mDensityGrooms = as<u32>( mGrooms.size() );

        const auto &time{ mWorld->GetTime() };
        const f32 step{ time.mDelta > 0.0f ? glm::clamp( time.mDelta, kHairMinimumStep, kHairMaximumStep ) : 0.0f };
        const f32 ratio{ mPreviousStep > 0.0f ? glm::min( step / mPreviousStep, kHairMaximumStepRatio ) : 0.0f };
        mPreviousStep = step > 0.0f ? step : mPreviousStep;

        const auto &wind{ mWorld->GetWindField() };
        eastl::vector<float4x4> palette{};

        // Wind changes only while the world's simulation time runs ( playing or simulating ).
        const bool windAdvances{ time.mSimulationTime != mPreviousSimulationTime };
        mPreviousSimulationTime = time.mSimulationTime;

        u32 materials{};

        for ( u32 index{}; index < mGrooms.size(); ++index ) {
            auto &groom{ mGrooms[index] };
            const auto &source{ sources[index] };
            const auto &component{ *source.mGroom };
            auto appearance{ component.GetAppearance() };
            const auto *material{ FollowMaterial( index, component.GetMaterial() ) };
            groom.mHasMaterial = material != nullptr;

            // Shadows and guides take one color for all: the material's without its textures.
            if ( material ) {
                appearance.mUseColor = true;
                appearance.mColor = material->GetOpenPbr().mBase.mColor * material->GetOpenPbr().mBase.mWeight;
                appearance.mLongitudinalRoughness = material->GetOpenPbr().mSpecular.mRoughness;
            }

            const auto &simulation{ component.GetSimulation() };
            const auto &lod{ component.GetLod() };
            const auto world{ source.mTransform->GetWorldTransform() };
            const f32 scale{ GetMaximumScale( world ) };
            const float3 translation{ world[3] };

            // Skinned root frames: the entity's pose times the linear blend of the bound joints.
            const auto *animator{ source.mAnimator != 0 ? mWorld->GetAnimation().Find( source.mAnimator ) : nullptr };
            bool posed{};

            if ( animator && source.mMesh ) {
                const auto &binding{ source.mMesh->GetSkinBinding() };
                const auto &pose{ animator->GetJointModelMatrices( binding.mRigIndex ) };
                palette.assign( binding.mJoints.size(), float4x4{ 1.0f } );
                posed = animation::BuildSkinningPalette( binding, { pose.data(), pose.size() }, { palette.data(), palette.size() } );
            }

            float3 minimum{ std::numeric_limits<f32>::max() };
            float3 maximum{ std::numeric_limits<f32>::lowest() };

            for ( u32 frame{ groom.mFirstFrame }; frame < groom.mFirstFrame + groom.mFrameCount; ++frame ) {
                float4x4 blended{ 0.0f };
                const auto &binding{ mBindings[frame] };

                for ( u32 influence{}; influence < kSkinInfluences && posed; ++influence ) {
                    if ( binding.mJoints[influence] < palette.size() ) {
                        blended += palette[binding.mJoints[influence]] * binding.mWeights[influence];
                    }
                }

                const auto rootFrame{ posed ? world * blended : world };
                const float3 root{ rootFrame * float4{ mBindingRoots[frame], 1.0f } };
                minimum = glm::min( minimum, root );
                maximum = glm::max( maximum, root );
                mFrames.push_back( rootFrame );
            }

            // Unskinned: the rest box in the entity's pose. Either way, every point stays within
            // its strand's reach of the root.
            if ( groom.mFrameCount == 0 ) {
                const auto &rest{ *groom.mSource };

                for ( u32 corner{}; corner < 8; ++corner ) {
                    const float3 local{ corner & 1 ? rest.mMaximum.x : rest.mMinimum.x, corner & 2 ? rest.mMaximum.y : rest.mMinimum.y,
                        corner & 4 ? rest.mMaximum.z : rest.mMinimum.z };
                    const float3 point{ world * float4{ local, 1.0f } };
                    minimum = glm::min( minimum, point );
                    maximum = glm::max( maximum, point );
                }
            }

            const f32 reach{ ( groom.mReach + groom.mRootRadius ) * scale };
            groom.mMinimum = minimum - reach;
            groom.mMaximum = maximum + reach;

            // A jump restarts this groom; so does a new layout or a lost buffer.
            const bool teleported{ !glm::all( glm::isnan( mPreviousTranslations[index] ) ) &&
                                   glm::distance( mPreviousTranslations[index], translation ) > kHairTeleportDistance };
            const bool reset{ mReset || teleported || glm::any( glm::isnan( mPreviousTranslations[index] ) ) };
            mPreviousTranslations[index] = translation;

            const auto optics{ ComputeHairOptics( appearance ) };
            const float3 absorption{ optics.mAbsorption };

            groom.mIsReset = reset;

            // Without a material every point looks alike, and changes with the appearance alone.
            const auto look{ component.GetRevision() * 2 + ( material ? 1 : 0 ) };
            mIsLookDirty[index] = mIsLookDirty[index] || look != mLookInputs[index];
            mLookInputs[index] = look;

            groom.mAbsorption = absorption;
            groom.mColor = optics.mColor;
            groom.mTraceMaterial = optics.mTrace;
            groom.mStrandPixels = lod.mEnabled ? lod.mStrandPixels : 0.0f;
            groom.mMinimumFraction = lod.mEnabled ? glm::clamp( lod.mMinimumFraction, 0.0f, 1.0f ) : 1.0f;
            groom.mWorldRootRadius = groom.mRootRadius * scale;
            groom.mCardScreenSize = component.GetCards().mEnabled ? component.GetCards().mScreenSize : 0.0f;

            const auto size{ groom.mSource->mMaximum - groom.mSource->mMinimum };
            groom.mHeight = glm::max( size.x, glm::max( size.y, size.z ) ) * scale;

            // A hair cap collides with its head unless a radius is given.
            const f32 collisionRadius{ simulation.mCollisionRadius > 0.0f ? simulation.mCollisionRadius
                                       : component.GetSource() == scene::GroomSource::eHairCap ? component.GetCapRadius()
                                                                                                : 0.0f };
            const float3 centre{ world * float4{ 0.0f, 0.0f, 0.0f, 1.0f } };
            const float3 air{ wind.Sample( centre ) * glm::max( simulation.mWind, 0.0f ) };

            u32 flags{};
            flags |= simulation.mEnabled ? kHairSimulateBit : 0u;
            flags |= reset ? kHairResetBit : 0u;

            // Whether the strands can move this frame: a new pose, a skinned animation, a running
            // wind, or a simulated groom still settling after one of those.
            const bool repositioned{ world != mPreviousTransforms[index] || groom.mFrameCount > 0 };
            const bool windy{ simulation.mEnabled && windAdvances && glm::dot( air, air ) > 0.0f };

            if ( reset || repositioned || windy ) {
                mSettleFrames[index] = simulation.mEnabled ? kHairSettleFrames : 1u;
            }
            else if ( mSettleFrames[index] > 0 ) {
                --mSettleFrames[index];
            }

            groom.mMoving = mSettleFrames[index] > 0;
            mPreviousTransforms[index] = world;

            // Body capsules follow their joints: rest ends through the joint's skinning matrix.
            u32 capsules{};
            eastl::array<float4, kHairMaxCapsules * 2> capsuleEnds{};

            for ( u32 capsule{ groom.mFirstCapsule }; posed && capsule < groom.mFirstCapsule + groom.mCapsuleCount; ++capsule ) {
                const auto &body{ mCapsules[capsule] };

                if ( body.mJoint >= palette.size() ) {
                    continue;
                }

                const auto skinning{ world * palette[body.mJoint] };
                capsuleEnds[2 * capsules] = float4{ float3{ skinning * float4{ body.mA, 1.0f } }, body.mRadius * scale };
                capsuleEnds[2 * capsules + 1] = float4{ float3{ skinning * float4{ body.mB, 1.0f } }, 0.0f };
                ++capsules;
            }

            mRecords.push_back( HairGroomRecord{
                .mTransform = world,
                .mBoundsMinimum = { groom.mMinimum, 0.0f },
                .mBoundsMaximum = { groom.mMaximum, 0.0f },
                .mAbsorption = { absorption, appearance.mIndexOfRefraction },
                .mRoughness = { optics.mTrace.y, optics.mTrace.z, optics.mTrace.w, 0.0f },
                .mSimulation = { glm::clamp( simulation.mDamping, 0.0f, 1.0f ), glm::clamp( simulation.mLocalStiffness, 0.0f, 1.0f ),
                    glm::clamp( simulation.mGlobalStiffness, 0.0f, 1.0f ), simulation.mGravity * kStandardGravity },
                .mCollision = { centre, collisionRadius * scale },
                .mWind = { air, kHairWindDrag },
                .mStep = { step, ratio, as<f32>( time.mSimulationTime ), 0.0f },
                .mColor = { groom.mColor, 0.0f },
                .mLayout = { groom.mFirstStrand, groom.mStrandCount, groom.mPointsPerStrand, groom.mFirstPoint },
                .mOptions = { flags, eastl::max( simulation.mIterations, 1u ), index * kHairDensityWords, capsules },
                .mMaterial = { material ? materials++ : kHairNoMaterial, 0u, 0u, 0u },
            } );

            eastl::copy( capsuleEnds.begin(), capsuleEnds.end(), mRecords.back().mCapsules );
        }

        mReset = false;
    }

    auto HairWorld::RegisterWorldGraph( FrameGraph &graph ) -> void {
        auto &info{ graph.GetOrCreate<HairWorldInfo>() };

        for ( u32 index{}; index < kHairStorageCount; ++index ) {
            info.mBuffers[index] = graph.ImportBuffer( kHairStorageNames[index], [this, index] {
                return mStorages[index];
            } );
        }

        info.mSimulatePipeline = CreatePipeline( graph, "Hair_SimulatePipeline", "HairSimulate_Comp.slang" );
        info.mFollowPipeline = CreatePipeline( graph, "Hair_FollowPipeline", "HairFollow_Comp.slang" );
        info.mDensityPipeline = CreatePipeline( graph, "Hair_DensityPipeline", "HairDensity_Comp.slang" );
        info.mLookPipeline = CreatePipeline( graph, "Hair_LookPipeline", "HairLook_Comp.slang" );
        info.mCardPipeline = CreatePipeline( graph, "Hair_CardPipeline", "HairCards_Comp.slang" );
        info.mSampler = graph.Create( FGSamplerDescription{}
            .SetName( "Hair_Sampler" )
            .SetFilter( rhi::SamplerFilter::eLinear )
            .SetWrap( rhi::SamplerWrapMode::eRepeat ) );

        // Matches HairParameters in base/Hair_Types.slang.
        struct Parameters {
            u64 mRest{};
            u64 mPositions{};
            u64 mPrevious{};
            u64 mStrands{};
            u64 mGuides{};
            u64 mGrooms{};
            u64 mFrames{};
            u64 mDensity{};
            u32 mCount{};
            u32 mDispatchWidth{};
            u32 mMode{};
            u32 mPadding{};
        };

        // HairDensity_Comp modes.
        static constexpr u32 kDensityClear{ 0 };
        static constexpr u32 kDensitySplat{ 1 };
        static constexpr u32 kDensityBounds{ 2 };

        // Large dispatches fold into two dimensions under the per-axis group limit.
        static constexpr u32 kMaximumGroupsPerAxis{ 65535 };

        const auto parameters{ []( ComputeContext &context, const HairWorldInfo &data, u32 count, u32 mode ) -> Parameters {
            const u32 groups{ GetGroupCount( count ) };
            return Parameters{
                .mRest = context.GetAddress( data.Get( HairStorage::eRest ) ),
                .mPositions = context.GetAddress( data.Get( HairStorage::ePositions ) ),
                .mPrevious = context.GetAddress( data.Get( HairStorage::ePrevious ) ),
                .mStrands = context.GetAddress( data.Get( HairStorage::eStrands ) ),
                .mGuides = context.GetAddress( data.Get( HairStorage::eGuides ) ),
                .mGrooms = context.GetAddress( data.Get( HairStorage::eGrooms ) ),
                .mFrames = context.GetAddress( data.Get( HairStorage::eFrames ) ),
                .mDensity = context.GetAddress( data.Get( HairStorage::eDensity ) ),
                .mCount = count,
                .mDispatchWidth = eastl::min( groups, kMaximumGroupsPerAxis ) * kHairGroupSize,
                .mMode = mode,
            };
        } };

        const auto dispatch{ []( ComputeContext &context, u32 count ) {
            const u32 groups{ GetGroupCount( count ) };
            const u32 groupsX{ eastl::min( groups, kMaximumGroupsPerAxis ) };
            context.Dispatch( groupsX, ( groups + groupsX - 1 ) / groupsX, 1 );
        } };

        using enum HairStorage;

        graph.AddTask( FGTask::Transfer( "Hair_Upload", kPassGroup )
            .CopyDestination( info.Get( eRest ) )
            .CopyDestination( info.Get( eStrands ) )
            .CopyDestination( info.Get( eGuides ) )
            .CopyDestination( info.Get( eGrooms ) )
            .CopyDestination( info.Get( eFrames ) )
            .CopyDestination( info.Get( eMaterials ) )
            .CopyDestination( info.Get( eCards ) )
            .CopyDestination( info.Get( eCardRest ) )
            .Executes( [this]( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<HairWorldInfo>() };

                if ( mUploadLayout && !mRest.empty() ) {
                    context.UploadArray( data.Get( eRest ), 0, mRest );
                    context.UploadArray( data.Get( eStrands ), 0, mStrands );

                    if ( !mGuides.empty() ) {
                        context.UploadArray( data.Get( eGuides ), 0, mGuides );
                    }

                    mUploadLayout = false;
                }

                if ( !mRecords.empty() ) {
                    context.UploadArray( data.Get( eGrooms ), 0, mRecords );
                }

                if ( !mFrames.empty() ) {
                    context.UploadArray( data.Get( eFrames ), 0, mFrames );
                }

                if ( mUploadCards && !mCards.empty() ) {
                    context.UploadArray( data.Get( eCards ), 0, mCards );
                    context.UploadArray( data.Get( eCardRest ), 0, mCardRest );
                }

                mUploadCards = false;
                UploadMaterials( context, data );
            } ) );

        // Before anything moves: what the strands' motion is measured from.
        graph.AddTask( FGTask::Transfer( "Hair_KeepPositions", kPassGroup )
            .CopySource( info.Get( ePositions ) )
            .CopyDestination( info.Get( ePreviousFrame ) )
            .RunsWhen( [this] { return !mRecords.empty(); } )
            .Executes( []( TransferContext &context, Blackboard &blackboard ) {
                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.CopyBuffer( data.Get( ePositions ), data.Get( ePreviousFrame ) );
            } ) );

        graph.AddTask( FGTask::Compute( "Hair_Simulate", kPassGroup )
            .Reads( info.Get( eRest ) )
            .Reads( info.Get( eStrands ) )
            .Reads( info.Get( eGuides ) )
            .Reads( info.Get( eGrooms ) )
            .Reads( info.Get( eFrames ) )
            .ReadsWrites( info.Get( ePositions ) )
            .ReadsWrites( info.Get( ePrevious ) )
            .RunsWhen( [this] { return GetGuideCount() != 0 && !mRecords.empty(); } )
            .Executes( [this, parameters, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                const u32 guides{ GetGuideCount() };

                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mSimulatePipeline );
                context.SetParameters( parameters( context, data, guides, 0 ) );
                dispatch( context, guides );
            } ) );

        graph.AddTask( FGTask::Compute( "Hair_Follow", kPassGroup )
            .Reads( info.Get( eRest ) )
            .Reads( info.Get( eStrands ) )
            .Reads( info.Get( eGrooms ) )
            .Reads( info.Get( eFrames ) )
            .ReadsWrites( info.Get( ePositions ) )
            .RunsWhen( [this] { return GetStrandCount() != 0 && !mRecords.empty(); } )
            .Executes( [this, parameters, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                const u32 strands{ GetStrandCount() };

                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mFollowPipeline );
                context.SetParameters( parameters( context, data, strands, 0 ) );
                dispatch( context, strands );
            } ) );

        graph.AddTask( FGTask::Compute( "Hair_Look", kPassGroup )
            .Reads( info.Get( ePositions ) )
            .Reads( info.Get( eStrands ) )
            .Reads( info.Get( eGrooms ) )
            .Reads( info.Get( eMaterials ) )
            .Writes( info.Get( eLooks ) )
            .RunsWhen( [this] { return !mRecords.empty() && eastl::find( mIsLookDirty.begin(), mIsLookDirty.end(), true ) != mIsLookDirty.end(); } )
            .Executes( [this, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                // Matches HairLookParameters in HairLook_Comp.slang.
                struct LookParameters {
                    u64 mPositions{};
                    u64 mStrands{};
                    u64 mGrooms{};
                    u64 mMaterials{};
                    u64 mLooks{};
                    u32 mGroom{};
                    u32 mCount{};
                    u32 mDispatchWidth{};
                    u32 mSampler{};
                    f32 mTime{};
                    u32 mPadding{};
                };
                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mLookPipeline );

                for ( u32 index{}; index < mGrooms.size(); ++index ) {
                    if ( !mIsLookDirty[index] ) {
                        continue;
                    }

                    mIsLookDirty[index] = false;
                    ++mGrooms[index].mLookRevision;
                    const u32 count{ mGrooms[index].mStrandCount * mGrooms[index].mPointsPerStrand };
                    context.SetParameters( LookParameters{
                        .mPositions = context.GetAddress( data.Get( ePositions ) ),
                        .mStrands = context.GetAddress( data.Get( eStrands ) ),
                        .mGrooms = context.GetAddress( data.Get( eGrooms ) ),
                        .mMaterials = context.GetAddress( data.Get( eMaterials ) ),
                        .mLooks = context.GetAddress( data.Get( eLooks ) ),
                        .mGroom = index,
                        .mCount = count,
                        .mDispatchWidth = eastl::min( GetGroupCount( count ), kMaximumGroupsPerAxis ) * kHairGroupSize,
                        .mSampler = context.GetSampler( data.mSampler ),
                        .mTime = static_cast<f32>( mWorld->GetTime().mPreviewTime ),
                    } );
                    dispatch( context, count );
                }
            } ) );

        auto cards{ FGTask::Compute( "Hair_Cards", kPassGroup ) };

        for ( const auto storage: { ePositions, eRest, eStrands, eGrooms, eFrames, eLooks, eCards, eCardRest } ) {
            cards.Reads( info.Get( storage ) );
        }

        for ( const auto storage: { eCardPositions, eCardSides, eCardLooks } ) {
            cards.Writes( info.Get( storage ) );
        }

        graph.AddTask( cards.RunsWhen( [this] { return !mRecords.empty() && !mCards.empty(); } )
            .Executes( [this, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                // Matches HairCardParameters in HairCards_Comp.slang.
                struct CardParameters {
                    u64 mPositions{};
                    u64 mRest{};
                    u64 mStrands{};
                    u64 mGrooms{};
                    u64 mFrames{};
                    u64 mLooks{};
                    u64 mCards{};
                    u64 mCardRest{};
                    u64 mCardPositions{};
                    u64 mCardSides{};
                    u64 mCardLooks{};
                    u32 mGroom{};
                    u32 mPoints{};
                    u32 mCount{};
                    u32 mDispatchWidth{};
                };
                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mCardPipeline );

                for ( u32 index{}; index < mGrooms.size(); ++index ) {
                    const auto &groom{ mGrooms[index] };

                    if ( !groom.mCards ) {
                        continue;
                    }

                    const auto count{ as<u32>( groom.mCards->mPoints.size() ) };
                    const u64 first{ groom.mFirstCardPoint };
                    context.SetParameters( CardParameters{
                        .mPositions = context.GetAddress( data.Get( ePositions ) ),
                        .mRest = context.GetAddress( data.Get( eRest ) ),
                        .mStrands = context.GetAddress( data.Get( eStrands ) ),
                        .mGrooms = context.GetAddress( data.Get( eGrooms ) ),
                        .mFrames = context.GetAddress( data.Get( eFrames ) ),
                        .mLooks = context.GetAddress( data.Get( eLooks ) ),
                        .mCards = context.GetAddress( data.Get( eCards ) ) + u64{ groom.mFirstCard } * sizeof( HairCardRecord ),
                        .mCardRest = context.GetAddress( data.Get( eCardRest ) ) + first * 2 * sizeof( float4 ),
                        .mCardPositions = context.GetAddress( data.Get( eCardPositions ) ) + first * sizeof( float4 ),
                        .mCardSides = context.GetAddress( data.Get( eCardSides ) ) + first * sizeof( float4 ),
                        .mCardLooks = context.GetAddress( data.Get( eCardLooks ) ) + first * sizeof( uint2 ),
                        .mGroom = index,
                        .mPoints = groom.mCards->mPointsPerCard,
                        .mCount = count,
                        .mDispatchWidth = eastl::min( GetGroupCount( count ), kMaximumGroupsPerAxis ) * kHairGroupSize,
                    } );
                    dispatch( context, count );
                }
            } ) );

        graph.AddTask( FGTask::Compute( "Hair_DensityClear", kPassGroup )
            .Writes( info.Get( eDensity ) )
            .RunsWhen( [this] { return mDensityGrooms != 0 && !mRecords.empty(); } )
            .Executes( [this, parameters, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                const u32 words{ mDensityGrooms * kHairDensityWords };

                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mDensityPipeline );
                context.SetParameters( parameters( context, data, words, kDensityClear ) );
                dispatch( context, words );
            } ) );

        // Each groom's box around its strands as they are this frame, before the splat fills it.
        graph.AddTask( FGTask::Compute( "Hair_DensityBounds", kPassGroup )
            .Reads( info.Get( ePositions ) )
            .Reads( info.Get( eStrands ) )
            .Reads( info.Get( eGrooms ) )
            .ReadsWrites( info.Get( eDensity ) )
            .RunsWhen( [this] { return GetStrandCount() != 0 && !mRecords.empty(); } )
            .Executes( [this, parameters, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                const u32 strands{ GetStrandCount() };

                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mDensityPipeline );
                context.SetParameters( parameters( context, data, strands, kDensityBounds ) );
                dispatch( context, strands );
            } ) );

        graph.AddTask( FGTask::Compute( "Hair_DensitySplat", kPassGroup )
            .Reads( info.Get( ePositions ) )
            .Reads( info.Get( eStrands ) )
            .Reads( info.Get( eGrooms ) )
            .ReadsWrites( info.Get( eDensity ) )
            .RunsWhen( [this] { return GetStrandCount() != 0 && !mRecords.empty(); } )
            .Executes( [this, parameters, dispatch]( ComputeContext &context, Blackboard &blackboard ) {
                const u32 strands{ GetStrandCount() };

                const auto &data{ blackboard.Get<HairWorldInfo>() };
                context.Bind( data.mDensityPipeline );
                context.SetParameters( parameters( context, data, strands, kDensitySplat ) );
                dispatch( context, strands );
            } ) );
    }

}// namespace mikoto::renderer
