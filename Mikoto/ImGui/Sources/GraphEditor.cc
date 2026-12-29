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

#include <Core/Core.hh>
#include <Core/Profiler.hh>

#include <ImGui/GraphEditor.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

namespace mikoto::imgui {
    auto GraphNodeSearch::Open( core::u64 originPin, ImVec2 position ) -> void {
        mOriginPin = originPin;
        mPosition = position;
        mFilter.Clear();
        mRequested = true;
    }

    auto GraphNodeSearch::Reset() -> void {
        mOriginPin = 0;
        mRequested = false;
        mFilter.Clear();
    }

    auto GraphNodeSearch::Begin( core::cstr id ) -> bool {
        const bool focus{ mRequested };
        if ( mRequested ) {
            // Popups use ordinary ImGui screen coordinates, outside the canvas.
            mPopupPosition = ImGui::GetMousePos();
            ImGui::OpenPopup( id );
            mRequested = false;
        }
        
        ImGui::SetNextWindowPos( mPopupPosition, ImGuiCond_Appearing );
        ImGui::SetNextWindowSizeConstraints( { 300.0f, 160.0f }, { 520.0f, 520.0f } );
        
        if ( !ImGui::BeginPopup( id ) ) {
            return false;
        }

        ImGui::TextUnformatted( mOriginPin ? "Compatible nodes" : "Add node" );
        
        if ( focus ) {
            ImGui::SetKeyboardFocusHere();
        }

        mFilter.Draw( "##Search nodes", -1.0f );
        
        ImGui::Separator();
        
        return true;
    }

    auto GraphNodeSearch::End() -> void {
        ImGui::EndPopup();
    }

    auto GraphNodeSearch::IsMatch( core::cstr label ) const -> bool {
        return mFilter.PassFilter( label );
    }

    auto GraphNodeSearch::GetOriginPin() const -> core::u64 {
        return mOriginPin;
    }

    auto GraphNodeSearch::GetPosition() const -> ImVec2 {
        return mPosition;
    }

    NodeEditorContext::~NodeEditorContext() {
        MKT_BEGIN_PROFILER();

        if ( mContext ) {
            ax::NodeEditor::DestroyEditor( mContext );
        }
    }

    auto NodeEditorContext::Reset() -> void {
        if ( mContext ) {
            ax::NodeEditor::DestroyEditor( mContext );
            mContext = nullptr;
        }
    }

    auto NodeEditorContext::Get() -> ax::NodeEditor::EditorContext* {
        MKT_BEGIN_PROFILER();

        if ( !mContext ) {
            ax::NodeEditor::Config config{};
            config.SettingsFile = nullptr;
            config.EnableSmoothZoom = true;
            mContext = ax::NodeEditor::CreateEditor( &config );
        }

        return mContext;
    }

    NodeEditorScope::NodeEditorScope( NodeEditorContext& context )
        : mPrevious{ ax::NodeEditor::GetCurrentEditor() } {
        MKT_BEGIN_PROFILER();
        ax::NodeEditor::SetCurrentEditor( context.Get() );
    }

    NodeEditorScope::~NodeEditorScope() {
        MKT_BEGIN_PROFILER();
        ax::NodeEditor::SetCurrentEditor( mPrevious );
    }
}
