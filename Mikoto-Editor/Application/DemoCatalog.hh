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

#ifndef MIKOTO_EDITOR_APPLICATION_DEMO_CATALOG_HH
#define MIKOTO_EDITOR_APPLICATION_DEMO_CATALOG_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

namespace mikoto::editor {

    /** A project that comes with the editor. */
    struct Demo {
        filesystem::Path mProject{};
        filesystem::Path mPreview{};
        eastl::string mFolder{};

        // Where it shows: its group, and its place in it.
        core::usize mGroup{};
        core::usize mPlace{};

        // Localization keys, and what shows until there is a text for them.
        eastl::string mTitleKey{};
        eastl::string mDescriptionKey{};
        eastl::string mFallbackTitle{};

        MKT_NODISCARD auto GetTitle() const -> const eastl::string &;
        MKT_NODISCARD auto GetDescription() const -> const eastl::string &;

        /** Its README.md in the editor's language, from the disk; empty without one. */
        MKT_NODISCARD auto ReadGuide() const -> eastl::string;
    };

    /** The demos in their groups ( Demos/Groups.yaml ). Those that the file doesn't name are in a last group. */
    class DemoCatalog final {
    public:
        struct Group {
            eastl::string mTitleKey{};
            eastl::vector<eastl::string> mDemos{}; /**< folder names, in the order they show */
        };

    public:
        /** Looks into the demos' folder again. */
        auto Refresh() -> void;

        MKT_NODISCARD auto GetGroups() const -> eastl::span<const Group>;

        /** Group by group. */
        MKT_NODISCARD auto GetDemos() const -> eastl::span<const Demo>;

        /** By the name of its folder; null for none. */
        MKT_NODISCARD auto Find( eastl::string_view folder ) const -> const Demo *;

        MKT_NODISCARD static auto FindProjects() -> eastl::vector<filesystem::Path>;

    private:
        // [Internal usage]
        auto LoadGroups() -> void;

    private:
        eastl::vector<Group> mGroups{};
        eastl::vector<Demo> mDemos{};
    };

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_DEMO_CATALOG_HH
