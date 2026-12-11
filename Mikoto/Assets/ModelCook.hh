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


#ifndef MIKOTO_ASSETS_MODEL_COOK_HH
#define MIKOTO_ASSETS_MODEL_COOK_HH

#include <EASTL/optional.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Assets/AssetModel.hh>
#include <Assets/Importer.hh>

#include <Renderer/Core/MeshRenderData.hh>

namespace mikoto::asset {

    /**
     * Version of the cooked model layout and of the import pipeline that feeds it.
     * Bump it whenever an importer, the mesh optimizer, MeshRenderData's build or
     * the order of the cooked fields changes, so old cooks are imported again.
     */
    inline constexpr core::u32 kModelCookVersion{ 1 };

    /** Folder under the asset cache that holds cooked models. */
    inline constexpr core::cstr kModelCookFolder{ "Models" };

    /** Extension of a cooked model file. */
    inline constexpr core::cstr kModelCookExtension{ ".mkmodel" };

    /** A model after import, import settings and mesh optimization: everything MeshFactory needs. */
    struct CookedModel {
        ModelDataDescription mData{};

        // One entry per mesh node; set for nodes that own their geometry, empty for aliases and lights.
        eastl::vector<renderer::MeshRenderDataHandle> mRenderData{};
    };

    /**
     * Identifies the cook of a model under its current settings: the source path,
     * the import settings and the cook version. The files the import read are
     * recorded in the cook itself and checked when it is read.
     *
     * @param source Model source file.
     * @param settings Import settings that apply to it.
     * @param extractTextures Whether the import extracts embedded textures.
     * @return Key stored in the cooked file and used to name it.
     */
    MKT_NODISCARD auto GetModelCookKey( const filesystem::Path& source, const ImportConfiguration& settings, bool extractTextures ) -> core::u64;

    /**
     * Gets where a cook is stored.
     *
     * @param cacheBase Asset cache folder.
     * @param key Key from GetModelCookKey.
     * @return Path of the cooked file.
     */
    MKT_NODISCARD auto GetModelCookPath( const filesystem::Path& cacheBase, core::u64 key ) -> filesystem::Path;

    /**
     * Writes a cooked model, recording the size and modification time of the source
     * and of every file it references. The file is replaced in one step, so readers
     * never see half of it.
     *
     * @param path Path from GetModelCookPath.
     * @param key Key from GetModelCookKey.
     * @param source Model source file.
     * @param model Cooked data.
     * @return True when the file was written.
     */
    auto WriteCookedModel( const filesystem::Path& path, core::u64 key, const filesystem::Path& source, const CookedModel& model ) -> bool;

    /**
     * Reads a cooked model.
     *
     * @return The model, or no value when the file is missing, has another key or
     *         version, is damaged, or one of the files it was cooked from changed.
     */
    MKT_NODISCARD auto ReadCookedModel( const filesystem::Path& path, core::u64 key ) -> eastl::optional<CookedModel>;
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_MODEL_COOK_HH
