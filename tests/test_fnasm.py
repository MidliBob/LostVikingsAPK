#!/usr/bin/env python3
"""Unit tests of tools/dev/fnasm.py: what its comparison takes out of the assembler text — the marks that say where a
definition stands, not what it does — and what it must still report.

    python3 tests/test_fnasm.py

No compiler and no game data are needed: the snapshots are written by the tests themselves.
"""
import contextlib
import gzip
import io
import json
import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'dev'))
import fnasm  # noqa: E402


def snapshot(path, units):
    with gzip.open(path, 'wt', encoding='utf-8') as f:
        json.dump({'opt': '-O0', 'vars': [], 'units': units}, f)


class NamesTest(unittest.TestCase):
    def test_a_static_function_keeps_its_mangling(self):
        self.assertEqual(fnasm.unlocal('callq\t_ZL5scaledi'), 'callq\t_Z5scaledi')

    def test_a_static_variable_is_named_as_an_external_one(self):
        self.assertEqual(fnasm.unlocal('movl\t_ZL9g_counter(%rip), %eax'), 'movl\tg_counter(%rip), %eax')

    def test_the_local_static_of_a_static_function(self):
        # _ZZL3runvE5state: the local `state` of the internal function run()
        self.assertEqual(fnasm.unnested('movl\t_ZZL3runvE5state(%rip), %eax'), 'movl\t_ZZ3runvE5state(%rip), %eax')

    def test_the_guard_variable_and_the_lambda_of_a_static_function(self):
        self.assertEqual(fnasm.unnested('_ZGVZL3runvE5state'), '_ZGVZ3runvE5state')
        self.assertEqual(fnasm.unnested('_ZZL4loadPhENK3$_0clEv'), '_ZZ4loadPhENK3$_0clEv')
        self.assertEqual(fnasm.unnested('_ZNSt18condition_variable4waitIZL4tickvE3$_0EEvRSt11unique_lockISt5mutexET_'),
                         '_ZNSt18condition_variable4waitIZ4tickvE3$_0EEvRSt11unique_lockISt5mutexET_')

    def test_text_outside_a_mangled_name_is_left_alone(self):
        self.assertEqual(fnasm.unnested('<\t.asciz\t"FZL5 is a label">'), '<\t.asciz\t"FZL5 is a label">')


class ZeroDataTest(unittest.TestCase):
    def test_a_common_symbol_and_a_block_of_zeros_are_one_size(self):
        self.assertEqual(fnasm.zero_size('\t.comm 65536,16'), 65536)
        self.assertEqual(fnasm.zero_size('\t.zero\t65536'), 65536)
        self.assertEqual(fnasm.zero_size('\t.long\t0'), 4)
        self.assertEqual(fnasm.zero_size('\t.byte\t0\n\t.zero\t3\n\t.quad\t0'), 12)

    def test_data_that_is_not_zero_has_no_zero_size(self):
        self.assertIsNone(fnasm.zero_size('\t.long\t1'))
        self.assertIsNone(fnasm.zero_size('\t.quad\tv2_handler'))
        self.assertIsNone(fnasm.zero_size('\tmovl\t$0, %eax\n\tretq'))


class PortableTest(unittest.TestCase):
    def test_an_initialiser_is_named_by_what_it_does(self):
        body_a = '\tmovl\t$tick_cv, %edi\n\tcallq\t_ZNSt18condition_variableC1Ev\n\tretq'
        one = fnasm.portable({'__cxx_global_var_init.336': body_a, '_GLOBAL__sub_I_big.cpp': '\tcallq\t__cxx_global_var_init.336\n\tretq'})
        two = fnasm.portable({'__cxx_global_var_init': body_a, '_GLOBAL__sub_I_small.cpp': '\tcallq\t__cxx_global_var_init\n\tretq'})
        name = [n for n in one if n.startswith('__cxx_global_var_init#')]
        self.assertEqual(len(name), 1)
        self.assertIn(name[0], two)
        self.assertEqual(one[name[0]], two[name[0]])
        # the unit's own initialiser keeps the unit's name, and calls the renamed one
        self.assertIn('_GLOBAL__sub_I_big.cpp', one)
        self.assertEqual(one['_GLOBAL__sub_I_big.cpp'], two['_GLOBAL__sub_I_small.cpp'])

    def test_a_zero_variable_reads_the_same_static_or_not(self):
        self.assertEqual(fnasm.portable({'shadow': '\t.comm 65536,16'}), fnasm.portable({'shadow': '\t.zero\t65536'}))

    def test_an_initialised_variable_is_compared_as_it_is(self):
        self.assertNotEqual(fnasm.portable({'limit': '\t.long\t320'}), fnasm.portable({'limit': '\t.long\t384'}))


class SlotsTest(unittest.TestCase):
    A = '\tmovq\t%rax, -32(%rbp)\n\tmovl\t$0, -36(%rbp)\n\tmovq\t-32(%rbp), %rax\n\tmovl\t-36(%rbp), %edi'
    B = '\tmovq\t%rax, -56(%rbp)\n\tmovl\t$0, -60(%rbp)\n\tmovq\t-56(%rbp), %rax\n\tmovl\t-60(%rbp), %edi'

    def test_a_renaming_of_the_slots_gives_one_text(self):
        self.assertNotEqual(self.A, self.B)
        self.assertEqual(fnasm.slots_renamed(self.A), fnasm.slots_renamed(self.B))

    def test_two_slots_folded_into_one_do_not(self):
        folded = self.B.replace('-60(%rbp)', '-56(%rbp)')
        self.assertNotEqual(fnasm.slots_renamed(self.A), fnasm.slots_renamed(folded))

    def test_another_instruction_does_not(self):
        other = self.B.replace('movl\t$0', 'movl\t$1')
        self.assertNotEqual(fnasm.slots_renamed(self.A), fnasm.slots_renamed(other))


class DiffTest(unittest.TestCase):
    def run_diff(self, before, after):
        with tempfile.TemporaryDirectory() as d:
            a, b = os.path.join(d, 'a.json.gz'), os.path.join(d, 'b.json.gz')
            snapshot(a, before); snapshot(b, after)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                rc = fnasm.diff(a, b, None)
        return rc, out.getvalue()

    def test_a_function_moved_into_another_unit_is_the_same_function(self):
        body = '\tmovl\t_ZZL3runvE5state(%rip), %eax\n\tretq'
        rc, out = self.run_diff({'src/big.cpp': {'_Z3runv': body, '_ZZL3runvE5state': '\t.comm 4,4'}},
                                {'src/part.cpp': {'_Z3runv': body.replace('_ZZL3', '_ZZ3'), '_ZZ3runvE5state': '\t.long\t0'}})
        self.assertEqual(rc, 0, out)
        self.assertIn('0 only before, 0 only after, 0 changed', out)

    def test_a_changed_instruction_is_reported(self):
        rc, out = self.run_diff({'src/big.cpp': {'_Z3runv': '\tmovl\t$1, %eax\n\tretq'}},
                                {'src/part.cpp': {'_Z3runv': '\tmovl\t$2, %eax\n\tretq'}})
        self.assertEqual(rc, 1)
        self.assertIn('changed     _Z3runv', out)

    def test_slots_in_another_order_are_a_class_of_their_own(self):
        rc, out = self.run_diff({'src/big.cpp': {'_Z4tickv': SlotsTest.A}}, {'src/part.cpp': {'_Z4tickv': SlotsTest.B}})
        self.assertEqual(rc, 0, out)
        self.assertIn('0 changed; 1 with their frame slots in another order', out)
        self.assertIn('slots       _Z4tickv', out)

    def test_a_function_that_is_gone_is_reported(self):
        rc, out = self.run_diff({'src/big.cpp': {'_Z3runv': '\tretq', '_Z4stopv': '\tretq'}}, {'src/part.cpp': {'_Z3runv': '\tretq'}})
        self.assertEqual(rc, 1)
        self.assertIn('only before _Z4stopv', out)


if __name__ == '__main__':
    unittest.main()
