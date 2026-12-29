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


#ifndef MIKOTO_SCRIPTING_GAME_FLOW_HH
#define MIKOTO_SCRIPTING_GAME_FLOW_HH

#include <future>

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/YamlParser.hh>

#include <Filesystem/Path.hh>

#include <Scene/World.hh>
#include <Scene/WorldSystem.hh>

#include <Scripting/Game/GameClasses.hh>
#include <Scripting/Game/GameUiInput.hh>

namespace mikoto::scene {
    class Actor;
}

namespace mikoto::scripting {

    /**
     * Unreal's game framework on a playing world:
     * https://dev.epicgames.com/documentation/unreal-engine/gameplay-framework-in-unreal-engine
     *
     * A game plays one world from start to stop. Under a root actor "Game" it keeps the game
     * layer, which no level owns:
     *   Game Instance   the project's GameInstance and every GameInstanceSubsystem, from Play
     *                   start to stop ( Unreal's UGameInstance and its subsystems )
     *   Level rules     the level's GameMode and GameState and every WorldSubsystem, rebuilt
     *                   with each level
     *   Screen fade     an overlay canvas for fades between scenes
     * Beside it are the level ( the scene Play started with, or the last LoadScene: Unreal's
     * persistent level ) and the sub-scenes streamed in under it ( LoadSceneAdditive ).
     *
     * Opening a level changes the world's actors and settings in place, so the Game Instance's
     * script objects, their private state and their coroutines live on: every runtime keeps its
     * state per world. The game layer's objects are behaviours of their own kinds and run
     * before every level behaviour.
     */
    class GameFlowWorldSystem final : public scene::WorldSystem {
    public:
        auto Attach( scene::World &world ) -> void override;
        auto Detach( scene::World &world ) -> void override;

        auto Update( scene::WorldFrame &frame ) -> void override;

        auto OnClear( scene::World &world ) -> void override;
        auto OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void override;

        /** Opens the scene at @p path as the level ( Unreal's OpenLevel ), fading over
         * @p fadeSeconds. With @p loadingScene, that scene shows while @p path loads.
         */
        auto LoadScene( eastl::string_view path, core::f32 fadeSeconds, eastl::string_view loadingScene ) -> void;

        /** Streams a scene in under the level, or out again ( Unreal's level streaming ). */
        auto LoadSceneAdditive( eastl::string_view path ) -> void;

        /** Removes the actors of a scene that was loaded on top of the level. */
        auto UnloadScene( eastl::string_view path ) -> void;

        /** Covers the screen with @p color over @p seconds, or uncovers it. */
        auto FadeOut( core::f32 seconds, const core::float4 &color ) -> void;

        /** Shows the picture again over the given time. */
        auto FadeIn( core::f32 seconds ) -> void;

        MKT_NODISCARD auto GetPhase() const -> scene::WorldPhase override;

        MKT_NODISCARD auto IsLoading() const -> bool;
        MKT_NODISCARD auto GetActiveScene() const -> const eastl::string &;
        MKT_NODISCARD auto IsSceneLoaded( eastl::string_view path ) const -> bool;

        /** Goes up with every level that opens, the same one again included. */
        MKT_NODISCARD auto GetLevelNumber() const -> core::u32;

        /** Coarse: 0 when asked, a third once read, two thirds once parsed, 1 once loaded. */
        MKT_NODISCARD auto GetLoadingProgress() const -> core::f32;

        MKT_NODISCARD auto GetFadeAmount() const -> core::f32;

        /** The actors holding the Game Instance objects and the level rules. */
        MKT_NODISCARD auto GetInstanceActor() const -> scene::Actor *;
        MKT_NODISCARD auto GetLevelActor() const -> scene::Actor *;

        /** The project-relative path of the scene Play starts with, for ActiveScene; the editor
         * and the runtime set it before Play. Empty uses the scene's name.
         */
        static auto SetStartScene( eastl::string_view path ) -> void;

        /** Application.Quit: the runtime closes the game after the frame; the editor's Play ignores
         * it, as Unity's does.
         */
        static auto RequestQuit() -> void;

        /** Whether a script asked to quit since the last call. */
        MKT_NODISCARD static auto ConsumeQuitRequest() -> bool;

        /** The project's classes, set by the editor and the runtime with the project. */
        static auto SetProjectClasses( const GameClasses &classes ) -> void;
        MKT_NODISCARD static auto GetProjectClasses() -> const GameClasses &;

        /** The execution order of the game layer's behaviours, below every level behaviour's:
         * the Game Instance first, then the level rules. Empty for other actors.
         */
        MKT_NODISCARD static auto FindExecutionOrder( const scene::World &world, core::u64 actor ) -> eastl::optional<core::i32>;

        /** The system of @p world, if it has one. */
        MKT_NODISCARD static auto Find( const scene::World &world ) -> GameFlowWorldSystem *;

        static auto Register() -> void;
        static auto Unregister() -> void;

    private:
        // [Internal types]

        /** A scene being read on a worker thread. */
        struct PendingRead {
            eastl::string mPath{};
            std::future<yaml::Node> mDocument{};

            MKT_NODISCARD auto IsReady() const -> bool;
        };

        /** An open-level request, through its stages. */
        struct LevelRequest {
            enum class Stage : core::u8 {
                eCovering,       // fading out while the files read
                eShowingLoading, // the loading scene is the level; the target still reads
                eSwitching,      // covered: the target replaces the level once read
            };

            Stage mStage{ Stage::eCovering };
            PendingRead mTarget{};
            eastl::optional<PendingRead> mLoading{};
            core::f32 mFadeSeconds{};
        };

        struct SubScene {
            eastl::string mPath{};
            eastl::vector<core::u64> mRoots{};
        };

    private:
        // [Internal usage]
        auto EndGame() -> void;
        auto BeginGame( scene::World &world ) -> void;

        auto UpdateLevelRequest( scene::World &world ) -> void;
        auto UpdateAdditiveReads( scene::World &world ) -> void;
        auto UpdateFade( scene::World &world, core::f32 deltaTime ) -> void;

        /** Replaces the level and its sub-scenes with @p document's scene, and rebuilds the
         * level rules. On failure the world keeps the game layer and nothing else.
         */
        auto SwitchLevel( scene::World &world, const eastl::string &path, const yaml::Node &document ) -> void;
        auto RemoveActors( scene::World &world, eastl::span<const core::u64> ids ) -> void;

        auto CreateGameLayer( scene::World &world ) -> void;
        auto CreateLevelRules( scene::World &world ) -> void;

        MKT_NODISCARD static auto StartRead( eastl::string_view path ) -> PendingRead;

    private:
        scene::World *mWorld{};
        bool mPlaying{};
        GameUiInput mUiInput{};

        core::u64 mGameRoot{};
        core::u64 mInstanceActor{};
        core::u64 mLevelActor{};
        core::u64 mFadeActor{};

        eastl::string mLevelPath{};
        core::u32 mLevelNumber{};
        eastl::vector<core::u64> mLevelRoots{};
        eastl::vector<SubScene> mSubScenes{};
        eastl::vector<PendingRead> mAdditiveReads{};
        eastl::optional<LevelRequest> mLevelRequest{};
        core::f32 mProgress{ 1.0f };

        core::float4 mFadeColor{ 0.0f, 0.0f, 0.0f, 1.0f };
        core::f32 mFadeAmount{};
        core::f32 mFadeTarget{};
        core::f32 mFadeSpeed{};
    };

}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_GAME_FLOW_HH
