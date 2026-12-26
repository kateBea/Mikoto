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


#include <Application/SequencePreview.hh>
#include <Core/Profiler.hh>
#include <Scene/World.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    SequencePreview::~SequencePreview() {
        End();
    }

    auto SequencePreview::SetSequence( const filesystem::Path &path ) -> void {
        if ( path == mPath ) {
            return;
        }

        End();
        mPath = path;
    }

    auto SequencePreview::Begin( scene::World &world ) -> void {
        if ( mInstance && mWorld == &world ) {
            return;
        }

        End();
        mWorld = &world;
        mInstance = eastl::make_unique<sequencer::SequenceInstance>( world, mPath );
        world.SetPreview( this );
    }

    auto SequencePreview::Show( scene::World &world, const f64 ticks ) -> void {
        if ( mPath.IsEmpty() || world.IsPlaying() ) {
            return;
        }

        Begin( world );
        mInstance->SetTime( ticks );
        Evaluate( 0.0f );
    }

    auto SequencePreview::Play( scene::World &world, const bool loops ) -> void {
        if ( mPath.IsEmpty() || world.IsPlaying() ) {
            return;
        }

        Begin( world );
        mInstance->SetLoops( loops );
        mInstance->Play();
    }

    auto SequencePreview::Pause() -> void {
        if ( mInstance ) {
            mInstance->Pause();
        }
    }

    auto SequencePreview::Evaluate( const f32 seconds ) -> void {
        mRevision = sequencer::SequenceDocument::GetRevision();
        mInstance->Update( seconds );
        mWorld->GetCameraDirector().SetCut( mInstance->GetFrame().mCut );
    }

    auto SequencePreview::Update( const f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !IsShown() ) {
            return;
        }

        if ( mInstance->IsPlaying() ) {
            Evaluate( seconds );
        }
        else if ( mRevision != sequencer::SequenceDocument::GetRevision() ) {
            Evaluate( 0.0f );
        }

        mInstance->UpdateAttached();
    }

    auto SequencePreview::Suspend() -> void {
        if ( mInstance ) {
            mInstance->Suspend();
        }
    }

    auto SequencePreview::Resume() -> void {
        if ( mInstance ) {
            mInstance->Resume();
        }
    }

    auto SequencePreview::End() -> void {
        auto *world{ eastl::exchange( mWorld, nullptr ) };
        mInstance.reset();

        if ( world ) {
            world->GetCameraDirector().SetCut( eastl::nullopt );
            world->SetPreview( nullptr );
        }
    }

    auto SequencePreview::IsShown() const -> bool {
        return mInstance && mInstance->IsShown();
    }

    auto SequencePreview::IsPlaying() const -> bool {
        return mInstance && mInstance->IsPlaying();
    }

    auto SequencePreview::GetTime() const -> f64 {
        return mInstance ? mInstance->GetTime() : 0.0;
    }

    auto SequencePreview::GetSequence() const -> const filesystem::Path & {
        return mPath;
    }

    auto SequencePreview::GetInstance() const -> const sequencer::SequenceInstance * {
        return mInstance.get();
    }

}// namespace mikoto::editor
