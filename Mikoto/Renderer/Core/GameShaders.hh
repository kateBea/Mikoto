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

// The shaders of a game for a system that can't compile any: phones. A game for a computer compiles what it needs when it
// is first started; one for a phone has to bring everything along ( ShaderLibrary::WriteSealed ).

#ifndef MIKOTO_RENDERER_CORE_GAME_SHADERS_HH
#define MIKOTO_RENDERER_CORE_GAME_SHADERS_HH

#include <filesystem>
#include <functional>

#include <EASTL/span.h>
#include <EASTL/string.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/Types.hh>

#include <Filesystem/Path.hh>

#include <Renderer/Rhi/Types.hh>

#include <Shaders/ShaderCompiler.hh>

namespace mikoto::renderer {

    /** A shader of the project that the game has to do without, and what the compiler says about it. */
    struct GameShaderProblem {
        filesystem::Path mFile{};
        eastl::string mMessage{};
    };

    /** How many stages are finished, of how many. Called from several threads, one at a time. */
    using GameShaderProgress = std::function<void( core::u32 done, core::u32 total )>;

    /**
     * Compiles the engine's shaders for a phone's renderer and the project's own, as far as they draw.
     * @param shaders The project's files. Those without anything to draw are read and left out.
     * @param folder  The game's.
     * @return What didn't compile. Throws when that is a shader of the engine.
     */
    auto WriteGameShaders( rhi::GraphicsAPI api, shaders::ShaderCompiler &compiler, eastl::span<const filesystem::Path> shaders,
        const std::filesystem::path &folder, const GameShaderProgress &progress = {} ) -> eastl::vector<GameShaderProblem>;
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_GAME_SHADERS_HH
