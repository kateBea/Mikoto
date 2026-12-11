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

#include <Core/Profiler.hh>

#include <Renderer/Rhi/Shader.hh>

namespace mikoto::renderer::rhi {

    auto ShaderModuleCreateDescription::SetSourceName( eastl::string_view name ) -> ShaderModuleCreateDescription & {
        mSourceName = name;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetLanguage( ShaderLanguage language ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mLanguage = language;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetContents( filesystem::FileHandle file ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        return SetContents( file->GetContentsBytes(), file->GetSize() );
    }

    auto ShaderModuleCreateDescription::SetContents( const void *contents, core::usize contentsByteSize ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mShaderContents = contents;
        mShaderContentsSize = contentsByteSize;

        return *this;
    }

    auto ShaderModuleCreateDescription::SetStage( ShaderType stage ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mType = stage;
        return *this;
    }

    auto ShaderModuleCreateDescription::SetEntryPoint( eastl::string_view name ) -> ShaderModuleCreateDescription & {
        MKT_BEGIN_PROFILER();
        mEntryPoint = name;
        return *this;
    }
}