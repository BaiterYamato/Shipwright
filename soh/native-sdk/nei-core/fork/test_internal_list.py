"""SDK v1 (N2): gen_internal_list.py liga os pins da cópia do fork (configure) aos da árvore do SDK (build).

Árvores falsas em pasta temporária; o normalizador é o do SDK (NEI_SDK_ROOT/tools/linkspan_source_pin.py), o mesmo que
o build usa. Rodar: NEI_SDK_ROOT=<raiz do host do SDK> python -B -m unittest test_internal_list
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "gen_internal_list.py")
sys.path.insert(0, HERE)
import gen_internal_list  # noqa: E402

PLAYER = "soh/src/overlays/actors/ovl_player_actor/z_player.c"
OTHER = "soh/src/code/z_other.c"


def fixed_source():
    """Um fonte com os 7 desvios fixos, cada um com corpo próprio."""
    return "".join("void %s(void) {\n    int x = %d;\n}\n\n" % (n, i) for i, n in enumerate(gen_internal_list.FIXED))


class InternalListTests(unittest.TestCase):
    def setUp(self):
        sdk = os.environ.get("NEI_SDK_ROOT")
        pin_module = os.path.join(sdk or "", "tools", "linkspan_source_pin.py")
        if not sdk or not os.path.isfile(pin_module):
            self.fail("NEI_SDK_ROOT sem tools/linkspan_source_pin.py: %r" % sdk)
        self.tmp = tempfile.mkdtemp(prefix="nei-n2-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.fork_tree = self.tree("fork-host", pin_module)
        self.sdk_tree = self.tree("sdk-host", pin_module)
        self.nei_fork = os.path.join(self.tmp, "nei-fork")
        os.makedirs(os.path.join(self.nei_fork, "extracted"))
        with open(os.path.join(self.nei_fork, "overlay-report.txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("%s\n  sobrepostas: Other_Update\n" % OTHER)
        with open(os.path.join(self.nei_fork, "extracted", "z_other.c"), "w", encoding="utf-8", newline="\n") as f:
            f.write('const NeiOverlayEntry nei_overlay_z_other[] = {\n    { "Other_Update", 0 },\n};\n')
        self.names = os.path.join(self.tmp, "names.txt")
        with open(self.names, "w", encoding="utf-8", newline="\n") as f:
            f.write("Other_Update\nPlayer_Update\nSomeData\n")
        self.snapshot = os.path.join(self.tmp, "fork-pins.json")
        self.depends = os.path.join(self.tmp, "fork-pins-files.txt")
        self.out_pins = os.path.join(self.tmp, "provider", "patch-pins.json")
        self.out_list = os.path.join(self.tmp, "nei-internal-catalog.txt")

    def tree(self, name, pin_module):
        root = os.path.join(self.tmp, name)
        os.makedirs(os.path.join(root, "tools"))
        shutil.copyfile(pin_module, os.path.join(root, "tools", "linkspan_source_pin.py"))
        self.write(root, PLAYER, fixed_source())
        self.write(root, OTHER, "/* outro */\nvoid Other_Update(int a) {\n    a += 1;\n}\n")
        self.write(root, "soh/soh/native/OotNativePublicSymbols.c", '{ "SomeData", 0 },\n')
        return root

    @staticmethod
    def write(root, rel, text):
        path = os.path.join(root, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    def run_script(self, *args):
        return subprocess.run([sys.executable, "-B", SCRIPT, "--nei-fork", self.nei_fork, *args],
                              capture_output=True, text=True, encoding="utf-8")

    def configure(self):
        r = self.run_script("--sdk-root", self.sdk_tree, "--pin-root", self.fork_tree,
                            "--out-snapshot", self.snapshot, "--out-depends", self.depends)
        self.assertEqual(r.returncode, 0, r.stderr)

    def build(self):
        return self.run_script("--sdk-root", self.sdk_tree, "--names", self.names, "--out-list", self.out_list,
                               "--out-pins", self.out_pins, "--expect", self.snapshot)

    def test_same_trees_build_and_pins_match_snapshot(self):
        self.configure()
        r = self.build()
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.snapshot, encoding="utf-8") as a, open(self.out_pins, encoding="utf-8") as b:
            pins = b.read()
            self.assertEqual(a.read(), pins)
        self.assertEqual(len(json.loads(pins)), 1 + len(gen_internal_list.FIXED))
        with open(self.depends, encoding="utf-8") as f:
            self.assertEqual(f.read().split(), sorted([OTHER, PLAYER]))

    def test_sdk_tree_changed_after_configure_fails_build_and_drops_pins(self):
        self.configure()
        self.assertEqual(self.build().returncode, 0)
        self.write(self.sdk_tree, OTHER, "/* outro */\nvoid Other_Update(int a) {\n    a += 2;\n}\n")
        r = self.build()
        self.assertEqual(r.returncode, 1)
        self.assertIn("Other_Update", r.stderr)
        self.assertFalse(os.path.exists(self.out_pins), "patch-pins.json velho ficou no provider")

    def test_fixed_detour_changed_fails_build(self):
        self.configure()
        self.write(self.sdk_tree, PLAYER, fixed_source().replace("int x = 0;", "int x = 99;"))
        r = self.build()
        self.assertEqual(r.returncode, 1)
        self.assertIn(gen_internal_list.FIXED[0], r.stderr)

    def test_comment_and_whitespace_only_change_keeps_build(self):
        self.configure()
        self.write(self.sdk_tree, OTHER, "// outro comentário\nvoid Other_Update(int a)\n{\n  a += 1;   \n}\n")
        self.assertEqual(self.build().returncode, 0)

    def test_reconfigure_after_change_in_same_tree_builds_again(self):
        self.sdk_tree = self.fork_tree  # uma árvore só: o caso normal
        self.configure()
        self.write(self.fork_tree, OTHER, "void Other_Update(int a) {\n    a += 3;\n}\n")
        self.assertEqual(self.build().returncode, 1)
        self.configure()
        self.assertEqual(self.build().returncode, 0)

    def test_build_without_snapshot_file_fails(self):
        r = self.build()
        self.assertEqual(r.returncode, 1)
        self.assertIn("fork-pins.json", r.stderr)


if __name__ == "__main__":
    unittest.main()
