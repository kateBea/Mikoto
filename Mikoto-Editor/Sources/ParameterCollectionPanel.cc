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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>
#include <EASTL/optional.h>

#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Utility.hh>

#include <Filesystem/FileSystem.hh>

#include <Application/ParameterCollectionFile.hh>
#include <Application/EditorState.hh>

#include <Core/Exception.hh>
#include <Text/LocalizationService.hh>
#include <Panels/ParameterCollectionPanel.hh>

namespace mikoto::editor {
    using namespace material::graph;

    static constexpr core::cstr kDiscardPopup{ "Discard collection changes" };
    static constexpr core::cstr kFileFilterName{ "Parameter collection" };
    static constexpr core::f32 kTypeWidth{ 80.0f };
    static constexpr core::usize kNameCapacity{ 256 };

    // Entry kinds as UE5 names them.
    static constexpr eastl::array<eastl::pair<ValueType, core::cstr>, 2> kEntryTypes{ {
        { ValueType::eFloat, "Scalar" },
        { ValueType::eFloat4, "Vector" },
    } };

    MKT_NODISCARD static auto GetEntryTypeName( ValueType type ) -> core::cstr {
        const auto found{ eastl::find_if( kEntryTypes.begin(), kEntryTypes.end(), [type]( const auto &entry ) { return entry.first == type; } ) };
        return found != kEntryTypes.end() ? found->second : "?";
    }

    ParameterCollectionPanel::ParameterCollectionPanel( const ParameterCollectionPanelCreateInfo &info )
        : Panel{ "Parameter Collection", "Parameter Collection", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    auto ParameterCollectionPanel::OnRender( core::f32 ) -> void {
        if ( const auto requested{ mState ? mState->mOpen.mParameterCollection.Take() : eastl::nullopt } ) {
            mPanelIsVisible = true;
            RequestOpen( *requested );
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
        mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mPath = mPath, .mCollection = mCollection }; };
        mUndoGesture.Begin( mState->mUndo, capture );

        DrawToolbar();
        DrawDiscardPrompt();
        ImGui::Separator();
        DrawEntries();

        if ( !mMessage.empty() ) {
            ImGui::Separator();
            ImGui::TextWrapped( "%s", mMessage.c_str() );
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = after.mPath.IsEmpty() ? eastl::string{ "Parameter collection" } : eastl::string{ after.mPath.GetPath() } };
            const auto memory{ core::YamlParser::Write( before.mCollection.Write() ).size() + core::YamlParser::Write( after.mCollection.Write() ).size() };

            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_parameters" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, memory ) );
        } );

        ImGui::End();
    }

    auto ParameterCollectionPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one collection: another file's unsaved changes are never discarded.
        if ( state.mPath.GetPath() != mPath.GetPath() && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Parameter Collection has unsaved changes to another file." );
        }

        mCollection = state.mCollection;
        mPath = state.mPath;
        mUnsaved = true;
        mPanelIsVisible = true;
    }

    auto ParameterCollectionPanel::DrawToolbar() -> void {
        if ( ImGui::Button( "New" ) ) {
            RequestOpen( {} );
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Open..." ) ) {
            const auto extension{ eastl::string{ filesystem::kMikotoParameterCollectionExtension } };

            if ( const auto chosen{ filesystem::OpenFileDialog( { { kFileFilterName, extension.c_str() } } ) }; !chosen.IsEmpty() ) {
                RequestOpen( chosen );
            }
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Save" ) ) {
            Save( false );
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Save as..." ) ) {
            Save( true );
        }

        ImGui::SameLine();
        const eastl::string name{ mPath.IsEmpty() ? eastl::string_view{ "Untitled collection" } : mPath.GetFilename() };
        ImGui::TextDisabled( "%s%s", name.c_str(), mUnsaved ? " *" : "" );
    }

    auto ParameterCollectionPanel::DrawEntries() -> void {
        auto &entries{ mCollection.mEntries };
        eastl::optional<core::usize> removed{};

        for ( core::usize i{}; i < entries.size(); ++i ) {
            auto &entry{ entries[i] };
            ImGui::PushID( static_cast<core::i32>( i ) );

            // Names must stay unique: materials find entries by name.
            eastl::array<char, kNameCapacity> buffer{};
            eastl::copy_n( entry.mName.data(), eastl::min( entry.mName.size(), buffer.size() - 1 ), buffer.data() );
            ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * 0.4f );

            if ( ImGui::InputText( "##Name", buffer.data(), buffer.size(), ImGuiInputTextFlags_EnterReturnsTrue ) ) {
                const eastl::string name{ buffer.data() };

                if ( !name.empty() && !mCollection.Find( name ) ) {
                    entry.mName = name;
                    mUnsaved = true;
                }
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth( kTypeWidth );

            if ( ImGui::BeginCombo( "##Type", GetEntryTypeName( entry.mValue.mType ) ) ) {
                for ( const auto &[type, label]: kEntryTypes ) {
                    if ( ImGui::Selectable( label, type == entry.mValue.mType ) && type != entry.mValue.mType ) {
                        entry.mValue = Value::Vector( GetComponentCount( type ), {} );
                        mUnsaved = true;
                    }
                }

                ImGui::EndCombo();
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth( -ImGui::GetFrameHeightWithSpacing() );

            if ( entry.mValue.mType == ValueType::eFloat ) {
                mUnsaved |= ImGui::DragFloat( "##Value", &entry.mValue.mNumber.x, .01f );
            }
            else {
                mUnsaved |= ImGui::DragFloat4( "##Value", &entry.mValue.mNumber.x, .01f );
            }

            ImGui::SameLine();

            if ( ImGui::Button( "x" ) ) {
                removed = i;
            }

            ImGui::PopID();
        }

        if ( removed ) {
            entries.erase( entries.begin() + *removed );
            mUnsaved = true;
        }

        // New entries get unique names: materials find entries by name.
        const auto add{ [&]( ValueType type, core::cstr base ) {
            eastl::string name{};

            for ( core::usize n{ entries.size() + 1 }; name.empty(); ++n ) {
                auto candidate{ eastl::string{ base } + std::to_string( n ).c_str() };

                if ( !mCollection.Find( candidate ) ) {
                    name = eastl::move( candidate );
                }
            }

            entries.push_back( { .mName = eastl::move( name ), .mValue = Value::Vector( GetComponentCount( type ), {} ) } );
            mUnsaved = true;
        } };

        if ( ImGui::Button( "Add scalar" ) ) {
            add( ValueType::eFloat, "Scalar " );
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Add vector" ) ) {
            add( ValueType::eFloat4, "Vector " );
        }
    }

    auto ParameterCollectionPanel::DrawDiscardPrompt() -> void {
        if ( mPendingOpen ) {
            ImGui::OpenPopup( kDiscardPopup );
            mPendingOpen = false;
        }

        if ( !imgui::widget::BeginDialog( kDiscardPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( "Discard the unsaved changes to this collection?" );

        if ( ImGui::Button( "Discard" ) ) {
            ImGui::CloseCurrentPopup();
            mUnsaved = false;
            RequestOpen( mPendingPath );
            mPendingPath = {};
        }

        ImGui::SameLine();

        if ( ImGui::Button( "Cancel" ) ) {
            ImGui::CloseCurrentPopup();
            mPendingPath = {};
        }

        imgui::widget::EndDialog();
    }

    auto ParameterCollectionPanel::RequestOpen( const filesystem::Path &path ) -> void {
        if ( mUnsaved ) {
            mPendingPath = path;
            mPendingOpen = true;
        }
        else if ( path.IsEmpty() ) {
            mCollection = {};
            mPath = {};
            mMessage.clear();
        }
        else {
            Open( path );
        }
    }

    auto ParameterCollectionPanel::Open( const filesystem::Path &path ) -> void {
        auto collection{ ReadParameterCollection( path ) };

        if ( !collection ) {
            mMessage = eastl::string{ "'" } + path.GetC_Str() + "' is not a parameter collection.";
            return;
        }

        mCollection = eastl::move( *collection );
        mPath = path;
        mUnsaved = false;
        mMessage.clear();
    }

    auto ParameterCollectionPanel::Save( bool choosePath ) -> void {
        auto path{ mPath };

        if ( choosePath || path.IsEmpty() ) {
            const auto extension{ eastl::string{ filesystem::kMikotoParameterCollectionExtension } };
            path = filesystem::SaveFileDialog( "Parameters." + extension, { { kFileFilterName, extension.c_str() } } );
        }

        if ( path.IsEmpty() ) {
            return;
        }

        try {
            mPath = WriteParameterCollection( mCollection, path );
            mUnsaved = false;
            mMessage = "Saved; materials using this collection now read these values.";
        }
        catch ( const std::exception &error ) {
            mMessage = error.what();
        }
    }
}// namespace mikoto::editor
