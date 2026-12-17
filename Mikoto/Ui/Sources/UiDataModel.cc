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

#include <EASTL/algorithm.h>

#include <RmlUi/Core/Event.h>

#include <Core/Profiler.hh>

#include <Ui/UiDataModel.hh>

namespace mikoto::ui {

    using namespace mikoto::core;

    // A record's field or a variable: the Variant itself.
    class UiValueDefinition final : public Rml::VariableDefinition {
    public:
        UiValueDefinition()
            : VariableDefinition{ Rml::DataVariableType::Scalar } {
        }

        auto Get( void *ptr, Rml::Variant &variant ) -> bool override {
            variant = *static_cast<const Rml::Variant *>( ptr );
            return true;
        }

        auto Set( void *ptr, const Rml::Variant &variant ) -> bool override {
            *static_cast<Rml::Variant *>( ptr ) = variant;
            return true;
        }
    };

    // A list's record: item.field reads a field, an unset field reads as empty.
    class UiRecordDefinition final : public Rml::VariableDefinition {
    public:
        explicit UiRecordDefinition( UiValueDefinition &value )
            : VariableDefinition{ Rml::DataVariableType::Struct }, mValue{ value } {
        }

        auto Child( void *ptr, const Rml::DataAddressEntry &address ) -> Rml::DataVariable override {
            auto &record{ *static_cast<UiDataRecord *>( ptr ) };
            auto &field{ record.mFields[eastl::string{ address.name.c_str() }] };
            return Rml::DataVariable{ &mValue, &field };
        }

    private:
        UiValueDefinition &mValue;
    };

    // A list: data-for walks its records by index.
    class UiListDefinition final : public Rml::VariableDefinition {
    public:
        explicit UiListDefinition( UiRecordDefinition &record )
            : VariableDefinition{ Rml::DataVariableType::Array }, mRecord{ record } {
        }

        auto Size( void *ptr ) -> int override {
            return static_cast<int>( static_cast<UiDataList *>( ptr )->mRecords.size() );
        }

        auto Child( void *ptr, const Rml::DataAddressEntry &address ) -> Rml::DataVariable override {
            auto &list{ *static_cast<UiDataList *>( ptr ) };

            if ( address.index < 0 || static_cast<usize>( address.index ) >= list.mRecords.size() ) {
                return {};
            }

            return Rml::DataVariable{ &mRecord, &list.mRecords[static_cast<usize>( address.index )] };
        }

    private:
        UiRecordDefinition &mRecord;
    };

    // The definitions hold no state: one set serves every model.
    static UiValueDefinition gValueDefinition{};
    static UiRecordDefinition gRecordDefinition{ gValueDefinition };
    static UiListDefinition gListDefinition{ gRecordDefinition };

    // Arguments of a data-event call, as text: "3", "a,b".
    static auto JoinArguments( const Rml::VariantList &arguments ) -> eastl::string {
        eastl::string joined{};

        for ( const auto &argument: arguments ) {
            if ( !joined.empty() ) {
                joined += ',';
            }

            joined += argument.Get<Rml::String>().c_str();
        }

        return joined;
    }

    auto UiDataModel::Bind( Rml::DataModelConstructor constructor, const eastl::vector<eastl::string> &variables,
        const eastl::vector<eastl::string> &lists, const eastl::vector<eastl::string> &events ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !constructor ) {
            return;
        }

        // Through functions, not addresses: the values' map may grow when scripts set new names.
        for ( const auto &variable: variables ) {
            mValues.try_emplace( variable );

            constructor.BindFunc( Rml::String{ variable.c_str() },
                [this, variable]( Rml::Variant &value ) {
                    if ( const auto found{ mValues.find( variable ) }; found != mValues.end() ) {
                        value = found->second;
                    }
                },
                [this, variable]( const Rml::Variant &value ) {
                    mValues[variable] = value;
                } );
        }

        for ( const auto &list: lists ) {
            auto &storage{ mLists[list] };

            if ( !storage ) {
                storage = eastl::make_unique<UiDataList>();
            }

            constructor.BindCustomDataVariable( Rml::String{ list.c_str() }, Rml::DataVariable{ &gListDefinition, storage.get() } );
        }

        for ( const auto &event: events ) {
            constructor.BindEventCallback( Rml::String{ event.c_str() },
                [this, event]( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &arguments ) {
                    if ( mEvents.size() >= kUiMaxQueuedEvents ) {
                        mEvents.pop_front();
                    }

                    mEvents.push_back( QueuedEvent{ .mName = event, .mArgument = JoinArguments( arguments ) } );
                } );
        }

        mHandle = constructor.GetModelHandle();
        mAllDirty = true;
    }

    auto UiDataModel::SetValue( const eastl::string_view name, Rml::Variant value ) -> void {
        auto &stored{ mValues[eastl::string{ name }] };

        if ( stored == value ) {
            return;
        }

        stored = eastl::move( value );
        mDirty.emplace_back( name );
    }

    auto UiDataModel::GetValue( const eastl::string_view name ) const -> const Rml::Variant * {
        const auto found{ mValues.find( eastl::string{ name } ) };
        return found != mValues.end() ? &found->second : nullptr;
    }

    auto UiDataModel::SetListCount( const eastl::string_view list, const u32 count ) -> void {
        auto &storage{ mLists[eastl::string{ list }] };

        if ( !storage ) {
            storage = eastl::make_unique<UiDataList>();
        }

        if ( storage->mRecords.size() != count ) {
            storage->mRecords.resize( count );
            mDirty.emplace_back( list );
        }
    }

    auto UiDataModel::GetListCount( const eastl::string_view list ) const -> u32 {
        const auto found{ mLists.find( eastl::string{ list } ) };
        return found != mLists.end() && found->second ? as<u32>( found->second->mRecords.size() ) : 0u;
    }

    auto UiDataModel::SetListValue( const eastl::string_view list, const u32 index, const eastl::string_view field, Rml::Variant value ) -> void {
        const auto found{ mLists.find( eastl::string{ list } ) };

        if ( found == mLists.end() || !found->second || index >= found->second->mRecords.size() ) {
            return;
        }

        auto &stored{ found->second->mRecords[index].mFields[eastl::string{ field }] };

        if ( stored == value ) {
            return;
        }

        stored = eastl::move( value );
        mDirty.emplace_back( list );
    }

    auto UiDataModel::GetListValue( const eastl::string_view list, const u32 index, const eastl::string_view field ) const -> const Rml::Variant * {
        const auto found{ mLists.find( eastl::string{ list } ) };

        if ( found == mLists.end() || !found->second || index >= found->second->mRecords.size() ) {
            return nullptr;
        }

        const auto &fields{ found->second->mRecords[index].mFields };
        const auto value{ fields.find( eastl::string{ field } ) };
        return value != fields.end() ? &value->second : nullptr;
    }

    auto UiDataModel::TakeEvent( const eastl::string_view name ) -> bool {
        const auto found{ eastl::find_if( mEvents.begin(), mEvents.end(), [name]( const QueuedEvent &event ) {
            return eastl::string_view{ event.mName } == name;
        } ) };

        if ( found == mEvents.end() ) {
            return false;
        }

        mEventArgument = found->mArgument;
        mEvents.erase( found );
        return true;
    }

    auto UiDataModel::Flush() -> void {
        if ( !mHandle ) {
            mDirty.clear();
            return;
        }

        if ( mAllDirty ) {
            mHandle.DirtyAllVariables();
            mAllDirty = false;
        }
        else {
            for ( const auto &name: mDirty ) {
                mHandle.DirtyVariable( Rml::String{ name.c_str() } );
            }
        }

        mDirty.clear();
    }

    auto UiDataModel::Unbind() -> void {
        mHandle = {};
        mEvents.clear();
    }

}// namespace mikoto::ui
