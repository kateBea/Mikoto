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

#include <EASTL/utility.h>

#include <Assets/Utility.hh>

#include <Core/Profiler.hh>

#include <Filesystem/FileService.hh>

#include <Scene/Components/ScriptingComponents.hh>

namespace mikoto::scene {

    ScriptComponent::ScriptComponent( const filesystem::Path &filePath, scripting::ScriptLanguage language, eastl::string_view className )
        : mFilePath{ filePath }, mLanguage{ language }, mClassName{ className } {
    }

    auto ScriptComponent::SetLanguage( scripting::ScriptLanguage language ) -> void {
        if ( mLanguage == language ) {
            return;
        }

        if ( mScript ) {
            mScript->Stop();
        }

        mScript.Reset();
        mFilePath = {};
        mClassName.clear();
        mProperties = "{}";
        mLanguage = language;
    }

    auto ScriptComponent::SetManagedScript( const filesystem::Path &assembly, eastl::string_view className ) -> void {
        if ( mFilePath.GetAbsolute() != assembly.GetAbsolute() || mClassName != className || mLanguage != scripting::ScriptLanguage::eCSharp ) {
            mProperties = "{}";
        }

        if ( mScript ) {
            mScript->Stop();
        }

        mScript.Reset();
        mLanguage = scripting::ScriptLanguage::eCSharp;
        mFilePath = assembly;
        mClassName = className;
    }

    auto ScriptComponent::SetProperties( eastl::string_view properties ) -> void {
        mProperties = properties;
    }

    auto ScriptComponent::GetProperties() const -> const eastl::string & {
        return mProperties;
    }

    auto ScriptComponent::GetLanguage() const -> scripting::ScriptLanguage {
        return mLanguage;
    }

    auto ScriptComponent::GetScriptClassName() const -> const eastl::string & {
        return mClassName;
    }

    auto ScriptComponent::SetScript( scripting::ScriptHandle handle ) -> void {
        MKT_BEGIN_PROFILER();

        if ( handle.IsEmpty() ) {
            return;
        }

        if ( mScript == handle ) {
            return;
        }

        if ( mScript ) {
            mScript->Stop();
        }

        // FileService returns an absolute path even when the component was saved
        // with a relative path. Loading the same script must preserve overrides.
        if ( mFilePath.GetAbsolute() != handle->GetFile()->GetPath().GetAbsolute() || mLanguage != handle->GetLanguage() ) {
            mProperties = "{}";
        }

        mLanguage = handle->GetLanguage();

        if ( mLanguage != scripting::ScriptLanguage::eCSharp ) {
            mClassName.clear();
        }

        mFilePath = handle->GetFile()->GetPath();
        mScript = eastl::move( handle );
    }

    auto ScriptComponent::GetHandle() -> scripting::ScriptHandle {
        MKT_BEGIN_PROFILER();
        return mScript;
    }

    auto ScriptComponent::GetFilePath() const -> const filesystem::Path & {
        MKT_BEGIN_PROFILER();
        return mFilePath;
    }
}// namespace mikoto::scene
