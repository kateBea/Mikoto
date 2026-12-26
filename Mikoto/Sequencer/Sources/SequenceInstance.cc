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

#include <glm/glm.hpp>

#include <Core/Profiler.hh>
#include <Sequencer/SequenceInstance.hh>

namespace mikoto::sequencer {

    using namespace mikoto::core;

    SequenceInstance::SequenceInstance( scene::World &world, const filesystem::Path &sequence )
        : mWorld{ world },
          mValues{ world },
          mRun{ world, sequence },
          mFrame{ .mWorld = world, .mValues = mValues } {
        if ( const auto *document{ GetDocument() } ) {
            mTime = static_cast<f64>( document->mRange.mStart );
        }
    }

    SequenceInstance::~SequenceInstance() {
        Stop( false );
    }

    auto SequenceInstance::SetRoles( const eastl::vector<scene::SequenceRole> &roles ) -> void {
        mRun.SetRoles( roles );
    }

    auto SequenceInstance::SetSpeed( const f32 speed ) -> void {
        mSpeed = glm::max( speed, 0.0f );
    }

    auto SequenceInstance::SetLoops( const bool loops ) -> void {
        mLoops = loops;
    }

    auto SequenceInstance::Play() -> void {
        const auto *document{ GetDocument() };

        if ( !document ) {
            return;
        }

        if ( mTime >= static_cast<f64>( document->mRange.mEnd ) ) {
            mTime = static_cast<f64>( document->mRange.mStart );
        }

        mPlaying = true;
        mShown = true;
        mFinished = false;
    }

    auto SequenceInstance::Pause() -> void {
        mPlaying = false;
        mRun.Silence();
    }

    auto SequenceInstance::Stop( const bool leaveKept ) -> void {
        mPlaying = false;
        mShown = false;
        mFinished = false;
        mRun.Silence();
        mValues.Restore( leaveKept );
        mFrame.mFade = float4{ 0.0f };
        mFrame.mSubtitle.clear();
        mFrame.mCut.reset();
        mFrame.mMessages.clear();

        if ( const auto *document{ GetDocument() } ) {
            mTime = static_cast<f64>( document->mRange.mStart );
        }
    }

    auto SequenceInstance::SetTime( const f64 ticks ) -> void {
        const auto *document{ GetDocument() };

        if ( !document ) {
            return;
        }

        // Sounds and videos start again where they belong.
        mRun.Silence();
        mTime = glm::clamp( ticks, static_cast<f64>( document->mRange.mStart ), static_cast<f64>( document->mRange.mEnd ) );
        mShown = true;
        mFinished = false;
    }

    auto SequenceInstance::Skip() -> void {
        if ( const auto *document{ GetDocument() } ) {
            SetTime( static_cast<f64>( document->mRange.mEnd ) );
            mPlaying = true;
            mLoops = false;
        }
    }

    auto SequenceInstance::Update( const f32 seconds ) -> void {
        MKT_BEGIN_PROFILER();

        mFrame.mPassed.clear();
        mFrame.mMessages.clear();
        mFrame.mFade = float4{ 0.0f };
        mFrame.mSubtitle.clear();
        mFrame.mSubtitleOpacity = 0.0f;
        mFrame.mCut.reset();

        const auto *document{ GetDocument() };

        if ( !document || !mShown ) {
            return;
        }

        if ( mPlaying ) {
            // Every tick belongs to one frame: from where the last one stopped, up to and without the next.
            const auto range{ document->mRange };
            const auto from{ static_cast<Tick>( std::ceil( mTime ) ) };
            mTime += static_cast<f64>( seconds ) * mSpeed * static_cast<f64>( kTicksPerSecond );

            if ( mTime < static_cast<f64>( range.mEnd ) ) {
                mFrame.mPassed.push_back( { from, static_cast<Tick>( std::ceil( mTime ) ) } );
            }
            else {
                mFrame.mPassed.push_back( { from, range.mEnd } );

                if ( mLoops ) {
                    mRun.Silence();
                    mTime = PlaceInRange( mTime, range, true );
                    mFrame.mPassed.push_back( { range.mStart, static_cast<Tick>( std::ceil( mTime ) ) } );
                }
                else {
                    mTime = static_cast<f64>( range.mEnd );
                    mPlaying = false;
                    mFinished = true;
                }
            }
        }

        mFrame.mRuns = mPlaying;
        mValues.Begin();
        mRun.Evaluate( mFrame, mTime );
        mValues.Finish();
    }

    auto SequenceInstance::UpdateAttached() -> void {
        if ( mShown ) {
            mRun.EvaluateAttached( mValues, mTime );
        }
    }

    auto SequenceInstance::Suspend() -> void {
        if ( mPauses++ == 0 ) {
            mValues.Suspend();
        }
    }

    auto SequenceInstance::Resume() -> void {
        if ( --mPauses == 0 ) {
            mValues.Resume();
        }
    }

    auto SequenceInstance::IsPlaying() const -> bool {
        return mPlaying;
    }

    auto SequenceInstance::IsShown() const -> bool {
        return mShown;
    }

    auto SequenceInstance::HasFinished() const -> bool {
        return mFinished;
    }

    auto SequenceInstance::GetTime() const -> f64 {
        return mTime;
    }

    auto SequenceInstance::GetSpeed() const -> f32 {
        return mSpeed;
    }

    auto SequenceInstance::IsLooping() const -> bool {
        return mLoops;
    }

    auto SequenceInstance::GetDocument() const -> const SequenceDocument * {
        return mRun.GetDocument();
    }

    auto SequenceInstance::GetActor( const SequenceID binding ) const -> u64 {
        return mRun.GetActor( binding );
    }

    auto SequenceInstance::GetValues() const -> const SequenceValues & {
        return mValues;
    }

    auto SequenceInstance::GetFrame() const -> const SequenceFrame & {
        return mFrame;
    }

}// namespace mikoto::sequencer
