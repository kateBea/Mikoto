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

#include <Physics/Box3D/Box3DRecording.hh>

#if defined( MIKOTO_ENABLE_BOX3D )

#include <filesystem>
#include <fstream>

#include <EASTL/numeric_limits.h>
#include <EASTL/vector.h>

#include <glm/glm.hpp>

#include <Core/Profiler.hh>

#include <Physics/Box3D/Box3DDebugDraw.hh>

namespace mikoto::physics {

    using namespace mikoto::core;

    // Bytes the replay may spend on snapshots, and how many steps lie between two at least. Going back
    // starts from the snapshot before.
    static constexpr usize kSnapshotBudget{ usize{ 256 } * 1024 * 1024 };
    static constexpr int kSnapshotInterval{ 30 };

    /** A recording played back by Box3D's player. */
    class Box3DReplay final : public PhysicsReplay {
    public:
        explicit Box3DReplay( b3RecPlayer *player );

        Box3DReplay( const Box3DReplay & ) = delete;
        auto operator=( const Box3DReplay & ) -> Box3DReplay & = delete;

        auto Seek( u32 step ) -> void override;
        auto Draw( IPhysicsDebugRenderer &renderer, const PhysicsReplayView &view, const double3 &camera ) -> void override;

        MKT_NODISCARD auto GetStep() const -> u32 override;
        MKT_NODISCARD auto GetStepCount() const -> u32 override;
        MKT_NODISCARD auto GetStepLength() const -> f32 override;
        MKT_NODISCARD auto GetBodyCount() const -> u32 override;
        MKT_NODISCARD auto GetQueryCount() const -> u32 override;
        MKT_NODISCARD auto GetDivergedStep() const -> eastl::optional<u32> override;

        ~Box3DReplay() override;

    private:
        b3RecPlayer *mPlayer{};
        b3RecPlayerInfo mInfo{};
    };

    Box3DReplay::Box3DReplay( b3RecPlayer *player )
        : mPlayer{ player },
          mInfo{ b3RecPlayer_GetInfo( player ) } {
        b3RecPlayer_SetKeyframePolicy( mPlayer, kSnapshotBudget, kSnapshotInterval );
    }

    Box3DReplay::~Box3DReplay() {
        b3RecPlayer_Destroy( mPlayer );
    }

    auto Box3DReplay::Seek( const u32 step ) -> void {
        MKT_BEGIN_PROFILER();
        b3RecPlayer_SeekFrame( mPlayer, static_cast<int>( glm::min( step, GetStepCount() ) ) );
    }

    auto Box3DReplay::Draw( IPhysicsDebugRenderer &renderer, const PhysicsReplayView &view, const double3 &camera ) -> void {
        MKT_BEGIN_PROFILER();
        const Box3DPen pen{ renderer, camera };

        for ( int index{}; index < b3RecPlayer_GetBodyCount( mPlayer ); ++index ) {
            const auto body{ b3RecPlayer_GetBodyId( mPlayer, index ) };

            // Bodies that are gone by now stay on the list.
            if ( !b3Body_IsValid( body ) || !b3Body_IsEnabled( body ) ) {
                continue;
            }

            pen.Shapes( body );

            if ( view.mContacts ) {
                pen.Contacts( body, false );
            }
        }

        if ( view.mQueries ) {
            constexpr int kAll{ -1 };
            constexpr int kNone{ -1 };
            auto callbacks{ pen.MakeCallbacks() };
            b3RecPlayer_DrawFrameQueries( mPlayer, &callbacks, kAll, kNone );
        }
    }

    auto Box3DReplay::GetStep() const -> u32 {
        return static_cast<u32>( b3RecPlayer_GetFrame( mPlayer ) );
    }

    auto Box3DReplay::GetStepCount() const -> u32 {
        return static_cast<u32>( mInfo.frameCount );
    }

    auto Box3DReplay::GetStepLength() const -> f32 {
        return mInfo.timeStep;
    }

    auto Box3DReplay::GetBodyCount() const -> u32 {
        u32 count{};

        for ( int index{}; index < b3RecPlayer_GetBodyCount( mPlayer ); ++index ) {
            count += b3Body_IsValid( b3RecPlayer_GetBodyId( mPlayer, index ) ) ? 1u : 0u;
        }

        return count;
    }

    auto Box3DReplay::GetQueryCount() const -> u32 {
        return static_cast<u32>( b3RecPlayer_GetFrameQueryCount( mPlayer ) );
    }

    auto Box3DReplay::GetDivergedStep() const -> eastl::optional<u32> {
        const auto step{ b3RecPlayer_GetDivergeFrame( mPlayer ) };
        return step < 0 ? eastl::optional<u32>{} : eastl::optional<u32>{ static_cast<u32>( step ) };
    }

    // ---------------------------------------------------------------- Recording

    Box3DRecording::Box3DRecording( const b3WorldId world )
        : mWorld{ world } {
    }

    Box3DRecording::~Box3DRecording() {
        Discard();
    }

    auto Box3DRecording::Discard() -> void {
        if ( mRecording ) {
            b3World_StopRecording( mWorld );
            b3DestroyRecording( mRecording );
            mRecording = nullptr;
        }
    }

    auto Box3DRecording::Start( const usize capacity ) -> void {
        Discard();
        mRecording = b3CreateRecording( static_cast<int>( glm::min<usize>( capacity, eastl::numeric_limits<int>::max() ) ) );
        b3World_StartRecording( mWorld, mRecording );
    }

    auto Box3DRecording::Stop( const filesystem::Path &file ) -> bool {
        if ( !mRecording ) {
            return false;
        }

        b3World_StopRecording( mWorld );
        std::ofstream output{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary };
        output.write( reinterpret_cast<const char *>( b3Recording_GetData( mRecording ) ), b3Recording_GetSize( mRecording ) );
        Discard();
        return output.good();
    }

    auto Box3DRecording::IsRunning() const -> bool {
        return mRecording != nullptr;
    }

    auto Box3DRecording::GetSize() const -> usize {
        return mRecording ? static_cast<usize>( b3Recording_GetSize( mRecording ) ) : 0;
    }

    auto Box3DRecording::Open( const filesystem::Path &file, eastl::string &error ) const -> eastl::unique_ptr<PhysicsReplay> {
        MKT_BEGIN_PROFILER();
        error.clear();
        std::ifstream input{ file.GetPathTyped<std::filesystem::path>(), std::ios::binary | std::ios::ate };
        const auto size{ input ? static_cast<std::streamoff>( input.tellg() ) : 0 };

        if ( size <= 0 || size > eastl::numeric_limits<int>::max() ) {
            error = "The recording can't be read.";
            return {};
        }

        eastl::vector<u8> data( static_cast<usize>( size ) );
        input.seekg( 0 );
        input.read( reinterpret_cast<char *>( data.data() ), size );

        // The player keeps a copy of its own.
        auto *player{ input ? b3RecPlayer_Create( data.data(), static_cast<int>( data.size() ), 1 ) : nullptr };

        if ( !player ) {
            error = "The recording is from another version of the engine.";
            return {};
        }

        return eastl::make_unique<Box3DReplay>( player );
    }
}// namespace mikoto::physics

#endif// MIKOTO_ENABLE_BOX3D
