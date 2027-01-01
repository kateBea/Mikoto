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

#ifndef MIKOTO_GRAPHICS_WATER_WORLD_HH
#define MIKOTO_GRAPHICS_WATER_WORLD_HH

#include <bit>

#include <entt/entt.hpp>

#include <EASTL/array.h>
#include <EASTL/fixed_vector.h>
#include <EASTL/hash_map.h>
#include <EASTL/shared_ptr.h>
#include <EASTL/vector.h>

#include <Core/Blackboard.hh>
#include <Core/Core.hh>
#include <Core/Types.hh>

#include <FrameGraph/FGResources.hh>

#include <Scene/Component.hh>
#include <Scene/Components/EnvironmentComponents.hh>
#include <Scene/WaterSurface.hh>

// =================================================
// Ocean FFT simulation, owned by the world and run once a frame in its render graph
// ( WorldRenderGraph ), whatever the number of views.
//
// Each FFT water entity contributes one patch per cascade. A frame whose patches ( entity,
// settings, band, ocean time ) match the last completed ones records nothing:
//   1. upload:    initial spectra h0 for patches whose settings or band changed; two of them
//                 while the water changes from one sea state to another;
//   2. history:   the previous displacement, for the gradients' time derivative;
//   3. spectrum:  h0 evolved to the patch's time ( Tessendorf, "Simulating Ocean Water" );
//   4. rows, columns: the inverse FFT, one row or column per group;
//   5. gradients, the foam folding crests leave behind, and their mip chain, filtered
//                 displacement included;
//   6. snapshot:  one filtered displacement level per patch is read back for buoyancy
//                 ( scene::WaterSurfaceSnapshots ).
//
// Views import the displacement and gradients; their surface records name the first patch of
// each water entity ( GetFirstPatch ).
//
// References: Tessendorf ( https://people.computing.clemson.edu/~jtessen/reports/papers_files/coursenotes2004.pdf );
// Wicked Engine wiOcean ( https://github.com/turanszkij/WickedEngine/blob/master/WickedEngine/wiOcean.cpp ).
// =================================================

namespace mikoto::scene {
    class World;
}// namespace mikoto::scene

namespace mikoto::graphics {

    class FGResourcePreparationContext;
    class FrameGraph;
    class TransferContext;

    // =================================================
    // The spectrum of waves
    // =================================================

    inline constexpr core::u32 kWaterSpectrumResolution{ 256 };
    inline constexpr core::f32 kWaterCascadeLengthRatio{ 16.0f };
    inline constexpr core::f32 kWaterCascadeMaximumCycles{ 64.0f };

    /** A range of wave lengths that one patch simulates. */
    struct WaterSpectrumBand {
        core::f32 mPatchLength{};
        core::f32 mMinimumWaveNumber{};
        core::f32 mMaximumWaveNumber{};

        auto operator==( const WaterSpectrumBand & ) const -> bool = default;
    };

    /** Disjoint radial frequency bands; patch length is the medium-scale domain in metres. */
    MKT_NODISCARD auto GetWaterSpectrumBand( const scene::WaterSimulationComponent::FftSettings &settings,
        core::u32 cascade ) -> WaterSpectrumBand;

    /** Deterministic h0 in natural FFT order. Only settings edits regenerate this CPU data. */
    auto GenerateWaterSpectrum( const scene::WaterSimulationComponent::FftSettings &settings,
        const WaterSpectrumBand &band, eastl::vector<core::float2> &spectrum ) -> void;

    // =================================================
    // The water of a world
    // =================================================

    // Keep in sync with base/WaterFFT_Helpers.slang.
    inline constexpr core::u32 kWaterFftResolution{ kWaterSpectrumResolution };
    inline constexpr core::u32 kWaterFftTileSize{ 8 };
    inline constexpr core::u32 kWaterFftSampleCount{ kWaterFftResolution * kWaterFftResolution };
    inline constexpr core::u32 kWaterFftGradientComponents{ 3 };
    inline constexpr core::u32 kWaterFftGradientMipCount{ std::bit_width( kWaterFftResolution ) };
    /** The settings a patch comes from, and those it changes to. */
    inline constexpr core::u32 kWaterFftSpectraPerPatch{ 2 };
    /** Every level of a patch's mip chain, 1x1 included: sum( 4^-i N^2 ). */
    inline constexpr core::u32 kWaterFftGradientSampleCount{ ( kWaterFftSampleCount * 4 - 1 ) / 3 };
    /** Spectrum frequencies are snapped to this period, so times wrap without a seam. */
    inline constexpr core::f64 kWaterFftLoopSeconds{ 600.0 };

    /**
     * The level read back for buoyancy: 64 x 64 samples per patch, 64 KiB, fine enough for
     * bodies a metre across on the default cascades.
     */
    inline constexpr core::u32 kWaterFftSnapshotLevel{ 2 };
    inline constexpr core::u32 kWaterFftSnapshotResolution{ kWaterFftResolution >> kWaterFftSnapshotLevel };
    /** Patches read back at most: four FFT waters of four cascades ( 1 MiB ). */
    inline constexpr core::u32 kWaterFftSnapshotMaxPatches{ 16 };

    /** A simulated size of waves of one water. */
    struct WaterFftPatch {
        entt::entity mEntity{ entt::null };
        scene::WaterSimulationComponent::FftSettings mSettings{}; /**< As seen now. */
        WaterSpectrumBand mBand{};
        core::f64 mTime{};

        /** The waves are mBlend of the way between these two; the same without a change under way. */
        scene::WaterSimulationComponent::FftSettings mFrom{};
        scene::WaterSimulationComponent::FftSettings mTo{};
        core::f32 mBlend{};

        auto operator==( const WaterFftPatch & ) const -> bool = default;
    };

    /** The simulation's textures. */
    enum class WaterFftStorage : core::u8 {
        eInitialSpectrum, /**< h0, two per patch ( float2 per sample ). */
        eSpectrum,       /**< h evolved to the patch's time. */
        eRows,           /**< After the row transform. */
        eDisplacement,   /**< Displacement mip chain per patch ( float4 per sample ). */
        ePrevious,       /**< Last frame's displacement. */
        eGradients,      /**< Gradient mip chain, three float4 per sample. */
        eCount
    };

    inline constexpr core::usize kWaterFftStorageCount{ static_cast<core::usize>( WaterFftStorage::eCount ) };

    /** A world's sea on the GPU Device, simulated once a frame before any view draws it. */
    class WaterWorld final : public core::INonCopyable, public core::INonMoveable {
    public:
        /** What the frame graph calls its passes. */
        static constexpr core::cstr kPassGroup{ "Water" };

        static constexpr core::u32 kInvalidPatch{ ~0u };

        explicit WaterWorld( const scene::World *world );

        /** World graph work ( "Water" ). */
        auto RegisterWorldGraph( FrameGraph &graph ) -> void;
        auto Prepare( FGResourcePreparationContext &context, core::Blackboard &blackboard ) -> void;

        /** Uploads every spectrum again and starts without history ( world reset ). */
        auto Invalidate() -> void;

        /** For views. */
        MKT_NODISCARD auto GetStorage( WaterFftStorage storage ) const -> const eastl::shared_ptr<FGSharedBufferStorage> &;

        /** The first of the entity's consecutive cascade patches this frame, or kInvalidPatch. */
        MKT_NODISCARD auto GetFirstPatch( entt::entity entity ) const -> core::u32;

        /** The FFT settings to simulate: the authored ones, with wind from the world when asked. */
        MKT_NODISCARD auto ResolveFftSettings( entt::entity entity, const scene::WaterSimulationComponent::FftSettings &settings ) const
            -> scene::WaterSimulationComponent::FftSettings;

        /** Whether the world has FFT water ( views register the work only then ). */
        MKT_NODISCARD static auto HasFftWater( const scene::World &world ) -> bool;

    private:
        // [Internal types]

        // What the readback of one frame holds: patch ranges per entity, matched by sequence.
        struct SnapshotLayout {
            /** Where a water's patches are in the data read back for buoyancy. */
            struct Entity {
                entt::entity mEntity{ entt::null };
                core::u32 mFirstPatch{};
                core::f64 mTime{};
                eastl::fixed_vector<core::f32, scene::WaterFftSnapshot::kMaxCascades, false> mInverseLengths{};
            };

            core::u32 mSequence{};
            core::u32 mPatchCount{};
            eastl::vector<Entity> mEntities{};
        };

        // What an uploaded spectrum was made from.
        struct Spectrum {
            entt::entity mEntity{ entt::null };
            scene::WaterSimulationComponent::FftSettings mSettings{};
            WaterSpectrumBand mBand{};

            auto operator==( const Spectrum & ) const -> bool = default;
        };

        // Which of a patch's two spectra its waves come from and go to.
        struct SpectrumPair {
            core::u32 mFrom{};
            core::u32 mTo{};
        };

        // Readbacks complete a few frames late; a layout is kept for this many frames.
        static constexpr core::u32 kSnapshotLayoutCount{ 8 };

    private:
        // [Internal usage]
        auto ResetStorages() -> void;
        auto CollectPatches() -> void;
        auto RecordSnapshotLayout() -> void;
        auto UploadSpectra( TransferContext &context, FGBufferHandle target ) -> void;
        auto PublishSnapshot( const core::float4 *data, core::usize count ) -> void;

        MKT_NODISCARD auto GetSnapshotPatchCount() const -> core::u32;

        MKT_NODISCARD auto GetInverseDelta( core::usize index ) const -> core::f32;

    private:
        const scene::World *mScene{};

        eastl::array<eastl::shared_ptr<FGSharedBufferStorage>, kWaterFftStorageCount> mStorages{};

        eastl::vector<WaterFftPatch> mPatches{};
        eastl::hash_map<entt::entity, core::u32> mFirstPatches{};

        // The last patches the GPU evaluated, and the spectra uploaded for each patch slot
        // ( kWaterFftSpectraPerPatch apiece ).
        eastl::vector<WaterFftPatch> mCompletedPatches{};
        eastl::vector<Spectrum> mUploadedSpectra{};
        eastl::vector<SpectrumPair> mSpectrumPairs{};
        bool mHasCompleted{};

        // This frame: evaluate the FFT, and whether last frame's displacement is its history.
        bool mSimulate{};
        bool mHistoryValid{};

        eastl::array<SnapshotLayout, kSnapshotLayoutCount> mSnapshotLayouts{};
        core::u32 mSnapshotSequence{};
        core::u32 mPublishedSequence{};
    };

}// namespace mikoto::graphics

#endif// MIKOTO_GRAPHICS_WATER_WORLD_HH
