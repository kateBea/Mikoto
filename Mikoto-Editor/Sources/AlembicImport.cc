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

#include <algorithm>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include <EASTL/span.h>

#if MIKOTO_EDITOR_ALEMBIC
#include <Alembic/AbcCoreFactory/All.h>
#include <Alembic/AbcGeom/All.h>
#endif

#include <Application/AlembicImport.hh>

#include <Assets/Groom.hh>

#include <Core/Exception.hh>
#include <Core/String.hh>

namespace mikoto::editor {
    using namespace core;

    // Imported strands keep this many points, unless their curves are shorter.
    static constexpr u32 kImportPointsPerStrand{ 16 };

    // One guide per this many strands, at most kImportMaximumGuides.
    static constexpr u32 kImportStrandsPerGuide{ 32 };
    static constexpr u32 kImportMaximumGuides{ 4096 };

    // A groom whose box is larger than this many units is taken to be in centimetres ( Maya's and
    // UE's default ); a head of hair in metres is well under it.
    static constexpr f32 kCentimetreThreshold{ 5.0f };
    static constexpr f32 kCentimetresToMetres{ 0.01f };

    // Up axis: hair hangs from its roots, so the roots' centroid sits above the tips'. When that
    // offset lies mostly along X or Z ( a Z-up export from Unreal, Blender or 3ds Max ), the
    // curves are turned so it points along +Y.
    static constexpr f32 kUpAxisConfidence{ 0.6f };
    static constexpr u32 kAxisY{ 1 };
    static constexpr core::cstr kAxisNames{ "XYZ" };

    // Widths whose median is wider than this ( 2 mm, far thicker than hair or fur ) are an
    // exporter's placeholder, such as Houdini's default width of 1, and are ignored.
    static constexpr f32 kMaximumStrandWidth{ 0.002f };

    // Strands without widths get a typical human hair's radius, 40 micrometres.
    static constexpr f32 kDefaultRadius{ 0.00004f };

    // The curves of an archive, flattened: points in world space, a vertex count per curve, and
    // one diameter per point when the archive has them.
    struct CurveSet {
        std::vector<float3> mPoints{};
        std::vector<u32> mCounts{};
        std::vector<f32> mWidths{};
        u32 mGuidesSkipped{};
    };

    // Rotates v by the shortest rotation taking unit a to unit b ( Rodrigues, with
    // axis = a x b = k sin theta and c = cos theta: R v = v c + axis x v + axis ( axis . v ) / ( 1 + c ) ).
    // Callers never pass opposite directions.
    static auto RotateBetween( const float3 &a, const float3 &b, const float3 &v ) -> float3 {
        const f32 c{ glm::dot( a, b ) };
        const float3 axis{ glm::cross( a, b ) };
        return v * c + glm::cross( axis, v ) + axis * ( glm::dot( axis, v ) / ( 1.0f + c ) );
    }

    // The direction the strands grow up from: roots' centroid minus tips' centroid, snapped to an
    // axis. +Y when the curves already stand up, or when the offset has no clear axis.
    static auto FindUpAxis( const std::vector<float3> &points, const std::vector<u32> &counts ) -> float3 {
        float3 offset{};
        usize first{};

        for ( const auto count: counts ) {
            if ( count >= 2 ) {
                offset += points[first] - points[first + count - 1];
            }

            first += count;
        }

        const auto magnitude{ glm::abs( offset ) };
        const u32 axis{ magnitude.x >= magnitude.y && magnitude.x >= magnitude.z ? 0u : magnitude.y >= magnitude.z ? 1u : 2u };
        const f32 length{ glm::length( offset ) };

        if ( axis == kAxisY || length <= 0.0f || magnitude[axis] < kUpAxisConfidence * length ) {
            return float3{ 0.0f, 1.0f, 0.0f };
        }

        float3 up{};
        up[axis] = offset[axis] > 0.0f ? 1.0f : -1.0f;
        return up;
    }

#if MIKOTO_EDITOR_ALEMBIC
    namespace abc = Alembic::AbcGeom;

    // Whether curve i is marked as a guide ( "groom_guide" != 0 ), for 16- or 32-bit attributes.
    static auto ReadGuideFlags( const abc::ICurvesSchema &schema, usize curves ) -> std::vector<bool> {
        std::vector<bool> flags( curves, false );
        const auto arbitrary{ schema.getArbGeomParams() };

        if ( !arbitrary.valid() ) {
            return flags;
        }

        const auto *header{ arbitrary.getPropertyHeader( "groom_guide" ) };

        if ( !header ) {
            return flags;
        }

        const auto read{ [&]<typename Param>( Param param ) {
            const auto sample{ param.getExpandedValue() };
            const auto values{ sample.getVals() };

            if ( values && values->size() == curves ) {
                for ( usize index{}; index < curves; ++index ) {
                    flags[index] = ( *values )[index] != 0;
                }
            }
        } };

        if ( abc::IInt32GeomParam::matches( *header ) ) {
            read( abc::IInt32GeomParam{ arbitrary, "groom_guide" } );
        }
        else if ( abc::IInt16GeomParam::matches( *header ) ) {
            read( abc::IInt16GeomParam{ arbitrary, "groom_guide" } );
        }

        return flags;
    }

    // A float attribute ( one per point, per curve or for all ), empty when missing.
    static auto ReadFloatAttribute( const abc::ICurvesSchema &schema, const char *name ) -> std::vector<f32> {
        const auto arbitrary{ schema.getArbGeomParams() };
        const auto *header{ arbitrary.valid() ? arbitrary.getPropertyHeader( name ) : nullptr };

        if ( !header || !abc::IFloatGeomParam::matches( *header ) ) {
            return {};
        }

        const auto values{ abc::IFloatGeomParam{ arbitrary, name }.getExpandedValue().getVals() };
        return values ? std::vector<f32>{ values->get(), values->get() + values->size() } : std::vector<f32>{};
    }

    static auto ReadCurves( const abc::ICurves &object, const Imath::M44d &world, CurveSet &set ) -> void {
        const auto &schema{ object.getSchema() };
        abc::ICurvesSchema::Sample sample{};
        schema.get( sample );

        const auto positions{ sample.getPositions() };
        const auto counts{ sample.getCurvesNumVertices() };

        if ( !positions || !counts ) {
            return;
        }

        // Widths may be one per point, one per curve or one for all. Unreal's groom convention
        // ( "groom_width" ) wins over the schema's widths, which some exporters fill with a default.
        std::vector<f32> widths{ ReadFloatAttribute( schema, "groom_width" ) };
        const auto widthParam{ schema.getWidthsParam() };

        if ( widths.empty() && widthParam.valid() ) {
            const auto values{ widthParam.getExpandedValue().getVals() };

            if ( values ) {
                widths.assign( values->get(), values->get() + values->size() );
            }
        }

        const auto guides{ ReadGuideFlags( schema, counts->size() ) };
        usize first{};

        for ( usize curve{}; curve < counts->size(); ++curve ) {
            const auto count{ static_cast<usize>( ( *counts )[curve] ) };

            if ( guides[curve] ) {
                ++set.mGuidesSkipped;
                first += count;
                continue;
            }

            for ( usize point{}; point < count; ++point ) {
                const auto &local{ ( *positions )[first + point] };
                Imath::V3d transformed{};
                world.multVecMatrix( Imath::V3d{ local.x, local.y, local.z }, transformed );
                set.mPoints.emplace_back( static_cast<f32>( transformed.x ), static_cast<f32>( transformed.y ), static_cast<f32>( transformed.z ) );

                const usize width{ widths.size() == positions->size() ? first + point : widths.size() == counts->size() ? curve : 0 };
                set.mWidths.push_back( widths.empty() ? 0.0f : widths[std::min( width, widths.size() - 1 )] );
            }

            set.mCounts.push_back( static_cast<u32>( count ) );
            first += count;
        }
    }

    // Walks the hierarchy at the first sample, composing transforms ( Imath multiplies row vectors:
    // a child's world matrix is its local matrix times its parent's ).
    static auto Visit( const abc::IObject &object, const Imath::M44d &parent, CurveSet &set ) -> void {
        for ( usize index{}; index < object.getNumChildren(); ++index ) {
            const auto child{ object.getChild( index ) };
            Imath::M44d world{ parent };

            if ( abc::IXform::matches( child.getMetaData() ) ) {
                const abc::IXform xform{ child, abc::kWrapExisting };
                abc::XformSample sample{};
                xform.getSchema().get( sample );
                world = sample.getMatrix() * parent;
            }

            if ( abc::ICurves::matches( child.getMetaData() ) ) {
                ReadCurves( abc::ICurves{ child, abc::kWrapExisting }, world, set );
            }

            Visit( child, world, set );
        }
    }

    static auto ReadArchive( const filesystem::Path &path ) -> CurveSet {
        Alembic::AbcCoreFactory::IFactory factory{};
        factory.setPolicy( Alembic::Abc::ErrorHandler::kThrowPolicy );
        Alembic::AbcCoreFactory::IFactory::CoreType core{};
        const auto archive{ factory.getArchive( path.GetPathTyped<std::filesystem::path>().string(), core ) };

        if ( !archive.valid() ) {
            MKT_THROW_RUNTIME_ERROR( "Not an Alembic archive." );
        }

        CurveSet set{};
        Visit( archive.getTop(), Imath::M44d{}, set );
        return set;
    }

    auto IsAlembicSupported() -> bool {
        return true;
    }
#else
    static auto ReadArchive( const filesystem::Path & ) -> CurveSet {
        MKT_THROW_RUNTIME_ERROR( "This editor was built without Alembic ( vcpkg port 'alembic' )." );
    }

    auto IsAlembicSupported() -> bool {
        return false;
    }
#endif

    auto ImportAlembicGroom( const filesystem::Path &path, const filesystem::Path &projectAssets ) -> AlembicImportResult {
        const auto set{ ReadArchive( path ) };

        if ( set.mCounts.empty() ) {
            MKT_THROW_RUNTIME_ERROR( "The archive holds no curves." );
        }

        AlembicImportResult result{};

        // Units: centimetres when the curves span more than a few units.
        float3 low{ std::numeric_limits<f32>::max() };
        float3 high{ std::numeric_limits<f32>::lowest() };

        for ( const auto &point: set.mPoints ) {
            low = glm::min( low, point );
            high = glm::max( high, point );
        }

        const f32 extent{ glm::length( high - low ) };
        const f32 scale{ extent > kCentimetreThreshold ? kCentimetresToMetres : 1.0f };

        if ( scale != 1.0f ) {
            result.mMessages.push_back( string::Format( "Curves span {:.1f} units: read as centimetres.", extent ) );
        }

        // Turn Z-up ( or X-up ) curves to Mikoto's Y-up.
        const float3 kUp{ 0.0f, 1.0f, 0.0f };
        const float3 up{ FindUpAxis( set.mPoints, set.mCounts ) };
        const bool turned{ up != kUp };

        if ( turned ) {
            const u32 axis{ up.x != 0.0f ? 0u : 2u };
            result.mMessages.push_back( string::Format( "Strands grow along {}{}: turned so they grow along +Y.", up[axis] > 0.0f ? "+" : "-", kAxisNames[axis] ) );
        }

        // Widths that cannot be hair are dropped for the default radius.
        std::vector<f32> sorted{};

        for ( const auto width: set.mWidths ) {
            if ( width > 0.0f ) {
                sorted.push_back( width * scale );
            }
        }

        bool useWidths{ !sorted.empty() };

        if ( useWidths ) {
            const auto middle{ sorted.begin() + static_cast<std::ptrdiff_t>( sorted.size() / 2 ) };
            std::nth_element( sorted.begin(), middle, sorted.end() );
            useWidths = *middle <= kMaximumStrandWidth;

            if ( !useWidths ) {
                result.mMessages.push_back( string::Format( "Widths have a median of {:.1f} mm, too thick for hair: using a {:.0f} um radius instead.",
                    *middle * 1000.0f, kDefaultRadius * 1.0e6f ) );
            }
        }

        // Strands keep up to kImportPointsPerStrand points, fewer if every curve is shorter.
        const u32 longest{ *std::max_element( set.mCounts.begin(), set.mCounts.end() ) };

        asset::Groom groom{};
        groom.mPointsPerStrand = glm::clamp( glm::min( longest, kImportPointsPerStrand ), asset::kGroomMinimumPoints, asset::kGroomMaximumPoints );

        std::vector<float3> curve{};
        std::vector<f32> radii{};
        usize first{};

        for ( const auto count: set.mCounts ) {
            curve.clear();
            radii.clear();

            for ( usize point{}; point < count; ++point ) {
                const float3 position{ set.mPoints[first + point] * scale };
                curve.push_back( turned ? RotateBetween( up, kUp, position ) : position );
                const f32 width{ set.mWidths[first + point] };
                radii.push_back( useWidths && width > 0.0f ? 0.5f * width * scale : kDefaultRadius );
            }

            first += count;

            if ( count >= 2 && groom.GetStrandCount() < asset::kGroomMaximumStrands ) {
                asset::AppendStrand( groom, { curve.data(), curve.size() }, { radii.data(), radii.size() }, float2{ 0.0f }, asset::GroomGroup::eHair );
            }
        }

        if ( groom.GetStrandCount() == 0 ) {
            MKT_THROW_RUNTIME_ERROR( "No curve has two points." );
        }

        groom.AssignGuidesByRoot( glm::clamp( groom.GetStrandCount() / kImportStrandsPerGuide, 1u, kImportMaximumGuides ) );
        groom.ComputeBounds();

        if ( set.mGuidesSkipped > 0 ) {
            result.mMessages.push_back( string::Format( "{} guide curves left out; guides are picked from the roots.", set.mGuidesSkipped ) );
        }

        const auto source{ path.GetPathTyped<std::filesystem::path>() };
        const auto directory{ projectAssets.IsEmpty() ? source.parent_path() : projectAssets.GetPathTyped<std::filesystem::path>() / kGroomFilesFolder };
        std::filesystem::create_directories( directory );

        const filesystem::Path output{ directory / ( source.stem().string() + ".mkgroom" ) };
        asset::WriteGroom( groom, output );

        result.mGroom = output;
        result.mStrands = groom.GetStrandCount();
        return result;
    }

}// namespace mikoto::editor
