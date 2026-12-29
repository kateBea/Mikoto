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

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>

#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>

#include <Material/Graph/MaterialParameterCollection.hh>

namespace mikoto::material::graph {
    // Run-time values by "<path>\n<name>"; paths cannot hold a newline.
    struct CollectionState {
        std::mutex mMutex{};
        CollectionResolver mResolver{};
        ankerl::unordered_dense::map<eastl::string, Value> mValues{};
        std::atomic<core::u64> mRevision{ 1 };
    };

    static auto GetState() -> CollectionState & {
        static CollectionState state{};
        return state;
    }

    // Materials hold resolved paths and scripts pass project paths, so both key by the absolute path.
    MKT_NODISCARD static auto MakeKey( eastl::string_view path, eastl::string_view name ) -> eastl::string {
        eastl::string key{ path };

        if ( !path.empty() ) {
            std::error_code error{};
            const auto absolute{ std::filesystem::absolute( std::filesystem::path{ std::string{ path.data(), path.size() } }, error ) };

            if ( !error ) {
                key = absolute.lexically_normal().generic_string().c_str();
            }
        }

        key += '\n';
        key.append( name.data(), name.size() );
        return key;
    }

    auto IsCollectionType( ValueType type ) -> bool {
        return type == ValueType::eFloat || type == ValueType::eFloat4;
    }

    auto ParameterCollection::Find( eastl::string_view name ) const -> const CollectionEntry * {
        const auto found{ eastl::find_if( mEntries.begin(), mEntries.end(), [name]( const CollectionEntry &entry ) {
            return entry.mName == name;
        } ) };

        return found != mEntries.end() ? &*found : nullptr;
    }

    auto ParameterCollection::Write() const -> yaml::Node {
        yaml::Node data{};
        data["Version"] = kFormatVersion;
        data["Collection"] = true;

        for ( const auto &entry: mEntries ) {
            yaml::Node written{};
            written["Name"] = std::string{ entry.mName.c_str() };
            written["Type"] = std::string{ GetTypeName( entry.mValue.mType ).data(), GetTypeName( entry.mValue.mType ).size() };
            written["Value"] = WriteValue( entry.mValue );
            data["Entries"].push_back( written );
        }

        return data;
    }

    auto ParameterCollection::Read( const yaml::Node &data ) -> eastl::optional<ParameterCollection> {
        if ( !data.IsMap() || !data["Collection"].as<bool>( false ) ) {
            return eastl::nullopt;
        }

        ParameterCollection collection{};

        for ( const auto &entry: data["Entries"] ) {
            const auto type{ ParseType( entry["Type"].as<std::string>( "" ).c_str() ) };
            const auto value{ ReadValue( entry["Value"], type ) };
            const eastl::string name{ entry["Name"].as<std::string>( "" ).c_str() };

            if ( value && IsCollectionType( type ) && !name.empty() && !collection.Find( name ) ) {
                collection.mEntries.push_back( { .mName = name, .mValue = *value } );
            }
        }

        return collection;
    }

    auto SetCollectionResolver( CollectionResolver resolver ) -> void {
        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        state.mResolver = eastl::move( resolver );
        state.mRevision.fetch_add( 1 );
    }

    auto ResolveCollection( eastl::string_view path ) -> const ParameterCollection * {
        auto &state{ GetState() };
        CollectionResolver resolver{};
        {
            const std::lock_guard lock{ state.mMutex };
            resolver = state.mResolver;
        }

        return resolver ? resolver( path ) : nullptr;
    }

    auto GetCollectionValue( eastl::string_view path, eastl::string_view name ) -> eastl::optional<Value> {
        const auto *collection{ ResolveCollection( path ) };
        const auto *entry{ collection ? collection->Find( name ) : nullptr };

        if ( !entry ) {
            return eastl::nullopt;
        }

        auto &state{ GetState() };
        const std::lock_guard lock{ state.mMutex };
        const auto found{ state.mValues.find( MakeKey( path, name ) ) };
        return found != state.mValues.end() ? found->second : entry->mValue;
    }

    auto SetCollectionValue( eastl::string_view path, eastl::string_view name, const Value &value ) -> bool {
        const auto *collection{ ResolveCollection( path ) };
        const auto *entry{ collection ? collection->Find( name ) : nullptr };

        if ( !entry || entry->mValue.mType != value.mType ) {
            return false;
        }

        auto &state{ GetState() };
        {
            const std::lock_guard lock{ state.mMutex };
            state.mValues[MakeKey( path, name )] = value;
        }

        state.mRevision.fetch_add( 1 );
        return true;
    }

    auto SetCollectionFloats( eastl::string_view path, eastl::string_view name, const core::float4 &value ) -> bool {
        const auto *collection{ ResolveCollection( path ) };
        const auto *entry{ collection ? collection->Find( name ) : nullptr };

        if ( !entry ) {
            return false;
        }

        return SetCollectionValue( path, name, entry->mValue.mType == ValueType::eFloat ? Value::Float( value.x ) : Value::Vector( 4, value ) );
    }

    auto ResetCollectionValue( eastl::string_view path, eastl::string_view name ) -> void {
        auto &state{ GetState() };
        core::usize dropped{};
        {
            const std::lock_guard lock{ state.mMutex };
            dropped = state.mValues.erase( MakeKey( path, name ) );
        }

        if ( dropped > 0 ) {
            state.mRevision.fetch_add( 1 );
        }
    }

    auto ClearCollectionValues() -> void {
        auto &state{ GetState() };
        {
            const std::lock_guard lock{ state.mMutex };
            state.mValues.clear();
        }

        state.mRevision.fetch_add( 1 );
    }

    auto GetCollectionRevision() -> core::u64 {
        return GetState().mRevision.load();
    }

    auto NotifyCollectionsChanged() -> void {
        GetState().mRevision.fetch_add( 1 );
    }
}// namespace mikoto::material::graph
