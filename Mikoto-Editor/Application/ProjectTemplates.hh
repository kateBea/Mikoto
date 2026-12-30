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

#ifndef MIKOTO_EDITOR_APPLICATION_PROJECT_TEMPLATES_HH
#define MIKOTO_EDITOR_APPLICATION_PROJECT_TEMPLATES_HH

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Application/StarterWorld.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /**
     * What a new project can start from.
     *
     * Most of them are ordinary projects in Resources/Templates/Projects, copied as they are: open one in the
     * editor, change it and save it, and new projects start with the change. Its template.yaml says how New
     * Project shows it. Two scenes are built in code instead, and have no project to copy.
     */
    struct ProjectTemplate {
        eastl::string mKind{};
        core::i32 mOrder{};

        // In the language that the interface shows.
        eastl::string mName{};
        eastl::string mDescription{};
        eastl::string mContents{};

        filesystem::Path mPicture{};
        filesystem::Path mProject{};    /**< empty for a scene that is built in code */
        StarterTemplate mStarterScene{};/**< which one, when there is no project */

        MKT_NODISCARD auto IsBuiltInCode() const -> bool;
    };

    /** Reads all templates, sorted by kind and by their order in it. One that can't be read is logged and left out. */
    MKT_NODISCARD auto LoadProjectTemplates() -> eastl::vector<ProjectTemplate>;

    /** The name to show for a kind; a kind that Mikoto doesn't know shows as it is written. */
    MKT_NODISCARD auto GetTemplateKindName( const eastl::string &kind ) -> eastl::string;

    /**
     * Copies a template's project into an empty folder, without what the editor and the script builds leave behind.
     * Throws when a file can't be copied.
     * @param project The new project's file; it takes the place of the template's.
     */
    auto CopyProjectTemplate( const ProjectTemplate &source, const filesystem::Path &project ) -> void;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_PROJECT_TEMPLATES_HH
