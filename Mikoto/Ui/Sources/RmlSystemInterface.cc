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

#include <cstdio>
#include <filesystem>

#include <SDL3/SDL.h>

#include <Core/Profiler.hh>

#include <Logging/Logger.hh>

#include <Platform/Utility.hh>

#include <Text/LocalizationService.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

#include <Ui/RmlInterfaces.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    auto RmlSystemInterface::GetElapsedTime() -> double {
        return std::chrono::duration<f64>( std::chrono::steady_clock::now() - mStart ).count();
    }

    auto RmlSystemInterface::TranslateString( Rml::String &translated, const Rml::String &input ) -> int {
        translated = input;

        if ( input.empty() || !text::LocalizationService::HasInstance() ) {
            return 0;
        }

        // Translate gives the key back when it has none: only a different string is a translation.
        const eastl::string key{ input.c_str() };
        const auto &translation{ MKT_LOC( key ) };

        if ( translation == key ) {
            return 0;
        }

        translated = Rml::String{ translation.c_str() };
        return 1;
    }

    // A broken document can say the same thing in every frame.
    static constexpr usize kMostMessages{ 64 };

    auto RmlSystemInterface::Record( eastl::vector<eastl::string> *messages ) -> void {
        mMessages = messages;
    }

    auto RmlSystemInterface::LogMessage( const Rml::Log::Type type, const Rml::String &message ) -> bool {
        const bool isProblem{ type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT || type == Rml::Log::LT_WARNING };

        if ( isProblem && mMessages && mMessages->size() < kMostMessages ) {
            eastl::string text{ message.data(), message.size() };

            if ( eastl::find( mMessages->begin(), mMessages->end(), text ) == mMessages->end() ) {
                mMessages->push_back( eastl::move( text ) );
            }
        }

        switch ( type ) {
            case Rml::Log::LT_ERROR:
            case Rml::Log::LT_ASSERT:
                MKT_CORE_LOGGER_ERROR( "RmlUi: {}", message.c_str() );
                break;

            case Rml::Log::LT_WARNING:
                MKT_CORE_LOGGER_WARN( "RmlUi: {}", message.c_str() );
                break;

            default:
                MKT_CORE_LOGGER_INFO( "RmlUi: {}", message.c_str() );
                break;
        }

        return true;
    }

    auto RmlSystemInterface::ActivateKeyboard( Rml::Vector2f, float ) -> void {
        platform::ShowScreenKeyboard( true );
    }

    auto RmlSystemInterface::DeactivateKeyboard() -> void {
        platform::ShowScreenKeyboard( false );
    }

    auto RmlSystemInterface::SetClipboardText( const Rml::String &text ) -> void {
        SDL_SetClipboardText( text.c_str() );
    }

    auto RmlSystemInterface::GetClipboardText( Rml::String &text ) -> void {
        auto *contents{ SDL_GetClipboardText() };
        text = contents ? Rml::String{ contents } : Rml::String{};
        SDL_free( contents );
    }

    auto RmlFileInterface::Resolve( const Rml::String &path ) -> Rml::String {
        const std::filesystem::path engine{ path };

        if ( engine.is_absolute() || std::filesystem::exists( engine ) ) {
            return path;
        }

        const auto project{ scripting::ProjectScripts::Resolve( eastl::string_view{ path.data(), path.size() } ) };
        const auto resolved{ project.GetPath() };
        return Rml::String{ resolved.data(), resolved.size() };
    }

    auto RmlFileInterface::Open( const Rml::String &path ) -> Rml::FileHandle {
        MKT_BEGIN_PROFILER();
        const auto resolved{ Resolve( path ) };
        return reinterpret_cast<Rml::FileHandle>( std::fopen( resolved.c_str(), "rb" ) );
    }

    auto RmlFileInterface::Close( const Rml::FileHandle file ) -> void {
        std::fclose( reinterpret_cast<std::FILE *>( file ) );
    }

    auto RmlFileInterface::Read( void *buffer, const size_t size, const Rml::FileHandle file ) -> size_t {
        return std::fread( buffer, 1, size, reinterpret_cast<std::FILE *>( file ) );
    }

    auto RmlFileInterface::Seek( const Rml::FileHandle file, const long offset, const int origin ) -> bool {
        return std::fseek( reinterpret_cast<std::FILE *>( file ), offset, origin ) == 0;
    }

    auto RmlFileInterface::Tell( const Rml::FileHandle file ) -> size_t {
        return static_cast<size_t>( std::ftell( reinterpret_cast<std::FILE *>( file ) ) );
    }

    auto RmlFileInterface::Length( const Rml::FileHandle file ) -> size_t {
        auto *stream{ reinterpret_cast<std::FILE *>( file ) };
        const auto current{ std::ftell( stream ) };

        std::fseek( stream, 0, SEEK_END );
        const auto length{ std::ftell( stream ) };
        std::fseek( stream, current, SEEK_SET );

        return static_cast<size_t>( length );
    }

}// namespace mikoto::ui
