#!/usr/bin/env python3
"""Unit tests of tests/state_access_check.py: each rule on a module of a few lines — and the tree itself.

    python3 tests/test_state_access_check.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import state_access_check as sc

E = sc.ENGINE
R = sc.SDL + 'draw.cpp'      # a file that is not moved: it holds the DS as a pointer


class Small(unittest.TestCase):
    """The checker over one moved module, `cam`, with a caller outside the moved files."""

    def setUp(self):
        self.src = {
            E + 'cam.h': ('void v2_cam_follow(GameState& g);\n'
                          'void v2_cam_init(GameState& g, uint16_t di);\n'
                          '\n'
                          'inline void v2_cam_follow(uint8_t* s) { GameState g{s}; v2_cam_follow(g); }\n'),
            E + 'cam.cpp': ('void v2_cam_follow(GameState& g) {\n'
                            '    g.scroll_x((uint16_t)(g.word((uint16_t)(g.active() + 0x10)) + 1));\n'
                            '    v2_probe_cam(g.ds, 3);          // a probe takes the image\n'
                            '}\n'
                            'void v2_cam_init(GameState& g, uint16_t di) { ObjMem{g, di}.w16(OBJ_X, 0); }\n'),
            R: 'void v2_draw_cam(uint8_t* ds) { v2_cam_follow(ds); }\n',
        }

    def run_check(self, exceptions=(), pointer_takers=()):
        return sc.check(self.src, moved=['engine/cam'], exceptions=list(exceptions), pointer_takers=list(pointer_takers))

    def test_a_moved_module_passes(self):
        errors, files, overloads = self.run_check()
        self.assertEqual(errors, [])
        self.assertEqual((files, overloads), (2, 1))

    def test_a_function_that_takes_the_ds_as_a_pointer(self):
        self.src[E + 'cam.cpp'] += 'static void v2_cam_step(uint8_t* s, int n) { (void)s; (void)n; }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('cam.cpp:6: v2_cam_step takes the DS as a pointer' in e for e in errors), errors)

    def test_a_const_pointer_and_a_commented_name_are_pointers_too(self):
        self.src[E + 'cam.cpp'] += ('bool v2_cam_seen(const uint8_t* shadow) { return shadow != nullptr; }\n'
                                    'static void v2_cam_noop(uint8_t* /*s*/) {}\n')
        errors, _, _ = self.run_check()
        self.assertTrue(any('v2_cam_seen takes the DS as a pointer' in e for e in errors), errors)
        self.assertTrue(any('v2_cam_noop takes the DS as a pointer' in e for e in errors), errors)

    def test_a_listed_function_may_take_the_pointer(self):
        self.src[E + 'cam.cpp'] += 'static uint16_t cam_ds_u16(const uint8_t* s, uint16_t off) { return ld16u(s + off); }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('cam_ds_u16 takes the DS as a pointer' in e for e in errors), errors)
        errors, _, _ = self.run_check(pointer_takers=[(E + 'cam.cpp', 'cam_ds_u16', "the hook's helper")])
        self.assertEqual(errors, [])
        errors, _, _ = self.run_check(pointer_takers=[(E + 'cam.h', 'cam_ds_u16', 'another file')])
        self.assertTrue(any('cam_ds_u16 takes the DS as a pointer' in e for e in errors), errors)

    def test_a_prototype_in_the_header_counts(self):
        self.src[E + 'cam.h'] += 'void v2_cam_old(uint8_t* ds);\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('cam.h:5: v2_cam_old takes the DS as a pointer' in e for e in errors), errors)

    def test_another_pointer_is_no_ds(self):
        self.src[E + 'cam.cpp'] += 'static void v2_cam_copy(uint8_t* dest, const uint8_t* img) { dest[0] = img[0]; }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_a_view_built_by_hand(self):
        for view in ('v2gs(g.ds)', 'v2gs(v2_vm_shadow_ds)', 'v2gs(g_game.ds)'):
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(GameState& g) { %s.level(1); (void)g; }\n' % view
            errors, _, _ = self.run_check()
            self.assertTrue(any("a view of the game's DS built by hand: " + view in e for e in errors), (view, errors))

    def test_a_view_of_another_image_is_not_the_games(self):
        self.src[E + 'cam.cpp'] += 'void v2_cam_real(GameState& g) { v2gs(rds).level(g.level()); }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_the_image_addressed(self):
        cases = {
            'uint16_t a = ld16u(g.ds + 4);': 'a word helper on the image',
            'st16(v2_vm_shadow_ds + 0x25AD, 1);': 'a word helper on the image',
            'uint16_t a = ld16u_wrap(g.ds, 0x10);': 'a word helper on the image',
            'uint8_t b = g.ds[3];': 'an index into the image',
            'v2_vm_shadow_ds[3] = 0;': 'an index into the image',
            'memset(g.ds + 0x44D, 0, 16);': 'a bulk store into the image',
            'memcpy(g_game.ds, src, 8);': 'a bulk store into the image',
            'uint8_t* p = g.ds + 0x7F02;': 'pointer arithmetic on the image',
        }
        for stmt, what in cases.items():
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(GameState& g) { %s }\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any(what in e for e in errors), (stmt, errors))

    def test_handing_the_image_on_is_not_addressing_it(self):
        self.src[E + 'cam.cpp'] += ('void v2_cam_x(GameState& g) { v2_vm_pass(g.ds); v2_probe(g.ds, 1); v2_hash(v2_vm_shadow_ds); '
                                    'v2_dump_from = v2_vm_shadow_ds; }\n')
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_comments_and_strings_are_not_code(self):
        self.src[E + 'cam.cpp'] += ('// the old form was ld16u(s + 4), v2gs(s).level() and uint8_t* s\n'
                                    'void v2_cam_x(GameState& g) { v2_log("ld16u(g.ds + 4) g.ds[3] v2gs(g.ds)"); (void)g; }\n'
                                    '/* memcpy(g.ds + 2, x, 2);\n   void f(uint8_t* s); */\n')
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_a_listed_exception_may_address_the_image(self):
        line = 'return v2_read(g, id, g.ds + off, 0x10000u - off);'
        self.src[E + 'cam.cpp'] += 'uint32_t v2_cam_read(GameState& g, uint16_t id, uint16_t off) { %s }\n' % line
        errors, _, _ = self.run_check()
        self.assertTrue(any('pointer arithmetic on the image' in e for e in errors), errors)
        errors, _, _ = self.run_check(exceptions=[(E + 'cam.cpp', line, 'the reader')])
        self.assertEqual(errors, [])

    def test_an_exception_is_one_line_of_one_file(self):
        line = 'return v2_read(g, id, g.ds + off, 0x10000u - off);'
        self.src[E + 'cam.cpp'] += 'uint32_t v2_cam_read(GameState& g, uint16_t id, uint16_t off) { %s }\n' % line
        errors, _, _ = self.run_check(exceptions=[(E + 'cam.h', line, 'another file')])
        self.assertTrue(any('pointer arithmetic on the image' in e for e in errors), errors)

    def test_a_file_that_is_not_moved_is_not_read(self):
        self.src[R] += 'void v2_draw_x(uint8_t* s) { st16(s + 2, ld16u(v2_vm_shadow_ds + 4)); v2gs(s).level(1); }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_an_overload_nobody_needs(self):
        self.src[R] = 'void v2_draw_cam(uint8_t* ds) { GameState g{ds}; v2_cam_follow(g); }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('cam.h:4: the pointer overload of v2_cam_follow has no caller that passes a pointer' in e
                            for e in errors), errors)

    def test_a_function_pointer_needs_the_overload(self):
        self.src[R] = 'void v2_draw_scan(uint8_t* ds) { v2_scan_as(ds, v2_cam_follow); }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_a_mention_in_a_comment_or_a_string_is_no_caller(self):
        self.src[R] = ('// v2_cam_follow(ds) used to be called here\n'
                       'void v2_draw_cam(uint8_t* ds) { v2_log("v2_cam_follow(s)"); (void)ds; }\n')
        errors, _, _ = self.run_check()
        self.assertTrue(any('the pointer overload of v2_cam_follow has no caller' in e for e in errors), errors)

    def test_a_wrapper_that_builds_the_state_is_no_pointer_caller(self):
        self.src[R] = ''
        self.src[E + 'fntest/cam.inc'] = 'void v2_fntest_call_cam(uint8_t* test_shadow) { GameState w{test_shadow}; v2_cam_follow(w); }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('the pointer overload of v2_cam_follow has no caller' in e for e in errors), errors)
        self.src[E + 'fntest/cam.inc'] = 'void v2_fntest_call_cam(uint8_t* test_shadow) { v2_cam_follow(test_shadow); }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])

    def test_a_vms_state_is_a_state(self):
        self.src[R] = 'void v2_vm_op_10(V2VM& vm) { v2_cam_follow(vm.g); }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any('the pointer overload of v2_cam_follow has no caller' in e for e in errors), errors)

    def test_a_local_pointer_to_the_image(self):
        for stmt in ('uint8_t* p = g.ds;', 'const uint8_t* img = g_game.ds;', 'uint8_t* s_ = v2_vm_shadow_ds;',
                     'uint8_t* const q = vm.g.ds;'):
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(GameState& g, V2VM& vm) { %s (void)g; (void)vm; }\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any('a local pointer to the image' in e for e in errors), (stmt, errors))

    def test_a_view_of_a_vms_image(self):
        self.src[E + 'cam.cpp'] += 'void v2_cam_x(V2VM& vm) { vm.pc = v2gs(vm.g.ds).level(); }\n'
        errors, _, _ = self.run_check()
        self.assertTrue(any("a view of the game's DS built by hand" in e for e in errors), errors)

    def test_a_vms_image_is_not_addressed(self):
        cases = {
            'vm.pc = ld16u(vm.g.ds + 4);': 'a word helper on the image',
            'vm.pc = vm.g.ds[3];': 'an index into the image',
            'memset(vm.g.ds, 0, 2);': 'a bulk store into the image',
        }
        for stmt, what in cases.items():
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(V2VM& vm) { %s }\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any(what in e for e in errors), (stmt, errors))

    def test_the_executors_name_no_image(self):
        gen = sc.SDL + 'gen/chunk_01c1.gen.inc'
        self.src[gen] = '        vm.acc = vm.g.active_viking();\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])
        for stmt in ('v2gs(vm.shadow).level()', 'vm.shadow[3]', 'ld16u(vm.ds + 4)'):
            self.src[gen] = '        vm.acc = vm.g.level();\n        vm.acc = %s;\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any('chunk_01c1.gen.inc:2: a generated executor names the image' in e for e in errors),
                            (stmt, errors))

    def test_the_renderers_states_are_states(self):
        for call in ('v2_cam_follow(cur.state);', 'v2_cam_follow(prev->state);', 'v2_cam_follow(work);',
                     'v2_cam_follow(v2_render_state());'):
            self.setUp()
            self.src[R] = 'void v2_draw_cam(const Snap& cur, const Snap* prev, GameState& work) { %s }\n' % call
            errors, _, _ = self.run_check()
            self.assertTrue(any('the pointer overload of v2_cam_follow has no caller' in e for e in errors), (call, errors))

    def test_a_snapshots_image_is_not_addressed(self):
        cases = {
            'int x = ld16s(cur.state.ds + 0x44);': 'a word helper on the image',
            'int x = prev->state.ds[3];': 'an index into the image',
            'st16(work.ds + 0x44, 1);': 'a word helper on the image',
        }
        for stmt, what in cases.items():
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(const Snap& cur, const Snap* prev, GameState& work) { %s }\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any(what in e for e in errors), (stmt, errors))

    def test_the_image_is_not_copied_or_written_out_whole(self):
        cases = {
            'memcpy(snap.ds, g.ds, 0x10000);': 'the image copied whole',
            'memmove(buf, v2_vm_shadow_ds, 0x10000);': 'the image copied whole',
            'fwrite(g_game.ds, 1, 0x10000, f);': 'the image written out',
        }
        for stmt, what in cases.items():
            self.setUp()
            self.src[E + 'cam.cpp'] += 'void v2_cam_x(GameState& g) { %s }\n' % stmt
            errors, _, _ = self.run_check()
            self.assertTrue(any(what in e for e in errors), (stmt, errors))
            errors, _, _ = self.run_check(exceptions=[(E + 'cam.cpp', stmt, 'the snapshot')])
            self.assertEqual(errors, [])
        self.setUp()                                   # a copy INTO a buffer of the file's own from somewhere else is no such thing
        self.src[E + 'cam.cpp'] += 'void v2_cam_x(GameState& g) { memcpy(snap.fs, v2_fs, 16); work.store(0, cur.ds, 0x10000); (void)g; }\n'
        errors, _, _ = self.run_check()
        self.assertEqual(errors, [])


class Tree(unittest.TestCase):
    def test_the_tree_has_no_violations(self):
        self.assertEqual(sc.main(), 0)

    def test_every_exception_is_a_line_of_its_file(self):
        tree = sc.read_tree()
        for path, piece, _ in sc.EXCEPTIONS:
            self.assertIn(path, tree)
            self.assertEqual(sum(piece in line for line in tree[path].split('\n')), 1, (path, piece))

    def test_every_listed_pointer_taker_is_a_function_of_its_file(self):
        tree = sc.read_tree()
        for path, name, _ in sc.POINTER_TAKERS:
            self.assertIn(path, tree)
            self.assertTrue(any(m.group(1) == name for m in sc.PARAM.finditer(sc.code_of(tree[path]))), (path, name))


if __name__ == '__main__':
    unittest.main()
