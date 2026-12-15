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
#include <chrono>
#include <exception>
#include <filesystem>

#include <EASTL/algorithm.h>

#include <ankerl/unordered_dense.h>
#include <fmt/format.h>

#include <Core/Profiler.hh>

#include <Engine/RuntimeConsole.hh>

#include <Renderer/Gui/Canvas.hh>

#include <Scene/Actor.hh>
#include <Scene/World.hh>
#include <Scene/Components/CoreComponents.hh>
#include <Scene/Components/RenderingComponents.hh>
#include <Scene/Components/ScriptingComponents.hh>

#include <Scripting/Behaviour/BehaviourRuntime.hh>
#include <Scripting/Behaviour/BehaviourSchema.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Behaviour/ScriptableAssetFile.hh>
#include <Scripting/Game/GameFlow.hh>

namespace mikoto::scripting {

    static constexpr eastl::string_view kSystemName{ "GameFlow" };
    static constexpr eastl::string_view kConsoleCategory{ "Script" };

    // The game layer's actors.
    static constexpr eastl::string_view kGameRootName{ "Game" };
    static constexpr eastl::string_view kInstanceActorName{ "Game Instance" };
    static constexpr eastl::string_view kLevelActorName{ "Level rules" };
    static constexpr eastl::string_view kFadeActorName{ "Screen fade" };
    static constexpr eastl::string_view kFadeElementName{ "Fade" };

    // Below any order a project gives its classes ( Unity's range is about ±32 000 ): the Game
    // Instance initializes before the level rules, which initialize before the level.
    static constexpr core::i32 kGameInstanceOrder{ -32000 };
    static constexpr core::i32 kLevelRulesOrder{ -31000 };

    // The fade draws above every canvas a scene has.
    static constexpr core::i32 kFadeSortOrder{ 1000000 };
    static constexpr core::float2 kFadeReferenceSize{ 1920.0f, 1080.0f };

    // LoadingProgress at each stage of a load.
    static constexpr core::f32 kProgressRequested{ 0.0f };
    static constexpr core::f32 kProgressRead{ 1.0f / 3.0f };
    static constexpr core::f32 kProgressParsed{ 2.0f / 3.0f };
    static constexpr core::f32 kProgressLoaded{ 1.0f };

    static constexpr eastl::string_view kLuaExtension{ ".lua" };

    static ankerl::unordered_dense::map<const scene::World *, GameFlowWorldSystem *> sSystems{};
    static GameClasses sProjectClasses{};
    static eastl::string sStartScene{};
    static bool sQuitRequested{};

    static auto Report( engine::ConsoleLogLevel level, const eastl::string &message ) -> void {
        if ( auto *console{ engine::RuntimeConsole::GetPtr() } ) {
            console->AddLog( level, message.c_str(), kConsoleCategory );
        }
    }

    static auto GetId( const scene::Actor &actor ) -> core::u64 {
        return actor.GetComponent<scene::TagComponent>().GetGuid();
    }

    // Script paths as scenes and slots keep them: relative to the project, so the same scene
    // named two ways is one scene.
    static auto Normalize( eastl::string_view path ) -> eastl::string {
        return ProjectScripts::MakeRelative( ProjectScripts::Resolve( path ) );
    }

    static auto GetKindName( BehaviourClassKind kind ) -> eastl::string_view {
        return GetBehaviourClassKindName( kind );
    }

    // Every class of @p kind in the project's scripts, in each language: Unreal creates every
    // subsystem class it finds, so a subsystem needs no registration.
    static auto ListProjectClasses( BehaviourClassKind kind ) -> eastl::vector<scene::GameClassReference> {
        eastl::vector<scene::GameClassReference> classes{};

        const auto collect = [&]( ScriptLanguage language, const filesystem::Path &source ) {
            auto *runtime{ BehaviourRuntimes::Find( language ) };

            if ( runtime == nullptr || source.IsEmpty() || !std::filesystem::exists( source.GetPathTyped<std::filesystem::path>() ) ) {
                return;
            }

            for ( const auto &schema: runtime->ListClasses( source ) ) {
                if ( schema.mKind != kind ) {
                    continue;
                }

                classes.push_back( {
                    .mLanguage = eastl::string{ GetScriptLanguageName( language ) },
                    .mSource = ProjectScripts::MakeRelative( source ),
                    // A Lua file is its class.
                    .mClass = language == ScriptLanguage::eLua ? eastl::string{} : schema.mClassName,
                } );
            }
        };

        collect( ScriptLanguage::eCSharp, ProjectScripts::GetCSharpProject() );
        collect( ScriptLanguage::eNative, ProjectScripts::GetNativeScriptsDirectory() );

        const auto lua{ ProjectScripts::GetLuaScriptsDirectory().GetPathTyped<std::filesystem::path>() };
        std::error_code error{};

        if ( std::filesystem::is_directory( lua, error ) ) {
            for ( const auto &entry: std::filesystem::recursive_directory_iterator{ lua, error } ) {
                if ( entry.is_regular_file() && entry.path().extension() == std::string_view{ kLuaExtension.data(), kLuaExtension.size() } ) {
                    collect( ScriptLanguage::eLua, filesystem::Path{ entry.path() } );
                }
            }
        }

        return classes;
    }

    // Adds a slot of @p reference's class to @p actor; reports a reference the runtimes cannot use.
    static auto AddSlot( scene::Actor &actor, const scene::GameClassReference &reference, BehaviourClassKind kind ) -> void {
        const auto language{ ParseScriptLanguageName( reference.mLanguage ) };

        if ( !language ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "Game classes: unknown language \"{}\" for the {}", reference.mLanguage.c_str(), GetKindName( kind ).data() ).c_str() );
            return;
        }

        if ( !actor.HasComponent<scene::BehaviourComponent>() ) {
            actor.AddComponent<scene::BehaviourComponent>();
        }

        ( void )actor.GetComponent<scene::BehaviourComponent>().Add( {
            .mLanguage = *language,
            .mSource = filesystem::Path{ reference.mSource.c_str() },
            .mClassName = reference.mClass,
        } );
    }

    auto GameFlowWorldSystem::PendingRead::IsReady() const -> bool {
        return mDocument.valid() && mDocument.wait_for( std::chrono::seconds{ 0 } ) == std::future_status::ready;
    }

    auto GameFlowWorldSystem::GetPhase() const -> scene::WorldPhase {
        return scene::WorldPhase::eScripts;
    }

    auto GameFlowWorldSystem::Register() -> void {
        scene::WorldSystemRegistry::Register( kSystemName, [] { return eastl::make_unique<GameFlowWorldSystem>(); } );
    }

    auto GameFlowWorldSystem::Unregister() -> void {
        scene::WorldSystemRegistry::Unregister( kSystemName );
    }

    auto GameFlowWorldSystem::Find( const scene::World &world ) -> GameFlowWorldSystem * {
        const auto found{ sSystems.find( &world ) };
        return found != sSystems.end() ? found->second : nullptr;
    }

    auto GameFlowWorldSystem::RequestQuit() -> void {
        sQuitRequested = true;
    }

    auto GameFlowWorldSystem::ConsumeQuitRequest() -> bool {
        const bool requested{ sQuitRequested };
        sQuitRequested = false;
        return requested;
    }

    auto GameFlowWorldSystem::SetStartScene( eastl::string_view path ) -> void {
        sStartScene = path.empty() ? eastl::string{} : Normalize( path );
    }

    auto GameFlowWorldSystem::SetProjectClasses( const GameClasses &classes ) -> void {
        sProjectClasses = classes;
    }

    auto GameFlowWorldSystem::GetProjectClasses() -> const GameClasses & {
        return sProjectClasses;
    }

    auto GameFlowWorldSystem::FindExecutionOrder( const scene::World &world, core::u64 actor ) -> eastl::optional<core::i32> {
        const auto *system{ Find( world ) };

        if ( system == nullptr || !system->mPlaying || actor == 0 ) {
            return eastl::nullopt;
        }

        if ( actor == system->mInstanceActor ) {
            return kGameInstanceOrder;
        }

        if ( actor == system->mLevelActor ) {
            return kLevelRulesOrder;
        }

        return eastl::nullopt;
    }

    auto GameFlowWorldSystem::Attach( scene::World &world ) -> void {
        mWorld = &world;
        sSystems[&world] = this;
    }

    auto GameFlowWorldSystem::Detach( scene::World &world ) -> void {
        EndGame();
        sSystems.erase( &world );
        mWorld = nullptr;
    }

    auto GameFlowWorldSystem::OnClear( scene::World & ) -> void {
        // Every actor goes, the game layer's too.
        EndGame();
    }

    auto GameFlowWorldSystem::OnStateChanged( scene::World &world, scene::WorldState previous, scene::WorldState next ) -> void {
        if ( previous == next ) {
            return;
        }

        EndGame();

        // Registered before the behaviour system, so the game layer exists when Play creates
        // the first instances: the Game Instance's Awake runs before any level behaviour's.
        if ( next == scene::WorldState::ePlaying ) {
            BeginGame( world );
        }
    }

    auto GameFlowWorldSystem::BeginGame( scene::World &world ) -> void {
        MKT_BEGIN_PROFILER();

        // The scene Play starts with is the level.
        mLevelRoots.clear();

        for ( const auto *root: world.GetRootActors() ) {
            mLevelRoots.push_back( GetId( *root ) );
        }

        mLevelPath = sStartScene.empty() ? eastl::string{ world.GetName() } : sStartScene;
        mPlaying = true;
        CreateGameLayer( world );
    }

    auto GameFlowWorldSystem::EndGame() -> void {
        // The world's actors go with it; only the bookkeeping is reset.
        mPlaying = false;
        mUiInput.Reset();
        mGameRoot = mInstanceActor = mLevelActor = mFadeActor = 0;
        mLevelPath.clear();
        mLevelRoots.clear();
        mSubScenes.clear();
        mAdditiveReads.clear();
        mLevelRequest.reset();
        mProgress = kProgressLoaded;
        mFadeAmount = mFadeTarget = mFadeSpeed = 0.0f;
    }

    auto GameFlowWorldSystem::CreateGameLayer( scene::World &world ) -> void {
        auto *root{ world.CreateActor( kGameRootName ) };
        mGameRoot = GetId( *root );

        auto *instance{ world.CreateActor( root, kInstanceActorName ) };
        mInstanceActor = GetId( *instance );

        if ( !sProjectClasses.mGameInstance.IsEmpty() ) {
            AddSlot( *instance, sProjectClasses.mGameInstance, BehaviourClassKind::eGameInstance );
        }

        for ( const auto &subsystem: ListProjectClasses( BehaviourClassKind::eGameInstanceSubsystem ) ) {
            AddSlot( *instance, subsystem, BehaviourClassKind::eGameInstanceSubsystem );
        }

        // A full-screen quad on an overlay canvas, above every canvas the scenes have.
        auto *fade{ world.CreateActor( root, kFadeActorName ) };
        mFadeActor = GetId( *fade );
        auto &canvas{ fade->AddComponent<scene::CanvasComponent>().GetCanvas() };
        canvas.SetOverlay( true );
        canvas.SetSortOrder( kFadeSortOrder );
        canvas.SetReferenceSize( kFadeReferenceSize );

        renderer::CanvasCommand quad{};
        quad.mName = eastl::string{ kFadeElementName };
        quad.mType = renderer::CanvasCommandType::eQuad;
        quad.mTransform.mAnchorMin = { 0.0f, 0.0f };
        quad.mTransform.mAnchorMax = { 1.0f, 1.0f };
        quad.mTransform.mLayoutMode = renderer::CanvasLayoutMode::eStretched;
        quad.mColor = renderer::rhi::Color{ mFadeColor };
        quad.mVisible = false;
        quad.mInteractable = false;
        ( void )canvas.AddElement( eastl::move( quad ) );

        CreateLevelRules( world );
    }

    auto GameFlowWorldSystem::CreateLevelRules( scene::World &world ) -> void {
        auto *root{ world.FindByID( mGameRoot ) };

        if ( root == nullptr ) {
            return;
        }

        auto *rules{ world.CreateActor( root, kLevelActorName ) };
        mLevelActor = GetId( *rules );

        // The scene's own classes, else the project's ( Unreal's World Settings override ).
        const auto &scene{ world.GetGameRules() };
        const auto &mode{ scene.mGameMode.IsEmpty() ? sProjectClasses.mGameMode : scene.mGameMode };
        const auto &state{ scene.mGameState.IsEmpty() ? sProjectClasses.mGameState : scene.mGameState };

        if ( !mode.IsEmpty() ) {
            AddSlot( *rules, mode, BehaviourClassKind::eGameMode );
        }

        if ( !state.IsEmpty() ) {
            AddSlot( *rules, state, BehaviourClassKind::eGameState );
        }

        for ( const auto &subsystem: ListProjectClasses( BehaviourClassKind::eWorldSubsystem ) ) {
            AddSlot( *rules, subsystem, BehaviourClassKind::eWorldSubsystem );
        }
    }

    auto GameFlowWorldSystem::StartRead( eastl::string_view path ) -> PendingRead {
        const auto file{ ProjectScripts::Resolve( path ) };

        return {
            .mPath = Normalize( path ),
            .mDocument = std::async( std::launch::async, [file] { return scene::World::ReadSceneDocument( file ); } ),
        };
    }

    auto GameFlowWorldSystem::LoadScene( eastl::string_view path, core::f32 fadeSeconds, eastl::string_view loadingScene ) -> void {
        LevelRequest request{
            .mTarget = StartRead( path ),
            .mFadeSeconds = eastl::max( fadeSeconds, 0.0f ),
        };

        if ( !loadingScene.empty() ) {
            request.mLoading = StartRead( loadingScene );
        }

        // A newer request replaces an older one ( its reads finish and are dropped ).
        mLevelRequest = eastl::move( request );
        mProgress = kProgressRequested;
        FadeOut( mLevelRequest->mFadeSeconds, mFadeColor );
    }

    auto GameFlowWorldSystem::LoadSceneAdditive( eastl::string_view path ) -> void {
        const auto normalized{ Normalize( path ) };
        const auto pending = [&]( const PendingRead &read ) { return read.mPath == normalized; };

        if ( IsSceneLoaded( normalized ) || eastl::any_of( mAdditiveReads.begin(), mAdditiveReads.end(), pending ) ) {
            return;
        }

        mAdditiveReads.push_back( StartRead( path ) );
    }

    auto GameFlowWorldSystem::UnloadScene( eastl::string_view path ) -> void {
        const auto normalized{ Normalize( path ) };
        const auto found{ eastl::find_if( mSubScenes.begin(), mSubScenes.end(), [&]( const SubScene &scene ) { return scene.mPath == normalized; } ) };

        if ( found == mSubScenes.end() || mWorld == nullptr ) {
            return;
        }

        RemoveActors( *mWorld, found->mRoots );
        mSubScenes.erase( found );
    }

    auto GameFlowWorldSystem::IsSceneLoaded( eastl::string_view path ) const -> bool {
        const auto normalized{ Normalize( path ) };

        return normalized == mLevelPath || eastl::any_of( mSubScenes.begin(), mSubScenes.end(), [&]( const SubScene &scene ) { return scene.mPath == normalized; } );
    }

    auto GameFlowWorldSystem::GetActiveScene() const -> const eastl::string & {
        return mLevelPath;
    }

    auto GameFlowWorldSystem::IsLoading() const -> bool {
        return mLevelRequest.has_value() || !mAdditiveReads.empty();
    }

    auto GameFlowWorldSystem::GetLoadingProgress() const -> core::f32 {
        return mProgress;
    }

    auto GameFlowWorldSystem::FadeOut( core::f32 seconds, const core::float4 &color ) -> void {
        mFadeColor = color;
        mFadeTarget = 1.0f;
        mFadeSpeed = seconds > 0.0f ? 1.0f / seconds : 0.0f;

        if ( mFadeSpeed == 0.0f ) {
            mFadeAmount = mFadeTarget;
        }
    }

    auto GameFlowWorldSystem::FadeIn( core::f32 seconds ) -> void {
        mFadeTarget = 0.0f;
        mFadeSpeed = seconds > 0.0f ? 1.0f / seconds : 0.0f;

        if ( mFadeSpeed == 0.0f ) {
            mFadeAmount = mFadeTarget;
        }
    }

    auto GameFlowWorldSystem::GetFadeAmount() const -> core::f32 {
        return mFadeAmount;
    }

    auto GameFlowWorldSystem::GetInstanceActor() const -> scene::Actor * {
        return mWorld && mInstanceActor ? mWorld->FindByID( mInstanceActor ) : nullptr;
    }

    auto GameFlowWorldSystem::GetLevelActor() const -> scene::Actor * {
        return mWorld && mLevelActor ? mWorld->FindByID( mLevelActor ) : nullptr;
    }

    auto GameFlowWorldSystem::Update( scene::WorldFrame &frame ) -> void {
        MKT_BEGIN_PROFILER();

        if ( !mPlaying || frame.mState != scene::WorldState::ePlaying ) {
            return;
        }

        // Unscaled, so a paused game still fades and its pause menu still navigates. Before the
        // behaviours, so they read this frame's clicks.
        mUiInput.Update( frame.mWorld, frame.mTime.mUnscaledDelta );
        UpdateFade( frame.mWorld, frame.mTime.mUnscaledDelta );
        UpdateLevelRequest( frame.mWorld );
        UpdateAdditiveReads( frame.mWorld );
    }

    auto GameFlowWorldSystem::UpdateFade( scene::World &world, core::f32 deltaTime ) -> void {
        if ( mFadeAmount != mFadeTarget ) {
            const auto step{ mFadeSpeed * deltaTime };
            mFadeAmount = mFadeAmount < mFadeTarget ? eastl::min( mFadeAmount + step, mFadeTarget ) : eastl::max( mFadeAmount - step, mFadeTarget );
        }

        auto *actor{ mFadeActor ? world.FindByID( mFadeActor ) : nullptr };

        if ( actor == nullptr || !actor->HasComponent<scene::CanvasComponent>() ) {
            return;
        }

        auto &canvas{ actor->GetComponent<scene::CanvasComponent>().GetCanvas() };

        if ( auto *quad{ canvas.FindElement( canvas.FindElement( kFadeElementName ) ) } ) {
            quad->mColor = renderer::rhi::Color{ core::float4{ mFadeColor.x, mFadeColor.y, mFadeColor.z, mFadeColor.w * mFadeAmount } };
            quad->mVisible = mFadeAmount > 0.0f;
        }
    }

    auto GameFlowWorldSystem::UpdateLevelRequest( scene::World &world ) -> void {
        if ( !mLevelRequest ) {
            return;
        }

        auto &request{ *mLevelRequest };
        const bool covered{ mFadeAmount >= 1.0f };

        // A failed read ends the request and uncovers the screen; the level stays.
        const auto take = [&]( PendingRead &read ) -> eastl::optional<YAML::Node> {
            try {
                return read.mDocument.get();
            }
            catch ( const std::exception &error ) {
                Report( engine::ConsoleLogLevel::eError, fmt::format( "SceneManager.LoadScene( \"{}\" ): {}", read.mPath.c_str(), error.what() ).c_str() );
                mLevelRequest.reset();
                mProgress = kProgressLoaded;
                FadeIn( 0.0f );
                return eastl::nullopt;
            }
        };

        mProgress = request.mTarget.IsReady() ? kProgressParsed : kProgressRead;

        switch ( request.mStage ) {
            case LevelRequest::Stage::eCovering: {
                if ( !covered ) {
                    return;
                }

                // The loading scene shows while the target reads; it is small, so wait for it.
                if ( request.mLoading ) {
                    const auto path{ request.mLoading->mPath };
                    const auto document{ take( *request.mLoading ) };

                    if ( !document ) {
                        return;
                    }

                    SwitchLevel( world, path, *document );
                    request.mLoading.reset();
                    request.mStage = LevelRequest::Stage::eShowingLoading;
                    FadeIn( request.mFadeSeconds );
                    return;
                }

                request.mStage = LevelRequest::Stage::eSwitching;
                [[fallthrough]];
            }

            case LevelRequest::Stage::eSwitching: {
                if ( !covered || !request.mTarget.IsReady() ) {
                    return;
                }

                const auto path{ request.mTarget.mPath };
                const auto document{ take( request.mTarget ) };

                if ( !document ) {
                    return;
                }

                const auto fadeSeconds{ request.mFadeSeconds };
                mLevelRequest.reset();
                SwitchLevel( world, path, *document );
                mProgress = kProgressLoaded;
                FadeIn( fadeSeconds );
                return;
            }

            case LevelRequest::Stage::eShowingLoading: {
                // The loading scene shows uncovered at least once, however fast the target reads.
                if ( !request.mTarget.IsReady() || mFadeAmount > 0.0f ) {
                    return;
                }

                // Covers the loading scene again, then switches.
                request.mStage = LevelRequest::Stage::eSwitching;
                FadeOut( request.mFadeSeconds, mFadeColor );
                return;
            }
        }
    }

    auto GameFlowWorldSystem::UpdateAdditiveReads( scene::World &world ) -> void {
        for ( auto read{ mAdditiveReads.begin() }; read != mAdditiveReads.end(); ) {
            if ( !read->IsReady() ) {
                ++read;
                continue;
            }

            try {
                const auto document{ read->mDocument.get() };
                auto roots{ world.AddScene( document, ProjectScripts::Resolve( eastl::string_view{ read->mPath } ), false ) };
                mSubScenes.push_back( SubScene{ .mPath = read->mPath, .mRoots = eastl::move( roots ) } );
            }
            catch ( const std::exception &error ) {
                Report( engine::ConsoleLogLevel::eError, fmt::format( "SceneManager.LoadSceneAdditive( \"{}\" ): {}", read->mPath.c_str(), error.what() ).c_str() );
            }

            read = mAdditiveReads.erase( read );
        }
    }

    auto GameFlowWorldSystem::RemoveActors( scene::World &world, eastl::span<const core::u64> ids ) -> void {
        for ( const auto id: ids ) {
            if ( world.FindByID( id ) ) {
                world.RemoveActor( id );
            }
        }

        // Now, so a scene with the same ids ( the same level again ) can load right after.
        world.ApplyQueuedRemovals();
    }

    auto GameFlowWorldSystem::SwitchLevel( scene::World &world, const eastl::string &path, const YAML::Node &document ) -> void {
        MKT_BEGIN_PROFILER();

        // The level, its sub-scenes and its rules go; the Game Instance stays.
        eastl::vector<core::u64> leaving{ mLevelRoots };

        for ( const auto &scene: mSubScenes ) {
            leaving.insert( leaving.end(), scene.mRoots.begin(), scene.mRoots.end() );
        }

        if ( mLevelActor ) {
            leaving.push_back( mLevelActor );
        }

        RemoveActors( world, leaving );
        mLevelRoots.clear();
        mSubScenes.clear();
        mLevelActor = 0;
        mLevelPath = path;

        try {
            mLevelRoots = world.AddScene( document, ProjectScripts::Resolve( eastl::string_view{ path } ), true );
        }
        catch ( const std::exception &error ) {
            Report( engine::ConsoleLogLevel::eError, fmt::format( "SceneManager.LoadScene( \"{}\" ): {}", path.c_str(), error.what() ).c_str() );
        }

        CreateLevelRules( world );
    }

}// namespace mikoto::scripting
