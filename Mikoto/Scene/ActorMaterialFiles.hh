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

#ifndef MIKOTO_SCENE_ACTOR_MATERIAL_FILES_HH
#define MIKOTO_SCENE_ACTOR_MATERIAL_FILES_HH

#include <string_view>

#include <ankerl/unordered_dense.h>

#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Material/Material.hh>

namespace mikoto::scene {

    /**
     * A scene stores file references while retaining material sharing within that scene.
     * New and legacy companion materials are saved in the shared project Materials folder.
     */
    class ActorMaterialFiles {
    public:
        /** Starts the "path" of a material that is kept in memory with a prefab, not in a file. */
        static constexpr std::string_view kRetainedPrefix{ "@material:" };

        explicit ActorMaterialFiles( const filesystem::Path &sceneFile, bool copyMaterials = false );

        explicit ActorMaterialFiles( eastl::vector<material::MaterialHandle> &materials );

        auto SetRetainedMaterials( const eastl::vector<material::MaterialHandle> *materials ) -> void;

        auto SetSharedMaterialAssets( bool enabled ) -> void;

        auto Save( const material::MaterialHandle &material ) -> filesystem::Path;

        auto Load( const yaml::Node &reference ) -> material::MaterialHandle;

        auto ImportLegacy( const yaml::Node &data, const char *type ) -> material::MaterialHandle;

    private:
        // [Internal usage]
        auto CreatePath() const -> filesystem::Path;

    private:
        eastl::vector<material::MaterialHandle> *mCapturedMaterials{};
        const eastl::vector<material::MaterialHandle> *mRetainedMaterials{};
        filesystem::Path mSceneFile{};
        bool mCopyMaterials{};
        bool mShareMaterialAssets{};
        ankerl::unordered_dense::map<const material::IMaterial *, filesystem::Path> mSaved{};
        ankerl::unordered_dense::map<eastl::string, material::MaterialHandle> mLoaded{};
    };
}// namespace mikoto::scene

#endif// MIKOTO_SCENE_ACTOR_MATERIAL_FILES_HH
