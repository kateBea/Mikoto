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


#include <meshoptimizer.h>

#include <ankerl/unordered_dense.h>

#include <Core/Profiler.hh>

#include <Graphics/Modules/Geometry/SurfaceVoxels.hh>

namespace mikoto::graphics {

    using namespace core;

    // Samples across the finest voxel, and how many a triangle gets at most.
    static constexpr f32 kSamplesAcross{ 4.0f };
    static constexpr f32 kMostSamples{ 1024.0f };
    static constexpr f32 kCutoutSamples{ 8.0f };// at least, or a cut away leaf would be there whole or not at all

    // A cell's place takes this many bits along each axis.
    static constexpr u32 kPlaceBits{ 21 };
    static constexpr f32 kPlaceOrigin{ static_cast<f32>( 1u << ( kPlaceBits - 1 ) ) };

    // What one triangle covers at most, in squares of a voxel. Surfaces that lie flat in their voxel get larger ones, which
    // overlap their neighbors: otherwise walls would show holes.
    static constexpr f32 kMostCover{ 1.4f };
    static constexpr f32 kFlatGrowth{ 2.0f };

    // Half the width of a texture that a triangle would cover, so that colors don't come from beside a leaf.
    static constexpr f32 kUvReach{ 0.5f };

    static constexpr usize kCorners{ 3 };
    static constexpr usize kClusterSamples{ kVirtualMaxVertices / kCorners };
    static constexpr usize kGroupClusters{ kVirtualMaxClusters * 3 / 4 };
    static constexpr f32 kLevelStep{ 2.0f };

    // How far a triangle may stick out of its voxel, in voxels.
    static constexpr f32 kOverhang{ 1.5f };

    // The cone of a cluster whose triangles face every way.
    static constexpr u32 kNoCone{ 127u << 24 };

    /** Numbers that look random and are the same on every run: a cook has to give the same bytes again. */
    class Randomizer {
    public:
        explicit Randomizer( const u64 seed )
            : mState{ seed } {
        }

        /** @return At least 0 and below 1. */
        MKT_NODISCARD auto Take() -> f32 {
            // Steele and others, "Fast Splittable Pseudorandom Number Generators", 2014: SplitMix64.
            mState += 0x9E3779B97F4A7C15ull;
            auto value{ mState };
            value = ( value ^ ( value >> 30 ) ) * 0xBF58476D1CE4E5B9ull;
            value = ( value ^ ( value >> 27 ) ) * 0x94D049BB133111EBull;
            return static_cast<f32>( ( value ^ ( value >> 31 ) ) >> 40 ) * 0x1p-24f;
        }

    private:
        u64 mState{};
    };

    // The part of a square, or of a voxel's face, that is left open by pieces that lie on it at random falls off
    // exponentially with their area ( Beer and Lambert ).
    MKT_NODISCARD static auto GetCover( const f32 area, const f32 alignment ) -> f32 {
        const auto cover{ kMostCover * ( 1.0f - glm::exp( -area / kMostCover ) ) };
        return cover * ( 1.0f + kFlatGrowth * alignment * alignment * glm::min( area, 1.0f ) );
    }

    MKT_NODISCARD static auto GetTangent( const float3 &normal ) -> float3 {
        const auto other{ glm::abs( normal.y ) < 0.9f ? float3{ 0.0f, 1.0f, 0.0f } : float3{ 1.0f, 0.0f, 0.0f } };
        return glm::normalize( glm::cross( normal, other ) );
    }

    auto MergeSpheres( const eastl::span<const float4> spheres ) -> float4 {
        const auto merged{ meshopt_computeSphereBounds( &spheres.front().x, spheres.size(), sizeof( float4 ), &spheres.front().w, sizeof( float4 ) ) };
        return { merged.center[0], merged.center[1], merged.center[2], merged.radius };
    }

    auto SampleSurface( const ClusterDraft &cluster, const f32 size, const VirtualMeshCutout &cutout, eastl::vector<SurfaceSample> &samples ) -> void {
        const auto spacing{ size / kSamplesAcross };
        Randomizer random{ samples.size() };

        for ( usize first{}; first + kCorners <= cluster.mTriangles.size(); first += kCorners ) {
            const auto &a{ cluster.mVertices[cluster.mTriangles[first]] };
            const auto &b{ cluster.mVertices[cluster.mTriangles[first + 1]] };
            const auto &c{ cluster.mVertices[cluster.mTriangles[first + 2]] };
            const auto normal{ glm::cross( b.mPosition - a.mPosition, c.mPosition - a.mPosition ) };
            const auto area{ glm::length( normal ) * 0.5f };

            if ( !( area > 0.0f ) ) {
                continue;
            }

            const auto uvB{ b.mUv0 - a.mUv0 };
            const auto uvC{ c.mUv0 - a.mUv0 };
            const auto uvArea{ glm::abs( uvB.x * uvC.y - uvB.y * uvC.x ) * 0.5f };
            const auto count{ glm::clamp( glm::ceil( area / ( spacing * spacing ) ), cutout.mIsKept ? kCutoutSamples : 1.0f, kMostSamples ) };

            for ( u32 index{}; index < static_cast<u32>( count ); ++index ) {
                // Even over a triangle: Turk, "Generating Random Points in Triangles", 1990.
                const auto root{ glm::sqrt( random.Take() ) };
                const auto share{ random.Take() };
                const float3 weights{ 1.0f - root, root * ( 1.0f - share ), root * share };
                const auto mix{ [&]( const auto &member ) {
                    return a.*member * weights.x + b.*member * weights.y + c.*member * weights.z;
                } };
                const auto uv0{ mix( &ClusterVertex::mUv0 ) };
                const auto uv1{ mix( &ClusterVertex::mUv1 ) };

                if ( cutout.mIsKept && !cutout.mIsKept( uv0, uv1 ) ) {
                    continue;
                }

                const auto shading{ mix( &ClusterVertex::mNormal ) };
                samples.push_back( SurfaceSample{
                    .mPosition = mix( &ClusterVertex::mPosition ),
                    .mFacing = normal / ( 2.0f * area ),
                    .mNormal = glm::dot( shading, shading ) > 0.0f ? glm::normalize( shading ) : normal / ( 2.0f * area ),
                    .mUv0 = uv0,
                    .mUv1 = uv1,
                    .mColor = mix( &ClusterVertex::mColor ),
                    .mArea = area / count,
                    .mUvStep = glm::sqrt( uvArea / area ),
                } );
            }
        }
    }

    auto MergeSamples( const eastl::span<const SurfaceSample> samples, const f32 size ) -> eastl::vector<SurfaceSample> {
        // Which ways the pieces face, two sides alike: the sum of their normals' outer products.
        struct Voxel {
            usize mKept{};
            f32 mArea{};
            float3 mCenter{};
            float3 mSquares{};
            float3 mProducts{};
        };

        ankerl::unordered_dense::map<u64, Voxel> voxels{};
        Randomizer random{ samples.size() };

        for ( usize index{}; index < samples.size(); ++index ) {
            const auto &sample{ samples[index] };
            const glm::u64vec3 place{ glm::floor( sample.mPosition / size ) + kPlaceOrigin };
            auto &voxel{ voxels[place.x | ( place.y << kPlaceBits ) | ( place.z << ( 2 * kPlaceBits ) )] };
            const auto &n{ sample.mFacing };
            const auto aligned{ sample.mArea * sample.mAlignment };

            voxel.mArea += sample.mArea;
            voxel.mCenter += sample.mPosition * sample.mArea;
            voxel.mSquares += n * n * aligned + ( sample.mArea - aligned ) / 3.0f;
            voxel.mProducts += float3{ n.x * n.y, n.x * n.z, n.y * n.z } * aligned;

            // One of all, by area, without knowing them all beforehand.
            if ( random.Take() * voxel.mArea <= sample.mArea ) {
                voxel.mKept = index;
            }
        }

        eastl::vector<SurfaceSample> merged{};
        merged.reserve( voxels.size() );

        for ( const auto &[place, voxel]: voxels ) {
            // 1 where all normals are parallel, 1/3 where they point everywhere.
            const auto squares{ glm::dot( voxel.mSquares, voxel.mSquares ) + 2.0f * glm::dot( voxel.mProducts, voxel.mProducts ) };
            const auto alignment{ glm::clamp( ( squares / ( voxel.mArea * voxel.mArea ) - 1.0f / 3.0f ) * 1.5f, 0.0f, 1.0f ) };
            auto &sample{ merged.emplace_back( samples[voxel.mKept] ) };
            sample.mArea = voxel.mArea;
            sample.mAlignment = alignment;
            sample.mPosition = glm::mix( sample.mPosition, voxel.mCenter / voxel.mArea, alignment );
        }

        return merged;
    }

    VoxelLevels::VoxelLevels( const f32 size )
        : mSize{ size } {
    }

    auto VoxelLevels::Add( const eastl::span<const SurfaceSample> samples, const u32 group, const float4 &sphere, const f32 error, const f32 size ) -> void {
        Cut( samples, Cluster{
            .mFinerGroup = group,
            .mSphere = { float3{ sphere }, sphere.w + size * kOverhang },
            .mError = error,
            .mSize = size,
        }, mClusters );
    }

    auto VoxelLevels::Cut( const eastl::span<const SurfaceSample> samples, const Cluster &like, eastl::vector<Cluster> &clusters ) -> void {
        eastl::vector<u32> order( samples.size() );

        if ( !samples.empty() ) {
            meshopt_spatialClusterPoints( order.data(), &samples.front().mPosition.x, samples.size(), sizeof( SurfaceSample ), kClusterSamples );
        }

        for ( usize first{}; first < order.size(); first += kClusterSamples ) {
            auto &cluster{ clusters.emplace_back( like ) };

            for ( usize index{ first }; index < eastl::min( first + kClusterSamples, order.size() ); ++index ) {
                cluster.mSamples.push_back( samples[order[index]] );
            }
        }
    }

    auto VoxelLevels::Draw( const Cluster &cluster ) -> ClusterDraft {
        constexpr f32 kTurn{ glm::two_pi<f32>() };
        const auto triangleArea{ 0.75f * glm::sqrt( 3.0f ) };// with corners at a distance of 1
        const auto square{ cluster.mSize * cluster.mSize };
        ClusterDraft draft{
            .mFinerGroup = cluster.mFinerGroup,
            .mCone = kNoCone,
            .mIsSolid = true,
        };

        for ( const auto &sample: cluster.mSamples ) {
            const auto radius{ glm::sqrt( GetCover( sample.mArea / square, sample.mAlignment ) * square / triangleArea ) };
            const auto tangent{ GetTangent( sample.mFacing ) };
            const auto bitangent{ glm::cross( sample.mFacing, tangent ) };
            const auto uvReach{ radius * sample.mUvStep * kUvReach };
            const bool hasUv1{ sample.mUv1 != float2{ 0.0f } };// else none are stored

            for ( usize corner{}; corner < kCorners; ++corner ) {
                const auto angle{ kTurn * static_cast<f32>( corner ) / static_cast<f32>( kCorners ) };
                const float2 direction{ glm::cos( angle ), glm::sin( angle ) };
                draft.mTriangles.push_back( static_cast<ubyte>( draft.mVertices.size() ) );
                draft.mVertices.push_back( ClusterVertex{
                    .mPosition = sample.mPosition + ( tangent * direction.x + bitangent * direction.y ) * radius,
                    .mNormal = sample.mNormal,
                    .mUv0 = sample.mUv0 + direction * uvReach,
                    .mUv1 = hasUv1 ? sample.mUv1 + direction * uvReach : float2{ 0.0f },
                    .mColor = sample.mColor,
                } );
            }
        }

        return draft;
    }

    auto VoxelLevels::Build( const u32 firstGroup, const u32 firstLevel ) -> eastl::vector<GroupDraft> {
        MKT_BEGIN_PROFILER();

        eastl::vector<GroupDraft> groups{};
        auto size{ mSize };

        for ( auto level{ firstLevel }; !mClusters.empty(); ++level, size *= kLevelStep ) {
            eastl::vector<u32> order( mClusters.size() );
            meshopt_spatialClusterPoints( order.data(), &mClusters.front().mSphere.x, mClusters.size(), sizeof( Cluster ), kGroupClusters );

            eastl::vector<Cluster> simpler{};
            const auto firstOfLevel{ groups.size() };
            const auto largerSize{ size * kLevelStep };

            for ( usize first{}; first < order.size(); first += kGroupClusters ) {
                auto &group{ groups.emplace_back() };
                auto error{ largerSize };
                eastl::vector<float4> spheres{};
                eastl::vector<SurfaceSample> samples{};

                for ( usize index{ first }; index < eastl::min( first + kGroupClusters, order.size() ); ++index ) {
                    const auto &cluster{ mClusters[order[index]] };
                    group.mClusters.push_back( Draw( cluster ) );
                    spheres.push_back( cluster.mSphere );
                    samples.insert( samples.end(), cluster.mSamples.begin(), cluster.mSamples.end() );

                    // Never smaller than what it was made from, or both could be drawn.
                    error = eastl::max( error, cluster.mError );
                }

                const auto sphere{ MergeSpheres( spheres ) };
                group.mRecord = VirtualGroup{
                    .mCenter = float3{ sphere },
                    .mRadius = sphere.w,
                    .mError = error,
                    .mLevel = level,
                };

                Cut( MergeSamples( samples, largerSize ), Cluster{
                    .mFinerGroup = firstGroup + static_cast<u32>( groups.size() - 1 ),
                    .mSphere = { float3{ sphere }, sphere.w + largerSize * kOverhang },
                    .mError = error,
                    .mSize = largerSize,
                }, simpler );
            }

            // Nothing stands in for the last ones.
            if ( simpler.size() >= mClusters.size() ) {
                for ( auto index{ firstOfLevel }; index < groups.size(); ++index ) {
                    groups[index].mRecord.mError = FLT_MAX;
                }

                break;
            }

            mClusters = eastl::move( simpler );
        }

        return groups;
    }
}// namespace mikoto::graphics
