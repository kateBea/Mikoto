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

// The engine components scripts reach ( Light, Camera, AudioSource, Animator, CharacterController,
// Vehicle, Canvas, ParticleSystem, Text, Renderer ). The first eight keep what the earlier
// bindings did.

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/geometric.hpp>
#include <glm/gtx/compatibility.hpp>

#include <Animation/AnimationWorld.hh>
#include <Animation/Animator.hh>

#include <Assets/AssetMaterial.hh>
#include <Assets/AssetRegistryService.hh>

#include <Filesystem/FileService.hh>

#include <Material/SurfaceMaterial.hh>

#include <Scene/Components/AudioRuntime.hh>
#include <Scene/Actor.hh>
#include <Scene/Systems/MorphSystem.hh>
#include <Scene/World.hh>

#include <Scripting/Api/ScriptApiBridge.hh>
#include <Scripting/Api/ScriptContext.hh>
#include <Scripting/Behaviour/ProjectScripts.hh>
#include <Scripting/Game/GameSaves.hh>
#include <Scripting/ScriptingService.hh>

#include "ScriptApiImplementation.g.hh"

namespace mikoto::scripting::api {

    // Two-bone IK stops just short of a straight limb, which would snap.
    static constexpr core::f32 kTwoBoneSoften{ 0.95f };

    // Constraint slots per rig ( the animator's arrays grow to the highest slot used ).
    static constexpr core::i32 kConstraintSlots{ 32 };

    // A bend axis shorter than this is derived from the limb instead.
    static constexpr core::f32 kMinAxisLengthSquared{ 1.0e-6f };

    static constexpr core::f32 kFullTurnDegrees{ 360.0f };

    // In metres, so a place beside the camera doesn't divide by zero.
    static constexpr core::f32 kMinViewDistance{ 1.0e-4f };

    template<typename Component>
    static auto Require( scene::Actor &self, const char *name ) -> Component & {
        if ( !self.HasComponent<Component>() ) {
            ThrowScriptError( std::string{ "the actor has no " } + name );
        }

        return self.GetComponent<Component>();
    }

    static auto RequireFinite( core::f32 value ) -> core::f32 {
        if ( !std::isfinite( value ) ) {
            ThrowScriptError( "the value is not a finite number" );
        }

        return value;
    }

    template<glm::length_t Length, glm::qualifier Qualifier>
    static auto RequireFinite( const glm::vec<Length, core::f32, Qualifier> &value ) -> const glm::vec<Length, core::f32, Qualifier> & {
        for ( glm::length_t axis{}; axis < Length; ++axis ) {
            ( void )RequireFinite( value[axis] );
        }

        return value;
    }

    // ---------------------------------------------------------------- Light

    static auto RequireLight( scene::Actor &self ) -> renderer::LightObject & {
        if ( auto *light{ Require<scene::LightComponent>( self, "Light" ).GetActiveLight() } ) {
            return *light;
        }

        ThrowScriptError( "the light has no active type" );
    }

    auto Light::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::LightComponent>();
    }

    auto Light::GetIntensity( scene::Actor &self ) -> core::f32 {
        return RequireLight( self ).GetIntensity();
    }

    auto Light::SetIntensity( scene::Actor &self, core::f32 value ) -> void {
        RequireLight( self ).SetIntensity( glm::max( RequireFinite( value ), 0.0f ) );
    }

    auto Light::GetColor( scene::Actor &self ) -> core::float4 {
        return { RequireLight( self ).GetColor(), 1.0f };
    }

    auto Light::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        RequireLight( self ).SetColor( core::float3{ value } );
    }

    auto Light::GetType( scene::Actor &self ) -> LightType {
        switch ( Require<scene::LightComponent>( self, "Light" ).GetActiveType() ) {
            case renderer::LightType::eDirectional: return LightType::eDirectional;
            case renderer::LightType::eSpot: return LightType::eSpot;
            case renderer::LightType::eAreaLight: return LightType::eArea;
            default: return LightType::ePoint;
        }
    }

    // A point or spot light's falloff radius; an area light's influence distance from its shape
    // ( its radius is the shape's size ).
    auto Light::GetRange( scene::Actor &self ) -> core::f32 {
        auto &component{ Require<scene::LightComponent>( self, "Light" ) };

        switch ( component.GetActiveType() ) {
            case renderer::LightType::ePoint: return component.Get<renderer::PointLight>().GetRadius();
            case renderer::LightType::eSpot: return component.Get<renderer::SpotLight>().GetRadius();
            case renderer::LightType::eAreaLight: return component.Get<renderer::AreaLight>().GetRange();
            default: ThrowScriptError( "a directional light has no range" );
        }
    }

    auto Light::SetRange( scene::Actor &self, core::f32 value ) -> void {
        auto &component{ Require<scene::LightComponent>( self, "Light" ) };
        const auto range{ glm::max( RequireFinite( value ), 0.0f ) };

        switch ( component.GetActiveType() ) {
            case renderer::LightType::ePoint: component.Get<renderer::PointLight>().SetRadius( range ); break;
            case renderer::LightType::eSpot: component.Get<renderer::SpotLight>().SetRadius( range ); break;
            case renderer::LightType::eAreaLight: component.Get<renderer::AreaLight>().SetRange( range ); break;
            default: ThrowScriptError( "a directional light has no range" );
        }
    }

    auto Light::GetDirection( scene::Actor &self ) -> core::float3 {
        auto &component{ Require<scene::LightComponent>( self, "Light" ) };

        switch ( component.GetActiveType() ) {
            case renderer::LightType::eSpot: return component.Get<renderer::SpotLight>().GetDirection();
            case renderer::LightType::eDirectional: return component.Get<renderer::DirectionalLight>().GetDirection();
            default: ThrowScriptError( "only spot and directional lights have a direction" );
        }
    }

    auto Light::SetDirection( scene::Actor &self, const core::float3 &value ) -> void {
        auto &component{ Require<scene::LightComponent>( self, "Light" ) };

        switch ( component.GetActiveType() ) {
            case renderer::LightType::eSpot: component.Get<renderer::SpotLight>().SetDirection( RequireFinite( value ) ); break;
            case renderer::LightType::eDirectional: component.Get<renderer::DirectionalLight>().SetDirection( RequireFinite( value ) ); break;
            default: ThrowScriptError( "only spot and directional lights have a direction" );
        }
    }

    // ---------------------------------------------------------------- Camera

    static auto RequireCamera( scene::Actor &self ) -> scene::CameraComponent & {
        return Require<scene::CameraComponent>( self, "Camera" );
    }

    auto Camera::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::CameraComponent>();
    }

    auto Camera::GetFieldOfView( scene::Actor &self ) -> core::f32 {
        return RequireCamera( self ).GetCamera().GetFOV();
    }

    auto Camera::SetFieldOfView( scene::Actor &self, core::f32 value ) -> void {
        RequireCamera( self ).GetCamera().SetFieldOfView( RequireFinite( value ) );
    }

    auto Camera::GetIsOrthographic( scene::Actor &self ) -> bool {
        return RequireCamera( self ).GetCamera().IsOrthographic();
    }

    auto Camera::SetIsOrthographic( scene::Actor &self, const bool value ) -> void {
        RequireCamera( self ).GetCamera().SetProjectionType( value ? scene::ProjectionType::eOrthographic : scene::ProjectionType::ePerspective );
    }

    auto Camera::GetOrthographicHeight( scene::Actor &self ) -> core::f32 {
        return RequireCamera( self ).GetCamera().GetOrthographicHeight();
    }

    auto Camera::SetOrthographicHeight( scene::Actor &self, const core::f32 value ) -> void {
        RequireCamera( self ).GetCamera().SetOrthographicHeight( RequireFinite( value ) );
    }

    auto Camera::GetPixelArt( scene::Actor &self ) -> bool {
        return RequireCamera( self ).GetCamera().GetPixelArt().mEnabled;
    }

    auto Camera::SetPixelArt( scene::Actor &self, const bool value ) -> void {
        auto &camera{ RequireCamera( self ).GetCamera() };
        camera.SetPixelArt( { .mEnabled = value, .mPictureHeight = camera.GetPixelArt().mPictureHeight } );
    }

    auto Camera::GetPictureHeight( scene::Actor &self ) -> core::i32 {
        return core::as<core::i32>( RequireCamera( self ).GetCamera().GetPixelArt().mPictureHeight );
    }

    auto Camera::SetPictureHeight( scene::Actor &self, const core::i32 value ) -> void {
        auto &camera{ RequireCamera( self ).GetCamera() };
        camera.SetPixelArt( { .mEnabled = camera.GetPixelArt().mEnabled, .mPictureHeight = core::as<core::u32>( glm::max( value, 0 ) ) } );
    }

    /** A camera's place and lens as its picture shows the world. */
    struct CameraPicture {
        core::float3x3 mAxes{ 1.0f }; // To the right, up and backward.
        core::float3 mPosition{};

        // Half the picture's size: one metre ahead in perspective, anywhere without it.
        core::float2 mHalfSize{};
        core::f32 mNearPlane{};
        bool mIsOrthographic{};
    };

    // From the actor and not from the last picture, so what a script moved this frame counts.
    static auto GetPicture( scene::Actor &self ) -> CameraPicture {
        const auto &component{ RequireCamera( self ) };
        scene::SceneCamera camera{};
        camera.CopyView( component.GetCamera() );

        // The component's own lens has no size: the view that shows it gives it one.
        if ( const auto *service{ ScriptingService::GetPtr() }; service && !component.IsAspectRatioFixed() ) {
            camera.SetViewportSize( service->GetViewSize().x, service->GetViewSize().y );
        }

        camera.FitPixelArt();
        const auto pose{ scene::Camera::ExtractRenderPose( glm::mat4_cast( Transform::GetRotation( self ) ) ) };
        const auto &projection{ camera.GetProjection() };

        return {
            .mAxes = core::float3x3{ pose },
            .mPosition = Transform::GetPosition( self ),
            .mHalfSize = 1.0f / core::float2{ projection[0][0], projection[1][1] },
            .mNearPlane = camera.GetNearPlane(),
            .mIsOrthographic = camera.IsOrthographic(),
        };
    }

    auto Camera::ViewportPointToRay( scene::Actor &self, const core::float2 &point ) -> abi::Ray {
        const auto picture{ GetPicture( self ) };
        const auto offset{ ( RequireFinite( point ) * 2.0f - 1.0f ) * core::float2{ 1.0f, -1.0f } * picture.mHalfSize };
        const core::float3 ahead{ 0.0f, 0.0f, -1.0f };
        const auto across{ core::float3{ offset, 0.0f } };
        const auto direction{ picture.mIsOrthographic ? ahead : ahead + across };
        const auto origin{ picture.mIsOrthographic ? across + ahead * picture.mNearPlane : direction * picture.mNearPlane };

        abi::Ray ray{};
        ToAbi( picture.mPosition + picture.mAxes * origin, ray.mOrigin );
        ToAbi( picture.mAxes * glm::normalize( direction ), ray.mDirection );
        return ray;
    }

    auto Camera::WorldToViewportPoint( scene::Actor &self, const core::float3 &position ) -> core::float3 {
        const auto picture{ GetPicture( self ) };
        const auto local{ glm::transpose( picture.mAxes ) * ( RequireFinite( position ) - picture.mPosition ) };
        const auto distance{ -local.z };

        // At the camera's own depth nothing has a place in the picture.
        const auto scale{ picture.mIsOrthographic ? 1.0f : glm::max( glm::abs( distance ), kMinViewDistance ) * ( distance < 0.0f ? -1.0f : 1.0f ) };
        const auto point{ core::float2{ local } / ( picture.mHalfSize * scale ) * core::float2{ 0.5f, -0.5f } + 0.5f };
        return { point, distance };
    }

    auto Camera::GetNearClipPlane( scene::Actor &self ) -> core::f32 {
        return RequireCamera( self ).GetCamera().GetNearPlane();
    }

    auto Camera::SetNearClipPlane( scene::Actor &self, core::f32 value ) -> void {
        RequireCamera( self ).GetCamera().SetNearPlane( RequireFinite( value ) );
    }

    auto Camera::GetFarClipPlane( scene::Actor &self ) -> core::f32 {
        return RequireCamera( self ).GetCamera().GetFarPlane();
    }

    auto Camera::SetFarClipPlane( scene::Actor &self, core::f32 value ) -> void {
        RequireCamera( self ).GetCamera().SetFarPlane( RequireFinite( value ) );
    }

    auto Camera::GetIsMain( scene::Actor &self ) -> bool {
        return RequireCamera( self ).IsMainCamera();
    }

    auto Camera::GetPriority( scene::Actor &self ) -> core::i32 {
        return RequireCamera( self ).GetPriority();
    }

    auto Camera::SetPriority( scene::Actor &self, const core::i32 value ) -> void {
        RequireCamera( self ).SetPriority( value );
    }

    auto Camera::GetBlendTime( scene::Actor &self ) -> core::f32 {
        return RequireCamera( self ).GetBlendTime();
    }

    auto Camera::SetBlendTime( scene::Actor &self, const core::f32 value ) -> void {
        RequireCamera( self ).SetBlendTime( RequireFinite( value ) );
    }

    // Changes one of the camera's depth of field settings; the camera keeps them in range.
    template<typename Change>
    static auto EditDepthOfField( scene::Actor &self, Change &&change ) -> void {
        auto &camera{ RequireCamera( self ).GetCamera() };
        auto settings{ camera.GetDepthOfFieldSettings() };
        change( settings );
        camera.SetDepthOfFieldSettings( settings );
    }

    static auto GetDepthOfFieldSettings( scene::Actor &self ) -> const scene::DepthOfFieldSettings & {
        return RequireCamera( self ).GetCamera().GetDepthOfFieldSettings();
    }

    auto Camera::GetDepthOfField( scene::Actor &self ) -> bool {
        return GetDepthOfFieldSettings( self ).mEnabled;
    }

    auto Camera::SetDepthOfField( scene::Actor &self, bool value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mEnabled = value; } );
    }

    auto Camera::GetFocusDistance( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mFocusDistance;
    }

    auto Camera::SetFocusDistance( scene::Actor &self, core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocusDistance = RequireFinite( value ); } );
    }

    auto Camera::GetFocusMode( scene::Actor &self ) -> CameraFocusMode {
        switch ( GetDepthOfFieldSettings( self ).mFocus.mMode ) {
            case scene::CameraFocusMode::eActor: return CameraFocusMode::eActor;
            case scene::CameraFocusMode::eScreen: return CameraFocusMode::eScreen;
            default: return CameraFocusMode::eDistance;
        }
    }

    auto Camera::SetFocusMode( scene::Actor &self, const CameraFocusMode value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) {
            switch ( value ) {
                case CameraFocusMode::eActor: settings.mFocus.mMode = scene::CameraFocusMode::eActor; break;
                case CameraFocusMode::eScreen: settings.mFocus.mMode = scene::CameraFocusMode::eScreen; break;
                default: settings.mFocus.mMode = scene::CameraFocusMode::eDistance; break;
            }
        } );
    }

    auto Camera::GetFocusActor( scene::Actor &self ) -> scene::Actor * {
        const auto id{ GetDepthOfFieldSettings( self ).mFocus.mActor };
        return id == 0 ? nullptr : ScriptContext::RequireCurrent().FindByID( id );
    }

    auto Camera::SetFocusActor( scene::Actor &self, scene::Actor *value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) {
            settings.mFocus.mActor = value ? value->GetComponent<scene::TagComponent>().GetGuid() : 0;
        } );
    }

    auto Camera::GetFocusJoint( scene::Actor &self ) -> eastl::string {
        return GetDepthOfFieldSettings( self ).mFocus.mJoint;
    }

    auto Camera::SetFocusJoint( scene::Actor &self, const eastl::string_view value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocus.mJoint = value; } );
    }

    auto Camera::GetFocusOffset( scene::Actor &self ) -> core::float3 {
        return GetDepthOfFieldSettings( self ).mFocus.mOffset;
    }

    auto Camera::SetFocusOffset( scene::Actor &self, const core::float3 &value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocus.mOffset = RequireFinite( value ); } );
    }

    auto Camera::GetFocusPoint( scene::Actor &self ) -> core::float2 {
        return GetDepthOfFieldSettings( self ).mFocus.mScreenPoint;
    }

    auto Camera::SetFocusPoint( scene::Actor &self, const core::float2 &value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocus.mScreenPoint = RequireFinite( value ); } );
    }

    auto Camera::GetFocusSmoothing( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mFocus.mSmoothing;
    }

    auto Camera::SetFocusSmoothing( scene::Actor &self, const core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocus.mSmoothing = RequireFinite( value ); } );
    }

    auto Camera::GetFocusDelay( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mFocus.mDelay;
    }

    auto Camera::SetFocusDelay( scene::Actor &self, const core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocus.mDelay = RequireFinite( value ); } );
    }

    auto Camera::GetAperture( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mAperture;
    }

    auto Camera::SetAperture( scene::Actor &self, core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mAperture = RequireFinite( value ); } );
    }

    auto Camera::GetFocalLength( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mFocalLength;
    }

    auto Camera::SetFocalLength( scene::Actor &self, core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mFocalLength = RequireFinite( value ); } );
    }

    auto Camera::GetBladeCount( scene::Actor &self ) -> core::i32 {
        return static_cast<core::i32>( GetDepthOfFieldSettings( self ).mBladeCount );
    }

    auto Camera::SetBladeCount( scene::Actor &self, core::i32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mBladeCount = static_cast<core::u32>( std::max( value, 0 ) ); } );
    }

    auto Camera::GetBladeCurvature( scene::Actor &self ) -> core::f32 {
        return GetDepthOfFieldSettings( self ).mBladeCurvature;
    }

    auto Camera::SetBladeCurvature( scene::Actor &self, core::f32 value ) -> void {
        EditDepthOfField( self, [&]( scene::DepthOfFieldSettings &settings ) { settings.mBladeCurvature = RequireFinite( value ); } );
    }

    // ---------------------------------------------------------------- AudioSource

    static auto RequireAudio( scene::Actor &self ) -> scene::AudioSourceComponent & {
        return Require<scene::AudioSourceComponent>( self, "AudioSource" );
    }

    // The voice, up to date with the component; empty without a clip.
    static auto RequireVoice( scene::Actor &self ) -> audio::AudioSourceHandle {
        const auto &component{ RequireAudio( self ) };
        return self.GetOrEmplace<scene::AudioVoice>().Follow( component );
    }

    auto AudioSource::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::AudioSourceComponent>();
    }

    auto AudioSource::GetVolume( scene::Actor &self ) -> core::f32 {
        return RequireAudio( self ).GetSettings().mVolume;
    }

    // Gain and pitch change in place: restarting the source would click instead of fading.
    auto AudioSource::SetVolume( scene::Actor &self, core::f32 value ) -> void {
        auto &component{ RequireAudio( self ) };
        auto settings{ component.GetSettings() };
        settings.mVolume = glm::max( RequireFinite( value ), 0.0f );
        component.SetSettings( settings );
    }

    auto AudioSource::GetPitch( scene::Actor &self ) -> core::f32 {
        return RequireAudio( self ).GetSettings().mPitch;
    }

    auto AudioSource::SetPitch( scene::Actor &self, core::f32 value ) -> void {
        auto &component{ RequireAudio( self ) };
        auto settings{ component.GetSettings() };
        settings.mPitch = RequireFinite( value );
        component.SetSettings( settings );
    }

    auto AudioSource::GetIsPlaying( scene::Actor &self ) -> bool {
        const auto source{ RequireVoice( self ) };
        return source && source->IsPlaying();
    }

    auto AudioSource::Play( scene::Actor &self ) -> void {
        if ( auto source{ RequireVoice( self ) }; source && !source->IsPlaying() ) {
            source->Play();
        }
    }

    auto AudioSource::Stop( scene::Actor &self ) -> void {
        if ( auto source{ RequireVoice( self ) }; source && source->IsPlaying() ) {
            source->Stop();
        }
    }

    auto AudioSource::PlayClip( scene::Actor &self, eastl::string_view path ) -> void {
        auto &component{ RequireAudio( self ) };
        auto file{ filesystem::FileService::Get()->LoadFile( ProjectScripts::Resolve( path ) ) };

        if ( !file ) {
            ThrowScriptError( "the audio file could not be opened" );
        }

        auto clip{ asset::AssetRegistryService::Get()->LoadNow<asset::AudioClip>( asset::AudioLoadDescription{ .mFile = file } ).GetResource() };

        if ( !clip ) {
            ThrowScriptError( "the audio file could not be decoded" );
        }

        component.SetClip( clip );

        if ( auto source{ RequireVoice( self ) } ) {
            source->Play();
        }
    }

    // ---------------------------------------------------------------- Music

    static auto RequireMusic( scene::Actor &self ) -> scene::MusicPlayer & {
        ( void )Require<scene::MusicComponent>( self, "Music" );
        return self.GetOrEmplace<scene::MusicPlayer>();
    }

    // Less than nothing stands for the component's own time.
    static auto GetFadeSeconds( const core::f32 seconds ) -> eastl::optional<core::f32> {
        return RequireFinite( seconds ) < 0.0f ? eastl::optional<core::f32>{} : seconds;
    }

    static auto HasMood( const scene::World &world, const scene::Actor &self, const eastl::string_view mood ) -> bool {
        const auto &children{ self.GetComponent<scene::RelationComponent>().GetChildren() };
        return std::ranges::any_of( children, [&]( const core::u64 id ) {
            const auto *child{ world.FindByID( id ) };
            return child && child->HasComponent<scene::AudioSourceComponent>() && mood == child->GetComponent<scene::TagComponent>().GetTag();
        } );
    }

    auto Music::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::MusicComponent>();
    }

    auto Music::GetMood( scene::Actor &self ) -> eastl::string {
        return RequireMusic( self ).GetMood();
    }

    auto Music::Play( scene::Actor &self, const eastl::string_view mood, const core::f32 seconds ) -> void {
        auto &player{ RequireMusic( self ) };

        if ( !HasMood( ScriptContext::RequireCurrent(), self, mood ) ) {
            ThrowScriptError( "no actor below this music has that name and an AudioSource" );
        }

        if ( player.GetMood() != mood ) {
            player.SetMood( mood, GetFadeSeconds( seconds ) );
        }
    }

    auto Music::Stop( scene::Actor &self, const core::f32 seconds ) -> void {
        RequireMusic( self ).SetMood( {}, GetFadeSeconds( seconds ) );
    }

    // ---------------------------------------------------------------- Animator

    static auto RequireAnimator( scene::Actor &self ) -> animation::Animator & {
        const auto &component{ Require<scene::AnimatorComponent>( self, "Animator" ) };
        auto *animator{ ScriptContext::RequireCurrent().GetAnimation().Find( component.GetAnimatorID() ) };

        if ( animator == nullptr ) {
            ThrowScriptError( "the animator is not loaded" );
        }

        return *animator;
    }

    // The actor's world matrix from its local transforms, so IK targets set during a script use
    // this frame's poses rather than last frame's published ones.
    static auto GetFreshWorldMatrix( const scene::Actor &self ) -> core::float4x4 {
        auto &world{ ScriptContext::RequireCurrent() };
        auto matrix{ self.GetComponent<scene::TransformComponent>().GetTransform() };

        for ( const auto *current{ &self }; const auto &parent{ current->GetComponent<scene::RelationComponent>().GetParent() }; ) {
            current = world.FindByID( *parent );

            if ( current == nullptr ) {
                break;
            }

            matrix = current->GetComponent<scene::TransformComponent>().GetTransform() * matrix;
        }

        return matrix;
    }

    static auto RequireJoint( const animation::Animator &animator, core::i32 joint, core::u32 rig ) -> core::float4x4 {
        const auto &pose{ animator.GetUnconstrainedJointModelMatrices( rig ) };

        if ( joint < 0 || static_cast<core::usize>( joint ) >= pose.size() ) {
            ThrowScriptError( "no joint with this number" );
        }

        return pose[joint];
    }

    static auto RequireSlot( core::i32 slot ) -> core::usize {
        if ( slot < 0 || slot >= kConstraintSlots ) {
            ThrowScriptError( "IK slots are 0 to 31" );
        }

        return static_cast<core::usize>( slot );
    }

    auto Animator::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::AnimatorComponent>();
    }

    auto Animator::CrossFade( scene::Actor &self, eastl::string_view clip, core::f32 seconds ) -> bool {
        return RequireAnimator( self ).CrossFadeAnimation( eastl::string{ clip }.c_str(), glm::max( RequireFinite( seconds ), 0.0f ) );
    }

    static auto RequireGraph( scene::Actor &self ) -> animation::AnimationGraphInstance & {
        auto *graph{ RequireAnimator( self ).GetGraph() };

        if ( graph == nullptr ) {
            ThrowScriptError( "the Animator has no graph; give it one in the Inspector" );
        }

        return *graph;
    }

    static auto SetParameter( scene::Actor &self, const eastl::string_view name, const core::f32 value ) -> void {
        if ( !RequireGraph( self ).SetParameter( name, value ) ) {
            ThrowScriptError( "the animation graph has no parameter with this name" );
        }
    }

    static auto SetGoal( scene::Actor &self, scene::AnimatorGoal goal ) -> void {
        const auto *rig{ RequireAnimator( self ).GetRig() };

        if ( rig == nullptr || rig->GetRig()->FindGoal( goal.mName ) == nullptr ) {
            ThrowScriptError( "the character's rig has no goal with this name" );
        }

        goal.mWeight = glm::clamp( RequireFinite( goal.mWeight ), 0.0f, 1.0f );
        self.GetComponent<scene::AnimatorComponent>().SetGoal( goal );
    }

    static auto GetId( const scene::Actor &actor ) -> core::u64 {
        return static_cast<core::u64>( actor.GetComponent<scene::TagComponent>().GetGuid() );
    }

    // What the state machine that stands for the character is doing.
    static auto GetMachine( scene::Actor &self ) -> const animation::MachineStatus * {
        const auto *graph{ RequireAnimator( self ).GetGraph() };

        if ( graph == nullptr ) {
            return nullptr;
        }

        const auto machines{ graph->GetMachines() };
        const auto found{ eastl::find_if( machines.begin(), machines.end(), [main = graph->GetGraph()->GetMainMachine()]( const animation::MachineStatus &status ) {
            return status.mMachine == main;
        } ) };

        return found == machines.end() ? nullptr : found;
    }

    auto Animator::GetLookAt( scene::Actor &self ) -> scene::Actor * {
        const auto &goals{ Require<scene::AnimatorComponent>( self, "Animator" ).GetGoals() };
        const auto goal{ eastl::find_if( goals.begin(), goals.end(), []( const scene::AnimatorGoal &candidate ) {
            return animation::kLookGoal == eastl::string_view{ candidate.mName };
        } ) };

        return goal == goals.end() || goal->mActor == 0 ? nullptr : ScriptContext::RequireCurrent().FindByID( goal->mActor );
    }

    auto Animator::SetLookAt( scene::Actor &self, scene::Actor *value ) -> void {
        SetIKTarget( self, animation::kLookGoal, value, 1.0f );
    }

    auto Animator::GetCurrentState( scene::Actor &self ) -> eastl::string {
        const auto *status{ GetMachine( self ) };
        const auto *machine{ status ? RequireGraph( self ).GetGraph()->FindMachine( status->mMachine ) : nullptr };
        const auto *state{ machine ? machine->FindState( status->mState ) : nullptr };
        return state ? state->mName : eastl::string{};
    }

    auto Animator::GetStateTime( scene::Actor &self ) -> core::f32 {
        const auto *status{ GetMachine( self ) };
        return status ? status->mProgress : 0.0f;
    }

    auto Animator::GetRootMotion( scene::Actor &self ) -> bool {
        return Require<scene::AnimatorComponent>( self, "Animator" ).HasRootMotion();
    }

    auto Animator::SetRootMotion( scene::Actor &self, const bool value ) -> void {
        Require<scene::AnimatorComponent>( self, "Animator" ).SetRootMotion( value );
    }

    auto Animator::GetEventValue( scene::Actor &self ) -> core::f32 {
        return RequireAnimator( self ).GetEventValue();
    }

    auto Animator::SetFloat( scene::Actor &self, const eastl::string_view name, const core::f32 value, const core::f32 damping ) -> void {
        if ( !RequireGraph( self ).SetParameter( name, RequireFinite( value ), glm::max( RequireFinite( damping ), 0.0f ), Time::GetDeltaTime() ) ) {
            ThrowScriptError( "the animation graph has no parameter with this name" );
        }
    }

    auto Animator::SetInteger( scene::Actor &self, const eastl::string_view name, const core::i32 value ) -> void {
        SetParameter( self, name, static_cast<core::f32>( value ) );
    }

    auto Animator::SetBool( scene::Actor &self, const eastl::string_view name, const bool value ) -> void {
        SetParameter( self, name, value ? 1.0f : 0.0f );
    }

    auto Animator::SetTrigger( scene::Actor &self, const eastl::string_view name ) -> void {
        SetParameter( self, name, 1.0f );
    }

    auto Animator::ResetTrigger( scene::Actor &self, const eastl::string_view name ) -> void {
        SetParameter( self, name, 0.0f );
    }

    auto Animator::GetFloat( scene::Actor &self, const eastl::string_view name ) -> core::f32 {
        const auto *value{ RequireGraph( self ).FindParameter( name ) };

        if ( value == nullptr ) {
            ThrowScriptError( "the animation graph has no parameter with this name" );
        }

        return *value;
    }

    auto Animator::GetCurve( scene::Actor &self, const eastl::string_view name ) -> core::f32 {
        const auto &curves{ RequireAnimator( self ).GetOutput().mCurves };
        const auto found{ curves.find( eastl::string{ name } ) };
        return found == curves.end() ? 0.0f : found->second;
    }

    // Nothing happens at once when no mesh has it: a name that is wrong would stay a riddle.
    static auto RequireMorph( const scene::Actor &self, const eastl::string_view name ) -> void {
        const auto names{ scene::MorphSystem::GetNames( ScriptContext::RequireCurrent(), self ) };

        if ( eastl::none_of( names.begin(), names.end(), [name]( const eastl::string &candidate ) { return eastl::string_view{ candidate } == name; } ) ) {
            ThrowScriptError( "no mesh of the character has a morph target with this name" );
        }
    }

    static auto GetMorphWeight( const scene::Actor &self, const eastl::string_view name ) -> core::f32 {
        const auto *component{ self.HasComponent<scene::MorphTargetsComponent>() ? &self.GetComponent<scene::MorphTargetsComponent>() : nullptr };
        const auto *weight{ component ? component->FindWeight( name ) : nullptr };
        return weight ? *weight : scene::MorphSystem::GetModelWeight( ScriptContext::RequireCurrent(), self, name );
    }

    static auto SetMorphWeight( scene::Actor &self, const eastl::string_view name, const core::f32 value ) -> void {
        auto &component{ self.GetOrEmplace<scene::MorphTargetsComponent>() };

        // Looked up once: what is set already was found before.
        if ( component.FindWeight( name ) == nullptr ) {
            RequireMorph( self, name );
        }

        component.SetWeight( name, RequireFinite( value ) );
    }

    auto Animator::SetMorph( scene::Actor &self, const eastl::string_view name, const core::f32 value ) -> void {
        ( void )RequireAnimator( self );
        SetMorphWeight( self, name, value );
    }

    auto Animator::GetMorph( scene::Actor &self, const eastl::string_view name ) -> core::f32 {
        ( void )RequireAnimator( self );
        return GetMorphWeight( self, name );
    }

    auto MorphTargets::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::MorphTargetsComponent>();
    }

    auto MorphTargets::SetWeight( scene::Actor &self, const eastl::string_view name, const core::f32 value ) -> void {
        ( void )Require<scene::MorphTargetsComponent>( self, "MorphTargets" );
        SetMorphWeight( self, name, value );
    }

    auto MorphTargets::GetWeight( scene::Actor &self, const eastl::string_view name ) -> core::f32 {
        ( void )Require<scene::MorphTargetsComponent>( self, "MorphTargets" );
        return GetMorphWeight( self, name );
    }

    auto MorphTargets::ResetWeight( scene::Actor &self, const eastl::string_view name ) -> void {
        Require<scene::MorphTargetsComponent>( self, "MorphTargets" ).ResetWeight( name );
    }

    auto MorphTargets::Has( scene::Actor &self, const eastl::string_view name ) -> bool {
        const auto names{ scene::MorphSystem::GetNames( ScriptContext::RequireCurrent(), self ) };
        return eastl::any_of( names.begin(), names.end(), [name]( const eastl::string &candidate ) { return eastl::string_view{ candidate } == name; } );
    }

    auto Animator::PlayOnce( scene::Actor &self, const eastl::string_view clip, const core::f32 seconds ) -> bool {
        return RequireAnimator( self ).PlayOnce( clip, RequireFinite( seconds ) );
    }

    auto Animator::PlayGraph( scene::Actor &self, const core::f32 seconds ) -> bool {
        return RequireAnimator( self ).PlayGraph( RequireFinite( seconds ) );
    }

    auto Animator::SetIKTarget( scene::Actor &self, const eastl::string_view goal, scene::Actor *target, const core::f32 weight ) -> void {
        if ( target == nullptr ) {
            ClearIK( self, goal );
            return;
        }

        SetGoal( self, { .mName = eastl::string{ goal }, .mActor = GetId( *target ), .mWeight = weight } );
    }

    auto Animator::SetIKPosition( scene::Actor &self, const eastl::string_view goal, const core::float3 &position, const core::f32 weight ) -> void {
        SetGoal( self, { .mName = eastl::string{ goal }, .mPoint = core::double3{ RequireFinite( position ) }, .mWeight = weight } );
    }

    auto Animator::ClearIK( scene::Actor &self, const eastl::string_view goal ) -> void {
        Require<scene::AnimatorComponent>( self, "Animator" ).RemoveGoal( goal );
    }

    auto Animator::FindJoint( scene::Actor &self, eastl::string_view name, core::u32 rig ) -> core::i32 {
        return RequireAnimator( self ).FindJoint( eastl::string{ name }.c_str(), rig );
    }

    auto Animator::GetJointPosition( scene::Actor &self, core::i32 joint, core::u32 rig ) -> core::float3 {
        const auto model{ RequireJoint( RequireAnimator( self ), joint, rig ) };
        return core::float3{ GetFreshWorldMatrix( self ) * model[3] };
    }

    auto Animator::SetTwoBoneIK( scene::Actor &self, core::i32 slot, core::i32 start, core::i32 middle, core::i32 end, const core::float3 &target, const core::float3 &pole,
        core::f32 weight, const core::float3 &middleAxis, core::u32 rig ) -> void {
        auto &animator{ RequireAnimator( self ) };
        const auto startJoint{ RequireJoint( animator, start, rig ) };
        const auto middleJoint{ RequireJoint( animator, middle, rig ) };
        const auto endJoint{ RequireJoint( animator, end, rig ) };

        // Targets are given in world space; the constraints work in the model's.
        const auto toModel{ glm::inverse( GetFreshWorldMatrix( self ) ) };
        const core::float3 modelTarget{ toModel * core::float4{ RequireFinite( target ), 1.0f } };
        const core::float3 modelPole{ toModel * core::float4{ RequireFinite( pole ), 0.0f } };

        // The elbow bends about the axis normal to the limb's plane, in the middle joint's space.
        const core::float3 upper{ middleJoint[3] - startJoint[3] };
        const core::float3 lower{ endJoint[3] - middleJoint[3] };
        // A given hinge wins: a straight limb has no bend to find it from.
        auto axis{ glm::dot( middleAxis, middleAxis ) > kMinAxisLengthSquared ? RequireFinite( middleAxis ) : glm::inverse( core::float3x3{ middleJoint } ) * glm::cross( upper, lower ) };
        axis = glm::dot( axis, axis ) > kMinAxisLengthSquared ? glm::normalize( axis ) : core::float3{ 1.0f, 0.0f, 0.0f };

        auto &constraints{ animator.GetConstraints( rig ).mTwoBones };
        const auto index{ RequireSlot( slot ) };
        constraints.resize( eastl::max( constraints.size(), index + 1 ) );

        const auto clampedWeight{ glm::clamp( RequireFinite( weight ), 0.0f, 1.0f ) };
        auto &constraint{ constraints[index] };
        constraint.mStart = start;
        constraint.mMiddle = middle;
        constraint.mEnd = end;
        constraint.mTarget = modelTarget;
        constraint.mPole = modelPole;
        constraint.mMiddleAxis = axis;
        constraint.mWeight = clampedWeight;
        constraint.mSoften = kTwoBoneSoften;
        constraint.mEnabled = clampedWeight > 0.0f;
    }

    auto Animator::SetAimIK( scene::Actor &self, core::i32 slot, core::i32 joint, const core::float3 &target, const core::float3 &pole, const core::float3 &forward,
        const core::float3 &up, core::f32 weight, core::u32 rig ) -> void {
        auto &animator{ RequireAnimator( self ) };
        ( void )RequireJoint( animator, joint, rig );

        const auto toModel{ glm::inverse( GetFreshWorldMatrix( self ) ) };
        auto &constraints{ animator.GetConstraints( rig ).mAims };
        const auto index{ RequireSlot( slot ) };
        constraints.resize( eastl::max( constraints.size(), index + 1 ) );

        const auto clampedWeight{ glm::clamp( RequireFinite( weight ), 0.0f, 1.0f ) };
        auto &constraint{ constraints[index] };
        constraint.mJoint = joint;
        constraint.mTarget = core::float3{ toModel * core::float4{ RequireFinite( target ), 1.0f } };
        constraint.mPole = core::float3{ toModel * core::float4{ RequireFinite( pole ), 0.0f } };
        constraint.mForward = RequireFinite( forward );
        constraint.mUp = RequireFinite( up );
        constraint.mWeight = clampedWeight;
        constraint.mEnabled = clampedWeight > 0.0f;
    }

    // ---------------------------------------------------------------- Ragdoll

    static auto RequireRagdoll( scene::Actor &self ) -> scene::RagdollComponent & {
        return Require<scene::RagdollComponent>( self, "Ragdoll" );
    }

    auto Ragdoll::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::RagdollComponent>();
    }

    auto Ragdoll::GetMode( scene::Actor &self ) -> RagdollMode {
        return static_cast<RagdollMode>( RequireRagdoll( self ).GetMode() );
    }

    auto Ragdoll::SetMode( scene::Actor &self, const RagdollMode value ) -> void {
        RequireRagdoll( self ).SetMode( static_cast<scene::RagdollMode>( value ) );
    }

    auto Ragdoll::GetStrength( scene::Actor &self ) -> core::f32 {
        return RequireRagdoll( self ).GetStrength();
    }

    auto Ragdoll::SetStrength( scene::Actor &self, const core::f32 value ) -> void {
        RequireRagdoll( self ).SetStrength( RequireFinite( value ) );
    }

    auto Ragdoll::GetIsResting( scene::Actor &self ) -> bool {
        return RequireRagdoll( self ).IsResting();
    }

    auto Ragdoll::GetIsFaceDown( scene::Actor &self ) -> bool {
        return RequireRagdoll( self ).IsFaceDown();
    }

    auto Ragdoll::SetPartStrength( scene::Actor &self, const eastl::string_view part, const core::f32 strength, const core::f32 recover ) -> void {
        RequireRagdoll( self ).SetPartStrength( {
            .mMask = eastl::string{ part },
            .mStrength = RequireFinite( strength ),
            .mRecovery = RequireFinite( recover ),
        } );
    }

    auto Ragdoll::AddImpulse( scene::Actor &self, const core::float3 &point, const core::float3 &impulse ) -> void {
        RequireRagdoll( self ).Push( {
            .mPoint = core::double3{ RequireFinite( point ) },
            .mImpulse = RequireFinite( impulse ),
        } );
    }

    auto Ragdoll::GetUp( scene::Actor &self, const core::f32 seconds ) -> void {
        RequireRagdoll( self ).GetUp( RequireFinite( seconds ) );
    }

    // ---------------------------------------------------------------- CharacterController

    auto CharacterController::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::CharacterControllerComponent>();
    }

    auto CharacterController::GetIsGrounded( scene::Actor &self ) -> bool {
        return Require<scene::CharacterControllerComponent>( self, "CharacterController" ).IsGrounded();
    }

    // Scripts call Move every frame with zero while no jump is wanted; only a positive speed is a
    // request, held until the next physics step.
    auto CharacterController::Move( scene::Actor &self, const core::float3 &velocity, core::f32 jumpSpeed ) -> void {
        auto &character{ Require<scene::CharacterControllerComponent>( self, "CharacterController" ) };
        character.SetMoveVelocity( RequireFinite( velocity ) );

        if ( RequireFinite( jumpSpeed ) > 0.0f ) {
            character.RequestJump( jumpSpeed );
        }
    }

    // ---------------------------------------------------------------- Vehicle

    static auto RequireVehicleBody( scene::Actor &self ) -> scene::RigidBodyComponent & {
        ( void )Require<scene::VehicleComponent>( self, "Vehicle" );
        return Require<scene::RigidBodyComponent>( self, "Rigidbody" );
    }

    auto Vehicle::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::VehicleComponent>();
    }

    auto Vehicle::GetForwardSpeed( scene::Actor &self ) -> core::f32 {
        const auto velocity{ RequireVehicleBody( self ).GetLinearVelocity() };
        const core::float3 forward{ self.GetComponent<scene::TransformComponent>().GetWorldTransform()[2] };
        const auto length{ glm::length( forward ) };
        return length > 0.0f ? glm::dot( velocity, forward / length ) : 0.0f;
    }

    auto Vehicle::GetVelocity( scene::Actor &self ) -> core::float3 {
        return RequireVehicleBody( self ).GetLinearVelocity();
    }

    auto Vehicle::SetInputs( scene::Actor &self, core::f32 throttle, core::f32 steering, core::f32 brake, core::f32 handBrake ) -> void {
        auto &vehicle{ Require<scene::VehicleComponent>( self, "Vehicle" ) };
        vehicle.mThrottle = glm::clamp( RequireFinite( throttle ), -1.0f, 1.0f );
        vehicle.mSteer = glm::clamp( RequireFinite( steering ), -1.0f, 1.0f );
        vehicle.mBrake = glm::clamp( RequireFinite( brake ), 0.0f, 1.0f );
        vehicle.mHandBrake = glm::clamp( RequireFinite( handBrake ), 0.0f, 1.0f );
    }

    // A teleport and cleared momentum through the components: the physics synchronization applies
    // both without rebuilding the wheel constraints.
    auto Vehicle::ResetPose( scene::Actor &self, const core::float3 &position, const core::float3 &eulerAngles ) -> void {
        auto &body{ RequireVehicleBody( self ) };
        auto &transform{ self.GetComponent<scene::TransformComponent>() };
        transform.SetTranslation( RequireFinite( position ) );
        transform.SetRotation( RequireFinite( eulerAngles ) );
        body.SetLinearVelocity( core::float3{} );
        body.SetAngularVelocity( core::float3{} );
        SetInputs( self, 0.0f, 0.0f, 0.0f, 0.0f );
    }

    // ---------------------------------------------------------------- Canvas

    static auto RequireCanvas( scene::Actor &self ) -> renderer::Canvas & {
        return Require<scene::CanvasComponent>( self, "Canvas" ).GetCanvas();
    }

    static auto RequireElement( renderer::Canvas &canvas, eastl::string_view name ) -> renderer::CanvasCommand & {
        auto *command{ canvas.FindElement( canvas.FindElement( name ) ) };

        if ( command == nullptr ) {
            ThrowScriptError( "the canvas has no element with this name" );
        }

        return *command;
    }

    auto Canvas::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::CanvasComponent>();
    }

    auto Canvas::HasElement( scene::Actor &self, eastl::string_view element ) -> bool {
        auto &canvas{ RequireCanvas( self ) };
        return canvas.FindElement( canvas.FindElement( element ) ) != nullptr;
    }

    auto Canvas::SetText( scene::Actor &self, eastl::string_view element, eastl::string_view text ) -> void {
        RequireElement( RequireCanvas( self ), element ).mText = text;
    }

    auto Canvas::GetValue( scene::Actor &self, eastl::string_view element ) -> core::f32 {
        return RequireElement( RequireCanvas( self ), element ).mValue;
    }

    auto Canvas::SetValue( scene::Actor &self, eastl::string_view element, core::f32 value ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        ( void )RequireElement( canvas, element );
        canvas.SetValue( canvas.FindElement( element ), RequireFinite( value ) );
    }

    // About the widget's pivot; rendering and hit tests use the canvas's shared transform.
    auto Canvas::SetRotation( scene::Actor &self, eastl::string_view element, core::f32 degrees ) -> void {
        RequireElement( RequireCanvas( self ), element ).mTransform.mRotation = std::remainder( RequireFinite( degrees ), kFullTurnDegrees );
    }

    auto Canvas::SetVisible( scene::Actor &self, eastl::string_view element, bool visible ) -> void {
        RequireElement( RequireCanvas( self ), element ).mVisible = visible;
    }

    auto Canvas::IsVisible( scene::Actor &self, eastl::string_view element ) -> bool {
        return RequireElement( RequireCanvas( self ), element ).mVisible;
    }

    auto Canvas::SetInteractable( scene::Actor &self, eastl::string_view element, bool interactable ) -> void {
        RequireElement( RequireCanvas( self ), element ).mEnabled = interactable;
    }

    // The canvas latches activations and value changes until a script takes them.
    auto Canvas::WasClicked( scene::Actor &self, eastl::string_view element ) -> bool {
        auto &canvas{ RequireCanvas( self ) };
        ( void )RequireElement( canvas, element );
        return canvas.ConsumeElementClick( canvas.FindElement( element ) );
    }

    auto Canvas::WasValueChanged( scene::Actor &self, eastl::string_view element ) -> bool {
        auto &canvas{ RequireCanvas( self ) };
        ( void )RequireElement( canvas, element );
        return canvas.ConsumeValueChange( canvas.FindElement( element ) );
    }

    // Options, focus and menus built from scripts.

    // Elements a script adds look like the editor's new widgets: a blue fill for controls, a
    // dark translucent panel, white text.
    static constexpr core::float4 kControlColor{ 0.25f, 0.45f, 0.8f, 1.0f };
    static constexpr core::float4 kPanelColor{ 0.05f, 0.06f, 0.08f, 0.85f };
    static constexpr core::float4 kTextColor{ 1.0f, 1.0f, 1.0f, 1.0f };
    static constexpr core::f32 kControlRounding{ 6.0f };
    static constexpr core::f32 kOutlineThickness{ 2.0f };
    static constexpr core::f32 kMaximumFontSize{ 2048.0f };

    static auto RequireChoice( renderer::Canvas &canvas, eastl::string_view name ) -> renderer::CanvasCommand & {
        auto &command{ RequireElement( canvas, name ) };

        if ( command.mType != renderer::CanvasCommandType::eDropdown && command.mType != renderer::CanvasCommandType::eList ) {
            ThrowScriptError( "the element is not a dropdown or a list" );
        }

        return command;
    }

    auto Canvas::GetText( scene::Actor &self, eastl::string_view element ) -> eastl::string {
        return RequireElement( RequireCanvas( self ), element ).mText;
    }

    auto Canvas::SetOptions( scene::Actor &self, eastl::string_view element, eastl::string_view options ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        auto &command{ RequireChoice( canvas, element ) };
        command.mText = options;
        command.mScroll = 0;
        command.mExpanded = false;
        canvas.SetSelected( command.mId, command.mSelected );
    }

    auto Canvas::GetOptionCount( scene::Actor &self, eastl::string_view element ) -> core::i32 {
        return RequireChoice( RequireCanvas( self ), element ).GetOptionCount();
    }

    auto Canvas::GetOption( scene::Actor &self, eastl::string_view element, core::i32 index ) -> eastl::string {
        return eastl::string{ RequireChoice( RequireCanvas( self ), element ).GetOption( index ) };
    }

    auto Canvas::GetSelected( scene::Actor &self, eastl::string_view element ) -> core::i32 {
        return RequireChoice( RequireCanvas( self ), element ).mSelected;
    }

    auto Canvas::SetSelected( scene::Actor &self, eastl::string_view element, core::i32 index ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        canvas.SetSelected( RequireChoice( canvas, element ).mId, index );
    }

    auto Canvas::Focus( scene::Actor &self, eastl::string_view element ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        auto &command{ RequireElement( canvas, element ) };

        if ( !renderer::IsCanvasControl( command.mType ) ) {
            ThrowScriptError( "only buttons, toggles, sliders, dropdowns and lists take the focus" );
        }

        canvas.Focus( command.mId );
    }

    auto Canvas::GetFocused( scene::Actor &self ) -> eastl::string {
        auto &canvas{ RequireCanvas( self ) };
        const auto *command{ canvas.FindElement( canvas.GetFocusedElement() ) };
        return command != nullptr ? command->mName : eastl::string{};
    }

    auto Canvas::WasCancelled( scene::Actor &self ) -> bool {
        return RequireCanvas( self ).ConsumeCancel();
    }

    auto Canvas::AddElement( scene::Actor &self, eastl::string_view name, CanvasElementType type, const core::float2 &position,
                             const core::float2 &size, eastl::string_view text ) -> void {
        auto &canvas{ RequireCanvas( self ) };

        if ( name.empty() || canvas.FindElement( name ) != renderer::kInvalidCanvasElement ) {
            ThrowScriptError( "a new element needs a name no other element of the canvas has" );
        }

        // The script enum lists the canvas's kinds in its order.
        const auto kind{ static_cast<renderer::CanvasCommandType>( type ) };
        const bool isStick{ kind == renderer::CanvasCommandType::eStick };
        const bool control{ renderer::IsCanvasControl( kind ) || isStick };
        const auto color{ control ? kControlColor : kind == renderer::CanvasCommandType::eQuad ? kPanelColor : kTextColor };

        renderer::CanvasCommand command{};
        command.mName = name;
        command.mType = kind;
        command.mText = text;
        command.mColor = renderer::rhi::Color{ color };
        command.mRounding = control || kind == renderer::CanvasCommandType::eQuad ? kControlRounding : 0.0f;
        command.mThickness = kOutlineThickness;
        command.mEnd = { RequireFinite( size ).x, 0.0f };
        // Panels and labels let clicks through to what is under them.
        command.mInteractable = control;
        command.mTransform.mLayoutMode = renderer::CanvasLayoutMode::eAnchored;
        command.mTransform.mPivot = { 0.0f, 0.0f };
        command.mTransform.mAnchoredPosition = RequireFinite( position );
        command.mTransform.mSizeDelta = glm::max( size, core::float2{ 0.0f } );

        if ( isStick ) {
            command.mGamepadControl = static_cast<core::i32>( renderer::CanvasStickSide::eLeft );
        }

        ( void )canvas.AddElement( eastl::move( command ) );
    }

    // The canvas counts +Y down; scripts get +Y up, as from a gamepad.
    auto Canvas::GetStick( scene::Actor &self, const eastl::string_view element ) -> core::float2 {
        const auto &command{ RequireElement( RequireCanvas( self ), element ) };

        if ( command.mType != renderer::CanvasCommandType::eStick ) {
            ThrowScriptError( "the element is not a stick" );
        }

        return { command.mStick.x, -command.mStick.y };
    }

    auto Canvas::RemoveElement( scene::Actor &self, eastl::string_view element ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        canvas.RemoveElement( RequireElement( canvas, element ).mId );
    }

    auto Canvas::SetParent( scene::Actor &self, eastl::string_view element, eastl::string_view parent ) -> void {
        auto &canvas{ RequireCanvas( self ) };
        const auto id{ RequireElement( canvas, element ).mId };
        const auto parentId{ parent.empty() ? renderer::kInvalidCanvasElement : RequireElement( canvas, parent ).mId };

        if ( !canvas.SetParent( id, parentId ) ) {
            ThrowScriptError( "an element cannot go under itself or one of its children" );
        }
    }

    auto Canvas::SetPosition( scene::Actor &self, eastl::string_view element, const core::float2 &position ) -> void {
        RequireElement( RequireCanvas( self ), element ).mTransform.mAnchoredPosition = RequireFinite( position );
    }

    auto Canvas::SetSize( scene::Actor &self, eastl::string_view element, const core::float2 &size ) -> void {
        RequireElement( RequireCanvas( self ), element ).mTransform.mSizeDelta = glm::max( RequireFinite( size ), core::float2{ 0.0f } );
    }

    auto Canvas::SetColor( scene::Actor &self, eastl::string_view element, const core::float4 &color ) -> void {
        RequireElement( RequireCanvas( self ), element ).mColor = renderer::rhi::Color{ RequireFinite( color ) };
    }

    auto Canvas::SetFontSize( scene::Actor &self, eastl::string_view element, core::f32 size ) -> void {
        RequireElement( RequireCanvas( self ), element ).mFontSize = glm::clamp( RequireFinite( size ), 1.0f, kMaximumFontSize );
    }

    auto Canvas::SetPicture( scene::Actor &self, const eastl::string_view element, const eastl::string_view path ) -> void {
        auto &command{ RequireElement( RequireCanvas( self ), element ) };

        if ( command.mType != renderer::CanvasCommandType::eSprite ) {
            ThrowScriptError( "only an Image element shows a picture" );
        }

        const auto file{ path.empty() ? filesystem::Path{} : ProjectScripts::Resolve( path ) };

        if ( file.IsEmpty() ) {
            command.SetTexture( renderer::rhi::TextureHandle{} );
        }
        else if ( GameSaves::IsPicture( file ) ) {
            command.SetTexture( GameSaves::LoadPicture( file ) );
        }
        else {
            command.SetTexture( asset::AssetRegistryService::Get()->Load<asset::Texture>( asset::TextureLoadDescription{
                .mPath = file,
            } ) );
        }
    }

    // ---------------------------------------------------------------- ParticleSystem

    template<typename Action>
    static auto ForEachEmitter( scene::Actor &self, Action &&action ) -> void {
        for ( auto &instance: Require<particles::ParticleSimulatorComponent>( self, "ParticleSystem" ).GetInstances() ) {
            action( instance );
        }
    }

    auto ParticleSystem::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<particles::ParticleSimulatorComponent>();
    }

    auto ParticleSystem::Play( scene::Actor &self ) -> void {
        ForEachEmitter( self, []( particles::ParticleEmitterInstance &instance ) { instance.Play(); } );
    }

    auto ParticleSystem::Pause( scene::Actor &self ) -> void {
        ForEachEmitter( self, []( particles::ParticleEmitterInstance &instance ) { instance.Pause(); } );
    }

    auto ParticleSystem::Stop( scene::Actor &self, bool clear ) -> void {
        ForEachEmitter( self, [clear]( particles::ParticleEmitterInstance &instance ) { instance.Stop( clear ); } );
    }

    auto ParticleSystem::Restart( scene::Actor &self ) -> void {
        ForEachEmitter( self, []( particles::ParticleEmitterInstance &instance ) { instance.Restart(); } );
    }

    // The effect's user parameter called name; the setters and getters each accept one kind.
    static auto RequireParameter( scene::Actor &self, const eastl::string_view name, const particles::ParticleParameterKind kind, const char *kindName ) -> particles::ParticleSimulatorComponent & {
        auto &simulator{ Require<particles::ParticleSimulatorComponent>( self, "ParticleSystem" ) };
        const auto *parameter{ simulator.GetEffect() ? simulator.GetEffect()->FindParameter( name ) : nullptr };

        if ( parameter == nullptr || parameter->mKind != kind ) {
            ThrowScriptError( std::string{ "the particle effect has no " } + kindName + " parameter named '" + std::string{ name.data(), name.size() } + "'" );
        }

        return simulator;
    }

    auto ParticleSystem::SetFloat( scene::Actor &self, eastl::string_view name, core::f32 value ) -> void {
        ( void )RequireParameter( self, name, particles::ParticleParameterKind::eFloat, "Float" ).SetParameter( name, { RequireFinite( value ), 0.0f, 0.0f, 0.0f } );
    }

    auto ParticleSystem::GetFloat( scene::Actor &self, eastl::string_view name ) -> core::f32 {
        const auto value{ *RequireParameter( self, name, particles::ParticleParameterKind::eFloat, "Float" ).GetParameter( name ) };
        return value.x;
    }

    auto ParticleSystem::SetInt( scene::Actor &self, eastl::string_view name, core::i32 value ) -> void {
        ( void )RequireParameter( self, name, particles::ParticleParameterKind::eInteger, "Integer" ).SetParameter( name, { static_cast<core::f32>( value ), 0.0f, 0.0f, 0.0f } );
    }

    auto ParticleSystem::GetInt( scene::Actor &self, eastl::string_view name ) -> core::i32 {
        const auto value{ *RequireParameter( self, name, particles::ParticleParameterKind::eInteger, "Integer" ).GetParameter( name ) };
        return static_cast<core::i32>( value.x );
    }

    auto ParticleSystem::SetBool( scene::Actor &self, eastl::string_view name, bool value ) -> void {
        ( void )RequireParameter( self, name, particles::ParticleParameterKind::eBool, "Bool" ).SetParameter( name, { value ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f } );
    }

    auto ParticleSystem::GetBool( scene::Actor &self, eastl::string_view name ) -> bool {
        const auto value{ *RequireParameter( self, name, particles::ParticleParameterKind::eBool, "Bool" ).GetParameter( name ) };
        return value.x != 0.0f;
    }

    auto ParticleSystem::SetVector( scene::Actor &self, eastl::string_view name, const core::float3 &value ) -> void {
        ( void )RequireParameter( self, name, particles::ParticleParameterKind::eFloat3, "Vector" ).SetParameter( name, core::float4{ RequireFinite( value ), 0.0f } );
    }

    auto ParticleSystem::GetVector( scene::Actor &self, eastl::string_view name ) -> core::float3 {
        const auto value{ *RequireParameter( self, name, particles::ParticleParameterKind::eFloat3, "Vector" ).GetParameter( name ) };
        return core::float3{ value };
    }

    auto ParticleSystem::SetColor( scene::Actor &self, eastl::string_view name, const core::float4 &value ) -> void {
        ( void )RequireParameter( self, name, particles::ParticleParameterKind::eColor, "Color" ).SetParameter( name, RequireFinite( value ) );
    }

    auto ParticleSystem::GetColor( scene::Actor &self, eastl::string_view name ) -> core::float4 {
        const auto value{ *RequireParameter( self, name, particles::ParticleParameterKind::eColor, "Color" ).GetParameter( name ) };
        return value;
    }

    auto ParticleSystem::HasParameter( scene::Actor &self, eastl::string_view name ) -> bool {
        return Require<particles::ParticleSimulatorComponent>( self, "ParticleSystem" ).GetParameter( name ).has_value();
    }

    auto ParticleSystem::ResetParameter( scene::Actor &self, eastl::string_view name ) -> void {
        Require<particles::ParticleSimulatorComponent>( self, "ParticleSystem" ).ResetParameter( name );
    }

    // ---------------------------------------------------------------- Text

    static auto RequireText( scene::Actor &self ) -> scene::TextComponent & {
        return Require<scene::TextComponent>( self, "Text" );
    }

    auto Text::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::TextComponent>();
    }

    auto Text::GetValue( scene::Actor &self ) -> eastl::string {
        return RequireText( self ).GetContents();
    }

    auto Text::SetValue( scene::Actor &self, eastl::string_view value ) -> void {
        RequireText( self ).SetContents( value );
    }

    auto Text::GetColor( scene::Actor &self ) -> core::float4 {
        return RequireText( self ).GetColor();
    }

    auto Text::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        RequireText( self ).SetColor( value );
    }

    // The setters keep lengths in range.
    template<typename Edit>
    static auto EditTextStyle( scene::Actor &self, Edit &&edit ) -> void {
        auto &component{ RequireText( self ) };
        auto style{ component.GetStyle() };
        edit( style );
        component.SetStyle( style );
    }

    auto Text::GetOutlineWidth( scene::Actor &self ) -> core::f32 {
        return RequireText( self ).GetStyle().mOutlineWidth;
    }

    auto Text::SetOutlineWidth( scene::Actor &self, core::f32 value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mOutlineWidth = RequireFinite( value ); } );
    }

    auto Text::GetOutlineColor( scene::Actor &self ) -> core::float4 {
        return RequireText( self ).GetStyle().mOutlineColor;
    }

    auto Text::SetOutlineColor( scene::Actor &self, const core::float4 &value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mOutlineColor = RequireFinite( value ); } );
    }

    auto Text::GetShadowColor( scene::Actor &self ) -> core::float4 {
        return RequireText( self ).GetStyle().mShadowColor;
    }

    auto Text::SetShadowColor( scene::Actor &self, const core::float4 &value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mShadowColor = RequireFinite( value ); } );
    }

    auto Text::GetShadowOffset( scene::Actor &self ) -> core::float2 {
        return RequireText( self ).GetStyle().mShadowOffset;
    }

    auto Text::SetShadowOffset( scene::Actor &self, const core::float2 &value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mShadowOffset = RequireFinite( value ); } );
    }

    auto Text::GetShadowBlur( scene::Actor &self ) -> core::f32 {
        return RequireText( self ).GetStyle().mShadowBlur;
    }

    auto Text::SetShadowBlur( scene::Actor &self, core::f32 value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mShadowBlur = RequireFinite( value ); } );
    }

    auto Text::GetGlowColor( scene::Actor &self ) -> core::float4 {
        return RequireText( self ).GetStyle().mGlowColor;
    }

    auto Text::SetGlowColor( scene::Actor &self, const core::float4 &value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mGlowColor = RequireFinite( value ); } );
    }

    auto Text::GetGlowRadius( scene::Actor &self ) -> core::f32 {
        return RequireText( self ).GetStyle().mGlowRadius;
    }

    auto Text::SetGlowRadius( scene::Actor &self, core::f32 value ) -> void {
        EditTextStyle( self, [&]( text::TextStyle &style ) { style.mGlowRadius = RequireFinite( value ); } );
    }

    auto Text::GetCastShadows( scene::Actor &self ) -> bool {
        return RequireText( self ).IsCastingShadows();
    }

    auto Text::SetCastShadows( scene::Actor &self, bool value ) -> void {
        RequireText( self ).SetCastShadows( value );
    }

    auto Text::GetDepth( scene::Actor &self ) -> core::f32 {
        return RequireText( self ).GetDepth();
    }

    auto Text::SetDepth( scene::Actor &self, core::f32 value ) -> void {
        RequireText( self ).SetDepth( RequireFinite( value ) );
    }

    auto Text::GetBevel( scene::Actor &self ) -> core::f32 {
        return RequireText( self ).GetBevel();
    }

    auto Text::SetBevel( scene::Actor &self, core::f32 value ) -> void {
        RequireText( self ).SetBevel( RequireFinite( value ) );
    }

    static auto LoadSurface( eastl::string_view path ) -> material::MaterialHandle {
        if ( path.empty() ) {
            return {};
        }

        const auto asset{ asset::AssetRegistryService::Get()->LoadNow<asset::Material>( ProjectScripts::Resolve( path ) ).Get() };
        auto material{ asset ? asset->GetResource() : material::MaterialHandle{} };

        if ( !dynamic_cast<const material::SurfaceMaterial *>( material.GetPtr() ) ) {
            ThrowScriptError( "the file is not a surface material" );
        }

        return material;
    }

    auto Text::SetMaterials( scene::Actor &self, eastl::string_view front, eastl::string_view side ) -> void {
        auto &component{ RequireText( self ) };
        component.SetFrontMaterial( LoadSurface( front ) );
        component.SetSideMaterial( LoadSurface( side ) );
    }

    // ---------------------------------------------------------------- Renderer

    // The name an actor's own copy of a shared material gets, which also marks it as copied.
    static constexpr eastl::string_view kInstanceSuffix{ " ( instance )" };

    static auto RequireSurface( scene::Actor &self ) -> material::SurfaceMaterial & {
        auto &component{ Require<scene::MaterialComponent>( self, "Renderer" ) };
        auto surface{ component.GetMaterial().As<material::SurfaceMaterial>() };

        if ( !surface ) {
            ThrowScriptError( "the actor's material is not a surface material" );
        }

        return *surface;
    }

    // Writes go to the actor's own copy, made once, as Unity's Renderer.material does.
    static auto RequireOwnSurface( scene::Actor &self ) -> material::SurfaceMaterial & {
        auto &surface{ RequireSurface( self ) };

        if ( eastl::string_view{ surface.GetName() }.ends_with( kInstanceSuffix ) ) {
            return surface;
        }

        auto copy{ core::Ref<material::SurfaceMaterial>::New( surface ) };
        copy->SetName( surface.GetName() + eastl::string{ kInstanceSuffix } );
        self.GetComponent<scene::MaterialComponent>().SetMaterial( copy );
        return *copy;
    }

    auto Renderer::Exists( scene::Actor &self ) -> bool {
        return self.HasComponent<scene::MaterialComponent>() && self.GetComponent<scene::MaterialComponent>().HasMaterial();
    }

    auto Renderer::GetColor( scene::Actor &self ) -> core::float4 {
        const auto &parameters{ RequireSurface( self ).GetOpenPbr() };
        return { parameters.mBase.mColor, parameters.mGeometry.mOpacity };
    }

    auto Renderer::SetColor( scene::Actor &self, const core::float4 &value ) -> void {
        auto &surface{ RequireOwnSurface( self ) };
        auto parameters{ surface.GetOpenPbr() };
        parameters.mBase.mColor = core::float3{ value };
        parameters.mGeometry.mOpacity = value.a;
        surface.SetOpenPbr( parameters );
    }

    // Emission is a colour times a luminance in the material; scripts see their product in shader units.
    auto Renderer::GetEmissionColor( scene::Actor &self ) -> core::float4 {
        const auto &surface{ RequireSurface( self ) };
        return { material::GetOpenPbrEmissionRadiance( surface.GetOpenPbr() ), 1.0f };
    }

    auto Renderer::SetEmissionColor( scene::Actor &self, const core::float4 &value ) -> void {
        auto &surface{ RequireOwnSurface( self ) };
        auto parameters{ surface.GetOpenPbr() };
        material::SetOpenPbrEmissionRadiance( parameters, core::float3{ value } );
        surface.SetOpenPbr( parameters );
    }

    auto Renderer::GetMetalness( scene::Actor &self ) -> core::f32 {
        return RequireSurface( self ).GetOpenPbr().mBase.mMetalness;
    }

    auto Renderer::SetMetalness( scene::Actor &self, core::f32 value ) -> void {
        auto &surface{ RequireOwnSurface( self ) };
        auto parameters{ surface.GetOpenPbr() };
        parameters.mBase.mMetalness = glm::clamp( RequireFinite( value ), 0.0f, 1.0f );
        surface.SetOpenPbr( parameters );
    }

    auto Renderer::GetRoughness( scene::Actor &self ) -> core::f32 {
        return RequireSurface( self ).GetOpenPbr().mSpecular.mRoughness;
    }

    auto Renderer::SetRoughness( scene::Actor &self, core::f32 value ) -> void {
        auto &surface{ RequireOwnSurface( self ) };
        auto parameters{ surface.GetOpenPbr() };
        parameters.mSpecular.mRoughness = glm::clamp( RequireFinite( value ), 0.0f, 1.0f );
        surface.SetOpenPbr( parameters );
    }

    auto TakeOwnSurface( scene::Actor &actor ) -> material::SurfaceMaterial & {
        return RequireOwnSurface( actor );
    }

}// namespace mikoto::scripting::api
