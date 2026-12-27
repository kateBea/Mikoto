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

#include <EASTL/utility.h>

#include <Core/Profiler.hh>

#include <Filesystem/MappedFile.hh>

#if defined( _WIN32 )
#include <Platform/Windows/Windows.hh>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace mikoto::filesystem {

    // A view keeps its file open by itself, so no handle has to be kept.
    MappedFile::MappedFile( const Path &path ) {
        MKT_BEGIN_PROFILER();
        const auto native{ path.GetPathTyped<std::filesystem::path>() };

#if defined( _WIN32 )
        const auto file{ CreateFileW( native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr ) };

        if ( file == INVALID_HANDLE_VALUE ) {
            return;
        }

        LARGE_INTEGER size{};

        if ( GetFileSizeEx( file, &size ) != FALSE && size.QuadPart > 0 ) {
            if ( const auto mapping{ CreateFileMappingW( file, nullptr, PAGE_READONLY, 0, 0, nullptr ) }; mapping != nullptr ) {
                mBytes = static_cast<const core::ubyte *>( MapViewOfFile( mapping, FILE_MAP_READ, 0, 0, 0 ) );
                mSize = mBytes != nullptr ? static_cast<core::usize>( size.QuadPart ) : 0;
                CloseHandle( mapping );
            }
        }

        CloseHandle( file );
#else
        const auto file{ open( native.c_str(), O_RDONLY ) };

        if ( file < 0 ) {
            return;
        }

        struct stat status{};

        if ( fstat( file, &status ) == 0 && status.st_size > 0 ) {
            const auto size{ static_cast<core::usize>( status.st_size ) };
            void *view{ mmap( nullptr, size, PROT_READ, MAP_PRIVATE, file, 0 ) };

            if ( view != MAP_FAILED ) {
                mBytes = static_cast<const core::ubyte *>( view );
                mSize = size;
            }
        }

        close( file );
#endif
    }

    MappedFile::MappedFile( MappedFile &&other ) noexcept
        : mBytes{ eastl::exchange( other.mBytes, nullptr ) },
          mSize{ eastl::exchange( other.mSize, 0 ) } {
    }

    auto MappedFile::operator=( MappedFile &&other ) noexcept -> MappedFile & {
        if ( this != &other ) {
            Close();
            mBytes = eastl::exchange( other.mBytes, nullptr );
            mSize = eastl::exchange( other.mSize, 0 );
        }

        return *this;
    }

    MappedFile::~MappedFile() {
        Close();
    }

    auto MappedFile::Close() -> void {
        if ( mBytes == nullptr ) {
            return;
        }

#if defined( _WIN32 )
        UnmapViewOfFile( mBytes );
#else
        munmap( const_cast<core::ubyte *>( mBytes ), mSize );
#endif
        mBytes = nullptr;
        mSize = 0;
    }
}// namespace mikoto::filesystem
