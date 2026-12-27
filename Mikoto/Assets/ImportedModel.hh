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


#ifndef MIKOTO_ASSETS_IMPORTED_MODEL_HH
#define MIKOTO_ASSETS_IMPORTED_MODEL_HH

#include <EASTL/unique_ptr.h>

#include <Assets/AssetModel.hh>
#include <Assets/MeshGeometry.hh>

namespace mikoto::asset {

    /** A model file that has been opened. */
    struct ImportedModel {
        ModelDataDescription mData{};

        /** Where the nodes' vertices are read from; none when they are in the nodes already. */
        eastl::unique_ptr<IMeshGeometrySource> mGeometry{};
    };
}// namespace mikoto::asset

#endif// MIKOTO_ASSETS_IMPORTED_MODEL_HH
