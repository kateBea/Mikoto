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

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/common.hpp>

#include <Assets/ImageProcessing.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Scene/Components/SpriteComponents.hh>
#include <Scene/World.hh>

#include <Text/LocalizationService.hh>

#include <Application/PropertyWidgets.hh>

#include <Panels/SpriteSheetPanel.hh>

namespace mikoto::editor {
    using namespace core;
    using imgui::ThemeColor;

    static constexpr ImVec2 kFirstSize{ 1160.0f, 720.0f };
    static constexpr ImVec2 kSmallestSize{ 720.0f, 480.0f };

    // In font sizes.
    static constexpr f32 kSettingsWidth{ 24.0f };
    static constexpr f32 kPadding{ 0.9f };
    static constexpr f32 kPlayerSide{ 7.0f };
    static constexpr f32 kStripSide{ 3.2f };
    static constexpr f32 kButtonWidth{ 7.0f };
    static constexpr f32 kAnimationRows{ 5.0f };

    static constexpr f32 kCheckSide{ 12.0f }; /**< of the board behind what is transparent, in pixels */
    static constexpr ImU32 kCheckDark{ IM_COL32( 38, 38, 38, 255 ) };
    static constexpr ImU32 kCheckLight{ IM_COL32( 47, 47, 47, 255 ) };
    static constexpr ImU32 kSpriteLine{ IM_COL32( 150, 150, 150, 130 ) };
    static constexpr f32 kPickedLine{ 2.0f };

    static constexpr f32 kZoomStep{ 1.25f };
    static constexpr f32 kSmallestZoom{ 0.05f };
    static constexpr f32 kLargestZoom{ 64.0f };
    static constexpr f32 kCornerReach{ 7.0f }; /**< how near the mouse has to be to a corner, in screen pixels */

    static constexpr i32 kLargestCell{ 4096 };
    static constexpr f32 kMostFramesPerSecond{ 60.0f };

    static auto ToFloat( const ImVec2 &value ) -> float2 {
        return { value.x, value.y };
    }

    static auto ToImGui( const float2 &value ) -> ImVec2 {
        return { value.x, value.y };
    }

    static auto GetSheetPath( const filesystem::Path &picture ) -> filesystem::Path {
        auto path{ picture.GetPathTyped<std::filesystem::path>() };
        path.replace_extension( scene::SpriteSheetFile::kExtension );
        return filesystem::Path{ path };
    }

    SpriteSheetPanel::SpriteSheetPanel( const SpriteSheetPanelCreateInfo &info )
        : Panel{ "Sprite sheet", "Sprite sheet", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
    }

    // =================================================
    // The file
    // =================================================

    auto SpriteSheetPanel::Open( const SpriteSheetRequest &request ) -> void {
        mFile = {};
        mImage = {};
        mPicture = {};
        mError.clear();
        mActor = request.mActor;
        mPicked = -1;
        mAnimation = -1;
        mTime = 0.0f;
        mZoom = 0.0f;
        mPan = {};
        mHandEdit = HandEdit::eNone;
        mPanelIsVisible = true;

        const bool isSheet{ request.mPath.IsExtension( scene::SpriteSheetFile::kExtension + 1 ) };
        mPath = isSheet ? request.mPath : GetSheetPath( request.mPath );

        try {
            // A picture that was cut before opens as it was left.
            const bool isKnown{ mPath.Exists() };
            mFile = isKnown ? scene::SpriteSheetFile::Load( mPath ) : scene::SpriteSheetFile{ .mImage = request.mPath };
            mImage = asset::ProcessImage2D( mFile.mImage );
            mPicture = scene::SpriteSheet::FromImage( mFile.mImage );

            if ( !mPicture || mImage->mFormat != asset::ImageFormat::eRGBA8_UINT ) {
                mImage = {};
                mError = MKT_LOC( "sprite_sheet_unreadable" );
                return;
            }

            if ( !isKnown ) {
                Recut();
            }

            mAnimation = mFile.mAnimations.empty() ? -1 : 0;
        } catch ( const std::exception &exception ) {
            mImage = {};
            mError = exception.what();
        }
    }

    auto SpriteSheetPanel::Recut() -> void {
        if ( !mImage || mFile.mCut == scene::SpriteCut::eHand ) {
            return;
        }

        const scene::SpriteImage pixels{
            .mSize = { mImage->mWidth, mImage->mHeight },
            .mTexels = static_cast<const u8 *>( mImage->mBufferSpan->GetData() ),
        };

        mFile.mSprites = scene::CutSprites( mFile, pixels, mFile.mImage.GetStem() );
        mPicked = -1;
    }

    auto SpriteSheetPanel::Save() -> bool {
        // Frames that no sprite has any more would show the first one instead.
        for ( auto &animation: mFile.mAnimations ) {
            for ( usize frame{}; frame < animation.mFrames.size(); ) {
                if ( FindSprite( animation.mFrames[frame] ) ) {
                    ++frame;
                    continue;
                }

                animation.mFrames.erase( animation.mFrames.begin() + static_cast<ptrdiff_t>( frame ) );
                eastl::erase_if( animation.mEvents, [frame]( const scene::SpriteEvent &event ) { return event.mFrame == frame; } );

                for ( auto &event: animation.mEvents ) {
                    event.mFrame -= event.mFrame > frame ? 1 : 0;
                }
            }
        }

        if ( !mFile.Save( mPath ) ) {
            mError = MKT_LOC( "sprites_save_failed" );
            return false;
        }

        // Everything that shows the sheet sees the new one.
        ( void )scene::SpriteSheet::Load( mPath );

        // The sprite it was opened from showed the whole picture until now.
        auto *actor{ mActor != 0 && mState->mActiveScene ? mState->mActiveScene->FindByID( mActor ) : nullptr };

        if ( actor && actor->HasComponent<scene::SpriteRendererComponent>() ) {
            actor->GetComponent<scene::SpriteRendererComponent>().mSource = mPath;
        }

        return true;
    }

    // =================================================
    // The window
    // =================================================

    auto SpriteSheetPanel::OnRender( const f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        if ( const auto request{ mState->mOpen.mSpriteSheet.Take() } ) {
            Open( *request );
            ImGui::SetNextWindowFocus();
        }

        if ( !mPanelIsVisible ) {
            return;
        }

        mTime += timeStep;
        const auto title{ string::Format( fmt::runtime( MKT_LOC( "sprites_title" ).c_str() ), mFile.mImage.GetFilename() ) + "###SpriteSheet" };
        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );
        ImGui::SetNextWindowPos( ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSizeConstraints( kSmallestSize, { FLT_MAX, FLT_MAX } );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( title.c_str(), &mPanelIsVisible, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            const auto unit{ ImGui::GetFontSize() };
            const auto room{ ImGui::GetContentRegionAvail() };
            const auto footer{ ImGui::GetFrameHeight() + unit * kPadding * 2.0f };
            const auto settings{ glm::min( unit * kSettingsWidth, room.x * 0.5f ) };

            {
                const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{} };
                DrawStage( { room.x - settings, room.y - footer } );
                ImGui::SameLine();
            }

            ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{ unit * kPadding, unit * kPadding } );

            if ( ImGui::BeginChild( "Settings", { settings, room.y - footer }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                DrawSettings();
            }

            ImGui::EndChild();

            if ( ImGui::BeginChild( "Footer", {}, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar ) ) {
                DrawFooter();
            }

            ImGui::EndChild();
            ImGui::PopStyleVar();
        }

        ImGui::End();
    }

    auto SpriteSheetPanel::DrawFooter() -> void {
        const auto start{ ImGui::GetWindowPos() };
        ImGui::GetWindowDrawList()->AddLine( start, { start.x + ImGui::GetWindowWidth(), start.y }, ImGui::GetColorU32( ImGuiCol_Separator ) );

        const auto width{ kButtonWidth * ImGui::GetFontSize() };
        const auto buttons{ width * 2.0f + ImGui::GetStyle().ItemSpacing.x };
        ImGui::AlignTextToFramePadding();

        if ( mError.empty() ) {
            ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "sprites_writes" ).c_str() ), mPath.GetFilename() ).c_str() );
        }
        else {
            ImGui::TextColored( imgui::GetColor( ThemeColor::eError ), "%s", mError.c_str() );
        }

        ImGui::SameLine( ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - buttons );

        if ( ImGui::Button( MKT_LOC( "editor_layer_cancel" ).c_str(), { width, 0.0f } ) ) {
            mPanelIsVisible = false;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( !mImage || mFile.mSprites.empty() );

        if ( imgui::widget::AccentButton( MKT_LOC( "editor_layer_save" ).c_str(), { width, 0.0f } ) && Save() ) {
            mPanelIsVisible = false;
        }

        ImGui::EndDisabled();
    }

    // =================================================
    // The picture
    // =================================================

    auto SpriteSheetPanel::GetPictureSize() const -> int2 {
        return mImage ? int2{ mImage->mWidth, mImage->mHeight } : int2{ 1 };
    }

    auto SpriteSheetPanel::GetTextureID() const -> ImTextureID {
        const auto texture{ mPicture ? mPicture->GetTexture( scene::SpriteLook::ePixels ) : renderer::rhi::TextureHandle{} };
        const auto sampler{ mFile.mLook == scene::SpriteLook::ePixels ? imgui::ImageSampler::ePoint : imgui::ImageSampler::eLinear };
        return texture ? imgui::ImGuiService::Get()->GetTextureID( texture, { .mSampler = sampler } ) : ImTextureID{};
    }

    auto SpriteSheetPanel::DrawStage( const ImVec2 &size ) -> void {
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_MenuBarBg ) );
        const bool isVisible{ ImGui::BeginChild( "Stage", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleColor();

        if ( !isVisible ) {
            ImGui::EndChild();
            return;
        }

        const float2 stage{ size.x, glm::max( size.y - ImGui::GetFrameHeight() * 1.3f, 1.0f ) };
        const float2 picture{ GetPictureSize() };
        const auto start{ ToFloat( ImGui::GetCursorScreenPos() ) };

        // At first all of it, in whole pixels where it is enlarged.
        if ( mZoom <= 0.0f ) {
            const auto fit{ glm::min( stage.x / picture.x, stage.y / picture.y ) * 0.92f };
            mZoom = glm::clamp( fit >= 1.0f ? std::floor( fit ) : fit, kSmallestZoom, kLargestZoom );
        }

        ImGui::InvisibleButton( "Picture", ToImGui( stage ), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight );
        const bool isHovered{ ImGui::IsItemHovered() };
        const auto &io{ ImGui::GetIO() };
        const auto mouse{ ToFloat( io.MousePos ) };
        const auto middle{ start + stage * 0.5f };

        if ( ImGui::IsItemActive() && ImGui::IsMouseDragging( ImGuiMouseButton_Middle, 0.0f ) ) {
            mPan += ToFloat( io.MouseDelta );
        }

        // The pixel under the mouse stays there.
        if ( isHovered && io.MouseWheel != 0.0f ) {
            const auto zoom{ glm::clamp( mZoom * std::pow( kZoomStep, io.MouseWheel ), kSmallestZoom, kLargestZoom ) };
            mPan = mouse - middle - ( mouse - middle - mPan ) * ( zoom / mZoom );
            mZoom = zoom;
        }

        const auto corner{ glm::floor( middle + mPan - picture * mZoom * 0.5f ) };
        const auto pixel{ ( mouse - corner ) / mZoom };
        const auto hovered{ isHovered ? FindSpriteAt( pixel ) : -1 };

        auto *draw{ ImGui::GetWindowDrawList() };
        draw->PushClipRect( ToImGui( start ), ToImGui( start + stage ), true );

        if ( mImage ) {
            DrawPicture( corner );

            if ( mFile.mCut == scene::SpriteCut::eHand ) {
                EditByHand( pixel, hovered );
            }
            else if ( hovered >= 0 && ImGui::IsItemClicked( ImGuiMouseButton_Left ) ) {
                ToggleInAnimation( mFile.mSprites[static_cast<usize>( hovered )] );
            }

            DrawSprites( corner, hovered );
        }

        draw->PopClipRect();
        ImGui::SetCursorScreenPos( { start.x, start.y + stage.y } );
        DrawStatus();
        ImGui::EndChild();
    }

    auto SpriteSheetPanel::DrawPicture( const float2 &corner ) const -> void {
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto end{ corner + float2{ GetPictureSize() } * mZoom };
        draw->AddRectFilled( ToImGui( corner ), ToImGui( end ), kCheckDark );

        // Only the squares that can be seen.
        const auto first{ glm::max( corner, ToFloat( draw->GetClipRectMin() ) ) };
        const auto last{ glm::min( end, ToFloat( draw->GetClipRectMax() ) ) };
        const int2 from{ glm::floor( ( first - corner ) / kCheckSide ) };

        for ( auto row{ from.y }; corner.y + static_cast<f32>( row ) * kCheckSide < last.y; ++row ) {
            for ( auto column{ from.x + ( ( from.x + row ) & 1 ) }; corner.x + static_cast<f32>( column ) * kCheckSide < last.x; column += 2 ) {
                const auto square{ corner + float2{ static_cast<f32>( column ), static_cast<f32>( row ) } * kCheckSide };
                draw->AddRectFilled( ToImGui( square ), ToImGui( glm::min( square + kCheckSide, end ) ), kCheckLight );
            }
        }

        if ( const auto texture{ GetTextureID() } ) {
            draw->AddImage( texture, ToImGui( corner ), ToImGui( end ) );
        }
    }

    auto SpriteSheetPanel::DrawSprites( const float2 &corner, const i32 hovered ) const -> void {
        auto *draw{ ImGui::GetWindowDrawList() };
        const auto accent{ imgui::GetColorU32( ThemeColor::eAccent ) };
        const auto *animation{ mAnimation >= 0 ? &mFile.mAnimations[static_cast<usize>( mAnimation )] : nullptr };
        const bool isHand{ mFile.mCut == scene::SpriteCut::eHand };

        for ( usize index{}; index < mFile.mSprites.size(); ++index ) {
            const auto &sprite{ mFile.mSprites[index] };
            const auto first{ ToImGui( corner + float2{ sprite.mPosition } * mZoom ) };
            const auto last{ ToImGui( corner + float2{ sprite.mPosition + sprite.mSize } * mZoom ) };
            const bool isInAnimation{ animation && eastl::find( animation->mFrames.begin(), animation->mFrames.end(), sprite.mName ) != animation->mFrames.end() };
            const bool isMarked{ isHand ? static_cast<i32>( index ) == mPicked : isInAnimation };
            draw->AddRect( first, last, isMarked ? accent : kSpriteLine, 0.0f, ImDrawFlags_None, isMarked ? kPickedLine : 1.0f );

            if ( static_cast<i32>( index ) == hovered ) {
                draw->AddRectFilled( first, last, ImGui::GetColorU32( ImGuiCol_Text, 0.08f ) );
            }

            if ( isHand && isMarked ) {
                const ImVec2 handle{ last.x - kCornerReach, last.y - kCornerReach };
                draw->AddRectFilled( handle, last, accent );
            }
        }
    }

    auto SpriteSheetPanel::DrawStatus() const -> void {
        const auto size{ GetPictureSize() };
        const auto unit{ ImGui::GetFontSize() };
        const auto text{ string::Format( fmt::runtime( MKT_LOC( "sprites_status" ).c_str() ), size.x, size.y, mFile.mSprites.size() ) };
        const auto zoom{ string::Format( "{:.0f} %", mZoom * 100.0f ) };
        ImGui::SetCursorPos( { unit * kPadding, ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y } );
        ImGui::TextDisabled( "%s", text.c_str() );
        ImGui::SameLine( ImGui::GetWindowWidth() - ImGui::CalcTextSize( zoom.c_str() ).x - unit * kPadding );
        ImGui::TextDisabled( "%s", zoom.c_str() );
    }

    auto SpriteSheetPanel::FindSpriteAt( const float2 &pixel ) const -> i32 {
        const int2 place{ glm::floor( pixel ) };

        for ( auto index{ static_cast<i32>( mFile.mSprites.size() ) - 1 }; index >= 0; --index ) {
            const auto &sprite{ mFile.mSprites[static_cast<usize>( index )] };
            const auto inside{ place - sprite.mPosition };

            if ( inside.x >= 0 && inside.y >= 0 && inside.x < sprite.mSize.x && inside.y < sprite.mSize.y ) {
                return index;
            }
        }

        return -1;
    }

    // The mouse's pixel belongs to the sprite, so one click alone is a sprite of one pixel; that small, it was none.
    auto SpriteSheetPanel::EditByHand( const float2 &pixel, const i32 hovered ) -> void {
        const auto size{ GetPictureSize() };
        const int2 place{ glm::clamp( int2{ glm::floor( pixel ) }, int2{ 0 }, size - 1 ) };

        if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) ) {
            const auto *picked{ mPicked >= 0 ? &mFile.mSprites[static_cast<usize>( mPicked )] : nullptr };
            const auto distance{ picked ? glm::abs( pixel - float2{ picked->mPosition + picked->mSize } ) * mZoom : float2{ FLT_MAX } };

            if ( distance.x <= kCornerReach && distance.y <= kCornerReach ) {
                mHandEdit = HandEdit::eResize;
                mGrabbed = picked->mPosition;
            }
            else if ( hovered >= 0 ) {
                mPicked = hovered;
                mHandEdit = HandEdit::eMove;
                mGrabbed = place - mFile.mSprites[static_cast<usize>( hovered )].mPosition;
            }
            else if ( pixel.x >= 0.0f && pixel.y >= 0.0f && pixel.x < static_cast<f32>( size.x ) && pixel.y < static_cast<f32>( size.y ) ) {
                mFile.mSprites.push_back( { .mName = GetFreeSpriteName(), .mPosition = place, .mSize = { 1, 1 } } );
                mPicked = static_cast<i32>( mFile.mSprites.size() ) - 1;
                mHandEdit = HandEdit::eDraw;
                mGrabbed = place;
            }
            else {
                mPicked = -1;
            }
        }

        if ( mHandEdit != HandEdit::eNone && mPicked >= 0 ) {
            auto &sprite{ mFile.mSprites[static_cast<usize>( mPicked )] };

            if ( mHandEdit == HandEdit::eMove ) {
                sprite.mPosition = glm::clamp( place - mGrabbed, int2{ 0 }, size - sprite.mSize );
            }
            else {
                sprite.mPosition = glm::min( mGrabbed, place );
                sprite.mSize = glm::max( mGrabbed, place ) - sprite.mPosition + 1;
            }

            if ( !ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) {
                const bool isNothing{ mHandEdit == HandEdit::eDraw && sprite.mSize == int2{ 1 } };
                mHandEdit = HandEdit::eNone;

                if ( isNothing ) {
                    RemoveSprite( static_cast<usize>( mPicked ) );
                }
            }
        }
        else if ( mPicked >= 0 && ImGui::IsWindowFocused( ImGuiFocusedFlags_RootAndChildWindows ) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed( ImGuiKey_Delete, false ) ) {
            RemoveSprite( static_cast<usize>( mPicked ) );
        }
    }

    auto SpriteSheetPanel::RemoveSprite( const usize index ) -> void {
        mFile.mSprites.erase( mFile.mSprites.begin() + static_cast<ptrdiff_t>( index ) );
        mPicked = -1;
    }

    auto SpriteSheetPanel::FindSprite( const eastl::string_view name ) const -> const scene::SpriteRectangle * {
        const auto found{ eastl::find_if( mFile.mSprites.begin(), mFile.mSprites.end(), [name]( const scene::SpriteRectangle &sprite ) { return sprite.mName == name; } ) };
        return found != mFile.mSprites.end() ? &*found : nullptr;
    }

    auto SpriteSheetPanel::GetFreeSpriteName() const -> eastl::string {
        const eastl::string base{ mFile.mImage.GetStem() };

        for ( usize number{};; ++number ) {
            if ( auto name{ string::Format( "{}_{}", base, number ) }; !FindSprite( name ) ) {
                return name;
            }
        }
    }

    auto SpriteSheetPanel::GetFreeAnimationName() const -> eastl::string {
        const auto &base{ MKT_LOC( "sprites_new_animation" ) };

        for ( usize number{ 1 };; ++number ) {
            auto name{ string::Format( "{} {}", base, number ) };

            if ( eastl::none_of( mFile.mAnimations.begin(), mFile.mAnimations.end(), [&name]( const scene::SpriteAnimation &animation ) { return animation.mName == name; } ) ) {
                return name;
            }
        }
    }

    // =================================================
    // Settings
    // =================================================

    auto SpriteSheetPanel::DrawSettings() -> void {
        ImGui::BeginDisabled( !mImage );
        DrawCut();

        if ( mFile.mCut == scene::SpriteCut::eHand ) {
            DrawPickedSprite();
        }

        ImGui::Spacing();
        DrawAnimations();
        ImGui::EndDisabled();
    }

    // Two whole numbers of pixels in one row.
    static auto DrawPixelsRow( const cstr nameKey, int2 &value, const i32 least, const cstr helpKey ) -> bool {
        NextProperty( MKT_LOC( nameKey ), MKT_LOC( helpKey ) );
        ImGui::PushID( nameKey );
        auto edited{ value };
        const bool hasChanged{ ImGui::DragInt2( "##Value", &edited.x, 0.25f, least, kLargestCell, "%d", ImGuiSliderFlags_AlwaysClamp ) };
        ImGui::PopID();
        value = hasChanged ? edited : value;
        return hasChanged;
    }

    auto SpriteSheetPanel::DrawCut() -> void {
        if ( !BeginPropertyTable( "Cut" ) ) {
            return;
        }

        NextProperty( MKT_LOC( "sprites_cut_by" ) );
        const eastl::array<imgui::widget::Segment, static_cast<usize>( scene::SpriteCut::eCount )> cuts{
            imgui::widget::Segment{ .mName = MKT_LOC( "sprites_cut_grid" ).c_str(), .mHelp = MKT_LOC( "sprites_cut_grid_help" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "sprites_cut_gaps" ).c_str(), .mHelp = MKT_LOC( "sprites_cut_gaps_help" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "sprites_cut_hand" ).c_str(), .mHelp = MKT_LOC( "sprites_cut_hand_help" ).c_str() },
        };
        auto cut{ static_cast<usize>( mFile.mCut ) };
        bool hasChanged{};

        if ( imgui::widget::SegmentedControl( "CutBy", cuts, cut ) ) {
            mFile.mCut = static_cast<scene::SpriteCut>( cut );
            mFile.mCellGap = {};
            hasChanged = true;
        }

        if ( mFile.mCut == scene::SpriteCut::eGrid ) {
            hasChanged |= DrawPixelsRow( "sprites_cell_size", mFile.mCellSize, 1, "sprites_cell_size_help" );
            hasChanged |= DrawPixelsRow( "sprites_cell_gap", mFile.mCellGap, 0, "sprites_cell_gap_help" );
            hasChanged |= DrawPixelsRow( "sprites_margin", mFile.mMargin, 0, "sprites_margin_help" );
        }
        else if ( mFile.mCut == scene::SpriteCut::eGaps ) {
            hasChanged |= DrawPixelsRow( "sprites_join", mFile.mCellGap, 0, "sprites_join_help" );
        }

        NextProperty( MKT_LOC( "sprite_look" ), MKT_LOC( "sprite_look_help" ) );
        const eastl::array<imgui::widget::Segment, 2> looks{
            imgui::widget::Segment{ .mName = MKT_LOC( "sprite_look_smooth" ).c_str() },
            imgui::widget::Segment{ .mName = MKT_LOC( "sprite_look_pixels" ).c_str() },
        };

        if ( auto look{ static_cast<usize>( mFile.mLook ) }; imgui::widget::SegmentedControl( "Look", looks, look ) ) {
            mFile.mLook = static_cast<scene::SpriteLook>( look );
        }

        ImGui::EndTable();

        if ( hasChanged ) {
            Recut();
        }
    }

    auto SpriteSheetPanel::DrawPickedSprite() -> void {
        ImGui::PushTextWrapPos( 0.0f );
        ImGui::TextDisabled( "%s", MKT_LOC( "sprites_hand_hint" ).c_str() );
        ImGui::PopTextWrapPos();

        if ( mPicked < 0 || !BeginPropertyTable( "Picked" ) ) {
            return;
        }

        auto &sprite{ mFile.mSprites[static_cast<usize>( mPicked )] };
        const auto size{ GetPictureSize() };
        auto name{ sprite.mName };

        // Its frames follow the new name, which has to be its own.
        if ( DrawTextRow( "sprites_name", name ) && !name.empty() && !FindSprite( name ) ) {
            for ( auto &animation: mFile.mAnimations ) {
                eastl::replace( animation.mFrames.begin(), animation.mFrames.end(), sprite.mName, name );
            }

            sprite.mName = name;
        }

        if ( DrawPixelsRow( "sprites_position", sprite.mPosition, 0, "sprites_position_help" ) ) {
            sprite.mPosition = glm::clamp( sprite.mPosition, int2{ 0 }, size - sprite.mSize );
        }

        if ( DrawPixelsRow( "sprites_size", sprite.mSize, 1, "sprites_size_help" ) ) {
            sprite.mSize = glm::clamp( sprite.mSize, int2{ 1 }, size - sprite.mPosition );
        }

        ImGui::EndTable();
    }

    // =================================================
    // Animations
    // =================================================

    auto SpriteSheetPanel::GetAnimation() -> scene::SpriteAnimation * {
        return mAnimation >= 0 && mAnimation < static_cast<i32>( mFile.mAnimations.size() ) ? &mFile.mAnimations[static_cast<usize>( mAnimation )] : nullptr;
    }

    // A sprite can be in an animation several times; a click takes out the last one.
    auto SpriteSheetPanel::ToggleInAnimation( const scene::SpriteRectangle &sprite ) -> void {
        auto *animation{ GetAnimation() };

        if ( !animation ) {
            mFile.mAnimations.push_back( { .mName = GetFreeAnimationName() } );
            mAnimation = static_cast<i32>( mFile.mAnimations.size() ) - 1;
            animation = GetAnimation();
        }

        auto &frames{ animation->mFrames };
        const auto found{ eastl::find( frames.rbegin(), frames.rend(), sprite.mName ) };

        if ( found == frames.rend() || ImGui::GetIO().KeyShift ) {
            frames.push_back( sprite.mName );
            return;
        }

        const auto place{ static_cast<u32>( frames.rend() - found ) - 1 };
        frames.erase( frames.begin() + place );
        eastl::erase_if( animation->mEvents, [place]( const scene::SpriteEvent &event ) { return event.mFrame == place; } );

        for ( auto &event: animation->mEvents ) {
            event.mFrame -= event.mFrame > place ? 1 : 0;
        }
    }

    auto SpriteSheetPanel::DrawAnimations() -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto side{ ImGui::GetFrameHeight() };
        ImGui::AlignTextToFramePadding();
        imgui::widget::StrongText( MKT_LOC( "sprites_animations" ).c_str() );
        ImGui::SameLine( ImGui::GetContentRegionMax().x - side * 2.0f - style.ItemInnerSpacing.x );

        if ( imgui::widget::IconButton( "AddAnimation", ICON_MD_ADD, { side, side } ) ) {
            mFile.mAnimations.push_back( { .mName = GetFreeAnimationName() } );
            mAnimation = static_cast<i32>( mFile.mAnimations.size() ) - 1;
            mTime = 0.0f;
        }

        imgui::widget::TooltipText( MKT_LOC( "sprites_add" ) );
        ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        ImGui::BeginDisabled( !GetAnimation() );

        if ( imgui::widget::IconButton( "RemoveAnimation", ICON_MD_DELETE, { side, side } ) ) {
            mFile.mAnimations.erase( mFile.mAnimations.begin() + mAnimation );
            mAnimation = glm::min( mAnimation, static_cast<i32>( mFile.mAnimations.size() ) - 1 );
        }

        ImGui::EndDisabled();
        imgui::widget::TooltipText( MKT_LOC( "sprites_remove_animation" ) );

        const auto row{ ImGui::GetTextLineHeightWithSpacing() + style.FramePadding.y };
        const auto rows{ glm::clamp( static_cast<f32>( mFile.mAnimations.size() ), 1.0f, kAnimationRows ) };
        ImGui::PushStyleColor( ImGuiCol_ChildBg, ImGui::GetStyleColorVec4( ImGuiCol_FrameBg ) );

        if ( ImGui::BeginChild( "List", { 0.0f, row * rows + style.WindowPadding.y * 2.0f }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
            if ( mFile.mAnimations.empty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "sprites_no_animation" ).c_str() );
            }

            for ( i32 index{}; index < static_cast<i32>( mFile.mAnimations.size() ); ++index ) {
                const auto &animation{ mFile.mAnimations[static_cast<usize>( index )] };
                const auto count{ string::Format( fmt::runtime( MKT_LOC( animation.mFrames.size() == 1 ? "sprites_count_one" : "sprites_count" ).c_str() ), animation.mFrames.size() ) };
                ImGui::PushID( index );

                if ( ImGui::Selectable( "##Animation", index == mAnimation, ImGuiSelectableFlags_None, { 0.0f, ImGui::GetTextLineHeight() } ) ) {
                    mAnimation = index;
                    mTime = 0.0f;
                }

                ImGui::SameLine( style.WindowPadding.x );
                ImGui::TextUnformatted( animation.mName.c_str() );
                ImGui::SameLine( ImGui::GetContentRegionMax().x - ImGui::CalcTextSize( count.c_str() ).x );
                ImGui::TextDisabled( "%s", count.c_str() );
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();

        if ( auto *animation{ GetAnimation() } ) {
            DrawPlayer( *animation );
            DrawStrip( *animation );
        }
    }

    auto SpriteSheetPanel::DrawThumbnail( const eastl::string_view sprite, const ImVec2 &corner, const f32 side ) const -> void {
        const auto *rectangle{ FindSprite( sprite ) };
        const auto texture{ rectangle ? GetTextureID() : ImTextureID{} };

        if ( !texture ) {
            return;
        }

        const float2 picture{ GetPictureSize() };
        const float2 size{ rectangle->mSize };
        const auto shown{ size * side / glm::max( size.x, size.y ) };
        const auto start{ ToFloat( corner ) + ( float2{ side } - shown ) * 0.5f };
        ImGui::GetWindowDrawList()->AddImage( texture, ToImGui( start ), ToImGui( start + shown ),
            ToImGui( float2{ rectangle->mPosition } / picture ), ToImGui( float2{ rectangle->mPosition + rectangle->mSize } / picture ) );
    }

    auto SpriteSheetPanel::DrawPlayer( scene::SpriteAnimation &animation ) -> void {
        const auto side{ kPlayerSide * ImGui::GetFontSize() };
        const auto corner{ ImGui::GetCursorScreenPos() };
        ImGui::GetWindowDrawList()->AddRectFilled( corner, { corner.x + side, corner.y + side }, ImGui::GetColorU32( ImGuiCol_FrameBg ), ImGui::GetStyle().FrameRounding );

        if ( !animation.mFrames.empty() ) {
            // One that plays once starts over here, after a moment.
            if ( animation.IsOver( mTime - 0.5f ) ) {
                mTime = 0.0f;
            }

            DrawThumbnail( animation.mFrames[animation.GetStep( mTime ) % animation.mFrames.size()], corner, side );
        }

        ImGui::Dummy( { side, side } );
        ImGui::SameLine();
        ImGui::BeginGroup();

        if ( BeginPropertyTable( "Player" ) ) {
            ( void )DrawTextRow( "sprites_name", animation.mName );
            ( void )DrawFloatRow( "sprites_speed", animation.mFramesPerSecond, { 0.0f, kMostFramesPerSecond }, "%.1f / s", false, "sprites_speed_help" );
            ( void )DrawSwitchRow( "sprites_loop", animation.mLooping, "sprites_loop_help" );
            ImGui::EndTable();
        }

        ImGui::EndGroup();
    }

    // The frames in their order, each with what scripts hear.
    auto SpriteSheetPanel::DrawStrip( scene::SpriteAnimation &animation ) -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto side{ kStripSide * unit };
        const auto &style{ ImGui::GetStyle() };
        const auto gap{ style.ItemInnerSpacing.x };
        const auto height{ side + ImGui::GetTextLineHeight() + gap + style.ScrollbarSize };
        const auto shown{ animation.mFrames.empty() ? usize{} : animation.GetStep( mTime ) % animation.mFrames.size() };
        eastl::optional<usize> removed{};

        if ( ImGui::BeginChild( "Strip", { 0.0f, height }, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar ) ) {
            for ( usize frame{}; frame < animation.mFrames.size(); ++frame ) {
                ImGui::PushID( static_cast<int>( frame ) );

                if ( frame > 0 ) {
                    ImGui::SameLine( 0.0f, gap );
                }

                auto event{ eastl::find_if( animation.mEvents.begin(), animation.mEvents.end(), [frame]( const scene::SpriteEvent &entry ) { return entry.mFrame == frame; } ) };
                ImGui::BeginGroup();
                const auto corner{ ImGui::GetCursorScreenPos() };
                auto *draw{ ImGui::GetWindowDrawList() };
                ImGui::InvisibleButton( "##Frame", { side, side } );
                draw->AddRectFilled( corner, { corner.x + side, corner.y + side }, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg ), style.FrameRounding );
                DrawThumbnail( animation.mFrames[frame], corner, side );

                if ( frame == shown ) {
                    draw->AddRect( corner, { corner.x + side, corner.y + side }, imgui::GetColorU32( ThemeColor::eAccent ), style.FrameRounding, ImDrawFlags_None, kPickedLine );
                }

                if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                    mEventName = event != animation.mEvents.end() ? event->mName : eastl::string{};
                    ImGui::OpenPopup( "Frame" );
                }

                imgui::widget::TooltipText( animation.mFrames[frame] );

                if ( event != animation.mEvents.end() ) {
                    ImGui::PushClipRect( { corner.x, corner.y + side }, { corner.x + side, corner.y + height }, true );
                    ImGui::TextColored( imgui::GetColor( ThemeColor::eAccent ), "%s", event->mName.c_str() );
                    ImGui::PopClipRect();
                }
                else {
                    ImGui::Dummy( { side, ImGui::GetTextLineHeight() } );
                }

                ImGui::EndGroup();

                if ( ImGui::BeginPopup( "Frame" ) ) {
                    ImGui::TextUnformatted( MKT_LOC( "sprites_event" ).c_str() );
                    ImGui::SetNextItemWidth( unit * 14.0f );

                    if ( EditText( "##Event", mEventName ) ) {
                        if ( event == animation.mEvents.end() ) {
                            animation.mEvents.push_back( { .mFrame = static_cast<u32>( frame ) } );
                            event = animation.mEvents.end() - 1;
                        }

                        event->mName = mEventName;
                        eastl::erase_if( animation.mEvents, []( const scene::SpriteEvent &entry ) { return entry.mName.empty(); } );
                    }

                    ImGui::Separator();
                    const auto move{ [&]( const usize other ) {
                        eastl::swap( animation.mFrames[frame], animation.mFrames[other] );

                        for ( auto &entry: animation.mEvents ) {
                            entry.mFrame = entry.mFrame == frame ? static_cast<u32>( other ) : entry.mFrame == other ? static_cast<u32>( frame ) : entry.mFrame;
                        }
                    } };

                    if ( ImGui::MenuItem( MKT_LOC( "sprites_earlier" ).c_str(), nullptr, false, frame > 0 ) ) {
                        move( frame - 1 );
                    }

                    if ( ImGui::MenuItem( MKT_LOC( "sprites_later" ).c_str(), nullptr, false, frame + 1 < animation.mFrames.size() ) ) {
                        move( frame + 1 );
                    }

                    if ( ImGui::MenuItem( MKT_LOC( "sprites_remove_frame" ).c_str() ) ) {
                        removed = frame;
                    }

                    ImGui::EndPopup();
                }

                ImGui::PopID();
            }
        }

        ImGui::EndChild();
        ImGui::PushTextWrapPos( 0.0f );
        ImGui::TextDisabled( "%s", MKT_LOC( animation.mFrames.empty() ? "sprites_add_hint" : "sprites_event_hint" ).c_str() );
        ImGui::PopTextWrapPos();

        if ( removed ) {
            animation.mFrames.erase( animation.mFrames.begin() + static_cast<ptrdiff_t>( *removed ) );
            eastl::erase_if( animation.mEvents, [&]( const scene::SpriteEvent &entry ) { return entry.mFrame == *removed; } );

            for ( auto &entry: animation.mEvents ) {
                entry.mFrame -= entry.mFrame > *removed ? 1 : 0;
            }
        }
    }

}// namespace mikoto::editor
