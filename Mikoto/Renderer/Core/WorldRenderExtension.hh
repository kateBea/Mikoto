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

#ifndef MIKOTO_RENDERER_CORE_WORLD_RENDER_EXTENSION_HH
#define MIKOTO_RENDERER_CORE_WORLD_RENDER_EXTENSION_HH

#include <Core/Core.hh>

namespace mikoto::renderer {

    /**
     * Render state a feature in another module keeps per world ( particles' GPU simulation ),
     * held by WorldRenderState: made on first use by GetExtension<T>(), which constructs
     * T( WorldRenderState & ), and destroyed with the world's render state. A type names itself
     * with a static kExtensionKey, whose address tells the extensions apart.
     */
    class IWorldRenderExtension {
    public:
        /** The world's origin moved: world-space data it keeps on the GPU is stale. */
        virtual auto Invalidate() -> void {}

        virtual ~IWorldRenderExtension() = default;
    };
}// namespace mikoto::renderer

#endif// MIKOTO_RENDERER_CORE_WORLD_RENDER_EXTENSION_HH
