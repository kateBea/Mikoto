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

#ifndef MIKOTO_MATERIAL_TERRAIN_MATERIAL_HH
#define MIKOTO_MATERIAL_TERRAIN_MATERIAL_HH

#include <Material/Material.hh>
#include <Material/MaterialGraph.hh>

namespace mikoto::material {
    /** Landscape appearance graph, evaluated after the landscape's painted layers. */
    class TerrainMaterial final : public IMaterial {
    public:
        TerrainMaterial() = default;
        TerrainMaterial( const TerrainMaterial& other );

        auto SetCompressionEnabled( bool enabled ) -> void override;
        auto SetName( eastl::string_view name ) -> void override;
        auto ReconstructGraph() -> void override;
        auto SynchronizeGraphProperties() -> void override;
        auto ApplyGraph() -> void override;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;
        MKT_NODISCARD auto GetName() const -> const eastl::string& override;
        MKT_NODISCARD auto GetSourcePath() const -> const filesystem::Path&;
        MKT_NODISCARD auto GetGraph() -> MaterialGraph* override;
        MKT_NODISCARD auto GetGraph() const -> const MaterialGraph* override;

        auto Serialize( const filesystem::Path& filename ) const -> void override;
        auto Deserialize( const filesystem::Path& filename ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;
        auto Deserialize( filesystem::FileHandle file ) -> void override;

    private:
        AppearanceMaterialGraph mGraph{ MaterialGraphDomain::eTerrain };
        eastl::string mName{ "Terrain material" };
        mutable filesystem::Path mSourcePath{};
    };
}

#endif// MIKOTO_MATERIAL_TERRAIN_MATERIAL_HH
