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

#include <chrono>

#include <EASTL/algorithm.h>

#include <glm/glm.hpp>

#include <Animation/AnimationWorld.hh>

#include <Assets/AssetRegistryService.hh>

#include <Core/Profiler.hh>
#include <Core/String.hh>

#include <Logging/Assert.hh>
#include <Logging/Logger.hh>

#include <Renderer/Core/LightUnits.hh>

#include <Scene/Utility.hh>
#include <Scene/Actor.hh>
#include <Scene/ActorCreation.hh>
#include <Scene/Component.hh>
#include <Scene/World.hh>

namespace mikoto::scene {

    auto ActorCreateInfo::SetName( eastl::string_view name ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mName = name;
        return *this;
    }

    auto ActorCreateInfo::SetRoot( Actor *root ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mRoot = root;
        return *this;
    }

    auto ActorCreateInfo::SetModel( asset::ModelHandle modelMesh ) -> ActorCreateInfo & {
        MKT_BEGIN_PROFILER();
        this->mModel = modelMesh;
        return *this;
    }

    ActorCreation::ActorCreation( World &world )
        : mWorld{ world } {}

    auto CompleteRiver( Actor &actor ) -> void {
        static constexpr core::f32 kHalfLength{ 20.0f };// Metres, of a new river.

        // Ripples are small on a river, and there is no swell.
        static constexpr core::f32 kPatchLength{ 32.0f };

        if ( !actor.HasComponent<SplineComponent>() ) {
            actor.AddComponent<SplineComponent>().SetPoints( { { .mPosition = { 0.0f, 0.0f, -kHalfLength } }, { .mPosition = { 0.0f, 0.0f, kHalfLength } } } );
        }

        if ( !actor.HasComponent<WaterRenderComponent>() ) {
            AddDefaultComponent<WaterRenderComponent>( actor );
        }

        if ( !actor.HasComponent<WaterSimulationComponent>() ) {
            auto &waves{ AddDefaultComponent<WaterSimulationComponent>( actor ) };
            waves.SetSeaState( SeaState::GetPresets().front() );
            auto settings{ waves.GetFftSettings() };
            settings.mSwellHeight = 0.0f;
            settings.mPatchLength = kPatchLength;
            waves.SetFftSettings( settings );
        }

        actor.GetComponent<WaterRenderComponent>().SetShape( WaterShape::eRiver );
    }

    auto ActorCreation::Create( const ActorCreateInfo &createInfo ) -> Actor * {
        MKT_BEGIN_PROFILER_NAMED();

        if ( !createInfo.mModel.IsEmpty() && createInfo.mModel->GetMeshNodeCount() == 0 ) {
            MKT_CORE_LOGGER_ERROR( "Cannot create entity from model with no meshes: {}", createInfo.mModel->GetPath().GetC_Str() );
            return nullptr;
        }

        Actor *result{ mWorld.CreateActorDefault( createInfo ) };

        const core::u64 guid{ result->GetComponent<TagComponent>().GetGuid() };

        try {

            if ( createInfo.mEntityType == ActorType::eLight ) {
                if ( createInfo.mLightType == renderer::LightType::eSkyLight ) {
                    // Sky lighting has its own authoring component; the punctual-light
                    // component cannot expose its atmosphere, HDRI or occlusion settings.
                    result->AddComponent<SkyLightComponent>();
                } else {
                    result->AddComponent<LightComponent>( createInfo.mLightType );
                }
            }

            if ( createInfo.mEntityType == ActorType::eCanvas ) {
                result->AddComponent<CanvasComponent>();
            }

            if ( createInfo.mEntityType == ActorType::eWater ) {
                AddDefaultComponent<WaterRenderComponent>( *result );
                AddDefaultComponent<WaterSimulationComponent>( *result );
            }

            if ( createInfo.mEntityType == ActorType::eTerrain ) {
                result->AddComponent<LandscapeComponent>();
            }

            if ( createInfo.mEntityType == ActorType::eText ) {
                auto &text{ result->AddComponent<TextComponent>(
                    createInfo.mInitialContents,
                    createInfo.mTextSize,
                    createInfo.mTextSpacing,
                    createInfo.mIsWorldText ) };

                if ( !createInfo.mFont.IsEmpty() ) {
                    text.SetFont( createInfo.mFont );
                }
            }

            // in root model is not empty, we create the children for this entity each children well hold a mesh
            if ( !createInfo.mModel.IsEmpty() ) {
                result->SetType( ActorType::eMesh );

                if ( createInfo.mModel->GetMeshNodeCount() > 1 ) {
                    core::u64 animatorID{};

                    if ( createInfo.mModel->IsSkinned() ) {
                        animatorID = mWorld.GetAnimation().Create( createInfo.mModel );
                        result->AddComponent<AnimatorComponent>( animatorID );
                    }

                    for ( core::usize index{}; index < createInfo.mModel->GetMeshNodeCount(); index++ ) {
                        if ( !createInfo.mModel->GetMeshNode( index ).IsLevel() ) {
                            AddMeshActor( result, createInfo.mModel, index, animatorID );
                        }
                    }
                }
                else {
                    if ( createInfo.mModel->IsSkinned() ) {
                        core::u64 animatorID{ mWorld.GetAnimation().Create( createInfo.mModel ) };
                        result->AddComponent<AnimatorComponent>( animatorID );
                        if ( !createInfo.mModel->GetMeshNode( 0 ).GetSkinBinding().mJoints.empty() ) {
                            result->AddComponent<SkinnedMeshRenderer>( animatorID );
                        }
                    }

                    SetupModelNode( result, createInfo.mModel, 0 );
                }

                if ( createInfo.mModel->HasMorphTargets() ) {
                    result->AddComponent<MorphTargetsComponent>();
                }
            }
        } catch ( ... ) {
            ( void )mWorld.DestroyActorSingle( guid );
            throw;
        }

        return result;
    }

    auto ActorCreation::AttachMesh( Actor &actor, asset::ModelHandle model, core::i32 index ) -> void {
        MKT_BEGIN_PROFILER();

        MKT_ASSERT( index > -1, "Index must be a positive integer" );
        MKT_ASSERT( !model.IsEmpty(), "Model cannot be empty" );

        asset::MeshNode &meshNode{ model->GetMeshNode( index ) };

        // Meshes have their own transformation from whatever modeling tool they were used
        // We need to apply it to the mesh local transform in order to properly place it in our world
        TransformComponent &transform{ actor.GetComponent<TransformComponent>() };
        transform.SetTransform( meshNode.GetTransform() );

        // Before the mesh: one that finds no material gets its own, and nothing would share the model's.
        if ( !actor.HasComponent<MaterialComponent>() ) {
            auto &imported{ mImportedMaterials[model.GetPtr()] };
            imported.mModel = model;

            // Procedural meshes without a source material ID remain distinct.
            const core::u64 key{ meshNode.GetMaterialSourceIndex() == ~core::u32{} ? ( core::u64{ 1 } << 32 ) | static_cast<core::u32>( index ) : meshNode.GetMaterialSourceIndex() };
            auto &material{ imported.mMaterials[key] };

            if ( material.IsEmpty() ) {
                material = asset::AssetRegistryService::Get()->CreateMaterial( meshNode.GetProperties() );
            }

            actor.AddComponent<MaterialComponent>( material );
        }

        actor.AddComponent<MeshComponent>( model, index );
    }

    auto ActorCreation::SetupModelNode( Actor *entity, asset::ModelHandle model, core::i32 index ) -> void {
        const auto& node{ model->GetMeshNode( index ) };
        entity->GetComponent<TransformComponent>().SetTransform( node.GetTransform() );

        if ( node.HasGeometry() ) {
            entity->SetType( ActorType::eMesh );
            AttachMesh( *entity, model, index );
        }

        if ( node.IsCamera() ) {
            SetupCameraComponent( entity, *node.GetCameraDescription() );

            if ( !node.HasGeometry() ) {
                entity->SetType( ActorType::eCamera );
            }
        }

        if ( !node.IsLight() ) {
            return;
        }

        const auto& imported{ *node.GetPunctualLight() };
        auto& component{ entity->AddComponent<LightComponent>( imported.mLightType ) };

        if ( !node.HasGeometry() ) {
            entity->SetType( ActorType::eLight );

            // A light authored at zero ( Intel Sponza's lamps and its "SUN" ) arrives switched off,
            // so the hierarchy shows it as unused rather than as a light that does nothing.
            if ( imported.mLightIntensity <= 0.0f ) {
                entity->GetComponent<TagComponent>().SetActive( false );
            }
        }

        // glTF directions are local -Z; keep them local so later entity/parent
        // rotations affect the light exactly once. Color stays linear. KHR_lights_punctual gives
        // directional lights in lux and point and spot lights in candela, which become lumens:
        // Φ = 4π I for points, Φ = Ω I over the cone for spots ( LightUnits.hh ).
        // https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual#adding-light-instances-to-nodes
        const auto configure{ [&]( auto& light, const core::f32 intensity ) {
            light.SetColor( imported.mLightColor );
            light.SetIntensity( intensity );
        } };

        // Mikoto's influence volumes require a finite radius. Preserve omitted
        // glTF range as zero in the model and use a distant culling envelope at
        // instantiation; finite authored ranges are never scaled by the node.
        constexpr core::f32 unboundedLightRadius{ 1000000.0f };
        const core::f32 radius{ imported.mLightRange > 0.0f ? imported.mLightRange : unboundedLightRadius };

        switch ( imported.mLightType ) {
            case renderer::LightType::eDirectional: {
                auto& light{ component.Get<renderer::DirectionalLight>() };
                configure( light, imported.mLightIntensity );
                light.SetDirection( 0.0f, 0.0f, -1.0f );
                light.SetAngularRadius( 0.0f );
                break;
            }
            case renderer::LightType::ePoint: {
                auto& light{ component.Get<renderer::PointLight>() };
                configure( light, renderer::CandelaToLuminousPower( imported.mLightIntensity ) );
                light.SetRadius( radius );
                light.SetSourceRadius( 0.0f );
                break;
            }
            case renderer::LightType::eSpot: {
                auto& light{ component.Get<renderer::SpotLight>() };
                light.SetDirection( 0.0f, 0.0f, -1.0f );
                light.SetRadius( radius );
                light.SetConeAngles( glm::degrees( imported.mInnerConeAngle ), glm::degrees( imported.mOuterConeAngle ) );
                configure( light, renderer::CandelaToSpotLuminousPower( imported.mLightIntensity, light.GetOuterCutOff() ) );
                break;
            }
            default:
                break;
        }
    }

    auto ActorCreation::SetupCameraComponent( Actor *entity, const asset::ModelCameraDescription &description ) -> void {
        const bool hasMainCamera{ mWorld.GetMainCamera() != nullptr };
        auto& component{ entity->AddComponent<CameraComponent>() };
        component.SetMainCamera( !hasMainCamera );
        component.SetFixedAspectRatio( description.mAspectRatio.has_value() );
        auto& camera{ component.GetCamera() };
        camera.SetProjectionType( description.mOrthographic ? ProjectionType::eOrthographic : ProjectionType::ePerspective );

        // glTF permits an omitted perspective far plane. Keep that omission in
        // asset metadata; Mikoto's finite culling/shadow ranges need a distant
        // finite envelope when instantiating the runtime camera.
        constexpr core::f32 kUnboundedCameraDistance{ 1000000.0f };
        const auto farPlane{ description.mFarPlane.value_or( glm::max( kUnboundedCameraDistance, description.mNearPlane * 2.0f ) ) };
        camera.SetClipPlanes( description.mNearPlane, farPlane );
        camera.SetFieldOfView( glm::degrees( description.mVerticalFieldOfView ) );
        camera.SetOrthographicHeight( description.mOrthographicHeight );

        if ( description.mAspectRatio ) {
            camera.SetViewportSize( *description.mAspectRatio, 1.0f );
        }

        // glTF and Mikoto both look down local -Z with +Y up. Reuse the
        // scale/shear-free pose extraction also used by rendered scene cameras.
        // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#view-matrix
        camera.SetRenderPose( Camera::ExtractRenderPose( entity->GetComponent<TransformComponent>().GetTransform() ) );
    }

    auto ActorCreation::AddMeshActor( Actor *root, asset::ModelHandle model, core::i32 index, core::u64 animatorID ) -> void {
        MKT_BEGIN_PROFILER();
        eastl::string name{ model->GetMeshNode( index ).GetName() };

        if ( name.empty() ) {
            name = string::Format( "{} ({})", model->GetName(), index );
        }

        const ActorCreateInfo entityCreateInfo{
            .mRoot = root,
            .mName = name.c_str()
        };

        if ( Actor * child{ Create( entityCreateInfo ) } ) {
            if ( !model.IsEmpty() && !model->GetMeshNode( index ).GetSkinBinding().mJoints.empty() ) {
                child->AddComponent<SkinnedMeshRenderer>( animatorID );
            }

            SetupModelNode( child, model, index );
        }
    }

    auto ActorCreation::Push( const ActorCreateInfo &info, core::u64 parentID ) -> void {
        Command command{ .mCreateInfo = info, .mParentID = parentID };
        command.mCreateInfo.mRoot = nullptr;

        const std::lock_guard lock{ mMutex };
        mIncoming.push_back( eastl::move( command ) );
    }

    auto ActorCreation::Remove( core::u64 uniqueID ) -> void {
        MKT_BEGIN_PROFILER();
        const std::lock_guard lock{ mMutex };
        mIncoming.push_back( { .mType = Command::Type::eDestroy, .mEntityID = uniqueID } );
    }

    auto ActorCreation::Resume( core::u64 rootID, const asset::AssetRef<asset::Model> &reference, core::usize nextMesh ) -> void {
        MKT_BEGIN_PROFILER();

        Command command{};
        command.mCreateInfo.mModelAsset = reference;
        command.mModelRootID = rootID;
        command.mNextMesh = nextMesh;

        const std::lock_guard lock{ mMutex };
        mIncoming.push_back( eastl::move( command ) );
    }

    auto ActorCreation::Cancel( core::u64 uniqueID ) -> bool {
        MKT_BEGIN_PROFILER();

        const auto queued = [uniqueID]( const Command &command ) -> bool {
            return command.mType == Command::Type::eCreate &&
                   ( command.mCreateInfo.mGuid == uniqueID || command.mModelRootID == uniqueID );
        };

        const std::lock_guard lock{ mMutex };
        const auto count{ mIncoming.size() + mPending.size() };

        eastl::erase_if( mIncoming, queued );
        eastl::erase_if( mPending, queued );

        return count != mIncoming.size() + mPending.size();
    }

    auto ActorCreation::ApplyRemovals() -> void {
        MKT_BEGIN_PROFILER();
        Collect();
        ProcessRemovals();
    }

    // While commands run, Process itself notices the new generation and drops what is left.
    auto ActorCreation::Clear() -> void {
        mImportedMaterials.clear();
        ++mGeneration;

        if ( !mProcessing ) {
            mPending.clear();
        }

        const std::lock_guard lock{ mMutex };
        mIncoming.clear();
    }

    // The material-sharing cache must not keep a model alive after its last mesh unloads,
    // otherwise the streaming system cannot evict the model.
    auto ActorCreation::ReleaseModels( const ankerl::unordered_dense::set<const asset::Model *> &resident ) -> void {
        std::erase_if( mImportedMaterials, [&]( const auto &entry ) {
            return !resident.contains( entry.first );
        } );
    }

    auto ActorCreation::GetProgress( core::u64 rootID ) const -> eastl::optional<ModelCreationProgress> {
        MKT_BEGIN_PROFILER();

        // Workers only append to the incoming queue. Active commands belong to
        // the scene thread, where the inspector and serialization read them.
        const std::lock_guard lock{ mMutex };

        for ( const auto *commands: { &mPending, &mIncoming } ) {
            for ( const auto &command: *commands ) {
                if ( command.mType != Command::Type::eCreate || command.mModelRootID != rootID ) {
                    continue;
                }

                auto reference{ command.mCreateInfo.mModelAsset };

                if ( !reference.GetID() && command.mCreateInfo.mModel ) {
                    reference = asset::AssetRef<asset::Model>{ command.mCreateInfo.mModel->GetPath() };
                }

                return ModelCreationProgress{
                    .mError = command.mModelRequest.GetError(),
                    .mNextMesh = command.mNextMesh,
                    .mReference = reference,
                    .mState = command.mCreateInfo.mModel ? asset::AssetState::eReady : command.mModelRequest.GetState(),
                };
            }
        }

        return eastl::nullopt;
    }

    auto ActorCreation::HasPending() const -> bool {
        const std::lock_guard lock{ mMutex };
        return !mIncoming.empty() || !mPending.empty();
    }

    auto ActorCreation::GetExpansions() const -> eastl::vector<ModelExpansion> {
        eastl::vector<ModelExpansion> expansions{};

        // Only the scene's thread touches the pending commands.
        for ( const auto &command: mPending ) {
            const auto &info{ command.mCreateInfo };
            const auto model{ info.mModel ? info.mModel : command.mModelRequest.GetIfReady() };

            if ( command.mModelRootID != 0 && model ) {
                expansions.push_back( ModelExpansion{
                    .mName = info.mName,
                    .mCreated = command.mNextMesh,
                    .mTotal = model->GetMeshNodeCount(),
                } );
            }
        }

        return expansions;
    }

    auto ActorCreation::Collect() -> void {
        MKT_BEGIN_PROFILER();

        // Drain new work every frame, even while older imports are waiting.
        const std::lock_guard lock{ mMutex };

        // Appends, mIncoming might not be
        // empty we cannot simply swap
        for ( auto &command: mIncoming ) {
            mPending.push_back( eastl::move( command ) );
        }

        mIncoming.clear();
    }

    auto ActorCreation::ProcessRemovals() -> void {
        MKT_BEGIN_PROFILER();
        const auto generation{ mGeneration };

        // Deletions must not wait behind an import or its entity creation budget.
        for ( core::usize index{}; index < mPending.size(); ) {
            if ( mPending[index].mType != Command::Type::eDestroy ) {
                ++index;
                continue;
            }

            const auto id{ mPending[index].mEntityID };
            mPending.erase( mPending.begin() + index );
            ( void )mWorld.DestroyActorSingle( id );

            if ( generation != mGeneration ) {
                return;
            }
        }

        // Drop requests and model references for deleted roots or parents now,
        // even if this frame has no time left for creating entities.
        eastl::erase_if( mPending,
            [this]( const Command &command ) {
                return command.mModelRootID ? !mWorld.FindByID( command.mModelRootID ) : command.mParentID && !mWorld.FindByID( command.mParentID );
            } );
    }

    auto ActorCreation::ResolveModel( Command &command ) -> asset::ModelHandle {
        MKT_BEGIN_PROFILER();

        if ( command.mCreateInfo.mModel ) {
            return command.mCreateInfo.mModel;
        }

        // A retry invalidates the registry entry. Start a new request while
        // preserving the root and any mesh children already created.
        if ( command.mModelRequest.GetState() == asset::AssetState::eUnloaded ) {
            command.mModelRequest = asset::AssetRegistryService::Get()->Load<asset::Model>( command.mCreateInfo.mModelAsset );
            command.mFailureReported = false;
        }

        if ( command.mModelRequest.GetState() == asset::AssetState::eFailed && !command.mFailureReported ) {
            MKT_CORE_LOGGER_ERROR( "Cannot stream model '{}': {}", command.mCreateInfo.mModelAsset.GetPath().GetC_Str(), command.mModelRequest.GetError() );
            command.mFailureReported = true;
        }

        return command.mModelRequest.GetIfReady();
    }

    auto ActorCreation::ProcessCreation( Command &command, core::usize &created ) -> bool {
        MKT_BEGIN_PROFILER();

        const bool expandModel{
            command.mCreateInfo.mModelAsset.GetID() ||
            ( command.mCreateInfo.mModel && command.mCreateInfo.mModel->GetMeshNodeCount() > 1 )
        };

        if ( !expandModel ) {
            auto info{ command.mCreateInfo };
            info.mRoot = command.mParentID ? mWorld.FindByID( command.mParentID ) : nullptr;

            if ( !command.mParentID || info.mRoot ) {
                ( void )Create( info );
                ++created;
            }

            return true;
        }

        // Publish a selectable root immediately. The command owns the loading
        // request and expansion cursor until all of its mesh children exist.
        if ( !command.mModelRootID ) {
            auto info{ command.mCreateInfo };
            info.mRoot = command.mParentID ? mWorld.FindByID( command.mParentID ) : nullptr;

            if ( command.mParentID && !info.mRoot ) {
                return true;
            }

            info.mModel.Reset();
            auto *root{ Create( info ) };

            command.mModelRootID = root->GetComponent<TagComponent>().GetGuid();

            ++created;
            return false;
        }

        auto *root{ mWorld.FindByID( command.mModelRootID ) };

        if ( !root ) {
            return true;
        }

        const auto model{ ResolveModel( command ) };

        if ( !model ) {
            return false;
        }

        root->SetType( ActorType::eMesh );

        if ( model->IsSkinned() ) {
            if ( !root->HasComponent<AnimatorComponent>() ) {
                root->AddComponent<AnimatorComponent>( mWorld.GetAnimation().Create( model ) );
            }

            command.mAnimatorID = root->GetComponent<AnimatorComponent>().GetAnimatorID();
        }

        while ( command.mNextMesh < model->GetMeshNodeCount() && model->GetMeshNode( command.mNextMesh ).IsLevel() ) {
            ++command.mNextMesh;
        }

        // Create one child per visit so ready imports share the frame budget.
        if ( command.mNextMesh < model->GetMeshNodeCount() ) {
            AddMeshActor( root, model, core::as<core::i32>( command.mNextMesh ), command.mAnimatorID );
            ++command.mNextMesh;
            ++created;
        }

        return command.mNextMesh >= model->GetMeshNodeCount();
    }

    auto ActorCreation::Process() -> void {
        MKT_BEGIN_PROFILER_NAMED();

        if ( mProcessing ) {
            return;
        }

        mProcessing = true;
        struct Guard {
            bool &mProcessing;
            ~Guard() {
                mProcessing = false;
            }
        } guard{ mProcessing };

        const auto generation{ mGeneration };

        Collect();
        ProcessRemovals();

        if ( generation != mGeneration ) {
            mPending.clear();
            return;
        }

        constexpr core::usize maximumEntities{ 128 };
        constexpr std::chrono::milliseconds creationBudget{ 2 };
        const auto start{ std::chrono::steady_clock::now() };
        core::usize created{};

        // Visit waiting requests once, but keep advancing ready commands while
        // the shared budget permits. A pending load never blocks the next command.
        while ( !mPending.empty() ) {
            const auto previousCount{ created };

            for ( core::usize index{}; index < mPending.size(); ) {
                auto &command{ mPending[index] };
                bool complete{};

                try {
                    complete = ProcessCreation( command, created );
                } catch ( ... ) {
                    // Retire a failed command before cleanup can invoke callbacks.
                    const auto rootID{ command.mModelRootID };
                    mPending.erase( mPending.begin() + index );

                    if ( rootID && generation == mGeneration ) {
                        ( void )mWorld.DestroyActorSingle( rootID );
                    }

                    if ( generation != mGeneration ) {
                        mPending.clear();
                    }

                    throw;
                }

                if ( generation != mGeneration ) {
                    mPending.clear();
                    return;
                }

                if ( complete ) {
                    mPending.erase( mPending.begin() + index );
                }
                else {
                    ++index;
                }

                if ( created >= maximumEntities || std::chrono::steady_clock::now() - start >= creationBudget ) {
                    return;
                }
            }

            if ( created == previousCount ) {
                break;
            }
        }
    }
}// namespace mikoto::scene
