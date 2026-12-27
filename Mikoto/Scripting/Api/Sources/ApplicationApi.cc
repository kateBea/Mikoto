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


#include <Engine/RuntimeConsole.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameFlow.hh>

#include <Text/LocalizationService.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    auto Application::GetProjectPath() -> eastl::string {
        return eastl::string{ ProjectScripts::GetDirectory().GetPath() };
    }

    auto Application::GetIsEditor() -> bool {
        return ProjectScripts::IsEditor();
    }

    auto Application::GetLanguage() -> eastl::string {
        return eastl::string{ text::GetCurrentLanguageCode() };
    }

    auto Application::SetLanguage( eastl::string_view value ) -> void {
        if ( auto *service{ text::LocalizationService::GetPtr() } ) {
            service->SetLanguage( text::InferIso( value ) );
        }
    }

    auto Application::Quit() -> void {
        if ( ProjectScripts::IsEditor() ) {
            if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
                console->AddLog( engine::ConsoleLogLevel::eInfo, "Application.Quit: a built game closes here; Play keeps running.", kConsoleCategory );
            }
            return;
        }

        GameFlowWorldSystem::RequestQuit();
    }

}// namespace mikoto::scripting::api
