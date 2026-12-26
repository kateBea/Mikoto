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


#ifndef MIKOTO_BEHAVIOUR_MODULE_HH
#define MIKOTO_BEHAVIOUR_MODULE_HH

// The module side of native behaviours: the registry MikotoHeaderTool's generated code fills,
// and the C entry points the engine calls ( MikotoBehaviourAbi.hh ). Scripts include
// MikotoScript.hh, which includes this.

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <typeinfo>
#include <vector>

#include "MikotoBehaviourAbi.hh"
#include "MikotoCoroutine.hh"
#include "MikotoReflection.hh"
#include "MikotoRendering.hh"

namespace mikoto::script {

    /** The module's classes and live behaviours. */
    class BehaviourRegistry final {
    public:
        /** Registers a reflected class ( MikotoHeaderTool's generated code calls it once per class ). */
        template<ReflectedClass Class>
        static auto Add() -> bool {
            auto info{ std::make_unique<ClassInfo>( Reflection::Describe<Class>() ) };
            GetClasses().push_back( std::move( info ) );
            return true;
        }

        /** The table the engine reads; built once, after every class registered. */
        static auto GetModule() -> const scripting::abi::BehaviourModule * {
            static scripting::abi::BehaviourModule module{};
            static std::vector<scripting::abi::BehaviourClassEntry> entries{};
            static std::vector<std::string> schemas{};

            if ( module.mClasses != nullptr ) {
                return &module;
            }

            const auto &classes{ GetClasses() };
            schemas.reserve( classes.size() );

            for ( const auto &info: classes ) {
                if ( !info->mCreate && !info->mCreateAsset ) {
                    continue;
                }

                schemas.push_back( BuildSchema( *info ) );
                entries.push_back( {
                    .mName = info->mName.c_str(),
                    .mSchema = schemas.back().c_str(),
                    .mMessages = info->mMessages,
                    .mExecutionOrder = ReadNumber<std::int32_t>( info->mMetadata, "executionOrder" ),
                    .mExecuteInEditMode = static_cast<std::uint8_t>( ReadFlag( info->mMetadata, "executeInEditMode" ) ? 1 : 0 ),
                    .mContext = info.get(),
                    .mCreate = &Create,
                    .mDestroy = &Destroy,
                    .mSend = &Send,
                    .mSetFields = &SetFields,
                    .mCaptureFields = &CaptureFields,
                    .mInvoke = &Invoke,
                } );
            }

            module.mClassCount = static_cast<std::uint32_t>( entries.size() );
            module.mClasses = entries.data();
            module.mTick = &Tick;
            return &module;
        }

        static auto Find( std::uint64_t world, std::uint64_t actor, const std::type_info &type ) -> Behaviour * {
            for ( const auto *live: GetLive() ) {
                const auto &reference{ live->mObject->GetReference() };

                if ( reference.mWorld == world && reference.mActor == actor && *live->mClass->mType == type ) {
                    return live->mObject.get();
                }
            }

            return nullptr;
        }

        /** A concrete scriptable asset class, by the name its files save. */
        static auto FindAssetClass( std::string_view name ) -> const ClassInfo * {
            for ( const auto &info: GetClasses() ) {
                if ( info->mCreateAsset && info->mName == name ) {
                    return info.get();
                }
            }

            return nullptr;
        }

        static auto GetClassName( const std::type_info &type ) -> std::string {
            for ( const auto &info: GetClasses() ) {
                if ( *info->mType == type ) {
                    return info->mName;
                }
            }

            return {};
        }

    private:
        // [Internal types]

        /** One behaviour the engine holds; the void * of the C entry points. */
        struct LiveInstance {
            std::unique_ptr<Behaviour> mObject{};
            const ClassInfo *mClass{};
            std::vector<std::function<void()>> mPending{};
            std::string mCaptured{};
            std::string mResult{};
        };

    private:
        // [Internal usage]
        static auto GetClasses() -> std::vector<std::unique_ptr<ClassInfo>> & {
            static std::vector<std::unique_ptr<ClassInfo>> classes{};
            return classes;
        }

        static auto GetLive() -> std::vector<LiveInstance *> & {
            static std::vector<LiveInstance *> live{};
            return live;
        }

        template<typename Number>
        static auto ReadNumber( const json::Value &metadata, std::string_view key ) -> Number {
            const auto *value{ metadata.Find( key ) };
            return value ? value->As<Number>().value_or( Number{} ) : Number{};
        }

        static auto ReadFlag( const json::Value &metadata, std::string_view key ) -> bool {
            const auto *value{ metadata.Find( key ) };
            return value && value->AsBool();
        }

        // Nothing may throw across the C ABI: a script's exception becomes a Console error.
        static auto Report( const std::string &what ) -> void {
            try {
                Debug::LogError( what );
            }
            catch ( ... ) {
            }
        }

        // The class as BehaviourSchema.hh reads it; defaults come from a fresh, unbound instance.
        static auto BuildSchema( const ClassInfo &info ) -> std::string {
            const bool asset{ static_cast<bool>( info.mCreateAsset ) };
            auto schema{ json::Value::Object() };
            schema.Set( "kind", json::Value::String( info.mKind ) );
            schema.Set( "class", json::Value::String( info.mName ) );

            if ( asset ) {
                // As Lua's classes: a new file is "New <class>" unless FileName says otherwise.
                schema.Set( "fileName", json::Value::String( "New " + GetShortName( info.mName ) ) );
            }

            for ( const auto &[key, value]: info.mMetadata.GetMembers() ) {
                schema.Set( key, value );
            }

            std::unique_ptr<Behaviour> behaviour{};
            std::unique_ptr<ScriptableAsset> data{};
            const void *defaults{};

            try {
                if ( asset ) {
                    data.reset( info.mCreateAsset() );
                    defaults = data.get();
                }
                else {
                    behaviour.reset( info.mCreate() );
                    defaults = behaviour.get();
                }
            }
            catch ( const std::exception &error ) {
                Report( info.mName + ": its constructor failed: " + error.what() );
            }

            auto fields{ json::Value::Array() };

            for ( const auto &field: info.mFields ) {
                auto entry{ json::Value::Object() };
                entry.Set( "name", json::Value::String( field.mName ) );
                entry.Set( "type", json::Value::String( field.mType ) );
                entry.Set( "list", json::Value::Bool( field.mList ) );
                entry.Set( "reference", json::Value::String( field.mReference ) );

                if ( !field.mEnumNames.empty() ) {
                    auto names{ json::Value::Array() };

                    for ( const auto &name: field.mEnumNames ) {
                        names.Add( json::Value::String( name ) );
                    }

                    entry.Set( "enum", std::move( names ) );
                }

                if ( defaults ) {
                    entry.Set( "default", field.mWrite( defaults ) );
                }

                for ( const auto &[key, value]: field.mMetadata.GetMembers() ) {
                    entry.Set( key, value );
                }

                fields.Add( std::move( entry ) );
            }

            schema.Set( "fields", std::move( fields ) );
            schema.Set( "predicts", json::Value::Bool( info.mPredicts ) );
            auto calls{ json::Value::Array() };

            for ( const auto &function: info.mFunctions ) {
                if ( !ReadFlag( function.mMetadata, "server" ) && !ReadFlag( function.mMetadata, "client" ) ) {
                    continue;
                }

                auto entry{ json::Value::Object() };
                entry.Set( "name", json::Value::String( function.mName ) );

                for ( const auto &[key, value]: function.mMetadata.GetMembers() ) {
                    entry.Set( key, value );
                }

                calls.Add( std::move( entry ) );
            }

            schema.Set( "calls", std::move( calls ) );
            return schema.Write();
        }

        static auto ApplyFields( LiveInstance &live, const char *text ) -> void {
            const auto saved{ json::Value::Parse( text ? text : "{}" ) };

            if ( !saved || !saved->IsObject() ) {
                Report( live.mClass->mName + ": the saved fields are not valid JSON; using the defaults" );
                return;
            }

            FieldContext context{ .mWorld = live.mObject->GetReference().mWorld };

            for ( const auto &field: live.mClass->mFields ) {
                if ( const auto *value{ saved->Find( field.mName ) } ) {
                    field.mRead( live.mObject.get(), *value, context );
                }
            }

            live.mPending.insert( live.mPending.end(), context.mPending.begin(), context.mPending.end() );
        }

        static auto ResolvePending( LiveInstance &live ) -> void {
            auto pending{ std::move( live.mPending ) };
            live.mPending.clear();

            for ( const auto &resolve: pending ) {
                resolve();
            }
        }

        static auto Create( const scripting::abi::BehaviourClassEntry *entry, const scripting::abi::ActorRef *reference, const char *fields ) -> void * {
            const auto *info{ static_cast<const ClassInfo *>( entry->mContext ) };

            if ( !info->mCreate ) {
                Report( info->mName + " is a scriptable asset: create it from the Content Browser, not on an actor" );
                return nullptr;
            }

            try {
                auto live{ std::make_unique<LiveInstance>() };
                live->mObject.reset( info->mCreate() );
                live->mClass = info;
                BehaviourAccess::Bind( *live->mObject, *reference );
                ApplyFields( *live, fields );
                GetLive().push_back( live.get() );
                return live.release();
            }
            catch ( const std::exception &error ) {
                Report( info->mName + ": " + error.what() );
                return nullptr;
            }
        }

        static auto Destroy( void *instance ) -> void {
            auto *live{ static_cast<LiveInstance *>( instance ) };
            StopAllCoroutines( *live->mObject );
            RenderSchedule::EndOwner( *live->mObject );
            std::erase( GetLive(), live );

            try {
                delete live;
            }
            catch ( ... ) {
                Report( "a behaviour's destructor failed" );
            }
        }

        static auto Send( void *instance, std::uint32_t message, const void *argument ) -> void {
            auto &live{ *static_cast<LiveInstance *>( instance ) };

            try {
                // Every behaviour of the frame exists before the first message ( Awake ).
                ResolvePending( live );
                BehaviourAccess::Send( *live.mObject, static_cast<scripting::abi::BehaviourMessage>( message ), argument );
            }
            catch ( const std::exception &error ) {
                Report( live.mClass->mName + "." + scripting::abi::kBehaviourMessageNames[message] + ": " + error.what() );
            }
        }

        static auto SetFields( void *instance, const char *fields ) -> void {
            auto &live{ *static_cast<LiveInstance *>( instance ) };

            try {
                ApplyFields( live, fields );
                ResolvePending( live );
            }
            catch ( const std::exception &error ) {
                Report( live.mClass->mName + ": " + error.what() );
            }
        }

        static auto CaptureFields( void *instance ) -> const char * {
            auto &live{ *static_cast<LiveInstance *>( instance ) };
            auto fields{ json::Value::Object() };

            try {
                for ( const auto &field: live.mClass->mFields ) {
                    fields.Set( field.mName, field.mWrite( live.mObject.get() ) );
                }
            }
            catch ( const std::exception &error ) {
                Report( live.mClass->mName + ": " + error.what() );
            }

            live.mCaptured = fields.Write();
            return live.mCaptured.c_str();
        }

        // The engine's own two, or a function the class reflects.
        static auto Call( LiveInstance &live, std::string_view name, const json::Value &arguments ) -> std::optional<json::Value> {
            if ( auto *predicting{ dynamic_cast<PredictingBehaviour *>( live.mObject.get() ) } ) {
                if ( name == "ReadInput" ) {
                    return predicting->ReadInputValue();
                }

                if ( name == "Simulate" ) {
                    const auto &elements{ arguments.GetElements() };
                    const bool fits{ elements.size() == 2 && predicting->SimulateValue( elements[0], elements[1].As<float>().value_or( 0.0f ) ) };
                    return fits ? std::optional{ json::Value{} } : std::nullopt;
                }
            }

            FieldContext context{ .mWorld = live.mObject->GetReference().mWorld };

            for ( const auto &function: live.mClass->mFunctions ) {
                if ( function.mName == name ) {
                    return function.mInvoke( live.mObject.get(), arguments, context );
                }
            }

            return std::nullopt;
        }

        static auto Invoke( void *instance, const char *function, const char *arguments ) -> const char * {
            auto &live{ *static_cast<LiveInstance *>( instance ) };

            try {
                ResolvePending( live );
                const auto values{ json::Value::Parse( arguments ) };
                const auto result{ values && values->IsArray() ? Call( live, function, *values ) : std::nullopt };

                if ( !result ) {
                    return nullptr;
                }

                live.mResult = result->Write();
                return live.mResult.c_str();
            }
            catch ( const std::exception &error ) {
                Report( live.mClass->mName + "." + function + ": " + error.what() );
                return nullptr;
            }
        }

        static auto GetShortName( const std::string &name ) -> std::string {
            const auto separator{ name.rfind( ':' ) };
            return separator == std::string::npos ? name : name.substr( separator + 1 );
        }

        static auto Tick( std::uint64_t world, std::uint32_t tick ) -> std::int32_t {
            try {
                const bool ran{ CoroutineScheduler::Tick( world, static_cast<CoroutineTick>( tick ) ) };

                if ( static_cast<CoroutineTick>( tick ) == CoroutineTick::eEndOfFrame ) {
                    RenderSchedule::Tick( world, []( const std::string &message ) { Report( message ); } );
                }

                return ran ? 1 : 0;
            }
            catch ( const std::exception &error ) {
                Report( std::string{ "coroutines: " } + error.what() );
                return 0;
            }
        }
    };

    /** The module's loaded scriptable assets, one per file, kept until the module unloads ( a
     * hot reload loads them again ). Unity's ScriptableObject is shared the same way.
     */
    class AssetCache final {
    private:
        // [Internal constants]

        // ScriptableAssetFile.hh's format.
        static constexpr const char *kFileType{ "MikotoScriptableAsset" };
        static constexpr const char *kTypeKey{ "Type" };
        static constexpr const char *kClassKey{ "Class" };
        static constexpr const char *kFieldsKey{ "Fields" };

    public:
        static auto Load( const std::string &path ) -> const ScriptableAsset * {
            auto &assets{ GetAssets() };

            if ( const auto found{ assets.find( path ) }; found != assets.end() ) {
                return found->second.get();
            }

            const auto document{ ReadFile( path ) };

            if ( !document ) {
                return nullptr;
            }

            const auto *type{ document->Find( kTypeKey ) };
            const auto *name{ document->Find( kClassKey ) };

            if ( !type || !type->IsString() || type->AsString() != kFileType || !name || !name->IsString() ) {
                Debug::LogError( path + ": not a scriptable asset file" );
                return nullptr;
            }

            const auto *info{ BehaviourRegistry::FindAssetClass( name->AsString() ) };

            if ( !info ) {
                Debug::LogError( path + ": the module has no scriptable asset class " + name->AsString() );
                return nullptr;
            }

            // Cached before its fields load, so an asset that refers to itself finds this copy.
            auto &asset{ assets[path] };
            asset.reset( info->mCreateAsset() );
            asset->mAssetPath = path;

            if ( const auto *fields{ document->Find( kFieldsKey ) }; fields && fields->IsObject() ) {
                // Assets live outside every world: references to actors stay empty.
                FieldContext context{};

                for ( const auto &field: info->mFields ) {
                    if ( const auto *value{ fields->Find( field.mName ) } ) {
                        field.mRead( asset.get(), *value, context );
                    }
                }
            }

            return asset.get();
        }

    private:
        // [Internal usage]
        static auto GetAssets() -> std::map<std::string, std::unique_ptr<ScriptableAsset>> & {
            static std::map<std::string, std::unique_ptr<ScriptableAsset>> assets{};
            return assets;
        }

        // Paths cross the API as UTF-8.
        static auto ToPath( const std::string &text ) -> std::filesystem::path {
            return std::filesystem::path{ std::u8string{ text.begin(), text.end() } };
        }

        static auto ReadFile( const std::string &path ) -> std::optional<json::Value> {
            auto file{ ToPath( path ) };

            if ( file.is_relative() ) {
                file = ToPath( Application::GetProjectPath() ) / file;
            }

            std::ifstream stream{ file, std::ios::binary };

            if ( !stream ) {
                Debug::LogError( path + ": the scriptable asset could not be opened" );
                return std::nullopt;
            }

            const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
            auto document{ json::Value::Parse( text ) };

            if ( !document || !document->IsObject() ) {
                Debug::LogError( path + ": the scriptable asset is not valid JSON" );
                return std::nullopt;
            }

            return document;
        }
    };

    inline auto LoadScriptableAsset( const std::string &path ) -> const ScriptableAsset * {
        try {
            return AssetCache::Load( path );
        }
        catch ( const std::exception &error ) {
            Debug::LogError( path + ": " + error.what() );
            return nullptr;
        }
    }

    inline auto FindBehaviour( std::uint64_t world, std::uint64_t actor, const std::type_info &type ) -> Behaviour * {
        return BehaviourRegistry::Find( world, actor, type );
    }

    inline auto GetBehaviourClassName( const std::type_info &type ) -> std::string {
        return BehaviourRegistry::GetClassName( type );
    }

    /** The actor's behaviour of class T, or null ( C#'s GetComponent<T> for native behaviours ).
     * The pointer is valid until the behaviour is destroyed; look it up again rather than keep it
     * across frames when the other behaviour can go.
     */
    template<typename T>
    auto GetBehaviour( const Object &object ) -> T * {
        const auto &reference{ object.GetReference() };
        return static_cast<T *>( FindBehaviour( reference.mWorld, reference.mActor, typeid( T ) ) );
    }

    /** Gives the actor a behaviour of class T unless it has one, and returns it with its Awake and
     * OnEnable run ( C#'s AddComponent<T> for native behaviours ); null when it could not be made.
     */
    template<typename T>
    auto AddBehaviour( const Actor &actor ) -> T * {
        if ( auto *existing{ GetBehaviour<T>( actor ) } ) {
            return existing;
        }

        return actor.AddBehaviour( GetBehaviourClassName( typeid( T ) ), BehaviourLanguage::eCpp ) ? GetBehaviour<T>( actor ) : nullptr;
    }

    /** Runs a ServerCall of @p behaviour on the server: `CallServer( *this, "Use", 3 )`. On the server itself it runs at once. */
    template<typename... Arguments>
    auto CallServer( const Behaviour &behaviour, const std::string &function, const Arguments &...arguments ) -> void {
        behaviour.SendServerCall( function, WriteArguments( arguments... ) );
    }

    /** Runs a ClientCall of @p behaviour on the machine of every player who has its actor; only the server can. */
    template<typename... Arguments>
    auto CallClients( const Behaviour &behaviour, const std::string &function, const Arguments &...arguments ) -> void {
        behaviour.SendClientCall( 0, function, WriteArguments( arguments... ) );
    }

    /** The same, for one player. */
    template<typename... Arguments>
    auto CallPlayer( const Behaviour &behaviour, int player, const std::string &function, const Arguments &...arguments ) -> void {
        behaviour.SendClientCall( player, function, WriteArguments( arguments... ) );
    }

    /** The Game Instance as T, or null when the project's class is another ( Unreal's
     * GetGameInstance<T>() ).
     */
    template<typename T>
        requires std::is_base_of_v<GameInstance, T>
    auto GetGameInstance() -> T * {
        const auto actor{ Game::GetInstanceActor() };
        return actor ? GetBehaviour<T>( *actor ) : nullptr;
    }

    /** The game instance subsystem of class T, or null. */
    template<typename T>
        requires std::is_base_of_v<GameInstanceSubsystem, T>
    auto GetSubsystem() -> T * {
        const auto actor{ Game::GetInstanceActor() };
        return actor ? GetBehaviour<T>( *actor ) : nullptr;
    }

    /** The level's GameMode, GameState or world subsystem of class T, or null. */
    template<typename T>
        requires( std::is_base_of_v<GameMode, T> || std::is_base_of_v<GameState, T> || std::is_base_of_v<WorldSubsystem, T> )
    auto GetLevelObject() -> T * {
        const auto actor{ Game::GetLevelActor() };
        return actor ? GetBehaviour<T>( *actor ) : nullptr;
    }

}// namespace mikoto::script

/** The module's export; MikotoHeaderTool writes it once, in the generated source. */
#define MKT_BEHAVIOUR_MODULE()                                                                                                       \
    MKT_MODULE_EXPORT auto MikotoGetBehaviourModule( const ::mikoto::scripting::abi::ScriptApi *api )                              \
        -> const ::mikoto::scripting::abi::BehaviourModule * {                                                                      \
        ::mikoto::script::gScriptApi = api;                                                                                          \
        return ::mikoto::script::BehaviourRegistry::GetModule();                                                                    \
    }

#endif// MIKOTO_BEHAVIOUR_MODULE_HH
