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

#ifndef MIKOTO_RENDERER_RHI_OPENGL_OPENGL_ES_FUNCTIONS_HH
#define MIKOTO_RENDERER_RHI_OPENGL_OPENGL_ES_FUNCTIONS_HH

#include <Core/Core.hh>

#include <Platform/Window.hh>

namespace mikoto::renderer::opengl {

    /** Whether the current context is one of OpenGL ES, whatever was asked for. */
    MKT_NODISCARD auto IsEsContext() -> bool;

    /**
     * Makes the OpenGL 4.6 functions that this backend calls work on OpenGL ES 3.2: what changes an object by its name binds it
     * first there, and what ES doesn't have is done another way or left out. The rest of the backend calls the same functions
     * on both.
     *
     * Two things can't be hidden here, so the shaders do them ( Shader ): pictures whose first row is at the top, and depth
     * from 0 to 1.
     *
     * @throws When the context has less than OpenGL ES 3.2.
     */
    auto LoadEsFunctions( const platform::IOpenGLWindowContext &context ) -> void;
}// namespace mikoto::renderer::opengl

#endif// MIKOTO_RENDERER_RHI_OPENGL_OPENGL_ES_FUNCTIONS_HH
