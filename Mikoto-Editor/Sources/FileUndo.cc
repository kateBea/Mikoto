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
#include <stdexcept>
#include <string>
#include <system_error>

#include <Filesystem/CacheDirectories.hh>

#include <Application/EditorFolders.hh>
#include <Application/EditorState.hh>
#include <Application/FileUndo.hh>

namespace mikoto::editor {
    static auto ToNative( eastl::string_view folder ) -> std::filesystem::path {
        return std::string{ folder.data(), folder.size() };
    }

    auto MakeTrashPath( const std::filesystem::path &assets, const std::filesystem::path &item ) -> std::filesystem::path {
        using filesystem::CacheDirectories;

        // The scene viewer's own project is temporary: another project's assets keep their trash.
        const auto roots{ CacheDirectories::GetRoots() };
        const bool isProjects{ IsInsideFolder( assets, roots.mProject.GetPathTyped<std::filesystem::path>() ) };
        const auto work{ isProjects ? roots.mWork.GetPathTyped<std::filesystem::path>() : assets / ToNative( CacheDirectories::kWorkFolder ) };

        // A fresh folder per removal keeps removals of items with the same name apart.
        const auto id{ std::chrono::system_clock::now().time_since_epoch().count() };
        const auto relative{ item.lexically_relative( assets ) };

        return work / ToNative( CacheDirectories::kTrashFolder ) / std::to_string( id ) / ( relative.empty() ? item.filename() : relative );
    }

    auto MoveItem( const std::filesystem::path &from, const std::filesystem::path &to ) -> void {
        if ( !std::filesystem::exists( from ) ) {
            throw std::runtime_error{ "'" + from.string() + "' is no longer there." };
        }

        if ( std::filesystem::exists( to ) ) {
            throw std::runtime_error{ "'" + to.string() + "' already exists; it was not replaced." };
        }

        std::filesystem::create_directories( to.parent_path() );
        std::error_code error{};
        std::filesystem::rename( from, to, error );

        // A bundled demo's trash is in the user's folder, which can be on another drive.
        if ( error == std::errc::cross_device_link ) {
            std::filesystem::copy( from, to, std::filesystem::copy_options::recursive );
            std::filesystem::remove_all( from );
        }
        else if ( error ) {
            throw std::filesystem::filesystem_error{ "Cannot move the item", from, to, error };
        }
    }

    auto FileRename::Follow( const filesystem::Path &path ) const -> filesystem::Path {
        const auto from{ mFrom.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        const auto inside{ path.ToAbsolute().GetPathTyped<std::filesystem::path>().lexically_relative( from ) };

        if ( inside.empty() || *inside.begin() == ".." ) {
            return path;
        }

        const auto to{ mTo.ToAbsolute().GetPathTyped<std::filesystem::path>() };
        return filesystem::Path{ inside == "." ? to : to / inside };
    }

    MoveFileCommand::MoveFileCommand( std::filesystem::path from, std::filesystem::path to, eastl::function<void()> changed )
        : mFrom{ std::move( from ) }, mTo{ std::move( to ) }, mChanged{ eastl::move( changed ) } {
    }

    auto MoveFileCommand::Undo( EditorState & ) -> void {
        MoveItem( mTo, mFrom );

        if ( mChanged ) {
            mChanged();
        }
    }

    auto MoveFileCommand::Redo( EditorState & ) -> void {
        MoveItem( mFrom, mTo );

        if ( mChanged ) {
            mChanged();
        }
    }

    auto MoveFileCommand::GetMemorySize() const -> core::usize {
        return sizeof( *this ) + mFrom.native().size() * sizeof( std::filesystem::path::value_type ) +
               mTo.native().size() * sizeof( std::filesystem::path::value_type );
    }
}// namespace mikoto::editor
