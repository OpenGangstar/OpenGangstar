#!/usr/bin/env python3
"""Tests of host_inventory.py's throw analysis (OG-656), over small synthetic sources in a temporary directory.

    python -I port/tools/test_host_inventory.py
"""
import contextlib
import importlib.util
import io
import os
import re
import subprocess
import sys
import tempfile
import unittest
import warnings
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.environ.get('HOST_INVENTORY_TOOL', os.path.join(HERE, 'host_inventory.py'))  # a mutated copy, for the mutation run
spec = importlib.util.spec_from_file_location('host_inventory_under_test', TOOL)
H = importlib.util.module_from_spec(spec)
spec.loader.exec_module(H)

# One interface, one body per path: `BODY` is the session's, `CITY` CityRender's.
HEADER = '''#pragma once
struct Node { int value; };
class ThingHost {
  public:
    virtual ~ThingHost() = default;
    virtual void run(int n) = 0; // Thing::run 0x300001
};
class PartHost {
  public:
    virtual ~PartHost() = default;
    virtual void part(int n) = 0; // Part::part 0x300101
};
'''
SESSION = '''#include "retail_thing.h"
#include "world_host_part.h"
namespace {
[[noreturn]] void refuse(const char *what) { throw std::logic_error(what); }
[[noreturn]] void unported(const char *what) { throw std::logic_error(what); }
}
class WorldThing final : public ThingHost {
  public:
    explicit WorldThing(Part &p) : part(p) {}
    void run(int n) override { %s }
    Part &part;
    Node *node = nullptr;
    int kind = 0;
};
'''
CITY = '''#include "retail_thing.h"
class CityThing final : public ThingHost {
  public:
    void run(int n) override { %s }
    Node *node = nullptr;
};
'''
PART_H = '''#pragma once
#include "retail_thing.h"
class Deep { public: void part(int n) { %s } };
class Part { public: explicit Part(Deep &d) : deep(d) {} void part(int n) { deep.part(n); } Deep &deep; };
'''


class Port:
    """A synthetic port/ directory."""

    def __init__(self, session='total += n;', city='total += n;', deep='total += n;', evidence=(), extra=None):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = os.path.join(self.tmp.name, 'port')
        os.makedirs(os.path.join(self.dir, 'tests'))
        files = {'retail_thing.h': HEADER, 'world_host_part.h': PART_H % deep, 'world_host_thing.cpp': SESSION % session}
        if city is not None:
            files['city_thing.cpp'] = CITY % city
        files.update(extra or {})
        for name, text in files.items():
            with open(os.path.join(self.dir, name), 'w', encoding='utf-8', newline='\n') as f:
                f.write(text)
        self.functions = os.path.join(self.tmp.name, 'functions.tsv')
        with open(self.functions, 'w', encoding='utf-8') as f:
            f.write('address\n')
        self.evidence = evidence

    def build(self):
        self.P, self.recs = H.build(self.dir, self.functions, None, [
            dict(zip(H.EVIDENCE_COLUMNS, r), row=i, cells=len(r)) for i, r in enumerate(self.evidence, 1)])
        return self.P

    def paths(self, name='run'):
        self.build()
        x = next(r for r in self.recs if r['method'] == name)
        return H.statuses_of(self.P, self.dir, x, 'host', lambda iface, method: [
            f for r in self.recs if (r['interface'], r['method']) == (iface, method) for e in r['production'] for f in e['fns']])

    def status(self, path='session', name='run'):
        p = self.paths(name)[path]
        return p['status'], p['reason']

    def hash(self, qual):
        self.build()
        got = [H.norm_hash(f['code']) for f in self.P['functions'] if f['qual'] == qual]
        assert len(got) == 1, (qual, got)
        return got[0]


def row(mark, digest, path='session', file='world_host_thing.cpp', function='WorldThing::run', evidence='OG-1', anchors='',
        reason='Checked.'):
    return [mark, path, file, function, digest, evidence, anchors, reason]


class Rules(unittest.TestCase):
    def check(self, body, want, **kw):
        self.assertEqual(Port(session=body, **kw).status(), want, body)

    def test_no_throw(self):
        self.check('total += n;', ('routed', None))

    def test_empty_body(self):
        self.check('', ('noop', None))
        # OG-765: a comment, empty or not, does not settle it; a noop row does
        for body in ('/* */', '// ', '/* the original returns at once */', '(void)n; /* the original returns at once */'):
            self.check(body + '\n', ('noop', None))
            digest = Port(session=body + '\n').hash('WorldThing::run')
            port = Port(session=body + '\n', evidence=[row('noop', digest, reason='The original returns at once.')])
            self.assertEqual(port.status(), ('documented-noop', 'noop'))
            self.assertEqual(port.P['evidence_errors'], [])

    def test_empty_body_whose_row_gives_no_reason(self):
        digest = Port(session='/* */').hash('WorldThing::run')
        port = Port(session='/* */', evidence=[row('noop', digest, reason=' ')])
        self.assertEqual(port.status(), ('noop', None))
        self.assertEqual(len(port.P['evidence_errors']), 1)

    def test_null_guard(self):
        self.check('if (!node) throw std::logic_error("Thing::run: the node is NULL."); total += n;', ('guarded', 'guard'))

    def test_range_guard(self):
        self.check('if (n >= 4) throw std::out_of_range("Thing::run: index out of range."); total += n;', ('guarded', 'guard'))

    def test_wrong_type_guard(self):
        self.check('if (kind != 3) throw std::logic_error("Thing::run: not a Vehicle."); total += n;', ('guarded', 'guard'))

    def test_original_fault(self):
        self.check('if (n == 7) throw std::logic_error("Thing::run: original NULL dereference."); total += n;',
                   ('guarded', 'guard'))

    def test_order_fault(self):
        self.check('if (n == 7) throw std::logic_error("Thing::run: a node is created twice."); total += n;',
                   ('guarded', 'guard'))

    def test_unported_text_is_not_a_guard(self):
        self.check('if (!node) throw std::logic_error("Thing::run without a node is not ported."); total += n;',
                   ('partial', 'unported'))
        self.check('if (!node) throw std::logic_error("Thing::run: no native owner."); total += n;', ('partial', 'unported'))

    def test_condition_without_fault_text(self):
        self.check('if (!node) throw std::logic_error("Thing::run."); total += n;', ('partial', 'undecided'))

    def test_fault_text_without_condition_of_that_kind(self):
        self.check('if (n == 7) throw std::logic_error("Thing::run does not run here."); total += n;', ('partial', 'undecided'))

    def test_uncontrolled_throw_is_strict(self):
        self.check('throw std::logic_error("Thing::run: the node is NULL.");', ('strict', 'undecided'))

    def test_unreachable_claim_is_no_evidence(self):
        self.check('if (!node) throw std::logic_error("unreachable: the node is NULL"); total += n;', ('partial', 'undecided'))

    def test_noreturn_helper_counts(self):
        self.check('if (!node) refuse("Thing::run: the node is NULL."); total += n;', ('guarded', 'guard'))
        self.check('if (n) refuse("Thing::run."); total += n;', ('partial', 'undecided'))

    def test_helper_name_says_unported(self):
        self.check('unported("Thing::run");', ('strict', 'unported'))

    def test_rethrow_is_no_throw(self):
        self.check('try { total += n; } catch (...) { total = 0; throw; }', ('routed', None))

    def test_throw_in_comment_or_string(self):
        self.check('/* throw x; */ log("throw"); total += n;', ('routed', None))


    def test_admitted_gap_behind_an_absence_test(self):
        for text in ('the port has no trail mesh', 'only a Character without a car is ported', 'has no CityRender node',
                     'TODO without a node', 'a kind without a node is not handled', 'without a node it draws no trail'):
            self.check(f'if (!node) refuse("Thing::run: {text}."); total += n;', ('partial', 'unported'))

    def test_empty_body_whose_comment_admits_a_gap(self):
        self.check('/* Thing::run is not ported */', ('partial', 'unported'))
        self.check('(void)n; /* unported */', ('partial', 'unported'))

    def test_empty_body_beside_a_working_one(self):
        def port(body):
            return Port(extra={'world_host_thing2.cpp': '#include "retail_thing.h"\nclass WorldThing2 final : public ThingHost {\n'
                                                        '    void run(int n) override {' + body + '}\n};\n'})
        self.assertEqual(port('').status(), ('noop', None))
        self.assertEqual(port(' /* done by the caller */ ').status(), ('noop', None))

    def test_gap_in_a_called_function(self):
        helper = 'total = helper(n); total += 1; } int helper(int n) { %s return n; '
        self.check(helper % 'if (n == 7) throw std::logic_error("Thing::run is not ported.");', ('partial', 'unported'))
        self.check(helper % 'if (n == 7) throw std::logic_error("Thing::run.");', ('routed', None))


class Owners(unittest.TestCase):
    """unbound_owners: a member that only a setter fills, and no session code calls the setter."""
    RADIO = ('#pragma once\nclass Radio {\n  public:\n    void attach(Node *n) { node = n; }\n'
             '    void play() { if (!node) throw std::logic_error("Radio::play: the node is NULL."); total += 1; }\n'
             '    Node *node = nullptr;\n};\n'
             'class Player { public: explicit Player(Radio &r) { r.attach(nullptr); } };\n')

    def found(self, **files):
        port = Port(extra={'retail_radio.h': self.RADIO, **{k.replace('_cpp', '.cpp'): v for k, v in files.items()}})
        return [m for m, _, _ in H.unbound_owners(port.build()['throws'])]

    def test_never_bound(self):
        self.assertEqual(self.found(), ['Radio::node'])
        self.assertEqual(self.found(city_radio_cpp='void f(Radio &r) { r.attach(nullptr); }\n'), ['Radio::node'])

    def test_bound(self):
        self.assertEqual(self.found(world_host_radio_cpp='void f(Radio &r) { r.attach(nullptr); }\n'), [])
        self.assertEqual(self.found(startup_loop_cpp='void f() { player = std::make_unique<Player>(*radio); }\n'), [])


class Hooks(unittest.TestCase):
    """unfilled_hooks: a std::function member of an owner struct that no session code fills (OG-355)."""
    BODY = 'if (!o.shoot) throw std::logic_error("Thing::run: its owner is not bound."); total += n;'
    OWNERS = ('#pragma once\nstruct ThingOwners {\n    std::function<int()> count;\n    Node &node;\n'
              '    const int *table = &defaults();\n    std::function<void(int)> shoot;\n};\n')

    def run_with(self, make, **files):
        extra = {'world_host_owners.h': self.OWNERS, 'world_session.cpp': '#include "world_host_owners.h"\n' + make}
        extra.update({k.replace('_cpp', '.cpp'): v for k, v in files.items()})
        port = Port(session='ThingOwners &o = owners(); ' + self.BODY, extra=extra)
        return [name for name, _, _ in H.unfilled_hooks(port.build()['throws'])], port.status()

    def test_never_filled(self):
        short = 'void f() { make(ThingOwners{[] { return g(1, 2); }, node, &table}); }\n'
        self.assertEqual(self.run_with(short), (['ThingOwners::shoot'], ('partial', 'unported')))
        self.assertEqual(self.run_with(short, city_x_cpp='void f() { o.shoot = [](int) {}; }\n')[0], ['ThingOwners::shoot'])

    def test_filled(self):
        full = 'void f() { make(ThingOwners{[] { return 1; }, node, &table, [](int) {}}); }\n'
        self.assertEqual(self.run_with(full), ([], ('guarded', 'guard')))
        late = 'void f() { ThingOwners t{[] { return 1; }, node}; t.shoot = [](int) {}; make(t); }\n'
        self.assertEqual(self.run_with(late), ([], ('guarded', 'guard')))
        self.assertEqual(self.run_with('')[0], [])  # nothing constructs the struct

    def test_empty_value_is_not_filled(self):
        make = 'void f() { make(ThingOwners{[] { return 1; }, node, &table, %s}); }\n'
        for empty in ('nullptr', '{}', 'std::function<void(int)>{}', 'std::function<void(int)>()'):
            self.assertEqual(self.run_with(make % empty)[0], ['ThingOwners::shoot'], empty)
        for value in ('shootHook', '[](int) {}', 'std::function<void(int)>{shootHook}'):
            self.assertEqual(self.run_with(make % value)[0], [], value)

    def test_assignment_and_later_construction(self):
        make = 'void f() { ThingOwners t; t.count = counter; %s make(t); }\n'
        self.assertEqual(self.run_with(make % '')[0], ['ThingOwners::shoot'])
        self.assertEqual(self.run_with(make % 't.shoot = nullptr;')[0], ['ThingOwners::shoot'])
        self.assertEqual(self.run_with(make % 'if (t.shoot == other) f();')[0], ['ThingOwners::shoot'])
        self.assertEqual(self.run_with(make % 't.shoot = shootHook;')[0], [])

    def test_designated_values(self):
        make = 'void f() { make(ThingOwners{.count = counter, .shoot = %s}); }\n'
        self.assertEqual(self.run_with(make % 'nullptr')[0], ['ThingOwners::shoot'])
        self.assertEqual(self.run_with(make % 'shootHook')[0], [])


class Nothing(unittest.TestCase):
    """OG-765: a body whose work was taken out is `noop`, whatever stands in its place."""
    NOTHING = [
        '', ';', '{}', '{;}', 'return;', 'return;;', '(void)n;;', '(void)(n);', '(void)node; return;', 'void(n);', 'n;', '0;',
        'if (n) {}', 'if (n) return;', 'if (n) { return; }', 'if (false) total += n;', 'if constexpr (false) { total += n; }',
        'do {} while (0);', 'while (false) total += n;', 'for (;false;) total += n;', 'switch (n) { default: break; }',
        'try {} catch (...) {}', 'return; total += n;', '\n#if 0\n total += n;\n#endif\n', 'std::ignore = n;', 'int unused = n;',
        '[[maybe_unused]] const auto &a = n;', 'static int x; (void)x;', 'auto f = [&] { total += n; }; (void)f;', '[] {}();',
        'assert(true);', 'static_assert(true);', 'sizeof(n);', 'using X = int;', 'struct L { int a; };', 'std::cerr << "";',
        '/* not needed */ ; // nothing to do\n', 'UNREFERENCED_PARAMETER(n);',
        'if (!node) throw std::logic_error("Thing::run: the node is NULL.");',
        'return 0;', 'return false;', 'return {};', 'return std::nullopt;']
    WORK = [
        'total += n;', 'total = 0;', 'int a = n; total += a;', 'node->value = n;', 'part.part(n);', 'if (n) part.part(n);',
        '(void)part.part(n);', '++n;', 'auto f = [&] { total += n; }; f();', 'if (false) {} else total += n;',
        'if (n) return; total += n;', 'return n;', 'return node->value;']

    def test_nothing(self):
        for body in self.NOTHING:
            self.assertEqual(Port(session=body).status()[0], 'noop', body)

    def test_work(self):
        for body in self.WORK:
            self.assertEqual(Port(session=body).status()[0], 'routed', body)

    def test_a_call_of_something_empty(self):
        extra = {'retail_x.h': '#pragma once\n#define NOTHING(x)\ninline void nothing(int) {}\n'}
        for body in ('nothing(n);', 'NOTHING(n);'):
            self.assertEqual(Port(session=body, extra=extra).status()[0], 'noop', body)

    def test_a_row_settles_it_and_goes_stale(self):
        digest = Port(session='if (n) {}').hash('WorldThing::run')
        evidence = [row('noop', digest)]
        self.assertEqual(Port(session='if (n) {}', evidence=evidence).status()[0], 'documented-noop')
        self.assertEqual(Port(session='return;;', evidence=evidence).status()[0], 'noop')


DEEP = 'if (n == 7) throw std::logic_error("Deep::part is not ported."); total += n;'


class Forwarding(unittest.TestCase):
    def test_two_hops(self):
        port = Port(session='part.part(n);', deep=DEEP)
        p = port.paths()['session']
        self.assertEqual((p['status'], p['reason']), ('partial', 'unported'))
        self.assertEqual(p['verdicts'][0]['via'], ['Part::part', 'Deep::part'])

    def test_target_that_only_throws(self):
        port = Port(session='part.part(n);', deep='throw std::logic_error("Deep::part is not ported.");')
        self.assertEqual(port.status(), ('strict', 'unported'))

    def test_empty_target(self):
        self.assertEqual(Port(session='part.part(n);', deep='').status()[0], 'noop')

    def test_through_a_host_interface_and_a_template(self):
        facade = ('#pragma once\n#include "retail_thing.h"\ntemplate <class P>\nclass Facade : public ThingHost {\n'
                  '  public:\n    void run(int n) override { target.part(n); }\n    P &target;\n};\n')
        part = ('#include "world_host_facade.h"\nusing Bound = Facade<PartHost>;\nclass WorldPart final : public PartHost {\n'
                '    void part(int n) override { %s }\n};\n' % DEEP)
        port = Port(extra={'world_host_facade.h': facade, 'world_host_facade.cpp': part})
        self.assertEqual(port.status(), ('partial', 'unported'))

    def test_receiver_of_unknown_type(self):
        body = 'mystery().part(n);'
        self.assertEqual(Port(session=body, deep=DEEP).status(), ('partial', 'undecided'))
        self.assertEqual(Port(session=body).status(), ('routed', None))  # no `part` anywhere throws

    def test_forwards_mark(self):
        """A read forward of unknown type: the target that the anchor names counts, and no other of that name."""
        def status(body, deep, target='Deep::part', session_extra=None):
            kw = dict(session=body, deep=deep, extra=session_extra)
            port = Port(**kw)
            r = row('forwards', port.hash('WorldThing::run'), anchors=f"world_host_part.h {target}={port.hash(target)}")
            port = Port(evidence=[r], **kw)
            self.assertEqual(port.build()['evidence_errors'], [])
            return port.status()
        self.assertEqual(status('mystery().part(n);', DEEP), ('partial', 'unported'))
        other = {'world_host_other.h': '#pragma once\nclass Other { public: void part(int n) { %s } };\n' % DEEP}
        self.assertEqual(Port(session='mystery().part(n);', extra=other).status(), ('partial', 'undecided'))
        self.assertEqual(status('mystery().part(n);', 'total += n;', session_extra=other), ('routed', None))
        guarded = 'if (!node) throw std::logic_error("no owner set this up."); mystery().part(n);'
        self.assertEqual(status(guarded, 'total += n;', session_extra=other), ('guarded', 'guard'))

    def test_forwards_mark_errors(self):
        kw = dict(session='mystery().part(n);', deep=DEEP)
        bare = row('forwards', Port(**kw).hash('WorldThing::run'))
        self.assertIn('without an anchor', Port(evidence=[bare], **kw).build()['evidence_errors'][0])
        kw = dict(session='part.part(n);', deep=DEEP)
        port = Port(**kw)
        known = row('forwards', port.hash('WorldThing::run'), anchors=f"world_host_part.h Deep::part={port.hash('Deep::part')}")
        self.assertIn('needs a row', Port(evidence=[known], **kw).build()['evidence_errors'][0])

    def test_guard_mark_does_not_hide_the_callee(self):
        kw = dict(session='part.part(n);', deep=DEEP)
        ev = [row('guard', Port(**kw).hash('WorldThing::run'))]
        self.assertEqual(Port(evidence=ev, **kw).status(), ('partial', 'unported'))


class Paths(unittest.TestCase):
    def test_city_bodies_are_on_no_path(self):
        port = Port(city='throw std::logic_error("Thing::run is not ported.");')
        self.assertEqual(list(port.paths()), ['session'])
        self.assertEqual(port.status(), ('routed', None))
        port = Port(extra={'city_part.cpp': '#include "retail_thing.h"\nclass CityPart final : public PartHost {\n'
                                            '    void part(int n) override { total += n; }\n    int total = 0;\n};\n'})
        self.assertEqual(port.status(name='part')[0], 'unbound')

    def test_an_interface_of_the_application_world_is_a_host(self):
        rows = ('#include "retail_thing.h"\nclass Rows final : public PartHost {\n'
                '    void part(int n) override { total += n; }\n    int total = 0;\n};\n')
        for file, want in (('application_world.cpp', 'host'), ('world_host_rows.cpp', 'host'), ('retail_rows.cpp', 'seam')):
            port = Port(extra={file: rows})
            port.build()
            self.assertEqual(H.role_of(port.recs)['PartHost'], want, file)

    def test_every_throw_is_indexed(self):
        port = Port(session='if (!node) throw std::logic_error("NULL"); total += n;')
        H.verify_throws(port.build())
        port = Port(extra={'retail_x.cpp': 'int stray = throw 1;\n'})
        with self.assertRaises(AssertionError):
            H.verify_throws(port.build())


THROWS = 'if (n == 7) throw std::logic_error("Thing::run."); total += n;'


class Evidence(unittest.TestCase):
    def errors(self, r, **kw):
        port = Port(session=THROWS, evidence=[r], **kw)
        return port.build()['evidence_errors']

    def setUp(self):
        self.hash = Port(session=THROWS).hash('WorldThing::run')

    def test_marks(self):
        for mark, want in (('guard', 'guarded'), ('deviation', 'deviation'), ('unreachable', 'unreachable'),
                           ('not-applicable', 'unreachable'), ('noop', 'documented-noop'), ('gap', 'partial')):
            port = Port(session=THROWS, evidence=[row(mark, self.hash)])
            self.assertEqual(port.status()[0], want, mark)
            self.assertEqual(port.P['evidence_errors'], [])

    def test_gap_mark_wins_over_a_guard_rule(self):
        body = 'if (!node) throw std::logic_error("Thing::run: the node is NULL."); total += n;'
        ev = [row('gap', Port(session=body).hash('WorldThing::run'))]
        self.assertEqual(Port(session=body, evidence=ev).status(), ('partial', 'gap'))

    def test_unreachable_body_beside_a_working_one(self):
        other = 'class WorldThing2 final : public ThingHost { void run(int n) override { total += n; } int total; };\n'
        port = Port(session=THROWS, evidence=[row('unreachable', self.hash)],
                    extra={'world_host_thing2.cpp': '#include "retail_thing.h"\n' + other})
        self.assertEqual(port.status()[0], 'routed')

    def test_comment_and_space_do_not_change_the_hash(self):
        self.assertEqual(self.hash, Port(session='/* new */ ' + THROWS.replace('; ', ';\n        ')).hash('WorldThing::run'))

    def test_changed_body(self):
        port = Port(session=THROWS.replace('7', '8'), evidence=[row('guard', self.hash)])
        self.assertRegex(port.build()['evidence_errors'][0], r'changed \(recorded \w+, now \w+\); read the body, .* or delete')
        self.assertEqual(port.status(), ('partial', 'undecided'))  # the stale mark is not applied

    def test_missing_body(self):
        self.assertRegex(self.errors(row('guard', self.hash, function='WorldThing::gone'))[0], 'does not exist')

    def test_ticket_and_reason_required(self):
        self.assertRegex(self.errors(row('guard', self.hash, evidence='I looked'))[0], 'no ticket')
        self.assertRegex(self.errors(row('guard', self.hash, reason=' '))[0], 'no reason')

    def test_unknown_mark_path_and_shape(self):
        self.assertRegex(self.errors(row('fine', self.hash))[0], 'unknown mark')
        self.assertRegex(self.errors(row('guard', self.hash, path='menu'))[0], 'unknown mark or path')
        self.assertRegex(self.errors(row('guard', self.hash)[:-1])[0], 'cells')

    def test_wrong_path_and_duplicate(self):
        self.assertRegex(self.errors(row('guard', self.hash, path='both'))[0], 'unknown mark or path')
        city = row('guard', Port(session=THROWS).hash('CityThing::run'), file='city_thing.cpp', function='CityThing::run')
        self.assertRegex(self.errors(city)[0], 'not a body of the session path')
        port = Port(session=THROWS, evidence=[row('guard', self.hash)] * 2)
        self.assertRegex(port.build()['evidence_errors'][0], 'already has a mark')

    def test_anchor(self):
        deep = Port(session=THROWS).hash('Deep::part')
        r = row('guard', self.hash, anchors=f'world_host_part.h Deep::part={deep}')
        self.assertEqual(self.errors(r), [])
        self.assertRegex(self.errors(r, deep='total -= n;')[0], 'anchor .* changed')

    def test_command_stops_on_a_stale_row(self):
        port = Port(session=THROWS.replace('7', '8'))
        ev = os.path.join(port.tmp.name, 'evidence.tsv')
        with open(ev, 'w', encoding='utf-8') as f:
            f.write('\t'.join(H.EVIDENCE_COLUMNS) + '\n' + '\t'.join(row('guard', self.hash)) + '\n')
        for flag in ([], ['--check']):
            r = subprocess.run([sys.executable, '-I', TOOL, '--port', port.dir, '--functions', port.functions, '--evidence',
                                ev] + flag, capture_output=True, text=True)
            self.assertEqual(r.returncode, 1, r.stderr)
            self.assertRegex(r.stdout, r'evidence row 2: the marked body .* changed')
            self.assertFalse(os.path.exists(os.path.join(port.dir, 'host_inventory.json')))


LOOSE = '#include "retail_thing.h"\nvoid loose(int n) {\n    %s\n}\n'
BASE = ('class Base {\npublic:\n    virtual ~Base() = default;\n    virtual int size(int n) { throw std::logic_error("Base::size."); }\n'
        '};\nclass First : public Base {\npublic:\n    %s\n};\nclass Second final : public First {\npublic:\n    %s\n};\n')
SIZE = 'int size(int n) override { return n; }'


class Gate(unittest.TestCase):
    """OG-760: the gate counts seam methods, `partial` ones and the session's throws outside host methods."""

    def setUp(self):  # the table names interfaces of the real tree
        patch = mock.patch.object(H, 'SEAM_EXTRA', {'PartSeam'})
        patch.start()
        self.addCleanup(patch.stop)

    def result(self, extra, evidence=()):
        thing = re.sub(r'\[\[noreturn\]\].*\n', '', SESSION) % 'total += n;'  # no throw besides those of `extra`
        port = Port(extra={'world_host_thing.cpp': thing, **extra}, evidence=evidence)
        port.build()
        self.d = H.assemble(port.P, port.recs, port.dir, None)
        self.errors = port.P['evidence_errors']
        return self.d['totals']

    def loose(self, body, evidence=(), file='retail_loose.cpp'):
        t = self.result(extra={file: LOOSE % body}, evidence=evidence)
        return t['gate_throws'], [o['cls'] for o in self.d['session_throws_open']]

    def rest(self, body):
        """The hash of the rest of the loose file with this body."""
        port = Port(extra={'retail_loose.cpp': LOOSE % body})
        port.build()
        return H.rest_hash([(f, s) for f in port.P['throws'].fns if f['file'] == 'retail_loose.cpp'
                            for s in f['sites'] if s['cls'] == 'undecided'])

    def test_seam_method_enters_the_gate(self):
        strict = 'throw std::logic_error("Part::part is not ported.");'
        seam = {'retail_part.h': 'class PartSeam {\npublic:\n    virtual ~PartSeam() = default;\n    virtual void go(int n) = 0;\n};\n',
                'retail_part.cpp': '#include "retail_part.h"\nclass Going final : public PartSeam {\n'
                                   '    void go(int n) override { %s }\n    int total = 0;\n};\n'}
        t = self.result(extra=dict(seam, **{'retail_part.cpp': seam['retail_part.cpp'] % 'total += n;'}))
        self.assertEqual(t['gate_seam_methods'], 0)
        t = self.result(extra=dict(seam, **{'retail_part.cpp': seam['retail_part.cpp'] % strict}))
        self.assertEqual(t['gate_seam_methods'], 1)
        self.assertGreaterEqual(t['gate_methods'], 1)
        t = self.result(extra=dict(seam, **{'retail_part.cpp': seam['retail_part.cpp'] % ('if (n == 7) ' + strict + ' total += n;')}))
        self.assertEqual(t['gate_seam_methods'], 1)  # partial

    def test_loose_throws(self):
        self.assertEqual(self.loose('if (n == 7) throw std::logic_error("loose.");'), (1, ['undecided']))
        self.assertEqual(self.loose('if (n == 7) throw std::logic_error("loose 7 is not ported.");'), (1, ['unported']))
        self.assertEqual(self.loose('if (n == 7) throw std::logic_error("loose.");', file='city_loose.cpp'), (0, []))

    def test_rest_row_settles_the_file(self):
        body = 'if (n == 7) throw std::logic_error("loose.");'
        ev = [row('guard', self.rest(body), file='retail_loose.cpp', function='*')]
        self.assertEqual(self.loose(body, ev), (0, []))
        self.assertEqual((self.errors, self.d['totals']['session_throws'].get('reviewed')), ([], 1))
        self.assertEqual(self.loose('/* moved */\n    ' + body, ev), (0, []))
        self.assertEqual(self.errors, [])

    def test_rest_row_goes_stale(self):
        body = 'if (n == 7) throw std::logic_error("loose.");'
        ev = [row('guard', self.rest(body), file='retail_loose.cpp', function='*')]
        for changed in (body + ' if (n == 9) throw std::logic_error("another.");', body.replace('7', '8'),
                        body.replace('loose.', 'other.')):
            self.assertGreaterEqual(self.loose(changed, ev)[0], 1)
            self.assertRegex(self.errors[0], r'undecided throws of retail_loose\.cpp .* changed .*now [0-9a-f]{12}, \d throws')
        self.loose('(void)n;', ev)
        self.assertRegex(self.errors[0], r'retail_loose\.cpp .* now none\); delete the row')

    def test_rest_row_does_not_settle_an_unported_throw(self):
        body = 'if (n == 7) throw std::logic_error("loose."); if (n == 8) throw std::logic_error("loose 8 is not ported.");'
        ev = [row('guard', self.rest(body), file='retail_loose.cpp', function='*')]
        self.assertEqual(self.loose(body, ev), (1, ['unported']))
        self.assertEqual(self.errors, [])

    def test_malformed_rest_rows(self):
        body = 'if (n == 7) throw std::logic_error("loose.");'
        good = row('guard', self.rest(body), file='retail_loose.cpp', function='*')
        for bad in (dict(mark='unreachable'), dict(anchors='a.cpp f=000000000000')):
            r = [bad.get(c, v) for c, v in zip(H.EVIDENCE_COLUMNS, good)]
            self.assertEqual(self.loose(body, [r])[0], 1)
            self.assertRegex(self.errors[0], 'guard row of the session path without anchors')
        self.assertEqual(self.loose(body, [['cityrender' if c == 'path' else v for c, v in zip(H.EVIDENCE_COLUMNS, good)]])[0], 1)
        self.assertRegex(self.errors[0], 'unknown mark or path')
        self.loose(body, [good, good])
        self.assertRegex(self.errors[0], 'already has a row for the rest of its throws')

    def test_function_row_settles_its_throws(self):
        body = 'if (n == 7) throw std::logic_error("loose 7 is not ported.");'
        digest = Port(extra={'retail_loose.cpp': LOOSE % body}).hash('loose')
        self.assertEqual(self.loose(body, [row('unreachable', digest, file='retail_loose.cpp', function='loose')]), (0, []))
        self.assertEqual(self.loose(body, [row('gap', digest, file='retail_loose.cpp', function='loose')]), (1, ['gap']))

    def test_helper_counts_where_it_is_called(self):
        helper = '[[noreturn]] void stop(const char *what) { throw std::logic_error(what); }\n'
        t = self.result(extra={'retail_loose.cpp': helper + LOOSE % 'if (n == 7) stop("loose.");'})
        self.assertEqual((t['gate_throws'], self.d['session_throws_open'][0]['function']), (1, 'loose'))
        self.assertEqual(t['session_throws'].get('helper'), 1)

    def test_overridden_default(self):
        for first, second, want in ((SIZE, '', 0), ('', SIZE, 1), ('', '', 1)):
            t = self.result(extra={'retail_base.h': BASE % (first, second)})
            self.assertEqual(t['gate_throws'], want, (first, second))
        # A default that nothing overrides because nothing derives from the class stays open.
        t = self.result(extra={'retail_base.h': BASE[:BASE.index('class First')]})
        self.assertEqual(t['gate_throws'], 1)

    def test_command_stops_on_a_stale_rest_row(self):
        port = Port(extra={'retail_loose.cpp': LOOSE % 'if (n == 7) throw std::logic_error("loose.");'})
        ev = os.path.join(port.tmp.name, 'evidence.tsv')
        with open(ev, 'w', encoding='utf-8') as f:
            f.write('\t'.join(H.EVIDENCE_COLUMNS) + '\n' +
                    '\t'.join(row('guard', '0' * 12, file='retail_loose.cpp', function='*')) + '\n')
        argv = [TOOL, '--port', port.dir, '--functions', port.functions, '--evidence', ev]
        out = io.StringIO()
        with mock.patch.object(sys, 'argv', argv), contextlib.redirect_stdout(out), self.assertRaises(SystemExit) as stop:
            H.main()
        self.assertEqual(stop.exception.code, 1)
        self.assertRegex(out.getvalue(), r'undecided throws of retail_loose\.cpp')
        self.assertFalse(os.path.exists(os.path.join(port.dir, 'host_inventory.json')))


if __name__ == '__main__':
    warnings.simplefilter('ignore', ResourceWarning)  # the tool leaves closing its input files to the interpreter
    unittest.main(warnings='ignore')
