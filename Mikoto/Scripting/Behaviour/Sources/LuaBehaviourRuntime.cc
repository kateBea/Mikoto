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

#include <algorithm>
#include <array>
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

#include <Core/CVar.hh>
#include <Core/YamlParser.hh>

#include <Engine/RuntimeConsole.hh>

#include <Scene/Components/ScriptingComponents.hh>
#include <Scene/World.hh>

#include <Scripting/Api/LuaScriptApi.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/LuaBehaviourRuntime.hh>
#include <Scripting/Behaviour/LuaDebugger.hh>
#include <Scripting/Behaviour/LuaMachine.hh>
#include <Scripting/Behaviour/LuaDataTable.hh>
#include <Scripting/Behaviour/LuaSaveGame.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>
#include <Scripting/ScriptGraph.hh>

#include "LuaScriptApi.g.hh"
#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting {

    using api::Check;
    using api::LuaReference;
    using api::LuaStackScope;
    using api::Push;
    using api::To;

    // What a class table may declare besides its message functions.
    static constexpr const char *kPropertiesKey{ "Properties" };
    static constexpr const char *kExecutionOrderKey{ "ExecutionOrder" };
    static constexpr const char *kExecuteInEditModeKey{ "ExecuteInEditMode" };

    // The raw field of an instance table that holds its engine Behaviour.
    static constexpr const char *kHandleKey{ "__behaviour" };

    // Functions of the coroutine scheduler below.
    static constexpr const char *kTickCoroutines{ "MikotoTickCoroutines" };
    static constexpr const char *kStopAllCoroutines{ "MikotoStopAllCoroutines" };
    static constexpr const char *kCoroutineError{ "MikotoCoroutineError" };

    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // Seconds one call may take before it is stopped; unset ( built games ) means no limit.
    static constexpr const char *kTimeLimitSetting{ "scripting.lua_time_limit" };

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
                MikotoCoroutineError( routine.thread, tostring( result ) )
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

    // What a class table may declare besides its messages and properties ( see the header ).
    static constexpr const char *kKindKey{ "Kind" };
    static constexpr const char *kMenuKey{ "Menu" };
    static constexpr const char *kFileNameKey{ "FileName" };
    static constexpr const char *kRequireComponentKey{ "RequireComponent" };
    static constexpr const char *kDisallowMultipleKey{ "DisallowMultiple" };
    static constexpr const char *kOnEnableKey{ "OnEnable" };

    // Its methods that run on other machines, and what they may declare.
    static constexpr const char *kServerCallsKey{ "ServerCalls" };
    static constexpr const char *kClientCallsKey{ "ClientCalls" };
    static constexpr const char *kRequiresOwnerKey{ "RequiresOwner" };
    static constexpr const char *kUnreliableKey{ "Unreliable" };

    // A class with both predicts ( PredictedBehaviour in C# ).
    static constexpr const char *kReadInputKey{ "ReadInput" };
    static constexpr const char *kSimulateKey{ "Simulate" };

    // What the engine calls for self:CallServer and its like, given to every behaviour.
    static constexpr const char *kBehaviourBase{ "MikotoBehaviourBase" };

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
    static constexpr const char *kReplicatedKey{ "Replicated" };
    static constexpr const char *kPredictedKey{ "Predicted" };
    static constexpr const char *kOnChangedKey{ "OnChanged" };

    // Properties without an Order come after those with one, by name.
    static constexpr core::i32 kUnorderedProperty{ eastl::numeric_limits<core::i32>::max() };

    struct LuaClass {
        LuaReference mTable{};
        LuaReference mMetatable{};
        eastl::array<LuaReference, abi::kBehaviourMessageCount> mMessages{};
        BehaviourClassInfo mInfo{};
        BehaviourSchema mSchema{};

        // The file's write time when it loaded, for hot reload.
        std::filesystem::file_time_type mWritten{};
    };

    class LuaBehaviourInstance;

    // Members go in reverse: classes, assets and their references before the machine.
    struct LuaSession {
        explicit LuaSession( core::f32 timeLimit ) : mMachine{ timeLimit } {
        }

        DISABLE_COPY_AND_MOVE_FOR( LuaSession );

        ~LuaSession() {
            LuaDebugger::Get().Detach( mMachine );
        }

        LuaMachine mMachine;
        core::u64 mWorld{};

        // The editor's metadata state reads every Lua file of the project, including ones that
        // are not classes: it stays quiet about them.
        bool mReportErrors{ true };

        LuaReference mMetatableFactory{};
        LuaReference mFindComponent{};

        // The files by what Luau calls them in errors: a file's name, and its folder where two have the same.
        ankerl::unordered_dense::map<std::string, std::string> mChunks{};

        // By absolute path; an empty entry is a file that failed to load ( until the session ends ).
        // Boxed, so instances can keep their class while other classes load.
        ankerl::unordered_dense::map<std::string, eastl::unique_ptr<LuaClass>> mClasses{};

        // Scriptable assets by absolute path, loaded once per session; empty for a file that failed.
        ankerl::unordered_dense::map<std::string, LuaReference> mAssets{};

        // Classes replaced by hot reload, kept while instances of them may still run.
        eastl::vector<eastl::unique_ptr<LuaClass>> mRetired{};

        // The behaviours of each actor, for GetBehaviour. In C++: actor ids do not fit Lua's numbers.
        ankerl::unordered_dense::map<core::u64, eastl::vector<LuaBehaviourInstance *>> mBehaviours{};

        // Where print also writes while console code runs.
        std::string *mPrinted{};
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

    static auto ReportError( const std::string &source, const std::string &error ) -> void {
        Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", source, error ) );
    }

    // The top @p count values as tostring writes them, separated by tabs, as print joins them.
    static auto JoinValues( lua_State *lua, int count ) -> std::string {
        const auto first{ lua_gettop( lua ) - count + 1 };
        std::string line{};

        for ( int index{ first }; index < first + count; ++index ) {
            size_t length{};
            const auto *text{ luaL_tolstring( lua, index, &length ) };
            line += index > first ? "\t" : "";
            line.append( text, length );
            lua_pop( lua, 1 );
        }

        return line;
    }

    // print writes to the Console, as Debug.Log does.
    static auto Print( lua_State *lua ) -> int {
        const auto line{ JoinValues( lua, lua_gettop( lua ) ) };
        Report( engine::ConsoleLogLevel::eInfo, line );

        if ( auto *printed{ LuaMachine::GetOwner<LuaSession>( lua )->mPrinted } ) {
            *printed += line + '\n';
        }

        return 0;
    }

    // ---- Fields of a table on the stack.

    static auto ReadString( lua_State *lua, int table, const char *key ) -> std::string {
        const LuaStackScope scope{ lua };
        size_t length{};
        const auto *text{ lua_getfield( lua, table, key ) == LUA_TSTRING ? lua_tolstring( lua, -1, &length ) : nullptr };
        return text ? std::string{ text, length } : std::string{};
    }

    static auto ReadBool( lua_State *lua, int table, const char *key ) -> bool {
        const LuaStackScope scope{ lua };
        return lua_getfield( lua, table, key ) == LUA_TBOOLEAN && lua_toboolean( lua, -1 );
    }

    static auto ReadNumber( lua_State *lua, int table, const char *key ) -> std::optional<core::f64> {
        const LuaStackScope scope{ lua };
        return lua_getfield( lua, table, key ) == LUA_TNUMBER ? std::optional{ lua_tonumber( lua, -1 ) } : std::nullopt;
    }

    /** Runs @p visit for each element of the array at @p table, with the element on top. */
    template<typename Visit>
    static auto ForEachElement( lua_State *lua, int table, Visit &&visit ) -> void {
        table = lua_absindex( lua, table );

        for ( int index{ 1 };; ++index ) {
            const LuaStackScope scope{ lua };

            if ( lua_rawgeti( lua, table, index ) == LUA_TNIL ) {
                return;
            }

            visit( index );
        }
    }

    static auto ReadStrings( lua_State *lua, int table, const char *key, eastl::vector<eastl::string> &strings ) -> void {
        const LuaStackScope scope{ lua };

        if ( lua_getfield( lua, table, key ) != LUA_TTABLE ) {
            return;
        }

        ForEachElement( lua, -1, [&]( int ) {
            strings.emplace_back( lua_isstring( lua, -1 ) ? lua_tostring( lua, -1 ) : "" );
        } );
    }

    /** A component reference waiting for its behaviour to exist: the actor's component named
     * mComponent goes into the target table's field, or its list element, before the instance's
     * first message ( as in C# ).
     */
    struct PendingReference {
        LuaReference mTarget{};
        std::string mField{};
        int mElement{};
        api::LuaActor mActor{};
        std::string mComponent{};
    };

    using PendingReferences = eastl::vector<PendingReference>;

    static auto ResolveReferences( LuaSession &session, PendingReferences &references ) -> void {
        auto *lua{ session.mMachine.GetState() };

        for ( const auto &reference: references ) {
            const LuaStackScope scope{ lua };
            std::string error{};
            reference.mTarget.Push( lua );
            session.mFindComponent.Push( lua );
            Push( lua, reference.mActor );
            Push( lua, reference.mComponent );

            if ( !session.mMachine.Call( 2, 1, error ) ) {
                continue;
            }

            if ( reference.mElement > 0 ) {
                lua_rawseti( lua, -2, reference.mElement );
            }
            else {
                lua_rawsetfield( lua, -2, reference.mField.c_str() );
            }
        }

        references.clear();
    }

    /** What becomes of the fields the saved values leave out. */
    enum class MissingFields : core::u8 {
        eDefault,
        eKeep,
    };

    static auto ApplyFields( LuaSession &session, const LuaClass &luaClass, int self, eastl::string_view fields, const std::string &owner, PendingReferences &references,
        MissingFields missing = MissingFields::eDefault ) -> void;
    static auto DefaultJson( lua_State *lua, const BehaviourField &field, int index ) -> nlohmann::json;

    // Values that aren't fields, such as a call's arguments: their JSON says what they are.
    static auto ValueJson( lua_State *lua, int index, int depth = 0 ) -> nlohmann::json;
    static auto PushValue( LuaSession &session, const nlohmann::json &value ) -> void;
    static auto PushElement( LuaSession &session, const BehaviourField &field, const nlohmann::json &value, int target, int element, PendingReferences &references ) -> void;

    class LuaBehaviourInstance final : public IBehaviourInstance {
    public:
        /** Takes the instance's table from the top of the stack. */
        LuaBehaviourInstance( LuaSession &session, const LuaClass &luaClass, std::string name, core::u64 actor, PendingReferences references )
            : mSession{ session },
              mClass{ &luaClass },
              mSelf{ session.mMachine.GetState() },
              mName{ std::move( name ) },
              mActor{ actor },
              mReferences{ eastl::move( references ) } {
            mSession.mBehaviours[mActor].push_back( this );
        }

        DISABLE_COPY_AND_MOVE_FOR( LuaBehaviourInstance );

        auto CaptureFields() -> eastl::optional<eastl::string> override {
            auto *lua{ mSession.mMachine.GetState() };
            const LuaStackScope scope{ lua };
            auto fields = nlohmann::json::object();
            mSelf.Push( lua );

            for ( const auto &field: mClass->mSchema.mFields ) {
                lua_rawgetfield( lua, -1, field.mName.c_str() );
                fields[field.mName.c_str()] = DefaultJson( lua, field, -1 );
                lua_pop( lua, 1 );
            }

            return eastl::string{ fields.dump().c_str() };
        }

        // Values the Inspector changed in Play; their references exist by now.
        auto SetFields( eastl::string_view fields ) -> void override {
            auto *lua{ mSession.mMachine.GetState() };
            const LuaStackScope scope{ lua };
            PendingReferences references{};
            mSelf.Push( lua );
            ApplyFields( mSession, *mClass, lua_gettop( lua ), fields, mName, references, MissingFields::eKeep );
            ResolveReferences( mSession, references );
        }

        auto Invoke( eastl::string_view method, eastl::string_view arguments ) -> eastl::optional<eastl::string> override {
            if ( !mReferences.empty() ) {
                ResolveReferences( mSession, mReferences );
            }

            auto *lua{ mSession.mMachine.GetState() };
            const LuaStackScope scope{ lua };
            const std::string name{ method.data(), method.size() };
            const auto values = nlohmann::json::parse( arguments.begin(), arguments.end(), nullptr, false );
            mSelf.Push( lua );

            if ( !values.is_array() || lua_getfield( lua, -1, name.c_str() ) != LUA_TFUNCTION ) {
                return eastl::nullopt;
            }

            mSelf.Push( lua );

            // The old value of a field comes as the field's type says.
            const auto &fields{ mClass->mSchema.mFields };
            const auto changed{ eastl::find_if( fields.begin(), fields.end(), [&]( const BehaviourField &field ) { return field.mOnChanged == method; } ) };

            for ( const auto &value: values ) {
                if ( changed != fields.end() && !changed->mList ) {
                    PendingReferences references{};
                    PushElement( mSession, *changed, value, lua_gettop( lua ), 0, references );
                }
                else {
                    PushValue( mSession, value );
                }
            }

            std::string error{};

            if ( !mSession.mMachine.Call( 1 + static_cast<int>( values.size() ), 1, error ) ) {
                ReportError( fmt::format( "{}.{}", mName, name ), error );
                return eastl::nullopt;
            }

            return eastl::string{ ValueJson( lua, lua_gettop( lua ) ).dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ).c_str() };
        }

        auto Send( BehaviourMessage message, const void *argument ) -> void override {
            // Every behaviour of the frame exists before the first message ( Awake ).
            if ( !mReferences.empty() ) {
                ResolveReferences( mSession, mReferences );
            }

            const auto &function{ mClass->mMessages[GetMessageIndex( message )] };

            if ( !function ) {
                return;
            }

            auto *lua{ mSession.mMachine.GetState() };
            int arguments{ 1 };
            std::string error{};
            function.Push( lua );
            mSelf.Push( lua );

            if ( argument ) {
                api::PushBehaviourMessageArgument( lua, message, argument );
                ++arguments;
            }

            if ( !mSession.mMachine.Call( arguments, 0, error ) ) {
                ReportError( mName, error );
            }
        }

        // The script's name: its file name without the extension.
        MKT_NODISCARD auto GetClassName() const -> const eastl::string & {
            return mClass->mSchema.mClassName;
        }

        MKT_NODISCARD auto GetSelf() const -> const LuaReference & {
            return mSelf;
        }

        // Stops its coroutines and leaves the actor's list, so GetBehaviour never returns a
        // destroyed behaviour.
        ~LuaBehaviourInstance() override {
            auto *lua{ mSession.mMachine.GetState() };
            std::string error{};
            lua_getglobal( lua, kStopAllCoroutines );
            mSelf.Push( lua );

            if ( !mSession.mMachine.Call( 1, 0, error ) ) {
                ReportError( mName, error );
            }

            const auto found{ mSession.mBehaviours.find( mActor ) };

            if ( found == mSession.mBehaviours.end() ) {
                return;
            }

            eastl::erase( found->second, this );

            if ( found->second.empty() ) {
                mSession.mBehaviours.erase( found );
            }
        }

    private:
        LuaSession &mSession;
        const LuaClass *mClass{};
        LuaReference mSelf{};
        std::string mName{};
        core::u64 mActor{};
        PendingReferences mReferences{};
    };

    // A table with a Default or a Type.
    static auto IsDescriptor( lua_State *lua, int index ) -> bool {
        if ( !lua_istable( lua, index ) ) {
            return false;
        }

        const LuaStackScope scope{ lua };
        const auto table{ lua_absindex( lua, index ) };
        return lua_rawgetfield( lua, table, kDefaultKey ) != LUA_TNIL || lua_rawgetfield( lua, table, kTypeKey ) != LUA_TNIL;
    }

    // The field type a default value implies; Float for anything else, whole numbers too: Luau
    // has one number type, so a whole field says Type = "Int".
    static auto InferFieldType( lua_State *lua, int index ) -> BehaviourFieldType {
        switch ( lua_type( lua, index ) ) {
            case LUA_TBOOLEAN: return BehaviourFieldType::eBool;
            case LUA_TSTRING: return BehaviourFieldType::eString;
            case LUA_TVECTOR: return BehaviourFieldType::eVector3;
            default: break;
        }

        if ( To<abi::Vector2>( lua, index ) ) {
            return BehaviourFieldType::eVector2;
        }

        if ( To<abi::Vector4>( lua, index ) ) {
            return BehaviourFieldType::eVector4;
        }

        if ( To<abi::Quaternion>( lua, index ) ) {
            return BehaviourFieldType::eQuaternion;
        }

        return To<abi::Color>( lua, index ) ? BehaviourFieldType::eColor : BehaviourFieldType::eFloat;
    }

    template<typename Value, typename... Members>
    static auto VectorJson( const Value *value, Members... members ) -> nlohmann::json {
        const auto vector{ value ? *value : Value{} };
        return nlohmann::json::array( { ( vector.*members )... } );
    }

    // The actor an actor, component or behaviour value belongs to; 0 for anything else.
    static auto GetReferenceId( lua_State *lua, int index ) -> core::u64 {
        if ( const auto *actor{ To<api::LuaActor>( lua, index ) } ) {
            return actor->mReference.mActor;
        }

        // Components are userdata over a reference, behaviours tables with one.
        if ( lua_isuserdata( lua, index ) && lua_objlen( lua, index ) == sizeof( abi::ActorRef ) ) {
            return static_cast<const abi::ActorRef *>( lua_touserdata( lua, index ) )->mActor;
        }

        if ( !lua_istable( lua, index ) ) {
            return 0;
        }

        const LuaStackScope scope{ lua };
        lua_rawgetfield( lua, index, kHandleKey );
        const auto *behaviour{ To<api::LuaBehaviour>( lua, -1 ) };
        return behaviour ? behaviour->mReference.mActor : 0;
    }

    static auto ToText( lua_State *lua, int index ) -> std::string {
        size_t length{};
        const auto *text{ lua_type( lua, index ) == LUA_TSTRING ? lua_tolstring( lua, index, &length ) : nullptr };
        return text ? std::string{ text, length } : std::string{};
    }

    // One element of a field value, in the saved form ( BehaviourSchema.hh ).
    static auto ElementJson( lua_State *lua, const BehaviourField &field, int index ) -> nlohmann::json {
        switch ( field.mType ) {
            case BehaviourFieldType::eBool: return lua_isboolean( lua, index ) && lua_toboolean( lua, index );
            case BehaviourFieldType::eInt: return static_cast<core::i64>( lua_tonumber( lua, index ) );
            case BehaviourFieldType::eFloat: return lua_tonumber( lua, index );
            case BehaviourFieldType::eVector2: return VectorJson( To<abi::Vector2>( lua, index ), &abi::Vector2::mX, &abi::Vector2::mY );
            case BehaviourFieldType::eVector3: {
                const auto *vector{ lua_tovector( lua, index ) };
                return vector ? nlohmann::json::array( { vector[0], vector[1], vector[2] } ) : nlohmann::json::array( { 0.0f, 0.0f, 0.0f } );
            }
            case BehaviourFieldType::eVector4: return VectorJson( To<abi::Vector4>( lua, index ), &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
            case BehaviourFieldType::eQuaternion: return VectorJson( To<abi::Quaternion>( lua, index ), &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW );
            case BehaviourFieldType::eColor: return VectorJson( To<abi::Color>( lua, index ), &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA );
            case BehaviourFieldType::eActor:
            case BehaviourFieldType::eComponent: return GetReferenceId( lua, index );
            case BehaviourFieldType::eScriptableAsset: return lua_istable( lua, index ) ? ReadString( lua, index, "Path" ) : ToText( lua, index );
            default: return ToText( lua, index );
        }
    }

    static auto DefaultJson( lua_State *lua, const BehaviourField &field, int index ) -> nlohmann::json {
        const auto position{ lua_absindex( lua, index ) };

        if ( !field.mList ) {
            return ElementJson( lua, field, position );
        }

        // Not braces: they would put the array into another one.
        auto list = nlohmann::json::array();

        if ( lua_istable( lua, position ) ) {
            ForEachElement( lua, position, [&]( int ) {
                list.push_back( ElementJson( lua, field, lua_gettop( lua ) ) );
            } );
        }

        return list;
    }

    // What a descriptor says about its property, without the type.
    static auto ReadDescriptor( lua_State *lua, int descriptor, BehaviourField &field ) -> core::i32 {
        field.mList = ReadBool( lua, descriptor, kListKey );
        field.mReference = ReadString( lua, descriptor, kOfKey ).c_str();
        field.mHeader = ReadString( lua, descriptor, kHeaderKey ).c_str();
        field.mTooltip = ReadString( lua, descriptor, kTooltipKey ).c_str();
        field.mLines = static_cast<core::u32>( ReadNumber( lua, descriptor, kLinesKey ).value_or( 0.0 ) );
        field.mHidden = ReadBool( lua, descriptor, kHiddenKey );
        field.mIsPredicted = ReadBool( lua, descriptor, kPredictedKey );
        field.mIsReplicated = field.mIsPredicted || ReadBool( lua, descriptor, kReplicatedKey );
        field.mOnChanged = ReadString( lua, descriptor, kOnChangedKey ).c_str();
        ReadStrings( lua, descriptor, kValuesKey, field.mEnumNames );

        const LuaStackScope scope{ lua };

        if ( lua_getfield( lua, descriptor, kRangeKey ) == LUA_TTABLE ) {
            lua_rawgeti( lua, -1, 1 );
            lua_rawgeti( lua, -2, 2 );
            field.mMinimum = lua_tonumber( lua, -2 );
            field.mMaximum = lua_tonumber( lua, -1 );
        }
        else if ( const auto minimum{ ReadNumber( lua, descriptor, kMinKey ) } ) {
            field.mMinimum = *minimum;
        }

        return static_cast<core::i32>( ReadNumber( lua, descriptor, kOrderKey ).value_or( kUnorderedProperty ) );
    }

    // A property at the top of the stack: its default ( none when the descriptor has none ) and
    // its metadata.
    static auto DescribeProperty( lua_State *lua, const std::string &name ) -> eastl::pair<BehaviourField, core::i32> {
        const LuaStackScope scope{ lua };
        const auto specification{ lua_gettop( lua ) };
        BehaviourField field{ .mName = name.c_str() };
        core::i32 order{ kUnorderedProperty };
        auto fallback{ specification };

        if ( IsDescriptor( lua, specification ) ) {
            order = ReadDescriptor( lua, specification, field );
            lua_getfield( lua, specification, kDefaultKey );
            fallback = lua_gettop( lua );

            const auto declared{ ReadString( lua, specification, kTypeKey ) };
            const auto parsed{ declared.empty() ? eastl::nullopt : ParseFieldType( declared.c_str() ) };

            if ( !declared.empty() && !parsed ) {
                Report( engine::ConsoleLogLevel::eWarning, fmt::format( "{}: unknown property Type '{}'", name, declared ) );
            }

            if ( parsed ) {
                field.mType = *parsed;
                field.mDefault = DefaultJson( lua, field, fallback ).dump().c_str();
                return { eastl::move( field ), order };
            }
        }

        // An array default is a list of its first element's type.
        field.mList = field.mList || lua_istable( lua, fallback );

        if ( lua_istable( lua, fallback ) ) {
            lua_rawgeti( lua, fallback, 1 );
        }
        else {
            lua_pushvalue( lua, fallback );
        }

        field.mType = InferFieldType( lua, -1 );
        field.mDefault = DefaultJson( lua, field, fallback ).dump().c_str();
        return { eastl::move( field ), order };
    }

    // ServerCalls or ClientCalls: names, or names with what they declare.
    static auto DescribeCalls( lua_State *lua, const int table, const char *key, const bool isForServer, eastl::vector<BehaviourCall> &calls ) -> void {
        const LuaStackScope scope{ lua };

        if ( lua_getfield( lua, table, key ) != LUA_TTABLE ) {
            return;
        }

        const auto declared{ lua_gettop( lua ) };
        lua_pushnil( lua );

        while ( lua_next( lua, declared ) ) {
            const auto value{ lua_gettop( lua ) };
            BehaviourCall call{ .mIsForServer = isForServer };

            // Only real strings: converting a number key would confuse lua_next.
            if ( lua_type( lua, value - 1 ) == LUA_TSTRING ) {
                call.mName = lua_tostring( lua, value - 1 );
            }
            else if ( lua_type( lua, value ) == LUA_TSTRING ) {
                call.mName = lua_tostring( lua, value );
            }

            if ( lua_istable( lua, value ) ) {
                const LuaStackScope inner{ lua };
                call.mRequiresOwner = lua_getfield( lua, value, kRequiresOwnerKey ) != LUA_TBOOLEAN || lua_toboolean( lua, -1 );
                call.mIsReliable = !ReadBool( lua, value, kUnreliableKey );
            }

            if ( !call.mName.empty() ) {
                calls.push_back( eastl::move( call ) );
            }

            lua_settop( lua, value - 1 );
        }

        // Every machine has to number them alike, and a table has no order.
        eastl::sort( calls.begin(), calls.end(), []( const BehaviourCall &a, const BehaviourCall &b ) { return a.mName < b.mName; } );
    }

    // The class table at @p table as the editor sees it: kind, attributes and fields from its Properties.
    static auto DescribeClass( lua_State *lua, int table, const std::string &name ) -> BehaviourSchema {
        BehaviourSchema schema{
            .mKind = ParseBehaviourClassKind( ReadString( lua, table, kKindKey ).c_str() ).value_or( BehaviourClassKind::eBehaviour ),
            .mClassName = name.c_str(),
            .mMenu = ReadString( lua, table, kMenuKey ).c_str(),
            .mFileName = ReadString( lua, table, kFileNameKey ).c_str(),
            .mDisallowMultiple = ReadBool( lua, table, kDisallowMultipleKey ),
        };

        ReadStrings( lua, table, kRequireComponentKey, schema.mRequiredComponents );

        if ( schema.mKind == BehaviourClassKind::eScriptableAsset && schema.mFileName.empty() ) {
            schema.mFileName = ( "New " + name ).c_str();
        }

        DescribeCalls( lua, table, kServerCallsKey, true, schema.mCalls );
        DescribeCalls( lua, table, kClientCallsKey, false, schema.mCalls );

        const LuaStackScope scope{ lua };
        schema.mPredicts = lua_getfield( lua, table, kReadInputKey ) == LUA_TFUNCTION && lua_getfield( lua, table, kSimulateKey ) == LUA_TFUNCTION;

        if ( lua_getfield( lua, table, kPropertiesKey ) != LUA_TTABLE ) {
            return schema;
        }

        eastl::vector<eastl::pair<BehaviourField, core::i32>> fields{};
        const auto properties{ lua_gettop( lua ) };
        lua_pushnil( lua );

        while ( lua_next( lua, properties ) ) {
            // Only real strings: converting a number key would confuse lua_next.
            if ( lua_type( lua, -2 ) == LUA_TSTRING ) {
                fields.push_back( DescribeProperty( lua, lua_tostring( lua, -2 ) ) );
            }

            lua_pop( lua, 1 );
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
    static auto PushVector( lua_State *lua, const nlohmann::json &value, Members... members ) -> void {
        Value result{};
        core::usize index{};

        // A vector saved with fewer components reads the missing ones as zero.
        const auto component{ [&]() -> core::f32 {
            const auto position{ index++ };
            return value.is_array() && position < value.size() && value[position].is_number() ? value[position].get<core::f32>() : 0.0f;
        } };

        ( ( result.*members = component() ), ... );
        Push( lua, result );
    }

    static auto PushAsset( LuaSession &session, const std::string &path ) -> void;

    /**
     * Pushes one saved value; nil when it does not fit ( the default is kept ). A component
     * reference pushes nil too, and is recorded to resolve before the first message.
     * @param target The table the value goes into, for that reference.
     */
    static auto PushElement( LuaSession &session, const BehaviourField &field, const nlohmann::json &value, int target, int element, PendingReferences &references ) -> void {
        auto *lua{ session.mMachine.GetState() };

        switch ( field.mType ) {
            case BehaviourFieldType::eVector2: PushVector<abi::Vector2>( lua, value, &abi::Vector2::mX, &abi::Vector2::mY ); return;
            case BehaviourFieldType::eVector3: PushVector<abi::Vector3>( lua, value, &abi::Vector3::mX, &abi::Vector3::mY, &abi::Vector3::mZ ); return;
            case BehaviourFieldType::eVector4: PushVector<abi::Vector4>( lua, value, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW ); return;
            case BehaviourFieldType::eQuaternion: PushVector<abi::Quaternion>( lua, value, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW ); return;
            case BehaviourFieldType::eColor: PushVector<abi::Color>( lua, value, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA ); return;
            default: break;
        }

        if ( field.mType == BehaviourFieldType::eBool && value.is_boolean() ) {
            Push( lua, value.get<bool>() );
            return;
        }

        if ( ( field.mType == BehaviourFieldType::eInt || field.mType == BehaviourFieldType::eFloat ) && value.is_number() ) {
            Push( lua, field.mType == BehaviourFieldType::eInt ? static_cast<core::f64>( value.get<core::i64>() ) : value.get<core::f64>() );
            return;
        }

        if ( field.mType == BehaviourFieldType::eScriptableAsset && value.is_string() ) {
            PushAsset( session, value.get<std::string>() );
            return;
        }

        const bool isText{ field.mType == BehaviourFieldType::eString || field.mType == BehaviourFieldType::eEnum || field.mType == BehaviourFieldType::eAsset };

        if ( isText && value.is_string() ) {
            Push( lua, value.get<std::string>() );
            return;
        }

        const bool isReference{ field.mType == BehaviourFieldType::eActor || field.mType == BehaviourFieldType::eComponent };

        if ( !isReference || !value.is_number_unsigned() || value.get<core::u64>() == 0 ) {
            lua_pushnil( lua );
            return;
        }

        const api::LuaActor actor{ abi::ActorRef{ .mWorld = session.mWorld, .mActor = value.get<core::u64>() } };

        if ( field.mType == BehaviourFieldType::eActor ) {
            Push( lua, actor );
            return;
        }

        lua_pushvalue( lua, target );
        references.push_back( PendingReference{
            .mTarget = LuaReference{ lua },
            .mField = field.mName.c_str(),
            .mElement = element,
            .mActor = actor,
            .mComponent = field.mReference.c_str(),
        } );
        lua_pushnil( lua );
    }

    // ---- Values that aren't fields.

    // Kinds JSON has no word for are objects with one of these keys.
    static constexpr const char *kActorValue{ "actor" };
    static constexpr const char *kQuaternionValue{ "quaternion" };
    static constexpr const char *kColorValue{ "color" };

    /** Tables inside tables, at most: one that holds itself has no end. */
    static constexpr int kMostTableDepth{ 8 };

    static auto ValueJson( lua_State *lua, int index, int depth ) -> nlohmann::json {
        index = lua_absindex( lua, index );

        switch ( lua_type( lua, index ) ) {
            case LUA_TBOOLEAN: return lua_toboolean( lua, index ) != 0;
            case LUA_TNUMBER: {
                const auto number{ lua_tonumber( lua, index ) };
                const auto whole{ static_cast<core::i64>( number ) };
                return static_cast<core::f64>( whole ) == number ? nlohmann::json( whole ) : nlohmann::json( number );
            }
            case LUA_TSTRING: return ToText( lua, index );
            case LUA_TVECTOR: {
                const auto *vector{ lua_tovector( lua, index ) };
                return nlohmann::json::array( { vector[0], vector[1], vector[2] } );
            }
            default: break;
        }

        if ( const auto *vector2{ To<abi::Vector2>( lua, index ) } ) {
            return VectorJson( vector2, &abi::Vector2::mX, &abi::Vector2::mY );
        }

        if ( const auto *vector4{ To<abi::Vector4>( lua, index ) } ) {
            return VectorJson( vector4, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
        }

        if ( const auto *quaternion{ To<abi::Quaternion>( lua, index ) } ) {
            return { { kQuaternionValue, VectorJson( quaternion, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW ) } };
        }

        if ( const auto *color{ To<abi::Color>( lua, index ) } ) {
            return { { kColorValue, VectorJson( color, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA ) } };
        }

        if ( const auto id{ GetReferenceId( lua, index ) }; id != 0 ) {
            return { { kActorValue, id } };
        }

        if ( !lua_istable( lua, index ) || depth >= kMostTableDepth ) {
            return nullptr;
        }

        // A list where it has a first element, a table with names otherwise.
        const LuaStackScope scope{ lua };

        if ( lua_objlen( lua, index ) > 0 ) {
            auto list = nlohmann::json::array();
            ForEachElement( lua, index, [&]( int ) { list.push_back( ValueJson( lua, lua_gettop( lua ), depth + 1 ) ); } );
            return list;
        }

        auto object = nlohmann::json::object();
        lua_pushnil( lua );

        while ( lua_next( lua, index ) ) {
            if ( lua_type( lua, -2 ) == LUA_TSTRING ) {
                object[lua_tostring( lua, -2 )] = ValueJson( lua, lua_gettop( lua ), depth + 1 );
            }

            lua_pop( lua, 1 );
        }

        return object;
    }

    static auto PushValue( LuaSession &session, const nlohmann::json &value ) -> void {
        auto *lua{ session.mMachine.GetState() };
        luaL_checkstack( lua, LUA_MINSTACK, "values" );

        if ( value.is_boolean() ) {
            Push( lua, value.get<bool>() );
            return;
        }

        if ( value.is_number() ) {
            Push( lua, value.get<core::f64>() );
            return;
        }

        if ( value.is_string() ) {
            Push( lua, value.get<std::string>() );
            return;
        }

        if ( value.is_array() ) {
            const bool isVector{ value.size() >= 2 && value.size() <= 4 && std::all_of( value.begin(), value.end(), []( const auto &element ) { return element.is_number(); } ) };

            if ( isVector && value.size() == 2 ) {
                PushVector<abi::Vector2>( lua, value, &abi::Vector2::mX, &abi::Vector2::mY );
            }
            else if ( isVector && value.size() == 3 ) {
                PushVector<abi::Vector3>( lua, value, &abi::Vector3::mX, &abi::Vector3::mY, &abi::Vector3::mZ );
            }
            else if ( isVector ) {
                PushVector<abi::Vector4>( lua, value, &abi::Vector4::mX, &abi::Vector4::mY, &abi::Vector4::mZ, &abi::Vector4::mW );
            }
            else {
                lua_newtable( lua );
                int position{};

                for ( const auto &element: value ) {
                    PushValue( session, element );
                    lua_rawseti( lua, -2, ++position );
                }
            }

            return;
        }

        if ( !value.is_object() ) {
            lua_pushnil( lua );
            return;
        }

        if ( const auto actor{ value.find( kActorValue ) }; actor != value.end() && actor->is_number_unsigned() ) {
            Push( lua, api::LuaActor{ abi::ActorRef{ .mWorld = session.mWorld, .mActor = actor->get<core::u64>() } } );
            return;
        }

        if ( const auto quaternion{ value.find( kQuaternionValue ) }; quaternion != value.end() ) {
            PushVector<abi::Quaternion>( lua, *quaternion, &abi::Quaternion::mX, &abi::Quaternion::mY, &abi::Quaternion::mZ, &abi::Quaternion::mW );
            return;
        }

        if ( const auto color{ value.find( kColorValue ) }; color != value.end() ) {
            PushVector<abi::Color>( lua, *color, &abi::Color::mR, &abi::Color::mG, &abi::Color::mB, &abi::Color::mA );
            return;
        }

        lua_newtable( lua );

        for ( const auto &[key, member]: value.items() ) {
            PushValue( session, member );
            lua_rawsetfield( lua, -2, key.c_str() );
        }
    }

    // The arguments from @p first on, as a JSON array.
    static auto ArgumentsJson( lua_State *lua, const int first ) -> eastl::string {
        auto values = nlohmann::json::array();

        for ( int index{ first }; index <= lua_gettop( lua ); ++index ) {
            values.push_back( ValueJson( lua, index ) );
        }

        return values.dump( -1, ' ', false, nlohmann::json::error_handler_t::replace ).c_str();
    }

    // The slot a behaviour's table stands for; raises a Lua error for anything else.
    static auto CheckBehaviour( lua_State *lua ) -> eastl::pair<scene::Actor *, core::u64> {
        luaL_checktype( lua, 1, LUA_TTABLE );
        lua_rawgetfield( lua, 1, kHandleKey );
        const auto *behaviour{ To<api::LuaBehaviour>( lua, -1 ) };
        lua_pop( lua, 1 );

        if ( !behaviour ) {
            luaL_error( lua, "call it on a behaviour: self:CallServer( ... )" );
        }

        const auto &reference{ behaviour->mReference };
        auto *world{ ScriptContext::FindWorld( reference.mWorld ) };
        auto *actor{ world ? world->FindByID( reference.mActor ) : nullptr };

        if ( !actor ) {
            luaL_error( lua, "the behaviour's actor is gone" );
        }

        return { actor, reference.mInstance };
    }

    // An engine error becomes a Lua error, once everything here is destroyed.
    template<typename Call>
    static auto RunNetworkCall( lua_State *lua, Call &&call ) -> int {
        bool failed{};

        try {
            call();
        } catch ( const std::exception &error ) {
            lua_pushstring( lua, error.what() );
            failed = true;
        }

        if ( failed ) {
            lua_error( lua );
        }

        return 0;
    }

    // self:CallServer( "Use", 3 )
    static auto CallServer( lua_State *lua ) -> int {
        const auto behaviour{ CheckBehaviour( lua ) };
        const auto *method{ luaL_checkstring( lua, 2 ) };
        return RunNetworkCall( lua, [&] { api::Behaviour::SendServerCall( *behaviour.first, behaviour.second, method, ArgumentsJson( lua, 3 ) ); } );
    }

    // self:CallClients( "PlayCreak" )
    static auto CallClients( lua_State *lua ) -> int {
        const auto behaviour{ CheckBehaviour( lua ) };
        const auto *method{ luaL_checkstring( lua, 2 ) };
        return RunNetworkCall( lua, [&] { api::Behaviour::SendClientCall( *behaviour.first, behaviour.second, 0, method, ArgumentsJson( lua, 3 ) ); } );
    }

    // self:CallPlayer( 2, "ShowMessage", "Hello" )
    static auto CallPlayer( lua_State *lua ) -> int {
        const auto behaviour{ CheckBehaviour( lua ) };
        const auto player{ static_cast<core::i32>( luaL_checkinteger( lua, 2 ) ) };
        const auto *method{ luaL_checkstring( lua, 3 ) };
        return RunNetworkCall( lua, [&] { api::Behaviour::SendClientCall( *behaviour.first, behaviour.second, player, method, ArgumentsJson( lua, 4 ) ); } );
    }

    // Pushes a copy of the value on top, so that instances never share one they can change.
    static auto PushCopy( lua_State *lua, int index ) -> void {
        if ( const auto *vector2{ To<abi::Vector2>( lua, index ) } ) {
            Push( lua, *vector2 );
        }
        else if ( const auto *vector4{ To<abi::Vector4>( lua, index ) } ) {
            Push( lua, *vector4 );
        }
        else if ( const auto *quaternion{ To<abi::Quaternion>( lua, index ) } ) {
            Push( lua, *quaternion );
        }
        else if ( const auto *color{ To<abi::Color>( lua, index ) } ) {
            Push( lua, *color );
        }
        else {
            lua_pushvalue( lua, index );
        }
    }

    // Pushes the field's default as declared in the class ( a descriptor's Default, or the value ).
    static auto PushDefault( lua_State *lua, const LuaClass &luaClass, const BehaviourField &field ) -> void {
        const auto base{ lua_gettop( lua ) };
        luaClass.mTable.Push( lua );

        if ( lua_getfield( lua, -1, kPropertiesKey ) == LUA_TTABLE ) {
            lua_rawgetfield( lua, -1, field.mName.c_str() );
        }
        else {
            lua_pushnil( lua );
        }

        if ( IsDescriptor( lua, -1 ) ) {
            lua_getfield( lua, -1, kDefaultKey );
        }

        const auto value{ lua_gettop( lua ) };

        if ( lua_istable( lua, value ) ) {
            lua_newtable( lua );

            ForEachElement( lua, value, [&]( int position ) {
                PushCopy( lua, -1 );
                lua_rawseti( lua, value + 1, position );
            } );
        }
        else {
            PushCopy( lua, value );
        }

        lua_replace( lua, base + 1 );
        lua_settop( lua, base + 1 );
    }

    // Sets the fields of the table at @p self: each its default, or its saved value.
    static auto ApplyFields( LuaSession &session, const LuaClass &luaClass, int self, eastl::string_view fields, const std::string &owner, PendingReferences &references,
        const MissingFields missing ) -> void {
        auto *lua{ session.mMachine.GetState() };
        auto saved = nlohmann::json::parse( fields.begin(), fields.end(), nullptr, false );

        if ( saved.is_discarded() || !saved.is_object() ) {
            Report( engine::ConsoleLogLevel::eWarning, fmt::format( "{}: the saved fields are not valid JSON; using the defaults", owner ) );
            saved = nlohmann::json::object();
        }

        for ( const auto &field: luaClass.mSchema.mFields ) {
            const LuaStackScope scope{ lua };
            const auto found{ saved.find( field.mName.c_str() ) };

            if ( found == saved.end() && missing == MissingFields::eKeep ) {
                continue;
            }

            if ( found != saved.end() && field.mList && found->is_array() ) {
                lua_newtable( lua );
                const auto list{ lua_gettop( lua ) };
                int position{};

                for ( const auto &element: *found ) {
                    ++position;
                    PushElement( session, field, element, list, position, references );
                    lua_rawseti( lua, list, position );
                }
            }
            else if ( found != saved.end() && !field.mList ) {
                PushElement( session, field, *found, self, 0, references );
            }
            else {
                lua_pushnil( lua );
            }

            if ( lua_isnil( lua, -1 ) ) {
                PushDefault( lua, luaClass, field );
            }

            lua_rawsetfield( lua, self, field.mName.c_str() );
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
            if ( !graph.Deserialize( core::YamlParser::Parse( text ), error ) ) {
                return fail( error.c_str() );
            }
        } catch ( const yaml::Exception &exception ) {
            return fail( exception.what() );
        }

        const auto stem{ std::filesystem::u8path( path ).stem().string() };
        const auto compiled{ ScriptGraphCompiler{}.Compile( graph, ScriptLanguage::eLua, eastl::string_view{ stem.data(), stem.size() } ) };

        if ( !compiled.mSuccess ) {
            return fail( compiled.mDiagnostics.empty() ? "the graph does not compile" : compiled.mDiagnostics.front().mMessage.c_str() );
        }

        return std::string{ compiled.mSource.c_str() };
    }

    static auto ReadScript( const std::string &path ) -> std::optional<std::string> {
        std::ifstream stream{ std::filesystem::u8path( path ), std::ios::binary };
        std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        return stream ? std::optional{ std::move( text ) } : std::nullopt;
    }

    // "@Demon.luau", or "@Forest/Demon.luau" if another file is called Demon.luau.
    static auto GetChunkName( LuaSession &session, const std::filesystem::path &file, const std::string &path ) -> std::string {
        auto name{ file.filename() };

        for ( auto folder{ file.parent_path() }; folder.has_filename(); folder = folder.parent_path() ) {
            const auto text{ name.generic_u8string() };
            const auto chunk{ "@" + std::string{ text.begin(), text.end() } };

            if ( session.mChunks.try_emplace( chunk, path ).first->second == path ) {
                return chunk;
            }

            name = folder.filename() / name;
        }

        return "@" + path;
    }

    static auto LoadClass( LuaSession &session, const std::string &path ) -> eastl::optional<LuaClass> {
        static constexpr std::string_view kGraphExtension{ ".mkscriptgraph" };

        const auto fail{ [&]( const std::string &error ) -> eastl::optional<LuaClass> {
            if ( session.mReportErrors ) {
                ReportError( path, error );
            }

            return eastl::nullopt;
        } };

        auto &machine{ session.mMachine };
        auto *lua{ machine.GetState() };
        const LuaStackScope scope{ lua };
        const auto file{ std::filesystem::u8path( path ) };
        const bool graph{ file.extension().string() == kGraphExtension };
        const auto source{ graph ? ReadGraph( session, path ) : ReadScript( path ) };

        if ( !source ) {
            return graph ? eastl::nullopt : fail( "the file could not be read" );
        }

        int results{};
        std::string error{};
        LuaExecutionInfo execution{};

        // A graph's source is written by its compiler, so there is no file to stop in.
        if ( !machine.Run( *source, GetChunkName( session, file, path ), graph ? std::string{} : path, results, execution, error ) ) {
            return fail( error );
        }

        if ( results == 0 || !lua_istable( lua, -results ) ) {
            return fail( "a behaviour or scriptable asset script must return its class table" );
        }

        if ( execution.mWantsNative && !execution.mReason.empty() && session.mReportErrors ) {
            Report( engine::ConsoleLogLevel::eWarning, fmt::format( "{}: not everything runs as native code: {}", path, execution.mReason ) );
        }

        lua_pop( lua, results - 1 );
        const auto table{ lua_gettop( lua ) };

        std::error_code fileError{};
        LuaClass luaClass{ .mWritten = std::filesystem::last_write_time( file, fileError ) };
        luaClass.mSchema = DescribeClass( lua, table, file.stem().string() );

        for ( core::usize index{}; index < abi::kBehaviourMessageCount; ++index ) {
            if ( lua_getfield( lua, table, abi::kBehaviourMessageNames[index] ) == LUA_TFUNCTION ) {
                luaClass.mMessages[index] = LuaReference{ lua };
                luaClass.mInfo.mMessages.set( index );
            }
            else {
                lua_pop( lua, 1 );
            }
        }

        luaClass.mInfo.mExecutionOrder = static_cast<core::i32>( ReadNumber( lua, table, kExecutionOrderKey ).value_or( 0.0 ) );
        luaClass.mInfo.mExecuteInEditMode = ReadBool( lua, table, kExecuteInEditModeKey );

        session.mMetatableFactory.Push( lua );
        lua_pushvalue( lua, table );
        Push( lua, kHandleKey );

        if ( !machine.Call( 2, 1, error ) ) {
            return fail( error );
        }

        luaClass.mMetatable = LuaReference{ lua };
        lua_pushvalue( lua, table );
        luaClass.mTable = LuaReference{ lua };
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

    // Pushes a .mktasset of a Lua class: a table with the saved fields, reading the class for the
    // rest, loaded once per session ( ScriptableAsset.cs is the C# side ). nil when it fails.
    static auto PushAsset( LuaSession &session, const std::string &path ) -> void {
        auto *lua{ session.mMachine.GetState() };

        const auto fail{ [&]( std::string_view error ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "{}: {}", path, error ) );
            lua_pushnil( lua );
        } };

        if ( path.empty() ) {
            lua_pushnil( lua );
            return;
        }

        // Saved paths are relative to the project ( ProjectScripts ).
        const auto file{ ProjectScripts::Resolve( path.c_str() ) };
        const std::string key{ file.GetAbsolute().c_str() };

        if ( const auto found{ session.mAssets.find( key ) }; found != session.mAssets.end() ) {
            found->second.Push( lua );
            return;
        }

        // Known before its fields load, so two assets that reference each other load once.
        session.mAssets.try_emplace( key );
        const auto loaded{ ScriptableAssetFile::Load( file ) };

        if ( !loaded || loaded->mLanguage != ScriptLanguage::eLua ) {
            fail( "not a Lua scriptable asset" );
            return;
        }

        const auto *assetClass{ FindClass( session, loaded->mSource ) };

        if ( !assetClass || assetClass->mSchema.mKind != BehaviourClassKind::eScriptableAsset ) {
            fail( "its class is not a scriptable asset ( Kind = \"ScriptableAsset\" )" );
            return;
        }

        lua_newtable( lua );
        const auto asset{ lua_gettop( lua ) };
        lua_newtable( lua );
        assetClass->mTable.Push( lua );
        lua_setfield( lua, -2, "__index" );
        lua_setmetatable( lua, asset );
        Push( lua, path );
        lua_rawsetfield( lua, asset, "Path" );

        lua_pushvalue( lua, asset );
        session.mAssets[key] = LuaReference{ lua };

        // Assets live outside the scene: their component references resolve now.
        PendingReferences references{};
        ApplyFields( session, *assetClass, asset, loaded->mFields, path, references );
        ResolveReferences( session, references );

        std::string error{};
        assetClass->mTable.Push( lua );
        lua_getfield( lua, -1, kOnEnableKey );

        if ( lua_isfunction( lua, -1 ) ) {
            lua_pushvalue( lua, asset );

            if ( !session.mMachine.Call( 1, 0, error ) ) {
                ReportError( path, error );
            }
        }

        lua_settop( lua, asset );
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

        auto &machine{ found->second->mMachine };
        auto *lua{ machine.GetState() };
        const LuaStackScope scope{ lua };
        std::string error{};
        lua_getglobal( lua, kTickCoroutines );
        Push( lua, static_cast<core::u32>( tick ) );

        if ( !machine.Call( 1, 1, error ) ) {
            ReportError( "Lua coroutines", error );
            return false;
        }

        return lua_toboolean( lua, -1 );
    }

    auto LuaBehaviourRuntime::EndSession( scene::World &world ) -> void {
        mSessions->mByWorld.erase( &world );
    }

    // Loads one of the engine's own chunks; they always compile.
    static auto LoadEngineChunk( LuaSession &session, const char *source, const char *name ) -> void {
        std::string error{};

        if ( !session.mMachine.Load( source, name, error ) ) {
            ReportError( name, error );
            lua_pushnil( session.mMachine.GetState() );
        }
    }

    // For the debugger: "Demon on Oni 3", with what a behaviour has from the engine.
    static auto DescribeTable( lua_State *lua, const int index ) -> LuaDescription {
        const auto *session{ LuaMachine::GetOwner<LuaSession>( lua ) };
        const LuaStackScope scope{ lua };
        const auto table{ lua_absindex( lua, index ) };
        lua_rawcheckstack( lua, 2 );

        if ( !session || lua_rawgetfield( lua, table, kHandleKey ) != LUA_TUSERDATA ) {
            return {};
        }

        for ( const auto &[id, behaviours]: session->mBehaviours ) {
            for ( const auto *behaviour: behaviours ) {
                behaviour->GetSelf().Push( lua );
                const bool isSame{ lua_rawequal( lua, table, -1 ) != 0 };
                lua_pop( lua, 1 );

                if ( !isSame ) {
                    continue;
                }

                const auto *world{ ScriptContext::FindWorld( session->mWorld ) };
                const auto *actor{ world ? world->FindByID( id ) : nullptr };
                const std::string name{ behaviour->GetClassName().c_str() };

                return {
                    .mText = actor ? fmt::format( "{} on {}", name, actor->GetComponent<scene::TagComponent>().GetTag() ) : name,
                    .mMembers = { "Actor", "Enabled", "Transform" },
                    .mHidden = kHandleKey,
                };
            }
        }

        return { .mText = "behaviour", .mHidden = kHandleKey };
    }

    // A state with the scripting API, print, coroutines and ScriptableAsset.Load; @p world is the
    // id of the world its actors belong to ( none for the editor's metadata state ).
    static auto CreateSession( core::u64 world ) -> eastl::unique_ptr<LuaSession> {
        auto session{ eastl::make_unique<LuaSession>( core::CVarRegistry::Get()->GetValue<core::f32>( kTimeLimitSetting, 0.0f ) ) };
        auto &machine{ session->mMachine };
        auto *lua{ machine.GetState() };
        session->mWorld = world;
        machine.SetOwner( session.get() );

        api::RegisterLuaScriptApi( lua );
        ExtendLuaSaveGame( lua );
        ExtendLuaDataTable( lua );
        lua_pushcfunction( lua, &Print, "print" );
        lua_setglobal( lua, "print" );
        lua_newtable( lua );
        lua_setglobal( lua, "Shared" );
        lua_pushcfunction( lua, []( lua_State *state ) {
            LuaDebugger::Get().OnCoroutineError( lua_tothread( state, 1 ), luaL_checkstring( state, 2 ) );
            return 0;
        }, kCoroutineError );
        lua_setglobal( lua, kCoroutineError );

        // Only what runs in a world, and only where somebody can look at it.
        if ( world != 0 && ProjectScripts::IsEditor() ) {
            LuaDebugger::Get().Attach( machine, &DescribeTable );
            machine.SetDebugger( &LuaDebugger::Get() );
        }

        lua_newtable( lua );
        lua_pushcfunction( lua, []( lua_State *state ) {
            PushAsset( *LuaMachine::GetOwner<LuaSession>( state ), luaL_checkstring( state, 1 ) );
            return 1;
        }, "Load" );
        lua_setfield( lua, -2, "Load" );
        lua_setglobal( lua, "ScriptableAsset" );

        std::string error{};
        LoadEngineChunk( *session, kCoroutineScheduler, "=coroutines" );

        if ( !machine.Call( 0, 0, error ) ) {
            ReportError( "Lua coroutines", error );
        }

        // Methods of every behaviour, beside those the chunk gave it.
        lua_getglobal( lua, kBehaviourBase );
        lua_pushcfunction( lua, &CallServer, "CallServer" );
        lua_setfield( lua, -2, "CallServer" );
        lua_pushcfunction( lua, &CallClients, "CallClients" );
        lua_setfield( lua, -2, "CallClients" );
        lua_pushcfunction( lua, &CallPlayer, "CallPlayer" );
        lua_setfield( lua, -2, "CallPlayer" );
        lua_pop( lua, 1 );

        LoadEngineChunk( *session, kMetatableFactory, "=behaviour" );
        session->mMetatableFactory = LuaReference{ lua };
        LoadEngineChunk( *session, kFindComponent, "=components" );

        if ( machine.Call( 0, 1, error ) ) {
            session->mFindComponent = LuaReference{ lua };
        }

        machine.Seal();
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
        auto &session{ GetSession( world ) };
        auto &machine{ session.mMachine };
        auto *lua{ machine.GetState() };
        const LuaStackScope scope{ lua };
        const std::string source{ code.data(), code.size() };
        std::string printed{};
        std::string error{};
        int results{};

        // An expression gives its value back; anything else runs as a chunk. Compiling says which.
        const auto expression{ fmt::format( "return {}", source ) };
        const bool isExpression{ machine.Load( expression, "=console", error ) };

        session.mPrinted = &printed;
        const bool succeeded{ machine.RunConsole( isExpression ? expression : source, results, error ) };
        session.mPrinted = nullptr;

        output = ( printed + ( succeeded ? JoinValues( lua, results ) : error ) ).c_str();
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

        auto *lua{ session.mMachine.GetState() };
        const std::string name{ info.mSlot.mSource.GetC_Str() };
        PendingReferences references{};

        lua_newtable( lua );
        const auto self{ lua_gettop( lua ) };
        Push( lua, api::LuaBehaviour{ info.mReference } );
        lua_rawsetfield( lua, self, kHandleKey );
        ApplyFields( session, *luaClass, self, info.mSlot.mFields, name, references );
        luaClass->mMetatable.Push( lua );
        lua_setmetatable( lua, self );

        return eastl::make_unique<LuaBehaviourInstance>( session, *luaClass, name, info.mReference.mActor, eastl::move( references ) );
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

    auto GetLuaBehaviour( lua_State *lua ) -> int {
        const auto self{ Check<LuaActor>( lua, 1 ) };
        const auto name{ Check<eastl::string_view>( lua, 2 ) };
        const auto &behaviours{ LuaMachine::GetOwner<LuaSession>( lua )->mBehaviours };

        if ( const auto found{ behaviours.find( self.mReference.mActor ) }; found != behaviours.end() ) {
            for ( const auto *behaviour: found->second ) {
                if ( behaviour->GetClassName() == name ) {
                    behaviour->GetSelf().Push( lua );
                    return 1;
                }
            }
        }

        lua_pushnil( lua );
        return 1;
    }

}// namespace mikoto::scripting::api
