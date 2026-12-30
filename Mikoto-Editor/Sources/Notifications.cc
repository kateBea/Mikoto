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
#include <EASTL/utility.h>

#include <glm/glm.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <Core/DateTime.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Text/LocalizationService.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Application/Notifications.hh>
#include <Theme/PopupStyle.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr usize kMostNotices{ 50 };
    static constexpr usize kMostInCorner{ 3 };
    static constexpr usize kLargestCount{ 99 };

    // In seconds.
    static constexpr f64 kShown{ 6.0 };
    static constexpr f64 kProblemShown{ 12.0 };
    static constexpr f64 kFade{ 0.4 };

    // In font sizes.
    static constexpr f32 kListWidth{ 26.0f };
    static constexpr f32 kListHeight{ 28.0f };
    static constexpr f32 kCornerWidth{ 23.0f };
    static constexpr f32 kCornerInset{ 0.8f };
    static constexpr f32 kBadgeInset{ 0.35f };
    static constexpr f32 kBadgeTextScale{ 0.8f };

    static constexpr cstr kListId{ "##Notices" };

    struct NoticeLook {
        cstr mIcon{};
        imgui::ThemeColor mColor{};
    };

    static constexpr eastl::array<NoticeLook, static_cast<usize>( NoticeLevel::eCount )> kLooks{
        NoticeLook{ ICON_MD_INFO, imgui::ThemeColor::eInfo },
        NoticeLook{ ICON_MD_CHECK_CIRCLE, imgui::ThemeColor::eSuccess },
        NoticeLook{ ICON_MD_WARNING, imgui::ThemeColor::eWarning },
        NoticeLook{ ICON_MD_ERROR, imgui::ThemeColor::eError },
    };

    static auto IsProblem( const NoticeLevel level ) -> bool {
        return level == NoticeLevel::eWarning || level == NoticeLevel::eError;
    }

    static auto GetCountText( const usize count ) -> eastl::string {
        return count > kLargestCount ? string::Format( "{}+", kLargestCount ) : string::Format( "{}", count );
    }

    static auto GetBadgeWidth( const eastl::string &count ) -> f32 {
        const auto unit{ ImGui::GetFontSize() };
        // Round for one digit.
        return glm::max( ImGui::CalcTextSize( count.c_str() ).x * kBadgeTextScale + unit * kBadgeInset * 2.0f, ImGui::GetTextLineHeight() );
    }

    static auto DrawNoticeIcon( const NoticeLevel level ) -> void {
        const auto &look{ kLooks[static_cast<usize>( level )] };
        ImGui::TextColored( imgui::GetColor( look.mColor ), "%s", look.mIcon );
    }

    // A small window of its own over the panels, standing on the corner.
    static auto BeginCornerWindow( const cstr id, const ImVec2 &corner, const f32 opacity ) -> bool {
        static constexpr ImGuiWindowFlags kFlags{
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize
        };

        const auto width{ kCornerWidth * ImGui::GetFontSize() };
        ImGui::SetNextWindowViewport( ImGui::GetMainViewport()->ID );
        ImGui::SetNextWindowPos( corner, ImGuiCond_Always, { 1.0f, 1.0f } );
        ImGui::SetNextWindowSizeConstraints( { width, 0.0f }, { width, FLT_MAX } );
        ImGui::PushStyleVar( ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * opacity );
        ImGui::PushStyleColor( ImGuiCol_WindowBg, ImGui::GetStyleColorVec4( ImGuiCol_PopupBg ) );
        const bool isOpen{ ImGui::Begin( id, nullptr, kFlags ) };
        ImGui::PopStyleColor();

        // Over the panels, whichever was clicked last, but never over a menu or a question.
        if ( ImGui::GetCurrentContext()->OpenPopupStack.empty() ) {
            ImGui::BringWindowToDisplayFront( ImGui::GetCurrentWindow() );
        }

        return isOpen;
    }

    // Returns its height.
    static auto EndCornerWindow() -> f32 {
        const auto height{ ImGui::GetWindowHeight() };
        ImGui::End();
        ImGui::PopStyleVar();
        return height;
    }

    auto Notifications::Add( Notice notice ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !notice.mKey.empty() ) {
            mEntries.erase( eastl::remove_if( mEntries.begin(), mEntries.end(), [&notice]( const Entry &entry ) -> bool {
                return entry.mNotice.mKey == notice.mKey;
            } ), mEntries.end() );
        }

        if ( mEntries.size() >= kMostNotices ) {
            mEntries.erase( mEntries.begin() );
        }

        const bool isQuiet{ notice.mIsQuiet };
        mEntries.push_back( {
            .mNotice = eastl::move( notice ),
            .mTime = DateTime::UtcNow().ToLocalTime().ToString( "HH:mm" ),
            .mStart = ImGui::GetTime(),
            .mIsRead = isQuiet,
            .mIsInCorner = !isQuiet,
        } );
    }

    auto Notifications::SetCountdown( eastl::optional<NoticeCountdown> countdown ) -> void {
        mCountdown = eastl::move( countdown );
    }

    auto Notifications::GetUnreadCount() const -> usize {
        return static_cast<usize>( eastl::count_if( mEntries.begin(), mEntries.end(), []( const Entry &entry ) -> bool {
            return !entry.mIsRead;
        } ) );
    }

    // Room for a number only while there is one.
    auto Notifications::GetBellWidth() const -> f32 {
        const auto unread{ GetUnreadCount() };
        const auto badge{ unread > 0 ? ImGui::GetStyle().ItemInnerSpacing.x + GetBadgeWidth( GetCountText( unread ) ) : 0.0f };
        return ImGui::CalcTextSize( ICON_MD_NOTIFICATIONS ).x + badge;
    }

    auto Notifications::DrawBell() -> void {
        const auto unread{ GetUnreadCount() };
        const bool isListOpen{ ImGui::IsPopupOpen( kListId ) };
        const auto position{ ImGui::GetCursorScreenPos() };
        const ImVec2 size{ GetBellWidth(), ImGui::GetTextLineHeight() };

        const bool isPressed{ ImGui::InvisibleButton( "##Bell", size ) };
        const bool isHovered{ ImGui::IsItemHovered() };
        imgui::SetCursorHandOnLastItemHovered();
        imgui::widget::ItemTooltip( "%s", unread > 0 ? string::Format( fmt::runtime( MKT_LOC( "notifications_unread" ).c_str() ), unread ).c_str() : MKT_LOC( "notifications_title" ).c_str() );

        auto *draw{ ImGui::GetWindowDrawList() };
        const auto iconSize{ ImGui::CalcTextSize( ICON_MD_NOTIFICATIONS ) };
        const auto count{ GetCountText( unread ) };
        const auto &icon{ position };
        const auto accent{ imgui::GetColorU32( imgui::ThemeColor::eAccent ) };
        draw->AddText( icon, unread > 0 ? accent : ImGui::GetColorU32( isHovered || isListOpen ? ImGuiCol_Text : ImGuiCol_TextDisabled ), ICON_MD_NOTIFICATIONS );

        if ( unread > 0 ) {
            const auto fontSize{ ImGui::GetFontSize() * kBadgeTextScale };
            const ImVec2 minimum{ icon.x + iconSize.x + ImGui::GetStyle().ItemInnerSpacing.x, position.y };
            const ImVec2 maximum{ position.x + size.x, position.y + size.y };
            const auto textWidth{ ImGui::CalcTextSize( count.c_str() ).x * kBadgeTextScale };
            draw->AddRectFilled( minimum, maximum, accent, size.y * 0.5f );
            draw->AddText( ImGui::GetFont(), fontSize, { ( minimum.x + maximum.x - textWidth ) * 0.5f, ( minimum.y + maximum.y - fontSize ) * 0.5f },
                imgui::GetColorU32( imgui::ThemeColor::eAccentText ), count.c_str() );
        }

        if ( isPressed ) {
            ImGui::OpenPopup( kListId );
        }

        ImGui::SetNextWindowPos( { position.x + size.x, position.y - ImGui::GetFontSize() * kCornerInset }, ImGuiCond_Always, { 1.0f, 1.0f } );
        DrawList();
    }

    auto Notifications::DrawList() -> void {
        const auto unit{ ImGui::GetFontSize() };
        ImGui::SetNextWindowSizeConstraints( { kListWidth * unit, 0.0f }, { kListWidth * unit, kListHeight * unit } );
        const PopupStyle popupStyle{};

        if ( !ImGui::BeginPopup( kListId, ImGuiWindowFlags_NoMove ) ) {
            return;
        }

        imgui::widget::StrongText( MKT_LOC( "notifications_title" ).c_str() );

        if ( mEntries.empty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "notifications_none" ).c_str() );
        }
        else {
            const auto &clear{ MKT_LOC( "notifications_clear" ) };
            ImGui::SameLine( ImGui::GetContentRegionMax().x - ImGui::CalcTextSize( clear.c_str() ).x - ImGui::GetStyle().FramePadding.x * 2.0f );

            if ( ImGui::SmallButton( clear.c_str() ) ) {
                mEntries.clear();
            }
        }

        const Entry *removed{};

        for ( auto entry{ mEntries.rbegin() }; entry != mEntries.rend(); ++entry ) {
            ImGui::PushID( &*entry );
            ImGui::Separator();

            if ( DrawEntry( *entry ) ) {
                removed = &*entry;
            }

            // Seen now, so it doesn't need the corner either.
            entry->mIsRead = true;
            entry->mIsInCorner = false;
            ImGui::PopID();
        }

        if ( removed ) {
            mEntries.erase( mEntries.begin() + ( removed - mEntries.data() ) );
        }

        ImGui::EndPopup();
    }

    auto Notifications::DrawEntry( const Entry &entry ) -> bool {
        const auto &notice{ entry.mNotice };
        DrawNoticeIcon( notice.mLevel );
        ImGui::SameLine();
        const auto textStart{ ImGui::GetCursorPosX() };
        const auto closeSize{ ImGui::CalcTextSize( ICON_MD_CLOSE ) };
        const auto end{ ImGui::GetContentRegionMax().x };
        const auto timeStart{ end - closeSize.x - ImGui::GetStyle().ItemInnerSpacing.x - ImGui::CalcTextSize( entry.mTime.c_str() ).x };

        ImGui::BeginGroup();
        ImGui::PushTextWrapPos( timeStart - ImGui::GetStyle().ItemInnerSpacing.x );
        ImGui::TextUnformatted( notice.mTitle.c_str() );
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();

        ImGui::SameLine( timeStart );
        ImGui::TextDisabled( "%s", entry.mTime.c_str() );
        ImGui::SameLine( end - closeSize.x );

        const auto cross{ ImGui::GetCursorScreenPos() };
        const bool isClosed{ ImGui::InvisibleButton( "##Close", closeSize ) };
        ImGui::GetWindowDrawList()->AddText( cross, ImGui::GetColorU32( ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled ), ICON_MD_CLOSE );
        imgui::SetCursorHandOnLastItemHovered();

        if ( !notice.mText.empty() ) {
            ImGui::SetCursorPosX( textStart );
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            ImGui::TextUnformatted( notice.mText.c_str() );
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }

        return isClosed;
    }

    auto Notifications::DrawCountdown( const ImVec2 &corner ) -> f32 {
        const NoticeCountdown::Choice *chosen{};

        if ( BeginCornerWindow( "##Countdown", corner, 1.0f ) ) {
            DrawNoticeIcon( NoticeLevel::eInfo );
            ImGui::SameLine();
            const auto textStart{ ImGui::GetCursorPosX() };
            ImGui::TextUnformatted( mCountdown->mTitle.c_str() );
            ImGui::SetCursorPosX( textStart );
            ImGui::PushTextWrapPos( 0.0f );
            ImGui::TextDisabled( "%s", mCountdown->mText.c_str() );
            ImGui::PopTextWrapPos();
            ImGui::SetCursorPosX( textStart );

            for ( const auto &choice: mCountdown->mChoices ) {
                if ( ImGui::Button( choice.mLabel.c_str() ) ) {
                    chosen = &choice;
                }

                ImGui::SameLine();
            }

            ImGui::NewLine();
        }

        const auto height{ EndCornerWindow() };

        // It may take the countdown away.
        if ( chosen ) {
            const auto action{ chosen->mAction };
            action();
        }

        return height;
    }

    auto Notifications::DrawCorner( const ImVec2 &corner, const bool showsNotices ) -> void {
        MKT_BEGIN_PROFILER();
        const PopupStyle popupStyle{};
        const auto gap{ ImGui::GetFontSize() * kCornerInset };
        ImVec2 place{ corner.x - gap, corner.y - gap };

        if ( mCountdown ) {
            place.y -= DrawCountdown( place ) + gap;
        }

        const auto now{ ImGui::GetTime() };
        usize shown{};

        for ( auto entry{ mEntries.rbegin() }; entry != mEntries.rend(); ++entry ) {
            if ( !entry->mIsInCorner ) {
                continue;
            }

            const auto left{ ( IsProblem( entry->mNotice.mLevel ) ? kProblemShown : kShown ) - ( now - entry->mStart ) };

            if ( left <= 0.0 || shown >= kMostInCorner || !showsNotices ) {
                entry->mIsInCorner = false;
                continue;
            }

            const auto id{ string::Format( "##Notice{}", shown ) };
            bool isClosed{};

            if ( BeginCornerWindow( id.c_str(), place, static_cast<f32>( glm::min( left / kFade, 1.0 ) ) ) ) {
                isClosed = DrawEntry( *entry );

                // It waits for whoever is reading it.
                if ( ImGui::IsWindowHovered() ) {
                    entry->mStart = now;
                }
            }

            place.y -= EndCornerWindow() + gap;
            ++shown;

            if ( isClosed ) {
                entry->mIsInCorner = false;
                entry->mIsRead = true;
            }
        }
    }

}// namespace mikoto::editor
