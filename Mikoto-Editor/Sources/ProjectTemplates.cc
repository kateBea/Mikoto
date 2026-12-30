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

#include <exception>
#include <filesystem>
#include <string_view>

#include <EASTL/array.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Core/Profiler.hh>
#include <Core/String.hh>
#include <Core/YamlParser.hh>
#include <Logging/Logger.hh>
#include <Text/LocalizationService.hh>

#include <Application/EditorPaths.hh>
#include <Application/ProjectTemplates.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr cstr kProjectsFolder{ "Projects" };
    static constexpr cstr kDescriptionFile{ "template.yaml" };
    static constexpr cstr kProjectExtension{ ".mktproj" };
    static constexpr cstr kPictureExtension{ ".preview.png" };
    static constexpr cstr kFallbackLanguage{ "en" };

    // The two scenes that are built in code.
    static constexpr cstr kStarterKind{ "Games" };
    static constexpr i32 kStarterOrderStep{ 10 };
    static constexpr eastl::array<cstr, kStarterTemplateCount> kStarterPictures{ "Playground.preview.png", "Sunlit_Cube.preview.png" };

    // What belongs to one computer or can be built again.
    static constexpr eastl::array<std::string_view, 5> kLeftOutFolders{ ".cache", ".mikoto", ".git", "bin", "obj" };

    // Kinds in the order in which New Project lists them.
    struct TemplateKind {
        cstr mKind{};
        cstr mNameKey{};
    };

    static constexpr eastl::array<TemplateKind, 5> kKinds{
        TemplateKind{ "Games", "project_template_kind_games" },
        TemplateKind{ "MediaPlayer", "project_template_kind_media_player" },
        TemplateKind{ "Architecture", "project_template_kind_architecture" },
        TemplateKind{ "Products", "project_template_kind_products" },
        TemplateKind{ "Simulation", "project_template_kind_simulation" },
    };

    static auto FindKind( const eastl::string &kind ) -> usize {
        usize place{};

        while ( place < kKinds.size() && kind != kKinds[place].mKind ) {
            ++place;
        }

        return place;
    }

    // A text, or one for each language.
    static auto ReadText( const yaml::Node &node ) -> eastl::string {
        if ( !node ) {
            return {};
        }

        if ( !node.IsMap() ) {
            return node.as<std::string>( "" ).c_str();
        }

        const eastl::string language{ text::GetCurrentLanguageCode() };
        const auto text{ node[language.c_str()] };
        return ( text ? text : node[kFallbackLanguage] ).as<std::string>( "" ).c_str();
    }

    static auto FindProjectFile( const std::filesystem::path &folder ) -> std::filesystem::path {
        for ( const auto &file: std::filesystem::directory_iterator{ folder } ) {
            if ( file.is_regular_file() && file.path().extension() == kProjectExtension ) {
                return file.path();
            }
        }

        return {};
    }

    static auto ReadTemplate( const std::filesystem::path &folder ) -> ProjectTemplate {
        const auto project{ FindProjectFile( folder ) };

        if ( project.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "There is no project in this folder." );
        }

        const auto document{ YamlParser::ParseFile( folder / kDescriptionFile ) };
        auto picture{ project };
        picture.replace_extension( kPictureExtension );

        return {
            .mKind = document["Kind"].as<std::string>().c_str(),
            .mOrder = document["Order"].as<i32>( 0 ),
            .mName = ReadText( document["Name"] ),
            .mDescription = ReadText( document["Description"] ),
            .mContents = ReadText( document["Contents"] ),
            .mPicture = filesystem::Path{ picture },
            .mProject = filesystem::Path{ project },
        };
    }

    auto ProjectTemplate::IsBuiltInCode() const -> bool {
        return mProject.IsEmpty();
    }

    auto LoadProjectTemplates() -> eastl::vector<ProjectTemplate> {
        MKT_BEGIN_PROFILER();
        namespace fs = std::filesystem;

        const auto &root{ GetEditorPaths().mTemplates };
        eastl::vector<ProjectTemplate> templates{};

        for ( usize index{}; index < kStarterTemplateCount; ++index ) {
            const auto scene{ as<StarterTemplate>( index ) };
            const auto text{ GetStarterTemplateText( scene ) };

            templates.push_back( {
                .mKind = kStarterKind,
                .mOrder = as<i32>( index + 1 ) * kStarterOrderStep,
                .mName = MKT_LOC( text.mName ),
                .mDescription = MKT_LOC( text.mDescription ),
                .mContents = text.mContents ? MKT_LOC( text.mContents ) : eastl::string{},
                .mPicture = filesystem::Path{ root / kStarterPictures[index] },
                .mStarterScene = scene,
            } );
        }

        std::error_code error{};

        for ( fs::directory_iterator folder{ root / kProjectsFolder, error }, end; !error && folder != end; folder.increment( error ) ) {
            std::error_code typeError{};

            if ( !folder->is_directory( typeError ) ) {
                continue;
            }

            try {
                templates.push_back( ReadTemplate( folder->path() ) );
            } catch ( const std::exception &problem ) {
                MKT_CORE_LOGGER_WARN( "Cannot read the project template '{}': {}", folder->path().string(), problem.what() );
            }
        }

        eastl::stable_sort( templates.begin(), templates.end(), []( const ProjectTemplate &left, const ProjectTemplate &right ) -> bool {
            const auto leftKind{ FindKind( left.mKind ) };
            const auto rightKind{ FindKind( right.mKind ) };

            if ( leftKind != rightKind ) {
                return leftKind < rightKind;
            }

            // Kinds that aren't in the list stay together too.
            if ( left.mKind != right.mKind ) {
                return left.mKind < right.mKind;
            }

            return left.mOrder == right.mOrder ? left.mName < right.mName : left.mOrder < right.mOrder;
        } );

        return templates;
    }

    auto GetTemplateKindName( const eastl::string &kind ) -> eastl::string {
        const auto place{ FindKind( kind ) };
        return place < kKinds.size() ? MKT_LOC( kKinds[place].mNameKey ) : kind;
    }

    auto CopyProjectTemplate( const ProjectTemplate &source, const filesystem::Path &project ) -> void {
        MKT_BEGIN_PROFILER();
        namespace fs = std::filesystem;

        const auto projectFile{ source.mProject.GetPathTyped<fs::path>() };
        const auto from{ projectFile.parent_path() };
        const auto target{ project.GetPathTyped<fs::path>() };
        const auto to{ target.parent_path() };

        for ( fs::recursive_directory_iterator entry{ from }; entry != fs::recursive_directory_iterator{}; ++entry ) {
            const auto name{ entry->path().filename() };

            if ( entry->is_directory() ) {
                const bool isLeftOut{ eastl::any_of( kLeftOutFolders.begin(), kLeftOutFolders.end(), [&name]( const std::string_view folder ) -> bool {
                    return name == folder;
                } ) };

                if ( isLeftOut ) {
                    entry.disable_recursion_pending();
                }
                else {
                    fs::create_directories( to / entry->path().lexically_relative( from ) );
                }

                continue;
            }

            // These two describe the template, not the project.
            if ( entry->path() == from / kDescriptionFile || entry->path() == source.mPicture.GetPathTyped<fs::path>() ) {
                continue;
            }

            fs::copy_file( entry->path(), entry->path() == projectFile ? target : to / entry->path().lexically_relative( from ) );
        }
    }

}// namespace mikoto::editor
