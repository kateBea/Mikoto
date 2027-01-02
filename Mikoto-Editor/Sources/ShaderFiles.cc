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

#include <fstream>
#include <iterator>
#include <string>

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

#include <imgui.h>

#include <Application/ShaderFiles.hh>
#include <Application/ShaderProperties.hh>

#include <Core/Profiler.hh>

#include <Scripting/Behaviour/ProjectScripts.hh>

namespace mikoto::editor {

    using namespace mikoto::core;

    static constexpr f64 kSecondsBetweenLooks{ 3.0 };

    static constexpr cstr kShaderFolder{ "Shaders" };
    static constexpr cstr kShaderExtension{ ".slang" };

    static constexpr std::string_view kIncludeWord{ "#include" };
    static constexpr std::string_view kMeshFunction{ "GetMeshVertex(" };

    // The files of its include lines, where they would lie beside it. Those of the engine lie elsewhere.
    static auto FindIncludes( const std::string &text, const std::filesystem::path &folder ) -> eastl::vector<std::filesystem::path> {
        eastl::vector<std::filesystem::path> includes{};

        for ( auto word{ text.find( kIncludeWord ) }; word != std::string::npos; word = text.find( kIncludeWord, word + 1 ) ) {
            const auto lineEnd{ text.find( '\n', word ) };
            const auto begin{ text.find( '"', word ) };
            const auto end{ begin == std::string::npos ? begin : text.find( '"', begin + 1 ) };

            if ( end < lineEnd ) {
                includes.push_back( ( folder / text.substr( begin + 1, end - begin - 1 ) ).lexically_normal() );
            }
        }

        return includes;
    }

    static auto ReadShaderFile( const std::filesystem::path &path, const std::filesystem::file_time_type saved ) -> ShaderFile {
        std::ifstream file{ path, std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
        const filesystem::Path shader{ path };

        return ShaderFile{
            .mPath = shader,
            .mName = eastl::string{ shader.GetStem() },
            .mDrawsMesh = text.find( kMeshFunction ) != std::string::npos,
            .mSaved = saved,
            .mIncludes = FindIncludes( text, path.parent_path() ),
        };
    }

    auto ShaderFiles::Update() -> void {
        const auto now{ ImGui::GetTime() };

        if ( now < mNextLook ) {
            return;
        }

        MKT_BEGIN_PROFILER();
        mNextLook = now + kSecondsBetweenLooks;
        mFolder = scripting::ProjectScripts::GetAssetsDirectory();
        const auto known{ eastl::move( mFiles ) };
        mFiles.clear();

        if ( mFolder.IsEmpty() ) {
            return;
        }

        constexpr auto kOptions{ std::filesystem::directory_options::skip_permission_denied };
        std::error_code error{};

        for ( std::filesystem::recursive_directory_iterator entry{ mFolder.GetPathTyped<std::filesystem::path>(), kOptions, error }, end{}; !error && entry != end; entry.increment( error ) ) {
            std::error_code ignored{};
            const filesystem::Path path{ entry->path() };

            if ( !IsShaderFile( path ) || !entry->is_regular_file( ignored ) ) {
                continue;
            }

            const auto saved{ entry->last_write_time( ignored ) };
            const auto before{ eastl::find_if( known.begin(), known.end(), [&]( const ShaderFile &file ) {
                return file.mPath == path && file.mSaved == saved;
            } ) };

            mFiles.push_back( before != known.end() ? *before : ReadShaderFile( entry->path(), saved ) );
        }

        for ( auto &file: mFiles ) {
            const auto path{ file.mPath.GetPathTyped<std::filesystem::path>().lexically_normal() };

            file.mIsPart = eastl::any_of( mFiles.begin(), mFiles.end(), [&path]( const ShaderFile &other ) {
                return eastl::find( other.mIncludes.begin(), other.mIncludes.end(), path ) != other.mIncludes.end();
            } );
        }

        eastl::sort( mFiles.begin(), mFiles.end(), []( const ShaderFile &left, const ShaderFile &right ) {
            return left.mName.comparei( right.mName ) < 0;
        } );
    }

    auto ShaderFiles::Refresh() -> void {
        mNextLook = 0.0;
    }

    auto ShaderFiles::Find( const filesystem::Path &path ) const -> const ShaderFile * {
        const auto found{ eastl::find_if( mFiles.begin(), mFiles.end(), [&path]( const ShaderFile &file ) { return file.mPath == path; } ) };
        return found != mFiles.end() ? found : nullptr;
    }

    auto ShaderFiles::GetNewPath( const eastl::string &name ) -> filesystem::Path {
        const auto folder{ scripting::ProjectScripts::GetAssetsDirectory().GetPathTyped<std::filesystem::path>() / kShaderFolder };
        return filesystem::Path{ folder / ( name + kShaderExtension ).c_str() };
    }
}// namespace mikoto::editor
