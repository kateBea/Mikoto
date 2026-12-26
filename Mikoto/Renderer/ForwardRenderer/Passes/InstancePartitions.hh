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


#ifndef MIKOTO_RENDERER_FORWARD_RENDERER_INSTANCE_PARTITIONS_HH
#define MIKOTO_RENDERER_FORWARD_RENDERER_INSTANCE_PARTITIONS_HH

#include <EASTL/array.h>
#include <EASTL/functional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Renderer/Core/GeometryTypes.hh>

namespace mikoto::renderer {

    class TransferContext;
    struct FGBufferHandle;

    /**
     * Sorts a world's instances into partitions of near ones ( GeometryInstancePartition ), which views test before their
     * instances. Instances that come later fill a partition of their own, and those that move take its box along; once that
     * has happened to enough of them, all are sorted anew.
     */
    class InstancePartitions final {
    public:
        /** The box of an instance in the world, for all views and with all it brings along. */
        struct Bounds {
            core::float3 mCenter{};
            core::float3 mExtent{};
            bool mIsFinite{}; /**< it holds every pose */
        };
        using BoundsSource = eastl::function<Bounds( core::u32 slot )>;

        auto Clear() -> void;
        auto Add( core::u32 slot ) -> void;
        auto Remove( core::u32 slot ) -> void;

        /** The instance's box changed. */
        auto Move( core::u32 slot ) -> void;

        /** After all changes of a frame. */
        auto Update( const BoundsSource &bounds ) -> void;

        /** The buffers were replaced: writes all of them. */
        auto UploadAll() -> void;
        auto Upload( TransferContext &context, FGBufferHandle partitions, FGBufferHandle slots ) -> void;

        MKT_NODISCARD auto Has( core::u32 slot ) const -> bool;
        MKT_NODISCARD auto GetCount() const -> core::u32;

    private:
        // [Internal usage]
        auto Sort( const BoundsSource &bounds ) -> void;
        auto Place( core::u32 slot, bool isFinite ) -> void;
        auto Measure( core::u32 partition, const BoundsSource &bounds ) -> void;
        auto Open() -> core::u32;
        auto MarkBox( core::u32 partition ) -> void;
        auto MarkSlots( core::u32 partition ) -> void;

    private:
        eastl::vector<GeometryInstancePartition> mPartitions{};
        eastl::vector<core::u32> mSlots{};  /**< kGeometryPartitionSize for each */
        eastl::vector<core::u32> mPlaces{}; /**< of each instance slot in mSlots */
        eastl::vector<core::u32> mWaiting{}; /**< slots that Update places */
        core::u32 mCount{};

        // Where the next ones go, by whether their boxes are finite.
        eastl::array<core::u32, 2> mOpen{ ~core::u32{}, ~core::u32{} };

        // How much is left of the order.
        eastl::vector<core::f32> mSizes{}; /**< of each partition, as sorted; 0 once it counts as out of order */
        core::u32 mDisorder{};             /**< instances */
        core::u32 mUpdatesSinceSort{ 1u << 16 }; /**< more than enough for the first */

        // Pending writes.
        eastl::vector<core::u32> mChangedBoxes{};
        eastl::vector<core::u32> mChangedSlots{};
        eastl::vector<core::u8> mMarks{};
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_FORWARD_RENDERER_INSTANCE_PARTITIONS_HH
