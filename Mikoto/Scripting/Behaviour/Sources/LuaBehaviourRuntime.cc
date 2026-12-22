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

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <EASTL/array.h>
#include <EASTL/numeric_limits.h>
#include <EASTL/sort.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <ankerl/unordered_dense.h>

#include <fmt/format.h>

#include <nlohmann/json.hpp>

#include <sol/sol.hpp>

#include <yaml-cpp/yaml.h>

#include <Engine/RuntimeConsole.hh>

#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/LuaBehaviourRuntime.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>
#include <Scripting/ScriptGraph.hh>

#include "LuaScriptApi.g.hh"

namespace mikoto::scripting {

    // What a class table may declare besides its message functions.
    static constexpr const char *kPropertiesKey{ "Properties" };
    static constexpr const char *kExecutionOrderKey{ "ExecutionOrder" };
    static constexpr const char *kExecuteInEditModeKey{ "ExecuteInEditMode" };

    // The raw field of an instance table that holds its engine Behaviour.
    static constexpr const char *kHandleKey{ "__behaviour" };

    // The raw field holding the behaviour's name ( its file name without the extension ).
    static constexpr const char *kNameKey{ "__name" };

    // A registry table: actor id → array of that actor's instance tables, for GetBehaviour.
    static constexpr const char *kActorBehavioursKey{ "MikotoActorBehaviours" };

    static auto GetActorBehaviours( sol::state_view lua ) -> sol::table {
        auto registry{ lua.registry() };
        auto table{ registry.get<sol::optional<sol::table>>( kActorBehavioursKey ) };

        if ( !table ) {
            table = lua.create_table();
            registry[kActorBehavioursKey] = *table;
        }

        return *table;
    }

    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // An instance reads its class first, then the methods every behaviour has ( StartCoroutine ),
    // then the engine's Behaviour ( Enabled, Actor, Transform ). Writes go to the Behaviour when
    // it has that member, else to the instance.
    static constexpr const char *kMetatableFactory{ R"lua(
        local class, handleKey = ...
        local base = MikotoBehaviourBase
        return {
            __index = function( self, key )
                local value = class[key]
                if value ~= nil then
                    return value
                end
                value = base[key]
                if value ~= nil then
                    return value
                end
                return rawget( self, handleKey )[key]
            end,
            __newindex = function( self, key, value )
                local handle = rawget( self, handleKey )
                if handle[key] ~= nil then
                    handle[key] = value
                else
                    rawset( self, key, value )
                end
            end,
        }
    )lua" };

    // GetComponent for a saved reference: an engine component by its type name, else a behaviour.
    static constexpr const char *kFindComponent{ R"lua(
        return function( actor, name )
            return actor:GetComponent( name ) or actor:GetBehaviour( name )
        end
    )lua" };

    // Coroutines in Lua itself ( Unity's coroutines with Lua's own ): a routine yields nothing for
    // the next frame, or a wait object. The engine calls MikotoTickCoroutines at each
    // BehaviourTick ( 0 after Update, 1 after FixedUpdate, 2 at the end of the frame ).
    static constexpr const char *kCoroutineScheduler{ R"lua(
        local AFTER_UPDATE, AFTER_FIXED_UPDATE, END_OF_FRAME = 0, 1, 2
        local routines = {}

        function WaitForSeconds( seconds ) return { wait = "seconds", wake = Time.Elapsed + seconds } end
        function WaitForSecondsRealtime( seconds ) return { wait = "realtime", wake = Time.UnscaledElapsed + seconds } end
        function WaitForFixedUpdate() return { wait = "fixed" } end
        function WaitForEndOfFrame() return { wait = "endOfFrame" } end
        function WaitUntil( condition ) return { wait = "until", condition = condition } end
        function WaitWhile( condition ) return { wait = "while", condition = condition } end

        local function isReady( routine, tick )
            -- What waits for Update resumes in a later frame, as Unity's yield return null does.
            if tick == AFTER_UPDATE and Time.FrameCount <= routine.frame then return false end
            local wait = routine.waiting
            if type( wait ) ~= "table" then return tick == AFTER_UPDATE end
            local kind = wait.wait
            if kind == "seconds" then return tick == AFTER_UPDATE and Time.Elapsed >= wait.wake end
            if kind == "realtime" then return tick == AFTER_UPDATE and Time.UnscaledElapsed >= wait.wake end
            if kind == "fixed" then return tick == AFTER_FIXED_UPDATE end
            if kind == "endOfFrame" then return tick == END_OF_FRAME end
            if kind == "until" then return tick == AFTER_UPDATE and wait.condition() end
            if kind == "while" then return tick == AFTER_UPDATE and not wait.condition() end
            if kind == "coroutine" then return wait.done end
            return tick == AFTER_UPDATE
        end

        local function finish( routine )
            routine.done = true
            routine.handle.done = true
        end

        local function advance( routine, ... )
            local ok, result = coroutine.resume( routine.thread, ... )
            if not ok then
                finish( routine )
                Debug.LogError( "coroutine: " .. tostring( result ) )
            elseif coroutine.status( routine.thread ) == "dead" then
                finish( routine )
            else
                routine.waiting = result
                routine.frame = Time.FrameCount
            end
        end

        local function start( owner, routineFunction, ... )
            local handle = { wait = "coroutine", done = false }
            local routine = { thread = coroutine.create( routineFunction ), owner = owner, handle = handle, frame = -1 }
            routines[#routines + 1] = routine
            advance( routine, owner, ... )
            return handle
        end

        -- A deactivated actor's coroutines stop, as in Unity; disabling only the behaviour does not.
        local function ownerActive( owner )
            local ok, active = pcall( function() return owner.Actor.ActiveInHierarchy end )
            return ok and active
        end

        function MikotoTickCoroutines( tick )
            local ran = false
            local snapshot = { table.unpack( routines ) }
            for _, routine in ipairs( snapshot ) do
                if not routine.done then
                    if not ownerActive( routine.owner ) then
                        finish( routine )
                    elseif isReady( routine, tick ) then
                        advance( routine )
                        ran = true
                    end
                end
            end
            local alive = {}
            for _, routine in ipairs( routines ) do
                if not routine.done then alive[#alive + 1] = routine end
            end
            routines = alive
            return ran
        end

        function MikotoStopAllCoroutines( owner )
            for _, routine in ipairs( routines ) do
                if routine.owner == owner then finish( routine ) end
            end
        end

        MikotoBehaviourBase = {
            StartCoroutine = function( self, routineFunction, ... ) return start( self, routineFunction, ... ) end,
            StopCoroutine = function( self, handle )
                for _, routine in ipairs( routines ) do
                    if routine.handle == handle then finish( routine ) end
                end
            end,
            StopAllCoroutines = function( self ) MikotoStopAllCoroutines( self ) end,
        }
    )lua" };

    using LuaMessages = eastl::array<sol::protected_function, abi::kBehaviourMessageCount>;

    struct LuaClass {
        sol::table mTable{};
        sol::table mMetatable{};
        LuaMessages mMessages{};
        BehaviourClassInfo mInfo{};
        BehaviourSchema mSchema{};

        // The file's write time when it loaded, for hot reload.
        std::filesystem::file_time_type mWritten{};
    };

    // Members go in reverse: classes, assets and their references before the state.
    struct LuaSession {
        sol::state mState{};
        core::u64 mWorld{};

        // The editor's metadata state reads every Lua file of the project, including ones that
        // are not classes: it stays quiet about them.
        bool mReportErrors{ true };

        sol::protected_function mMetatableFactory{};
        sol::protected_function mFindComponent{};

        // By absolute path; an empty entry is a file that failed to load ( until the session ends ).
        // Boxed, so instances can keep their class while other classes load.
        ankerl::unordered_dense::map<std::string, eastl::unique_ptr<LuaClass>> mClasses{};

        // Scriptable assets by absolute path, loaded once per session; nil for a file that failed.
        ankerl::unordered_dense::map<std::string, sol::object> mAssets{};

        // Classes replaced by hot reload, kept while instances of them may still run.
        eastl::vector<eastl::unique_ptr<LuaClass>> mRetired{};
    };

    /** A class file as the editor last read it ( ListClasses ), kept until the file changes. */
    struct LuaClassList {
        std::filesystem::file_time_type mWritten{};
        eastl::vector<BehaviourSchema> mClasses{};
    };

    struct LuaSessions {
        ankerl::unordered_dense::map<const scene::World *, eastl::unique_ptr<LuaSession>> mByWorld{};

        // Classes are described for the editor in a state of their own, outside any world.
        eastl::unique_ptr<LuaSession> mMetadata{};
        ankerl::unordered_dense::map<std::string, LuaClassList> mClassLists{};

        core::u64 mGeneration{};
    };

    static auto Report( engine::ConsoleLogLevel level, const std::string &message ) -> void {
        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            console->AddLog( level, message.c_str(), kConsoleCategory );
        }
    }

    // Values as Lua's tostring writes them, separated by tabs, as print joins its arguments.
    template<typename Values>
    static auto JoinValues( sol::state_view lua, const Values &values ) -> std::string {
        const sol::protected_function toString{ lua["tostring"] };
        std::string line{};

        for ( const auto &value: values ) {
            const sol::protected_function_result text{ toString( value ) };
            line += ( line.empty() ? "" : "\t" ) + ( text.valid() ? text.get<std::string>() : std::string{ "?" } );
        }

        return line;
    }

    // print writes to the Console, as Debug.Log does.
    static auto Print( sol::variadic_args arguments, sol::this_state state ) -> void {
        Report( engine::ConsoleLogLevel::eInfo, JoinValues( sol::state_view{ state }, arguments ) );
    }

    /** A component reference waiting for its behaviour to exist: target[key] = the actor's
     * component named mComponent, set before the instance's first message ( as in C# ).
     */
    struct LuaReference {
        sol::table mTarget{};
        sol::object mKey{};
        api::LuaActor mActor{};
        std::string mComponent{};
    };

    using LuaReferences = eastl::vector<LuaReference>;

    static auto ResolveReferences( LuaSession &session, LuaReferences &references ) -> void {
        for ( auto &reference: references ) {
            const sol::protected_function_result found{ session.mFindComponent( reference.mActor, reference.mComponent ) };

            if ( found.valid() ) {
                reference.mTarget[reference.mKey] = found.get<sol::object>();
            }
        }

        references.clear();
    }

    static auto ApplyFields( LuaSession &session, const LuaClass &luaClass, sol::table &self, eastl::string_view fields, const std::string &owner, LuaReferences &references ) -> void;
    static auto DefaultJson( const BehaviourField &field, const sol::object &value ) -> nlohmann::json;

    class LuaBehaviourInstance final : public IBehaviourInstance {
    public:
        LuaBehaviourInstance( LuaSession &session, sol::table self, const LuaClass &luaClass, std::string name, core::u64 actor, LuaReferences references )
            : mSession{ session }, mClass{ &luaClass }, mSelf{ std::move( self ) }, mMessages{ luaClass.mMessages }, mName{ std::move( name ) }, mActor{ actor }, mReferences{ eastl::move( references ) } {
            auto behaviours{ GetActorBehaviours( mSelf.lua_state() ) };
            auto list{ behaviours.get<sol::optional<sol::table>>( mActor ) };

            if ( !list ) {
                list = sol::state_view{ mSelf.lua_state() }.create_table();
                behaviours[mActor] = *list;
            }

            list->add( mSelf );
        }

        LuaBehaviourInstance( const LuaBehaviourInstance & ) = delete;

        auto operator=( const LuaBehaviourInstance & ) -> LuaBehaviourInstance & = delete;

        auto CaptureFields() -> eastl::optional<eastl::string> override {
            auto fields{ nlohmann::json::object() };

            for ( const auto &field: mClass->mSchema.mFields ) {
                fields[field.mName.c_str()] = DefaultJson( field, mSelf.raw_get<sol::object>( field.mName.c_str() ) );
            }

            return eastl::string{ fields.dump().c_str() };
        }

        // Values the Inspector changed in Play; their references exist by now.
        auto SetFields( eastl::string_view fields ) -> void override {
            LuaReferences references{};
            ApplyFields( mSession, *mClass, mSelf, fields, mName, references );
            ResolveReferences( mSession, references );
        }

        auto Send( BehaviourMessage message, const void *argument ) -> void override {
            // Every behaviour of the frame exists before the first message ( Awake ).
            if ( !mReferences.empty() ) {
                ResolveReferences( mSession, mReferences );
            }

            const auto &function{ mMessages[GetMessageIndex( message )] };

            if ( !function.valid() ) {
                return;
            }

            if ( argument ) {
                Check( function( mSelf, api::MakeBehaviourMessageArgument( mSelf.lua_state(), message, argument ) ) );
            }
            else {
                Check( function( mSelf ) );
            }
        }

        // Stops its coroutines and leaves the actor's list, so GetBehaviour never returns a
        // destroyed behaviour.
        ~LuaBehaviourInstance() override {
            const sol::state_view lua{ mSelf.lua_state() };

            if ( const auto stop{ lua.get<sol::optional<sol::protected_function>>( "MikotoStopAllCoroutines" ) } ) {
                ( void )( *stop )( mSelf );
            }

            auto behaviours{ GetActorBehaviours( mSelf.lua_state() ) };
            auto list{ behaviours.get<sol::optional<sol::table>>( mActor ) };

            if ( !list ) {
                return;
            }

            const auto count{ list->size() };

            for ( std::size_t index{ 1 }; index <= count; ++index ) {
                if ( list->get<sol::table>( index ) == mSelf ) {
                    sol::state_view{ mSelf.lua_state() }["table"]["remove"]( *list, index );
                    break;
                }
            }

            if ( list->size() == 0 ) {
                behaviours[mActor] = sol::lua_nil;
            }
        }

    private:
        // [Internal usage]
        auto Check( const sol::protected_function_result &result ) const -> void {
            if ( !result.valid() ) {
                const auto error{ result.get<sol::error>() };
                Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", mName, error.what() ) );
            }
        }

    private:
        LuaSession &mSession;
        const LuaClass *mClass{};
        sol::table mSelf{};
        LuaMessages mMessages{};
        std::string mName{};
        core::u64 mActor{};
        LuaReferences mReferences{};
    };

    // What a class table may declare besides its messages and properties ( see the header ).
    static constexpr const char *kKindKey{ "Kind" };
    static constexpr const char *kMenuKey{ "Menu" };
    static constexpr const char *kFileNameKey{ "FileName" };
    static constexpr const char *kRequireComponentKey{ "RequireComponent" };
    static constexpr const char *kDisallowMultipleKey{ "DisallowMultiple" };
    static constexpr const char *kOnEnableKey{ "OnEnable" };

    // What a property descriptor may declare.
    static constexpr const char *kDefaultKey{ "Default" };
    static constexpr const char *kTypeKey{ "Type" };
    static constexpr const char *kOfKey{ "Of" };
    static constexpr const char *kValuesKey{ "Values" };
    static constexpr const char *kListKey{ "List" };
    static constexpr const char *kHeaderKey{ "Header" };
    static constexpr const char *kTooltipKey{ "Tooltip" };
    static constexpr const char *kRangeKey{ "Range" };
    static constexpr const char *kMinKey{ "Min" };
    static constexpr const char *kLinesKey{ "Lines" };
    static constexpr const char *kHiddenKey{ "Hidden" };
    static constexpr const char *kOrderKey{ "Order" };

    // Properties without an Order come after those with one, by name.
    static constexpr core::i32 kUnorderedProperty{ eastl::numeric_limits<core::i32>::max() };

    static auto IsDescriptor( const sol::object &value ) -> bool {
        if ( !value.is<sol::table>() ) {
            return false;
        }

        const auto table{ value.as<sol::table>() };
        return table[kDefaultKey].valid() || table[kTypeKey].valid();
    }

    // The field type a default value implies; Float for anything else.
    static auto InferFieldType( const sol::object &value ) -> BehaviourFieldType {
        switch ( value.get_type() ) {
            case sol::type::boolean: return BehaviourFieldType::eBool;
            case sol::type::string: return BehaviourFieldType::eString;
            case sol::type::number: {
                const sol::state_view lua{ value.lua_state() };
                // get<> rather than brace-initialization: MSVC finds the function result ambiguous.
                const auto subtype{ lua["math"]["type"]( value ).get<std::string>() };
                return subtype == "integer" ? BehaviourFieldType::eInt : BehaviourFieldType::eFloat;
            }
            default: break;
        }

        if ( value.is<abi::Vector2>() ) {
            return BehaviourFieldType::eVector2;
        }

        if ( value.is<abi::Vector3>() ) {
            return BehaviourFieldType::eVector3;
        }

        if ( value.is<abi::Vector4>() ) {
            return BehaviourFieldType::eVector4;
        }

        if ( value.is<abi::Quaternion>() ) {
            return BehaviourFieldType::eQuaternion;
        }

        if ( value.is<abi::Color>() ) {
            return BehaviourFieldType::eColor;
        }

        return BehaviourFieldType::eFloat;
    }

    template<typename Value, typename... Members>
    static auto VectorJson( const sol::object &value, Members... members ) -> nlohmann::json {
        const auto vector{ value.is<Value>() ? value.as<Value>() : Value{} };
        return nlohmann::json::array( { ( vector.*members )... } );
    }

    // The actor an actor, component or behaviour value belongs to; 0 for anything else.
    static auto GetReferenceId( const sol::object &value ) -> core::u64 {
        if ( value.is<api::LuaActor>() ) {
            return value.as<api::LuaActor>().mReference.mActor;
        }

        sol::object actor{};

        // Components are usertypes, behaviours tables; both answer .Actor.
        if ( value.get_type() == sol::type::userdata ) {
            actor = value.as<sol::userdata>()["Actor"].get<sol::object>();
        }
        else if ( value.get_type() == sol::type::table ) {
            actor = value.as<sol::table>()["Actor"].get<sol::object>();
        }

        return actor.valid() && actor.is<api::LuaActor>() ? actor.as<api::LuaActor>().mReference.mActor : 0;
    }

    // One element of a field value, in the saved form ( BehaviourSchema.hh ).
    static auto ElementJson( const BehaviourField &field, const sol::object &value ) -> nlohmann::json {
        switch ( field.mType ) {
            case BehaviourFieldType::eBool: return value.is<bool>() && value.as<bool>();
            case BehaviourFieldType::eInt: return value.is<core::i64>() ? value.as<core::i64>() : 0;
            case BehaviourFieldType::eFloat: return value.is<core::f64>() ? value.as<core::f64>() : 0.0;
            case BehaviourFieldType::eVector2: return VectorJson<abi::Vector2>( value, &abi::Vector2::mX, &abi::Vector2::mY );
            case BehaviourFieldType::eVector3: return VectorJson<abi::Vector3>( value, &abi::Vector3::mX, &abi::Vector3::mY, &abi::Vector3::mZ );
            case BehaviourFieldType::eVector4: return VectorJson<abi::Vector4>( value, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
            case BehaviourFieldType::eQuaternion: return VectorJson<abi::Quaternion>( value, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW );
            case BehaviourFieldType::eColor: return VectorJson<abi::Color>( value, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA );
            case BehaviourFieldType::eActor:
            case BehaviourFieldType::eComponent: return GetReferenceId( value );
            case BehaviourFieldType::eScriptableAsset:
                return value.is<sol::table>() ? value.as<sol::table>().raw_get_or( "Path", std::string{} ) : value.is<std::string>() ? value.as<std::string>() : std::string{};
            default: return value.is<std::string>() ? value.as<std::string>() : std::string{};
        }
    }

    static auto DefaultJson( const BehaviourField &field, const sol::object &value ) -> nlohmann::json {
        if ( !field.mList ) {
            return ElementJson( field, value );
        }

        auto list{ nlohmann::json::array() };

        if ( value.is<sol::table>() ) {
            for ( const auto &[index, element]: value.as<sol::table>() ) {
                list.push_back( ElementJson( field, element ) );
            }
        }

        return list;
    }

    // A property: its default ( sol::lua_nil when the descriptor has none ) and its metadata.
    static auto DescribeProperty( const std::string &name, const sol::object &specification ) -> eastl::pair<BehaviourField, core::i32> {
        BehaviourField field{ .mName = name.c_str() };
        sol::object fallback{ specification };
        core::i32 order{ kUnorderedProperty };

        if ( IsDescriptor( specification ) ) {
            const auto descriptor{ specification.as<sol::table>() };
            fallback = descriptor[kDefaultKey].get<sol::object>();
            field.mList = descriptor.get_or( kListKey, false );
            field.mReference = descriptor.get_or( kOfKey, std::string{} ).c_str();
            field.mHeader = descriptor.get_or( kHeaderKey, std::string{} ).c_str();
            field.mTooltip = descriptor.get_or( kTooltipKey, std::string{} ).c_str();
            field.mLines = descriptor.get_or( kLinesKey, core::u32{} );
            field.mHidden = descriptor.get_or( kHiddenKey, false );
            order = descriptor.get_or( kOrderKey, kUnorderedProperty );

            if ( const auto range{ descriptor.get<sol::optional<sol::table>>( kRangeKey ) } ) {
                field.mMinimum = range->get<sol::optional<core::f64>>( 1 ).value_or( 0.0 );
                field.mMaximum = range->get<sol::optional<core::f64>>( 2 ).value_or( 0.0 );
            }
            else if ( const auto minimum{ descriptor.get<sol::optional<core::f64>>( kMinKey ) } ) {
                field.mMinimum = *minimum;
            }

            if ( const auto values{ descriptor.get<sol::optional<sol::table>>( kValuesKey ) } ) {
                for ( const auto &[index, value]: *values ) {
                    field.mEnumNames.emplace_back( value.as<std::string>().c_str() );
                }
            }

            const auto declared{ descriptor.get<sol::optional<std::string>>( kTypeKey ) };
            const auto parsed{ declared ? ParseFieldType( declared->c_str() ) : eastl::nullopt };

            if ( declared && !parsed ) {
                Report( engine::ConsoleLogLevel::eWarning, fmt::format( "{}: unknown property Type '{}'", name, *declared ) );
            }

            if ( parsed ) {
                field.mType = *parsed;
                field.mDefault = DefaultJson( field, fallback ).dump().c_str();
                return { eastl::move( field ), order };
            }
        }

        // An array default is a list of its first element's type.
        if ( fallback.is<sol::table>() && !field.mList ) {
            field.mList = true;
        }

        const auto sample{ field.mList && fallback.is<sol::table>() ? fallback.as<sol::table>()[1].get<sol::object>() : fallback };
        field.mType = InferFieldType( sample );
        field.mDefault = DefaultJson( field, fallback ).dump().c_str();
        return { eastl::move( field ), order };
    }

    // The class as the editor sees it: kind, attributes and fields from its Properties.
    static auto DescribeClass( const sol::table &table, const std::string &name ) -> BehaviourSchema {
        BehaviourSchema schema{
            .mKind = ParseBehaviourClassKind( table.get_or( kKindKey, std::string{} ).c_str() ).value_or( BehaviourClassKind::eBehaviour ),
            .mClassName = name.c_str(),
            .mMenu = table.get_or( kMenuKey, std::string{} ).c_str(),
            .mFileName = table.get_or( kFileNameKey, std::string{} ).c_str(),
            .mDisallowMultiple = table.get_or( kDisallowMultipleKey, false ),
        };

        if ( const auto required{ table.get<sol::optional<sol::table>>( kRequireComponentKey ) } ) {
            for ( const auto &[index, component]: *required ) {
                schema.mRequiredComponents.emplace_back( component.as<std::string>().c_str() );
            }
        }

        if ( schema.mKind == BehaviourClassKind::eScriptableAsset && schema.mFileName.empty() ) {
            schema.mFileName = ( "New " + name ).c_str();
        }

        const auto properties{ table.get<sol::optional<sol::table>>( kPropertiesKey ) };

        if ( !properties ) {
            return schema;
        }

        eastl::vector<eastl::pair<BehaviourField, core::i32>> fields{};

        for ( const auto &[key, specification]: *properties ) {
            if ( key.is<std::string>() ) {
                fields.push_back( DescribeProperty( key.as<std::string>(), specification ) );
            }
        }

        // Lua tables have no order: Order first, then the name.
        eastl::sort( fields.begin(), fields.end(), []( const auto &a, const auto &b ) {
            return a.second != b.second ? a.second < b.second : a.first.mName < b.first.mName;
        } );

        for ( auto &[field, order]: fields ) {
            schema.mFields.push_back( eastl::move( field ) );
        }

        return schema;
    }

    template<typename Value, typename... Members>
    static auto ReadVector( sol::state_view lua, const nlohmann::json &value, Members... members ) -> sol::object {
        Value result{};
        core::usize index{};

        // A vector saved with fewer components reads the missing ones as zero.
        const auto component{ [&]() -> core::f32 {
            const auto position{ index++ };
            return value.is_array() && position < value.size() && value[position].is_number() ? value[position].get<core::f32>() : 0.0f;
        } };

        ( ( result.*members = component() ), ... );
        return sol::make_object( lua, result );
    }

    static auto LoadAsset( LuaSession &session, const std::string &path ) -> sol::object;

    /** One saved value as a Lua value; nil when it does not fit ( the default is kept ). A
     * component reference is recorded and resolved before the first message.
     */
    static auto ReadElement( LuaSession &session, const BehaviourField &field, const nlohmann::json &value, sol::table target, sol::object key, LuaReferences &references ) -> sol::object {
        sol::state_view lua{ session.mState };
        const auto nil{ sol::make_object( lua, sol::lua_nil ) };

        switch ( field.mType ) {
            case BehaviourFieldType::eBool: return value.is_boolean() ? sol::make_object( lua, value.get<bool>() ) : nil;
            case BehaviourFieldType::eInt: return value.is_number() ? sol::make_object( lua, value.get<core::i64>() ) : nil;
            case BehaviourFieldType::eFloat: return value.is_number() ? sol::make_object( lua, value.get<core::f64>() ) : nil;
            case BehaviourFieldType::eString:
            case BehaviourFieldType::eEnum:
            case BehaviourFieldType::eAsset: return value.is_string() ? sol::make_object( lua, value.get<std::string>() ) : nil;
            case BehaviourFieldType::eVector2: return ReadVector<abi::Vector2>( lua, value, &abi::Vector2::mX, &abi::Vector2::mY );
            case BehaviourFieldType::eVector3: return ReadVector<abi::Vector3>( lua, value, &abi::Vector3::mX, &abi::Vector3::mY, &abi::Vector3::mZ );
            case BehaviourFieldType::eVector4: return ReadVector<abi::Vector4>( lua, value, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
            case BehaviourFieldType::eQuaternion: return ReadVector<abi::Quaternion>( lua, value, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW );
            case BehaviourFieldType::eColor: return ReadVector<abi::Color>( lua, value, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA );
            case BehaviourFieldType::eScriptableAsset: return value.is_string() ? LoadAsset( session, value.get<std::string>() ) : nil;
            default: break;
        }

        if ( !value.is_number_unsigned() || value.get<core::u64>() == 0 ) {
            return nil;
        }

        const api::LuaActor actor{ abi::ActorRef{ .mWorld = session.mWorld, .mActor = value.get<core::u64>() } };

        if ( field.mType == BehaviourFieldType::eActor ) {
            return sol::make_object( lua, actor );
        }

        references.push_back( { .mTarget = target, .mKey = key, .mActor = actor, .mComponent = field.mReference.c_str() } );
        return nil;
    }

    static auto CopyDefault( sol::state_view lua, const sol::object &value ) -> sol::object {
        if ( !value.is<sol::table>() ) {
            return value;
        }

        auto copy{ lua.create_table() };

        for ( const auto &[index, element]: value.as<sol::table>() ) {
            copy[index] = element;
        }

        return copy;
    }

    // The property's default as declared in the class ( a descriptor's Default, or the value ).
    static auto GetDefault( const sol::table &classTable, const BehaviourField &field ) -> sol::object {
        const auto properties{ classTable.get<sol::optional<sol::table>>( kPropertiesKey ) };
        const sol::object specification{ properties ? ( *properties )[field.mName.c_str()].get<sol::object>() : sol::object{} };
        return IsDescriptor( specification ) ? specification.as<sol::table>()[kDefaultKey].get<sol::object>() : specification;
    }

    // Each field starts at its default, or its saved value. Value types and lists are copied, so
    // instances never share them.
    static auto ApplyFields( LuaSession &session, const LuaClass &luaClass, sol::table &self, eastl::string_view fields, const std::string &owner, LuaReferences &references ) -> void {
        sol::state_view lua{ session.mState };
        auto saved{ nlohmann::json::parse( fields.begin(), fields.end(), nullptr, false ) };

        if ( saved.is_discarded() || !saved.is_object() ) {
            Report( engine::ConsoleLogLevel::eWarning, fmt::format( "{}: the saved fields are not valid JSON; using the defaults", owner ) );
            saved = nlohmann::json::object();
        }

        for ( const auto &field: luaClass.mSchema.mFields ) {
            const std::string name{ field.mName.c_str() };
            const auto key{ sol::make_object( lua, name ) };
            auto value{ CopyDefault( lua, GetDefault( luaClass.mTable, field ) ) };
            const auto found{ saved.find( name ) };

            if ( found != saved.end() && field.mList && found->is_array() ) {
                auto list{ lua.create_table() };
                core::i64 position{ 1 };

                for ( const auto &element: *found ) {
                    const auto index{ sol::make_object( lua, position++ ) };
                    list[index] = ReadElement( session, field, element, list, index, references );
                }

                value = list;
            }
            else if ( found != saved.end() && !field.mList ) {
                const auto read{ ReadElement( session, field, *found, self, key, references ) };
                value = read.valid() && read.get_type() != sol::type::lua_nil ? read : value;
            }

            self.raw_set( name, value );
        }
    }

    // A script graph is a Lua class as well: the graph compiler writes its source.
    static auto ReadGraph( LuaSession &session, const std::string &path ) -> std::optional<std::string> {
        const auto fail{ [&]( std::string_view message ) -> std::optional<std::string> {
            if ( session.mReportErrors ) {
                Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", path, message ) );
            }

            return std::nullopt;
        } };

        std::ifstream stream{ std::filesystem::u8path( path ), std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };

        if ( !stream ) {
            return fail( "the graph could not be read" );
        }

        ScriptGraph graph{};
        eastl::string error{};

        try {
            if ( !graph.Deserialize( YAML::Load( text ), error ) ) {
                return fail( error.c_str() );
            }
        } catch ( const YAML::Exception &exception ) {
            return fail( exception.what() );
        }

        const auto stem{ std::filesystem::u8path( path ).stem().string() };
        const auto compiled{ ScriptGraphCompiler{}.Compile( graph, ScriptLanguage::eLua, eastl::string_view{ stem.data(), stem.size() } ) };

        if ( !compiled.mSuccess ) {
            return fail( compiled.mDiagnostics.empty() ? "the graph does not compile" : compiled.mDiagnostics.front().mMessage.c_str() );
        }

        return std::string{ compiled.mSource.c_str() };
    }

    static auto LoadClass( LuaSession &session, const std::string &path ) -> eastl::optional<LuaClass> {
        static constexpr std::string_view kGraphExtension{ ".mkscriptgraph" };
        auto &lua{ session.mState };
        const bool graph{ std::filesystem::u8path( path ).extension().string() == kGraphExtension };
        const auto graphSource{ graph ? ReadGraph( session, path ) : std::nullopt };

        if ( graph && !graphSource ) {
            return eastl::nullopt;
        }

        // "@path" names the chunk by its file in error messages, as a script file's does.
        const auto result{ graph ? lua.safe_script( *graphSource, sol::script_pass_on_error, "@" + path ) : lua.safe_script_file( path, sol::script_pass_on_error ) };

        if ( !result.valid() ) {
            if ( session.mReportErrors ) {
                const auto error{ result.get<sol::error>() };
                Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", path, error.what() ) );
            }

            return eastl::nullopt;
        }

        if ( result.get_type() != sol::type::table ) {
            if ( session.mReportErrors ) {
                Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: a behaviour or scriptable asset script must return its class table", path ) );
            }

            return eastl::nullopt;
        }

        std::error_code error{};
        LuaClass luaClass{ .mTable = result.get<sol::table>(), .mWritten = std::filesystem::last_write_time( std::filesystem::u8path( path ), error ) };
        luaClass.mSchema = DescribeClass( luaClass.mTable, std::filesystem::u8path( path ).stem().string() );

        for ( core::usize index{}; index < abi::kBehaviourMessageCount; ++index ) {
            const sol::object function{ luaClass.mTable[abi::kBehaviourMessageNames[index]] };

            if ( function.get_type() == sol::type::function ) {
                luaClass.mMessages[index] = function.as<sol::protected_function>();
                luaClass.mInfo.mMessages.set( index );
            }
        }

        luaClass.mInfo.mExecutionOrder = luaClass.mTable.get_or( kExecutionOrderKey, core::i32{} );
        luaClass.mInfo.mExecuteInEditMode = luaClass.mTable.get_or( kExecuteInEditModeKey, false );

        const sol::protected_function_result metatable{ session.mMetatableFactory( luaClass.mTable, kHandleKey ) };

        if ( !metatable.valid() ) {
            const auto error{ metatable.get<sol::error>() };
            Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", path, error.what() ) );
            return eastl::nullopt;
        }

        luaClass.mMetatable = metatable.get<sol::table>();
        return luaClass;
    }

    static auto FindClass( LuaSession &session, const filesystem::Path &source ) -> const LuaClass * {
        const std::string path{ ProjectScripts::Resolve( source ).GetAbsolute().c_str() };
        auto found{ session.mClasses.find( path ) };

        if ( found == session.mClasses.end() ) {
            auto loaded{ LoadClass( session, path ) };
            found = session.mClasses.emplace( path, loaded ? eastl::make_unique<LuaClass>( eastl::move( *loaded ) ) : nullptr ).first;
        }

        return found->second.get();
    }

    // A .mktasset of a Lua class: a table with the saved fields, reading the class for the rest,
    // loaded once per session ( ScriptableAsset.cs is the C# side ).
    static auto LoadAsset( LuaSession &session, const std::string &path ) -> sol::object {
        sol::state_view lua{ session.mState };

        if ( path.empty() ) {
            return sol::make_object( lua, sol::lua_nil );
        }

        // Saved paths are relative to the project ( ProjectScripts ).
        const auto file{ ProjectScripts::Resolve( path.c_str() ) };
        const std::string key{ file.GetAbsolute().c_str() };

        if ( const auto found{ session.mAssets.find( key ) }; found != session.mAssets.end() ) {
            return found->second;
        }

        // Cached before its fields load, so two assets that reference each other load once.
        session.mAssets[key] = sol::make_object( lua, sol::lua_nil );
        const auto loaded{ ScriptableAssetFile::Load( file ) };

        if ( !loaded || loaded->mLanguage != ScriptLanguage::eLua ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: not a Lua scriptable asset", path ) );
            return sol::make_object( lua, sol::lua_nil );
        }

        const auto *assetClass{ FindClass( session, loaded->mSource ) };

        if ( !assetClass || assetClass->mSchema.mKind != BehaviourClassKind::eScriptableAsset ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: its class is not a scriptable asset ( Kind = \"ScriptableAsset\" )", path ) );
            return sol::make_object( lua, sol::lua_nil );
        }

        auto asset{ lua.create_table() };
        asset[sol::metatable_key] = lua.create_table_with( sol::meta_function::index, assetClass->mTable );
        asset.raw_set( "Path", path );
        session.mAssets[key] = asset;

        // Assets live outside the scene: their component references resolve now.
        LuaReferences references{};
        ApplyFields( session, *assetClass, asset, loaded->mFields, path, references );
        ResolveReferences( session, references );

        if ( const auto enable{ assetClass->mTable.get<sol::optional<sol::protected_function>>( kOnEnableKey ) } ) {
            if ( const auto result{ ( *enable )( asset ) }; !result.valid() ) {
                Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", path, result.get<sol::error>().what() ) );
            }
        }

        return asset;
    }

    LuaBehaviourRuntime::LuaBehaviourRuntime() : mSessions{ eastl::make_unique<LuaSessions>() } {
    }

    LuaBehaviourRuntime::~LuaBehaviourRuntime() = default;

    auto LuaBehaviourRuntime::GetLanguage() const -> ScriptLanguage {
        return ScriptLanguage::eLua;
    }

    // The Lua state is made when the world's first Lua class loads, so a world with only C#
    // behaviours never has one.
    auto LuaBehaviourRuntime::BeginSession( scene::World &world ) -> void {
        ( void )world;
    }

    auto LuaBehaviourRuntime::Tick( scene::World &world, BehaviourTick tick ) -> bool {
        const auto found{ mSessions->mByWorld.find( &world ) };

        if ( found == mSessions->mByWorld.end() || !found->second ) {
            return false;
        }

        const auto tickFunction{ found->second->mState.get<sol::optional<sol::protected_function>>( "MikotoTickCoroutines" ) };

        if ( !tickFunction ) {
            return false;
        }

        const auto result{ ( *tickFunction )( static_cast<core::u32>( tick ) ) };

        if ( !result.valid() ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "Lua coroutines: {}", result.get<sol::error>().what() ) );
            return false;
        }

        return result.get<bool>();
    }

    auto LuaBehaviourRuntime::EndSession( scene::World &world ) -> void {
        mSessions->mByWorld.erase( &world );
    }

    // A state with the scripting API, print, coroutines and ScriptableAsset.Load; @p world is the
    // id of the world its actors belong to ( none for the editor's metadata state ).
    static auto CreateSession( core::u64 world ) -> eastl::unique_ptr<LuaSession> {
        auto session{ eastl::make_unique<LuaSession>() };
        auto &lua{ session->mState };
        session->mWorld = world;

        // No io: scripts reach files through the engine's API.
        lua.open_libraries( sol::lib::base, sol::lib::package, sol::lib::coroutine, sol::lib::string, sol::lib::table,
            sol::lib::math, sol::lib::utf8, sol::lib::os );

        api::RegisterLuaScriptApi( lua );
        lua.set_function( "print", &Print );

        if ( const auto loaded{ lua.safe_script( kCoroutineScheduler, sol::script_pass_on_error ) }; !loaded.valid() ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "Lua coroutines: {}", loaded.get<sol::error>().what() ) );
        }

        session->mMetatableFactory = lua.load( kMetatableFactory ).get<sol::protected_function>();
        session->mFindComponent = lua.load( kFindComponent ).get<sol::protected_function>()().get<sol::protected_function>();

        auto *owner{ session.get() };
        lua["ScriptableAsset"] = lua.create_table_with( "Load", [owner]( const std::string &path ) { return LoadAsset( *owner, path ); } );
        return session;
    }

    auto LuaBehaviourRuntime::GetSession( const scene::World &world ) -> LuaSession & {
        auto &session{ mSessions->mByWorld[&world] };

        if ( !session ) {
            session = CreateSession( ScriptContext::GetWorldId( world ) );
        }

        return *session;
    }

    auto LuaBehaviourRuntime::Execute( const scene::World &world, const eastl::string_view code, eastl::string &output ) -> bool {
        auto &lua{ GetSession( world ).mState };
        const std::string_view source{ code.data(), code.size() };
        std::string printed{};

        // While the code runs, print also writes into the output.
        lua.set_function( "print", [&printed]( sol::variadic_args arguments, sol::this_state state ) {
            const auto line{ JoinValues( sol::state_view{ state }, arguments ) };
            Report( engine::ConsoleLogLevel::eInfo, line );
            printed += line + '\n';
        } );

        // An expression gives its value back; anything else runs as a chunk.
        auto chunk{ lua.load( fmt::format( "return {}", source ), "=agent" ) };

        if ( !chunk.valid() ) {
            chunk = lua.load( source, "=agent" );
        }

        std::string result{};
        bool succeeded{ chunk.valid() };

        if ( succeeded ) {
            const auto function{ chunk.get<sol::protected_function>() };
            const sol::protected_function_result returned{ function() };
            succeeded = returned.valid();

            if ( succeeded ) {
                result = JoinValues( lua, returned );
            }
            else {
                const sol::error error = returned;
                result = error.what();
            }
        }
        else {
            const sol::error error = chunk;
            result = error.what();
        }

        lua.set_function( "print", &Print );
        output = ( printed + result ).c_str();
        return succeeded;
    }

    auto LuaBehaviourRuntime::Describe( scene::World &world, const scene::BehaviourSlot &slot ) -> eastl::optional<BehaviourClassInfo> {
        const auto *luaClass{ FindClass( GetSession( world ), slot.mSource ) };

        if ( !luaClass ) {
            return eastl::nullopt;
        }

        if ( luaClass->mSchema.mKind != BehaviourClassKind::eBehaviour ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: a scriptable asset class cannot run as a behaviour", slot.mSource.GetC_Str() ) );
            return eastl::nullopt;
        }

        return luaClass->mInfo;
    }

    auto LuaBehaviourRuntime::Create( const BehaviourCreateInfo &info ) -> eastl::unique_ptr<IBehaviourInstance> {
        auto &session{ GetSession( info.mWorld ) };
        const auto *luaClass{ FindClass( session, info.mSlot.mSource ) };

        if ( !luaClass ) {
            return nullptr;
        }

        auto &lua{ session.mState };
        auto self{ lua.create_table() };
        self.raw_set( kHandleKey, api::LuaBehaviour{ info.mReference } );

        const std::string name{ info.mSlot.mSource.GetC_Str() };
        self.raw_set( kNameKey, std::string{ luaClass->mSchema.mClassName.c_str() } );

        LuaReferences references{};
        ApplyFields( session, *luaClass, self, info.mSlot.mFields, name, references );
        self[sol::metatable_key] = luaClass->mMetatable;

        return eastl::make_unique<LuaBehaviourInstance>( session, self, *luaClass, name, info.mReference.mActor, eastl::move( references ) );
    }

    // A changed file's class is retired, not freed: instances of it run until the behaviour
    // system recreates them from the new one.
    auto LuaBehaviourRuntime::Reload() -> void {
        for ( auto &[world, session]: mSessions->mByWorld ) {
            if ( !session ) {
                continue;
            }

            for ( auto entry{ session->mClasses.begin() }; entry != session->mClasses.end(); ) {
                std::error_code error{};
                const auto written{ std::filesystem::last_write_time( std::filesystem::u8path( entry->first ), error ) };

                if ( error || !entry->second || written == entry->second->mWritten ) {
                    ++entry;
                    continue;
                }

                session->mRetired.push_back( eastl::move( entry->second ) );
                entry = session->mClasses.erase( entry );
                ++mSessions->mGeneration;
            }
        }
    }

    auto LuaBehaviourRuntime::GetGeneration() const -> core::u64 {
        return mSessions->mGeneration;
    }

    // The editor's state reads each file again when it changes; old globals it leaves behind are
    // harmless, as nothing runs there.
    auto LuaBehaviourRuntime::ListClasses( const filesystem::Path &source ) -> eastl::vector<BehaviourSchema> {
        const std::string path{ ProjectScripts::Resolve( source ).GetAbsolute().c_str() };
        std::error_code error{};
        const auto written{ std::filesystem::last_write_time( std::filesystem::u8path( path ), error ) };

        if ( error ) {
            return {};
        }

        auto &list{ mSessions->mClassLists[path] };

        if ( list.mWritten == written ) {
            return list.mClasses;
        }

        if ( !mSessions->mMetadata ) {
            mSessions->mMetadata = CreateSession( 0 );
            mSessions->mMetadata->mReportErrors = false;
        }

        auto &metadata{ *mSessions->mMetadata };
        metadata.mClasses.erase( path );
        const auto *luaClass{ FindClass( metadata, source ) };

        list = { .mWritten = written };

        if ( luaClass ) {
            list.mClasses.push_back( luaClass->mSchema );
        }

        return list.mClasses;
    }

}// namespace mikoto::scripting

namespace mikoto::scripting::api {

    auto ExtendLuaActor( sol::state &lua, sol::usertype<LuaActor> &type ) -> void {
        ( void )lua;

        type["GetBehaviour"] = []( const LuaActor &self, std::string_view name, sol::this_state state ) -> sol::object {
            const sol::state_view lua{ state };
            const auto list{ GetActorBehaviours( lua ).get<sol::optional<sol::table>>( self.mReference.mActor ) };

            for ( std::size_t index{ 1 }; list && index <= list->size(); ++index ) {
                const auto behaviour{ list->get<sol::table>( index ) };

                if ( behaviour.raw_get_or( kNameKey, std::string{} ) == name ) {
                    return behaviour;
                }
            }

            return sol::make_object( lua, sol::lua_nil );
        };
    }

}// namespace mikoto::scripting::api
