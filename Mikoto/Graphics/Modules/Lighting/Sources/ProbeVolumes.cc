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

#include <cstring>

#include <ankerl/unordered_dense.h>

#include <glm/gtc/packing.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>

#include <Filesystem/File.hh>
#include <Filesystem/FileSystem.hh>

#include <Graphics/Core/RenderSystem.hh>
#include <Graphics/Core/WorldRenderState.hh>
#include <Graphics/Modules/Lighting/ProbeVolumes.hh>

#include <Logging/Logger.hh>

#include <Memory/BufferSpan.hh>

#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/ProbeVolumeComponent.hh>
#include <Scene/World.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace core;
    using namespace rhi;

    // =================================================
    // The volumes of a world
    // =================================================

    auto ProbeVolumeBake::GetProgress() const -> f32 {
        const auto probes{ static_cast<f32>( eastl::max<usize>( mPositions.size(), 1 ) ) };
        return ( static_cast<f32>( mRays ) + static_cast<f32>( mNextProbe ) / probes * static_cast<f32>( kProbeRaysPerFrame ) ) / static_cast<f32>( kProbeRays );
    }

    auto ProbeVolumeBake::IsTraced() const -> bool {
        return mRays >= kProbeRays;
    }

    ProbeVolumeWorld::ProbeVolumeWorld( WorldRenderState & ) {
    }

    auto ProbeVolumeWorld::Load( const u64 volume, const ProbeVolumeFile &file ) -> bool {
        MKT_BEGIN_PROFILER();

        auto baked{ ReadProbeVolume( file ) };

        if ( !baked ) {
            return false;
        }

        Publish( volume, eastl::move( *baked ) );
        SetState( volume, ProbeVolumeState::eSaved );
        return true;
    }

    auto ProbeVolumeWorld::Publish( const u64 volume, BakedProbeVolume baked ) -> void {
        auto &device{ *RenderSystem::Get().GetGpuDevice() };
        asset::TextureUploader uploads{ device };
        const auto textures{ CreateProbeVolumeTextures( device, uploads, baked ) };
        uploads.Submit();

        // The GPU Device has the texels now.
        baked.mIndex = {};
        baked.mColors = {};
        baked.mSky = {};
        baked.mValidity = {};
        mVolumes[volume] = Volume{
            .mBaked = eastl::move( baked ),
            .mTextures = textures,
            .mUpload = uploads.GetLastSubmission(),
        };
    }

    auto ProbeVolumeWorld::Bake( ProbeVolumeBakeRequest request ) -> void {
        eastl::erase_if( mBakes, [&request]( const ProbeVolumeBake &bake ) {
            return bake.mRequest.mVolume == request.mVolume;
        } );

        SetState( request.mVolume, ProbeVolumeState::eBaking );
        auto &bake{ mBakes.emplace_back() };
        bake.mPositions.reserve( request.mLayout.mProbes.size() );

        for ( usize probe{}; probe < request.mLayout.mProbes.size(); ++probe ) {
            bake.mPositions.push_back( float4{ request.mDescription.ToWorld( request.mLayout.GetPosition( probe ) ), 1.0f } );
        }

        bake.mRequest = eastl::move( request );
    }

    auto ProbeVolumeWorld::FinishBake( const eastl::span<const ProbeBakeSum> sums ) -> void {
        if ( mBakes.empty() ) {
            return;
        }

        auto request{ eastl::move( mBakes.front().mRequest ) };
        mBakes.pop_front();
        eastl::vector<ProbeBakeSum> found( sums.begin(), sums.end() );

        // Sorting the probes into textures and writing them takes a while: a worker does it.
        threading::TaskService::Get()->ExecuteWorkerTask( [alive = eastl::weak_ptr<bool>{ mAlive }, this, request = eastl::move( request ), found = eastl::move( found )]() {
            auto baked{ eastl::make_shared<BakedProbeVolume>( MakeProbeVolume( request.mLayout, found ) ) };
            const bool isSaved{ WriteProbeVolume( request.mFile, *baked ) };

            threading::TaskService::Get()->PushMainThreadTask( [alive, this, volume = request.mVolume, baked, isSaved]() {
                if ( !alive.lock() || GetState( volume ) != ProbeVolumeState::eBaking ) {
                    return;
                }

                Publish( volume, eastl::move( *baked ) );
                SetState( volume, isSaved ? ProbeVolumeState::eSaved : ProbeVolumeState::eMissing );
            } );
        } );
    }

    auto ProbeVolumeWorld::SetState( const u64 volume, const ProbeVolumeState state ) -> void {
        mStates[volume] = state;

        if ( state == ProbeVolumeState::eOutOfDate || state == ProbeVolumeState::eMissing ) {
            mVolumes.erase( volume );
        }
    }

    auto ProbeVolumeWorld::Retain( const eastl::span<const u64> volumes ) -> void {
        const auto isGone{ [&volumes]( const u64 volume ) {
            return eastl::find( volumes.begin(), volumes.end(), volume ) == volumes.end();
        } };

        std::erase_if( mVolumes, [&isGone]( const auto &entry ) {
            return isGone( entry.first );
        } );
        std::erase_if( mStates, [&isGone]( const auto &entry ) {
            return isGone( entry.first );
        } );
        eastl::erase_if( mBakes, [&isGone]( const ProbeVolumeBake &bake ) {
            return isGone( bake.mRequest.mVolume );
        } );
    }

    auto ProbeVolumeWorld::GetBake() -> ProbeVolumeBake * {
        return mBakes.empty() ? nullptr : &mBakes.front();
    }

    auto ProbeVolumeWorld::GetState( const u64 volume ) const -> ProbeVolumeState {
        const auto found{ mStates.find( volume ) };
        return found != mStates.end() ? found->second : ProbeVolumeState::eMissing;
    }

    auto ProbeVolumeWorld::Find( const u64 volume ) const -> const Volume * {
        const auto found{ mVolumes.find( volume ) };
        return found != mVolumes.end() && found->second.mUpload.IsReached() ? &found->second : nullptr;
    }

    // =================================================
    // What they see
    // =================================================

    auto GetProbeVolumeDescription( const scene::ProbeVolumeComponent &volume, const float4x4 &transform ) -> ProbeVolumeDescription {
        ProbeVolumeDescription description{
            .mSpacing = volume.mSpacing,
            .mLevels = volume.mLevels,
        };

        for ( i32 axis{}; axis < 3; ++axis ) {
            const float3 column{ transform[axis] };
            const f32 scale{ glm::length( column ) };
            description.mSize[axis] = volume.mSize[axis] * scale;

            if ( scale > 0.0f ) {
                description.mAxes[axis] = column / scale;
            }
        }

        description.mSize = glm::max( description.mSize, float3{ scene::kProbeVolumeMinSize } );
        description.mCorner = float3{ transform[3] } - description.mAxes * ( description.mSize * 0.5f );
        return description;
    }

    auto GetProbeVolumes( const scene::World &world ) -> eastl::vector<PlacedProbeVolume> {
        MKT_BEGIN_PROFILER();

        eastl::vector<PlacedProbeVolume> placed{};
        const auto *probes{ world.GetRenderState()->FindExtension<ProbeVolumeWorld>() };

        if ( !probes ) {
            return placed;
        }

        for ( const auto [entity, volume, transform, tag]:
            world.GetRegistry().view<scene::ProbeVolumeComponent, scene::TransformComponent, scene::TagComponent>().each() ) {
            const auto *found{ tag.IsActive() ? probes->Find( static_cast<u64>( tag.GetGuid() ) ) : nullptr };

            if ( !found ) {
                continue;
            }

            const auto description{ GetProbeVolumeDescription( volume, transform.GetWorldTransform() ) };
            placed.push_back( PlacedProbeVolume{
                .mShape = found->mBaked.GetShape( description, volume.mBlendDistance ),
                .mTextures = found->mTextures,
                .mCenter = description.ToWorld( description.mSize * 0.5f ),
                .mCubicMeters = description.mSize.x * description.mSize.y * description.mSize.z,
            } );
        }

        eastl::sort( placed.begin(), placed.end(), []( const PlacedProbeVolume &left, const PlacedProbeVolume &right ) {
            return left.mCubicMeters < right.mCubicMeters;
        } );
        return placed;
    }

    // =================================================
    // Filling them
    // =================================================

    // "MKPV" read as a little-endian integer.
    static constexpr u32 kFileMagic{ 0x56504B4Du };
    static constexpr u32 kFileVersion{ 1 };

    // The index names a brick's place with a byte per axis, and an edge of 243 finest bricks holds five levels.
    static constexpr u32 kMostBricksPerAxis{ 243 };
    // Past this a volume uses wider bricks everywhere.
    static constexpr usize kMostBricks{ 40000 };
    static constexpr u32 kAtlasBricks{ 32 };// along x and y

    static constexpr u32 kStepsPerBrick{ kProbeBrickSide - 1 };
    static constexpr f32 kUsefulValidity{ 0.5f };
    static constexpr u32 kFillPasses{ 3 };
    static constexpr u32 kIndexChannels{ 4 };

    auto ProbeVolumeDescription::ToLocal( const float3 &position ) const -> float3 {
        return glm::transpose( mAxes ) * ( position - mCorner );
    }

    auto ProbeVolumeDescription::ToWorld( const float3 &local ) const -> float3 {
        return mCorner + mAxes * local;
    }

    auto ProbeLayout::GetPosition( const usize probe ) const -> float3 {
        return float3{ mProbes[probe] } * ( mBrickSize / static_cast<f32>( kStepsPerBrick ) );
    }

    static auto GetLevelWidth( const u32 level ) -> u32 {
        u32 width{ 1 };

        for ( u32 step{}; step < level; ++step ) {
            width *= kProbeLevelScale;
        }

        return width;
    }

    // One number per place, for maps: 21 bits an axis.
    static auto GetPlaceKey( const glm::uvec3 place ) -> u64 {
        return u64{ place.x } | u64{ place.y } << 21 | u64{ place.z } << 42;
    }

    ProbeLayoutBuilder::ProbeLayoutBuilder( const ProbeVolumeDescription &description )
        : mLevels{ glm::clamp( description.mLevels, 1u, kMaxProbeLevels ) } {
        const f32 longest{ glm::max( description.mSize.x, glm::max( description.mSize.y, description.mSize.z ) ) };
        mBrickSize = glm::max( description.mSpacing * static_cast<f32>( kStepsPerBrick ), longest / static_cast<f32>( kMostBricksPerAxis ) );

        // Whole bricks of the widest kind along each axis.
        const auto widest{ GetLevelWidth( mLevels - 1 ) };
        const auto count{ glm::uvec3{ glm::ceil( description.mSize / ( mBrickSize * static_cast<f32>( widest ) ) - 1e-3f ) } };
        mBricks = glm::max( count, glm::uvec3{ 1 } ) * widest;
        mOccupied.resize( usize{ mBricks.x } * mBricks.y * mBricks.z );
    }

    auto ProbeLayoutBuilder::AddTriangle( const float3 &a, const float3 &b, const float3 &c ) -> void {
        // A brick beside a wall needs its probes as much as the one the wall is in.
        constexpr f32 kReach{ 0.25f };
        // Boxes of more bricks are worth a test against the triangle's plane.
        constexpr i32 kPlaneTestBricks{ 8 };

        const auto corners{ eastl::array<float3, 3>{ a / mBrickSize, b / mBrickSize, c / mBrickSize } };
        const auto lowest{ glm::min( corners[0], glm::min( corners[1], corners[2] ) ) - kReach };
        const auto highest{ glm::max( corners[0], glm::max( corners[1], corners[2] ) ) + kReach };
        const auto last{ glm::ivec3{ mBricks } - 1 };

        if ( glm::any( glm::lessThan( highest, float3{ 0.0f } ) ) || glm::any( glm::greaterThanEqual( lowest, float3{ mBricks } ) ) ) {
            return;
        }

        const auto from{ glm::clamp( glm::ivec3{ glm::floor( lowest ) }, glm::ivec3{ 0 }, last ) };
        const auto to{ glm::clamp( glm::ivec3{ glm::floor( highest ) }, glm::ivec3{ 0 }, last ) };
        const auto span{ to - from + 1 };
        const bool isTested{ span.x * span.y * span.z > kPlaneTestBricks };
        const auto normal{ isTested ? glm::cross( corners[1] - corners[0], corners[2] - corners[0] ) : float3{} };
        const f32 reach{ ( 0.5f + kReach ) * ( glm::abs( normal.x ) + glm::abs( normal.y ) + glm::abs( normal.z ) ) };

        for ( i32 z{ from.z }; z <= to.z; ++z ) {
            for ( i32 y{ from.y }; y <= to.y; ++y ) {
                for ( i32 x{ from.x }; x <= to.x; ++x ) {
                    const auto center{ float3{ x, y, z } + 0.5f };

                    if ( !isTested || glm::abs( glm::dot( normal, center - corners[0] ) ) <= reach ) {
                        mOccupied[( usize( z ) * mBricks.y + usize( y ) ) * mBricks.x + usize( x )] = true;
                    }
                }
            }
        }
    }

    auto ProbeLayoutBuilder::IsOccupied( const glm::uvec3 corner, const u32 width ) const -> bool {
        for ( u32 z{ corner.z }; z < corner.z + width; ++z ) {
            for ( u32 y{ corner.y }; y < corner.y + width; ++y ) {
                for ( u32 x{ corner.x }; x < corner.x + width; ++x ) {
                    if ( mOccupied[( usize{ z } * mBricks.y + y ) * mBricks.x + x] ) {
                        return true;
                    }
                }
            }
        }

        return false;
    }

    auto ProbeLayoutBuilder::AddBricks( const glm::uvec3 corner, const u32 level, const u32 smallest, eastl::vector<ProbeBrick> &bricks ) const -> void {
        if ( level == smallest || !IsOccupied( corner, GetLevelWidth( level ) ) ) {
            bricks.push_back( { .mCorner = corner, .mLevel = level } );
            return;
        }

        const auto width{ GetLevelWidth( level - 1 ) };

        for ( u32 child{}; child < kProbeLevelScale * kProbeLevelScale * kProbeLevelScale; ++child ) {
            const glm::uvec3 place{ child % kProbeLevelScale, child / kProbeLevelScale % kProbeLevelScale, child / ( kProbeLevelScale * kProbeLevelScale ) };
            AddBricks( corner + place * width, level - 1, smallest, bricks );
        }
    }

    auto ProbeLayoutBuilder::Build() const -> ProbeLayout {
        MKT_BEGIN_PROFILER();

        ProbeLayout layout{
            .mFinestBricks = mBricks,
            .mBrickSize = mBrickSize,
        };

        const auto widest{ GetLevelWidth( mLevels - 1 ) };

        for ( u32 smallest{}; smallest < mLevels; ++smallest ) {
            layout.mBricks.clear();

            for ( u32 z{}; z < mBricks.z; z += widest ) {
                for ( u32 y{}; y < mBricks.y; y += widest ) {
                    for ( u32 x{}; x < mBricks.x; x += widest ) {
                        AddBricks( { x, y, z }, mLevels - 1, smallest, layout.mBricks );
                    }
                }
            }

            if ( layout.mBricks.size() <= kMostBricks ) {
                break;
            }
        }

        // Neighbors share probes: each place is baked once.
        ankerl::unordered_dense::map<u64, u32> places{};
        layout.mBrickProbes.reserve( layout.mBricks.size() * kProbesPerBrick );

        for ( const auto &brick: layout.mBricks ) {
            const auto step{ GetLevelWidth( brick.mLevel ) };

            for ( u32 index{}; index < kProbesPerBrick; ++index ) {
                const glm::uvec3 within{ index % kProbeBrickSide, index / kProbeBrickSide % kProbeBrickSide, index / ( kProbeBrickSide * kProbeBrickSide ) };
                const auto place{ brick.mCorner * kStepsPerBrick + within * step };
                const auto [slot, isNew]{ places.try_emplace( GetPlaceKey( place ), static_cast<u32>( layout.mProbes.size() ) ) };

                if ( isNew ) {
                    layout.mProbes.push_back( place );
                    layout.mProbeSteps.push_back( step );
                }
                else {
                    layout.mProbeSteps[slot->second] = glm::min( layout.mProbeSteps[slot->second], step );
                }

                layout.mBrickProbes.push_back( slot->second );
            }
        }

        return layout;
    }

    // Probes in walls would leave dark or empty spots next to them.
    static auto FillProbesInWalls( const ProbeLayout &layout, eastl::vector<ProbeBakeSum> &probes ) -> void {
        ankerl::unordered_dense::map<u64, u32> places{};
        places.reserve( layout.mProbes.size() );

        for ( u32 probe{}; probe < layout.mProbes.size(); ++probe ) {
            places.emplace( GetPlaceKey( layout.mProbes[probe] ), probe );
        }

        for ( u32 pass{}; pass < kFillPasses; ++pass ) {
            const auto before{ probes };

            for ( usize probe{}; probe < probes.size(); ++probe ) {
                if ( before[probe].mCounts.x >= kUsefulValidity ) {
                    continue;
                }

                ProbeBakeSum sum{};
                f32 count{};

                for ( u32 side{}; side < 27; ++side ) {
                    const glm::ivec3 direction{ static_cast<i32>( side % 3 ) - 1, static_cast<i32>( side / 3 % 3 ) - 1, static_cast<i32>( side / 9 ) - 1 };
                    const auto place{ glm::ivec3{ layout.mProbes[probe] } + direction * static_cast<i32>( layout.mProbeSteps[probe] ) };

                    if ( glm::any( glm::lessThan( place, glm::ivec3{ 0 } ) ) ) {
                        continue;
                    }

                    const auto neighbor{ places.find( GetPlaceKey( glm::uvec3{ place } ) ) };

                    if ( neighbor == places.end() || before[neighbor->second].mCounts.x < kUsefulValidity ) {
                        continue;
                    }

                    const auto &found{ before[neighbor->second] };
                    const f32 weight{ kUsefulValidity / found.mCounts.x };

                    for ( u32 color{}; color < kProbeColorCount; ++color ) {
                        sum.mColors[color] += found.mColors[color] * weight;
                    }

                    sum.mSky += found.mSky * weight;
                    count += 1.0f;
                }

                if ( count > 0.0f ) {
                    for ( auto &color: sum.mColors ) {
                        color /= count;
                    }

                    sum.mSky /= count;
                    sum.mCounts.x = kUsefulValidity;
                    probes[probe] = sum;
                }
            }
        }
    }

    auto MakeProbeVolume( const ProbeLayout &layout, const eastl::span<const ProbeBakeSum> sums ) -> BakedProbeVolume {
        MKT_BEGIN_PROFILER();

        if ( sums.size() != layout.mProbes.size() ) {
            MKT_THROW_INVALID_ARGUMENT( "A probe volume needs what every one of its probes found." );
        }

        eastl::vector<ProbeBakeSum> probes( sums.begin(), sums.end() );

        for ( auto &probe: probes ) {
            const f32 share{ probe.mCounts.y > 0.0f ? 1.0f / probe.mCounts.y : 0.0f };

            for ( auto &color: probe.mColors ) {
                color *= share;
            }

            probe.mSky *= share;
            probe.mCounts.x *= share;
        }

        FillProbesInWalls( layout, probes );

        const auto brickCount{ static_cast<u32>( layout.mBricks.size() ) };
        const auto columns{ glm::min( brickCount, kAtlasBricks ) };
        const auto rows{ glm::min( ( brickCount + columns - 1 ) / columns, kAtlasBricks ) };
        const auto layers{ ( brickCount + columns * rows - 1 ) / ( columns * rows ) };

        BakedProbeVolume volume{
            .mFinestBricks = layout.mFinestBricks,
            .mBrickSize = layout.mBrickSize,
            .mAtlasBricks = { columns, rows, layers },
        };

        const auto texels{ volume.mAtlasBricks * kProbeBrickSide };
        const auto texelCount{ usize{ texels.x } * texels.y * texels.z };
        volume.mIndex.resize( usize{ layout.mFinestBricks.x } * layout.mFinestBricks.y * layout.mFinestBricks.z * kIndexChannels );
        volume.mSky.resize( texelCount );
        volume.mValidity.resize( texelCount );

        for ( auto &color: volume.mColors ) {
            color.resize( texelCount * 4 );
        }

        for ( u32 index{}; index < brickCount; ++index ) {
            const auto &brick{ layout.mBricks[index] };
            const glm::uvec3 place{ index % columns, index / columns % rows, index / ( columns * rows ) };
            const auto width{ GetLevelWidth( brick.mLevel ) };

            for ( u32 inside{}; inside < width * width * width; ++inside ) {
                const auto finest{ brick.mCorner + glm::uvec3{ inside % width, inside / width % width, inside / ( width * width ) } };
                auto *entry{ volume.mIndex.data() + ( ( usize{ finest.z } * layout.mFinestBricks.y + finest.y ) * layout.mFinestBricks.x + finest.x ) * kIndexChannels };
                entry[0] = static_cast<ubyte>( place.x );
                entry[1] = static_cast<ubyte>( place.y );
                entry[2] = static_cast<ubyte>( place.z );
                entry[3] = static_cast<ubyte>( brick.mLevel + 1 );
            }

            for ( u32 inside{}; inside < kProbesPerBrick; ++inside ) {
                const glm::uvec3 within{ inside % kProbeBrickSide, inside / kProbeBrickSide % kProbeBrickSide, inside / ( kProbeBrickSide * kProbeBrickSide ) };
                const auto texel{ place * kProbeBrickSide + within };
                const auto offset{ ( usize{ texel.z } * texels.y + texel.y ) * texels.x + texel.x };
                const auto &probe{ probes[layout.mBrickProbes[usize{ index } * kProbesPerBrick + inside]] };

                for ( u32 color{}; color < kProbeColorCount; ++color ) {
                    const auto packed{ glm::packHalf4x16( probe.mColors[color] ) };
                    std::memcpy( volume.mColors[color].data() + offset * 4, &packed, sizeof( packed ) );
                }

                volume.mSky[offset] = glm::packSnorm4x8( probe.mSky );
                volume.mValidity[offset] = static_cast<ubyte>( glm::round( glm::clamp( probe.mCounts.x, 0.0f, 1.0f ) * 255.0f ) );
            }
        }

        return volume;
    }

    auto BakedProbeVolume::GetShape( const ProbeVolumeDescription &description, const f32 blendDistance ) const -> ProbeVolumeShape {
        ProbeVolumeShape shape{
            .mSize = float4{ description.mSize, blendDistance },
            .mBricks = float4{ float3{ mFinestBricks }, mBrickSize },
            .mAtlasScale = float4{ 1.0f / float3{ mAtlasBricks * kProbeBrickSide }, 0.0f },
        };

        for ( i32 axis{}; axis < 3; ++axis ) {
            shape.mRows[axis] = float4{ description.mAxes[axis], -glm::dot( description.mAxes[axis], description.mCorner ) };
        }

        return shape;
    }

    // The file: this, the stamp, then the texels, all in one compressed frame.
    struct ProbeVolumeFileHeader {
        u32 mMagic{ kFileMagic };
        u32 mVersion{ kFileVersion };
        glm::uvec3 mFinestBricks{};
        f32 mBrickSize{};
        glm::uvec3 mAtlasBricks{};
        u32 mStampBytes{};
    };

    // Every array of a volume in the order of its file.
    template<typename Volume, typename Visitor>
    static auto VisitTexels( Volume &volume, Visitor &&visit ) -> void {
        visit( volume.mIndex );

        for ( auto &color: volume.mColors ) {
            visit( color );
        }

        visit( volume.mSky );
        visit( volume.mValidity );
    }

    auto WriteProbeVolume( const ProbeVolumeFile &file, const BakedProbeVolume &volume ) -> bool {
        MKT_BEGIN_PROFILER();

        const ProbeVolumeFileHeader header{
            .mFinestBricks = volume.mFinestBricks,
            .mBrickSize = volume.mBrickSize,
            .mAtlasBricks = volume.mAtlasBricks,
            .mStampBytes = static_cast<u32>( file.mStamp.size() ),
        };

        eastl::vector<ubyte> bytes{};
        const auto append{ [&bytes]( const void *data, const usize size ) {
            const auto *first{ static_cast<const ubyte *>( data ) };
            bytes.insert( bytes.end(), first, first + size );
        } };

        append( &header, sizeof( header ) );
        append( file.mStamp.data(), file.mStamp.size() );
        VisitTexels( volume, [&append]( const auto &texels ) {
            append( texels.data(), texels.size() * sizeof( texels[0] ) );
        } );

        try {
            std::filesystem::create_directories( file.mPath.GetPathTyped<std::filesystem::path>().parent_path() );
            filesystem::File{ file.mPath, true }.Write( bytes.data(), bytes.size(), filesystem::FileCompression::eZstd );
            return true;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Probe volume '{}' was not saved: {}", file.mPath.GetC_Str(), error.what() );
            return false;
        }
    }

    auto ReadProbeVolume( const ProbeVolumeFile &file ) -> eastl::optional<BakedProbeVolume> {
        MKT_BEGIN_PROFILER();

        if ( file.mPath.IsEmpty() || !file.mPath.Exists() ) {
            return eastl::nullopt;
        }

        try {
            const filesystem::File source{ file.mPath };
            const auto &bytes{ source.GetDecodedContents() };
            usize offset{};
            const auto read{ [&bytes, &offset]( void *target, const usize size ) {
                if ( bytes.size() - offset < size ) {
                    MKT_THROW_RUNTIME_ERROR( "the file ends too early" );
                }

                std::memcpy( target, bytes.data() + offset, size );
                offset += size;
            } };

            ProbeVolumeFileHeader header{};
            read( &header, sizeof( header ) );

            if ( header.mMagic != kFileMagic || header.mVersion != kFileVersion || header.mStampBytes != file.mStamp.size() ) {
                return eastl::nullopt;
            }

            eastl::string stamp( header.mStampBytes, ' ' );
            read( stamp.data(), stamp.size() );
            const auto isSizeValid{ []( const glm::uvec3 size ) {
                return glm::all( glm::greaterThan( size, glm::uvec3{ 0 } ) ) && glm::all( glm::lessThanEqual( size, glm::uvec3{ 255 } ) );
            } };

            if ( stamp != file.mStamp || !isSizeValid( header.mFinestBricks ) || !isSizeValid( header.mAtlasBricks ) ) {
                return eastl::nullopt;
            }

            BakedProbeVolume volume{
                .mFinestBricks = header.mFinestBricks,
                .mBrickSize = header.mBrickSize,
                .mAtlasBricks = header.mAtlasBricks,
            };
            const auto texels{ usize{ header.mAtlasBricks.x } * header.mAtlasBricks.y * header.mAtlasBricks.z * kProbesPerBrick };
            volume.mIndex.resize( usize{ header.mFinestBricks.x } * header.mFinestBricks.y * header.mFinestBricks.z * kIndexChannels );
            volume.mSky.resize( texels );
            volume.mValidity.resize( texels );

            for ( auto &color: volume.mColors ) {
                color.resize( texels * 4 );
            }

            VisitTexels( volume, [&read]( auto &values ) {
                read( values.data(), values.size() * sizeof( values[0] ) );
            } );
            return volume;
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Probe volume '{}' was not read: {}", file.mPath.GetC_Str(), error.what() );
            return eastl::nullopt;
        }
    }

    auto CreateProbeVolumeTextures( IGpuDevice &device, asset::TextureUploader &uploads, const BakedProbeVolume &volume ) -> ProbeVolumeTextures {
        const auto create{ [&]( const cstr name, const glm::uvec3 size, const Format format, const auto &texels ) {
            auto texture{ device.CreateTexture( TextureCreateDescription{}
                .SetName( name )
                .SetWidth( size.x )
                .SetHeight( size.y )
                .SetDepth( size.z )
                .SetDimensions( TextureDimension::eTexture3D )
                .SetFormat( format )
                .SetUsage( TextureUsageFlagsBits::ShaderResource | TextureUsageFlagsBits::CopyDest ) ) };
            uploads.Write( texture, texels.data(), texels.size() * sizeof( texels[0] ) );
            return texture;
        } };

        const auto size{ volume.mAtlasBricks * kProbeBrickSide };
        ProbeVolumeTextures textures{};

        for ( u32 color{}; color < kProbeColorCount; ++color ) {
            textures.mColors[color] = create( "ProbeVolume_Color", size, Format::eRGBA16_FLOAT, volume.mColors[color] );
        }

        textures.mSky = create( "ProbeVolume_Sky", size, Format::eRGBA8_SNORM, volume.mSky );
        textures.mValidity = create( "ProbeVolume_Validity", size, Format::eR8_UNORM, volume.mValidity );
        textures.mIndex = create( "ProbeVolume_Index", volume.mFinestBricks, Format::eRGBA8_UNORM, volume.mIndex );
        return textures;
    }

}// namespace mikoto::graphics
