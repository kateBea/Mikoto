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

#include <filesystem>
#include <mutex>

#include <EASTL/sort.h>
#include <EASTL/vector.h>
#include <EASTL/algorithm.h>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>
#include <Text/LocalizationService.hh>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetRegistryService.hh>
#include <Filesystem/CacheDirectories.hh>
#include <Filesystem/File.hh>
#include <Logging/Logger.hh>
#include <Material/Utility.hh>
#include <Scene/Component.hh>
#include <Threading/TaskService.hh>

#include <Renderer/Core/RenderSystem.hh>

#include <ImGui/Utility.hh>
#include <ImGui/ImGuiWidget.hh>
#include <ImGui/ImGuiService.hh>
#include <ImGui/IconsMaterialDesign.h>

#include <Panels/AssetsBrowser.hh>

#include <Application/EditorPaths.hh>
#include <Application/EditorState.hh>
#include <Application/PropertyWidgets.hh>

namespace mikoto::editor {

    using namespace core;
    using namespace asset;
    using namespace filesystem;
    using namespace renderer;
    using namespace renderer::rhi;

    // Browser cards: a rounded panel with a subtle drop shadow cast straight down, as if lit from
    // above. The shadow is copies of the card's shape, each one a little lower and fainter, so it
    // only shows under the bottom edge ( a cheap one-sided blur ). Hovered cards lift a little more.
    static constexpr f32 kCardRounding{ 4.0f };
    static constexpr f32 kCardPadding{ 6.0f };          // Inside the card, around its contents.
    static constexpr f32 kCardMargin{ 2.0f };           // Around the card; with the cell padding, half the gap between cards.
    static constexpr f32 kCardLineSpacing{ 1.0f };      // Between the name and detail lines.
    static constexpr f32 kMinThumbnailSize{ 48.0f };
    static constexpr f32 kMaxThumbnailSize{ 256.0f };
    static constexpr i32 kMaxCardColumns{ 64 };
    static constexpr f32 kColumnFitTolerance{ 1e-3f };  // Keeps a size computed for n columns at n after rounding.

    // Width a card adds around its thumbnail in its column: frame and cell padding on both sides,
    // plus the card's own padding and margin.
    static auto GetCardChrome() -> f32 {
        const auto &style{ ImGui::GetStyle() };
        return 2.0f * ( style.FramePadding.x + style.CellPadding.x + kCardPadding + kCardMargin );
    }

    // How many columns of at least this thumbnail size fit, and the thumbnail size that fills a
    // row of n columns exactly. The grid uses both, so the slider's steps match the grid.
    static auto GetCardColumns( f32 gridWidth, f32 thumbnailSize ) -> i32 {
        return eastl::clamp( as<i32>( gridWidth / ( thumbnailSize + GetCardChrome() ) + kColumnFitTolerance ), 1, kMaxCardColumns );
    }

    static auto GetCardThumbnailSize( f32 gridWidth, i32 columns ) -> f32 {
        return eastl::max( 1.0f, gridWidth / as<f32>( columns ) - GetCardChrome() );
    }
    static constexpr u32 kCardShadowLayers{ 4 };
    static constexpr f32 kCardShadowStep{ 1.0f };       // Pixels each layer drops below the previous one.
    static constexpr f32 kCardShadowAlpha{ .05f };      // Opacity of the nearest layer.
    static constexpr f32 kCardShadowOffset{ 1.0f };     // Pixels the first layer drops below the card.
    static constexpr f32 kCardHoverLift{ 1.6f };        // Shadow offset and opacity scale on hover.
    static constexpr f32 kCardFillLighten{ .045f };     // Text colour mixed into the window background.
    static constexpr f32 kCardBorderAlpha{ .07f };
    static constexpr f32 kCardSelectedBorder{ 1.5f };

    static auto DrawCardBackground( ImDrawList &drawList, ImVec2 min, ImVec2 max, bool hovered, bool selected ) -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto text{ style.Colors[ImGuiCol_Text] };
        const auto window{ style.Colors[ImGuiCol_WindowBg] };
        const f32 lift{ hovered ? kCardHoverLift : 1.0f };

        // Layer i drops ( offset + i * step ) * lift and fades linearly to zero, so the shadow is
        // darkest right under the edge. Layers never grow sideways: the sides and top stay clean.
        for ( u32 layer{}; layer < kCardShadowLayers; ++layer ) {
            const f32 drop{ ( kCardShadowOffset + kCardShadowStep * as<f32>( layer ) ) * lift };
            const f32 fade{ 1.0f - as<f32>( layer ) / as<f32>( kCardShadowLayers ) };
            drawList.AddRectFilled( ImVec2{ min.x, min.y + drop }, ImVec2{ max.x, max.y + drop },
                imgui::GetColorU32( imgui::ThemeColor::eShadow, kCardShadowAlpha * fade * lift ), kCardRounding );
        }

        const ImVec4 fill{ window.x + ( text.x - window.x ) * kCardFillLighten, window.y + ( text.y - window.y ) * kCardFillLighten,
            window.z + ( text.z - window.z ) * kCardFillLighten, 1.0f };
        drawList.AddRectFilled( min, max, ImGui::GetColorU32( fill ), kCardRounding );

        const auto border{ selected ? ImGui::GetColorU32( ImGuiCol_CheckMark ) : ImGui::GetColorU32( ImVec4{ text.x, text.y, text.z, kCardBorderAlpha } ) };
        drawList.AddRect( min, max, border, kCardRounding, 0, selected ? kCardSelectedBorder : 1.0f );
    }


    // One line of card text cut to the card's width: the longest prefix ( whole UTF-8 code
    // points ) that fits with "..." after it. Cards stay one size and text never leaves them;
    // the item tooltip shows the full name and path.
    static auto FittedText( eastl::string_view text, f32 width, bool disabled ) -> void {
        static constexpr eastl::string_view kEllipsis{ "..." };
        static constexpr u8 kContinuationMask{ 0xC0 };
        static constexpr u8 kContinuationByte{ 0x80 };

        const auto widthOf{ []( eastl::string_view part ) {
            return ImGui::CalcTextSize( part.data(), part.data() + part.size() ).x;
        } };

        eastl::string fitted{ text };

        if ( widthOf( text ) > width ) {
            const f32 room{ width - widthOf( kEllipsis ) };
            usize end{ text.size() };

            while ( end > 0 && widthOf( text.substr( 0, end ) ) > room ) {
                --end;

                while ( end > 0 && ( as<u8>( text[end] ) & kContinuationMask ) == kContinuationByte ) {
                    --end;
                }
            }

            fitted = eastl::string{ text.substr( 0, end ) };
            fitted.append( kEllipsis.data(), kEllipsis.size() );
        }

        if ( disabled ) {
            ImGui::TextDisabled( "%s", fitted.c_str() );
        }
        else {
            ImGui::TextUnformatted( fitted.c_str() );
        }
    }


    // The thumbnail size slider of the card grids. It moves through the sizes the grid can show:
    // one step per column count whose filled thumbnail lands between the minimum and maximum, from
    // many small cards to few large ones. In-between sizes would round to the same columns and
    // change nothing.
    static auto DrawThumbnailSizeSlider( f32 gridWidth, f32 &thumbnailSize ) -> void {
        eastl::vector<i32> steps{};

        for ( i32 columns{ kMaxCardColumns }; columns >= 1; --columns ) {
            const f32 size{ GetCardThumbnailSize( gridWidth, columns ) };

            if ( size >= kMinThumbnailSize && size <= kMaxThumbnailSize ) {
                steps.push_back( columns );
            }
        }

        if ( steps.empty() ) {
            steps.push_back( GetCardColumns( gridWidth, eastl::clamp( thumbnailSize, kMinThumbnailSize, kMaxThumbnailSize ) ) );
        }

        // The current step is the one closest to the columns the grid shows now.
        const i32 currentColumns{ GetCardColumns( gridWidth, thumbnailSize ) };
        const auto distance{ [currentColumns]( i32 columns ) {
            return columns > currentColumns ? columns - currentColumns : currentColumns - columns;
        } };
        i32 step{};

        for ( i32 index{}; index < as<i32>( steps.size() ); ++index ) {
            if ( distance( steps[index] ) < distance( steps[step] ) ) {
                step = index;
            }
        }

        const auto sizeText{ string::Format( "{:.0f} px", GetCardThumbnailSize( gridWidth, steps[step] ) ) };

        if ( ImGui::SliderInt( "##ThumbnailSize", &step, 0, as<i32>( steps.size() ) - 1, sizeText.c_str(), ImGuiSliderFlags_AlwaysClamp ) ) {
            thumbnailSize = GetCardThumbnailSize( gridWidth, steps[step] );
        }
    }

    static auto GetPrefabModelName( const EditorState::Prefab &prefab ) -> eastl::string {
        if ( const auto model{ prefab.mRequest.GetIfReady() }; model && !model->GetName().empty() ) {
            return eastl::string{ model->GetName() };
        }
        const auto &path{ prefab.mReference.GetPath() };
        // scene.gltf is a common export filename; its folder identifies the model
        // while it is loading, without forcing a load just to label a browser entry.
        const auto stem{ path.GetStem() };
        return eastl::string{ stem == "scene" ? path.GetDirectory().GetFilename() : stem };
    }

    // The material kinds a file's Type names, in the order the type filter lists them.
    struct MaterialKind {
        cstr mType{};
        cstr mKey{};
        cstr mFallback{};
    };

    static constexpr MaterialKind kMaterialKinds[]{
        { "SurfaceMaterial", "materials_browser_type_surface", "Surface" },
        { "TerrainMaterial", "materials_browser_type_terrain", "Terrain" },
        { "VolumeMaterial", "materials_browser_type_volume", "Volume" },
        { "SkyboxMaterial", "materials_browser_type_skybox", "Skybox" },
        { "PostProcessMaterial", "materials_browser_type_post_process", "Post process" },
        { "ParticleMaterial", "materials_browser_type_particle", "Particle" },
        { "TextMaterial", "materials_browser_type_text", "Text" },
        { "VideoMaterial", "materials_browser_type_video", "Video" },
    };

    static constexpr auto kMaterialExtension{ ".mktmtl" };
    static constexpr auto kMaterialDragPayload{ "CONTENT_BROWSER_TEXT_MATERIAL" };

    // The scene's material users are counted at most this often ( seconds ): it walks every mesh.
    static constexpr f32 kUserCountInterval{ 1.0f };

    // How a material file is matched against a mesh's material: the absolute path with forward
    // slashes, in lower case, since Windows paths ignore case.
    static auto GetMaterialKey( const Path &path ) -> eastl::string {
        const auto normal{ path.ToAbsolute().GetPathTyped<std::filesystem::path>().lexically_normal().generic_string() };
        eastl::string key{ normal.c_str() };

        for ( auto &character: key ) {
            if ( character >= 'A' && character <= 'Z' ) {
                character = as<char>( character - 'A' + 'a' );
            }
        }

        return key;
    }

    // Plain text for a card, without a widget label's ID part.
    static auto GetMaterialKindText( const eastl::string &type ) -> eastl::string {
        for ( const auto &kind: kMaterialKinds ) {
            if ( type == kind.mType ) {
                return MKT_LOC( kind.mKey );
            }
        }

        return type.empty() ? MKT_LOC( "materials_browser_type_unknown" ) : type;
    }

    MaterialsBrowserPanel::MaterialsBrowserPanel( const MaterialsBrowserPanelCreateInfo& info )
        : Panel{ "Materials Browser", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_PALETTE, mPanelName );

        // Open by default, docked with the Content Browser ( EditorChrome::ResetPanelLayout ).
        mPanelIsVisible = true;
    }

    // Lists the project's material files on a worker, reading each one's Type. Files that can't
    // be read are still listed, without a type.
    auto MaterialsBrowserPanel::RefreshLibrary() -> void {
        if ( mRoot.IsEmpty() || mScan ) {
            return;
        }

        auto scan{ eastl::make_shared<MaterialLibraryScan>() };
        const auto root{ mRoot };

        threading::TaskService::Get()->ExecuteWorkerTask( [scan, root] {
            eastl::vector<MaterialBrowserEntry> entries{};
            eastl::string message{};

            try {
                for ( auto it{ std::filesystem::recursive_directory_iterator{ root.GetPathTyped<std::filesystem::path>(),
                         std::filesystem::directory_options::skip_permission_denied } };
                      it != std::filesystem::recursive_directory_iterator{}; ++it ) {
                    if ( it->is_directory() && ( filesystem::CacheDirectories::IsReserved( it->path().filename() ) || it->path().filename() == ".git" ) ) {
                        it.disable_recursion_pending();
                        continue;
                    }

                    if ( !it->is_regular_file() || it->path().extension() != kMaterialExtension ) {
                        continue;
                    }

                    const Path path{ it->path() };
                    MaterialBrowserEntry entry{ .mPath = path, .mKey = GetMaterialKey( path ), .mName = eastl::string{ path.GetStem() } };

                    try {
                        const File file{ path };
                        const auto document{ core::YamlParser::Parse( file.GetContentsString() ) };
                        entry.mType = document["Type"].as<std::string>( "" ).c_str();
                    } catch ( const std::exception & ) {
                    }

                    entries.push_back( eastl::move( entry ) );
                }
            } catch ( const std::exception &error ) {
                message = error.what();
            }

            eastl::sort( entries.begin(), entries.end(), []( const MaterialBrowserEntry &lhs, const MaterialBrowserEntry &rhs ) {
                return lhs.mName != rhs.mName ? lhs.mName < rhs.mName : lhs.mKey < rhs.mKey;
            } );

            const std::lock_guard lock{ scan->mMutex };
            scan->mEntries = eastl::move( entries );
            scan->mError = eastl::move( message );
            scan->mReady = true;
        } );

        mScan = eastl::move( scan );
    }

    auto MaterialsBrowserPanel::UpdateScan() -> void {
        if ( !mScan ) {
            return;
        }

        const auto scan{ mScan };
        const std::lock_guard lock{ scan->mMutex };

        if ( scan->mReady ) {
            mEntries = eastl::move( scan->mEntries );
            mIsShownStale = true;
            mMessage = scan->mError;
            mScan.reset();
        }
    }

    // Which actors of the open scene use each material file, through their MaterialComponent.
    // Materials that came inside a model have no file and aren't counted.
    auto MaterialsBrowserPanel::CountSceneUsers( const f32 timeStep ) -> void {
        auto *scene{ mEditorState->mActiveScene };
        mSinceCount += timeStep;

        if ( scene == mCountedScene && mSinceCount < kUserCountInterval ) {
            return;
        }

        mSinceCount = 0.0f;
        mCountedScene = scene;
        mUsers.clear();
        mIsShownStale |= mSceneOnly;

        if ( !scene ) {
            return;
        }

        for ( auto [entity, component, tag]: scene->GetRegistry().view<scene::MaterialComponent, scene::TagComponent>().each() ) {
            const auto &material{ component.GetMaterialReference() };

            if ( !material.GetPtr() ) {
                continue;
            }

            const auto &source{ material::GetMaterialSourcePath( *material ) };

            if ( !source.IsEmpty() ) {
                // Making a key asks the file system: once per file.
                auto &key{ mKeys[eastl::string{ source.GetPath() }] };

                if ( key.empty() ) {
                    key = GetMaterialKey( source );
                }

                mUsers[key].push_back( as<u64>( tag.GetGuid() ) );
            }
        }
    }

    auto MaterialsBrowserPanel::GetUsers( const MaterialBrowserEntry &entry ) const -> const eastl::vector<u64> * {
        const auto found{ mUsers.find( entry.mKey ) };
        return found != mUsers.end() ? &found->second : nullptr;
    }

    auto MaterialsBrowserPanel::OpenMaterial( const Path &path ) -> void {
        try {
            if ( auto material{ AssetRegistryService::Get()->LoadNow<asset::Material>( path ).Get() } ) {
                mEditorState->mOpen.mMaterial.Request( eastl::move( material ) );
            }
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_ERROR( "Cannot open material '{}': {}", path.GetC_Str(), error.what() );
        }
    }

    auto MaterialsBrowserPanel::DrawToolbar() -> void {
        // Labelled rows share one label column, as in the prefab browser; the filter row follows.
        const auto &sizeLabel{ MKT_LOC( "materials_browser_thumbnail_size" ) };
        const auto &typeLabel{ MKT_LOC( "materials_browser_type" ) };
        const f32 labelColumn{ ImGui::GetCursorPosX()
            + eastl::max( ImGui::CalcTextSize( sizeLabel.c_str() ).x, ImGui::CalcTextSize( typeLabel.c_str() ).x )
            + ImGui::GetStyle().ItemSpacing.x };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( sizeLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );
        DrawThumbnailSizeSlider( mGridWidth > 0.0f ? mGridWidth : ImGui::GetContentRegionAvail().x, mThumbnailSize );

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( typeLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );

        const auto allTypes{ imgui::widget::LocalizedLabel( "materials_browser_all_types", "All types" ) };
        const auto preview{ mTypeFilter == 0 ? allTypes : imgui::widget::LocalizedLabel( kMaterialKinds[mTypeFilter - 1].mKey, kMaterialKinds[mTypeFilter - 1].mFallback ) };

        if ( ImGui::BeginCombo( "##Type", preview.c_str() ) ) {
            if ( ImGui::Selectable( allTypes.c_str(), mTypeFilter == 0 ) ) {
                mTypeFilter = 0;
                mIsShownStale = true;
            }

            for ( i32 index{}; index < as<i32>( eastl::size( kMaterialKinds ) ); ++index ) {
                const auto &kind{ kMaterialKinds[index] };

                if ( ImGui::Selectable( imgui::widget::LocalizedLabel( kind.mKey, kind.mFallback ).c_str(), mTypeFilter == index + 1 ) ) {
                    mTypeFilter = index + 1;
                    mIsShownStale = true;
                }
            }

            ImGui::EndCombo();
        }

        // The filter takes its own row; under it, the scene toggle on the left and Refresh pinned right.
        const auto filterHint{ string::Format( "{}{}", ICON_MD_SEARCH, MKT_LOC( "materials_browser_filter" ).c_str() ) };
        ImGui::SetNextItemWidth( -FLT_MIN );

        if ( ImGui::InputTextWithHint( "##Filter", filterHint.c_str(), mFilter.InputBuf, IM_ARRAYSIZE( mFilter.InputBuf ) ) ) {
            mFilter.Build();
            mIsShownStale = true;
        }

        const auto sceneLabel{ imgui::widget::LocalizedLabel( "materials_browser_scene_only", "In this scene" ) };
        const auto refreshLabel{ string::Format( "{} {}###Refresh", ICON_MD_REFRESH, MKT_LOC( "materials_browser_refresh_button" ).c_str() ) };
        const f32 buttonWidth{ ImGui::CalcTextSize( refreshLabel.c_str(), nullptr, true ).x + 2.0f * ImGui::GetStyle().FramePadding.x };
        // The row's right edge in window coordinates, which SameLine's offset counts from.
        const f32 rowRight{ ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x };

        const bool wasSceneOnly{ mSceneOnly };
        DrawInlineSwitch( sceneLabel, mSceneOnly );
        mIsShownStale |= mSceneOnly != wasSceneOnly;
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "materials_browser_scene_only_help" ).c_str() );

        ImGui::SameLine( eastl::max( rowRight - buttonWidth, ImGui::GetCursorPosX() ) );
        ImGui::BeginDisabled( mScan != nullptr );

        if ( ImGui::Button( refreshLabel.c_str() ) ) {
            RefreshLibrary();
        }

        ImGui::EndDisabled();
        imgui::widget::ItemTooltip( "%s", MKT_LOC( "materials_browser_refresh" ).c_str() );
    }

    auto MaterialsBrowserPanel::DrawCard( const MaterialBrowserEntry &entry, const f32 size ) -> void {
        const auto &style{ ImGui::GetStyle() };
        const auto *users{ GetUsers( entry ) };
        const bool selected{ mSelected == entry.mPath };

        // The card's height from its contents: the thumbnail, then the name, type and users lines,
        // each one line cut to the card's width. Drawn first so it sits behind them.
        static constexpr u32 kTextLines{ 3 };
        const f32 contentWidth{ size + 2.0f * style.FramePadding.x };
        const f32 lineStep{ ImGui::GetTextLineHeight() + kCardLineSpacing };
        const f32 contentHeight{ size + 2.0f * style.FramePadding.y + style.ItemSpacing.y + lineStep * as<f32>( kTextLines ) };
        const f32 rowMargin{ kCardMargin + style.CellPadding.x - style.CellPadding.y };

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + rowMargin );
        ImGui::Indent( kCardMargin + kCardPadding );

        const ImVec2 cardMin{ ImGui::GetCursorScreenPos().x - kCardPadding, ImGui::GetCursorScreenPos().y };
        const ImVec2 cardMax{ cardMin.x + contentWidth + 2.0f * kCardPadding, cardMin.y + contentHeight + 2.0f * kCardPadding };
        auto &drawList{ *ImGui::GetWindowDrawList() };

        // The shadow spreads past the table cell, which would clip it.
        drawList.PushClipRect( ImGui::GetWindowPos(), ImVec2{ ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
            ImGui::GetWindowPos().y + ImGui::GetWindowSize().y }, true );
        DrawCardBackground( drawList, cardMin, cardMax, ImGui::IsMouseHoveringRect( cardMin, cardMax ), selected );
        drawList.PopClipRect();

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + kCardPadding );

        TextureHandle thumbnail{};

        // Previews are made for cards on screen only: hundreds of materials would otherwise all
        // render and compress at once.
        if ( mThumbnailCache && ImGui::IsRectVisible( cardMin, cardMax ) ) {
            if ( !mThumbnailCache->Contains( entry.mPath ) ) {
                mThumbnailCache->CreateThumbnailAsync( entry.mPath );
            }

            thumbnail = mThumbnailCache->GetThumbnail( entry.mPath ).mThumbnail;
        }

        // Register the texture every frame; cached ImGui IDs may be retired while this panel is hidden.
        const ImTextureID image{ thumbnail ? imgui::ImGuiService::Get()->GetTextureID( thumbnail ) : ImTextureID{} };
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
        const auto tint{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4{ tint.x, tint.y, tint.z, 0.035f } );
        ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4{ tint.x, tint.y, tint.z, 0.06f } );

        if ( image != ImTextureID{} ) {
            imgui::widget::FadingImageButton( "##Material", image, ImVec2{ size, size } );
        }
        else {
            ImGui::Button( ICON_MD_PALETTE, ImVec2{ size + 2.0f * style.FramePadding.x, size + 2.0f * style.FramePadding.y } );
        }

        ImGui::PopStyleColor( 3 );
        ImGui::PopStyleVar();

        if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
            mSelected = entry.mPath;
        }

        if ( ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) ) {
            OpenMaterial( entry.mPath );
        }

        imgui::widget::ItemTooltip( MKT_LOC( "materials_browser_card_tooltip" ).c_str(), entry.mName.c_str(), entry.mPath.GetC_Str() );

        if ( ImGui::BeginDragDropSource() ) {
            const auto text{ entry.mPath.GetPath() };
            ImGui::SetDragDropPayload( kMaterialDragPayload, text.data(), text.size() + 1 );

            if ( image != ImTextureID{} ) {
                ImGui::Image( image, ImVec2{ 48.0f, 48.0f } );
            }

            ImGui::TextUnformatted( entry.mName.c_str() );
            ImGui::EndDragDropSource();
        }

        if ( ImGui::BeginPopupContextItem( "MaterialActions" ) ) {
            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "materials_browser_open", "Open in Material Editor" ).c_str() ) ) {
                OpenMaterial( entry.mPath );
            }

            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "materials_browser_select_users", "Select actors using it" ).c_str(), nullptr, false,
                     users != nullptr && !mEditorState->mRuntimeActive ) ) {
                mEditorState->SelectEntities( *users );
            }

            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "prefabs_browser_copy_path", "Copy path" ).c_str() ) ) {
                ImGui::SetClipboardText( entry.mPath.GetC_Str() );
            }

            ImGui::EndPopup();
        }

        const f32 labelWidth{ size + 2.0f * style.FramePadding.x };
        const auto usage{ users ? string::Format( fmt::runtime( MKT_LOC( "materials_browser_used_by" ).c_str() ), users->size() )
                                : MKT_LOC( "materials_browser_unused" ) };

        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{} );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, kCardLineSpacing } );
        FittedText( entry.mName, labelWidth, false );
        FittedText( GetMaterialKindText( entry.mType ), labelWidth, true );
        FittedText( usage, labelWidth, true );
        ImGui::PopStyleVar( 2 );

        ImGui::Unindent( kCardMargin + kCardPadding );
        ImGui::Dummy( ImVec2{ 0.0f, kCardPadding + rowMargin } );
    }

    auto MaterialsBrowserPanel::UpdateShown() -> void {
        if ( !mIsShownStale ) {
            return;
        }

        mIsShownStale = false;
        mShown.clear();

        for ( usize index{}; index < mEntries.size(); ++index ) {
            const auto &entry{ mEntries[index] };
            const bool typeMatches{ mTypeFilter == 0 || entry.mType == kMaterialKinds[mTypeFilter - 1].mType };
            const auto searchText{ string::Format( "{} {}", entry.mName, entry.mPath.GetC_Str() ) };

            if ( typeMatches && ( !mSceneOnly || GetUsers( entry ) ) && mFilter.PassFilter( searchText.c_str() ) ) {
                mShown.push_back( index );
            }
        }
    }

    auto MaterialsBrowserPanel::DrawGrid() -> void {
        UpdateShown();

        if ( ImGui::BeginChild( "MaterialGrid", ImVec2{ 0.0f, 0.0f } ) ) {
            if ( mScan && mEntries.empty() ) {
                ImGui::TextDisabled( "%s", MKT_LOC( "materials_browser_scanning" ).c_str() );
            }
            else if ( mShown.empty() ) {
                const bool filtered{ mFilter.IsActive() || mTypeFilter != 0 || mSceneOnly };
                ImGui::TextDisabled( "%s", MKT_LOC( filtered ? "materials_browser_no_matching" : "materials_browser_no_materials" ).c_str() );
            }
            else {
                const f32 availableWidth{ ImGui::GetContentRegionAvail().x };
                mGridWidth = availableWidth;

                // The slider picks how many columns fit; the cards then grow to fill their column.
                const i32 columns{ GetCardColumns( availableWidth, mThumbnailSize ) };
                const f32 size{ GetCardThumbnailSize( availableWidth, columns ) };

                if ( ImGui::BeginTable( "Materials", columns, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
                    // A project can have thousands of materials: only the rows in view are drawn, all of one height.
                    const auto perRow{ as<usize>( columns ) };
                    ImGuiListClipper clipper{};
                    clipper.Begin( as<i32>( ( mShown.size() + perRow - 1 ) / perRow ) );

                    while ( clipper.Step() ) {
                        const auto last{ eastl::min( as<usize>( clipper.DisplayEnd ) * perRow, mShown.size() ) };

                        for ( auto place{ as<usize>( clipper.DisplayStart ) * perRow }; place < last; ++place ) {
                            const auto &entry{ mEntries[mShown[place]] };
                            ImGui::TableNextColumn();
                            ImGui::PushID( entry.mKey.c_str() );
                            DrawCard( entry, size );
                            ImGui::PopID();
                        }
                    }

                    ImGui::EndTable();
                }
            }
        }

        ImGui::EndChild();
    }

    auto MaterialsBrowserPanel::OnRender( const f32 timeStep ) -> void {
        MKT_BEGIN_PROFILER();

        // Closing drops the scan's result; opening lists the folder again, so new files show up.
        const bool opened{ mPanelIsVisible && !mWasVisible };
        mWasVisible = mPanelIsVisible;

        if ( !mPanelIsVisible || !mEditorState ) {
            return;
        }

        const auto root{ mEditorState->mCommands.mGetProjectAssets ? mEditorState->mCommands.mGetProjectAssets() : Path{} };

        if ( root != mRoot ) {
            mRoot = root;
            mScan.reset();
            mEntries.clear();
            mKeys.clear();
            mIsShownStale = true;
            mSelected = {};
            RefreshLibrary();
        }
        else if ( opened ) {
            RefreshLibrary();
        }

        UpdateScan();

        ImGui::SetNextWindowSize( ImVec2{ 540.0f, 400.0f }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }

        CountSceneUsers( timeStep );
        mPanelIsHovered = ImGui::IsWindowHovered();
        mPanelIsFocused = ImGui::IsWindowFocused();

        // Allocate the cache only when opened; previews render asynchronously.
        if ( !mThumbnailCache && mEditorState->mThumbnailRenderer ) {
            mThumbnailCache = eastl::make_unique<ThumbnailCache>( mEditorState->mThumbnailRenderer, RenderSystem::Get()->GetGpuDevice() );
        }

        if ( mThumbnailCache ) {
            mThumbnailCache->UploadReady();
        }

        if ( mRoot.IsEmpty() ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "materials_browser_no_project" ).c_str() );
            ImGui::End();
            return;
        }

        DrawToolbar();

        if ( !mMessage.empty() ) {
            ImGui::TextDisabled( "%s", mMessage.c_str() );
        }

        ImGui::Separator();
        DrawGrid();
        ImGui::End();
    }

    PrefabsBrowserPanel::PrefabsBrowserPanel( const PrefabsBrowserPanelCreateInfo& info )
        : Panel{ "Prefabs Browser", "Panel", info.mGroup, info.mIsToggleable },
          mEditorState{ info.mState } {
        MKT_BEGIN_PROFILER();
        mPanelHeaderName = imgui::widget::MakeIconTitle( ICON_MD_VIEW_IN_AR, mPanelName );
        mPanelIsVisible = false;
    }

    auto PrefabsBrowserPanel::OnRender( core::f32 ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPanelIsVisible ) {
            return;
        }

        ImGui::SetNextWindowSize( ImVec2{ 540.0f, 400.0f }, ImGuiCond_FirstUseEver );

        if ( !imgui::BeginWindow( GetHeaderName().data(), &mPanelIsVisible, ImGuiWindowFlags_NoCollapse ) ) {
            ImGui::End();
            return;
        }

        mPanelIsHovered = ImGui::IsWindowHovered();
        mPanelIsFocused = ImGui::IsWindowFocused();

        if ( !mEditorState ) {
            ImGui::TextDisabled( MKT_LOC( "prefabs_browser_no_editor_state_available" ).c_str() );
            ImGui::End();
            return;
        }

        // Allocate the cache only when opened. Queue previews asynchronously
        // through the same renderer used by the other preview consumers.
        if ( !mThumbnailCache && mEditorState->mThumbnailRenderer ) {
            mThumbnailCache = eastl::make_unique<ThumbnailCache>(
                mEditorState->mThumbnailRenderer, renderer::RenderSystem::Get()->GetGpuDevice() );
        }

        if ( mThumbnailCache ) {
            mThumbnailCache->UploadReady();
        }

        // Labelled rows share one label column, so the thumbnail-size and path frames start at the
        // same x whatever the language. The filter sits under them at full width.
        const auto &sizeLabel{ MKT_LOC( "prefabs_browser_thumbnail_size" ) };
        const auto &pathLabel{ MKT_LOC( "prefabs_browser_path" ) };
        // SameLine's offset counts from the window's edge, so the column starts after the line's
        // own start ( the window padding ), then the widest label, then the usual item gap.
        const f32 labelColumn{ ImGui::GetCursorPosX()
            + eastl::max( ImGui::CalcTextSize( sizeLabel.c_str() ).x, ImGui::CalcTextSize( pathLabel.c_str() ).x )
            + ImGui::GetStyle().ItemSpacing.x };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( sizeLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );
        DrawThumbnailSizeSlider( mPrefabGridWidth > 0.0f ? mPrefabGridWidth : ImGui::GetContentRegionAvail().x, mThumbnailSize );

        // Resolve selection against the live collection rather than retaining
        // an iterator across editor-state changes.
        const auto& prefabs{ mEditorState->mPrefabs };
        const auto selected{ prefabs.find( static_cast<PrefabModelType>( mSelectedPrefab ) ) };
        const filesystem::Path path{ selected != prefabs.end() ? selected->second.mReference.GetPath() : filesystem::Path{} };
        eastl::string pathText{ ( path.IsEmpty() ? filesystem::Path{ GetEditorPaths().mPrefabs } : path ).GetC_Str() };

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted( pathLabel.c_str() );
        ImGui::SameLine( labelColumn );
        ImGui::SetNextItemWidth( -1.0f );
        ImGui::InputText( "##PrefabPath", pathText.data(), pathText.size() + 1, ImGuiInputTextFlags_ReadOnly );
        mikoto::imgui::widget::ItemTooltip( "%s", pathText.c_str() );

        ImGui::SetNextItemWidth( -1.0f );
        const auto filterHint{ string::Format( "{}{}", ICON_MD_SEARCH, MKT_LOC( "prefabs_browser_filter_prefabs" ).c_str() ) };

        if ( ImGui::InputTextWithHint( "##Filter", filterHint.c_str(), mFilter.InputBuf, IM_ARRAYSIZE( mFilter.InputBuf ) ) ) {
            mFilter.Build();
        }

        ImGui::Separator();

        eastl::vector<PrefabModelType> filtered{};
        filtered.reserve( prefabs.size() );

        for ( const auto& prefabEntry: prefabs ) {
            const auto& type{ prefabEntry.first };

            const auto searchText{ string::Format( "{} {}", GetPrefabModelName( prefabEntry.second ), prefabEntry.second.mReference.GetPath().GetPath() ) };
            if ( mFilter.PassFilter( searchText.c_str() ) ) {
                filtered.push_back( type );
            }
        }

        eastl::sort( filtered.begin(), filtered.end(), [&prefabs]( PrefabModelType lhs, PrefabModelType rhs ) {
            return GetPrefabModelName( prefabs.at( lhs ) ) < GetPrefabModelName( prefabs.at( rhs ) );
        } );

        if ( ImGui::BeginChild( "PrefabGrid", ImVec2{ 0.0f, 0.0f } ) ) {
            if ( filtered.empty() ) {
                ImGui::TextDisabled( mFilter.IsActive() ? MKT_LOC( "prefabs_browser_no_matching_prefabs" ).c_str() : MKT_LOC( "prefabs_browser_no_prefabs_loaded" ).c_str() );
            }
            else {
                const auto& style{ ImGui::GetStyle() };
                const core::f32 availableWidth{ ImGui::GetContentRegionAvail().x };
                mPrefabGridWidth = availableWidth;
                // The slider picks how many columns fit; the cards then grow to fill their column,
                // so the grid stays packed instead of leaving the leftover width between cards.
                const core::i32 columns{ GetCardColumns( availableWidth, mThumbnailSize ) };
                const core::f32 size{ GetCardThumbnailSize( availableWidth, columns ) };

                // Gap between cards. Across: the column pitch minus the card's width, which leaves
                // 2 ( margin + cell padding x ). Down: the margins above and below the card plus the
                // cell padding y of both rows. The vertical margin is chosen so the two gaps match.
                const core::f32 rowMargin{ kCardMargin + style.CellPadding.x - style.CellPadding.y };

                if ( ImGui::BeginTable( "Prefabs", columns, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
                    for ( const auto type: filtered ) {
                        ImGui::TableNextColumn();
                        ImGui::PushID( static_cast<core::i32>( type ) );

                        const auto& prefab{ prefabs.at( type ) };
                        const auto& modelPath{ prefab.mReference.GetPath() };
                        const auto modelName{ GetPrefabModelName( prefab ) };
                        const auto model{ prefab.mRequest.GetIfReady() };
                        renderer::rhi::TextureHandle thumbnail{};

                        // The card's height from its contents: the thumbnail, then the name and two or
                        // three detail lines ( see below ), each one line cut to the card's width. Drawn
                        // first so it sits behind them. The lines are packed with kCardLineSpacing.
                        const core::f32 contentWidth{ size + 2.0f * style.FramePadding.x };
                        const core::f32 lineStep{ ImGui::GetTextLineHeight() + kCardLineSpacing };
                        const core::u32 textLines{ model ? 4u : 3u };
                        const core::f32 contentHeight{ size + 2.0f * style.FramePadding.y + style.ItemSpacing.y + lineStep * as<core::f32>( textLines ) };

                        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + rowMargin );
                        ImGui::Indent( kCardMargin + kCardPadding );

                        const ImVec2 cardMin{ ImGui::GetCursorScreenPos().x - kCardPadding, ImGui::GetCursorScreenPos().y };
                        const ImVec2 cardMax{ cardMin.x + contentWidth + 2.0f * kCardPadding, cardMin.y + contentHeight + 2.0f * kCardPadding };
                        auto &drawList{ *ImGui::GetWindowDrawList() };

                        // The shadow spreads past the table cell, which would clip it.
                        drawList.PushClipRect( ImGui::GetWindowPos(), ImVec2{ ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                            ImGui::GetWindowPos().y + ImGui::GetWindowSize().y }, true );
                        DrawCardBackground( drawList, cardMin, cardMax, ImGui::IsMouseHoveringRect( cardMin, cardMax ),
                            mSelectedPrefab == static_cast<core::i32>( type ) );
                        drawList.PopClipRect();

                        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + kCardPadding );

                        // Previews are made for cards on screen only.
                        if ( mThumbnailCache && ImGui::IsRectVisible( cardMin, cardMax ) && prefab.mRequest.GetState() == asset::AssetState::eReady && !modelPath.IsEmpty() ) {
                            if ( !mThumbnailCache->Contains( modelPath ) ) {
                                mThumbnailCache->CreateThumbnailAsync( modelPath );
                            }

                            thumbnail = mThumbnailCache->GetThumbnail( modelPath ).mThumbnail;
                        }

                        // Register the texture every frame; cached ImGui IDs may
                        // be retired while this panel is hidden.
                        const ImTextureID image{ thumbnail ? imgui::ImGuiService::Get()->GetTextureID( thumbnail ) : ImTextureID{} };
                        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
                        ImGui::PushStyleColor( ImGuiCol_Button, ImVec4{} );
                        const auto tint{ ImGui::GetStyleColorVec4( ImGuiCol_Text ) };
                        ImGui::PushStyleColor( ImGuiCol_ButtonHovered, ImVec4{ tint.x, tint.y, tint.z, 0.035f } );
                        ImGui::PushStyleColor( ImGuiCol_ButtonActive, ImVec4{ tint.x, tint.y, tint.z, 0.06f } );

                        if ( image != ImTextureID{} ) {
                            imgui::widget::FadingImageButton( "##Prefab", image, ImVec2{ size, size } );
                        }
                        else {
                            ImGui::Button( ICON_MD_VIEW_IN_AR, ImVec2{ size + 2.0f * style.FramePadding.x, size + 2.0f * style.FramePadding.y } );
                        }

                        ImGui::PopStyleColor( 3 );
                        ImGui::PopStyleVar();

                        if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) || ImGui::IsItemClicked( ImGuiMouseButton_Right ) ) {
                            mSelectedPrefab = static_cast<core::i32>( type );
                        }

                        mikoto::imgui::widget::ItemTooltip( MKT_LOC( "prefabs_browser_drag_into_the_scene_panel_to_add_an_instance" ).c_str(), modelName.c_str(), modelPath.GetC_Str() );

                        if ( ImGui::IsItemHovered() ) {
                            if ( prefab.mRequest.GetState() == asset::AssetState::eFailed ) {
                                ImGui::SetTooltip( "%s", prefab.mRequest.GetError().c_str() );
                            }
                            else if ( prefab.mRequest.GetState() != asset::AssetState::eReady ) {
                                ImGui::SetTooltip( "%s: loading...", modelName.c_str() );
                            }
                        }

                        if ( !modelPath.IsEmpty() && ImGui::BeginDragDropSource() ) {
                            const auto text{ modelPath.GetPath() };
                            ImGui::SetDragDropPayload( "CONTENT_BROWSER_TEXT_MODEL", text.data(), text.size() + 1 );

                            if ( image != ImTextureID{} ) {
                                ImGui::Image( image, ImVec2{ 48.0f, 48.0f } );
                            }

                            ImGui::TextUnformatted( modelName.c_str() );
                            ImGui::EndDragDropSource();
                        }

                        if ( ImGui::BeginPopupContextItem( "PrefabActions" ) ) {
                            if ( ImGui::MenuItem( imgui::widget::LocalizedLabel( "prefabs_browser_copy_path", "Copy path" ).c_str(), nullptr, false, !modelPath.IsEmpty() ) ) {
                                ImGui::SetClipboardText( modelPath.GetC_Str() );
                            }

                            ImGui::EndPopup();
                        }

                        const core::f32 labelWidth{ size + 2.0f * style.FramePadding.x };
                        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2{} );
                        ImGui::PushStyleVar( ImGuiStyleVar_ButtonTextAlign, ImVec2{ 0.5f, 0.5f } );
                        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, kCardLineSpacing } );
                        FittedText( modelName, labelWidth, false );

                        if ( model ) {
                            FittedText( string::Format( "{} nodes / {} rigs", model->GetMeshNodeCount(), model->GetRigs().size() ), labelWidth, true );

                            core::usize clips{};

                            for ( core::u32 rig{}; rig < model->GetRigs().size(); ++rig ) {
                                clips += model->GetAnimations( rig ).size();
                            }

                            FittedText( string::Format( "{} clips", clips ), labelWidth, true );
                        }
                        else {
                            FittedText( prefab.mRequest.GetState() == asset::AssetState::eFailed ? "Load failed" : "Loading...", labelWidth, true );
                        }

                        FittedText( modelPath.GetFilename(), labelWidth, true );
                        ImGui::PopStyleVar( 3 );

                        ImGui::Unindent( kCardMargin + kCardPadding );
                        ImGui::Dummy( ImVec2{ 0.0f, kCardPadding + rowMargin } );
                        ImGui::PopID();
                    }

                    ImGui::EndTable();
                }
            }
        }

        ImGui::EndChild();
        ImGui::End();
    }

}// namespace mikoto::editor
