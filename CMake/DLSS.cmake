# NVIDIA NGX / DLSS SDK, pinned independently of the reference renderer.
# Download only the headers, the static CRT libraries and the x64 runtimes of Ray
# Reconstruction ( nvngx_dlssd ) and DLAA ( nvngx_dlss ).
include("${CMAKE_CURRENT_LIST_DIR}/Download.cmake")

set(MIKOTO_DLSS_SDK_ROOT "" CACHE PATH "Use an existing NVIDIA DLSS SDK instead of downloading it")
if(MIKOTO_ENABLE_DLSS AND WIN32 AND MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "[Aa][Rr][Mm]")
    if(NOT MIKOTO_DLSS_SDK_ROOT)
        set(MIKOTO_DLSS_SDK_ROOT "${CMAKE_BINARY_DIR}/_deps/mikoto_dlss-src")
        function(mikoto_download_dlss_file relative checksum)
            mikoto_download(
                "https://raw.githubusercontent.com/NVIDIA/DLSS/9981c6350dc58c0ce21f024fd65e31e851c31689/${relative}"
                "${MIKOTO_DLSS_SDK_ROOT}/${relative}" ${checksum})
        endfunction()
        mikoto_download_dlss_file("include/nvsdk_ngx.h" "dc38e7467cf415379c9d12ae1b6e4a494c453ed92720fb53e92aecb523e7b848")
        mikoto_download_dlss_file("include/nvsdk_ngx_defs.h" "ea23f33497cd274860d1c25a97644fce807dcb0037c594547203343103fad03e")
        mikoto_download_dlss_file("include/nvsdk_ngx_defs_dlssd.h" "2e97fe1595b1334f71b51724f2cb67496e8c296a7a2eec5606da53055882e716")
        mikoto_download_dlss_file("include/nvsdk_ngx_defs_dlssg.h" "c29765ab9e0125f9d724ae9811cc2abe03738d17486ec8eee80d78a1504549e1")
        mikoto_download_dlss_file("include/nvsdk_ngx_defs_vk.h" "0a24d0861ace7d6b9362a67b7f08bea1b33ea123c5ce730b19133de8a891d031")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers.h" "5bcbadfe7478b802cf6d3aca4dc5ddd7d0889b99726e69c63f9e9bd555f44471")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_cuda.h" "f2851a76107bdf4fbcb7b261f3c35573c312d8ecb4bc18fb02d9e2cec7705042")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_d3d.h" "ec75224f36ed6580baaf250fa83620405ad81a1d98c2c436654a0c9cf6a6b8ba")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssd.h" "a25fdda925b479dfe869593aeba311ef08793da54e0391f2fe2fe756cbef5532")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssd_cuda.h" "7e35cde214d905346a487b9a28c05d35e1c55b480e237fe3de69580a7e332730")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssd_d3d.h" "6df9d02c6f47feee3afc8d12340a9f554a7ddce4ddacb1b6a13a42b26c2c6293")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssd_vk.h" "11df8fbda532a97fe867c8ef2b40058b49b7898183710f3468e55b1eedb8f40b")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssg.h" "6881d21419c40c78ec948b326902ece09fc112b0223144d51c4905f3fced7a1f")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssg_d3d.h" "6335ebcb95de39a361e87fe0257d6ce0723e5d8deaa15db3b35afacf2b3f4220")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_dlssg_vk.h" "b371d90b9f4372b9a415e68a0afbdc2f31b7b552e219a9637d848749bc965316")
        mikoto_download_dlss_file("include/nvsdk_ngx_helpers_vk.h" "c192bff72138f12f770db48e12c1d8f712dfc81ea0e8e055ebb27d8dd1b31623")
        mikoto_download_dlss_file("include/nvsdk_ngx_loader.h" "abdf5f66a692620538357d29fdf78e3e2a677ee8140b7a638962ecb766585e75")
        mikoto_download_dlss_file("include/nvsdk_ngx_params.h" "943bc8cc5cdae03b6303016fbad3183636f2335ae27a2d18776798c3b4efabbc")
        mikoto_download_dlss_file("include/nvsdk_ngx_params_dlssd.h" "d41e3ba8f1d72583b55273092c99bf426dc4a0d46de827229e25d5b1325a370e")
        mikoto_download_dlss_file("include/nvsdk_ngx_params_dlssg.h" "c24fa5aa68ffa2808c828b75cfa32843f1606f80a145f84055ac450d7e6c74ad")
        mikoto_download_dlss_file("include/nvsdk_ngx_standalone_common.h" "38413c3338b0aea0202c07da95d426bfee7080a42913823fa2d9dd585b087b53")
        mikoto_download_dlss_file("include/nvsdk_ngx_standalone_cuda.h" "b23436ed5040051ac8e81554c9af080f2463c941435bbc3b82222e5431a09499")
        mikoto_download_dlss_file("include/nvsdk_ngx_vk.h" "2d364ce7132881eb669e9498fd570d74cba563b1fbebc82c235f8e1ad2dd8b6d")
        mikoto_download_dlss_file("LICENSE.txt" "d4216e39ebef5f9b50a6712ebb37beeb5379862a67733a9999c651f21592aaf0")
        mikoto_download_dlss_file("lib/Windows_x86_64/x64/nvsdk_ngx_s.lib" "7b9a5239c1145af5f645ab472aa066f9ea79db36ac819562312aae69d65f3765")
        mikoto_download_dlss_file("lib/Windows_x86_64/x64/nvsdk_ngx_s_dbg.lib" "d4beb60cfd83468ea1f58ac885c3e826011a1199e358ba159e7fa0604ace290e")
        mikoto_download_dlss_file("lib/Windows_x86_64/rel/nvngx_dlssd.dll" "b49435ae346f227feafe7bbe937d88277ea0ee7323975ec06488f377fdb46cee")
        mikoto_download_dlss_file("lib/Windows_x86_64/rel/nvngx_dlss.dll" "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e")
    endif()
    add_library(mikoto-dlss INTERFACE)
    target_include_directories(mikoto-dlss INTERFACE "${MIKOTO_DLSS_SDK_ROOT}/include")
    target_link_libraries(mikoto-dlss INTERFACE
        optimized "${MIKOTO_DLSS_SDK_ROOT}/lib/Windows_x86_64/x64/nvsdk_ngx_s.lib"
        debug "${MIKOTO_DLSS_SDK_ROOT}/lib/Windows_x86_64/x64/nvsdk_ngx_s_dbg.lib"
        advapi32 user32)
    target_link_libraries(Mikoto PRIVATE mikoto-dlss)
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_DLSS=1)
    set_property(TARGET Mikoto PROPERTY MIKOTO_DLSS_RUNTIME
        "${MIKOTO_DLSS_SDK_ROOT}/lib/Windows_x86_64/rel/nvngx_dlssd.dll"
        "${MIKOTO_DLSS_SDK_ROOT}/lib/Windows_x86_64/rel/nvngx_dlss.dll")
    set_property(TARGET Mikoto PROPERTY MIKOTO_DLSS_LICENSE "${MIKOTO_DLSS_SDK_ROOT}/LICENSE.txt")
else()
    target_compile_definitions(Mikoto PUBLIC MIKOTO_ENABLE_DLSS=0)
endif()
