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

# NVIDIA Nsight Aftermath: crash dumps with the faulting shader and its line.
if(MIKOTO_AFTERMATH_SDK_ROOT AND WIN32 AND MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]")
    if(NOT EXISTS "${MIKOTO_AFTERMATH_SDK_ROOT}/include/GFSDK_Aftermath_GpuCrashDump.h")
        message(FATAL_ERROR "MIKOTO_AFTERMATH_SDK_ROOT has no include/GFSDK_Aftermath_GpuCrashDump.h: ${MIKOTO_AFTERMATH_SDK_ROOT}")
    endif()

    add_library(mikoto-aftermath INTERFACE)
    target_include_directories(mikoto-aftermath INTERFACE "${MIKOTO_AFTERMATH_SDK_ROOT}/include")
    target_link_libraries(mikoto-aftermath INTERFACE "${MIKOTO_AFTERMATH_SDK_ROOT}/lib/x64/GFSDK_Aftermath_Lib.x64.lib")

    target_link_libraries(Mikoto PRIVATE mikoto-aftermath)
    target_compile_definitions(Mikoto PRIVATE MIKOTO_AFTERMATH=1)
    set_property(TARGET Mikoto PROPERTY MIKOTO_AFTERMATH_RUNTIME
        "${MIKOTO_AFTERMATH_SDK_ROOT}/lib/x64/GFSDK_Aftermath_Lib.x64.dll")
else()
    target_compile_definitions(Mikoto PRIVATE MIKOTO_AFTERMATH=0)
endif()
