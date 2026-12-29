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

#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_PARAMETER_COLLECTION_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_PARAMETER_COLLECTION_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/YamlParser.hh>

#include <Material/Graph/MaterialValue.hh>

namespace mikoto::material::graph {
    /** One named value of a collection: a Float ( scalar ) or a Float4 ( vector ). */
    struct CollectionEntry {
        eastl::string mName{};
        Value mValue{};

        MKT_NODISCARD auto operator==( const CollectionEntry &other ) const -> bool = default;
    };

    /** UE5's Material Parameter Collection: named values that every material using them
     * reads, changeable at run time without recompiling those materials.
     */
    struct ParameterCollection {
        static constexpr core::u32 kFormatVersion{ 1 };

        eastl::vector<CollectionEntry> mEntries{};

        MKT_NODISCARD auto Find( eastl::string_view name ) const -> const CollectionEntry *;
        MKT_NODISCARD auto Write() const -> yaml::Node;

        /** Nullopt when @p data is not a collection; malformed entries are skipped. */
        MKT_NODISCARD static auto Read( const yaml::Node &data ) -> eastl::optional<ParameterCollection>;

        MKT_NODISCARD auto operator==( const ParameterCollection &other ) const -> bool = default;
    };

    /** Whether a collection entry may hold values of @p type. */
    MKT_NODISCARD auto IsCollectionType( ValueType type ) -> bool;

    /** Finds a collection file by path; null when it cannot be loaded ( set by the asset registry ). */
    using CollectionResolver = eastl::function<const ParameterCollection *( eastl::string_view path )>;

    auto SetCollectionResolver( CollectionResolver resolver ) -> void;
    MKT_NODISCARD auto ResolveCollection( eastl::string_view path ) -> const ParameterCollection *;

    /** The value materials read: the run-time value when one is set, else the file's.
     * @return Nullopt when the collection or the entry does not exist.
     */
    MKT_NODISCARD auto GetCollectionValue( eastl::string_view path, eastl::string_view name ) -> eastl::optional<Value>;

    /** Sets a run-time value ( scripts, editor previews ) until cleared.
     * @return False when the entry does not exist or holds another type.
     */
    auto SetCollectionValue( eastl::string_view path, eastl::string_view name, const Value &value ) -> bool;

    /** Sets an entry from four floats for scripts: a scalar entry takes the first.
     * @return False when the entry does not exist.
     */
    auto SetCollectionFloats( eastl::string_view path, eastl::string_view name, const core::float4 &value ) -> bool;

    /** Drops an entry's run-time value; materials read the file's again. */
    auto ResetCollectionValue( eastl::string_view path, eastl::string_view name ) -> void;

    /** Drops every run-time value; materials read the files' values again. */
    auto ClearCollectionValues() -> void;

    /** Materials reading collections re-encode when this changes. Saving a collection file
     * calls NotifyCollectionsChanged so materials pick up the new defaults.
     */
    MKT_NODISCARD auto GetCollectionRevision() -> core::u64;
    auto NotifyCollectionsChanged() -> void;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_PARAMETER_COLLECTION_HH
