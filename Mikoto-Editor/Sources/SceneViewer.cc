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
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <type_traits>

#include <imgui.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <glm/glm.hpp>

#include <yaml-cpp/yaml.h>

#include <Application/ProjectCreationDialog.hh>
#include <Application/SceneViewer.hh>

#include <Assets/Utility.hh>
#include <Core/String.hh>
#include <Filesystem/FileSystem.hh>
#include <ImGui/IconsMaterialDesign.h>
#include <ImGui/ImGuiWidget.hh>
#include <Scripting/Game/GameSettings.hh>
#include <Text/LocalizationService.hh>

namespace mikoto::editor {

    static constexpr const char *kViewerFolder{ "MikotoViewer" };

    // The remembered choices: SDL's preference folder ( %APPDATA%/Mikoto/Editor on Windows ).
    // https://wiki.libsdl.org/SDL3/SDL_GetPrefPath
    static constexpr const char *kOrganization{ "Mikoto" };
    static constexpr const char *kApplication{ "Editor" };
    static constexpr const char *kSettingsFile{ "Scene viewer.yaml" };
    static constexpr core::i32 kSettingsVersion{ 1 };

    static constexpr const char *kSceneExtension{ ".mktscn" };
    static constexpr const char *kCompressedSceneExtension{ ".mktscn.zst" };
    static constexpr const char *kImageFilter{ "hdr,exr,png,jpg,jpeg" };

    static auto GetSettingsPath() -> std::filesystem::path {
        char *folder{ SDL_GetPrefPath( kOrganization, kApplication ) };

        if ( folder == nullptr ) {
            return {};
        }

        // SDL gives UTF-8.
        const std::filesystem::path path{ std::u8string{ reinterpret_cast<const char8_t *>( folder ) } };
        SDL_free( folder );
        return path / kSettingsFile;
    }

    // An enum read back from the file, or the fallback when the number is out of range.
    template<typename Enum>
    static auto ReadEnum( const YAML::Node &node, Enum last, Enum fallback ) -> Enum {
        const auto value{ node.as<core::i32>( static_cast<core::i32>( fallback ) ) };
        return value < 0 || value > static_cast<core::i32>( last ) ? fallback : static_cast<Enum>( value );
    }

    auto SceneViewerSettings::Load() -> SceneViewerSettings {
        SceneViewerSettings settings{};
        const auto path{ GetSettingsPath() };
        std::error_code error{};

        if ( path.empty() || !std::filesystem::is_regular_file( path, error ) ) {
            return settings;
        }

        try {
            const auto document{ YAML::LoadFile( path.string() ) };

            if ( document["Version"].as<core::i32>( 0 ) != kSettingsVersion ) {
                return settings;
            }

            settings.mRenderer = ReadEnum( document["Renderer"], ViewerRenderer::ePathTracer, settings.mRenderer );
            settings.mResolution = ReadEnum( document["Resolution"], renderer::rhi::RenderResolution::e3120P, settings.mResolution );
            settings.mMultisampling = ReadEnum( document["Multisampling"], renderer::rhi::Multisampling::eMsaaX16, settings.mMultisampling );
            settings.mCompressTextures = document["CompressTextures"].as<bool>( settings.mCompressTextures );
            settings.mEnvironment = ReadEnum( document["Environment"], ViewerEnvironment::eColor, settings.mEnvironment );
            settings.mEnvironmentImage = filesystem::Path{ document["EnvironmentImage"].as<std::string>( "" ).c_str() };
            settings.mLighting = ReadEnum( document["Lighting"], ViewerLighting::eFileAndSun, settings.mLighting );
            settings.mCamera = ReadEnum( document["Camera"], ViewerCamera::eFramed, settings.mCamera );

            if ( const auto color{ document["BackgroundColor"] }; color.IsSequence() && color.size() == 3 ) {
                settings.mBackgroundColor = { color[0].as<core::f32>(), color[1].as<core::f32>(), color[2].as<core::f32>() };
            }
        } catch ( const YAML::Exception & ) {
            // A damaged file only loses the remembered choices.
            return SceneViewerSettings{};
        }

        return settings;
    }

    auto SceneViewerSettings::Save() const -> void {
        const auto path{ GetSettingsPath() };

        if ( path.empty() ) {
            return;
        }

        YAML::Emitter out{};
        out << YAML::BeginMap;
        out << YAML::Key << "Version" << YAML::Value << kSettingsVersion;
        out << YAML::Key << "Renderer" << YAML::Value << static_cast<core::i32>( mRenderer );
        out << YAML::Key << "Resolution" << YAML::Value << static_cast<core::i32>( mResolution );
        out << YAML::Key << "Multisampling" << YAML::Value << static_cast<core::i32>( mMultisampling );
        out << YAML::Key << "CompressTextures" << YAML::Value << mCompressTextures;
        out << YAML::Key << "Environment" << YAML::Value << static_cast<core::i32>( mEnvironment );
        out << YAML::Key << "EnvironmentImage" << YAML::Value << mEnvironmentImage.GetC_Str();
        out << YAML::Key << "BackgroundColor" << YAML::Value << YAML::Flow << YAML::BeginSeq
            << mBackgroundColor.x << mBackgroundColor.y << mBackgroundColor.z << YAML::EndSeq;
        out << YAML::Key << "Lighting" << YAML::Value << static_cast<core::i32>( mLighting );
        out << YAML::Key << "Camera" << YAML::Value << static_cast<core::i32>( mCamera );
        out << YAML::EndMap;

        std::ofstream stream{ path, std::ios::binary | std::ios::trunc };
        stream << out.c_str();
    }

    auto SceneViewerSettings::ApplyTo( renderer::SceneRenderSettings &settings ) const -> void {
        settings.mResolution = mResolution;
        settings.mMultisampling = mMultisampling;
        settings.mRayTracing.mPathTracingEnabled = mRenderer == ViewerRenderer::ePathTracer && scripting::GameSettings::IsRayTracingSupported();
    }

    auto IsMikotoSceneFile( const filesystem::Path &path ) -> bool {
        const auto name{ path.GetPathTyped<std::filesystem::path>().filename().string() };
        return name.ends_with( kSceneExtension ) || name.ends_with( kCompressedSceneExtension );
    }

    auto IsSceneViewerFile( const filesystem::Path &path ) -> bool {
        return asset::IsFileModel( path ) || IsMikotoSceneFile( path );
    }

    static auto GetViewerRoot() -> std::filesystem::path {
        std::error_code error{};
        const auto temp{ std::filesystem::temp_directory_path( error ) };
        return error ? std::filesystem::path{} : temp / kViewerFolder;
    }

    auto GetSceneViewerFolder( const filesystem::Path &source ) -> std::filesystem::path {
        const auto absolute{ source.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const auto key{ std::hash<std::string>{}( absolute.generic_string() ) };
        const auto name{ string::Format( "{}-{:016x}", absolute.stem().string(), key ) };
        return GetViewerRoot() / std::filesystem::path{ name.c_str() };
    }

    auto IsSceneViewerProject( const filesystem::Path &projectFile ) -> bool {
        const auto root{ GetViewerRoot() };

        if ( root.empty() || projectFile.IsEmpty() ) {
            return false;
        }

        const auto relative{ projectFile.ToAbsolute().GetPathTyped<std::filesystem::path>().lexically_relative( root ) };
        return !relative.empty() && *relative.begin() != ".." && !relative.is_absolute();
    }

    auto RemoveSceneViewerFolders( const std::filesystem::path &keep ) -> void {
        const auto root{ GetViewerRoot() };
        std::error_code error{};

        if ( root.empty() || !std::filesystem::is_directory( root, error ) ) {
            return;
        }

        for ( const auto &entry: std::filesystem::directory_iterator{ root, error } ) {
            if ( !keep.empty() && std::filesystem::equivalent( entry.path(), keep, error ) ) {
                continue;
            }

            std::error_code removal{};
            std::filesystem::remove_all( entry.path(), removal );
        }
    }

    auto SceneViewerDialog::Open( const filesystem::Path &file ) -> void {
        mFile = file;
        mSettings = SceneViewerSettings::Load();

        // A model has no environment of its own; the atmosphere stands in.
        if ( !IsMikotoSceneFile( file ) && mSettings.mEnvironment == ViewerEnvironment::eScene ) {
            mSettings.mEnvironment = ViewerEnvironment::eAtmosphere;
        }

        mImagePath = mSettings.mEnvironmentImage.GetC_Str();
        mVisible = true;
        mPopupOpened = false;
    }

    auto SceneViewerDialog::IsOpen() const -> bool {
        return mVisible;
    }

    auto SceneViewerDialog::GetFile() const -> const filesystem::Path & {
        return mFile;
    }

    auto SceneViewerDialog::GetSettings() const -> const SceneViewerSettings & {
        return mSettings;
    }

    // A combo over localized option labels; returns whether the choice changed.
    template<typename Enum, core::usize Count>
    static auto OptionCombo( core::cstr id, Enum &value, const core::cstr ( &keys )[Count], Enum first = static_cast<Enum>( 0 ),
        const std::function<bool( std::type_identity_t<Enum> )> &disabled = {} ) -> bool {
        bool changed{};
        const auto current{ static_cast<core::usize>( value ) };

        if ( ImGui::BeginCombo( id, MKT_LOC( keys[current] ).c_str() ) ) {
            for ( core::usize index{ static_cast<core::usize>( first ) }; index < Count; ++index ) {
                const auto option{ static_cast<Enum>( index ) };
                ImGui::BeginDisabled( disabled && disabled( option ) );

                if ( ImGui::Selectable( MKT_LOC( keys[index] ).c_str(), index == current ) ) {
                    value = option;
                    changed = true;
                }

                ImGui::EndDisabled();
            }

            ImGui::EndCombo();
        }

        return changed;
    }

    auto SceneViewerDialog::DrawEnvironment() -> void {
        static constexpr core::cstr kEnvironments[]{ "scene_viewer_scene_environment", "scene_viewer_atmosphere", "scene_viewer_hdr_image", "scene_viewer_plain_color" };

        SetupPropertyRow( "scene_viewer_environment" );
        const auto first{ IsMikotoSceneFile( mFile ) ? ViewerEnvironment::eScene : ViewerEnvironment::eAtmosphere };
        ( void )OptionCombo( "##ViewerEnvironment", mSettings.mEnvironment, kEnvironments, first );

        if ( mSettings.mEnvironment == ViewerEnvironment::eImage ) {
            SetupPropertyRow( "scene_viewer_image" );
            const float browseSize{ ImGui::GetFrameHeight() };
            ImGui::SetNextItemWidth( glm::max( 1.0f, ImGui::GetContentRegionAvail().x - browseSize - ImGui::GetStyle().ItemSpacing.x ) );
            ImGui::InputText( "##ViewerImage", mImagePath.data(), mImagePath.capacity() + 1, ImGuiInputTextFlags_CallbackResize,
                []( ImGuiInputTextCallbackData *data ) -> int {
                    auto &value{ *static_cast<eastl::string *>( data->UserData ) };
                    value.resize( core::as<core::usize>( data->BufTextLen ) );
                    data->Buf = value.data();
                    return 0;
                },
                &mImagePath );
            ImGui::SameLine();

            if ( ImGui::Button( ICON_MD_FOLDER_OPEN "##BrowseViewerImage", { browseSize, browseSize } ) ) {
                const auto image{ filesystem::OpenFileDialog( { { MKT_LOC( "scene_viewer_hdr_image" ).c_str(), kImageFilter } } ) };

                if ( !image.IsEmpty() ) {
                    mImagePath = image.GetPath();
                }
            }
        }
        else if ( mSettings.mEnvironment == ViewerEnvironment::eColor ) {
            SetupPropertyRow( "scene_viewer_color" );
            ImGui::ColorEdit3( "##ViewerColor", &mSettings.mBackgroundColor.x );
        }
    }

    auto SceneViewerDialog::Draw( renderer::rhi::IGpuDevice *device ) -> SceneViewerAction {
        static constexpr core::cstr kRenderers[]{ "scene_viewer_raster", "scene_viewer_path_tracer" };
        static constexpr core::cstr kLighting[]{ "scene_viewer_file_lights", "scene_viewer_sun", "scene_viewer_file_lights_and_sun" };
        static constexpr core::cstr kCameras[]{ "scene_viewer_file_camera", "scene_viewer_framed_camera" };

        if ( !mVisible ) {
            return SceneViewerAction::eNone;
        }

        const auto title{ imgui::widget::LocalizedLabel( "scene_viewer_open", "SceneViewer" ) };

        if ( !mPopupOpened ) {
            ImGui::OpenPopup( title.c_str() );
            mPopupOpened = true;
        }

        const auto *viewport{ ImGui::GetMainViewport() };
        ImGui::SetNextWindowViewport( viewport->ID );
        ImGui::SetNextWindowPos( viewport->GetWorkCenter(), ImGuiCond_Appearing, { .5f, .5f } );
        ImGui::SetNextWindowSize( { glm::min( ImGui::GetFontSize() * 34.0f, viewport->WorkSize.x - 32.0f ), 0.0f }, ImGuiCond_Appearing );

        auto action{ SceneViewerAction::eNone };
        bool open{ true };

        if ( !ImGui::BeginPopupModal( title.c_str(), &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize ) ) {
            mVisible = false;
            return SceneViewerAction::eCancel;
        }

        ImGui::TextDisabled( "%s", MKT_LOC( "scene_viewer_file" ).c_str() );
        ImGui::TextWrapped( "%s", mFile.GetC_Str() );
        ImGui::Spacing();

        constexpr auto tableFlags{ ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings };

        if ( ImGui::BeginTable( "##SceneViewerSettings", 2, tableFlags ) ) {
            ImGui::TableSetupColumn( "Label", ImGuiTableColumnFlags_WidthStretch, .4f );
            ImGui::TableSetupColumn( "Value", ImGuiTableColumnFlags_WidthStretch, .6f );

            SetupPropertyRow( "scene_viewer_renderer" );
            const bool rayTracing{ scripting::GameSettings::IsRayTracingSupported() };
            ( void )OptionCombo<ViewerRenderer>( "##ViewerRenderer", mSettings.mRenderer, kRenderers, ViewerRenderer::eRaster,
                [rayTracing]( ViewerRenderer option ) { return option == ViewerRenderer::ePathTracer && !rayTracing; } );

            renderer::SceneRenderSettings rendering{};
            rendering.mResolution = mSettings.mResolution;
            rendering.mMultisampling = mSettings.mMultisampling;
            DrawRendererSetupRows( device, rendering );
            mSettings.mResolution = rendering.mResolution;
            mSettings.mMultisampling = rendering.mMultisampling;

            SetupPropertyRow( "preferences_compress_textures" );
            imgui::CheckBox( "##ViewerCompressTextures", mSettings.mCompressTextures );

            DrawEnvironment();

            SetupPropertyRow( "scene_viewer_lighting" );
            ( void )OptionCombo( "##ViewerLighting", mSettings.mLighting, kLighting );

            SetupPropertyRow( "scene_viewer_camera" );
            ( void )OptionCombo( "##ViewerCamera", mSettings.mCamera, kCameras );

            ImGui::EndTable();
        }

        ImGui::Spacing();
        ImGui::TextWrapped( "%s", MKT_LOC( "scene_viewer_temporary" ).c_str() );

        const bool needsImage{ mSettings.mEnvironment == ViewerEnvironment::eImage && mImagePath.empty() };

        if ( needsImage ) {
            ImGui::TextDisabled( "%s", MKT_LOC( "scene_viewer_no_image" ).c_str() );
        }

        ImGui::Separator();

        const float buttonHeight{ glm::max( ImGui::GetFrameHeight(), ImGui::GetFontSize() * 2.1f ) };
        const float buttonWidth{ ( ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x ) * 0.5f };

        if ( ImGui::Button( MKT_LOC( "editor_layer_cancel" ).c_str(), { buttonWidth, buttonHeight } ) || ImGui::IsKeyPressed( ImGuiKey_Escape ) || !open ) {
            action = SceneViewerAction::eCancel;
        }

        ImGui::SameLine();
        ImGui::BeginDisabled( needsImage );

        if ( imgui::widget::AccentButton( MKT_LOC( "scene_viewer_open_button" ).c_str(), { buttonWidth, buttonHeight } ) ) {
            mSettings.mEnvironmentImage = filesystem::Path{ mImagePath.c_str() };
            mSettings.Save();
            action = SceneViewerAction::eOpen;
        }

        ImGui::EndDisabled();

        if ( action != SceneViewerAction::eNone ) {
            mVisible = false;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
        return action;
    }
}// namespace mikoto::editor
