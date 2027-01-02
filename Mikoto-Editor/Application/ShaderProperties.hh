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


#ifndef MIKOTO_APPLICATION_SHADER_PROPERTIES_HH
#define MIKOTO_APPLICATION_SHADER_PROPERTIES_HH

#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Material/PostProcessMaterial.hh>
#include <Material/ScreenEffect.hh>

#include <Shaders/ShaderReflection.hh>

namespace mikoto::editor {
    struct EditorState;

    /** A shader of the project, dragged from the Content Browser: its path. */
    inline constexpr const char *kShaderDragPayload{ "CONTENT_BROWSER_SHADER" };

    /** What the compiler says about a line of a shader. */
    struct ShaderProblem {
        eastl::string mFile{};
        core::i32 mLine{}; /**< counted from 0 */
        eastl::string mMessage{};
    };

    MKT_NODISCARD auto IsShaderFile( const filesystem::Path &path ) -> bool;

    /** The lines that a compiler error names. */
    MKT_NODISCARD auto FindShaderProblems( eastl::string_view error ) -> eastl::vector<ShaderProblem>;

    /**
     * A row for each parameter: sliders where the shader names a range, a color or an image where it asks for one. What only
     * a script can give, such as a buffer, is named without a control. Values the person never touched stay out of
     * @p settings, so they follow the shader.
     */
    auto DrawShaderParameters( const shaders::ShaderParameterLayout &layout, material::ScreenEffectSettings &settings ) -> bool;

    /**
     * The same for a page that is only about them: each under its name, as wide as there is room, with an arrow back to the
     * shader's own value where it was changed.
     */
    auto DrawShaderParameterPage( const shaders::ShaderParameterLayout &layout, material::ScreenEffectSettings &settings ) -> bool;

    /** What a post-process material is ( built in, or an effect of the project ), where it runs, and the effect itself. */
    auto DrawPostProcessKind( material::PostProcessMaterial &material, EditorState &state ) -> bool;
}// namespace mikoto::editor

#endif// MIKOTO_APPLICATION_SHADER_PROPERTIES_HH
