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

#ifndef MIKOTO_PHYSICS_BOX3D_RECORDING_HH
#define MIKOTO_PHYSICS_BOX3D_RECORDING_HH

#if defined( MIKOTO_ENABLE_BOX3D )

#include <box3d/box3d.h>

#include <Physics/Features/PhysicsRecording.hh>

namespace mikoto::physics {

    /** Box3D's recordings: how the world began, and every call that changed it since.
     * https://box2d.org/documentation3d/md_recording.html
     */
    class Box3DRecording final : public PhysicsRecording {
    public:
        explicit Box3DRecording( b3WorldId world );

        Box3DRecording( const Box3DRecording & ) = delete;
        auto operator=( const Box3DRecording & ) -> Box3DRecording & = delete;

        auto Start( core::usize capacity ) -> void override;
        auto Stop( const filesystem::Path &file ) -> bool override;

        MKT_NODISCARD auto IsRunning() const -> bool override;
        MKT_NODISCARD auto GetSize() const -> core::usize override;
        MKT_NODISCARD auto Open( const filesystem::Path &file, eastl::string &error ) const -> eastl::unique_ptr<PhysicsReplay> override;

        ~Box3DRecording() override;

    private:
        // [Internal usage]
        auto Discard() -> void;

    private:
        b3WorldId mWorld{};
        b3Recording *mRecording{};
    };
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D

#endif// MIKOTO_PHYSICS_BOX3D_RECORDING_HH
