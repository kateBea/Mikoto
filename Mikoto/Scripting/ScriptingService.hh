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


#ifndef MIKOTO_SCRIPTING_SCRIPTING_SERVICE_HH
#define MIKOTO_SCRIPTING_SCRIPTING_SERVICE_HH

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/unique_ptr.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Service.hh>
#include <Core/Singleton.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Scripting/Game/GameCursor.hh>
#include <Scripting/Game/GameTouch.hh>
#include <Scripting/Script.hh>

namespace mikoto::scene {
    class World;
}

namespace mikoto::scripting {

    class DotnetBehaviourRuntime;
    class LuaBehaviourRuntime;
    class NativeBehaviourRuntime;

    /**
     * Owns scripting: the behaviour runtimes of each language, the
     * behaviour system that runs them in every world, gameplay input focus, and the open
     * project's script folders ( ProjectScripts ).
     *
     * Initialize/Shutdown follow the engine service lifetime; every world's behaviours end
     * before the runtimes go. All of it runs on the engine thread.
     */
    class ScriptingService final : public core::SubsystemBase, public core::Singleton<ScriptingService> {
    public:
        explicit ScriptingService();

        auto Shutdown() -> void override;
        auto Initialize() -> void override;
        auto Update( float timeStep ) -> void override;

        /** Opens a project's scripts: paths that scripts and scenes save are relative to it.
         * @param editor Whether the editor runs the project ( Application.IsEditor ).
         */
        auto SetProject( const filesystem::Path &directory, const filesystem::Path &assets, const filesystem::Path &cache, bool editor ) -> void;

        /** Route gameplay input to the focused game view, independently of editor navigation. */
        auto SetInputFocus( bool focused, bool pointerOver ) -> void;

        /** Where the game is on screen: the pointer in it, from ( 0, 0 ) at the top left to
         * ( 1, 1 ), and its size in pixels.
         */
        auto SetGameView( const core::float2 &pointer, const core::float2 &size ) -> void;

        /** The fingers on the game in this frame ( UpdateGameTouch ). */
        auto SetTouches( eastl::vector<GameTouch> touches ) -> void;
        MKT_NODISCARD auto GetTouches() const -> eastl::span<const GameTouch> { return mTouches; }

        /** The game stops running ( its window is minimized ) or runs again; scripts hear of a change. */
        auto SetPaused( bool paused ) -> void;

        /** The cursor as the game wants it; the game's window keeps it up to date. */
        MKT_NODISCARD auto GetCursor() -> GameCursor &;

        MKT_NODISCARD auto GetPointer() const -> const core::float2 &;
        MKT_NODISCARD auto GetViewSize() const -> const core::float2 &;

        MKT_NODISCARD auto HasInputFocus() const -> bool;
        MKT_NODISCARD auto IsPointerOverInput() const -> bool;

        /** Writes a new behaviour from its language's template into the project's scripts
         * folder, named @p name or Behaviour, Behaviour1, ... when it is taken.
         * @return The file a behaviour slot names ( C#: the .cs file; C++: the header, beside its
         * source; Lua: the script ), or an empty path when it could not be written.
         */
        MKT_NODISCARD auto CreateScript( ScriptLanguage language, eastl::string_view name = {} ) -> filesystem::Path;

        /** Writes a template to @p path, never over an existing file; C++ writes a header
         * ( .hh ) and a source ( .cpp ) named as @p path is.
         */
        MKT_NODISCARD auto CreateScript( ScriptLanguage language, const filesystem::Path &path ) -> bool;

        /** The folder a language's scripts live in ( Assets/Scripts/CSharp, Lua or Cpp ). */
        MKT_NODISCARD auto GetScriptDirectory( ScriptLanguage language ) const -> filesystem::Path;

        /** Runs Lua in the world's Lua state ( LuaBehaviourRuntime::Execute ). */
        MKT_NODISCARD auto ExecuteLua( const scene::World &world, eastl::string_view code, eastl::string &output ) -> bool;

        ~ScriptingService() override;

    private:
        bool mInputFocused{ true };
        bool mPointerOverInput{ true };
        bool mPaused{};

        core::float2 mPointer{};
        eastl::vector<GameTouch> mTouches{};
        core::float2 mViewSize{ 1.0f };
        GameCursor mCursor{};

        eastl::unique_ptr<LuaBehaviourRuntime> mLuaBehaviours{};
        eastl::unique_ptr<DotnetBehaviourRuntime> mDotnetBehaviours{};
        eastl::unique_ptr<NativeBehaviourRuntime> mNativeBehaviours{};
    };
}// namespace mikoto::scripting

#endif// MIKOTO_SCRIPTING_SCRIPTING_SERVICE_HH
