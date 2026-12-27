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

#ifndef MIKOTO_ASSETS_MESH_FACTORY_HH
#define MIKOTO_ASSETS_MESH_FACTORY_HH

#include <atomic>
#include <mutex>

#include <EASTL/shared_ptr.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>

#include <Assets/Importer.hh>
#include <Assets/AssetModel.hh>
#include <Assets/ModelCook.hh>
#include <Assets/ModelImportProgress.hh>

#include <Renderer/Rhi/Types.hh>
#include <Renderer/Rhi/GpuDevice.hh>

namespace mikoto::asset {

    /** Settings of the mesh factory. */
    struct MeshFactoryCreateInfo {
        renderer::rhi::IGpuDevice* mDevice{ nullptr };
    };

    /** Makes models from files or from vertices. */
    class MeshFactory final : public core::Singleton<MeshFactory>, public core::ServiceBase {
    public:
        explicit MeshFactory(const MeshFactoryCreateInfo& createInfo);

        auto Shutdown() -> void override;
        auto Initialize() -> void override;

        auto ImportModel( const ModelLoadDescription& loadInfo ) -> ModelHandle;

        /** What imports may use of the main memory, together, in bytes; zero for a share of what is free. For those that start later. */
        auto SetImportMemory( core::u64 bytes ) -> void;

        /** The model's import ends before its next mesh and fails; nothing happens when there is none. */
        auto CancelImport( const filesystem::Path& model ) -> void;

        /** The running imports. Any thread. */
        MKT_NODISCARD auto GetImports() const -> eastl::vector<ModelImportStatus>;

        /** Makes a model from meshes built at runtime. It has no path, so scenes can't refer to it. */
        MKT_NODISCARD auto CreateModel( eastl::string_view name, eastl::vector<MeshNodeDescription> nodes ) -> ModelHandle;

    private:
        // [Internal usage]
        auto RunImport( const ModelLoadDescription& description, ModelImportProgress& progress ) -> ModelHandle;
        auto CookModel( const ModelLoadDescription& description, core::u64 key, ModelImportProgress& progress ) -> CookedModel;
        auto ConstructModel( CookedModel& model, const filesystem::Path& source, const ImportConfiguration& options, bool loadTextures ) -> ModelHandle;

    private:
        renderer::rhi::IGpuDevice* mDevice{ nullptr };

        eastl::unique_ptr<ModelImporter> mAssimpImporter{};
        eastl::unique_ptr<ModelImporter> mGltfImporter{};

        mutable std::mutex mImportsMutex{};
        eastl::vector<eastl::shared_ptr<ModelImportProgress>> mImports{};
        std::atomic<core::u64> mImportMemory{};
    };
}

#endif// MIKOTO_ASSETS_MESH_FACTORY_HH
