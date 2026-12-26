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
#include <limits>

#include <EASTL/hash_set.h>
#include <EASTL/sort.h>

#include <Core/Profiler.hh>

#include <Renderer/RayTracing/RayScenePartitions.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::renderer {

    using namespace core;

    // Neighbors that are built together. More trace a little better and take longer to build.
    static constexpr u32 kInstancesPerPartition{ 64 };
    static constexpr u32 kFewestInstances{ 1024 };

    // One instance of this many may be loose, before those that stand still settle.
    static constexpr u32 kLooseShare{ 8 };

    // A scene that has become this much too large is made anew.
    static constexpr usize kShrink{ 8 };

    // Neighbors lie along a curve through space: a cell in each of its three directions.
    // Morton, "A Computer Oriented Geodetic Data Base", 1966.
    static constexpr u32 kCurveBits{ 10 };

    static auto SpreadBits( u32 value ) -> u32 {
        value = ( value | value << 16 ) & 0x030000FF;
        value = ( value | value << 8 ) & 0x0300F00F;
        value = ( value | value << 4 ) & 0x030C30C3;
        return ( value | value << 2 ) & 0x09249249;
    }

    static auto GetPosition( const rhi::RayTracingInstance &instance ) -> float3 {
        return { instance.mTransform[3], instance.mTransform[7], instance.mTransform[11] };
    }

    static auto IsSame( const rhi::RayTracingInstance &left, const rhi::RayTracingInstance &right ) -> bool {
        return left.mBottomLevel == right.mBottomLevel && left.mTransform == right.mTransform && left.mInstanceID == right.mInstanceID &&
               left.mMask == right.mMask && left.mIsDoubleSided == right.mIsDoubleSided && left.mIsOpaque == right.mIsOpaque;
    }

    auto RayScenePartitions::IsSupported( const rhi::IGpuDevice &device ) -> bool {
        return device.IsFeatureSupported( rhi::GpuFeatureSupportFlagsBits::PartitionedTopLevels ) && device.IsFeatureRequested( rhi::GpuFeatureSupportFlagsBits::PartitionedTopLevels );
    }

    auto RayScenePartitions::Clear() -> void {
        mScene = {};
        mCapacity = {};
        mPlaces.clear();
        mUsedPartitions = 0;
        mStatistics = {};
    }

    auto RayScenePartitions::Resize( rhi::IGpuDevice &device, const usize count ) -> bool {
        const auto instances{ std::bit_ceil( eastl::max( static_cast<u32>( count ), kFewestInstances ) ) };
        const auto partitions{ instances / kInstancesPerPartition };

        if ( partitions > device.GetRayTracingLimits().mPartitions ) {
            return false;
        }

        mCapacity = rhi::PartitionCapacity{
            .mInstances = instances,
            .mPartitions = partitions,
            // Its neighbors, and places that are empty.
            .mInstancesPerPartition = 2 * kInstancesPerPartition,
            .mLooseInstances = instances / kLooseShare,
        };
        mScene = device.CreateAccelStructure( rhi::AccelStructureCreateDescription{
            .mType = rhi::AccelStructureType::ePartitions,
            .mPartitions = mCapacity,
        } );
        mUsedPartitions = 0;

        // The first build writes every place. Empty ones are spread evenly.
        mPlaces.clear();
        mPlaces.resize( instances );

        for ( u32 index{}; index < instances; ++index ) {
            mPlaces[index].mPartition = index / kInstancesPerPartition;
            mPlaces[index].mIsDirty = true;
        }

        return static_cast<bool>( mScene );
    }

    auto RayScenePartitions::Settle( const usize count ) -> void {
        struct Settled {
            u32 mCurve{};
            u32 mIndex{};
        };

        float3 minimum{ std::numeric_limits<f32>::max() };
        float3 maximum{ std::numeric_limits<f32>::lowest() };
        u32 loose{};

        for ( usize index{}; index < count; ++index ) {
            auto &place{ mPlaces[index] };
            place.mIsMoving &= loose < mCapacity.mLooseInstances;

            if ( place.mIsMoving ) {
                ++loose;
                continue;
            }

            const auto position{ GetPosition( place.mInstance ) };
            minimum = glm::min( minimum, position );
            maximum = glm::max( maximum, position );
        }

        constexpr f32 kCells{ static_cast<f32>( ( 1u << kCurveBits ) - 1 ) };
        const auto scale{ kCells / glm::max( maximum - minimum, float3{ std::numeric_limits<f32>::min() } ) };
        eastl::vector<Settled> settled{};
        settled.reserve( count );

        for ( usize index{}; index < count; ++index ) {
            const auto &place{ mPlaces[index] };

            if ( !place.mIsMoving ) {
                const auto cell{ glm::uvec3{ glm::clamp( ( GetPosition( place.mInstance ) - minimum ) * scale, 0.0f, kCells ) } };
                settled.push_back( Settled{
                    .mCurve = SpreadBits( cell.x ) | SpreadBits( cell.y ) << 1 | SpreadBits( cell.z ) << 2,
                    .mIndex = static_cast<u32>( index ),
                } );
            }
        }

        eastl::sort( settled.begin(), settled.end(), []( const Settled &left, const Settled &right ) {
            return left.mCurve != right.mCurve ? left.mCurve < right.mCurve : left.mIndex < right.mIndex;
        } );

        const auto move{ []( Place &place, const u32 partition ) {
            place.mIsDirty |= place.mPartition != partition;
            place.mPartition = partition;
        } };

        for ( usize order{}; order < settled.size(); ++order ) {
            move( mPlaces[settled[order].mIndex], static_cast<u32>( order / kInstancesPerPartition ) );
        }

        for ( usize index{}; index < count; ++index ) {
            if ( mPlaces[index].mIsMoving ) {
                move( mPlaces[index], rhi::kNoPartition );
            }
        }

        mUsedPartitions = static_cast<u32>( ( settled.size() + kInstancesPerPartition - 1 ) / kInstancesPerPartition );
    }

    auto RayScenePartitions::Build( rhi::ICommandList &commands, const eastl::span<const rhi::RayTracingInstance> instances,
        const eastl::span<const rhi::IAccelerationStructure *const> rebuilt ) -> rhi::AccelStructureHandle {
        MKT_BEGIN_PROFILER();

        const auto count{ instances.size() };
        const bool isNew{ !mScene || count > mPlaces.size() || ( mPlaces.size() > kFewestInstances && count * kShrink < mPlaces.size() ) };

        if ( isNew && !Resize( *commands.GetOwningDevice(), count ) ) {
            Clear();
            return {};
        }

        const eastl::hash_set<const rhi::IAccelerationStructure *> changed{ rebuilt.begin(), rebuilt.end() };
        u32 loose{};
        u32 resting{};

        for ( usize index{}; index < count; ++index ) {
            auto &place{ mPlaces[index] };
            const auto &instance{ instances[index] };
            const auto *bottomLevel{ instance.mBottomLevel.GetPtr() };
            const bool isMoved{ place.mInstance.mTransform != instance.mTransform || ( bottomLevel && changed.find( bottomLevel ) != changed.end() ) };
            const bool isEmpty{ !place.mInstance.mBottomLevel };

            // One that has just come may well stay where it is, yet its partition isn't known.
            place.mIsMoving = isMoved && !isEmpty;

            if ( isMoved || !IsSame( place.mInstance, instance ) ) {
                place.mInstance = instance;
                place.mIsDirty = true;
            }

            if ( ( isMoved || isEmpty ) && bottomLevel ) {
                place.mPartition = rhi::kNoPartition;
            }

            const bool isLoose{ place.mPartition == rhi::kNoPartition };
            loose += isLoose ? 1u : 0u;
            resting += isLoose && !place.mIsMoving ? 1u : 0u;
        }

        // Places without an instance any more.
        for ( usize index{ count }; index < mPlaces.size(); ++index ) {
            auto &place{ mPlaces[index] };

            if ( place.mInstance.mBottomLevel || place.mPartition == rhi::kNoPartition ) {
                place = Place{
                    .mPartition = static_cast<u32>( index / kInstancesPerPartition ),
                    .mIsDirty = true,
                };
            }
        }

        if ( isNew || loose > mCapacity.mLooseInstances || resting > mCapacity.mLooseInstances / 2 ) {
            Settle( count );
            loose = static_cast<u32>( eastl::count_if( mPlaces.begin(), mPlaces.begin() + static_cast<ptrdiff_t>( count ),
                []( const Place &place ) { return place.mPartition == rhi::kNoPartition; } ) );
        }

        eastl::vector<rhi::PartitionedInstance> writes{};

        for ( u32 index{}; index < mPlaces.size(); ++index ) {
            auto &place{ mPlaces[index] };

            if ( place.mIsDirty ) {
                place.mIsDirty = false;
                writes.push_back( rhi::PartitionedInstance{
                    .mInstance = place.mInstance,
                    .mIndex = index,
                    .mPartition = place.mPartition,
                } );
            }
        }

        commands.WriteInstances( mScene.GetPtr(), writes );
        mStatistics = RayScenePartitionStatistics{
            .mInstances = static_cast<u32>( count ),
            .mPartitions = mUsedPartitions,
            .mLooseInstances = loose,
            .mWrittenInstances = static_cast<u32>( writes.size() ),
        };
        return mScene;
    }
}// namespace mikoto::renderer
