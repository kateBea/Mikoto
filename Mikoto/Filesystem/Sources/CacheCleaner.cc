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
#include <filesystem>
#include <string>
#include <system_error>

#include <ankerl/unordered_dense.h>

#include <EASTL/array.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Profiler.hh>
#include <Core/Types.hh>

#include <Logging/Logger.hh>

#include <Filesystem/CacheCleaner.hh>

namespace mikoto::filesystem {

    namespace fs = std::filesystem;

    using HashSet = ankerl::unordered_dense::set<eastl::string>;

    static constexpr core::f64 kBytesPerMegabyte{ 1024.0 * 1024.0 };
    static constexpr const char *kGitFolder{ ".git" };

    // Kinds with a file per source, and kinds with a folder per source.
    static constexpr CacheKind kFileKinds[]{ CacheKind::eTextures, CacheKind::eModels, CacheKind::eMetadata, CacheKind::eThumbnails };
    static constexpr CacheKind kFolderKinds[]{ CacheKind::eAnimations, CacheKind::eEmbedded };

    // The large kinds, whose files are rebuilt from their source when missing.
    static constexpr CacheKind kTrimmedKinds[]{ CacheKind::eTextures, CacheKind::eModels, CacheKind::eThumbnails };

    // How long the clusters of a model outside the open project are kept without anyone loading it.
    static constexpr std::chrono::days kClusterPatience{ 30 };

    static auto GetFolder( const Path &cache, eastl::string_view name ) -> fs::path {
        return cache.GetPathTyped<fs::path>() / std::string{ name.data(), name.size() };
    }

    // Calls visit for every regular file below folder; false when the walk stopped on an error.
    template<typename Visitor>
    static auto ForEachFile( const fs::path &folder, Visitor &&visit ) -> bool {
        std::error_code error{};

        if ( !fs::is_directory( folder, error ) ) {
            return true;
        }

        for ( fs::recursive_directory_iterator entry{ folder, fs::directory_options::skip_permission_denied, error }; entry != fs::recursive_directory_iterator{}; ) {
            if ( error ) {
                return false;
            }

            std::error_code ignored{};

            if ( entry->is_directory( ignored ) ) {
                const auto name{ entry->path().filename() };

                if ( CacheDirectories::IsReserved( name ) || name == kGitFolder ) {
                    entry.disable_recursion_pending();
                }
            }
            else if ( entry->is_regular_file( ignored ) ) {
                visit( *entry );
            }

            entry.increment( error );
        }

        return !error;
    }

    // The hash in "<name>.<hash>" or "<name>.<hash>.<extension>".
    static auto GetHash( const fs::path &entry, bool hasExtension ) -> eastl::string {
        const auto text{ ( hasExtension ? entry.stem() : entry.filename() ).extension().string() };
        return text.size() > 1 ? eastl::string{ text.data() + 1, text.size() - 1 } : eastl::string{};
    }

    static auto Remove( const fs::directory_entry &entry, CacheUsage &removed ) -> void {
        std::error_code error{};
        const auto size{ entry.file_size( error ) };

        if ( fs::remove( entry.path(), error ) && !error ) {
            ++removed.mFiles;
            removed.mBytes += size;
        }
    }

    static auto Report( const char *what, const CacheUsage &removed ) -> void {
        if ( removed.mFiles > 0 ) {
            MKT_CORE_LOGGER_INFO( "Cache: removed {} {} ( {:.1f} MB )", removed.mFiles, what, static_cast<core::f64>( removed.mBytes ) / kBytesPerMegabyte );
        }
    }

    auto CacheCleaner::Clear( const Path &folder ) -> CacheUsage {
        MKT_BEGIN_PROFILER();
        CacheUsage removed{};
        const auto native{ folder.GetPathTyped<fs::path>() };
        ( void )ForEachFile( native, [&]( const fs::directory_entry &entry ) { Remove( entry, removed ); } );

        std::error_code error{};

        // What is left is empty folders, and files in use.
        for ( const auto &entry: fs::directory_iterator{ native, error } ) {
            std::error_code ignored{};
            fs::remove_all( entry.path(), ignored );
        }

        return removed;
    }

    auto CacheCleaner::RemoveStale( const CacheRoots &roots ) -> CacheUsage {
        MKT_BEGIN_PROFILER();

        if ( roots.mProject.IsEmpty() || roots.mCache.IsEmpty() ) {
            return {};
        }

        // Newer files belong to sources that may have appeared after the walk below.
        const auto started{ fs::file_time_type::clock::now() };
        HashSet sources{};
        const auto addSource{ [&]( const fs::directory_entry &entry ) {
            sources.insert( CacheDirectories::HashKey( CacheDirectories::GetKey( Path{ entry.path() }, roots ) ) );
        } };

        // An incomplete list would call files stale that aren't.
        if ( !ForEachFile( roots.mProject.GetPathTyped<fs::path>(), addSource ) || sources.empty() ) {
            return {};
        }

        CacheUsage removed{};
        const auto isStale{ [&]( const fs::directory_entry &entry, bool hasExtension ) {
            std::error_code error{};
            const auto hash{ GetHash( entry.path(), hasExtension ) };
            return !hash.empty() && !sources.contains( hash ) && entry.last_write_time( error ) < started && !error;
        } };

        for ( const auto kind: kFolderKinds ) {
            std::error_code error{};

            for ( const auto &entry: fs::directory_iterator{ GetFolder( roots.mCache, CacheDirectories::GetKindName( kind ) ), error } ) {
                std::error_code ignored{};

                if ( entry.is_directory( ignored ) && isStale( entry, false ) ) {
                    ( void )ForEachFile( entry.path(), [&]( const fs::directory_entry &file ) { Remove( file, removed ); } );
                    fs::remove_all( entry.path(), ignored );
                }
            }
        }

        // Images extracted from models are sources too: their textures are cached as well.
        if ( !ForEachFile( GetFolder( roots.mCache, CacheDirectories::GetKindName( CacheKind::eEmbedded ) ), addSource ) ) {
            return removed;
        }

        for ( const auto kind: kFileKinds ) {
            ( void )ForEachFile( GetFolder( roots.mCache, CacheDirectories::GetKindName( kind ) ), [&]( const fs::directory_entry &entry ) {
                if ( isStale( entry, true ) ) {
                    Remove( entry, removed );
                }
            } );
        }

        return removed;
    }

    auto CacheCleaner::Trim( const Path &cache, core::u64 limitBytes, const bool isOpenProject ) -> CacheUsage {
        MKT_BEGIN_PROFILER();

        if ( limitBytes == 0 || cache.IsEmpty() ) {
            return {};
        }

        struct File {
            fs::directory_entry mEntry{};
            fs::file_time_type mUsed{};
            core::u64 mBytes{};
        };

        const auto now{ fs::file_time_type::clock::now() };
        eastl::vector<File> files{};
        core::u64 total{};
        const auto collect{ [&]( const fs::directory_entry &entry ) {
            std::error_code error{};

            const auto bytes{ entry.file_size( error ) };
            const auto used{ entry.last_write_time( error ) };

            // The clusters, and the model they belong to.
            std::error_code ignored{};
            const bool hasClusters{ fs::exists( fs::path{ entry.path() }.replace_extension( CacheDirectories::kClustersExtension.data() ), ignored ) };

            if ( hasClusters && ( isOpenProject || now - used < kClusterPatience ) ) {
                return;
            }

            if ( !error ) {
                files.push_back( { entry, used, bytes } );
                total += bytes;
            }
        } };

        const auto shared{ GetFolder( cache, CacheDirectories::kSharedFolder ) };

        for ( const auto kind: kTrimmedKinds ) {
            ( void )ForEachFile( GetFolder( cache, CacheDirectories::GetKindName( kind ) ), collect );
            ( void )ForEachFile( GetFolder( Path{ shared }, CacheDirectories::GetKindName( kind ) ), collect );
        }

        ( void )ForEachFile( GetFolder( cache, CacheDirectories::kShadersFolder ), collect );

        CacheUsage removed{};

        if ( total <= limitBytes ) {
            return removed;
        }

        std::sort( files.begin(), files.end(), []( const File &left, const File &right ) {
            return left.mUsed < right.mUsed;
        } );

        for ( const auto &file: files ) {
            if ( total - removed.mBytes <= limitBytes ) {
                break;
            }

            Remove( file.mEntry, removed );
        }

        return removed;
    }

    auto CacheCleaner::Run( const CacheRoots &roots, core::u64 limitBytes ) -> void {
        MKT_BEGIN_PROFILER_NAMED();

        try {
            Report( "files whose source is gone", RemoveStale( roots ) );
            Report( "least recently used files of the project", Trim( roots.mCache, limitBytes, true ) );
            Report( "least recently used shared files", Trim( CacheDirectories::GetUserRoot(), limitBytes, false ) );
        } catch ( const std::exception &error ) {
            MKT_CORE_LOGGER_WARN( "The cache cleanup stopped: {}", error.what() );
        }
    }

    auto CacheCleaner::Measure( const Path &folder ) -> CacheUsage {
        MKT_BEGIN_PROFILER();
        CacheUsage usage{};

        ( void )ForEachFile( folder.GetPathTyped<fs::path>(), [&]( const fs::directory_entry &entry ) {
            std::error_code error{};
            const auto bytes{ entry.file_size( error ) };

            if ( !error ) {
                ++usage.mFiles;
                usage.mBytes += bytes;
            }
        } );

        return usage;
    }
}// namespace mikoto::filesystem
