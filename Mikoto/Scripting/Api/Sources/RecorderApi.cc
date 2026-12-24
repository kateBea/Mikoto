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

#include <glm/glm.hpp>

#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameRecorder.hh>

#include "ScriptApiImplementation.g.hh"

// Recorder ( scripting::GameRecorder ). Paths are relative to the project.

namespace mikoto::scripting::api {

    static constexpr core::i32 kMaxRecordFrameRate{ 240 };

    auto Recorder::GetIsSupported() -> bool {
        return GameRecorder::IsSupported();
    }

    auto Recorder::GetIsRecording() -> bool {
        return GameRecorder::IsRecording();
    }

    auto Recorder::GetTime() -> core::f64 {
        return GameRecorder::GetTime();
    }

    // The script enum lists the qualities in the engine's order.
    auto Recorder::Start( eastl::string_view file, core::i32 frameRate, RecordQuality quality ) -> void {
        if ( file.empty() ) {
            ThrowScriptError( "a recording needs a file" );
        }

        GameRecorder::Start( ProjectScripts::Resolve( file ), static_cast<core::u32>( glm::clamp( frameRate, 1, kMaxRecordFrameRate ) ),
            static_cast<mediaplayer::RecordQuality>( quality ) );
    }

    auto Recorder::Stop() -> void {
        GameRecorder::Stop();
    }
}// namespace mikoto::scripting::api
