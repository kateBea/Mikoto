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

#include <Application/EditorState.hh>
#include <Application/SettingsUndo.hh>
#include <Application/UndoHistory.hh>

#include <Memory/HeapAllocator.hh>

#include <Project/Project.hh>
#include <Scene/SceneCamera.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    auto CaptureProjectSettings( const EditorState &state ) -> eastl::optional<eastl::string> {
        const memory::AllocationScope memoryOwner{ "Editor/Undo history" };

        if ( !state.mEditorCamera || !state.mEditorRenderer ) {
            return eastl::nullopt;
        }

        return project::Project::CaptureEditorSettings( *state.mEditorCamera, state.mEditorRenderer->GetSettings() );
    }

    static auto ApplyProjectSettings( EditorState &state, const eastl::string &text ) -> void {
        if ( !state.mEditorCamera || !state.mEditorRenderer ) {
            return;
        }

        // Renderer fields the project file does not save return to their defaults.
        auto settings{ state.mEditorRenderer->GetSettings() };
        project::Project::ApplyEditorSettings( text, *state.mEditorCamera, settings );
        state.mEditorRenderer->ApplySettings( settings );
    }

    auto RecordProjectSettings( EditorState &state, eastl::string before, eastl::string after ) -> void {
        const auto memory{ before.size() + after.size() };

        state.mUndo.Push( state, MKT_LOC( "undo_edit_project_settings" ),
            eastl::make_unique<UndoSnapshotCommand<eastl::string>>( UndoDocument{ .mKind = UndoDocumentKind::eProjectSettings },
                eastl::move( before ), eastl::move( after ), ApplyProjectSettings, memory ) );
    }
}// namespace mikoto::editor
