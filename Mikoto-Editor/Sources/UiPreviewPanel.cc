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

#include <cstdlib>
#include <regex>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/array.h>

#include <glm/glm.hpp>

#include <imgui_internal.h>

#include <RmlUi/Core/Element.h>

#include <Application/PropertyWidgets.hh>
#include <Application/SceneUndo.hh>
#include <Application/TreeRow.hh>
#include <Application/UiDocumentInspector.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Filesystem/FileSystem.hh>

#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiService.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/Theme.hh>
#include <ImGui/Utility.hh>

#include <Panels/UiPreviewPanel.hh>

#include <Scene/Component.hh>
#include <Scene/World.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Text/LocalizationService.hh>

#include <Ui/RmlUiService.hh>

namespace mikoto::editor {

    using namespace mikoto::core;
    using imgui::ThemeColor;

    // The preview's own screen: never a game's, whose players count from zero, nor a panel's in a world.
    static constexpr ui::UiTargetId kPreviewTarget{ ui::kUiPanelTargetBit - 1 };

    struct Screen {
        cstr mNameKey{};
        uint2 mSize{};
    };

    static constexpr eastl::array<Screen, 4> kScreens{ {
        { "ui_preview_screen_wide", { 1920, 1080 } },
        { "ui_preview_screen_ultrawide", { 2560, 1080 } },
        { "ui_preview_screen_tablet", { 1440, 1080 } },
        { "ui_preview_screen_phone", { 1080, 2340 } },
    } };

    // For the controls of a style sheet: a dp is a pixel, so that they aren't tiny.
    static constexpr uint2 kControlsSize{ 1200, 1000 };

    static constexpr float3 kDarkBackdrop{ 0.063f, 0.075f, 0.098f };
    static constexpr float3 kLightBackdrop{ 0.902f, 0.910f, 0.925f };

    static constexpr ImVec2 kFirstSize{ 1240.0f, 820.0f };

    // In font sizes.
    static constexpr f32 kSideWidth{ 21.0f };
    static constexpr f32 kInset{ 0.7f };
    static constexpr f32 kChoiceWidth{ 12.5f };
    static constexpr f32 kBackdropWidth{ 9.0f };
    static constexpr f32 kModePadding{ 0.9f }; // Beside each name, as SegmentedControl has it at most.
    static constexpr f32 kSwatch{ 1.4f };

    // In pixels.
    static constexpr f32 kActionExtraHeight{ 8.0f }; // As on "Add component".
    static constexpr f32 kBarRoom{ 4.0f };

    static constexpr f32 kLargestSideShare{ 0.5f };  // Of the window, when it is narrow.
    static constexpr f32 kElementsShare{ 0.45f };    // Of the page, for the list of elements.
    static constexpr f32 kPickedFill{ 0.12f };
    static constexpr f32 kWatchSeconds{ 0.5f };
    static constexpr f32 kPercent{ 100.0f };
    static constexpr f32 kNumberSpeed{ 0.05f };

    struct KindIcon {
        eastl::string_view mKind{};
        cstr mIcon{};
    };

    static constexpr KindIcon kKindIcons[]{
        { "body", ICON_MD_WEB },
        { "h1", ICON_MD_TITLE },
        { "h2", ICON_MD_TITLE },
        { "h3", ICON_MD_TITLE },
        { "h4", ICON_MD_TITLE },
        { "p", ICON_MD_SUBJECT },
        { "span", ICON_MD_TEXT_FIELDS },
        { "button", ICON_MD_TOUCH_APP },
        { "input.submit", ICON_MD_TOUCH_APP },
        { "input.button", ICON_MD_TOUCH_APP },
        { "input.range", ICON_MD_TUNE },
        { "input.checkbox", ICON_MD_CHECK_BOX },
        { "input.radio", ICON_MD_RADIO_BUTTON_CHECKED },
        { "input.text", ICON_MD_EDIT },
        { "input.password", ICON_MD_EDIT },
        { "textarea", ICON_MD_EDIT },
        { "select", ICON_MD_ARROW_DROP_DOWN_CIRCLE },
        { "progress", ICON_MD_LINEAR_SCALE },
        { "img", ICON_MD_IMAGE },
        { "a", ICON_MD_LINK },
        { "ul", ICON_MD_LIST },
        { "ol", ICON_MD_LIST },
        { "table", ICON_MD_GRID_ON },
        { "tabset", ICON_MD_TAB },
        { "div", ICON_MD_CROP_LANDSCAPE },
    };

    static auto GetKindIcon( const eastl::string_view kind ) -> cstr {
        const auto found{ eastl::find_if( eastl::begin( kKindIcons ), eastl::end( kKindIcons ), [kind]( const KindIcon &icon ) { return icon.mKind == kind; } ) };
        return found != eastl::end( kKindIcons ) ? found->mIcon : ICON_MD_EXTENSION;
    }

    static auto DrawHint( const cstr key ) -> void {
        ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
        ImGui::TextWrapped( "%s", MKT_LOC( key ).c_str() );
        ImGui::PopStyleColor();
    }

    // RmlUi writes a drive's colon as '|'.
    static auto ToFile( const eastl::string &source ) -> filesystem::Path {
        auto file{ source };

        if ( file.size() > 1 && file[1] == '|' ) {
            file[1] = ':';
        }

        return filesystem::Path{ file.c_str() };
    }

    UiPreviewPanel::UiPreviewPanel( const UiPreviewPanelCreateInfo &info )
        : Panel{ "Interface Preview", "Interface Preview", info.mGroup, info.mIsToggleable },
          mState{ info.mState } {
        mPanelIsVisible = false;
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_WEB, mPanelName );
    }

    // ---------------------------------------------------------------- The file

    auto UiPreviewPanel::Open( const filesystem::Path &file ) -> void {
        CloseDocument();
        mFile = file;
        mIsSheet = !file.IsExtension( kUiDocumentExtension );
        mPicked.clear();
        mClosed.clear();
        mClicked.clear();
        mSheet = {};
        mControls = {};
        mPages.clear();
        mPage.reset();

        if ( mIsSheet ) {
            ReadSheet();

            // Beside the sheet, too: some are outside the project's assets.
            eastl::vector<filesystem::Path> folders{ filesystem::Path{ file.GetPathTyped<std::filesystem::path>().parent_path() } };

            if ( mState->mCommands.mGetProjectAssets ) {
                folders.push_back( mState->mCommands.mGetProjectAssets() );
            }

            mPages = FindUiPages( file, folders );

            if ( mControls.mRml.empty() && !mPages.empty() ) {
                mPage = 0;
            }
        }

        Focus();
    }

    auto UiPreviewPanel::ReadSheet() -> void {
        std::error_code error{};
        mSheetTime = std::filesystem::last_write_time( mFile.GetPathTyped<std::filesystem::path>(), error );
        mSheet = ReadUiStyleSheet( mFile );
        mControls = MakeUiControlPage( mSheet, mFile );
    }

    // The service watches the files of pages. A page made for a sheet has no file.
    auto UiPreviewPanel::WatchSheet( const f32 seconds ) -> void {
        mSecondsToWatch -= seconds;

        if ( !mIsSheet || mSecondsToWatch > 0.0f ) {
            return;
        }

        mSecondsToWatch = kWatchSeconds;
        std::error_code error{};
        const auto time{ std::filesystem::last_write_time( mFile.GetPathTyped<std::filesystem::path>(), error ) };

        if ( error || time == mSheetTime ) {
            return;
        }

        ReadSheet();

        if ( !mPage ) {
            CloseDocument();
        }
    }

    auto UiPreviewPanel::ShowsControls() const -> bool {
        return mIsSheet && !mPage;
    }

    auto UiPreviewPanel::GetDocument() const -> ui::UiDocument * {
        auto *service{ ui::RmlUiService::GetPtr() };
        return service ? service->GetDocument( mDocument ) : nullptr;
    }

    auto UiPreviewPanel::GetScreenSize() const -> uint2 {
        return ShowsControls() ? kControlsSize : kScreens[mScreen].mSize;
    }

    auto UiPreviewPanel::OpenDocument() -> void {
        auto *service{ ui::RmlUiService::GetPtr() };

        if ( !service || service->GetDocument( mDocument ) || mFile.IsEmpty() || ( ShowsControls() && mControls.mRml.empty() ) ) {
            return;
        }

        // For the controls, the sheet's own path makes the link to it work.
        const auto &file{ mIsSheet && mPage ? mPages[*mPage] : mFile };

        // The sheet may have changed since it was read.
        service->ForgetStyleSheets();

        mDocument = service->OpenDocument( {
            .mPath = file.GetC_Str(),
            .mSource = ShowsControls() ? mControls.mRml : eastl::string{},
            .mTarget = kPreviewTarget,
        } );
    }

    auto UiPreviewPanel::CloseDocument() -> void {
        if ( auto *service{ ui::RmlUiService::GetPtr() }; service && mDocument != ui::kNoUiDocument ) {
            service->RemoveTarget( kPreviewTarget );
        }

        mDocument = ui::kNoUiDocument;
    }

    auto UiPreviewPanel::ShowPage( const eastl::optional<usize> &page ) -> void {
        CloseDocument();
        mPage = page;
        mPicked.clear();
        mClosed.clear();
    }

    auto UiPreviewPanel::MakeTitle() const -> eastl::string {
        return mFile.IsEmpty() ? eastl::string{ GetHeaderName() } : string::Format( "{} {}###{}", ICON_MD_WEB, mFile.GetFilename(), mPanelHeaderName );
    }

    auto UiPreviewPanel::OnRender( const f32 timeStep ) -> void {
        if ( const auto file{ mState->mOpen.mInterface.Take() } ) {
            Open( *file );
        }

        if ( !mPanelIsVisible ) {
            CloseDocument();
            mPicture.Clear();
            return;
        }

        const auto center{ ImGui::GetMainViewport()->GetWorkCenter() };
        ImGui::SetNextWindowPos( center, ImGuiCond_FirstUseEver, { 0.5f, 0.5f } );
        ImGui::SetNextWindowSize( kFirstSize, ImGuiCond_FirstUseEver );

        // Its parts reach the window's edges. The lists that open from them keep the usual room.
        ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2{} );
        const bool isOpen{ imgui::BeginWindow( MakeTitle().c_str(), &mPanelIsVisible, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse ) };
        ImGui::PopStyleVar();

        if ( isOpen ) {
            mPanelIsFocused = ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows );
            mPanelIsHovered = ImGui::IsWindowHovered( ImGuiHoveredFlags_ChildWindows );
            WatchSheet( timeStep );
            OpenDocument();

            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ 0.0f, 0.0f } };
            DrawBar();

            const auto room{ ImGui::GetContentRegionAvail() };
            const auto sideWidth{ mFile.IsEmpty() ? 0.0f : glm::min( kSideWidth * ImGui::GetFontSize(), room.x * kLargestSideShare ) };

            ImGui::BeginChild( "Main", { room.x - sideWidth, room.y }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
            const auto statusHeight{ ImGui::GetTextLineHeight() + kInset * ImGui::GetFontSize() };
            DrawPicture( { room.x - sideWidth, glm::max( ImGui::GetContentRegionAvail().y - statusHeight, 1.0f ) } );
            DrawStatus();
            ImGui::EndChild();

            if ( sideWidth > 0.0f ) {
                ImGui::SameLine();
                DrawSide( room.y );
            }
        }

        ImGui::End();
    }

    // ---------------------------------------------------------------- The bar

    auto UiPreviewPanel::DrawBar() -> void {
        const auto unit{ ImGui::GetFontSize() };
        const auto inset{ kInset * unit };
        // What the strip holds is this high, and ImGui wants some room under it.
        const auto height{ glm::ceil( unit + imgui::widget::GetToolbarPadding().y * 2.0f + kBarRoom ) };

        if ( imgui::widget::BeginStrip( "Bar", { 0.0f, height + inset }, { inset, inset * 0.5f } ) ) {
            const eastl::array<imgui::widget::Segment, 2> modes{ {
                { .mName = MKT_LOC( "ui_preview_use" ).c_str(), .mHelp = MKT_LOC( "ui_preview_use_help" ).c_str() },
                { .mName = MKT_LOC( "ui_preview_inspect" ).c_str(), .mHelp = MKT_LOC( "ui_preview_inspect_help" ).c_str() },
            } };
            const auto modesWidth{ ShowsControls() ? 0.0f :
                ImGui::CalcTextSize( modes[0].mName ).x + ImGui::CalcTextSize( modes[1].mName ).x + kModePadding * unit * 4.0f };

            // The lists get narrower where there isn't room.
            const auto gap{ inset * 0.6f };
            const auto listsWidth{ ( ( mIsSheet ? kChoiceWidth : 0.0f ) + ( ShowsControls() ? 0.0f : kChoiceWidth ) + kBackdropWidth ) * unit };
            const auto room{ ImGui::GetContentRegionAvail().x - modesWidth - gap * 3.0f };
            const auto fit{ glm::clamp( room / listsWidth, 0.1f, 1.0f ) * unit };

            {
                const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_FramePadding, imgui::widget::GetToolbarPadding() };
                const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ gap, gap } };

                if ( mIsSheet ) {
                    DrawPageChoice( kChoiceWidth * fit );
                    ImGui::SameLine();
                }

                if ( !ShowsControls() ) {
                    DrawScreenChoice( kChoiceWidth * fit );
                    ImGui::SameLine();
                }

                DrawBackdropChoice( kBackdropWidth * fit );
            }

            if ( modesWidth > 0.0f ) {
                auto mode{ static_cast<usize>( mMode ) };
                ImGui::SameLine( glm::max( ImGui::GetContentRegionMax().x - modesWidth, 0.0f ) );

                if ( imgui::widget::SegmentedControl( "Mode", modes, mode ) ) {
                    mMode = static_cast<Mode>( mode );
                }
            }
        }

        ImGui::EndChild();
    }

    auto UiPreviewPanel::DrawPageChoice( const f32 width ) -> void {
        const eastl::string all{ MKT_LOC( "ui_preview_all_controls" ) };
        const eastl::string shown{ mPage ? eastl::string{ mPages[*mPage].GetFilename() } : all };
        ImGui::SetNextItemWidth( width );

        if ( !imgui::widget::BeginDropdown( "##Page", shown.c_str() ) ) {
            return;
        }

        auto picked{ mPage };

        if ( !mControls.mRml.empty() && ImGui::Selectable( all.c_str(), !mPage ) ) {
            picked.reset();
        }

        for ( usize index{}; index < mPages.size(); ++index ) {
            ImGui::PushID( static_cast<int>( index ) );

            if ( ImGui::Selectable( eastl::string{ mPages[index].GetFilename() }.c_str(), mPage == index ) ) {
                picked = index;
            }

            ImGui::PopID();
        }

        ImGui::EndCombo();

        if ( picked != mPage ) {
            ShowPage( picked );
        }
    }

    auto UiPreviewPanel::DrawScreenChoice( const f32 width ) -> void {
        const auto getName{ []( const Screen &screen ) {
            return string::Format( "{} {} x {}", MKT_LOC( screen.mNameKey ).c_str(), screen.mSize.x, screen.mSize.y );
        } };
        ImGui::SetNextItemWidth( width );

        if ( imgui::widget::BeginDropdown( "##Screen", getName( kScreens[mScreen] ).c_str() ) ) {
            for ( usize index{}; index < kScreens.size(); ++index ) {
                if ( ImGui::Selectable( getName( kScreens[index] ).c_str(), index == mScreen ) ) {
                    mScreen = index;
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::TooltipText( MKT_LOC( "ui_preview_screen_help" ) );
    }

    auto UiPreviewPanel::DrawBackdropChoice( const f32 width ) -> void {
        static constexpr eastl::array<cstr, static_cast<usize>( Backdrop::eCount )> kKeys{ "ui_preview_over_scene", "ui_preview_dark", "ui_preview_light" };
        ImGui::SetNextItemWidth( width );

        if ( imgui::widget::BeginDropdown( "##Backdrop", MKT_LOC( kKeys[static_cast<usize>( mBackdrop )] ).c_str() ) ) {
            for ( usize index{}; index < kKeys.size(); ++index ) {
                if ( ImGui::Selectable( MKT_LOC( kKeys[index] ).c_str(), index == static_cast<usize>( mBackdrop ) ) ) {
                    mBackdrop = static_cast<Backdrop>( index );
                }
            }

            ImGui::EndCombo();
        }

        imgui::widget::TooltipText( MKT_LOC( "ui_preview_backdrop_help" ) );
    }

    // ---------------------------------------------------------------- The picture

    auto UiPreviewPanel::DrawMessage( const Place &place, const eastl::string &text ) const -> void {
        const auto size{ ImGui::CalcTextSize( text.c_str(), nullptr, false, place.mSize.x ) };
        ImGui::GetWindowDrawList()->AddText( ImGui::GetFont(), ImGui::GetFontSize(),
            { place.mOrigin.x + ( place.mSize.x - size.x ) * 0.5f, place.mOrigin.y + ( place.mSize.y - size.y ) * 0.5f },
            ImGui::ColorConvertFloat4ToU32( imgui::widget::GetQuietTextColor() ), text.c_str(), nullptr, place.mSize.x );
    }

    auto UiPreviewPanel::DrawPicture( const ImVec2 &room ) -> void {
        ImGui::BeginChild( "Picture", room, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
        const auto corner{ ImGui::GetCursorScreenPos() };
        const Place whole{ .mOrigin = corner, .mSize = room };
        auto *draw{ ImGui::GetWindowDrawList() };
        draw->AddRectFilled( corner, { corner.x + room.x, corner.y + room.y }, ImGui::GetColorU32( ImGuiCol_FrameBg ) );

        auto *service{ ui::RmlUiService::GetPtr() };
        const auto *document{ GetDocument() };

        if ( !service || !renderer::InterfacePicture::IsAvailable() ) {
            DrawMessage( whole, MKT_LOC( "ui_preview_needs_vulkan" ) );
        }
        else if ( !document ) {
            DrawMessage( whole, MKT_LOC( mFile.IsEmpty() ? "ui_preview_empty" : "ui_preview_no_controls" ) );
        }
        else if ( !document->IsLoaded() ) {
            DrawMessage( whole, MKT_LOC( "ui_preview_broken" ) );
        }
        else {
            const auto screen{ GetScreenSize() };
            const float2 size{ screen };
            const auto margin{ kInset * ImGui::GetFontSize() };
            const auto scale{ glm::max( glm::min( ( room.x - margin * 2.0f ) / size.x, ( room.y - margin * 2.0f ) / size.y ), 0.01f ) };
            const ImVec2 extent{ glm::floor( size.x * scale ), glm::floor( size.y * scale ) };
            const Place place{
                .mOrigin = { glm::floor( corner.x + ( room.x - extent.x ) * 0.5f ), glm::floor( corner.y + ( room.y - extent.y ) * 0.5f ) },
                .mSize = extent,
                .mScale = scale,
            };

            for ( const auto &[id, state]: mControls.mStates ) {
                if ( ShowsControls() && *state ) {
                    ui::ShowState( *document, id, state );
                }
            }

            service->SetTargetSize( kPreviewTarget, screen, ShowsControls() ? size.y : ui::kUiReferenceHeight );
            mPicture.Render( {
                .mTarget = kPreviewTarget,
                .mSize = screen,
                .mColor = mBackdrop == Backdrop::eLight ? kLightBackdrop : kDarkBackdrop,
                .mBackground = mBackdrop == Backdrop::eScene && mState->mEditorRenderer ? mState->mEditorRenderer->GetFinalImage() : renderer::rhi::TextureHandle{},
            } );

            if ( const auto picture{ mPicture.GetPicture( scale ) } ) {
                draw->AddImage( imgui::ImGuiService::Get()->GetTextureID( picture ), place.mOrigin, { place.mOrigin.x + extent.x, place.mOrigin.y + extent.y } );
            }
            else {
                DrawMessage( whole, mPicture.GetError().empty() ? MKT_LOC( "ui_preview_loading" ) : mPicture.GetError() );
            }

            ImGui::SetCursorScreenPos( place.mOrigin );
            ImGui::InvisibleButton( "Interface", extent, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle );
            const auto isHovered{ ImGui::IsItemHovered() };

            if ( mMode == Mode::eInspect && !ShowsControls() ) {
                Inspect( place, isHovered );
            }
            else {
                Use( place, isHovered );
            }

            DrawElementBoxes( place );
        }

        ImGui::SetCursorScreenPos( corner );
        ImGui::Dummy( { 0.0f, 0.0f } );
        ImGui::EndChild();
    }

    auto UiPreviewPanel::Use( const Place &place, const bool isHovered ) -> void {
        auto *service{ ui::RmlUiService::GetPtr() };
        const auto &io{ ImGui::GetIO() };

        service->FeedInput( kPreviewTarget, ui::UiInputFrame{
            .mPointer = { ( io.MousePos.x - place.mOrigin.x ) / place.mSize.x, ( io.MousePos.y - place.mOrigin.y ) / place.mSize.y },
            .mInside = isHovered || ImGui::IsItemActive(),
            .mKeyboard = mPanelIsFocused && !io.WantTextInput,
            .mButtonsDown = {
                ImGui::IsMouseDown( ImGuiMouseButton_Left ),
                ImGui::IsMouseDown( ImGuiMouseButton_Right ),
                ImGui::IsMouseDown( ImGuiMouseButton_Middle ),
            },
            .mWheel = isHovered ? io.MouseWheel : 0.0f,
        } );

        // After its own text fields, ImGui turns off that the window sends typed characters.
        if ( mPanelIsFocused && service->WantsKeyboard( kPreviewTarget ) ) {
            ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
        }

        if ( const auto *document{ GetDocument() }; document && !document->FindClicked().empty() ) {
            mClicked = eastl::string{ document->FindClicked() };
        }
    }

    // The element under the pointer in the list, and the picked one.
    auto UiPreviewPanel::DrawElementBoxes( const Place &place ) const -> void {
        if ( ShowsControls() || ( mPointedAt.empty() && mPicked.empty() ) ) {
            return;
        }

        for ( const auto &element: ui::CollectElements( *GetDocument() ) ) {
            if ( element.mPath == mPicked && mMode == Mode::eInspect ) {
                DrawElementBox( place, *element.mElement, true );
            }
            else if ( element.mPath == mPointedAt ) {
                DrawElementBox( place, *element.mElement, false );
            }
        }
    }

    auto UiPreviewPanel::DrawElementBox( const Place &place, Rml::Element &element, const bool isPicked ) -> void {
        const auto box{ ui::GetElementBox( element ) * place.mScale };
        const ImVec2 minimum{ glm::floor( place.mOrigin.x + box.x ), glm::floor( place.mOrigin.y + box.y ) };
        const ImVec2 maximum{ glm::ceil( minimum.x + box.z ), glm::ceil( minimum.y + box.w ) };
        auto *draw{ ImGui::GetWindowDrawList() };

        draw->PushClipRect( place.mOrigin, { place.mOrigin.x + place.mSize.x, place.mOrigin.y + place.mSize.y }, true );
        draw->AddRectFilled( minimum, maximum, imgui::GetColorU32( ThemeColor::eAccent, isPicked ? 0.0f : kPickedFill ) );
        draw->AddRect( minimum, maximum, imgui::GetColorU32( ThemeColor::eAccent ), 0.0f, 0, isPicked ? 2.0f : 1.0f );
        draw->PopClipRect();
    }

    auto UiPreviewPanel::Inspect( const Place &place, const bool isHovered ) -> void {
        const auto &document{ *GetDocument() };
        const auto elements{ ui::CollectElements( document ) };
        const auto mouse{ ImGui::GetMousePos() };

        // The page sees no pointer meanwhile.
        ui::RmlUiService::Get()->FeedInput( kPreviewTarget, {} );

        if ( isHovered ) {
            const float2 point{ ( mouse.x - place.mOrigin.x ) / place.mScale, ( mouse.y - place.mOrigin.y ) / place.mScale };

            if ( auto *under{ ui::FindElementAt( document, point ) } ) {
                DrawElementBox( place, *under, false );
                const auto found{ eastl::find_if( elements.begin(), elements.end(), [under]( const ui::UiElementInfo &element ) { return element.mElement == under; } ) };

                if ( found != elements.end() && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) ) {
                    mPicked = found->mPath;
                    mTab = Tab::eElements;
                    mScrollsToPicked = true;
                }
            }
        }
    }

    auto UiPreviewPanel::DrawStatus() const -> void {
        const auto inset{ kInset * ImGui::GetFontSize() };

        if ( imgui::widget::BeginStrip( "Status", { 0.0f, 0.0f }, { inset, inset * 0.5f } ) && !mFile.IsEmpty() ) {
            const auto text{ mClicked.empty() ? string::Format( fmt::runtime( MKT_LOC( mIsSheet ? "ui_preview_updates_sheet" : "ui_preview_updates" ).c_str() ), eastl::string{ mFile.GetFilename() }.c_str() ) :
                                                string::Format( fmt::runtime( MKT_LOC( "ui_preview_clicked" ).c_str() ), mClicked.c_str() ) };
            ImGui::PushStyleColor( ImGuiCol_Text, imgui::widget::GetQuietTextColor() );
            imgui::widget::FittedText( text.c_str() );
            ImGui::PopStyleColor();
        }

        ImGui::EndChild();
    }

    // ---------------------------------------------------------------- The side

    auto UiPreviewPanel::DrawSide( const f32 height ) -> void {
        const auto inset{ kInset * ImGui::GetFontSize() };
        const auto rows{ mIsSheet ? 1.0f : 2.0f };
        const auto buttons{ glm::ceil( ( ImGui::GetFrameHeight() + kActionExtraHeight ) * rows + inset * ( 2.0f + rows * 0.5f ) ) };
        const auto *document{ GetDocument() };
        const auto count{ document ? document->GetProblems().size() : 0 };
        const auto problems{ count > 0 ? string::Format( "{} ({})", MKT_LOC( "ui_preview_problems" ).c_str(), count ) : MKT_LOC( "ui_preview_problems" ) };

        mPointedAt.clear();
        ImGui::BeginChild( "Side", { 0.0f, height }, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );

        // A sheet has its own first page. Elements and data belong to pages.
        const eastl::array<cstr, 3> pageTabs{ MKT_LOC( "ui_preview_elements" ).c_str(), MKT_LOC( "ui_preview_data" ).c_str(), problems.c_str() };
        const eastl::array<cstr, 2> sheetTabs{ MKT_LOC( "ui_preview_styles" ).c_str(), problems.c_str() };

        if ( ShowsControls() ) {
            usize tab{ mTab == Tab::eProblems ? 1u : 0u };

            if ( imgui::widget::TabStrip( "SheetTabs", sheetTabs, tab ) ) {
                mTab = tab == 1 ? Tab::eProblems : Tab::eElements;
            }
        }
        else {
            auto tab{ static_cast<usize>( mTab ) };

            if ( imgui::widget::TabStrip( "PageTabs", pageTabs, tab ) ) {
                mTab = static_cast<Tab>( tab );
            }
        }

        {
            const imgui::ImGuiScopedStyleVar padding{ ImGuiStyleVar_WindowPadding, ImVec2{ inset, inset } };
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ inset * 0.5f, inset * 0.5f } };

            if ( ImGui::BeginChild( "Page", { 0.0f, glm::max( ImGui::GetContentRegionAvail().y - buttons, 1.0f ) }, ImGuiChildFlags_AlwaysUseWindowPadding ) ) {
                if ( mTab == Tab::eProblems ) {
                    DrawProblemsPage();
                }
                else if ( ShowsControls() ) {
                    DrawSheetPage();
                }
                else if ( mTab == Tab::eData ) {
                    DrawDataPage();
                }
                else {
                    DrawElementsPage();
                }
            }

            ImGui::EndChild();
        }

        if ( imgui::widget::BeginStrip( "Actions", { 0.0f, 0.0f }, { inset, inset } ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ inset * 0.5f, inset * 0.5f } };
            DrawActions();
        }

        ImGui::EndChild();
        ImGui::EndChild();
    }

    auto UiPreviewPanel::DrawElementsPage() -> void {
        const auto *document{ GetDocument() };

        if ( !document || !document->IsLoaded() ) {
            return;
        }

        const auto elements{ ui::CollectElements( *document ) };
        DrawElements( elements );

        const auto picked{ eastl::find_if( elements.begin(), elements.end(), [this]( const ui::UiElementInfo &element ) { return element.mPath == mPicked; } ) };

        if ( picked == elements.end() || mMode != Mode::eInspect ) {
            DrawHint( "ui_preview_pick" );
            return;
        }

        if ( imgui::widget::Header( "Picked", picked->mName.c_str(), ImGuiTreeNodeFlags_DefaultOpen ) ) {
            DrawStyles( *picked );
        }
    }

    auto UiPreviewPanel::DrawElements( const eastl::vector<ui::UiElementInfo> &elements ) -> void {
        // One that was picked in the picture may be inside a closed one.
        if ( mScrollsToPicked ) {
            for ( auto end{ mPicked.rfind( '/' ) }; end != eastl::string::npos; end = mPicked.rfind( '/', end - 1 ) ) {
                mClosed.erase( mPicked.substr( 0, end ) );
            }
        }

        if ( ImGui::BeginChild( "Elements", { 0.0f, ImGui::GetContentRegionAvail().y * kElementsShare } ) ) {
            const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };
            auto closedDepth{ ~0u };

            for ( usize index{}; index < elements.size(); ++index ) {
                const auto &element{ elements[index] };

                if ( element.mDepth > closedDepth ) {
                    continue;
                }

                closedDepth = mClosed.contains( element.mPath ) ? element.mDepth : ~0u;
                ImGui::PushID( element.mPath.c_str() );
                DrawElementRow( element, index + 1 < elements.size() && elements[index + 1].mDepth > element.mDepth );
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
    }

    auto UiPreviewPanel::DrawElementRow( const ui::UiElementInfo &element, const bool hasChildren ) -> void {
        const auto height{ ImGui::GetFrameHeight() };
        const auto origin{ ImGui::GetCursorScreenPos() };
        const bool isPicked{ element.mPath == mPicked && mMode == Mode::eInspect };

        if ( ImGui::Selectable( "##Element", isPicked, ImGuiSelectableFlags_AllowOverlap, { 0.0f, height } ) ) {
            mPicked = element.mPath;
            mMode = Mode::eInspect;
        }

        if ( ImGui::IsItemHovered() ) {
            mPointedAt = element.mPath;
        }

        imgui::widget::TooltipText( element.mName );

        if ( isPicked && mScrollsToPicked ) {
            ImGui::SetScrollHereY();
            mScrollsToPicked = false;
        }

        // Over the row: the arrow, the kind, the name, and what it says.
        const auto next{ ImGui::GetCursorScreenPos() };
        const bool isClosed{ mClosed.contains( element.mPath ) };
        const auto drawn{ DrawTreeRow( {
            .mOrigin = origin,
            .mHeight = height,
            .mDepth = element.mDepth,
            .mHasChildren = hasChildren,
            .mIsClosed = isClosed,
            .mIcon = GetKindIcon( element.mKind ),
            .mColor = ImGui::GetColorU32( ImGuiCol_Text ),
        } ) };

        if ( drawn.mIsArrowPressed && isClosed ) {
            mClosed.erase( element.mPath );
        }
        else if ( drawn.mIsArrowPressed ) {
            mClosed.insert( element.mPath );
        }

        ImGui::SetCursorScreenPos( drawn.mText );
        imgui::widget::FittedText( element.mTitle.c_str() );

        if ( !element.mText.empty() ) {
            ImGui::SameLine();
            const imgui::ImGuiScopedColor quiet{ ImGuiCol_Text, imgui::widget::GetQuietTextColor() };
            imgui::widget::FittedText( element.mText.c_str() );
        }

        ImGui::SetCursorScreenPos( next );
        ImGui::Dummy( {} );
    }

    auto UiPreviewPanel::DrawFileLink( const eastl::string &file, const u32 line ) const -> void {
        const auto path{ ToFile( file ) };
        const auto text{ string::Format( fmt::runtime( MKT_LOC( "ui_preview_line" ).c_str() ), eastl::string{ path.GetFilename() }.c_str(), line ) };

        if ( ImGui::TextLink( text.c_str() ) ) {
            ( void )filesystem::OpenInTextEditor( path, mState->mExternalEditor );
        }

        imgui::widget::TooltipText( MKT_LOC( "ui_preview_edit_help" ) );
    }

    auto UiPreviewPanel::DrawStyles( const ui::UiElementInfo &element ) const -> void {
        const auto box{ ui::GetElementBox( *element.mElement ) };
        ImGui::TextDisabled( "%s", string::Format( fmt::runtime( MKT_LOC( "ui_preview_box" ).c_str() ), glm::round( box.z ), glm::round( box.w ), glm::round( box.x ), glm::round( box.y ) ).c_str() );

        for ( const auto &rule: ui::CollectStyles( *element.mElement ) ) {
            ImGui::PushID( &rule );
            ImGui::Spacing();

            if ( rule.mFile.empty() ) {
                imgui::widget::StrongText( MKT_LOC( "ui_preview_own_styles" ).c_str() );
            }
            else {
                imgui::widget::StrongText( rule.mSelector.c_str() );
                DrawFileLink( rule.mFile, rule.mLine );
            }

            const auto font{ imgui::ImGuiService::Get()->PushCodeFont() };

            for ( const auto &[name, value]: rule.mProperties ) {
                ImGui::TextWrapped( "%s: %s", name.c_str(), value.c_str() );
            }

            ImGui::PopID();
        }
    }

    auto UiPreviewPanel::DrawValue( ui::UiDataModel &model, const eastl::string &name, const Rml::Variant &value ) const -> void {
        ImGui::PushID( name.c_str() );
        NextProperty( name );

        switch ( value.GetType() ) {
            case Rml::Variant::BOOL: {
                auto isOn{ value.Get<bool>() };

                if ( imgui::widget::ToggleSwitch( "##Value", isOn ) ) {
                    model.SetValue( name, Rml::Variant{ isOn } );
                }

                break;
            }
            case Rml::Variant::FLOAT:
            case Rml::Variant::DOUBLE:
            case Rml::Variant::INT:
            case Rml::Variant::INT64:
            case Rml::Variant::UINT:
            case Rml::Variant::UINT64: {
                auto number{ value.Get<f64>() };
                const auto speed{ glm::max( static_cast<f32>( glm::abs( number ) ) * 0.01f, kNumberSpeed ) };

                if ( ImGui::DragScalar( "##Value", ImGuiDataType_Double, &number, speed, nullptr, nullptr, "%.6g" ) ) {
                    model.SetValue( name, Rml::Variant{ number } );
                }

                break;
            }
            default: {
                const auto stored{ value.Get<Rml::String>() };
                eastl::string text{ stored.data(), stored.size() };

                if ( EditText( "##Value", text ) ) {
                    model.SetValue( name, Rml::Variant{ Rml::String{ text.c_str() } } );
                }

                break;
            }
        }

        ImGui::PopID();
    }

    auto UiPreviewPanel::DrawDataPage() -> void {
        auto *document{ GetDocument() };

        if ( !document ) {
            return;
        }

        auto &model{ document->GetModel() };

        if ( model.GetValues().empty() && model.GetLists().empty() ) {
            DrawHint( "ui_preview_no_data" );
            return;
        }

        if ( imgui::widget::Header( "Model", model.GetName().empty() ? MKT_LOC( "ui_preview_data" ).c_str() : model.GetName().c_str(), ImGuiTreeNodeFlags_DefaultOpen ) && BeginPropertyTable( "Values" ) ) {
            // A copy: setting one changes them.
            const auto values{ model.GetValues() };

            for ( const auto &[name, value]: values ) {
                DrawValue( model, name, value );
            }

            for ( const auto &[name, list]: model.GetLists() ) {
                NextProperty( name );
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled( "%s", MKT_LOC( "ui_preview_list" ).c_str() );
            }

            ImGui::EndTable();
        }

        if ( ImGui::Button( MKT_LOC( "ui_preview_reset_data" ).c_str(), { -FLT_MIN, 0.0f } ) ) {
            CloseDocument();
        }

        DrawHint( "ui_preview_data_help" );
    }

    auto UiPreviewPanel::DrawProblemsPage() const -> void {
        // "... at Hud.rcss:12", "... in Hud.rcss: 12." and "... on line 12 of Hud.rml."
        static const std::regex kPlace{ R"re(\b(?:at|in|on) ((?:[A-Za-z]\|)?[^:|]+\.(?:rcss|rml)):\s*(\d+))re" };
        static const std::regex kLine{ R"re(on line (\d+) of (.+\.rml))re" };

        const auto *document{ GetDocument() };

        if ( !document || document->GetProblems().empty() ) {
            DrawHint( "ui_preview_no_problems" );
            return;
        }

        const auto inset{ kInset * ImGui::GetFontSize() };

        for ( const auto &problem: document->GetProblems() ) {
            ImGui::PushID( &problem );
            ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{ inset, inset } );
            const auto isVisible{ ImGui::BeginChild( "Problem", { 0.0f, 0.0f }, ImGuiChildFlags_FrameStyle | ImGuiChildFlags_AutoResizeY ) };
            ImGui::PopStyleVar();

            if ( isVisible ) {
                const std::string text{ problem.data(), problem.size() };
                std::smatch match{};
                ImGui::TextWrapped( "%s", problem.c_str() );

                if ( std::regex_search( text, match, kPlace ) ) {
                    DrawFileLink( match[1].str().c_str(), static_cast<u32>( std::strtoul( match[2].str().c_str(), nullptr, 10 ) ) );
                }
                else if ( std::regex_search( text, match, kLine ) ) {
                    DrawFileLink( match[2].str().c_str(), static_cast<u32>( std::strtoul( match[1].str().c_str(), nullptr, 10 ) ) );
                }
            }

            ImGui::EndChild();
            ImGui::PopID();
        }
    }

    // As the sheet writes it: 3, 4, 6 or 8 digits.
    static auto ParseColor( const eastl::string &text ) -> ImU32 {
        static constexpr usize kChannels{ 4 };
        const auto digits{ text.substr( 1 ) };
        const usize width{ digits.size() <= kChannels ? 1u : 2u };
        eastl::array<u32, kChannels> channels{ 0u, 0u, 0u, 255u };

        for ( usize index{}; index < kChannels && ( index + 1 ) * width <= digits.size(); ++index ) {
            const auto part{ digits.substr( index * width, width ) };
            channels[index] = static_cast<u32>( std::strtoul( ( width == 1 ? part + part : part ).c_str(), nullptr, 16 ) );
        }

        return IM_COL32( channels[0], channels[1], channels[2], channels[3] );
    }

    auto UiPreviewPanel::DrawSheetPage() -> void {
        const auto unit{ ImGui::GetFontSize() };

        if ( imgui::widget::Section( "ui_preview_colors", true ) && !mSheet.mColors.empty() && ImGui::BeginTable( "Colors", 2, ImGuiTableFlags_SizingStretchSame ) ) {
            const auto side{ kSwatch * unit };

            for ( const auto &color: mSheet.mColors ) {
                ImGui::TableNextColumn();
                ImGui::PushID( color.c_str() );
                const auto corner{ ImGui::GetCursorScreenPos() };

                if ( ImGui::InvisibleButton( "Color", { ImGui::GetContentRegionAvail().x, side } ) ) {
                    ImGui::SetClipboardText( color.c_str() );
                }

                imgui::widget::TooltipText( MKT_LOC( "ui_preview_copy_color" ) );
                auto *draw{ ImGui::GetWindowDrawList() };
                const ImVec2 end{ corner.x + side, corner.y + side };

                if ( ImGui::IsItemHovered() ) {
                    draw->AddRectFilled( ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32( ImGuiCol_HeaderHovered ), ImGui::GetStyle().FrameRounding );
                }

                draw->AddRectFilled( corner, end, ParseColor( color ), ImGui::GetStyle().FrameRounding );
                draw->AddRect( corner, end, ImGui::GetColorU32( ImGuiCol_Border ), ImGui::GetStyle().FrameRounding );
                draw->AddText( { end.x + unit * 0.5f, corner.y + ( side - unit ) * 0.5f }, ImGui::GetColorU32( ImGuiCol_Text ), color.c_str() );
                ImGui::PopID();
            }

            ImGui::EndTable();
        }

        if ( !imgui::widget::Section( "ui_preview_used_by", true ) ) {
            return;
        }

        if ( mPages.empty() ) {
            DrawHint( "ui_preview_no_pages" );
        }

        const imgui::ImGuiScopedStyleVar spacing{ ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, 0.0f } };

        for ( usize index{}; index < mPages.size(); ++index ) {
            ImGui::PushID( static_cast<int>( index ) );
            const auto height{ ImGui::GetFrameHeight() };
            const auto origin{ ImGui::GetCursorScreenPos() };

            if ( ImGui::Selectable( "##Page", false, ImGuiSelectableFlags_None, { 0.0f, height } ) ) {
                ShowPage( index );
            }

            const auto next{ ImGui::GetCursorScreenPos() };
            const auto drawn{ DrawTreeRow( {
                .mOrigin = origin,
                .mHeight = height,
                .mIcon = ICON_MD_WEB,
                .mColor = ImGui::GetColorU32( ImGuiCol_Text ),
            } ) };
            ImGui::SetCursorScreenPos( drawn.mText );
            imgui::widget::FittedText( eastl::string{ mPages[index].GetFilename() }.c_str() );
            ImGui::SetCursorScreenPos( next );
            ImGui::Dummy( {} );
            ImGui::PopID();
        }
    }

    // ---------------------------------------------------------------- What can be done with it

    auto UiPreviewPanel::AddToScene() const -> void {
        auto *actor{ mState->mActiveScene->CreateActor( eastl::string{ mFile.GetStem() } ) };

        if ( !actor ) {
            return;
        }

        actor->AddComponent<scene::UiDocumentComponent>().mPath = scripting::ProjectScripts::MakeRelative( mFile );
        RecordCreatedActor( *mState, *actor );
        mState->SelectEntity( actor );
    }

    auto UiPreviewPanel::DrawActions() -> void {
        const auto half{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };
        const auto height{ ImGui::GetFrameHeight() + kActionExtraHeight };

        if ( !mIsSheet ) {
            ImGui::BeginDisabled( !mState->mActiveScene || mState->mRuntimeActive || mState->mViewerMode );

            if ( imgui::widget::AccentButton( MKT_LOC( "ui_preview_add" ).c_str(), { -FLT_MIN, height } ) ) {
                AddToScene();
            }

            ImGui::EndDisabled();
            imgui::widget::TooltipText( MKT_LOC( "ui_preview_add_help" ) );
        }

        if ( ImGui::Button( MKT_LOC( "ui_preview_edit" ).c_str(), { half, height } ) ) {
            ( void )filesystem::OpenInTextEditor( mFile, mState->mExternalEditor );
        }

        imgui::widget::TooltipText( MKT_LOC( "ui_preview_edit_help" ) );
        ImGui::SameLine();

        if ( ImGui::Button( MKT_LOC( "content_browser_show_in_explorer" ).c_str(), { half, height } ) ) {
            filesystem::OpenInExplorer( mFile );
        }
    }
}// namespace mikoto::editor
