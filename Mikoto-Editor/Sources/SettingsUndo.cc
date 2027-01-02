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

#include <string>

#include <Application/EditorState.hh>
#include <Application/ProjectView.hh>
#include <Application/SettingsUndo.hh>
#include <Application/UndoHistory.hh>

#include <Core/YamlParser.hh>

#include <Memory/HeapAllocator.hh>

#include <Project/Project.hh>
#include <Scene/SceneCamera.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr core::cstr kRendererKey{ "Renderer" };

    auto CaptureProjectSettings( const EditorState &state ) -> eastl::optional<eastl::string> {
        const memory::AllocationScope memoryOwner{ "Editor/Undo history" };

        if ( !state.mEditorCamera || !state.mEditorRenderer ) {
            return eastl::nullopt;
        }

        // Navigation moves these every frame; undo must never move the view.
        auto camera{ WriteEditorCamera( *state.mEditorCamera ) };
        camera.remove( "Position" );
        camera.remove( "Direction" );
        camera.remove( "OrbitDistance" );

        yaml::Node document;
        document[kEditorCameraSection] = camera;
        document[kSceneViewSection] = WriteSceneViewStyle( state.mSceneViewStyle );
        document[kRendererKey] = core::YamlParser::Parse( std::string{ project::Project::WriteRendererSettings( state.mEditorRenderer->GetSettings() ).c_str() } );
        return eastl::string{ core::YamlParser::Write( document ).c_str() };
    }

    auto ApplyProjectSettings( EditorState &state, const eastl::string &text ) -> void {
        if ( !state.mEditorCamera || !state.mEditorRenderer ) {
            return;
        }

        const auto document{ core::YamlParser::Parse( std::string{ text.c_str(), text.size() } ) };
        ReadEditorCamera( document[kEditorCameraSection], *state.mEditorCamera );
        state.mSceneViewStyle = ReadSceneViewStyle( document[kSceneViewSection] );
        state.mEditorRenderer->ApplySettings( project::Project::ReadRendererSettings( core::YamlParser::Write( document[kRendererKey] ).c_str() ) );
    }

    auto RecordProjectSettings( EditorState &state, eastl::string before, eastl::string after ) -> void {
        const auto memory{ before.size() + after.size() };

        state.mUndo.Push( state, MKT_LOC( "undo_edit_project_settings" ),
            eastl::make_unique<UndoSnapshotCommand<eastl::string>>( UndoDocument{ .mKind = UndoDocumentKind::eProjectSettings },
                eastl::move( before ), eastl::move( after ), ApplyProjectSettings, memory ) );
    }
}// namespace mikoto::editor
