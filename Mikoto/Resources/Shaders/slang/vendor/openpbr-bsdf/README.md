# Adobe openpbr-bsdf

Adobe's OpenPBR 1.1.1 BSDF, Apache-2.0 ( see LICENSE ), from
https://github.com/adobe/openpbr-bsdf at commit 38f6f0dbb012a09e7778ff133bdafbb38aac127c.

The path tracer's oracle variant ( pbrt/OpenPbrOracle.slang, MKT_OPENPBR_ORACLE ) shades with it to
check Mikoto's own OpenPBR BSDF. It runs in texture mode ( OPENPBR_USE_TEXTURE_LUTS 1 ) on the tables
OpenPbrTablesModule already uploads, which are these same tables converted to floats
( Resources/OpenPBR/OpenPbrTables.bin ); the array-mode data headers ( impl/data/*_data.h ) are
therefore left out. Everything else is unmodified.
