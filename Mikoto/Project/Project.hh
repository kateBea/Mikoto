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

#ifndef MIKOTO_PROJECT_PROJECT_HH
#define MIKOTO_PROJECT_PROJECT_HH

#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>

#include <Core/Core.hh>
#include <Core/Types.hh>
#include <Core/Serializer.hh>
#include <Core/ReferenceCounted.hh>

#include <Filesystem/Path.hh>

#include <Physics/PhysicsStep.hh>

#include <Project/ExportSettings.hh>

#include <Platform/InputActions.hh>

#include <EASTL/vector.h>

#include <Scripting/Behaviour/ExecutionOrder.hh>
#include <Scripting/Game/GameClasses.hh>

#include <Assets/Utility.hh>

#include <Renderer/Core/SceneRenderer.hh>
#include <Renderer/Rhi/Types.hh>

#include <Scene/World.hh>
#include <Scene/Camera.hh>
#include <Scene/SceneManager.hh>
#include <Scene/TagsAndLayers.hh>

namespace mikoto::scene {
    class SceneCamera;
}

namespace mikoto::project {

    /** The name and folders of a new project. */
    struct ProjectCreateDescription {
        eastl::string mName{};

        filesystem::Path mAssetsRootDirectory{};
        filesystem::Path mCacheDirectory{};
    };

    /** An open project: its folders, its settings and its scenes. Saved as a `.mktproj` file. */
    class Project final : public core::ISerializable, public core::RevisionTracked {
    public:
        explicit Project( eastl::string_view name );
        explicit Project( const ProjectCreateDescription& desc );

        auto SetCompressionEnabled( bool enabled ) -> void override;

        auto SetCompressTextures( bool enabled ) -> void;

        auto SetName( eastl::string_view name ) -> void;

        auto SetPhysicsStepRate( core::u32 stepsPerSecond ) -> void;

        /** What the project and its exported game run with. Empty leaves it to the editor's preferences, and a game to Vulkan. */
        auto SetGraphicsApi( eastl::optional<renderer::rhi::GraphicsAPI> api ) -> void;

        /** The input actions scripts and the game UI read ( Project Settings ). */
        auto SetInputActions( platform::InputActionMap actions ) -> void;

        /** The script execution order table ( Project Settings ); it overrides the classes'
         * ExecutionOrder attributes.
         */
        auto SetExecutionOrder( eastl::vector<scripting::ExecutionOrderEntry> entries ) -> void;

        /** The Game Instance class and the default GameMode and GameState ( Project Settings >
         * Game classes ).
         */
        auto SetGameClasses( const scripting::GameClasses &classes ) -> void;

        /** The project's tags and layer names ( Project Settings > Tags and layers ). */
        auto SetTagsAndLayers( scene::TagsAndLayers table ) -> void;

        /** How it is exported ( File > Export ). The command line of the player uses the same. */
        auto SetExportSettings( const ExportSettings &settings ) -> void;

        auto SetLocation( const filesystem::Path &file ) -> void;
        auto SetScenePath( const filesystem::Path &file ) -> void;

        /** Asset root and cache in other folders than SetLocation's ( the scene viewer reads another
         * project's assets and caches in a temporary folder ). The project file stores the asset
         * root, relative to itself or absolute on another volume; the cache's place is never saved. */
        auto SetDirectories( const filesystem::Path &assets, const filesystem::Path &cache ) -> void;

        auto SetSceneRendererSettings( renderer::SceneRenderSettings settings ) -> void;

        auto SetMainCamera( const scene::Camera *camera ) -> void;

        /** Reads the editor camera's place and lens from the project's file. */
        auto RestoreMainCamera( scene::Camera &camera ) const -> void;

        auto Deserialize( const filesystem::Path& filename ) -> void override;
        auto Serialize( const filesystem::Path& filename ) const -> void override;

        auto Deserialize( filesystem::FileHandle file ) -> void override;
        auto Serialize( filesystem::FileHandle file ) const -> void override;

        MKT_NODISCARD auto IsCompressionEnabled() const -> bool override;

        MKT_NODISCARD auto GetInputActions() const -> const platform::InputActionMap &;

        MKT_NODISCARD auto GetExecutionOrder() const -> eastl::span<const scripting::ExecutionOrderEntry>;

        MKT_NODISCARD auto GetGameClasses() const -> const scripting::GameClasses &;

        MKT_NODISCARD auto GetTagsAndLayers() const -> const scene::TagsAndLayers &;

        MKT_NODISCARD auto GetExportSettings() const -> const ExportSettings &;

        MKT_NODISCARD auto HasUnsavedChanges() const -> bool;
        MKT_NODISCARD auto GetCompressTextures() const -> bool;
        MKT_NODISCARD auto GetName() const -> eastl::string_view;
        MKT_NODISCARD auto GetPhysicsStepRate() const -> core::u32;
        MKT_NODISCARD auto GetGraphicsApi() const -> eastl::optional<renderer::rhi::GraphicsAPI>;

        /** The same from a project's file, without opening the project. Throws if the file can't be read. */
        MKT_NODISCARD static auto ReadGraphicsApi( const filesystem::Path &file ) -> eastl::optional<renderer::rhi::GraphicsAPI>;

        MKT_NODISCARD auto GetScriptProjectPath() const -> filesystem::Path;
        MKT_NODISCARD auto EnsureScriptProject( const filesystem::Path& scriptCore ) const -> filesystem::Path;

        MKT_NODISCARD auto GetLocation() const -> const filesystem::Path&;
        MKT_NODISCARD auto GetScenePath() const -> const filesystem::Path&;
        MKT_NODISCARD auto GetCacheDirectory() const -> const filesystem::Path&;
        MKT_NODISCARD auto GetAssetsDirectory() const -> const filesystem::Path&;
        MKT_NODISCARD auto GetSceneRendererSettings() const -> const renderer::SceneRenderSettings&;

        /**
         * The editor camera's settings and the renderer settings, written as the project file
         * writes them, as text. For editor undo: snapshots compare as text and ApplyEditorSettings
         * restores one. The camera's pose and orbit distance follow navigation and are left out.
         */
        MKT_NODISCARD static auto CaptureEditorSettings( const scene::SceneCamera &camera, const renderer::SceneRenderSettings &settings ) -> eastl::string;

        /** Applies a project file's camera and renderer settings, for undo. */
        static auto ApplyEditorSettings( eastl::string_view text, scene::SceneCamera &camera, renderer::SceneRenderSettings &settings ) -> void;

    private:
        eastl::string mName{};
        filesystem::Path mLocation{};
        filesystem::Path mScenePath{};

        filesystem::Path mAssetsRootDirectory{};
        filesystem::Path mCacheDirectory{};// what can be rebuilt ( CacheDirectories )

        bool mCompressTextures{ true };
        eastl::optional<renderer::rhi::GraphicsAPI> mGraphicsApi{};

        core::u32 mPhysicsStepRate{ physics::kDefaultFixedStepRate };// Fixed simulation steps per second
        platform::InputActionMap mInputActions{ platform::InputActionMap::CreateDefault() };
        eastl::vector<scripting::ExecutionOrderEntry> mExecutionOrder{};
        scripting::GameClasses mGameClasses{};
        scene::TagsAndLayers mTagsAndLayers{ scene::MakeDefaultTagsAndLayers() };
        ExportSettings mExportSettings{};

        const scene::Camera* mMainCamera{};
        renderer::SceneRenderSettings mSceneRendererSettings{};

        mutable Revision mSerializedRevision{};
        mutable eastl::string mSerializedCameraSettings{};
    };

    using ProjectHandle = core::Ref<Project>;

}

#endif// MIKOTO_PROJECT_PROJECT_HH
