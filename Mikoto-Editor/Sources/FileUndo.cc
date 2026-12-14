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

#include <Application/FileUndo.hh>

namespace mikoto::editor {
    // The asset folder's reserved cache folder; the Content Browser never lists it.
    static constexpr const char *kCacheFolder{ ".cache" };
    static constexpr const char *kTrashFolder{ "Trash" };

    auto MakeTrashPath( const std::filesystem::path &assets, const std::filesystem::path &item ) -> std::filesystem::path {
        // A fresh folder per removal keeps removals of items with the same name apart.
        const auto id{ std::chrono::system_clock::now().time_since_epoch().count() };
        const auto relative{ item.lexically_relative( assets ) };

        return assets / kCacheFolder / kTrashFolder / std::to_string( id ) / ( relative.empty() ? item.filename() : relative );
    }

    auto MoveItem( const std::filesystem::path &from, const std::filesystem::path &to ) -> void {
        if ( !std::filesystem::exists( from ) ) {
            throw std::runtime_error{ "'" + from.string() + "' is no longer there." };
        }

        if ( std::filesystem::exists( to ) ) {
            throw std::runtime_error{ "'" + to.string() + "' already exists; it was not replaced." };
        }

        std::filesystem::create_directories( to.parent_path() );
        std::filesystem::rename( from, to );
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
