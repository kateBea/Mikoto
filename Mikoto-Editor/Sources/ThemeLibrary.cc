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

#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <toml++/toml.hpp>

#include <Core/Exception.hh>
#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Logger.hh>

#include <Application/ThemeLibrary.hh>

namespace mikoto::editor {

    static constexpr core::i32 kThemeVersion{ 1 };
    static constexpr std::string_view kThemeExtension{ ".mkttheme" };
    static constexpr core::cstr kBuiltInDirectory{ "Resources/Themes" };
    static constexpr core::cstr kUnnamedTheme{ "Theme" };

    // =================================================
    // Files
    // =================================================

    // #RRGGBB, or #RRGGBBAA when it is not opaque.
    static auto WriteColor( const ImVec4 &color ) -> std::string {
        const auto packed{ ImGui::ColorConvertFloat4ToU32( color ) };
        const auto channel = [&]( const int shift ) { return packed >> shift & 0xffu; };
        auto text{ fmt::format( "#{:02X}{:02X}{:02X}", channel( IM_COL32_R_SHIFT ), channel( IM_COL32_G_SHIFT ), channel( IM_COL32_B_SHIFT ) ) };

        if ( const auto alpha{ channel( IM_COL32_A_SHIFT ) }; alpha != 0xffu ) {
            text += fmt::format( "{:02X}", alpha );
        }

        return text;
    }

    static auto ReadColor( const toml::node_view<const toml::node> &node, ImVec4 &color ) -> void {
        const auto text{ node.value_or( std::string_view{} ) };

        if ( ( text.size() != 7 && text.size() != 9 ) || text.front() != '#' ) {
            return;
        }

        core::u32 packed{};
        const auto [end, error]{ std::from_chars( text.data() + 1, text.data() + text.size(), packed, 16 ) };

        if ( error != std::errc{} || end != text.data() + text.size() ) {
            return;
        }

        // Opaque unless the file says otherwise.
        if ( text.size() == 7 ) {
            packed = packed << 8 | 0xffu;
        }

        color = ImGui::ColorConvertU32ToFloat4( IM_COL32( packed >> 24 & 0xffu, packed >> 16 & 0xffu, packed >> 8 & 0xffu, packed & 0xffu ) );
    }

    static auto WriteTheme( const imgui::Theme &theme, const std::filesystem::path &path ) -> void {
        toml::table colors{};
        toml::table sizes{};
        toml::table editor{};

        for ( int color{}; color < ImGuiCol_COUNT; ++color ) {
            colors.insert( ImGui::GetStyleColorName( color ), WriteColor( theme.mStyle.Colors[color] ) );
        }

        for ( const auto &size: imgui::GetThemeSizes() ) {
            if ( size.mPair ) {
                const auto &pair{ theme.mStyle.*size.mPair };
                sizes.insert( size.mName, toml::array{ pair.x, pair.y } );
            }
            else {
                sizes.insert( size.mName, theme.mStyle.*size.mValue );
            }
        }

        for ( core::usize index{}; index < imgui::kThemeColorCount; ++index ) {
            editor.insert( imgui::GetThemeColorName( static_cast<imgui::ThemeColor>( index ) ), WriteColor( theme.mColors[index] ) );
        }

        std::filesystem::create_directories( path.parent_path() );
        std::ofstream file{ path, std::ios::binary };
        file << toml::table{
            { "version", kThemeVersion },
            { "name", theme.mName.c_str() },
            { "colors", std::move( colors ) },
            { "sizes", std::move( sizes ) },
            { "editor", std::move( editor ) },
        } << '\n';

        if ( !file ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "The theme could not be written to {}.", path.generic_string() ) );
        }
    }

    // What the file leaves out stays as in the default theme.
    static auto ReadTheme( const std::filesystem::path &path ) -> imgui::Theme {
        const auto result{ toml::parse_file( path.string() ) };

        if ( result.failed() || !result.table()["name"].is_string() ) {
            MKT_THROW_RUNTIME_ERROR( string::Format( "{} is not a theme.", path.generic_string() ) );
        }

        const toml::node_view<const toml::node> table{ result.table() };
        auto theme{ imgui::MakeDefaultTheme() };
        theme.mName = table["name"].value_or( std::string{ kUnnamedTheme } ).c_str();

        for ( int color{}; color < ImGuiCol_COUNT; ++color ) {
            ReadColor( table["colors"][ImGui::GetStyleColorName( color )], theme.mStyle.Colors[color] );
        }

        for ( const auto &size: imgui::GetThemeSizes() ) {
            const auto node{ table["sizes"][size.mName] };

            if ( size.mPair ) {
                auto &pair{ theme.mStyle.*size.mPair };
                pair.x = eastl::clamp( node[0].value_or( pair.x ), 0.0f, size.mMaximum );
                pair.y = eastl::clamp( node[1].value_or( pair.y ), 0.0f, size.mMaximum );
            }
            else {
                auto &value{ theme.mStyle.*size.mValue };
                value = eastl::clamp( node.value_or( value ), 0.0f, size.mMaximum );
            }
        }

        for ( core::usize index{}; index < imgui::kThemeColorCount; ++index ) {
            ReadColor( table["editor"][imgui::GetThemeColorName( static_cast<imgui::ThemeColor>( index ) )], theme.mColors[index] );
        }

        return theme;
    }

    // =================================================
    // The library
    // =================================================

    ThemeLibrary::ThemeLibrary( const filesystem::Path &userDirectory )
        : mUserDirectory{ userDirectory } {
        MKT_BEGIN_PROFILER();

        LoadFolder( filesystem::Path{ kBuiltInDirectory }, true );

        // The default theme is in the code too, so the editor looks right without its files.
        const auto standard{ imgui::MakeDefaultTheme() };

        if ( const auto found{ Find( standard.mName ) } ) {
            eastl::rotate( mEntries.begin(), mEntries.begin() + *found, mEntries.begin() + *found + 1 );
        }
        else {
            mEntries.insert( mEntries.begin(), Entry{ .mTheme = standard, .mSaved = standard, .mBuiltIn = true } );
        }

        LoadFolder( mUserDirectory, false );
    }

    auto ThemeLibrary::LoadFolder( const filesystem::Path &directory, const bool builtIn ) -> void {
        std::error_code error{};
        eastl::vector<std::filesystem::path> files{};

        for ( const auto &file: std::filesystem::directory_iterator{ directory.GetPathTyped<std::filesystem::path>(), error } ) {
            if ( file.path().extension() == kThemeExtension ) {
                files.push_back( file.path() );
            }
        }

        eastl::sort( files.begin(), files.end() );

        for ( const auto &file: files ) {
            try {
                auto theme{ ReadTheme( file ) };
                theme.mName = MakeFreeName( theme.mName );
                mEntries.push_back( { .mTheme = theme, .mSaved = theme, .mFile = filesystem::Path{ file }, .mBuiltIn = builtIn } );
            } catch ( const std::exception &failure ) {
                MKT_CORE_LOGGER_WARN( "Themes: {}", failure.what() );
            }
        }
    }

    auto ThemeLibrary::MakeFreeName( const eastl::string_view name ) const -> eastl::string {
        const eastl::string base{ name.empty() ? eastl::string_view{ kUnnamedTheme } : name };
        auto free{ base };

        for ( core::u32 number{ 2 }; Find( free ); ++number ) {
            free = string::Format( "{} {}", base, number );
        }

        return free;
    }

    auto ThemeLibrary::Save( const core::usize index ) -> void {
        auto &entry{ mEntries[index] };

        if ( entry.mBuiltIn ) {
            return;
        }

        // A file name keeps the letters, digits, spaces and dashes of the theme's name.
        std::string stem{ entry.mTheme.mName.c_str() };
        eastl::replace_if( stem.begin(), stem.end(), []( const char character ) {
            return std::string_view{ "<>:\"/\\|?*." }.contains( character ) || static_cast<unsigned char>( character ) < ' ';
        }, '_' );

        const auto file{ mUserDirectory.GetPathTyped<std::filesystem::path>() / std::filesystem::u8path( stem + std::string{ kThemeExtension } ) };
        WriteTheme( entry.mTheme, file );

        // Renamed: the old file would come back as another theme.
        if ( const auto previous{ entry.mFile.GetPathTyped<std::filesystem::path>() }; !entry.mFile.IsEmpty() && previous != file ) {
            std::error_code error{};
            std::filesystem::remove( previous, error );
        }

        entry.mFile = filesystem::Path{ file };
        entry.mSaved = entry.mTheme;
        entry.mUnsaved = false;
    }

    auto ThemeLibrary::Remove( const core::usize index ) -> void {
        if ( mEntries[index].mBuiltIn ) {
            return;
        }

        if ( !mEntries[index].mFile.IsEmpty() ) {
            std::error_code error{};
            std::filesystem::remove( mEntries[index].mFile.GetPathTyped<std::filesystem::path>(), error );
        }

        mEntries.erase( mEntries.begin() + index );
    }

    auto ThemeLibrary::Edit( const core::usize index, const imgui::Theme &theme ) -> void {
        auto &entry{ mEntries[index] };

        if ( entry.mBuiltIn ) {
            return;
        }

        const auto name{ entry.mTheme.mName };
        entry.mTheme = theme;
        entry.mTheme.mName = name;
        entry.mUnsaved = true;
    }

    auto ThemeLibrary::Rename( const core::usize index, const eastl::string_view name ) -> bool {
        if ( mEntries[index].mBuiltIn || name.empty() || Find( name ) ) {
            return false;
        }

        mEntries[index].mTheme.mName = name;
        mEntries[index].mUnsaved = true;
        return true;
    }

    auto ThemeLibrary::Revert( const core::usize index ) -> void {
        auto &entry{ mEntries[index] };
        Edit( index, entry.mSaved );

        // A new name or a copy with no file yet still waits for a save.
        entry.mUnsaved = entry.mFile.IsEmpty() || entry.mTheme.mName != entry.mSaved.mName;
    }

    auto ThemeLibrary::Export( const core::usize index, const filesystem::Path &file ) const -> void {
        WriteTheme( mEntries[index].mTheme, file.GetPathTyped<std::filesystem::path>() );
    }

    auto ThemeLibrary::Import( const filesystem::Path &file ) -> core::usize {
        auto theme{ ReadTheme( file.GetPathTyped<std::filesystem::path>() ) };
        theme.mName = MakeFreeName( theme.mName );
        mEntries.push_back( { .mTheme = theme, .mSaved = theme, .mUnsaved = true } );
        Save( mEntries.size() - 1 );
        return mEntries.size() - 1;
    }

    auto ThemeLibrary::Duplicate( const core::usize index ) -> core::usize {
        auto theme{ mEntries[index].mTheme };
        theme.mName = MakeFreeName( theme.mName );
        mEntries.push_back( { .mTheme = theme, .mSaved = theme, .mUnsaved = true } );
        return mEntries.size() - 1;
    }

    auto ThemeLibrary::GetEntries() const -> const eastl::vector<Entry> & {
        return mEntries;
    }

    auto ThemeLibrary::Find( const eastl::string_view name ) const -> eastl::optional<core::usize> {
        const auto found{ eastl::find_if( mEntries.begin(), mEntries.end(), [&]( const Entry &entry ) { return entry.mTheme.mName == name; } ) };
        return found == mEntries.end() ? eastl::nullopt : eastl::make_optional( static_cast<core::usize>( found - mEntries.begin() ) );
    }

    auto ThemeLibrary::Resolve( const eastl::string_view name ) const -> const imgui::Theme & {
        return mEntries[Find( name ).value_or( 0 )].mTheme;
    }

}// namespace mikoto::editor
