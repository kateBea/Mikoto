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
#ifndef MIKOTO_MATERIAL_GRAPH_MATERIAL_GRAPH_STATE_HH
#define MIKOTO_MATERIAL_GRAPH_MATERIAL_GRAPH_STATE_HH

#include <EASTL/functional.h>
#include <EASTL/optional.h>
#include <EASTL/string.h>
#include <EASTL/string_view.h>
#include <EASTL/vector.h>

#include <Core/Core.hh>
#include <Core/YamlParser.hh>

#include <Material/MaterialGraphRuntime.hh>
#include <Material/Graph/MaterialCompiler.hh>
#include <Material/Graph/MaterialDocument.hh>

namespace mikoto::material::graph {
    /** A material's graph: the editable document, its parameter values and the last
     * program that compiled. An edit that fails to compile keeps the previous program.
     */
    /** Finds the graph document of the material at a path ( a material instance's parent );
     * nullopt when it cannot be loaded.
     */
    using ParentResolver = eastl::function<eastl::optional<MaterialDocument>( eastl::string_view path )>;

    /**
     * A material's graph and the values of its parameters. An instance takes the graph of its parent and has only
     * values of its own.
     */
    class MaterialGraphState : public core::RevisionTracked {
    public:
        explicit MaterialGraphState( MaterialDomain domain );

        /** Makes this an instance of the material at @p path; parameter values stay.
         * @return False when the parent cannot be loaded or renders as another domain.
         */
        auto SetParent( eastl::string_view path ) -> bool;

        /** Keeps the parent's document as this material's own graph. */
        auto DetachFromParent() -> void;

        auto SetDocument( MaterialDocument document ) -> void;

        /** Compiles and encodes the document; a material function is only checked and an
         * instance first takes its parent's current document.
         * @return False with diagnostics when it does not compile; the previous program stays.
         */
        auto Apply() -> bool;

        /** Overrides a parameter, as a material instance does; re-encodes without recompiling.
         * @return False for an unknown parameter, a value of another type or a failed encode.
         */
        auto SetParameterValue( eastl::string_view name, const Value &value ) -> bool;

        /** Returns a parameter to its default; re-encodes when it had a value. */
        auto ClearParameterValue( eastl::string_view name ) -> bool;

        /** Static switch overrides apply at the next Apply. */
        auto SetStaticSwitch( eastl::string_view name, bool value ) -> void;
        auto ClearStaticSwitch( eastl::string_view name ) -> void;

        /** Reads a saved graph, converting version-1 graphs. A converted graph whose output
         * was a built-in material becomes no graph: the material's own settings, saved next
         * to it, already hold what that node carried. Applies the graph afterwards, so a
         * loaded material has its program without an editor.
         */
        auto Deserialize( const yaml::Node &data ) -> void;

        MKT_NODISCARD auto GetDomain() const -> MaterialDomain { return mDocument.GetDomain(); }
        MKT_NODISCARD auto GetDocument() const -> const MaterialDocument & { return mDocument; }

        /** A material instance takes its document from its parent and keeps only its
         * parameter values and static switches, as UE5 material instances do.
         */
        MKT_NODISCARD auto IsInstance() const -> bool { return !mParent.empty(); }
        MKT_NODISCARD auto GetParent() const -> const eastl::string & { return mParent; }

        /** The document for editing; call Apply afterwards. An instance's edits are
         * replaced by its parent's document at the next Apply.
         */
        MKT_NODISCARD auto EditDocument() -> MaterialDocument & { return mDocument; }

        /** Whether anything is connected to the output: without that the material renders
         * from its own settings and has no program.
         */
        MKT_NODISCARD auto HasGraph() const -> bool;

        /** The program to render with. A graph reading parameter collections re-encodes here
         * when a collection value changed since its last encode.
         */
        MKT_NODISCARD auto GetProgram() const -> const MaterialGraphProgram &;
        MKT_NODISCARD auto GetDiagnostics() const -> const eastl::vector<IRDiagnostic> & { return mDiagnostics; }

        /** The parameters of the last compiled graph, with their defaults. Collection entries
         * are listed too ( IRParameter::mCollection ), but their values come from the collection.
         */
        MKT_NODISCARD auto GetParameters() const -> const eastl::vector<IRParameter> & { return mParameters; }
        MKT_NODISCARD auto GetParameterValue( eastl::string_view name ) const -> eastl::optional<Value>;

        MKT_NODISCARD auto GetStaticSwitch( eastl::string_view name ) const -> eastl::optional<bool>;

        /** Whether there is anything to save: nodes besides the output, a parent, or overrides. */
        MKT_NODISCARD auto IsAuthored() const -> bool;

        /** Null when there is nothing to save ( no graph and no overrides ). */
        MKT_NODISCARD auto Serialize() const -> yaml::Node;

        /** Where material instances find their parents ( set by the asset registry ). */
        static auto SetParentResolver( ParentResolver resolver ) -> void;

        /** Where Function Call nodes find their functions ( set by the asset registry ). */
        static auto SetFunctionResolver( FunctionResolver resolver ) -> void;

        /** The material function at @p path, through the resolver; null when it cannot load. */
        MKT_NODISCARD static auto ResolveFunction( eastl::string_view path ) -> const MaterialDocument *;

    private:
        // [Internal usage]
        auto Encode() -> bool;
        auto ReadOverrides( const yaml::Node &data ) -> void;
        auto WriteOverrides( yaml::Node &data ) const -> void;
        auto EraseParameterValue( eastl::string_view name ) -> bool;

        MKT_NODISCARD auto PullParent() -> bool;
        MKT_NODISCARD auto GetConnectedOutputs() const -> core::u32;
        MKT_NODISCARD auto FindMaterialParameter( eastl::string_view name ) const -> const IRParameter *;

    private:
        // The authored graph.
        MaterialDocument mDocument{};
        eastl::string mParent{};

        // What it compiles to.
        MaterialIR mIR{};
        MaterialGraphProgram mProgram{};
        eastl::vector<IRDiagnostic> mDiagnostics{};

        // Parameters, and the values this material overrides.
        eastl::vector<IRParameter> mParameters{};
        eastl::vector<eastl::pair<eastl::string, Value>> mParameterValues{};
        ankerl::unordered_dense::map<eastl::string, bool> mStaticSwitches{};

        // Collection revision of the last encode, for graphs that read collections.
        bool mUsesCollections{};
        mutable core::u64 mCollectionRevision{};
    };
    /** The diagnostics of the last Apply, one per line, for error reports. */
    MKT_NODISCARD auto FormatDiagnostics( const MaterialGraphState &graph ) -> eastl::string;
}// namespace mikoto::material::graph

#endif// MIKOTO_MATERIAL_GRAPH_MATERIAL_GRAPH_STATE_HH
