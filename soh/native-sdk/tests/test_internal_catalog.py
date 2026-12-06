"""SDK v1 (D13): normalizador do pin (tools/linkspan_source_pin.py) e catálogo interno (tools/gen-internal-catalog.py)."""
import importlib.util
import os
import sys
import tempfile
import unittest

TOOLS = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, os.path.join(TOOLS, file))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


sp = load("linkspan_source_pin", "linkspan_source_pin.py")
sys.modules["linkspan_source_pin"] = sp  # o gerador usa a mesma instância (e o mesmo cache)
cat = load("gen_internal_catalog", "gen-internal-catalog.py")

BASE = """#include "z64.h"
// comentário
static s32 sValue = 1;

void Target_Update(Actor* this, PlayState* play) {
    if (this->params == 1) { /* bloco */
        sValue++;
    }
    Other_Call("}", '{');
}

s32 Other(void) {
    return 2;
}
"""


class Tree:
    def __init__(self, text, rel="soh/src/code/z_target.c"):
        self.dir = tempfile.TemporaryDirectory()
        self.rel = rel
        self.write(text)

    def write(self, text):
        path = os.path.join(self.dir.name, self.rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        sp._index.cache_clear()

    def pin(self, name="Target_Update"):
        return sp.pin(self.dir.name, self.rel, name)


class Base(unittest.TestCase):
    def make(self, text):
        tree = Tree(text)
        self.addCleanup(tree.dir.cleanup)
        return tree


class PinTests(Base):
    def test_comment_and_whitespace_do_not_change_the_pin(self):
        tree = self.make(BASE)
        before = tree.pin()
        tree.write(BASE.replace("        sValue++;", "\t\tsValue++; // mais um\n\n").replace("void Target", "/* x */ void Target"))
        self.assertEqual(before, tree.pin())

    def test_body_change_changes_the_pin(self):
        tree = self.make(BASE)
        before = tree.pin()
        tree.write(BASE.replace("sValue++;", "sValue += 2;"))
        self.assertNotEqual(before, tree.pin())

    def test_signature_change_changes_the_pin(self):
        tree = self.make(BASE)
        before = tree.pin()
        tree.write(BASE.replace("void Target_Update(", "static void Target_Update("))
        self.assertNotEqual(before, tree.pin())

    def test_other_function_does_not_change_the_pin(self):
        tree = self.make(BASE)
        before = tree.pin()
        tree.write(BASE.replace("return 2;", "return 3;"))
        self.assertEqual(before, tree.pin())
        self.assertNotEqual(before, tree.pin("Other"))

    def test_extern_c_and_namespace_are_transparent(self):
        text = 'extern "C" {\nint Hidden(int a) {\n    return a;\n}\n}\nnamespace X {\nvoid Inner() { }\n}\n'
        defs = sp.all_definitions(sp.strip_comments(text))
        self.assertIn("Hidden", defs)
        self.assertIn("Inner", defs)

    def test_prototype_and_call_are_not_definitions(self):
        text = "void Target_Update(Actor* this, PlayState* play);\nstatic s32 x = Target_Update2(1);\n" + BASE
        defs = sp.all_definitions(sp.strip_comments(text))
        self.assertEqual(1, len(defs["Target_Update"]))
        self.assertTrue(defs["Target_Update"][0].strip().startswith("void Target_Update("))

    def test_missing_function_is_an_error(self):
        tree = self.make(BASE)
        with self.assertRaises(ValueError):
            tree.pin("Nope")

    def test_qualified_name_uses_the_function_name(self):
        tree = self.make(BASE)
        self.assertEqual(tree.pin(), tree.pin("z_target.c!Target_Update"))


class CatalogTests(Base):
    def setUp(self):
        self.tree = self.make(BASE)
        self.list = os.path.join(self.tree.dir.name, "tools", "list.txt")
        os.makedirs(os.path.dirname(self.list))
        self.write_list(["access nei-core", "name [data]z_a.c!sZ", "name B_Func", "patch Target_Update " + self.tree.rel])

    def write_list(self, lines, path=None):
        with open(path or self.list, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")

    def test_render_is_sorted_with_pins_only_on_patch(self):
        access, rows = cat.build(self.tree.dir.name, self.list)
        self.assertEqual("nei-core", access)
        self.assertEqual(["B_Func", "Target_Update", "[data]z_a.c!sZ"], [n for n, _ in rows])
        self.assertEqual([None, self.tree.pin(), None], [p for _, p in rows])
        text = cat.render(access, rows, "tools/list.txt")
        self.assertIn('{ "Target_Update", "%s" },' % self.tree.pin(), text)
        self.assertIn('{ "B_Func", 0 },', text)
        self.assertIn("LinkSpan_InternalSymbolCount = 3;", text)

    def test_out_c_rewrites_only_on_change(self):
        out = os.path.join(self.tree.dir.name, "out", "cat.c")
        self.assertEqual(0, cat.main(["--root", self.tree.dir.name, "--list", self.list, "--out-c", out]))
        first = os.stat(out).st_mtime_ns
        os.utime(out, ns=(first - 10**9, first - 10**9))
        self.assertEqual(0, cat.main(["--root", self.tree.dir.name, "--list", self.list, "--out-c", out]))
        self.assertEqual(first - 10**9, os.stat(out).st_mtime_ns)
        self.tree.write(BASE.replace("sValue++;", "sValue--;"))
        self.assertEqual(0, cat.main(["--root", self.tree.dir.name, "--list", self.list, "--out-c", out]))
        with open(out, encoding="utf-8") as f:
            self.assertIn(self.tree.pin(), f.read())

    def test_missing_patch_function_fails_the_build(self):
        self.write_list(["access nei-core", "patch Gone " + self.tree.rel])
        self.assertEqual(1, cat.main(["--root", self.tree.dir.name, "--list", self.list]))

    def test_invalid_list_lines(self):
        self.write_list(["name A"])
        with self.assertRaises(ValueError):
            sp.read_list(self.list)
        self.write_list(["access x", "patch A"])
        with self.assertRaises(ValueError):
            sp.read_list(self.list)

    def test_check_provider(self):
        provider = os.path.join(self.tree.dir.name, "provider.txt")
        self.write_list(["access nei-core", "name B_Func", "patch Target_Update " + self.tree.rel], provider)
        self.assertIsNone(cat.check_provider(self.list, provider))
        self.write_list(["access other", "name B_Func"], provider)
        self.assertIn("lista 'other'", cat.check_provider(self.list, provider))
        self.write_list(["access nei-core", "name Missing"], provider)
        self.assertIn("'Missing'", cat.check_provider(self.list, provider))
        self.write_list(["access nei-core", "patch B_Func " + self.tree.rel], provider)
        self.assertIn("não o marca como patch", cat.check_provider(self.list, provider))

    def test_pins_json_shape(self):
        text = sp.pins_json({"b": "1" * 64, "a": "2" * 64})
        self.assertTrue(text.startswith('[\n  {"name": "a", "source_sha256": "' + "2" * 64 + '"},\n'))
        self.assertTrue(text.endswith("}\n]\n"))


if __name__ == "__main__":
    unittest.main()
