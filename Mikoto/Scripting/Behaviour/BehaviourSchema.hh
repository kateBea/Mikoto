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


#ifndef MIKOTO_SCRIPTING_BEHAVIOUR_SCHEMA_HH
#define MIKOTO_SCRIPTING_BEHAVIOUR_SCHEMA_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

namespace mikoto::scripting {

    /** What a saved field holds, and so how the Inspector draws it and how it is saved:
     *
     *   Bool, Int, Float, String   JSON values ( Enum: the value's name )
     *   Vector2/3/4, Quaternion,   arrays of numbers
     *   Color
     *   Actor, Component           the actor's id ( TagComponent GUID ); 0 is none
     *   Asset, ScriptableAsset     the file's path, relative to the project; "" is none
     *
     * A list field saves an array of these.
     */
    enum class BehaviourFieldType : core::u8 {
        eBool,
        eInt,
        eFloat,
        eString,
        eVector2,
        eVector3,
        eVector4,
        eQuaternion,
        eColor,
        eEnum,
        eActor,
        eComponent,
        eAsset,
        eScriptableAsset,
    };

    /** The kinds of asset a field can reference; each is dropped from the Content Browser. */
    enum class BehaviourAssetKind : core::u8 {
        eTexture,
        eMaterial,
        eModel,
        ePrefab,
        eScene,
        eAudioClip,
        eVideo,
        eShader,
    };

    /** One saved field and its Inspector metadata ( Unity's attributes, Unreal's specifiers ). */
    struct BehaviourField {
        eastl::string mName{};
        BehaviourFieldType mType{ BehaviourFieldType::eFloat };

        /** Component: the engine component or behaviour class. Asset: the kind's name.
         * ScriptableAsset: the class. Enum: the enum's name.
         */
        eastl::string mReference{};

        /** Enum: the values' names, in order. */
        eastl::vector<eastl::string> mEnumNames{};

        /** The class default, as JSON in the saved form. */
        eastl::string mDefault{ "null" };

        /** A heading drawn above the field ( Header ) and its hover text ( Tooltip ). */
        eastl::string mHeader{};
        eastl::string mTooltip{};

        /** Range( min, max ) draws a slider; Min alone clamps from below. */
        eastl::optional<core::f64> mMinimum{};
        eastl::optional<core::f64> mMaximum{};

        /** Multiline: a text box this many lines high; 0 is one line. */
        core::u32 mLines{};

        bool mList{};

        /** HideInInspector: saved, but not drawn. */
        bool mHidden{};

        /** Replicated: in a game that is played together, every machine gets what the server has. */
        bool mIsReplicated{};

        /** Replicated( Predicted ): Simulate changes it, so a correction sets it back as well. */
        bool mIsPredicted{};

        /** The method that hears of a new value, with the old one if it takes it; empty for none. */
        eastl::string mOnChanged{};
    };

    /** A method that is run on other machines ( ServerCall, ClientCall ). */
    struct BehaviourCall {
        eastl::string mName{};

        /** Players call it, and the server runs it; otherwise the server calls it, and the players run it. */
        bool mIsForServer{};

        /** Only the player who owns the actor may call the server. */
        bool mRequiresOwner{ true };

        /** Sent until it arrives. */
        bool mIsReliable{ true };
    };

    /** What a class is: a behaviour, a scriptable asset, or one of the game framework's script
     * objects ( GameFlow.hh ), which the engine creates itself.
     */
    enum class BehaviourClassKind : core::u8 {
        eBehaviour,
        eScriptableAsset,
        eGameInstance,
        eGameInstanceSubsystem,
        eGameMode,
        eGameState,
        eWorldSubsystem,
    };

    /** The kind's name in schemas, C# base classes and Lua's Kind key ( "GameMode", ... ). */
    MKT_NODISCARD auto GetBehaviourClassKindName( BehaviourClassKind kind ) -> eastl::string_view;
    MKT_NODISCARD auto ParseBehaviourClassKind( eastl::string_view name ) -> eastl::optional<BehaviourClassKind>;

    /** A class as the editor sees it: its saved fields and class attributes. */
    struct BehaviourSchema {
        BehaviourClassKind mKind{ BehaviourClassKind::eBehaviour };

        /** C#: the full type name. Lua: the file's stem. C++: the class name. */
        eastl::string mClassName{};

        /** AddComponentMenu, or CreateAssetMenu's menu name for scriptable assets. */
        eastl::string mMenu{};

        /** CreateAssetMenu's file name for a new asset. */
        eastl::string mFileName{};

        /** RequireComponent: engine components and behaviour classes the actor must have. */
        eastl::vector<eastl::string> mRequiredComponents{};

        /** DisallowMultipleComponent: at most one per actor. */
        bool mDisallowMultiple{};

        eastl::vector<BehaviourField> mFields{};
        eastl::vector<BehaviourCall> mCalls{};

        /** It has ReadInput and Simulate, so its owner needn't wait for the server ( PredictedBehaviour ). */
        bool mPredicts{};

        MKT_NODISCARD auto FindField( eastl::string_view name ) const -> const BehaviourField *;

        /** Every field at its default, as the saved fields JSON object. */
        MKT_NODISCARD auto GetDefaults() const -> eastl::string;

        /** The classes a runtime describes, as a JSON array ( the form BehaviourSchema.cs writes:
         * kind, class, menu, fileName, requires, disallowMultiple and fields, each with name,
         * type, reference, enum, default, header, tooltip, min, max, lines, list, hidden, replicated,
         * predicted and onChanged; predicts; and calls, each with name, server, requiresOwner and
         * reliable ). Classes that fail to parse are left out.
         */
        MKT_NODISCARD static auto ParseList( eastl::string_view json ) -> eastl::vector<BehaviourSchema>;
    };

    MKT_NODISCARD auto GetFieldTypeName( BehaviourFieldType type ) -> eastl::string_view;
    MKT_NODISCARD auto ParseFieldType( eastl::string_view name ) -> eastl::optional<BehaviourFieldType>;

    MKT_NODISCARD auto GetAssetKindName( BehaviourAssetKind kind ) -> eastl::string_view;
    MKT_NODISCARD auto ParseAssetKind( eastl::string_view name ) -> eastl::optional<BehaviourAssetKind>;

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_BEHAVIOUR_SCHEMA_HH
