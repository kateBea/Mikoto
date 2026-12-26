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


#ifndef MIKOTO_APPLICATION_ASSET_TEMPLATES_HH
#define MIKOTO_APPLICATION_ASSET_TEMPLATES_HH

#include <array>

#include <EASTL/optional.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Script.hh>

namespace mikoto::editor {

    /** The files the Content Browser's Create menu and agents make from the editor's templates. */
    enum class NewAssetType : core::u8 {
        eText,
        eLua,
        eCSharp,
        eNative,
        eSurfaceMaterial,
        eParticleMaterial,
        eTextMaterial,
        eSkyboxMaterial,
        ePostProcessMaterial,
        eVolumeMaterial,
        eMaterialFunction,
        eParameterCollection,
        eDecal,
        eUiDocument,
        eVideoMaterial,
        eFont,
        eSeaState,
        eAnimationGraph,
        eSequence,
        eComputeShader,
        eMaterialShader,
        eScreenEffect,
        eCount
    };

    /** The extension a new file of the type gets, with its dot. */
    MKT_NODISCARD auto GetNewAssetExtension( NewAssetType type ) -> core::cstr;

    /** The name agents use for the type ( "surface_material" ). */
    MKT_NODISCARD auto GetNewAssetName( NewAssetType type ) -> eastl::string_view;
    MKT_NODISCARD auto FindNewAssetType( eastl::string_view name ) -> eastl::optional<NewAssetType>;

    /** The script language of script types; eUnknown for the others. */
    MKT_NODISCARD auto GetNewAssetLanguage( NewAssetType type ) -> scripting::ScriptLanguage;

    /**
     * Writes a new file of the type with the editor's template.
     * @param path The file, its extension included; its folder must exist.
     * @throws std::runtime_error When the file cannot be written ( scripts explain why in the console ).
     */
    auto CreateNewAsset( NewAssetType type, const filesystem::Path &path ) -> void;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_ASSET_TEMPLATES_HH
