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

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <Application/MorphInspector.hh>
#include <Application/PropertyWidgets.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/ClipSettingsPanel.hh>

#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using namespace mikoto::animation;

    static constexpr f32 kPreviewShare{ 0.55f };
    static constexpr f32 kRulerHeight{ 22.0f };
    static constexpr f32 kEventHeight{ 34.0f };
    static constexpr f32 kCurveHeight{ 70.0f };
    static constexpr f32 kKeyRadius{ 5.0f };
    // Marks on the ruler stand at least this far apart.
    static constexpr f32 kMarkSpacing{ 60.0f };
    static constexpr f32 kMarkStep{ 0.1f };
    static constexpr f32 kNudge{ 0.005f };
    // By how the root's motion is used.
    static constexpr eastl::array<cstr, static_cast<usize>( RootMotion::eCount )> kRootMotionKeys{ "clip_root_keep", "clip_root_extract", "clip_root_drop" };

    static auto Label( const cstr key ) -> eastl::string {
        return imgui::widget::LocalizedLabel( key );
    }

    auto ClipSettingsPanel::Track::ToScreen( const f32 seconds ) const -> f32 {
        return mOrigin.x + seconds / mDuration * mWidth;
    }

    auto ClipSettingsPanel::Track::ToSeconds( const f32 place ) const -> f32 {
        return glm::clamp( ( place - mOrigin.x ) / mWidth, 0.0f, 1.0f ) * mDuration;
    }

    ClipSettingsPanel::ClipSettingsPanel( const ClipSettingsPanelCreateInfo &info )
        : Panel{ "Clip Settings", "Clip Settings", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_TIMELINE, mPanelName );
    }

    // ---------------------------------------------------------------- The document

    auto ClipSettingsPanel::Changed() -> void {
        mUnsaved = true;
        mFile.Preview( mModel );
    }

    auto ClipSettingsPanel::Save() -> void {
        if ( mFile.Save( mModel ) ) {
            mUnsaved = false;
            mMessage.clear();
        }
        else {
            mMessage = string::Format( fmt::runtime( MKT_LOC( "anim_cannot_save" ).c_str() ), ClipSettingsFile::GetPath( mModel ).GetC_Str() );
        }
    }

    auto ClipSettingsPanel::Open( const ClipSettingsRequest &request ) -> void {
        if ( !( request.mModel == mModel ) ) {
            const auto file{ ClipSettingsFile::Load( request.mModel ) };
            mFile = file ? *file : ClipSettingsFile{};
            mModel = request.mModel;
            mUnsaved = false;
        }

        mClip = request.mClip;
        mSelection = {};
        mTime = 0.0f;
        mMessage.clear();
    }

    auto ClipSettingsPanel::RequestOpen( const ClipSettingsRequest &request ) -> void {
        if ( mUnsaved && !( request.mModel == mModel ) ) {
            mPending = request;
            mAsksToDiscard = true;
        }
        else {
            Open( request );
        }
    }

    auto ClipSettingsPanel::ApplyUndoState( const UndoState &state ) -> void {
        // The panel holds one model's clips: another's unsaved changes are never dropped.
        if ( !( state.mModel == mModel ) && mUnsaved ) {
            MKT_THROW_RUNTIME_ERROR( "The Clip Settings have unsaved changes to another model." );
        }

        mModel = state.mModel;
        mFile = state.mFile;
        mSelection = {};
        mPanelIsVisible = true;
        Changed();
    }

    auto ClipSettingsPanel::DrawDiscardPrompt() -> void {
        const auto title{ Label( "anim_discard_title" ) };

        if ( eastl::exchange( mAsksToDiscard, false ) ) {
            ImGui::OpenPopup( title.c_str() );
        }

        if ( !imgui::widget::BeginDialog( title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize ) ) {
            return;
        }

        ImGui::TextUnformatted( MKT_LOC( "anim_discard_text" ).c_str() );

        const auto open{ [this] {
            ImGui::CloseCurrentPopup();
            Open( *mPending );
            mPending.reset();
        } };

        if ( ImGui::Button( Label( "anim_save_and_open" ).c_str() ) ) {
            Save();
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_discard" ).c_str() ) ) {
            // Characters go by the file again.
            ClipSettingsFile::Reload( mModel );
            open();
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "anim_cancel" ).c_str() ) ) {
            ImGui::CloseCurrentPopup();
        }

        imgui::widget::EndDialog();
    }

    // ---------------------------------------------------------------- The window

    auto ClipSettingsPanel::OnRender( const f32 timeStep ) -> void {
        if ( const auto requested{ mState->mOpen.mClipSettings.Take() } ) {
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

        DrawDiscardPrompt();

        if ( mModel.IsEmpty() ) {
            ImGui::TextWrapped( "%s", MKT_LOC( "clip_help" ).c_str() );
            DrawToolbar();
            ImGui::End();
            return;
        }

        const auto capture = [this]() -> eastl::optional<UndoState> { return UndoState{ .mModel = mModel, .mFile = mFile }; };
        mUndoGesture.Begin( mState->mUndo, capture );
        DrawToolbar();
        const auto size{ ImGui::GetContentRegionAvail() };

        if ( ImGui::BeginTable( "Layout", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, size ) ) {
            ImGui::TableSetupColumn( "Clips", ImGuiTableColumnFlags_WidthFixed, mListWidth );
            ImGui::TableSetupColumn( "Timeline", ImGuiTableColumnFlags_WidthStretch );
            ImGui::TableSetupColumn( "Details", ImGuiTableColumnFlags_WidthFixed, mDetailsWidth );
            ImGui::TableNextRow( 0, size.y );

            ImGui::TableNextColumn();
            DrawClips();

            ImGui::TableNextColumn();
            DrawPreview( { ImGui::GetContentRegionAvail().x, size.y * kPreviewShare }, timeStep );
            const auto *animator{ mPreview.GetAnimator() };
            const auto *clip{ animator && !mClip.empty() ? animator->GetCurrentAnimation() : nullptr };

            if ( clip && clip->GetDuration() > 0.0f ) {
                // Looking at a clip does not make settings for it.
                const auto *present{ mFile.Find( mClip ) };
                auto settings{ present ? *present : ClipSettings{ .mClip = mClip } };
                const auto before{ settings };

                if ( ImGui::BeginChild( "Timeline" ) ) {
                    DrawTimeline( settings, clip->GetDuration() );
                }

                ImGui::EndChild();
                ImGui::TableNextColumn();
                DrawDetails( settings, clip->GetDuration() );

                if ( !( settings == before ) ) {
                    mFile.Edit( mClip ) = eastl::move( settings );
                    Changed();
                }
            }

            ImGui::EndTable();
        }

        mUndoGesture.End( mState->mUndo, capture, [this]( UndoState before, UndoState after ) {
            const UndoDocument document{ .mKind = UndoDocumentKind::eAsset, .mName = eastl::string{ ClipSettingsFile::GetPath( after.mModel ).GetPath() } };
            mState->mUndo.Push( *mState, MKT_LOC( "undo_edit_clip_settings" ),
                eastl::make_unique<UndoSnapshotCommand<UndoState>>( document, eastl::move( before ), eastl::move( after ),
                    [this]( EditorState &, const UndoState &state ) { ApplyUndoState( state ); }, 2 * sizeof( UndoState ) ) );
        } );

        ImGui::End();
    }

    auto ClipSettingsPanel::DrawToolbar() -> void {
        if ( ImGui::Button( Label( "anim_open" ).c_str() ) ) {
            if ( const auto path{ filesystem::OpenFileDialog( { { MKT_LOC( "anim_character_model" ).c_str(), "glb,gltf,fbx" } } ) }; !path.IsEmpty() ) {
                RequestOpen( { .mModel = path } );
            }
        }

        if ( !mModel.IsEmpty() ) {
            ImGui::SameLine();
            ImGui::BeginDisabled( !mUnsaved );

            if ( ImGui::Button( Label( "anim_save" ).c_str() ) ) {
                Save();
            }

            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled( "%s%s", eastl::string{ mModel.GetFilename() }.c_str(), mUnsaved ? " *" : "" );
        }

        if ( !mMessage.empty() ) {
            ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eError ), "%s", mMessage.c_str() );
        }
    }

    auto ClipSettingsPanel::DrawClips() -> void {
        const auto *animator{ mPreview.GetAnimator() };

        if ( !animator ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "rig_loading" ).c_str() );
            return;
        }

        imgui::widget::SearchFilter( "##ClipFilter", mFilter, MKT_LOC( "anim_search" ) );

        if ( ImGui::BeginChild( "Clips" ) ) {
            for ( const auto &[name, clip]: animator->GetAnimationList() ) {
                if ( !mFilter.PassFilter( name.c_str() ) ) {
                    continue;
                }

                if ( ImGui::Selectable( name.c_str(), name == mClip ) ) {
                    Open( { .mModel = mModel, .mClip = name } );
                }

                // The ones with something set.
                if ( const auto *settings{ mFile.Find( name ) }; settings && !settings->IsPlain() ) {
                    ImGui::SameLine();
                    ImGui::TextColored( imgui::GetColor( imgui::ThemeColor::eTimelineKey ), "*" );
                }
            }
        }

        ImGui::EndChild();
    }

    // The panel keeps the time, so the character stands wherever the line on the timeline does.
    auto ClipSettingsPanel::DrawPreview( const ImVec2 size, const f32 seconds ) -> void {
        mPreview.SetModel( mModel );
        auto *animator{ mPreview.GetAnimator() };

        if ( animator && !mClip.empty() ) {
            const auto *current{ animator->GetCurrentAnimation() };

            if ( !current || current->GetName() != mClip ) {
                animator->SetCurrentAnimation( mClip );
                current = animator->GetCurrentAnimation();
            }

            if ( current && current->GetDuration() > 0.0f ) {
                mTime = mPlays ? glm::mod( mTime + seconds, current->GetDuration() ) : mTime;
                animator->SetAnimationTime( mTime );
                animator->EvaluatePose();
            }
        }

        mPreview.Draw( { size.x, size.y - ImGui::GetFrameHeightWithSpacing() }, seconds );

        if ( ImGui::Button( mPlays ? Label( "anim_pause" ).c_str() : Label( "anim_play" ).c_str() ) ) {
            mPlays = !mPlays;
        }

        ImGui::SameLine();
        ImGui::Text( "%.2f s", mTime );
    }

    // ---------------------------------------------------------------- The timeline

    auto ClipSettingsPanel::DrawTimeline( ClipSettings &settings, const f32 duration ) -> void {
        const Track track{
            .mOrigin = { ImGui::GetCursorScreenPos().x + kKeyRadius, ImGui::GetCursorScreenPos().y },
            .mWidth = ImGui::GetContentRegionAvail().x - kKeyRadius * 2.0f,
            .mDuration = duration,
        };

        if ( track.mWidth <= 0.0f ) {
            return;
        }

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto line{ imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) };
        const auto text{ imgui::GetColorU32( imgui::ThemeColor::eTimelineText ) };
        const auto top{ track.mOrigin.y };

        // The ruler, on which the time is dragged.
        ImGui::InvisibleButton( "Ruler", { ImGui::GetContentRegionAvail().x, kRulerHeight } );
        draw->AddRectFilled( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), imgui::GetColorU32( imgui::ThemeColor::eTimelineRuler ) );

        if ( ImGui::IsItemActive() ) {
            mTime = track.ToSeconds( ImGui::GetMousePos().x );
            mPlays = false;
        }

        const auto marks{ glm::max( glm::ceil( kMarkSpacing / track.mWidth * duration / kMarkStep ), 1.0f ) * kMarkStep };

        for ( f32 seconds{}; seconds <= duration; seconds += marks ) {
            const auto place{ track.ToScreen( seconds ) };
            draw->AddLine( { place, top + kRulerHeight * 0.6f }, { place, top + kRulerHeight }, line );
            draw->AddText( { place + 2.0f, top }, text, string::Format( "{:.1f}", seconds ).c_str() );
        }

        DrawEvents( settings, track );

        for ( usize index{}; index < settings.mCurves.size(); ++index ) {
            DrawCurve( settings.mCurves[index], index, track );
        }

        const auto now{ track.ToScreen( mTime ) };
        draw->AddLine( { now, top }, { now, ImGui::GetCursorScreenPos().y }, imgui::GetColorU32( imgui::ThemeColor::eTimelinePlayhead ), 2.0f );

        if ( ImGui::Button( Label( "clip_add_event" ).c_str() ) ) {
            settings.mEvents.push_back( { .mName = MKT_LOC( "clip_event" ), .mTime = mTime } );
            mSelection = { .mKind = ItemKind::eEvent, .mIndex = settings.mEvents.size() - 1 };
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "clip_add_curve" ).c_str() ) ) {
            settings.mCurves.push_back( { .mName = MKT_LOC( "clip_curve" ), .mKeys = { { .mTime = 0.0f, .mValue = 0.0f }, { .mTime = duration, .mValue = 0.0f } } } );
            mSelection = { .mKind = ItemKind::eKey, .mCurve = settings.mCurves.size() - 1 };
        }

        DrawMorphButton( settings, duration );
        ImGui::TextDisabled( "%s", MKT_LOC( "clip_timeline_help" ).c_str() );
    }

    // A curve with the name of a morph target moves the face along with the clip.
    auto ClipSettingsPanel::DrawMorphButton( ClipSettings &settings, const f32 duration ) -> void {
        const auto *animator{ mPreview.GetAnimator() };
        const auto names{ animator && animator->GetModel() ? MorphInspector::GetNames( *animator->GetModel() ) : eastl::vector<eastl::string>{} };

        if ( names.empty() ) {
            return;
        }

        ImGui::SameLine();

        if ( ImGui::Button( Label( "clip_add_morph" ).c_str() ) ) {
            ImGui::OpenPopup( "##Morph" );
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "clip_add_morph_help" ).c_str() );

        if ( !ImGui::BeginPopup( "##Morph" ) ) {
            return;
        }

        if ( const auto *name{ MorphInspector::DrawTargetList( { names.data(), names.size() } ) } ) {
            const auto found{ eastl::find_if( settings.mCurves.begin(), settings.mCurves.end(), [name]( const ClipCurve &curve ) { return curve.mName == *name; } ) };
            const auto place{ static_cast<usize>( found - settings.mCurves.begin() ) };

            if ( found == settings.mCurves.end() ) {
                settings.mCurves.push_back( { .mName = *name, .mKeys = { { .mTime = 0.0f, .mValue = 0.0f }, { .mTime = duration, .mValue = 0.0f } } } );
            }

            mSelection = { .mKind = ItemKind::eKey, .mCurve = place };
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    auto ClipSettingsPanel::DrawEvents( ClipSettings &settings, const Track &track ) -> void {
        const auto corner{ ImGui::GetCursorScreenPos() };
        auto *draw{ ImGui::GetWindowDrawList() };
        ImGui::PushID( "Events" );
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Row", { ImGui::GetContentRegionAvail().x, kEventHeight } );
        draw->AddRectFilled( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), imgui::GetColorU32( imgui::ThemeColor::eTimelineBackground ) );

        if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            settings.mEvents.push_back( { .mName = MKT_LOC( "clip_event" ), .mTime = track.ToSeconds( ImGui::GetMousePos().x ) } );
            mSelection = { .mKind = ItemKind::eEvent, .mIndex = settings.mEvents.size() - 1 };
        }

        for ( usize index{}; index < settings.mEvents.size(); ++index ) {
            auto &event{ settings.mEvents[index] };
            const auto selected{ mSelection.mKind == ItemKind::eEvent && mSelection.mIndex == index };
            const auto place{ track.ToScreen( event.mTime ) };
            ImGui::PushID( static_cast<i32>( index ) );
            imgui::widget::PlacedButton( "Event", { place - kKeyRadius, corner.y }, { place + kKeyRadius, corner.y + kEventHeight } );

            if ( ImGui::IsItemActivated() ) {
                mSelection = { .mKind = ItemKind::eEvent, .mIndex = index };
            }

            if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                event.mTime = track.ToSeconds( ImGui::GetMousePos().x );
                mTime = event.mTime;
                mPlays = false;
            }

            const auto color{ imgui::GetColorU32( selected ? imgui::ThemeColor::eTimelineSelectedKey : imgui::ThemeColor::eTimelineKey ) };
            draw->AddLine( { place, corner.y }, { place, corner.y + kEventHeight }, color, 2.0f );
            draw->AddText( { place + kKeyRadius, corner.y + ( kEventHeight - ImGui::GetTextLineHeight() ) * 0.5f }, color, event.mName.c_str() );
            ImGui::PopID();
        }

        ImGui::PopID();
    }

    auto ClipSettingsPanel::DrawCurve( ClipCurve &curve, const usize index, const Track &track ) -> void {
        const auto corner{ ImGui::GetCursorScreenPos() };
        auto *draw{ ImGui::GetWindowDrawList() };

        // Zero and one always show, so a flat curve does not fill the row.
        f32 low{ 0.0f };
        f32 high{ 1.0f };

        for ( const auto &key: curve.mKeys ) {
            low = glm::min( low, key.mValue );
            high = glm::max( high, key.mValue );
        }

        const auto height{ kCurveHeight - kKeyRadius * 2.0f };
        const auto toScreen{ [&]( const f32 value ) { return corner.y + kKeyRadius + ( high - value ) / ( high - low ) * height; } };
        const auto toValue{ [&]( const f32 place ) { return high - ( place - corner.y - kKeyRadius ) / height * ( high - low ); } };

        ImGui::PushID( static_cast<i32>( index ) );
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "Row", { ImGui::GetContentRegionAvail().x, kCurveHeight } );
        draw->AddRectFilled( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), imgui::GetColorU32( imgui::ThemeColor::eTimelineBackground ) );
        draw->AddLine( { track.mOrigin.x, toScreen( 0.0f ) }, { track.mOrigin.x + track.mWidth, toScreen( 0.0f ) }, imgui::GetColorU32( imgui::ThemeColor::eTimelineLine ) );

        if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            const auto time{ track.ToSeconds( ImGui::GetMousePos().x ) };
            curve.SetKey( time, toValue( ImGui::GetMousePos().y ) );
            const auto key{ eastl::find_if( curve.mKeys.begin(), curve.mKeys.end(), [time]( const ClipCurveKey &each ) { return each.mTime == time; } ) };
            mSelection = { .mKind = ItemKind::eKey, .mCurve = index, .mIndex = static_cast<usize>( key - curve.mKeys.begin() ) };
        }

        const auto color{ imgui::GetColorU32( imgui::ThemeColor::eTimelineKey ) };

        // Straight between keys, level before the first and after the last.
        if ( !curve.mKeys.empty() ) {
            draw->PathLineTo( { track.mOrigin.x, toScreen( curve.mKeys.front().mValue ) } );

            for ( const auto &key: curve.mKeys ) {
                draw->PathLineTo( { track.ToScreen( key.mTime ), toScreen( key.mValue ) } );
            }

            draw->PathLineTo( { track.mOrigin.x + track.mWidth, toScreen( curve.mKeys.back().mValue ) } );
            draw->PathStroke( color, 0, 1.5f );
        }

        for ( usize each{}; each < curve.mKeys.size(); ++each ) {
            auto &key{ curve.mKeys[each] };
            const auto selected{ mSelection.mKind == ItemKind::eKey && mSelection.mCurve == index && mSelection.mIndex == each };
            const ImVec2 place{ track.ToScreen( key.mTime ), toScreen( key.mValue ) };
            ImGui::PushID( static_cast<i32>( each ) );
            imgui::widget::PlacedButton( "Key", { place.x - kKeyRadius, place.y - kKeyRadius }, { place.x + kKeyRadius, place.y + kKeyRadius } );

            if ( ImGui::IsItemActivated() ) {
                mSelection = { .mKind = ItemKind::eKey, .mCurve = index, .mIndex = each };
            }

            if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Left ) ) {
                // Between its neighbors: the keys stay in order.
                const auto first{ each > 0 ? curve.mKeys[each - 1].mTime + kNudge : 0.0f };
                const auto last{ each + 1 < curve.mKeys.size() ? curve.mKeys[each + 1].mTime - kNudge : track.mDuration };
                key.mTime = glm::max( glm::min( track.ToSeconds( ImGui::GetMousePos().x ), last ), first );
                key.mValue += -ImGui::GetIO().MouseDelta.y / height * ( high - low );
            }

            draw->AddCircleFilled( place, kKeyRadius, selected ? imgui::GetColorU32( imgui::ThemeColor::eTimelineSelectedKey ) : color );
            ImGui::PopID();
        }

        draw->AddText( { track.mOrigin.x + kKeyRadius, corner.y + 2.0f }, imgui::GetColorU32( imgui::ThemeColor::eTimelineText ),
            string::Format( "{}  {:.2f}", curve.mName, curve.Sample( mTime ) ).c_str() );
        ImGui::PopID();
    }

    // ---------------------------------------------------------------- Details

    auto ClipSettingsPanel::DrawDetails( ClipSettings &settings, const f32 duration ) -> void {
        ImGui::SeparatorText( mClip.c_str() );

        if ( ImGui::BeginCombo( PropertyLabel( Label( "clip_root_motion" ) ).c_str(), MKT_LOC( kRootMotionKeys[static_cast<usize>( settings.mRootMotion )] ).c_str() ) ) {
            for ( usize motion{}; motion < kRootMotionKeys.size(); ++motion ) {
                if ( ImGui::Selectable( MKT_LOC( kRootMotionKeys[motion] ).c_str(), static_cast<RootMotion>( motion ) == settings.mRootMotion ) ) {
                    settings.mRootMotion = static_cast<RootMotion>( motion );
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::ItemTooltip( "%s", MKT_LOC( "clip_root_motion_help" ).c_str() );

        if ( settings.mRootMotion != RootMotion::eKeep ) {
            DrawSwitchProperty( Label( "clip_root_turns" ), settings.mRootTurns );
        }

        const auto index{ mSelection.mIndex };

        if ( mSelection.mKind == ItemKind::eEvent && index < settings.mEvents.size() ) {
            auto &event{ settings.mEvents[index] };
            ImGui::SeparatorText( MKT_LOC( "clip_event" ).c_str() );
            EditText( PropertyLabel( Label( "rig_name" ) ).c_str(), event.mName );
            DrawFloatProperty( Label( "clip_time" ).c_str(), &event.mTime, { 0.0f, duration }, "%.3f s", true );
            ImGui::DragFloat( PropertyLabel( Label( "clip_value" ) ).c_str(), &event.mValue, 0.02f );
            imgui::widget::ItemTooltip( "%s", MKT_LOC( "clip_event_value_help" ).c_str() );

            if ( ImGui::Button( Label( "anim_remove" ).c_str() ) ) {
                settings.mEvents.erase( settings.mEvents.begin() + index );
                mSelection = {};
            }
        }
        else if ( mSelection.mKind == ItemKind::eKey && mSelection.mCurve < settings.mCurves.size() ) {
            auto &curve{ settings.mCurves[mSelection.mCurve] };
            ImGui::SeparatorText( MKT_LOC( "clip_curve" ).c_str() );
            EditText( PropertyLabel( Label( "rig_name" ) ).c_str(), curve.mName );

            if ( index < curve.mKeys.size() ) {
                auto &key{ curve.mKeys[index] };
                ImGui::Text( "%.3f s", key.mTime );
                ImGui::DragFloat( PropertyLabel( Label( "clip_value" ) ).c_str(), &key.mValue, 0.02f );

                if ( ImGui::Button( Label( "clip_remove_key" ).c_str() ) ) {
                    curve.mKeys.erase( curve.mKeys.begin() + index );
                    mSelection.mIndex = 0;
                }

                ImGui::SameLine();
            }

            if ( ImGui::Button( Label( "clip_remove_curve" ).c_str() ) ) {
                settings.mCurves.erase( settings.mCurves.begin() + mSelection.mCurve );
                mSelection = {};
            }
        }

    }
}// namespace mikoto::editor
