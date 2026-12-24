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

#include <EASTL/unique_ptr.h>

#include <Audio/AudioService.hh>

#include <Core/Timer.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <Scripting/Game/GameRecorder.hh>

namespace mikoto::scripting {

    // One recording at a time, as there is one game.
    struct Recording {
        mediaplayer::VideoRecordDescription mDescription{};
        eastl::unique_ptr<mediaplayer::VideoRecorder> mRecorder{};// made with the first image, which gives the size
        core::Timer mClock{ false };
        bool mIsActive{};
    };

    static auto GetRecording() -> Recording & {
        static Recording recording{};
        return recording;
    }

    static auto GetAudio() -> audio::AudioDevice * {
        auto *service{ audio::AudioService::GetPtr() };
        auto *device{ service ? service->GetDevice() : nullptr };
        return device && device->IsInitialized() ? device : nullptr;
    }

    auto GameRecorder::IsSupported() -> bool {
        auto *rendering{ renderer::RenderSystem::GetPtr() };
        return rendering && rendering->GetGpuDevice() && mediaplayer::VideoRecorder::IsSupported( *rendering->GetGpuDevice() );
    }

    auto GameRecorder::Start( const filesystem::Path &file, const core::u32 frameRate, const mediaplayer::RecordQuality quality ) -> void {
        Stop();

        auto &recording{ GetRecording() };
        recording.mDescription = {
            .mFile = file,
            .mFrameRate = frameRate,
            .mQuality = quality,
        };

        if ( !IsSupported() ) {
            MKT_CORE_LOGGER_WARN( "Nothing is recorded: this GPU has no H.264 encoder, or it is off ( device_feature_video_encoding )." );
            return;
        }

        recording.mIsActive = true;
    }

    auto GameRecorder::Stop() -> void {
        auto &recording{ GetRecording() };
        recording.mIsActive = false;

        if ( auto *audio{ GetAudio() } ) {
            audio->StopCapture();
        }

        if ( !recording.mRecorder ) {
            return;
        }

        recording.mRecorder->Finish( recording.mClock.GetCurrentProgress() );

        if ( recording.mRecorder->GetError().empty() ) {
            MKT_CORE_LOGGER_INFO( "Recorded '{}'.", recording.mDescription.mFile.GetC_Str() );
        }

        recording.mRecorder.reset();
    }

    auto GameRecorder::Submit( const renderer::rhi::TextureHandle &image ) -> void {
        auto &recording{ GetRecording() };

        if ( !recording.mIsActive || !image ) {
            return;
        }

        auto *audio{ GetAudio() };

        if ( !recording.mRecorder ) {
            recording.mDescription.mSize = { image->GetWidth(), image->GetHeight() };
            recording.mDescription.mSampleRate = audio ? audio->GetSampleRate() : 0;

            try {
                recording.mRecorder = eastl::make_unique<mediaplayer::VideoRecorder>( *renderer::RenderSystem::Get()->GetGpuDevice(), recording.mDescription );
            } catch ( const std::exception &exception ) {
                MKT_CORE_LOGGER_ERROR( "Cannot record '{}': {}", recording.mDescription.mFile.GetC_Str(), exception.what() );
                recording.mIsActive = false;
                return;
            }

            // Picture and sound start together.
            if ( audio ) {
                audio->StartCapture();
            }

            recording.mClock.Restart();
        }

        recording.mRecorder->Submit( image, recording.mClock.GetCurrentProgress() );

        if ( audio ) {
            const auto samples{ audio->TakeCapture() };
            recording.mRecorder->SubmitSound( samples );
        }

        if ( !recording.mRecorder->GetError().empty() ) {
            Stop();
        }
    }

    auto GameRecorder::IsRecording() -> bool {
        return GetRecording().mIsActive;
    }

    auto GameRecorder::GetTime() -> core::f64 {
        const auto &recording{ GetRecording() };
        return recording.mRecorder ? recording.mClock.GetCurrentProgress() : 0.0;
    }

    auto GameRecorder::GetFile() -> const filesystem::Path & {
        return GetRecording().mDescription.mFile;
    }
}// namespace mikoto::scripting
