#    Copyright 2026 ケイト
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# DirectX's shader compiler. The engine is linked to dxcompiler.dll, so Windows doesn't start an application without it,
# and only developers have it somewhere on their path. dxil.dll signs what it compiles.
#
# NRD's build uses the same release under the same name: whoever declares it first decides, so this goes before NRD.
if(WIN32)
    include(FetchContent)
    FetchContent_Declare(shadermake_dxc
        URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.9.2609/dxc_2026_09_29.zip
        URL_HASH SHA256=ad31b1fc8443175d204f77a611fdb3ef2ec42759bdc2f1167368de24a4a7e7f1
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(shadermake_dxc)

    if(CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]64")
        set(architecture arm64)
    else()
        set(architecture x64)
    endif()

    set_property(TARGET Mikoto PROPERTY MIKOTO_DXC_RUNTIME
        "${shadermake_dxc_SOURCE_DIR}/bin/${architecture}/dxcompiler.dll"
        "${shadermake_dxc_SOURCE_DIR}/bin/${architecture}/dxil.dll")
    set_property(TARGET Mikoto PROPERTY MIKOTO_DXC_LICENSES
        "${shadermake_dxc_SOURCE_DIR}/LICENCE-MIT.txt"
        "${shadermake_dxc_SOURCE_DIR}/LICENSE-LLVM.txt"
        "${shadermake_dxc_SOURCE_DIR}/LICENSE-MS.txt")
endif()
