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

#include <cfloat>
#include <utility>

#include <EASTL/algorithm.h>

#include <Application/BehaviourFieldsEditor.hh>
#include <Application/ComponentCatalog.hh>
#include <Application/EditorState.hh>
#include <Application/PrefabInspector.hh>

#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/IconsMaterialDesignIcons.h>
#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>

#include <Scene/Component.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {
    using Kind = scene::PrefabChange::Kind;

    static constexpr core::cstr kBehavioursKey{ "Behaviours" };
    static constexpr core::cstr kFieldsKey{ "Fields" };
    static constexpr eastl::string_view kComponentSuffix{ "Component" };

    // What a PrefabChange says for a thing with values of its own.
    static constexpr core::cstr kManyValues{ "..." };

    // More than these have to be opened.
    static constexpr core::usize kShownChanges{ 4 };

    // On the left edge of a component's header.
    static constexpr core::f32 kHeaderMarkWidth{ 3.0f };

    // How a row of changes shares the width between what it is and its value.
    static constexpr core::f32 kWhatShare{ 3.0f };
    static constexpr core::f32 kValueShare{ 2.0f };

    // A component as the editor calls it.
    static auto GetComponentLabel( const std::string &key ) -> eastl::string {
        if ( key == kBehavioursKey ) {
            return MKT_LOC( "prefab_scripts" );
        }

        if ( const auto *entry{ FindComponentEntry( eastl::string_view{ key.data(), key.size() } ) } ) {
            return entry->mTranslation ? MKT_LOC( entry->mTranslation ) : entry->mLabel;
        }

        eastl::string_view name{ key.data(), key.size() };

        if ( name.size() > kComponentSuffix.size() && name.ends_with( kComponentSuffix ) ) {
            name.remove_suffix( kComponentSuffix.size() );
        }

        return BehaviourFieldsEditor::MakeLabel( name );
    }

    static auto IsNumber( const std::string &text ) -> bool {
        return !text.empty() && std::all_of( text.begin(), text.end(), []( const char letter ) { return letter >= '0' && letter <= '9'; } );
    }

    static auto IsScriptField( const scene::PrefabChange &change ) -> bool {
        return change.mPath.size() == 4 && change.mPath[0] == kBehavioursKey && change.mPath[2] == kFieldsKey;
    }

    // The value's name without that of its component.
    static auto GetValueLabel( const scene::PrefabChange &change ) -> eastl::string {
        eastl::string label{};

        for ( core::usize index{ 1 }; index < change.mPath.size(); ++index ) {
            const auto &name{ change.mPath[index] };

            if ( IsScriptField( change ) && index + 1 < change.mPath.size() ) {
                continue;
            }

            label += label.empty() ? "" : " \u203A ";
            label += IsNumber( name ) ? eastl::string{ name.c_str() } : BehaviourFieldsEditor::MakeLabel( { name.data(), name.size() } );
        }

        return label;
    }

    // The prefab's root needs no name.
    static auto Describe( const scene::PrefabChange &change, const core::u64 root ) -> eastl::string {
        eastl::string text{ change.mActor == root ? "" : change.mActorName.c_str() };

        if ( !change.mPath.empty() ) {
            text += text.empty() ? "" : " \u203A ";
            text += GetComponentLabel( change.mPath.front() );
        }

        if ( const auto value{ GetValueLabel( change ) }; !value.empty() ) {
            text += " \u203A ";
            text += value;
        }

        return text;
    }

    static auto GetValueText( const scene::PrefabChange &change ) -> eastl::string {
        switch ( change.mKind ) {
            case Kind::eAddedActor:
            case Kind::eAddedComponent: return MKT_LOC( "prefab_added_here" );
            case Kind::eRemovedActor:
            case Kind::eRemovedComponent: return MKT_LOC( "prefab_removed_here" );
            case Kind::eValue: break;
        }

        if ( change.mPrefabValue.empty() && change.mValue == kManyValues ) {
            return MKT_LOC( "prefab_added_here" );
        }

        return change.mValue.empty() ? MKT_LOC( "prefab_removed_here" ) : eastl::string{ change.mValue.c_str() };
    }

    static auto DrawNote( const core::cstr text ) -> void {
        ImGui::PushStyleColor( ImGuiCol_Text, ImGui::GetStyleColorVec4( ImGuiCol_TextDisabled ) );
        ImGui::TextWrapped( "%s", text );
        ImGui::PopStyleColor();
    }

    // Text that ends with the column; whole in a tooltip when it doesn't fit.
    static auto DrawCell( const eastl::string &text ) -> void {
        const core::f32 width{ ImGui::GetContentRegionAvail().x };
        ImGui::AlignTextToFramePadding();
        const auto start{ ImGui::GetCursorScreenPos() };
        const auto size{ ImGui::CalcTextSize( text.c_str() ) };
        const core::f32 top{ start.y + ImGui::GetStyle().FramePadding.y };
        ImGui::Dummy( { width, ImGui::GetFrameHeight() } );
        ImGui::RenderTextEllipsis( ImGui::GetWindowDrawList(), { start.x, top }, { start.x + width, top + size.y }, start.x + width, text.c_str(), nullptr, &size );

        if ( size.x > width ) {
            imgui::widget::ItemTooltip( "%s", text.c_str() );
        }
    }

    auto PrefabInspector::DrawCopyNote( EditorState &state ) -> void {
        DrawNote( MKT_LOC( "prefab_note_copy" ).c_str() );

        if ( mPrefab.mIsMissing || state.mRuntimeActive ) {
            return;
        }

        const auto label{ mPrefab.mCount > 1 ? string::Format( fmt::runtime( MKT_LOC( "prefab_link_copies" ).c_str() ), mPrefab.mCount ) : MKT_LOC( "prefab_link_copy" ) };

        if ( ImGui::Button( label.c_str(), { -FLT_MIN, 0.0f } ) ) {
            state.mPlacedPrefabs.LinkCopies( mPrefab.mFile );
        }

        imgui::SetCursorHandOnLastItemHovered();
    }

    auto PrefabInspector::DrawChanges( EditorState &state ) -> void {
        const auto title{ string::Format( fmt::runtime( MKT_LOC( "prefab_changes" ).c_str() ), mPrefab.mChanges.size() ) };
        const auto flags{ mPrefab.mChanges.size() <= kShownChanges ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None };

        if ( !ImGui::TreeNodeEx( "##Changes", flags | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", title.c_str() ) ) {
            return;
        }

        if ( !ImGui::BeginTable( "##ChangeRows", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_NoSavedSettings ) ) {
            return;
        }

        const core::f32 button{ ImGui::GetFrameHeight() };
        const core::f32 gap{ ImGui::GetStyle().ItemInnerSpacing.x };
        ImGui::TableSetupColumn( "What", ImGuiTableColumnFlags_WidthStretch, kWhatShare );
        ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, kValueShare );
        ImGui::TableSetupColumn( "Buttons", ImGuiTableColumnFlags_WidthFixed, button * 2.0f + gap );

        for ( core::usize index{}; index < mPrefab.mChanges.size(); ++index ) {
            const auto &change{ mPrefab.mChanges[index] };
            ImGui::PushID( static_cast<int>( index ) );
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            DrawCell( Describe( change, mPrefab.mRoot ) );
            ImGui::TableNextColumn();
            DrawCell( GetValueText( change ) );
            ImGui::TableNextColumn();

            if ( DrawTakeBackButton( "##TakeBack", change.mPrefabValue.c_str() ) ) {
                state.mPlacedPrefabs.TakeBack( mPrefab.mRoot, { change } );
            }

            ImGui::SameLine( 0.0f, gap );

            if ( imgui::widget::IconButton( "##Apply", ICON_MD_FILE_UPLOAD, { button, button } ) ) {
                state.mPlacedPrefabs.Apply( mPrefab.mRoot, { change } );
            }

            imgui::widget::ItemTooltip( "%s", MKT_LOC( "prefab_apply_one" ).c_str() );
            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    auto PrefabInspector::DrawCard( EditorState &state, const scene::Actor &actor ) -> void {
        const auto *prefab{ state.mPlacedPrefabs.Find( state, actor ) };
        mPrefab = prefab ? *prefab : PlacedPrefab{};
        mActor = actor.GetComponent<scene::TagComponent>().GetGuid();

        if ( !prefab ) {
            return;
        }

        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, { 10.0f, 9.0f } );
        const bool isShown{ ImGui::BeginChild( "##PrefabCard", { 0.0f, 0.0f }, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY ) };
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        if ( isShown ) {
            const core::f32 button{ ImGui::GetFrameHeight() };
            const core::f32 end{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::ePrefab ), "%s", ICON_MDI_PACKAGE_VARIANT_CLOSED );
            ImGui::SameLine();
            imgui::widget::StrongText( mPrefab.mName.c_str() );

            if ( mPrefab.mIsLinked ) {
                ImGui::SameLine();
                const auto count{ mPrefab.mCount == 1 ? MKT_LOC( "prefab_placed_once" ) : string::Format( fmt::runtime( MKT_LOC( "prefab_placed" ).c_str() ), mPrefab.mCount ) };
                ImGui::TextDisabled( "%s", count.c_str() );
            }

            const auto open{ MKT_LOC( "prefab_open" ) };
            const core::f32 openWidth{ ImGui::CalcTextSize( open.c_str() ).x + ImGui::GetStyle().FramePadding.x * 2.0f };
            const core::f32 buttonGap{ ImGui::GetStyle().ItemInnerSpacing.x };
            ImGui::SameLine();

            // On a line of its own when there isn't room.
            const bool hasRoom{ ImGui::GetCursorPosX() + openWidth + button + buttonGap <= end };

            if ( !hasRoom ) {
                ImGui::NewLine();
            }

            ImGui::SetCursorPosX( hasRoom ? end - button - buttonGap - openWidth : end - ImGui::GetContentRegionAvail().x );
            ImGui::BeginDisabled( mPrefab.mIsMissing || state.mRuntimeActive );

            if ( ImGui::Button( open.c_str(), { hasRoom ? openWidth : ImGui::GetContentRegionAvail().x - button - buttonGap, 0.0f } ) ) {
                state.mOpen.mPrefab.Request( mPrefab.mFile );
            }

            imgui::SetCursorHandOnLastItemHovered();
            ImGui::EndDisabled();
            ImGui::SameLine( 0.0f, buttonGap );
            ImGui::BeginDisabled( mPrefab.mIsMissing );

            if ( imgui::widget::IconButton( "##ShowFile", ICON_MD_FOLDER_OPEN, { button, button } ) ) {
                filesystem::OpenInExplorer( mPrefab.mFile );
            }

            ImGui::EndDisabled();
            imgui::widget::ItemTooltip( "%s", mPrefab.mFile.GetC_Str() );

            if ( !mPrefab.mBase.empty() ) {
                DrawNote( string::Format( fmt::runtime( MKT_LOC( "prefab_variant_of" ).c_str() ), mPrefab.mBase ).c_str() );
            }

            if ( !mPrefab.mIsLinked ) {
                DrawCopyNote( state );
            }
            else if ( mPrefab.mIsMissing ) {
                ImGui::PushStyleColor( ImGuiCol_Text, imgui::GetColor( imgui::ThemeColor::eWarning ) );
                ImGui::TextWrapped( "%s", MKT_LOC( "prefab_note_missing" ).c_str() );
                ImGui::PopStyleColor();
            }
            else if ( !state.mRuntimeActive ) {
                const core::f32 gap{ ImGui::GetStyle().ItemSpacing.x };
                const auto apply{ imgui::widget::LocalizedLabel( "prefab_apply_all", "ApplyAll" ) };
                const auto takeBack{ imgui::widget::LocalizedLabel( "prefab_take_all_back", "TakeAllBack" ) };
                const core::f32 text{ eastl::max( ImGui::CalcTextSize( apply.c_str(), nullptr, true ).x, ImGui::CalcTextSize( takeBack.c_str(), nullptr, true ).x ) };
                const core::f32 half{ ( ImGui::GetContentRegionAvail().x - gap ) * 0.5f };

                // One below the other when they don't fit.
                const bool isBeside{ half >= text + ImGui::GetStyle().FramePadding.x * 2.0f };
                const ImVec2 size{ isBeside ? half : -FLT_MIN, 0.0f };
                ImGui::BeginDisabled( mPrefab.mChanges.empty() );

                if ( ImGui::Button( apply.c_str(), size ) ) {
                    state.mPlacedPrefabs.Apply( mPrefab.mRoot, mPrefab.mChanges );
                }

                imgui::SetCursorHandOnLastItemHovered();

                if ( isBeside ) {
                    ImGui::SameLine( 0.0f, gap );
                }

                if ( ImGui::Button( takeBack.c_str(), size ) ) {
                    state.mPlacedPrefabs.TakeBack( mPrefab.mRoot, mPrefab.mChanges );
                }

                imgui::SetCursorHandOnLastItemHovered();
                ImGui::EndDisabled();

                if ( mPrefab.mChanges.empty() ) {
                    DrawNote( MKT_LOC( "prefab_note_same" ).c_str() );
                }
                else {
                    DrawNote( MKT_LOC( "prefab_note_changed" ).c_str() );
                    DrawChanges( state );
                }
            }
        }

        ImGui::EndChild();
        ImGui::Spacing();
    }

    auto PrefabInspector::BeginComponent( const eastl::string_view key ) -> void {
        mChanges.clear();
        mMarks.clear();

        for ( const auto &change: mPrefab.mChanges ) {
            if ( change.mActor != mActor || change.mPath.empty() || change.mKind == Kind::eRemovedComponent || change.mKind == Kind::eRemovedActor ||
                 eastl::string_view{ change.mPath.front().data(), change.mPath.front().size() } != key ) {
                continue;
            }

            // One of several things that are alike can't be told by its name.
            const bool isOneOfMany{ !IsScriptField( change ) && std::any_of( change.mPath.begin(), change.mPath.end(), IsNumber ) };
            mChanges.push_back( change );
            mMarks.push_back( {
                .mName = change.mPath.size() < 2 || isOneOfMany ? "" : change.mPath.back().c_str(),
                .mScope = IsScriptField( change ) ? change.mPath[1].c_str() : "",
                .mOriginal = change.mPrefabValue.c_str(),
            } );
        }

        if ( !mMarks.empty() ) {
            mScope.emplace( eastl::span<MarkedProperty>{ mMarks.data(), mMarks.size() } );
        }
    }

    auto PrefabInspector::MarkHeader( const ImVec2 &minimum, const ImVec2 &maximum ) const -> void {
        if ( !mMarks.empty() ) {
            ImGui::GetWindowDrawList()->AddRectFilled( minimum, { minimum.x + kHeaderMarkWidth, maximum.y }, imgui::GetColorU32( imgui::ThemeColor::eAccent ) );
        }
    }

    auto PrefabInspector::DrawOtherValues() -> void {
        for ( core::usize index{}; index < mMarks.size(); ++index ) {
            auto &mark{ mMarks[index] };
            const auto &change{ mChanges[index] };

            if ( mark.mIsDrawn ) {
                continue;
            }

            if ( change.mKind == Kind::eAddedComponent ) {
                DrawNote( MKT_LOC( "prefab_component_added" ).c_str() );
                continue;
            }

            // A row of its own, with a name that it can only have here.
            ImGui::PushID( static_cast<int>( index ) );
            const auto label{ GetValueLabel( change ) };
            mark.mName = label;
            mark.mScope.clear();
            ( void )PropertyLabel( label );
            DrawCell( GetValueText( change ) );
            ImGui::PopID();
        }
    }

    auto PrefabInspector::EndComponent( EditorState &state ) -> void {
        mScope.reset();

        for ( core::usize index{}; index < mMarks.size(); ++index ) {
            if ( mMarks[index].mIsTakenBack ) {
                state.mPlacedPrefabs.TakeBack( mPrefab.mRoot, { mChanges[index] } );
            }
        }
    }
}// namespace mikoto::editor
