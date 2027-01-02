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

#include <string>

#include <glm/glm.hpp>

#include <Application/ProjectView.hh>

#include <Material/PostProcessSettings.hh>

#include <Project/Project.hh>

#include <Scene/SceneCamera.hh>

namespace mikoto::editor {

    // =================================================
    // The camera

    // Its exposure, lens effects and background aren't here: they follow the scene's main camera.
    auto WriteEditorCamera( const scene::SceneCamera &camera ) -> yaml::Node {
        yaml::Node node;
        node["NavigationMode"] = camera.GetNavigationMode() == scene::CameraNavigationMode::eOrbit ? "Orbit" : "Fly";
        node["OrbitDistance"] = camera.GetOrbitDistance();

        for ( int axis{}; axis < 3; ++axis ) {
            node["Position"].push_back( camera.GetPosition()[axis] );
            node["Direction"].push_back( camera.GetTargetForward()[axis] );
        }

        node["Position"].SetStyle( yaml::NodeStyle::eFlow );
        node["Direction"].SetStyle( yaml::NodeStyle::eFlow );
        node["Projection"] = camera.IsOrthographic() ? "Orthographic" : "Perspective";
        node["FieldOfView"] = camera.GetFOV();
        node["OrthographicHeight"] = camera.GetOrthographicHeight();
        node["NearPlane"] = camera.GetNearPlane();
        node["FarPlane"] = camera.GetFarPlane();
        node["MovementSpeed"] = camera.GetMovementSpeed();
        node["RotationSpeed"] = camera.GetRotationSpeed();
        node["SmoothTime"] = camera.GetSmoothTime();
        node["AllowPitch"] = camera.WantsXAxisRotation();
        node["AllowYaw"] = camera.WantsYAxisRotation();
        node["FilmGrain"] = material::SerializeFilmGrain( camera.GetFilmGrainSettings() );
        return node;
    }

    auto ReadEditorCamera( const yaml::Node &node, scene::SceneCamera &camera ) -> void {
        camera.ResetSettings();
        camera.ResetView();
        camera.SetFilmGrainSettings( {} );
        // Older projects have no camera mapping. The viewport and input window stay live.
        if ( !node || !node.IsMap() ) {
            return;
        }

        const auto scalar{ [&]( core::cstr key, core::f32 fallback, core::f32 minimum, core::f32 maximum ) {
            const auto value{ node[key].as<core::f32>( fallback ) };
            return glm::clamp( value, minimum, maximum );
        } };
        const auto vector{ [&]( core::cstr key, const core::float3 &fallback ) -> core::float3 {
            const auto value{ node[key] };

            if ( !value || !value.IsSequence() || value.size() != 3 ) {
                return fallback;
            }

            core::float3 result{};

            for ( int axis{}; axis < 3; ++axis ) {
                result[axis] = value[axis].as<core::f32>( fallback[axis] );
            }

            return result;
        } };
        camera.SetFilmGrainSettings( material::DeserializeFilmGrain( node["FilmGrain"] ) );
        camera.SetNavigationMode( node["NavigationMode"].as<std::string>( "Fly" ) == "Orbit" ? scene::CameraNavigationMode::eOrbit : scene::CameraNavigationMode::eFly );
        camera.SetProjectionType( node["Projection"].as<std::string>( "Perspective" ) == "Orthographic" ? scene::ProjectionType::eOrthographic : scene::ProjectionType::ePerspective );
        camera.SetFieldOfView( scalar( "FieldOfView", camera.GetFOV(), 1.0f, 170.0f ) );
        camera.SetOrthographicHeight( scalar( "OrthographicHeight", camera.GetOrthographicHeight(), 0.01f, 1000000.0f ) );
        const auto nearPlane{ scalar( "NearPlane", camera.GetNearPlane(), 0.001f, 100000.0f ) };
        camera.SetClipPlanes( nearPlane, scalar( "FarPlane", camera.GetFarPlane(), nearPlane + 0.01f, 1000000.0f ) );
        camera.SetMovementSpeed( scalar( "MovementSpeed", camera.GetMovementSpeed(), 0.01f, 5000.0f ) );
        camera.SetRotationSpeed( scalar( "RotationSpeed", camera.GetRotationSpeed(), 0.1f, 500.0f ) );
        camera.SetSmoothTime( scalar( "SmoothTime", camera.GetSmoothTime(), 0.0f, 2.0f ) );
        camera.WantRotation( node["AllowPitch"].as<bool>( camera.WantsXAxisRotation() ), node["AllowYaw"].as<bool>( camera.WantsYAxisRotation() ) );
        const auto position{ glm::clamp( vector( "Position", camera.GetPosition() ), core::float3{ -1000000.0f }, core::float3{ 1000000.0f } ) };
        auto direction{ vector( "Direction", camera.GetTargetForward() ) };
        const float lengthSquared{ glm::dot( direction, direction ) };

        if ( lengthSquared < 0.000001f ) {
            direction = camera.GetTargetForward();
        }

        camera.SetViewPose( position, direction );
        camera.SetOrbitDistance( scalar( "OrbitDistance", camera.GetOrbitDistance(), 0.01f, 1000000.0f ) );
    }

    // =================================================
    // The Scene view

    auto SceneViewStyle::Sanitize() -> void {
        mGrid.Sanitize();
        mSelection.mColor = glm::clamp( mSelection.mColor, core::float4{ 0.0f }, core::float4{ 1.0f } );
        mSelection.mWidth = glm::clamp( mSelection.mWidth, graphics::kMinOutlineWidth, graphics::kMaxOutlineWidth );
        mSelection.mFade = glm::clamp( mSelection.mFade, 0.0f, 1.0f );
    }

    auto WriteSceneViewStyle( const SceneViewStyle &style ) -> yaml::Node {
        yaml::Node node;

        auto grid{ node["Grid"] };
        grid["CellSize"] = style.mGrid.mCellSize;
        grid["Opacity"] = style.mGrid.mOpacity;
        grid["LineWidth"] = style.mGrid.mLineWidth;
        grid["AxisWidth"] = style.mGrid.mAxisWidth;
        grid["ShowXAxis"] = style.mGrid.mShowXAxis;
        grid["ShowYAxis"] = style.mGrid.mShowYAxis;
        grid["ShowZAxis"] = style.mGrid.mShowZAxis;

        auto outline{ node["SelectionOutline"] };
        outline["Width"] = style.mSelection.mWidth;
        outline["Fade"] = style.mSelection.mFade;

        for ( int channel{}; channel < 4; ++channel ) {
            outline["Color"].push_back( style.mSelection.mColor[channel] );
        }

        outline["Color"].SetStyle( yaml::NodeStyle::eFlow );
        return node;
    }

    auto ReadSceneViewStyle( const yaml::Node &node ) -> SceneViewStyle {
        SceneViewStyle style{};

        if ( !node || !node.IsMap() ) {
            return style;
        }

        if ( const auto grid{ node["Grid"] }; grid && grid.IsMap() ) {
            auto &look{ style.mGrid };
            look.mCellSize = grid["CellSize"].as<core::f32>( look.mCellSize );
            look.mOpacity = grid["Opacity"].as<core::f32>( look.mOpacity );
            look.mLineWidth = grid["LineWidth"].as<core::f32>( look.mLineWidth );
            look.mAxisWidth = grid["AxisWidth"].as<core::f32>( look.mAxisWidth );
            look.mShowXAxis = grid["ShowXAxis"].as<bool>( look.mShowXAxis );
            look.mShowYAxis = grid["ShowYAxis"].as<bool>( look.mShowYAxis );
            look.mShowZAxis = grid["ShowZAxis"].as<bool>( look.mShowZAxis );
        }

        if ( const auto outline{ node["SelectionOutline"] }; outline && outline.IsMap() ) {
            auto &selection{ style.mSelection };
            selection.mWidth = outline["Width"].as<core::f32>( selection.mWidth );
            selection.mFade = outline["Fade"].as<core::f32>( selection.mFade );

            if ( const auto color{ outline["Color"] }; color && color.IsSequence() && color.size() == 4 ) {
                for ( int channel{}; channel < 4; ++channel ) {
                    selection.mColor[channel] = color[channel].as<core::f32>( selection.mColor[channel] );
                }
            }
        }

        style.Sanitize();
        return style;
    }

    // =================================================
    // In a project

    MKT_NODISCARD static auto ReadSection( const project::Project &project, const core::cstr name ) -> yaml::Node {
        const auto text{ project.GetSection( name ) };
        return core::YamlParser::Parse( std::string{ text.data(), text.size() } );
    }

    auto RestoreProjectView( const project::Project &project, scene::SceneCamera &camera, SceneViewStyle &style ) -> void {
        ReadEditorCamera( ReadSection( project, kEditorCameraSection ), camera );
        style = ReadSceneViewStyle( ReadSection( project, kSceneViewSection ) );
    }

    auto StoreProjectView( project::Project &project, const scene::SceneCamera &camera, const SceneViewStyle &style ) -> void {
        project.SetSection( kEditorCameraSection, core::YamlParser::Write( WriteEditorCamera( camera ) ).c_str() );
        project.SetSection( kSceneViewSection, core::YamlParser::Write( WriteSceneViewStyle( style ) ).c_str() );
    }

    auto DescribeProjectView( const scene::SceneCamera &camera, const SceneViewStyle &style ) -> eastl::string {
        yaml::Node node;
        node[kEditorCameraSection] = WriteEditorCamera( camera );
        node[kSceneViewSection] = WriteSceneViewStyle( style );
        return core::YamlParser::Write( node ).c_str();
    }
}// namespace mikoto::editor
