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

#ifndef MIKOTO_PHYSICS_FEATURES_PHYSICS_RECORDING_HH
#define MIKOTO_PHYSICS_FEATURES_PHYSICS_RECORDING_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/unique_ptr.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Physics/PhysicsDebugRenderer.hh>
#include <Physics/PhysicsWorld.hh>

namespace mikoto::physics {

    /** What of a recording is drawn besides its bodies. */
    struct PhysicsReplayView {
        bool mContacts{};
        bool mQueries{ true }; /**< rays, sweeps and overlaps the step was asked for */
    };

    /** A recorded session, simulated again in a world of its own. Every step comes out as it did. */
    class PhysicsReplay {
    public:
        /** Shows how things were after @p step steps; 0 is the start. */
        virtual auto Seek( core::u32 step ) -> void = 0;

        /** @param camera Absolute camera position, for level of detail. */
        virtual auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsReplayView &view, const core::double3 &camera ) -> void = 0;

        MKT_NODISCARD virtual auto GetStep() const -> core::u32 = 0;
        MKT_NODISCARD virtual auto GetStepCount() const -> core::u32 = 0;

        /** Seconds each step took. */
        MKT_NODISCARD virtual auto GetStepLength() const -> core::f32 = 0;

        MKT_NODISCARD virtual auto GetBodyCount() const -> core::u32 = 0;

        /** Questions the scene asked in the step shown. */
        MKT_NODISCARD virtual auto GetQueryCount() const -> core::u32 = 0;

        /** The first step seen so far that came out differently, which should never happen. */
        MKT_NODISCARD virtual auto GetDivergedStep() const -> eastl::optional<core::u32> = 0;

        virtual ~PhysicsReplay() = default;
    };

    /** Records what a world does, and plays it back exactly. */
    class PhysicsRecording : public PhysicsFeature {
    public:
        static constexpr PhysicsCapabilityFlags kCapability{ PhysicsCapabilityFlagsBits::Recording };

        /** Records from the world as it is now. A recording under way starts over.
         * @param capacity Bytes to set aside; it grows when they are used up.
         */
        virtual auto Start( core::usize capacity ) -> void = 0;

        /** @return False when nothing was recorded or the file can't be written. */
        virtual auto Stop( const filesystem::Path &file ) -> bool = 0;

        MKT_NODISCARD virtual auto IsRunning() const -> bool = 0;

        /** Bytes recorded so far. */
        MKT_NODISCARD virtual auto GetSize() const -> core::usize = 0;

        /** Null with @p error set for a file this version can't read. */
        MKT_NODISCARD virtual auto Open( const filesystem::Path &file, eastl::string &error ) const -> eastl::unique_ptr<PhysicsReplay> = 0;
    };
}// namespace mikoto::physics

#endif// MIKOTO_PHYSICS_FEATURES_PHYSICS_RECORDING_HH
