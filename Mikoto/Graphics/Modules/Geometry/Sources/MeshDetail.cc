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

#include <glm/gtc/matrix_access.hpp>

#include <EASTL/algorithm.h>
#include <EASTL/numeric_limits.h>

#include <Core/Profiler.hh>

#include <Graphics/Modules/Geometry/GeometryArena.hh>
#include <Graphics/Modules/Geometry/MeshDetail.hh>

#include <Threading/TaskService.hh>

namespace mikoto::graphics {

    using namespace core;

    // =================================================
    // Size in the picture
    // =================================================

    // A projection looks from the point it can't divide by or, without perspective, the way it looks.
    static auto GetEye( const float4x4 &viewProjection ) -> float4 {
        const bool hasPerspective{ viewProjection[0].w != 0.0f || viewProjection[1].w != 0.0f || viewProjection[2].w != 0.0f };
        const auto eye{ glm::inverse( glm::dmat4{ viewProjection } ) * glm::dvec4{ 0.0, 0.0, 1.0, 0.0 } };
        return hasPerspective ? float4{ float3{ glm::dvec3{ eye } / eye.w }, 1.0f } : float4{ float3{ glm::normalize( glm::dvec3{ eye } ) }, 0.0f };
    }

    auto GetViewScale( const GeometryCullView &view ) -> ViewScale {
        const float3 right{ glm::row( view.mViewProjection, 0 ) };
        const float3 up{ glm::row( view.mViewProjection, 1 ) };
        return ViewScale{
            .mEye = GetEye( view.mViewProjection ),
            .mPixelScale = glm::max( glm::length( right ) * static_cast<f32>( view.mWidth ), glm::length( up ) * static_cast<f32>( view.mHeight ) ) * 0.5f,
        };
    }

    // =================================================
    // Levels of detail
    // =================================================

    // Frames after which a view that hasn't asked again is gone.
    static constexpr u64 kViewPatience{ 60 };

    // Every instance is looked at once in about this many frames.
    static constexpr u32 kFramesPerLook{ 16 };
    static constexpr u32 kLeastPerFrame{ 1024 };

    // A mesh gets simpler only once it would do with this share of the allowed error, so that small moves change nothing.
    static constexpr f32 kSwitchShare{ 0.5f };

    static constexpr f32 kSmallestDistance{ 1e-3f };
    static constexpr f32 kAnyError{ eastl::numeric_limits<f32>::max() };

    static auto GetLevel( const eastl::span<const MeshLod> lods, const f32 allowedError ) -> u32 {
        u32 level{};

        while ( level + 1 < lods.size() && lods[level + 1].mError <= allowedError ) {
            ++level;
        }

        return level;
    }

    // Heights set by hand are followed by the views themselves, with every level there.
    static auto CanShrink( const MeshRenderDataHandle &mesh ) -> bool {
        return mesh && mesh->GetVirtualMesh() && mesh->GetLods().size() > 1 &&
               eastl::all_of( mesh->GetLods().begin(), mesh->GetLods().end(), []( const MeshLod &lod ) { return lod.mScreenHeight == 0.0f; } );
    }

    auto MeshDetail::Request( const void *view, const GeometryCullView &cullView ) -> void {
        auto found{ eastl::find_if( mViews.begin(), mViews.end(), [view]( const View &other ) { return other.mName == view; } ) };

        if ( found == mViews.end() ) {
            found = mViews.insert( mViews.end(), View{ .mName = view } );
        }

        // A view that doesn't choose levels may draw full meshes.
        const bool choosesLevels{ ( cullView.mFlags & kGeometryCullLodBit ) != 0 && cullView.mForcedLevel == 0 };
        found->mScale = choosesLevels ? GetViewScale( cullView ) : ViewScale{};
        found->mAllowedPixels = choosesLevels ? cullView.mLodError : 0.0f;
        found->mLastSeen = mFrame;
    }

    auto MeshDetail::Clear() -> void {
        mViews.clear();
        mCursor = 0;
        mAllowedErrors.clear();
        mIsBuilding.clear();
        mInbox = eastl::make_shared<Inbox>();
    }

    auto MeshDetail::Update( GeometryArena &arena, const eastl::span<const GeometryInstanceRecord> instances ) -> bool {
        MKT_BEGIN_PROFILER();

        ++mFrame;
        mViews.erase( eastl::remove_if( mViews.begin(), mViews.end(), [this]( const View &view ) { return view.mLastSeen + kViewPatience < mFrame; } ), mViews.end() );

        if ( mViews.empty() ) {
            return false;
        }

        mIsBuilding.resize( arena.GetSlotCount(), 0 );
        bool isChanged{ TakeVersions( arena ) };

        if ( eastl::any_of( mViews.begin(), mViews.end(), []( const View &view ) { return view.mAllowedPixels <= 0.0f; } ) ) {
            mCursor = 0;
            return UseFullMeshes( arena ) || isChanged;
        }

        if ( mCursor == 0 ) {
            mAllowedErrors.assign( arena.GetSlotCount(), kAnyError );
        }

        const auto count{ static_cast<u32>( instances.size() ) };
        const auto last{ eastl::min( mCursor + eastl::max( count / kFramesPerLook, kLeastPerFrame ), count ) };

        for ( ; mCursor < last; ++mCursor ) {
            Measure( arena, instances[mCursor] );
        }

        if ( mCursor >= count ) {
            isChanged |= Choose( arena );
            mCursor = 0;
        }

        return isChanged;
    }

    auto MeshDetail::TakeVersions( GeometryArena &arena ) -> bool {
        eastl::vector<Version> versions{};

        {
            const std::scoped_lock lock{ mInbox->mMutex };
            versions.swap( mInbox->mVersions );
        }

        bool isChanged{};

        for ( const auto &version: versions ) {
            // Its place may hold another mesh by now.
            if ( version.mSlot < arena.GetSlotCount() && arena.GetFullMesh( version.mSlot ) == version.mFullMesh ) {
                arena.UseVersion( version.mSlot, version.mLevel, version.mMesh );
                isChanged = true;
            }

            if ( version.mSlot < mIsBuilding.size() ) {
                mIsBuilding[version.mSlot] = 0;
            }
        }

        return isChanged;
    }

    auto MeshDetail::UseFullMeshes( GeometryArena &arena ) const -> bool {
        bool isChanged{};

        for ( u32 slot{}; slot < arena.GetSlotCount(); ++slot ) {
            isChanged |= arena.UseFullMesh( slot );
        }

        return isChanged;
    }

    auto MeshDetail::Measure( const GeometryArena &arena, const GeometryInstanceRecord &instance ) -> void {
        // Meshes that came after this look began wait for the next.
        if ( ( instance.mFlags & kGeometryLiveBit ) == 0 || instance.mMesh >= mAllowedErrors.size() || !CanShrink( arena.GetFullMesh( instance.mMesh ) ) ) {
            return;
        }

        auto &allowed{ mAllowedErrors[instance.mMesh] };

        // What moves its vertices, or draws them in ways of its own, needs all of them.
        if ( ( instance.mFlags & kGeometryVirtualBit ) == 0 || ( instance.mFlags & kGeometryWindBit ) != 0 || instance.mScale <= 0.0f ) {
            allowed = 0.0f;
            return;
        }

        for ( const auto &view: mViews ) {
            f32 distance{ 1.0f };

            if ( view.mScale.mEye.w != 0.0f ) {
                const auto outside{ glm::max( glm::abs( float3{ view.mScale.mEye } - instance.mCenter ) - instance.mExtent, float3{} ) };
                distance = glm::max( glm::length( outside ), kSmallestDistance );
            }

            allowed = glm::min( allowed, view.mAllowedPixels * distance / ( view.mScale.mPixelScale * instance.mScale ) );
        }
    }

    auto MeshDetail::Choose( GeometryArena &arena ) -> bool {
        bool isChanged{};

        for ( u32 slot{}; slot < mAllowedErrors.size() && slot < arena.GetSlotCount(); ++slot ) {
            const auto &mesh{ arena.GetFullMesh( slot ) };

            if ( mAllowedErrors[slot] == kAnyError || mIsBuilding[slot] != 0 || !CanShrink( mesh ) ) {
                continue;
            }

            const auto current{ arena.GetFirstLevel( slot ) };
            const auto coarsest{ GetLevel( mesh->GetLods(), mAllowedErrors[slot] ) };
            const auto safe{ GetLevel( mesh->GetLods(), mAllowedErrors[slot] * kSwitchShare ) };
            const auto wanted{ eastl::clamp( current, safe, coarsest ) };

            if ( wanted == current ) {
                continue;
            }

            if ( wanted == 0 ) {
                isChanged |= arena.UseFullMesh( slot );
                continue;
            }

            mIsBuilding[slot] = 1;
            threading::TaskService::Get()->ExecuteWorkerTask( [mesh, slot, wanted, inbox = mInbox]() {
                MKT_PROFILE_NAMED( "MeshDetailBuild" );
                Version version{
                    .mSlot = slot,
                    .mLevel = wanted,
                    .mFullMesh = mesh,
                    .mMesh = mesh->CreateFromLevel( wanted ),
                };
                const std::scoped_lock lock{ inbox->mMutex };
                inbox->mVersions.push_back( eastl::move( version ) );
            } );
        }

        return isChanged;
    }

}// namespace mikoto::graphics
