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

#include <Renderer/Rhi/Denoiser.hh>

namespace mikoto::renderer::rhi {
    DenoiserBase::DenoiserBase( const DenoiserDescription &description )
        : mDescription{ description } {
    }

    auto DenoiserBase::GetDescription() const -> const DenoiserDescription & {
        return mDescription;
    }

    auto DenoiserBase::GetError() const -> const eastl::string & {
        return mError;
    }

    auto DenoiserBase::IsReady() const -> bool {
        return mReady;
    }

    auto DenoiserBase::Initialize() -> void {
        mError = "The selected denoiser is not implemented by this graphics backend.";
    }

    auto DenoiserBase::Destroy() -> void {
        mReady = false;
    }
}
