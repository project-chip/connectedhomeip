#
#    Copyright (c) 2026 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
#

"""Structural checks for the device-requirement marker base classes.

These verify the marker hierarchy itself (empty, mutually exclusive, orthogonal to
the wildcard subscription) and that the tests reclassified in this first PR declare
the expected marker. The lists below are the explicit scope of that reclassification;
the assertions inspect actual class inheritance (via device_requirement), not file
paths, so they stay meaningful if a class is moved or renamed.
"""

import ast
import importlib.util
import sys
import unittest
from pathlib import Path

from matter.testing.basic_composition import BasicCompositionTests
from matter.testing.matter_testing import (CertificationUnitTestNoDevice, MatterBaseTest, MatterTestCommissionedDevice,
                                           MatterTestCommissioner, MatterTestUncommissionedDevice, device_requirement)

_MARKERS = (
    MatterTestCommissionedDevice,
    MatterTestUncommissionedDevice,
    MatterTestCommissioner,
    CertificationUnitTestNoDevice,
)

# src/python_testing (parent of test_testing/). Both are placed on sys.path so the
# reclassified modules and their sibling helpers import cleanly when loaded by file.
_PY_TESTING = Path(__file__).resolve().parent.parent

# Reclassified-in-this-PR scope: expected marker -> module files (relative to _PY_TESTING).
_EXPECTED_BY_MARKER: dict[type, list[str]] = {
    CertificationUnitTestNoDevice: [
        "test_testing/TestChoiceConformanceSupport.py",
        "test_testing/TestConformanceSupport.py",
        "test_testing/TestSpecParsingDataType.py",
        "test_testing/TestSpecParsingNamespace.py",
        "test_testing/TestSpecParsingSupport.py",
        "test_testing/TestIdChecks.py",
        "test_testing/TestDefaultWarnings.py",
        "test_testing/TestPics.py",
        "test_testing/TestMatterTestingSupport.py",
        "test_testing/TestMatterDeviceGraph.py",
        "test_testing/TestDecorators.py",
        # Controller-lifecycle unit test: creates and shuts down fabric admins locally and
        # never performs DUT I/O. test_metadata.yaml and CI both run it with no app.
        "test_testing/TestCreateNewController.py",
        "test_testing/TestAttributeSubscriptionLiveness.py",
    ],
    MatterTestCommissionedDevice: [
        "test_testing/TestBatchInvoke.py",
        "test_testing/TestBdxTransfer.py",
        "test_testing/TestCheckCommandFlags.py",
        "test_testing/TestGroupTableReports.py",
        "test_testing/TestInvokeReturnCodes.py",
        "test_testing/TestUnitTestingErrorPath.py",
        "test_testing/TestWriteReadOnlyAttributes.py",
        "test_testing/TestTimeSyncTrustedTimeSource.py",
        "test_testing/test_manufacturer_specific_cluster.py",
        "test_testing/test_ota_version.py",
        "test_testing/TestCommissioningTimeSync.py",
        "test_testing/TestCleanupFramework.py",
        # Representatives of the support-module bases: mixed bases carry the marker on the
        # concrete class (CADMIN/ICDB_1_x), uniform bases carry it on the base and the tests
        # single-inherit (SMOKECO/BINFO). All must resolve to Commissioned.
        "TC_CADMIN_1_10.py",
        "TC_ICDB_1_1.py",
        "TC_SMOKECO_2_1.py",
        "TC_BINFO_2_1.py",
        # Representatives of the tests whose DUT is commissioned by the runner before the
        # test body: a plain single-base test, one combining a marker-free mixin base, and
        # one that opens a commissioning window for a *second* fabric mid-test.
        "TC_EPALM_2_1.py",
        # Temporary removal of AVANLY_2_1 as this is not part of Matter 1.7
        # "TC_AVANALY_2_1.py",
        "TC_PWRTL_2_2.py",
        # Representatives of two shapes that would otherwise read as exceptions: a test that
        # inherits its marker from a uniform support-module base (HSTATBase), and one that opens
        # a commissioning window and a PASE session against its *already-commissioned* DUT to
        # check access control -- incidental PASE does not make a test MatterTestCommissioner.
        "TC_HSTAT_2_1.py",
        "TC_NETIM_1_4.py",
    ],
    MatterTestCommissioner: [
        "test_testing/TestCommissioningStatusDetectionIntegration.py",
        "test_testing/TestFactoryResetRequests.py",
        "TC_CGEN_2_5.py",
        "TC_CGEN_2_6.py",
        "TC_CGEN_2_7.py",
        "TC_CGEN_2_8.py",
        "TC_CGEN_2_9.py",
        "TC_CGEN_2_10.py",
        "TC_CGEN_2_11.py",
        "TC_CNET_4_23.py",
        "TC_DA_1_9.py",
        "TC_DD_3_23.py",
        "TC_DD_3_24.py",
        "TC_SC_7_1.py",
        "TC_SC_TC_2_1.py",
        "TC_SC_TC_2_2.py",
        "TC_SC_TC_3_1.py",
        "TC_SC_TC_4_1.py",
        # commission the primary DUT themselves (ICDB via commission_device; JF via joint-fabric
        # pairing; SC_3_5 is a DUT-as-commissioner test). ICDB/JFADMIN_2_2 also exercise the mixed
        # support bases (ICDBaseTest/CADMINBaseTest) that must stay marker-free.
        "TC_ICDB_2_1_2_2.py",
        "TC_ICDB_2_3.py",
        "TC_ICDB_2_4.py", "TC_ICDB_2_5.py",
        "TC_JFADMIN_1_1.py",
        "TC_JFADMIN_1_2.py",
        "TC_JFADMIN_1_4.py",
        "TC_JFADMIN_2_1.py",
        "TC_JFADMIN_2_2.py",
        "TC_JFDS_2_1.py",
        "TC_JFDS_2_2.py",
        "TC_JFDS_2_3.py",
        "TC_JFDS_2_4.py",
        "TC_SC_3_5.py",
        # Also a DUT-as-commissioner test, but carrying its marker on the shared
        # NetworkIdentityTHServerTest base rather than on the test class.
        "TC_NETIM_1_5.py",
    ],
    MatterTestUncommissionedDevice: [
        "TC_DD_1_16_17.py",
        "TC_DD_1_5.py",
        # DUT-role DNS-SD tests: the DUT stays off-fabric and neither side commissions anything,
        # so they are Uncommissioned rather than Commissioner even though a commissioner role is
        # in play (in 4.6 the DUT advertises the service, in 4.7 the DUT scans for it).
        "TC_SC_4_6.py",
        "TC_SC_4_7.py",
    ],
}


def _load_module(rel_path: str):
    """Import a test module by file path, returning the loaded module object.

    Raises ImportError if the spec can't be created or the module fails to execute; the
    caller uses that to fall back to a source (AST) check. On failure the partially
    initialized module is removed from sys.modules so it can't leak into later imports.
    """
    abs_path = _PY_TESTING / rel_path
    name = abs_path.stem
    spec = importlib.util.spec_from_file_location(name, abs_path)
    if spec is None or spec.loader is None:
        raise ImportError(f"Cannot create import spec for {abs_path}")
    module = importlib.util.module_from_spec(spec)
    # Register before exec so intra-module dataclass/self references resolve.
    sys.modules[name] = module
    try:
        spec.loader.exec_module(module)
    except BaseException:
        sys.modules.pop(name, None)
        raise
    return module


def _concrete_test_classes(module):
    """Return MatterBaseTest subclasses defined in `module` (excludes the markers themselves)."""
    classes = []
    for obj in vars(module).values():
        if (isinstance(obj, type) and issubclass(obj, MatterBaseTest)
                and obj.__module__ == module.__name__ and obj not in _MARKERS):
            classes.append(obj)
    return classes


_MARKER_NAMES = {m.__name__ for m in _MARKERS}

# Optional third-party dependencies that some reclassified modules import at load time
# (absent in minimal local environments, present in CI). When one of these is missing we
# verify the marker from source instead of importing; ANY other import failure is a real
# problem (missing required dep, bad import, typo) and must fail the test.
_OPTIONAL_IMPORT_DEPS = frozenset({"ndef", "graphviz"})


def _marker_bases_from_source(rel_path: str) -> dict[str, set[str]]:
    """Fallback used when a module can't be imported (e.g. an optional dependency such as
    ndeflib is unavailable). Parses the source and returns, per class that declares a
    marker base, the set of marker names in its base list. Detects both "which marker"
    and "more than one marker" without executing the module.
    """
    def _base_name(base) -> str | None:
        # Handle both `class X(Marker)` (ast.Name) and `class X(module.Marker)` (ast.Attribute).
        if isinstance(base, ast.Name):
            return base.id
        if isinstance(base, ast.Attribute):
            return base.attr
        return None

    tree = ast.parse((_PY_TESTING / rel_path).read_text())
    result: dict[str, set[str]] = {}
    for node in tree.body:
        if isinstance(node, ast.ClassDef):
            base_names = {name for name in (_base_name(b) for b in node.bases) if name}
            markers = base_names & _MARKER_NAMES
            if markers:
                result[node.name] = markers
    return result


class TestDeviceRequirementMarkers(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        for path in (_PY_TESTING, _PY_TESTING / "test_testing"):
            p = str(path)
            if p not in sys.path:
                sys.path.insert(0, p)

    def test_device_state_markers_do_not_touch_subscription(self):
        """The three device-STATE markers stay orthogonal to the wildcard subscription: they set
        neither requires_dut nor disable_wildcard_subscription."""
        for marker in (MatterTestCommissionedDevice, MatterTestUncommissionedDevice, MatterTestCommissioner):
            self.assertNotIn("requires_dut", marker.__dict__, f"{marker.__name__} must not set requires_dut")
            self.assertNotIn("disable_wildcard_subscription", marker.__dict__,
                             f"{marker.__name__} must not set disable_wildcard_subscription")

    def test_no_device_marker_disables_subscription(self):
        """CertificationUnitTestNoDevice is the sanctioned exception: it sets requires_dut = False
        on the base (a no-device test can never use the subscription) so no-device tests inherit
        it without each having to set it. It sets nothing else subscription-related."""
        self.assertIn("requires_dut", CertificationUnitTestNoDevice.__dict__,
                      "CertificationUnitTestNoDevice must set requires_dut on the base")
        self.assertFalse(CertificationUnitTestNoDevice.requires_dut,
                         "CertificationUnitTestNoDevice.requires_dut must be False")
        self.assertNotIn("disable_wildcard_subscription", CertificationUnitTestNoDevice.__dict__)

    def test_base_is_requirement_neutral(self):
        """MatterBaseTest itself declares no device requirement, and BasicCompositionTests is a
        distinct dual-state base rather than one of the markers."""
        self.assertIsNone(device_requirement(MatterBaseTest))
        self.assertNotIn(BasicCompositionTests, _MARKERS)
        self.assertIsNone(device_requirement(BasicCompositionTests),
                          "BasicCompositionTests must not carry a device-requirement marker")

    def test_conflicting_markers_are_rejected(self):
        """A class cannot declare two device requirements at once."""
        class _Conflicting(MatterTestCommissioner, MatterTestCommissionedDevice):
            pass
        with self.assertRaises(ValueError):
            device_requirement(_Conflicting)

    def test_reclassified_tests_declare_expected_marker(self):
        """Every module reclassified in this PR exposes a concrete test class carrying exactly
        the expected marker (and only one).

        Importing each module here intentionally doubles as a load smoke-test: a broken import
        in a reclassified module (typo, bad base change, missing required dep) is re-raised and
        fails this test rather than being masked.

        Modules import cleanly -> checked at runtime via device_requirement(). Modules whose
        optional dependencies are absent in this environment fall back to a source (AST) check
        of the declared base; such modules are reported, never silently skipped.
        """
        source_fallback = []
        for expected_marker, paths in _EXPECTED_BY_MARKER.items():
            for rel_path in paths:
                with self.subTest(module=rel_path):
                    try:
                        module = _load_module(rel_path)
                    except ImportError as e:
                        # Only fall back for a known-optional missing dependency; re-raise any
                        # other import failure so it fails the test rather than being masked.
                        if e.name not in _OPTIONAL_IMPORT_DEPS:
                            raise
                        source_fallback.append(f"{rel_path} ({e.name})")
                        declared = _marker_bases_from_source(rel_path)
                        self.assertTrue(declared, f"{rel_path}: no class declares a device-requirement marker")
                        for cls_name, markers in declared.items():
                            self.assertEqual(
                                markers, {expected_marker.__name__},
                                f"{rel_path}:{cls_name} should declare exactly {expected_marker.__name__}, got {markers}")
                        continue

                    concrete = _concrete_test_classes(module)
                    self.assertTrue(concrete, f"{rel_path}: no concrete MatterBaseTest subclass found")
                    for cls in concrete:
                        # device_requirement raises if two markers are present, covering exclusivity.
                        self.assertIs(
                            device_requirement(cls), expected_marker,
                            f"{rel_path}:{cls.__name__} should declare {expected_marker.__name__}")

        if source_fallback:
            print(f"\n[TestDeviceRequirementMarkers] source-only (import deps unavailable): {source_fallback}",
                  file=sys.stderr)

    def test_no_concrete_test_reaches_matterbasetest_unmarked(self):
        """Coverage guard: every concrete test must declare its device requirement through a
        marker (or an intermediate base such as BasicCompositionTests), never bare MatterBaseTest.

        AST-scans the test modules (no imports needed, so it is independent of optional
        dependencies) and resolves inheritance transitively through the in-tree helper bases
        in support_modules/ and TC_*TestBase.py: a test whose only route to MatterBaseTest is
        an unmarked helper base is just as unclassified as one naming MatterBaseTest directly,
        so both are flagged. Only top-level classes that define a test method
        (test_/steps_/desc_) are candidates -- mixin/base helpers may still derive from
        MatterBaseTest directly (that is how a base shared by tests with *differing* device
        requirements stays neutral), as may fixture classes nested inside a test method.
        """
        def base_names(class_def):
            return {base.id if isinstance(base, ast.Name) else base.attr
                    for base in class_def.bases if isinstance(base, (ast.Name, ast.Attribute))}

        def defines_test(class_def):
            return any(isinstance(body_node, (ast.FunctionDef, ast.AsyncFunctionDef))
                       and body_node.name.startswith(("test_", "steps_", "desc_")) for body_node in class_def.body)

        # Names that settle the classification without resolving further: a marker, or the
        # BasicCompositionTests dual-state base that stands in for one.
        classified = _MARKER_NAMES | {"BasicCompositionTests"}

        # Index every top-level class by name so an indirect base can be followed: the tests
        # live alongside helper bases in support_modules/ and TC_*TestBase.py, which in turn
        # derive from the framework bases under matter_testing_infrastructure. Same-named
        # classes in different modules are merged, which can only under-report.
        bases_by_class: dict[str, set[str]] = {}
        candidates: list[tuple[str, str]] = []  # (module:class, class name)
        test_modules = sorted(_PY_TESTING.glob("*.py")) + sorted((_PY_TESTING / "test_testing").glob("*.py"))
        helper_modules = (sorted((_PY_TESTING / "support_modules").glob("*.py"))
                          + sorted((_PY_TESTING / "matter_testing_infrastructure/matter/testing").glob("*.py")))
        for path in test_modules + helper_modules:
            for node in ast.parse(path.read_text()).body:
                if not isinstance(node, ast.ClassDef):
                    continue
                bases_by_class.setdefault(node.name, set()).update(base_names(node))
                if defines_test(node) and path in test_modules:
                    candidates.append((f"{path.name}:{node.name}", node.name))

        def routes(name: str, seen: set[str]) -> set[str]:
            """Which of {'classified', 'bare'} the ancestry of `name` reaches."""
            if name in classified:
                return {"classified"}
            if name == "MatterBaseTest":
                return {"bare"}
            if name in seen:
                return set()
            seen.add(name)
            return set().union(*(routes(base, seen) for base in bases_by_class.get(name, ())), set())

        # Only a test with no classified route at all is unclassified; reaching MatterBaseTest
        # through a second, deliberately marker-free helper base is expected and fine.
        offenders = [label for label, name in candidates
                     if routes(name, set()) == {"bare"}]
        self.assertEqual(offenders, [],
                         "concrete tests must derive from a device-requirement marker, not bare "
                         f"MatterBaseTest: {offenders}")


if __name__ == "__main__":
    unittest.main()
