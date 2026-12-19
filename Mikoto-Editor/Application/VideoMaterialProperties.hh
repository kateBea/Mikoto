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

#ifndef MIKOTO_EDITOR_APPLICATION_VIDEO_MATERIAL_PROPERTIES_HH
#define MIKOTO_EDITOR_APPLICATION_VIDEO_MATERIAL_PROPERTIES_HH

#include <Material/VideoMaterial.hh>

namespace mikoto::editor {

    /**
     * @brief Draws a video material's settings in four groups ( output, mapping, off state,
     * display ), each listing its sliders first and its colours last. Settings the material's
     * graph sets show disabled, with a note saying so. Used by the Inspector and the Material Editor.
     * @param material The material to edit in place; every screen sharing it changes.
     * @return True when a setting changed, so the caller saves the material.
     */
    auto DrawVideoMaterialProperties( material::VideoMaterial &material ) -> bool;

    /** Whether the material file at @p path is a video material ( for drops from the Content Browser ). */
    MKT_NODISCARD auto IsVideoMaterialFile( const filesystem::Path &path ) -> bool;

    /** Writes @p material back to its file ( GetSourcePath ); logs and returns false on failure. */
    auto SaveVideoMaterial( const material::VideoMaterial &material ) -> bool;

    /** Asks for a new file ( .mktmtl ) and saves @p material there, named after the file.
     * @return The file, or empty when cancelled or the save failed.
     */
    auto SaveVideoMaterialAs( material::VideoMaterial &material ) -> filesystem::Path;

}// namespace mikoto::editor

#endif// MIKOTO_EDITOR_APPLICATION_VIDEO_MATERIAL_PROPERTIES_HH
