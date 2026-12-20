#!/usr/bin/env python3
"""Unit tests of tests/opcode_names_check.py: each rule on a table of three opcodes — and the tree itself.

    python3 tests/test_opcode_names_check.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import opcode_names_check as oc


class Small(unittest.TestCase):
    """The checker over opcodes 00..02 only."""

    def setUp(self):
        self.first, self.last = oc.FIRST, oc.LAST
        oc.FIRST, oc.LAST = 0x00, 0x02
        self.ident = {0x00: 'yield', 0x01: 'nop', 0x02: 'nop'}
        self.table = ('v2_vm_optable[i] = v2_vm_op_unimpl;\n'
                      'v2_vm_optable[0x00] = v2_vm_op_00_yield;\n'
                      'v2_vm_optable[0x01] = v2_vm_op_01_nop;   // NOP\n'
                      'v2_vm_optable[0x02] = v2_vm_op_01_nop;\n')
        self.engine = {'src/sdl/engine/vm_ops.cpp': self.table +
                       'void v2_vm_op_00_yield(V2VM& vm) {}\nvoid v2_vm_op_01_nop(V2VM&) {}\n'
                       'static void v2_vm_op_unimpl(V2VM& vm) {}\n'}
        self.gen = {'src/sdl/gen/chunk.gen.inc': 'v2_vm_op_00_yield(vm); v2_vm_op_01_nop(vm);'}

    def tearDown(self):
        oc.FIRST, oc.LAST = self.first, self.last

    def run_check(self):
        return oc.check(self.ident, self.table, self.engine, self.gen)

    def test_a_consistent_table_passes(self):
        errors, n = self.run_check()
        self.assertEqual(errors, [])
        self.assertEqual(n, 2)

    def test_an_opcode_without_a_word(self):
        del self.ident[0x02]
        errors, _ = self.run_check()
        self.assertTrue(any('opcode 02 has no word' in e for e in errors), errors)

    def test_a_word_for_no_opcode(self):
        self.ident[0x7F] = 'ghost'
        errors, _ = self.run_check()
        self.assertTrue(any('7F is not an opcode' in e for e in errors), errors)

    def test_a_word_that_is_no_identifier(self):
        self.ident[0x00] = 'acc = 1'
        errors, _ = self.run_check()
        self.assertTrue(any('not an identifier' in e for e in errors), errors)

    def test_a_word_that_ends_like_an_address(self):
        for word in ('call_coll_155d6', 'music_fade', 'set_2000'):
            self.ident[0x00] = word
            errors, _ = self.run_check()
            self.assertTrue(any('ends like an address' in e for e in errors), (word, errors))
        self.ident[0x00] = 'call_155d6_coll'
        errors, _ = self.run_check()
        self.assertFalse(any('ends like an address' in e for e in errors), errors)

    def test_an_opcode_without_a_handler(self):
        self.table = self.table.replace('v2_vm_optable[0x02] = v2_vm_op_01_nop;\n', '')
        errors, _ = self.run_check()
        self.assertTrue(any('opcode 02 has no handler' in e for e in errors), errors)

    def test_a_handler_named_by_its_number_alone(self):
        self.table = self.table.replace('v2_vm_op_00_yield;', 'v2_vm_op_00;')
        errors, _ = self.run_check()
        self.assertTrue(any('is not v2_vm_op_<XX>_<word>' in e for e in errors), errors)

    def test_a_handler_with_another_word(self):
        self.table = self.table.replace('v2_vm_op_00_yield;', 'v2_vm_op_00_stop;')
        errors, _ = self.run_check()
        self.assertTrue(any('opcode 00 is `yield` in OP_IDENT, its handler is v2_vm_op_00_stop' in e for e in errors), errors)

    def test_a_shared_handler_must_be_the_first_opcode_of_the_same_word(self):
        self.ident[0x02] = 'sfx'
        errors, _ = self.run_check()
        self.assertTrue(any('opcode 02 is served by v2_vm_op_01_nop' in e for e in errors), errors)

    def test_a_handler_the_table_does_not_have(self):
        self.engine['src/sdl/engine/vm_x.cpp'] = 'void v2_vm_op_05_call(V2VM& vm) {}\n'
        errors, _ = self.run_check()
        self.assertTrue(any('v2_vm_op_05_call is defined and v2_vm_optable does not have it' in e for e in errors), errors)

    def test_an_executor_calling_an_unknown_handler(self):
        self.gen['src/sdl/gen/chunk.gen.inc'] += ' v2_vm_op_3A(vm);'
        errors, _ = self.run_check()
        self.assertTrue(any('calls v2_vm_op_3A' in e for e in errors), errors)


class Tree(unittest.TestCase):
    def test_the_tree_has_no_violations(self):
        self.assertEqual(oc.main(), 0)


if __name__ == '__main__':
    unittest.main()
