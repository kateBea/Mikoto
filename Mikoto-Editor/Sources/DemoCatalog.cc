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

#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>

#include <Application/DemoCatalog.hh>
#include <Application/EditorPaths.hh>

#include <Core/Profiler.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/File.hh>

#include <Logging/Logger.hh>

#include <Text/LocalizationService.hh>

#include <Ui/Markdown.hh>

namespace mikoto::editor {
    using namespace mikoto::core;

    static constexpr cstr kGroupsFile{ "Groups.yaml" };
    static constexpr cstr kGuideFile{ "README.md" };
    static constexpr cstr kLastGroupKey{ "world_group_more" };

    auto Demo::GetTitle() const -> const eastl::string & {
        const auto &title{ MKT_LOC( mTitleKey ) };
        return title == mTitleKey ? mFallbackTitle : title;
    }

    auto Demo::GetDescription() const -> const eastl::string & {
        const auto &description{ MKT_LOC( mDescriptionKey ) };

        // Keep newly added demos browsable before a description is added to the localization catalogs.
        static const eastl::string kFallbackKey{ "world_selector_bundled_demo" };
        return description == mDescriptionKey ? MKT_LOC( kFallbackKey ) : description;
    }

    auto Demo::ReadGuide() const -> eastl::string {
        const filesystem::Path guide{ ui::FindTranslation( mProject.GetPathTyped<std::filesystem::path>().parent_path() / kGuideFile ) };
        return guide.IsFile() ? filesystem::FileHandle::New( guide )->GetContentsString() : eastl::string{};
    }

    auto DemoCatalog::FindProjects() -> eastl::vector<filesystem::Path> {
        namespace fs = std::filesystem;

        std::error_code rootError{};
        constexpr auto options{ fs::directory_options::skip_permission_denied };
        eastl::vector<filesystem::Path> projects{};

        for ( fs::directory_iterator directory{ GetEditorPaths().mDemos, options, rootError }, end; !rootError && directory != end; directory.increment( rootError ) ) {
            std::error_code typeError{};

            if ( !directory->is_directory( typeError ) ) {
                continue;
            }

            // A missing or inaccessible demo shouldn't hide the other projects.
            std::error_code demoError{};

            for ( fs::directory_iterator file{ directory->path(), options, demoError }, last; !demoError && file != last; file.increment( demoError ) ) {
                if ( file->is_regular_file( typeError ) && file->path().extension() == ".mktproj" ) {
                    projects.emplace_back( file->path() );
                }
            }
        }

        eastl::sort( projects.begin(), projects.end(), []( const auto &left, const auto &right ) {
            return left.GetStem() == right.GetStem() ? left < right : left.GetStem() < right.GetStem();
        } );

        return projects;
    }

    auto DemoCatalog::LoadGroups() -> void {
        mGroups.clear();
        const auto file{ GetEditorPaths().mDemos / kGroupsFile };

        // The editor can be given away without its demos.
        if ( std::error_code error{}; !std::filesystem::is_regular_file( file, error ) ) {
            mGroups.push_back( { .mTitleKey = kLastGroupKey } );
            return;
        }

        try {
            const auto document{ YamlParser::ParseFile( file.string() ) };

            for ( const auto &entry: document["Groups"] ) {
                Group group{ .mTitleKey = entry["Title"].as<std::string>().c_str() };

                for ( const auto &demo: entry["Demos"] ) {
                    group.mDemos.push_back( demo.as<std::string>().c_str() );
                }

                mGroups.push_back( eastl::move( group ) );
            }
        } catch ( const yaml::Exception &error ) {
            MKT_CORE_LOGGER_WARN( "Demos: cannot read '{}': {}", file.string(), error.what() );
        }

        mGroups.push_back( { .mTitleKey = kLastGroupKey } );
    }

    auto DemoCatalog::Refresh() -> void {
        MKT_BEGIN_PROFILER();
        LoadGroups();
        mDemos.clear();

        for ( auto &project: FindProjects() ) {
            const eastl::string stem{ project.GetStem() };
            const auto path{ project.GetPathTyped<std::filesystem::path>() };
            auto preview{ path };
            preview.replace_extension( ".preview.png" );

            Demo demo{
                .mProject = eastl::move( project ),
                .mPreview = filesystem::Path{ preview },
                .mFolder = path.parent_path().filename().string().c_str(),
                .mTitleKey = "world_demo_" + stem,
                .mDescriptionKey = "world_demo_" + stem + "_description",
                .mFallbackTitle = stem,
            };
            eastl::replace( demo.mFallbackTitle.begin(), demo.mFallbackTitle.end(), '_', ' ' );

            // Its group is the first that names its folder, or the last.
            for ( ; demo.mGroup + 1 < mGroups.size(); ++demo.mGroup ) {
                const auto &demos{ mGroups[demo.mGroup].mDemos };

                if ( const auto place{ eastl::find( demos.begin(), demos.end(), demo.mFolder ) }; place != demos.end() ) {
                    demo.mPlace = as<usize>( place - demos.begin() );
                    break;
                }
            }

            mDemos.push_back( eastl::move( demo ) );
        }

        // Those outside of a group stay in alphabetical order.
        eastl::stable_sort( mDemos.begin(), mDemos.end(), []( const Demo &left, const Demo &right ) {
            return left.mGroup == right.mGroup ? left.mPlace < right.mPlace : left.mGroup < right.mGroup;
        } );
    }

    auto DemoCatalog::GetGroups() const -> eastl::span<const Group> {
        return mGroups;
    }

    auto DemoCatalog::GetDemos() const -> eastl::span<const Demo> {
        return mDemos;
    }

    auto DemoCatalog::Find( const eastl::string_view folder ) const -> const Demo * {
        const auto found{ eastl::find_if( mDemos.begin(), mDemos.end(), [&]( const Demo &demo ) { return demo.mFolder == folder; } ) };
        return found == mDemos.end() ? nullptr : &*found;
    }

}// namespace mikoto::editor
