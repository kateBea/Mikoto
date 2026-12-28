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
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <system_error>

#include <Core/Core.hh>
#include <Core/String.hh>
#include <Core/Types.hh>

#include <Filesystem/CacheDirectories.hh>

namespace mikoto::filesystem {

    namespace fs = std::filesystem;

    static constexpr eastl::string_view kApplicationFolder{ "Mikoto" };
    static constexpr eastl::string_view kUserCacheFolder{ "Cache" };

    // Work files while no project is open.
    static constexpr eastl::string_view kNoProjectFolder{ "No project" };

    static constexpr eastl::string_view kProjectPrefix{ "project:/" };
    static constexpr eastl::string_view kCachePrefix{ "cache:/" };
    static constexpr eastl::string_view kUserPrefix{ "user:/" };
    static constexpr eastl::string_view kApplicationPrefix{ "app:/" };

    // Folders of the application whose projects ship with it: a build's demos and a packaged game.
    static constexpr eastl::string_view kBundledFolders[]{ "Resources", "Game" };

    // Keeps cached paths well below Windows' 260 characters.
    static constexpr core::usize kMaxNameBytes{ 48 };

    // A file used again within this time keeps its date, so reading a cache writes almost nothing.
    static constexpr std::chrono::hours kTouchInterval{ 24 };

    // 64-bit FNV-1a: hash = ( hash xor byte ) * prime, from the offset basis. Stable across runs
    // and compilers, unlike std::hash. http://www.isthe.com/chongo/tech/comp/fnv/index.html
    static constexpr core::u64 kFnvOffsetBasis{ 14695981039346656037ull };
    static constexpr core::u64 kFnvPrime{ 1099511628211ull };

    struct ProjectState {
        std::mutex mMutex{};
        CacheRoots mRoots{};
        fs::path mBundledFolder{};
    };

    static auto GetState() -> ProjectState & {
        static ProjectState state{};
        return state;
    }

    static auto Native( const Path &path ) -> fs::path {
        return path.GetPathTyped<fs::path>();
    }

    static auto FromText( eastl::string_view text ) -> fs::path {
        return fs::path{ std::u8string{ reinterpret_cast<const char8_t *>( text.data() ), text.size() } };
    }

    // UTF-8 with forward slashes and no slash at the end.
    static auto ToText( const fs::path &path ) -> eastl::string {
        const auto text{ path.lexically_normal().generic_u8string() };
        eastl::string result{ reinterpret_cast<const char *>( text.data() ), text.size() };

        while ( result.size() > 1 && result.back() == '/' ) {
            result.pop_back();
        }

        return result;
    }

    static auto FoldCase( char character ) -> char {
        return character >= 'A' && character <= 'Z' ? static_cast<char>( character - 'A' + 'a' ) : character;
    }

    static auto IsSameText( eastl::string_view left, eastl::string_view right ) -> bool {
        return left.size() == right.size() && std::equal( left.begin(), left.end(), right.begin(), []( char a, char b ) {
            return FoldCase( a ) == FoldCase( b );
        } );
    }

    // The part of path below folder, or empty when it is not inside.
    static auto GetInside( const eastl::string &path, const eastl::string &folder ) -> eastl::string_view {
        const eastl::string_view text{ path };

        if ( folder.empty() || text.size() <= folder.size() + 1 || text[folder.size()] != '/' ||
             !IsSameText( text.substr( 0, folder.size() ), folder ) ) {
            return {};
        }

        return text.substr( folder.size() + 1 );
    }

    static auto GetAbsoluteText( const Path &path ) -> eastl::string {
        if ( path.IsEmpty() ) {
            return {};
        }

        std::error_code error{};
        return ToText( fs::absolute( Native( path ), error ) );
    }

    static auto GetApplicationFolder() -> fs::path {
        std::error_code error{};
        return fs::current_path( error );
    }

    static auto IsInsideOrSame( const eastl::string &path, const fs::path &folder ) -> bool {
        const auto text{ ToText( folder ) };
        return IsSameText( path, text ) || !GetInside( path, text ).empty();
    }

    static auto IsBundled( const fs::path &project ) -> bool {
        const auto text{ ToText( project ) };
        const bool isApplications{ std::ranges::any_of( kBundledFolders, [&]( eastl::string_view folder ) {
            return IsInsideOrSame( text, GetApplicationFolder() / FromText( folder ) );
        } ) };

        if ( isApplications ) {
            return true;
        }

        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        return !state.mBundledFolder.empty() && IsInsideOrSame( text, state.mBundledFolder );
    }

    // A folder the operating system names in an environment variable; empty when it is not set.
    static auto GetEnvironmentFolder( const char *name ) -> fs::path {
#if defined( _WIN32 )
        // Wide, so a user name outside the ANSI code page survives.
        const auto *value{ _wgetenv( fs::path{ name }.c_str() ) };
#else
        const auto *value{ std::getenv( name ) };
#endif
        return value && *value ? fs::path{ value } : fs::path{};
    }

    auto CacheDirectories::SetProject( const Path &project, const Path &cache ) -> void {
        const auto root{ Native( project.ToAbsolute() ).lexically_normal() };
        const auto cached{ Native( cache.ToAbsolute() ).lexically_normal() };
        const auto work{ IsBundled( root ) ? cached : root };
        std::error_code error{};

        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        state.mRoots = {
            .mProject = Path{ root },
            .mCache = Path{ cached },
            .mWork = Path{ work / FromText( kWorkFolder ) },
            .mIsSealed = fs::is_regular_file( cached / FromText( kSealFile ), error ),
        };
    }

    auto CacheDirectories::ClearProject() -> void {
        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        state.mRoots = {};
    }

    auto CacheDirectories::SetBundledFolder( const Path &folder ) -> void {
        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        state.mBundledFolder = Native( folder.ToAbsolute() ).lexically_normal();
    }

    auto CacheDirectories::Touch( const Path &path ) -> void {
        const auto file{ Native( path ) };
        const auto now{ fs::file_time_type::clock::now() };
        std::error_code error{};
        const auto used{ fs::last_write_time( file, error ) };

        if ( !error && now - used > kTouchInterval ) {
            fs::last_write_time( file, now, error );
        }
    }

    auto CacheDirectories::GetRoots() -> CacheRoots {
        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        return state.mRoots;
    }

    auto CacheDirectories::GetWorkDirectory() -> Path {
        auto roots{ GetRoots() };
        return roots.mWork.IsEmpty() ? GetUserDirectory( kNoProjectFolder ) : roots.mWork;
    }

    auto CacheDirectories::GetUserRoot() -> Path {
#if defined( _WIN32 )
        if ( const auto local{ GetEnvironmentFolder( "LOCALAPPDATA" ) }; !local.empty() ) {
            return Path{ local / FromText( kApplicationFolder ) / FromText( kUserCacheFolder ) };
        }
#elif defined( __APPLE__ )
        if ( const auto home{ GetEnvironmentFolder( "HOME" ) }; !home.empty() ) {
            return Path{ home / "Library" / "Caches" / FromText( kApplicationFolder ) };
        }
#else
        if ( const auto cache{ GetEnvironmentFolder( "XDG_CACHE_HOME" ) }; !cache.empty() ) {
            return Path{ cache / FromText( kApplicationFolder ) };
        }

        if ( const auto home{ GetEnvironmentFolder( "HOME" ) }; !home.empty() ) {
            return Path{ home / ".cache" / FromText( kApplicationFolder ) };
        }
#endif

        std::error_code error{};
        return Path{ fs::temp_directory_path( error ) / FromText( kApplicationFolder ) / FromText( kUserCacheFolder ) };
    }

    auto CacheDirectories::GetUserDirectory( eastl::string_view folder ) -> Path {
        return Path{ Native( GetUserRoot() ) / FromText( folder ) };
    }

    auto CacheDirectories::GetPipelinesFile( const eastl::string_view api, const eastl::string_view card ) -> Path {
        eastl::string name{ card };

        for ( auto &character: name ) {
            const bool isPlain{ ( character >= 'a' && character <= 'z' ) || ( character >= 'A' && character <= 'Z' ) || ( character >= '0' && character <= '9' ) || character == ' ' || character == '-' };
            character = isPlain ? character : '_';
        }

        return Path{ Native( GetUserDirectory( kPipelinesFolder ) ) / FromText( eastl::string{ api } + "." + name + ".bin" ) };
    }

    auto CacheDirectories::GetProjectCache( const Path &projectFile ) -> Path {
        const auto file{ Native( projectFile.ToAbsolute() ).lexically_normal() };
        const auto folder{ file.parent_path() };
        const auto cache{ folder / FromText( kCacheFolder ) };

        std::error_code error{};
        const bool isPackaged{ fs::is_regular_file( cache / FromText( kSealFile ), error ) };

        if ( !isPackaged && IsBundled( folder ) ) {
            const auto name{ GetEntryName( ToText( folder.filename() ), ToText( file ) ) };
            return Path{ Native( GetUserDirectory( kProjectsFolder ) ) / FromText( name ) };
        }

        return Path{ cache };
    }

    auto CacheDirectories::GetKindName( CacheKind kind ) -> eastl::string_view {
        switch ( kind ) {
            case CacheKind::eTextures:
                return "Textures";
            case CacheKind::eModels:
                return "Models";
            case CacheKind::eAnimations:
                return "Animations";
            case CacheKind::eEmbedded:
                return "Embedded";
            case CacheKind::eMetadata:
                return "Metadata";
            case CacheKind::eThumbnails:
                return "Thumbnails";
            case CacheKind::eScripts:
                return "Scripts";
        }

        return {};
    }

    auto CacheDirectories::GetKey( const Path &path ) -> eastl::string {
        return GetKey( path, GetRoots() );
    }

    auto CacheDirectories::GetKey( const Path &path, const CacheRoots &roots ) -> eastl::string {
        const auto text{ GetAbsoluteText( path ) };

        // Innermost first: a project's cache is inside the project or inside the user's cache.
        const struct {
            eastl::string_view mPrefix{};
            eastl::string mFolder{};
        } folders[]{
            { kCachePrefix, GetAbsoluteText( roots.mCache ) },
            { kProjectPrefix, GetAbsoluteText( roots.mProject ) },
            { kUserPrefix, GetAbsoluteText( GetUserRoot() ) },
            { kApplicationPrefix, ToText( GetApplicationFolder() ) },
        };

        for ( const auto &[prefix, folder]: folders ) {
            if ( const auto inside{ GetInside( text, folder ) }; !inside.empty() ) {
                eastl::string key{ prefix };
                key.append( inside.data(), inside.size() );
                return key;
            }
        }

        return text;
    }

    auto CacheDirectories::Resolve( eastl::string_view key ) -> Path {
        const auto roots{ GetRoots() };
        const struct {
            eastl::string_view mPrefix{};
            fs::path mFolder{};
        } folders[]{
            { kCachePrefix, Native( roots.mCache ) },
            { kProjectPrefix, Native( roots.mProject ) },
            { kUserPrefix, Native( GetUserRoot() ) },
            { kApplicationPrefix, GetApplicationFolder() },
        };

        for ( const auto &[prefix, folder]: folders ) {
            if ( key.starts_with( prefix ) ) {
                return Path{ ( folder / FromText( key.substr( prefix.size() ) ) ).make_preferred() };
            }
        }

        return Path{ key };
    }

    auto CacheDirectories::IsCacheKey( eastl::string_view key ) -> bool {
        return key.starts_with( kCachePrefix ) || key.starts_with( kUserPrefix );
    }

    auto CacheDirectories::HashKey( eastl::string_view key ) -> eastl::string {
        core::u64 hash{ kFnvOffsetBasis };

        for ( const auto character: key ) {
            hash = ( hash ^ static_cast<core::ubyte>( FoldCase( character ) ) ) * kFnvPrime;
        }

        // Both halves folded into 32 bits, as the FNV authors suggest for shorter hashes.
        return string::Format( "{:08x}", static_cast<core::u32>( hash >> 32 ) ^ static_cast<core::u32>( hash ) );
    }

    auto CacheDirectories::GetEntryName( eastl::string_view name, eastl::string_view key ) -> eastl::string {
        // Never cut inside a UTF-8 character: its later bytes are 10xxxxxx.
        auto length{ std::min( name.size(), kMaxNameBytes ) };

        while ( length > 0 && length < name.size() && ( static_cast<core::ubyte>( name[length] ) & 0xC0u ) == 0x80u ) {
            --length;
        }

        eastl::string entry{ name.data(), length };
        entry += '.';
        entry += HashKey( key );
        return entry;
    }

    auto CacheDirectories::GetEntry( CacheKind kind, const Path &source, eastl::string_view extension, eastl::string_view folder ) -> Path {
        const auto roots{ GetRoots() };
        const auto key{ GetKey( source, roots ) };
        const bool isProjects{ eastl::string_view{ key }.starts_with( kProjectPrefix ) || eastl::string_view{ key }.starts_with( kCachePrefix ) };

        auto name{ GetEntryName( source.GetStem(), key ) };
        name.append( extension.data(), extension.size() );

        auto directory{ Native( isProjects ? roots.mCache : GetUserDirectory( kSharedFolder ) ) / FromText( GetKindName( kind ) ) };

        if ( !folder.empty() ) {
            directory /= FromText( folder );
        }

        return Path{ directory / FromText( name ) };
    }

    auto CacheDirectories::IsReserved( const fs::path &name ) -> bool {
        return name == FromText( kCacheFolder ) || name == FromText( kWorkFolder );
    }
}// namespace mikoto::filesystem
