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


#ifndef MIKOTO_SCRIPT_REFLECTION_HH
#define MIKOTO_SCRIPT_REFLECTION_HH

// Reflection for native behaviours, in Unreal's way: macros mark what the editor sees, and
// MikotoHeaderTool ( Unreal Header Tool's counterpart ) reads them from the module's headers and
// writes the code that describes each class. https://www.unrealengine.com/blog/unreal-property-system-reflection
//
//     MKT_ENUM()
//     enum class AimMode { Nearest, Strongest };
//
//     MKT_CLASS( Menu = "Gameplay/Turret", RequireComponent = ( "Collider" ), ExecutionOrder = 10 )
//     class Turret final : public mikoto::script::Behaviour {
//         MKT_GENERATED_BODY()
//
//     public:
//         MKT_PROPERTY( Category = "Aim", Range = ( 0, 360 ), Tooltip = "Degrees per second" )
//         float mTurnSpeed{ 90.0f };
//
//         MKT_PROPERTY()
//         AimMode mAim{ AimMode::Nearest };
//
//         MKT_PROPERTY()
//         std::vector<std::optional<mikoto::script::Light>> mLamps{};
//
//         auto Update() -> void override;
//     };
//
// A class derived from ScriptableAsset instead of Behaviour is data in a file of its own ( Unity's
// ScriptableObject ): its Menu names the Content Browser's Create entry and FileName the new file.
//
//     MKT_CLASS( Menu = "Color scheme ( C++ )", FileName = "Color scheme" )
//     class ColorScheme final : public mikoto::script::ScriptableAsset {
//         MKT_GENERATED_BODY()
//
//     public:
//         MKT_PROPERTY()
//         mikoto::script::Color Primary{ 1.0f, 0.55f, 0.2f, 1.0f };
//     };
//
// A field `const ColorScheme *Scheme{}` then refers to one such file; every field that names the
// same file shares one loaded copy.
//
// Specifiers ( Unreal's names where they exist, Unity's otherwise ):
//   class     Menu = "Group/Name", RequireComponent = ( "Rigidbody", "Health" ), DisallowMultiple,
//             ExecutionOrder = n, ExecuteInEditMode; FileName = "..." for scriptable assets
//   property  Category or Header = "...", Tooltip = "...", Range = ( min, max ), ClampMin = n,
//             ClampMax = n, Multiline or Multiline = lines, HideInInspector; EditAnywhere is the default;
//             Replicated ( every machine of a game gets the server's value ), Predicted ( Replicated, and Simulate
//             changes it ), OnChanged = "Function" ( hears of a new value, with the old one if it takes it )
//   function  Callable ( listed for script graphs ); ServerCall ( players call it, the server runs it ), with
//             RequiresOwner = false for one that anybody may call; ClientCall ( the server calls it, the players
//             run it ); Unreliable ( may get lost ). What OnChanged names needs MKT_FUNCTION() too.
//
// Field types: bool, integers, float, double, std::string, Vector2/3/4, Quaternion, Color,
// MKT_ENUM enums, std::optional<Actor>, std::optional<Light> ( any engine component ), pointers
// to reflected behaviours, const pointers to reflected scriptable assets, asset references
// ( Texture, Material, Model, Prefab, SceneAsset, AudioClip, VideoClip, ShaderFile ), and std::vector of any
// of these.

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include "MikotoJson.hh"
#include "MikotoScriptApi.g.hh"

// Markers for MikotoHeaderTool; the compiler sees nothing.
#define MKT_CLASS( ... )
#define MKT_PROPERTY( ... )
#define MKT_FUNCTION( ... )
#define MKT_ENUM( ... )

/** In a reflected class's body: lets the generated description reach private fields. */
#define MKT_GENERATED_BODY() friend struct ::mikoto::script::Reflection;

namespace mikoto::script {

    class AssetCache;

    /** Data in a .mktasset file, shared by every field that refers to the file ( Unity's
     * ScriptableObject ). Derive from it with MKT_CLASS and MKT_PROPERTY fields; the engine
     * creates the file from the Content Browser's Create menu and edits it in the asset window.
     */
    class ScriptableAsset {
    public:
        /** The file it was loaded from, relative to the project. */
        auto GetAssetPath() const -> const std::string & {
            return mAssetPath;
        }

        virtual ~ScriptableAsset() = default;

    private:
        friend class AssetCache;

    private:
        std::string mAssetPath{};
    };

    // The game framework's script objects ( GameFlow.hh in the engine ), as Unreal
    // has them. The engine creates them on the game layer's actors, never on a level's, so they
    // are behaviours: Awake is Unreal's Init or Initialize, OnDestroy its Shutdown or
    // Deinitialize. MKT_CLASS them like any behaviour; GetGameInstance<T>() and the others in
    // MikotoBehaviourModule.hh find them.

    /** The game's own object, from Play start to stop ( Unreal's UGameInstance ); Project
     * Settings > Game classes names the project's class.
     */
    class GameInstance : public Behaviour {};

    /** Lives as long as the Game Instance ( UGameInstanceSubsystem ); every such class is
     * created once, at Play start, with no registration.
     */
    class GameInstanceSubsystem : public Behaviour {};

    /** A level's rules ( AGameMode ), created with each level: the scene's class, else the
     * project's default.
     */
    class GameMode : public Behaviour {};

    /** A level's shared state ( AGameState ), created with each level. */
    class GameState : public Behaviour {};

    /** A service of one level ( UWorldSubsystem ); every such class is created with each level. */
    class WorldSubsystem : public Behaviour {};

    /** A file of the project a field refers to, by its path relative to the project. */
    template<typename Derived>
    struct AssetReference {
        std::string mPath{};

        auto IsEmpty() const -> bool {
            return mPath.empty();
        }

        auto operator==( const AssetReference & ) const -> bool = default;
    };

    /** A field that names a texture. The Inspector offers only textures for it. */
    struct Texture : AssetReference<Texture> {
        static constexpr const char *kAssetKind{ "Texture" };
    };

    /** A field that names a material. */
    struct Material : AssetReference<Material> {
        static constexpr const char *kAssetKind{ "Material" };
    };

    /** A field that names a model. */
    struct Model : AssetReference<Model> {
        static constexpr const char *kAssetKind{ "Model" };
    };

    /** An actor hierarchy file; Actor::InstantiatePrefab( prefab.mPath, ... ) copies it into the scene. */
    struct Prefab : AssetReference<Prefab> {
        static constexpr const char *kAssetKind{ "Prefab" };
    };

    /** A field that names a scene. */
    struct SceneAsset : AssetReference<SceneAsset> {
        static constexpr const char *kAssetKind{ "Scene" };
    };

    /** A sound file; AudioSource::PlayClip( clip.mPath ) plays it. */
    struct AudioClip : AssetReference<AudioClip> {
        static constexpr const char *kAssetKind{ "AudioClip" };
    };

    /** A field that names a video. */
    struct VideoClip : AssetReference<VideoClip> {
        static constexpr const char *kAssetKind{ "Video" };
    };

    /** A shader file of the project; ComputeShader::Load( shader.mPath ) and ShaderMaterial::Load run it. */
    struct ShaderFile : AssetReference<ShaderFile> {
        static constexpr const char *kAssetKind{ "Shader" };
    };

    /** An enum's name, and its values with their names in declaration order, for MKT_ENUM
     * enums ( MikotoHeaderTool writes each ).
     */
    template<typename T>
    struct EnumInfo;

    template<typename T>
    concept ReflectedEnum = std::is_enum_v<T> && requires {
        EnumInfo<T>::kName;
        EnumInfo<T>::kNames;
        EnumInfo<T>::kValues;
    };

    template<typename T>
    concept AssetField = requires( const T &value ) {
        T::kAssetKind;
        value.mPath;
    };

    template<typename T>
    concept EngineComponent = requires { T::kComponentType; };

    template<typename T>
    concept BehaviourClass = std::is_base_of_v<Behaviour, T>;

    template<typename T>
    concept AssetClass = std::is_base_of_v<ScriptableAsset, T>;

    /** What MKT_CLASS may mark. */
    template<typename T>
    concept ReflectedClass = BehaviourClass<T> || AssetClass<T>;

    /** While saved fields load: references to behaviours wait until every behaviour of the
     * frame exists, and are set before the first message ( as Unity links references after
     * loading the scene ).
     */
    struct FieldContext {
        std::uint64_t mWorld{};
        std::vector<std::function<void()>> mPending{};
    };

    /** Finds live behaviours of the module; defined with the module's registry. */
    auto FindBehaviour( std::uint64_t world, std::uint64_t actor, const std::type_info &type ) -> Behaviour *;
    auto GetBehaviourClassName( const std::type_info &type ) -> std::string;

    /** The scriptable asset at @p path ( relative to the project ), loaded once; null when the
     * file is missing or is not a native asset. Defined with the module's registry.
     */
    auto LoadScriptableAsset( const std::string &path ) -> const ScriptableAsset *;

    /** How a field type is saved: its schema type ( BehaviourSchema.hh ), what it refers to,
     * and its JSON form. Only the types below can be saved.
     */
    template<typename T>
    struct FieldTraits;

    /** Defaults for the traits: a single value, no reference, no enum names. */
    struct FieldTraitsBase {
        static constexpr bool kList{};

        static auto Reference() -> std::string {
            return {};
        }

        static auto EnumNames() -> std::vector<std::string> {
            return {};
        }
    };

    template<>
    struct FieldTraits<bool> : FieldTraitsBase {
        static constexpr const char *kType{ "Bool" };

        static auto Read( const json::Value &value, bool &field, FieldContext & ) -> void {
            field = value.AsBool( field );
        }

        static auto Write( const bool &field ) -> json::Value {
            return json::Value::Bool( field );
        }
    };

    template<typename T>
        requires( std::is_integral_v<T> && !std::is_same_v<T, bool> )
    struct FieldTraits<T> : FieldTraitsBase {
        static constexpr const char *kType{ "Int" };

        static auto Read( const json::Value &value, T &field, FieldContext & ) -> void {
            field = value.As<T>().value_or( field );
        }

        static auto Write( const T &field ) -> json::Value {
            return json::Value::From( field );
        }
    };

    template<typename T>
        requires std::is_floating_point_v<T>
    struct FieldTraits<T> : FieldTraitsBase {
        static constexpr const char *kType{ "Float" };

        static auto Read( const json::Value &value, T &field, FieldContext & ) -> void {
            field = value.As<T>().value_or( field );
        }

        static auto Write( const T &field ) -> json::Value {
            return json::Value::From( field );
        }
    };

    template<>
    struct FieldTraits<std::string> : FieldTraitsBase {
        static constexpr const char *kType{ "String" };

        static auto Read( const json::Value &value, std::string &field, FieldContext & ) -> void {
            field = value.IsString() ? value.AsString() : field;
        }

        static auto Write( const std::string &field ) -> json::Value {
            return json::Value::String( field );
        }
    };

    /** Vectors, quaternions and colours: JSON arrays of their components, in member order. */
    template<typename T, auto... Members>
    struct VectorFieldTraits : FieldTraitsBase {
        static auto Read( const json::Value &value, T &field, FieldContext & ) -> void {
            if ( !value.IsArray() ) {
                return;
            }

            const auto &elements{ value.GetElements() };
            std::size_t index{};

            // A vector saved with fewer components keeps the rest.
            ( ( field.*Members = index < elements.size() ? elements[index].As<float>().value_or( field.*Members ) : field.*Members, ++index ), ... );
        }

        static auto Write( const T &field ) -> json::Value {
            auto array{ json::Value::Array() };
            ( array.Add( json::Value::From( field.*Members ) ), ... );
            return array;
        }
    };

    template<>
    struct FieldTraits<Vector2> : VectorFieldTraits<Vector2, &Vector2::mX, &Vector2::mY> {
        static constexpr const char *kType{ "Vector2" };
    };

    template<>
    struct FieldTraits<Vector3> : VectorFieldTraits<Vector3, &Vector3::mX, &Vector3::mY, &Vector3::mZ> {
        static constexpr const char *kType{ "Vector3" };
    };

    template<>
    struct FieldTraits<Vector4> : VectorFieldTraits<Vector4, &Vector4::mX, &Vector4::mY, &Vector4::mZ, &Vector4::mW> {
        static constexpr const char *kType{ "Vector4" };
    };

    template<>
    struct FieldTraits<Quaternion> : VectorFieldTraits<Quaternion, &Quaternion::mX, &Quaternion::mY, &Quaternion::mZ, &Quaternion::mW> {
        static constexpr const char *kType{ "Quaternion" };
    };

    template<>
    struct FieldTraits<Color> : VectorFieldTraits<Color, &Color::mR, &Color::mG, &Color::mB, &Color::mA> {
        static constexpr const char *kType{ "Color" };
    };

    template<ReflectedEnum T>
    struct FieldTraits<T> : FieldTraitsBase {
        static constexpr const char *kType{ "Enum" };

        static auto Reference() -> std::string {
            return EnumInfo<T>::kName;
        }

        static auto EnumNames() -> std::vector<std::string> {
            return { std::begin( EnumInfo<T>::kNames ), std::end( EnumInfo<T>::kNames ) };
        }

        /** Enums save the value's name, so reordering them keeps saved values. */
        static auto Read( const json::Value &value, T &field, FieldContext & ) -> void {
            for ( std::size_t index{}; index < std::size( EnumInfo<T>::kNames ); ++index ) {
                if ( value.AsString() == EnumInfo<T>::kNames[index] ) {
                    field = EnumInfo<T>::kValues[index];
                }
            }
        }

        static auto Write( const T &field ) -> json::Value {
            for ( std::size_t index{}; index < std::size( EnumInfo<T>::kValues ); ++index ) {
                if ( EnumInfo<T>::kValues[index] == field ) {
                    return json::Value::String( EnumInfo<T>::kNames[index] );
                }
            }

            return json::Value::String( {} );
        }
    };

    /** The saved form of a reference: the actor's id, 0 for none. */
    inline auto ReadActorId( const json::Value &value ) -> std::uint64_t {
        return value.As<std::uint64_t>().value_or( 0 );
    }

    template<>
    struct FieldTraits<std::optional<Actor>> : FieldTraitsBase {
        static constexpr const char *kType{ "Actor" };

        static auto Read( const json::Value &value, std::optional<Actor> &field, FieldContext &context ) -> void {
            const auto id{ ReadActorId( value ) };
            field = id == 0 ? std::nullopt : std::optional<Actor>{ Actor{ ActorRef{ .mWorld = context.mWorld, .mActor = id } } };
        }

        static auto Write( const std::optional<Actor> &field ) -> json::Value {
            return json::Value::From( field ? field->GetReference().mActor : std::uint64_t{} );
        }
    };

    template<EngineComponent T>
    struct FieldTraits<std::optional<T>> : FieldTraitsBase {
        static constexpr const char *kType{ "Component" };

        static auto Reference() -> std::string {
            return scripting::abi::kComponentTypeNames[static_cast<std::size_t>( T::kComponentType )];
        }

        static auto Read( const json::Value &value, std::optional<T> &field, FieldContext &context ) -> void {
            const auto id{ ReadActorId( value ) };
            field = std::nullopt;

            if ( id != 0 ) {
                context.mPending.push_back( [&field, actor = Actor{ ActorRef{ .mWorld = context.mWorld, .mActor = id } }] {
                    field = actor.GetComponent<T>();
                } );
            }
        }

        static auto Write( const std::optional<T> &field ) -> json::Value {
            return json::Value::From( field ? field->GetReference().mActor : std::uint64_t{} );
        }
    };

    template<BehaviourClass T>
    struct FieldTraits<T *> : FieldTraitsBase {
        static constexpr const char *kType{ "Component" };

        static auto Reference() -> std::string {
            return GetBehaviourClassName( typeid( T ) );
        }

        static auto Read( const json::Value &value, T *&field, FieldContext &context ) -> void {
            const auto id{ ReadActorId( value ) };
            field = nullptr;

            if ( id != 0 ) {
                context.mPending.push_back( [&field, world = context.mWorld, id] {
                    field = static_cast<T *>( FindBehaviour( world, id, typeid( T ) ) );
                } );
            }
        }

        static auto Write( T *const &field ) -> json::Value {
            return json::Value::From( field ? field->GetReference().mActor : std::uint64_t{} );
        }
    };

    template<AssetClass T>
    struct FieldTraits<const T *> : FieldTraitsBase {
        static constexpr const char *kType{ "ScriptableAsset" };

        static auto Reference() -> std::string {
            return GetBehaviourClassName( typeid( T ) );
        }

        static auto Read( const json::Value &value, const T *&field, FieldContext & ) -> void {
            const auto path{ value.IsString() ? value.AsString() : std::string{} };
            field = path.empty() ? nullptr : dynamic_cast<const T *>( LoadScriptableAsset( path ) );
        }

        static auto Write( const T *const &field ) -> json::Value {
            return json::Value::String( field ? field->GetAssetPath() : std::string{} );
        }
    };

    template<AssetField T>
    struct FieldTraits<T> : FieldTraitsBase {
        static constexpr const char *kType{ "Asset" };

        static auto Reference() -> std::string {
            return T::kAssetKind;
        }

        static auto Read( const json::Value &value, T &field, FieldContext & ) -> void {
            field.mPath = value.IsString() ? value.AsString() : field.mPath;
        }

        static auto Write( const T &field ) -> json::Value {
            return json::Value::String( field.mPath );
        }
    };

    template<typename T>
    struct FieldTraits<std::vector<T>> {
        using Element = FieldTraits<T>;

        static constexpr const char *kType{ Element::kType };
        static constexpr bool kList{ true };

        static auto Reference() -> std::string {
            return Element::Reference();
        }

        static auto EnumNames() -> std::vector<std::string> {
            return Element::EnumNames();
        }

        /** Sized first: pending references point at the elements. */
        static auto Read( const json::Value &value, std::vector<T> &field, FieldContext &context ) -> void {
            if ( !value.IsArray() ) {
                return;
            }

            const auto &elements{ value.GetElements() };
            field.assign( elements.size(), T{} );

            for ( std::size_t index{}; index < elements.size(); ++index ) {
                Element::Read( elements[index], field[index], context );
            }
        }

        static auto Write( const std::vector<T> &field ) -> json::Value {
            auto array{ json::Value::Array() };

            for ( const auto &element: field ) {
                array.Add( Element::Write( element ) );
            }

            return array;
        }
    };

    /** A saved field of a class: its schema and how to read and write it on an instance. */
    struct FieldInfo {
        std::string mName{};
        std::string mType{};
        std::string mReference{};
        std::vector<std::string> mEnumNames{};
        bool mList{};

        /** MKT_PROPERTY's specifiers, as schema keys ( header, tooltip, min, max, lines, hidden ). */
        json::Value mMetadata{ json::Value::Object() };

        /** The instance is the field's class ( a Behaviour or a ScriptableAsset ). */
        std::function<void( void *, const json::Value &, FieldContext & )> mRead{};
        std::function<json::Value( const void * )> mWrite{};
    };

    // ---------------------------------------------------------------- Structs

    /** Stands for any value, to count what a struct takes. */
    struct AnyValue {
        template<typename T>
        constexpr operator T() const;
    };

    inline constexpr std::size_t kMostStructFields{ 8 };

    /** How many fields the struct has. */
    template<typename T, typename... Values>
    constexpr auto CountFields() -> std::size_t {
        if constexpr ( sizeof...( Values ) < kMostStructFields && requires { T{ Values{}..., AnyValue{} }; } ) {
            return CountFields<T, Values..., AnyValue>();
        }
        else {
            return sizeof...( Values );
        }
    }

    /** Calls @p visit with each field of a struct of at most eight. */
    template<typename T, typename Visit>
    auto VisitFields( T &value, Visit &&visit ) -> void {
        constexpr auto kCount{ CountFields<std::remove_const_t<T>>() };

        if constexpr ( kCount == 1 ) {
            auto &[a]{ value };
            visit( a );
        }
        else if constexpr ( kCount == 2 ) {
            auto &[a, b]{ value };
            ( visit( a ), visit( b ) );
        }
        else if constexpr ( kCount == 3 ) {
            auto &[a, b, c]{ value };
            ( visit( a ), visit( b ), visit( c ) );
        }
        else if constexpr ( kCount == 4 ) {
            auto &[a, b, c, d]{ value };
            ( visit( a ), visit( b ), visit( c ), visit( d ) );
        }
        else if constexpr ( kCount == 5 ) {
            auto &[a, b, c, d, e]{ value };
            ( visit( a ), visit( b ), visit( c ), visit( d ), visit( e ) );
        }
        else if constexpr ( kCount == 6 ) {
            auto &[a, b, c, d, e, f]{ value };
            ( visit( a ), visit( b ), visit( c ), visit( d ), visit( e ), visit( f ) );
        }
        else if constexpr ( kCount == 7 ) {
            auto &[a, b, c, d, e, f, g]{ value };
            ( visit( a ), visit( b ), visit( c ), visit( d ), visit( e ), visit( f ), visit( g ) );
        }
        else if constexpr ( kCount == 8 ) {
            auto &[a, b, c, d, e, f, g, h]{ value };
            ( visit( a ), visit( b ), visit( c ), visit( d ), visit( e ), visit( f ), visit( g ), visit( h ) );
        }
    }

    template<typename T>
    concept FieldType = requires { FieldTraits<T>::kType; };

    /** Reads a value another machine sent: a field type, or a struct of them as an array. False when it is something else. */
    template<typename T>
    auto ReadValue( const json::Value &value, T &result, FieldContext &context ) -> bool {
        if constexpr ( FieldType<T> ) {
            // The traits keep what a value of another kind can't change; here that is an error.
            const auto kind{ FieldTraits<T>::Write( result ).GetKind() };

            if ( !FieldTraits<T>::kList && kind != value.GetKind() ) {
                return false;
            }

            FieldTraits<T>::Read( value, result, context );
            return true;
        }
        else {
            if ( !value.IsArray() ) {
                return false;
            }

            const auto &elements{ value.GetElements() };
            std::size_t index{};
            bool fits{ true };

            VisitFields( result, [&]( auto &field ) {
                fits = fits && index < elements.size() && ReadValue( elements[index], field, context );
                ++index;
            } );

            return fits;
        }
    }

    template<typename T>
    auto WriteValue( const T &value ) -> json::Value {
        if constexpr ( FieldType<T> ) {
            return FieldTraits<T>::Write( value );
        }
        else {
            auto array{ json::Value::Array() };
            VisitFields( value, [&]( const auto &field ) { array.Add( WriteValue( field ) ); } );
            return array;
        }
    }

    /** The arguments of a call on another machine, as text. */
    template<typename... Arguments>
    auto WriteArguments( const Arguments &...arguments ) -> std::string {
        auto array{ json::Value::Array() };
        ( array.Add( WriteValue( arguments ) ), ... );
        return array.Write();
    }

    // ---------------------------------------------------------------- Functions

    /** A reflected function: how to call it with a JSON array. */
    struct FunctionInfo {
        std::string mName{};

        /** MKT_FUNCTION's specifiers, as schema keys ( server, client, requiresOwner, reliable ). */
        json::Value mMetadata{ json::Value::Object() };

        /** Empty when the arguments aren't what it takes. */
        std::function<std::optional<json::Value>( void *, const json::Value &, FieldContext & )> mInvoke{};
    };

    // ---------------------------------------------------------------- Prediction

    /** The base of PredictedBehaviour, without its input's type. */
    class PredictingBehaviour : public Behaviour {
    public:
        virtual auto ReadInputValue() -> json::Value = 0;
        virtual auto SimulateValue( const json::Value &input, float step ) -> bool = 0;
    };

    /**
     * A behaviour its player doesn't wait for: Simulate runs at once on the machine of the actor's owner, on the server when
     * the input gets there, and again on the owner's machine if the server came to another result. It has to come to the same
     * result from the same input: it reads nothing but the input, its own Predicted fields and the actor.
     *
     *     struct PlayerInput {
     *         Vector2 mMove{};
     *         bool mJump{};
     *     };
     *
     *     class PlayerMovement final : public PredictedBehaviour<PlayerInput> { ... };
     */
    template<typename Input>
    class PredictedBehaviour : public PredictingBehaviour {
    protected:
        /** What the player wants now. Called only on the owner's machine, once per step. */
        virtual auto ReadInput() -> Input = 0;

        /** One step of it. */
        virtual auto Simulate( const Input &input, float step ) -> void = 0;

    private:
        auto ReadInputValue() -> json::Value override {
            return WriteValue( ReadInput() );
        }

        auto SimulateValue( const json::Value &value, float step ) -> bool override {
            Input input{};
            FieldContext context{ .mWorld = GetReference().mWorld };

            if ( !ReadValue( value, input, context ) ) {
                return false;
            }

            Simulate( input, step );
            return true;
        }
    };

    /** A reflected class, as MikotoHeaderTool describes it. */
    struct ClassInfo {
        std::string mName{};

        /** MKT_CLASS's specifiers, as schema keys ( menu, requires, disallowMultiple,
         * executionOrder, executeInEditMode ), and the Callable functions.
         */
        json::Value mMetadata{ json::Value::Object() };

        /** Bit i: the class or a reflected base overrides BehaviourMessage i. */
        std::uint64_t mMessages{};

        /** The schema's kind: Behaviour, ScriptableAsset or a game framework kind. */
        const char *mKind{ "Behaviour" };

        /** Empty for abstract classes, which are only bases, and for scriptable assets. */
        std::function<Behaviour *()> mCreate{};

        /** Set instead of mCreate for concrete scriptable asset classes. */
        std::function<ScriptableAsset *()> mCreateAsset{};

        /** Base class fields first, then the class's, in declaration order. */
        std::vector<FieldInfo> mFields{};
        std::vector<FunctionInfo> mFunctions{};

        /** Derived from PredictedBehaviour. */
        bool mPredicts{};

        const std::type_info *mType{};
    };

    /** The generated descriptions' home; MKT_GENERATED_BODY makes it a friend. */
    struct Reflection {
        /** Defined by MikotoHeaderTool for each MKT_CLASS. */
        template<typename Class>
        static auto Describe() -> ClassInfo;

        template<ReflectedClass Class>
        static auto MakeClass( const char *name, const char *metadata, std::uint64_t messages ) -> ClassInfo {
            ClassInfo info{
                .mName = name,
                .mMetadata = json::Value::Parse( metadata ).value_or( json::Value::Object() ),
                .mMessages = messages,
                .mType = &typeid( Class ),
            };

            info.mKind = KindOf<Class>();
            info.mPredicts = std::is_base_of_v<PredictingBehaviour, Class>;

            if constexpr ( std::is_abstract_v<Class> ) {
                // Only a base.
            }
            else if constexpr ( AssetClass<Class> ) {
                info.mCreateAsset = []() -> ScriptableAsset * { return new Class{}; };
            }
            else {
                info.mCreate = []() -> Behaviour * { return new Class{}; };
            }

            return info;
        }

        template<ReflectedClass Class>
        static constexpr auto KindOf() -> const char * {
            if constexpr ( AssetClass<Class> ) {
                return "ScriptableAsset";
            }
            else if constexpr ( std::is_base_of_v<GameInstance, Class> ) {
                return "GameInstance";
            }
            else if constexpr ( std::is_base_of_v<GameInstanceSubsystem, Class> ) {
                return "GameInstanceSubsystem";
            }
            else if constexpr ( std::is_base_of_v<GameMode, Class> ) {
                return "GameMode";
            }
            else if constexpr ( std::is_base_of_v<GameState, Class> ) {
                return "GameState";
            }
            else if constexpr ( std::is_base_of_v<WorldSubsystem, Class> ) {
                return "WorldSubsystem";
            }
            else {
                return "Behaviour";
            }
        }

        /** The instance behind a field's void *: a Behaviour * or a ScriptableAsset *, so a
         * class with several bases still lands on itself.
         */
        template<ReflectedClass Class>
        static auto AsClass( void *self ) -> Class * {
            if constexpr ( AssetClass<Class> ) {
                return static_cast<Class *>( static_cast<ScriptableAsset *>( self ) );
            }
            else {
                return static_cast<Class *>( static_cast<Behaviour *>( self ) );
            }
        }

        template<ReflectedClass Class, typename T>
        static auto MakeField( T Class::*member, const char *name, const char *metadata ) -> FieldInfo {
            using Traits = FieldTraits<T>;

            return {
                .mName = name,
                .mType = Traits::kType,
                .mReference = Traits::Reference(),
                .mEnumNames = Traits::EnumNames(),
                .mList = Traits::kList,
                .mMetadata = json::Value::Parse( metadata ).value_or( json::Value::Object() ),
                .mRead = [member]( void *self, const json::Value &value, FieldContext &context ) {
                    Traits::Read( value, AsClass<Class>( self )->*member, context );
                },
                .mWrite = [member]( const void *self ) {
                    return Traits::Write( AsClass<Class>( const_cast<void *>( self ) )->*member );
                },
            };
        }

        template<ReflectedClass Class, typename Result, typename... Parameters>
        static auto MakeFunction( Result ( Class::*function )( Parameters... ), const char *name, const char *metadata ) -> FunctionInfo {
            return {
                .mName = name,
                .mMetadata = json::Value::Parse( metadata ).value_or( json::Value::Object() ),
                .mInvoke = [function]( void *self, const json::Value &arguments, FieldContext &context ) -> std::optional<json::Value> {
                    std::tuple<std::remove_cvref_t<Parameters>...> values{};
                    const auto &elements{ arguments.GetElements() };
                    std::size_t index{};

                    const bool fits{ std::apply( [&]( auto &...value ) {
                        return ( ( index < elements.size() && ReadValue( elements[index++], value, context ) ) && ... );
                    }, values ) };

                    if ( !fits ) {
                        return std::nullopt;
                    }

                    for ( const auto &resolve: context.mPending ) {
                        resolve();
                    }

                    context.mPending.clear();

                    return std::apply( [&]( auto &...value ) -> json::Value {
                        if constexpr ( std::is_void_v<Result> ) {
                            ( AsClass<Class>( self )->*function )( value... );
                            return json::Value{};
                        }
                        else {
                            return WriteValue( ( AsClass<Class>( self )->*function )( value... ) );
                        }
                    }, values );
                },
            };
        }

        /** A reflected base's fields, functions and messages come first ( MikotoHeaderTool calls it ). */
        template<ReflectedClass Base>
        static auto Inherit( ClassInfo &info ) -> void {
            auto base{ Describe<Base>() };
            info.mMessages |= base.mMessages;
            info.mFields.insert( info.mFields.begin(), base.mFields.begin(), base.mFields.end() );
            info.mFunctions.insert( info.mFunctions.begin(), base.mFunctions.begin(), base.mFunctions.end() );
        }
    };

}// namespace mikoto::script

#endif// MIKOTO_SCRIPT_REFLECTION_HH
