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

#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <Assets/ImageProcessing.hh>
#include <Assets/TextureUploader.hh>

#include <Core/Profiler.hh>

#include <Filesystem/FileSystem.hh>

#include <Logging/Logger.hh>

#include <Renderer/Core/RenderSystem.hh>
#include <Renderer/Core/SceneRenderer.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameSaves.hh>
#include <Scripting/Game/GameSettings.hh>

namespace mikoto::scripting {

    static constexpr const char *kGameFolder{ "Saves" };
    static constexpr const char *kEditorFolder{ "Saves ( Editor Play )" };
    static constexpr const char *kSaveExtension{ ".json" };
    static constexpr const char *kPictureExtension{ ".png" };

    static constexpr core::usize kLongestSlot{ 64 };
    static constexpr core::u32 kPictureHeight{ 270 };

    // A renderer that can't take pictures is not asked forever.
    static constexpr core::u32 kPictureAttempts{ 30 };

    /** The picture that is still to be taken. */
    struct PictureRequest {
        eastl::string mSlot{};
        core::u32 mAttempts{};
    };

    static auto GetPictureRequest() -> PictureRequest & {
        static PictureRequest request{};
        return request;
    }

    static auto GetFolder() -> std::filesystem::path {
        const auto folder{ GameSettings::GetUserFolder() };
        return folder.IsEmpty() ? std::filesystem::path{} : folder.GetPathTyped<std::filesystem::path>() / ( ProjectScripts::IsEditor() ? kEditorFolder : kGameFolder );
    }

    // Empty for a slot that can't be a file.
    static auto GetFile( const eastl::string_view slot, const char *extension ) -> std::filesystem::path {
        const auto folder{ GetFolder() };
        return folder.empty() || !GameSaves::IsValidSlot( slot ) ? std::filesystem::path{} : folder / ( std::string{ slot.data(), slot.size() } + extension );
    }

    static auto IsFile( const std::filesystem::path &file ) -> bool {
        std::error_code error{};
        return !file.empty() && std::filesystem::is_regular_file( file, error );
    }

    auto GameSaves::IsValidSlot( const eastl::string_view slot ) -> bool {
        const auto isPlain{ []( const char character ) {
            return ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' ) || ( character >= '0' && character <= '9' ) || character == '_' || character == '-';
        } };

        // Windows drops spaces and dots at a name's end, and a dot at the start hides a file on Linux.
        return !slot.empty() && slot.size() <= kLongestSlot && isPlain( slot.front() ) && isPlain( slot.back() ) &&
               eastl::all_of( slot.begin(), slot.end(), [&]( const char character ) { return isPlain( character ) || character == ' ' || character == '.'; } );
    }

    auto GameSaves::Write( const eastl::string_view slot, const eastl::string_view text ) -> bool {
        MKT_BEGIN_PROFILER();
        const auto file{ GetFile( slot, kSaveExtension ) };
        return !file.empty() && filesystem::ReplaceFileContents( filesystem::Path{ file }, text.data(), text.size() );
    }

    auto GameSaves::Read( const eastl::string_view slot ) -> eastl::optional<eastl::string> {
        MKT_BEGIN_PROFILER();
        const auto file{ GetFile( slot, kSaveExtension ) };
        std::error_code error{};
        const auto size{ file.empty() ? 0 : std::filesystem::file_size( file, error ) };
        std::ifstream stream{ file, std::ios::binary };

        if ( file.empty() || error || !stream ) {
            return eastl::nullopt;
        }

        eastl::string text( core::as<core::usize>( size ), '\0' );
        stream.read( text.data(), static_cast<std::streamsize>( text.size() ) );
        text.resize( core::as<core::usize>( stream.gcount() ) );
        return text;
    }

    auto GameSaves::Delete( const eastl::string_view slot ) -> bool {
        const auto file{ GetFile( slot, kSaveExtension ) };

        if ( file.empty() ) {
            return false;
        }

        std::error_code error{};
        std::filesystem::remove( GetFile( slot, kPictureExtension ), error );
        return std::filesystem::remove( file, error );
    }

    auto GameSaves::Exists( const eastl::string_view slot ) -> bool {
        return IsFile( GetFile( slot, kSaveExtension ) );
    }

    auto GameSaves::GetSlots() -> eastl::vector<eastl::string> {
        MKT_BEGIN_PROFILER();
        struct Save {
            std::filesystem::file_time_type mWritten{};
            eastl::string mSlot{};
        };

        eastl::vector<Save> saves{};
        std::error_code error{};

        for ( std::filesystem::directory_iterator entry{ GetFolder(), error }, end{}; !error && entry != end; entry.increment( error ) ) {
            // A name this class didn't give, such as one with other letters, can't be opened by it either.
            const auto name{ entry->path().stem().u8string() };
            const eastl::string slot{ reinterpret_cast<const char *>( name.data() ), name.size() };
            std::error_code ignored{};

            if ( entry->path().extension() == kSaveExtension && IsValidSlot( slot ) ) {
                saves.push_back( { .mWritten = entry->last_write_time( ignored ), .mSlot = slot } );
            }
        }

        eastl::sort( saves.begin(), saves.end(), []( const Save &left, const Save &right ) {
            return left.mWritten != right.mWritten ? left.mWritten > right.mWritten : left.mSlot < right.mSlot;
        } );

        eastl::vector<eastl::string> slots{};
        slots.reserve( saves.size() );

        for ( auto &save: saves ) {
            slots.push_back( eastl::move( save.mSlot ) );
        }

        return slots;
    }

    auto GameSaves::GetTime( const eastl::string_view slot ) -> core::f64 {
        const auto file{ GetFile( slot, kSaveExtension ) };
        std::error_code error{};
        const auto written{ file.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time( file, error ) };

        if ( file.empty() || error ) {
            return 0.0;
        }

        // Files have a clock of their own; the age is the same in both.
        const auto age{ std::filesystem::file_time_type::clock::now() - written };
        const auto time{ std::chrono::system_clock::now().time_since_epoch() - std::chrono::duration_cast<std::chrono::system_clock::duration>( age ) };
        return static_cast<core::f64>( std::chrono::round<std::chrono::seconds>( time ).count() );
    }

    auto GameSaves::TakePicture( const eastl::string_view slot ) -> void {
        GetPictureRequest() = { .mSlot = eastl::string{ slot }, .mAttempts = kPictureAttempts };
    }

    auto GameSaves::CapturePicture( renderer::ISceneRenderer &renderer ) -> void {
        auto &request{ GetPictureRequest() };

        if ( request.mAttempts == 0 ) {
            return;
        }

        --request.mAttempts;
        const auto file{ GetFile( request.mSlot, kPictureExtension ) };
        auto *capture{ renderer.GetCapture() };

        // A game's renderer gets the pass with its first picture, and keeps it instead of building its graph anew each time.
        if ( !capture ) {
            renderer.SetFlags( renderer.GetFlags() | renderer::SceneRendererFlagsBits::EnableCaptures );
            return;
        }

        std::error_code error{};
        std::filesystem::create_directories( file.parent_path(), error );

        if ( file.empty() || capture->RequestCapture( { .mFile = filesystem::Path{ file }, .mMaxHeight = kPictureHeight } ) ) {
            request = {};
        }
    }

    auto GameSaves::GetPicture( const eastl::string_view slot ) -> filesystem::Path {
        const auto file{ GetFile( slot, kPictureExtension ) };
        return IsFile( file ) ? filesystem::Path{ file } : filesystem::Path{};
    }

    auto GameSaves::IsPicture( const filesystem::Path &file ) -> bool {
        const auto folder{ GetFolder() };
        return !folder.empty() && file.GetPathTyped<std::filesystem::path>().parent_path().lexically_normal() == folder.lexically_normal();
    }

    auto GameSaves::LoadPicture( const filesystem::Path &file ) -> renderer::rhi::TextureHandle {
        MKT_BEGIN_PROFILER();
        const auto device{ renderer::RenderSystem::Get()->GetGpuDevice() };

        try {
            const auto image{ asset::ProcessImage2D( file ) };
            auto texture{ device->CreateTexture( asset::DescribeTexture( *image )
                .SetName( "Saved game picture" )
                .SetUsage( renderer::rhi::TextureUsageFlagsBits::ShaderResource | renderer::rhi::TextureUsageFlagsBits::CopyDest ) ) };

            asset::TextureUploader uploads{ *device };
            uploads.Write( texture, *image );
            uploads.Submit();
            return texture;
        } catch ( const std::exception &exception ) {
            MKT_CORE_LOGGER_WARN( "The picture '{}' can't be read: {}", file.GetC_Str(), exception.what() );
            return {};
        }
    }

}// namespace mikoto::scripting
