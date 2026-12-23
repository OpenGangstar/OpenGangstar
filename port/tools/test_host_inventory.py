#!/usr/bin/env python3
"""Tests of host_inventory.py's throw analysis (OG-656), over small synthetic sources in a temporary directory.

    python -I port/tools/test_host_inventory.py
"""
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest
import warnings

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
        self.check('/* the original returns at once */', ('documented-noop', None))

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

    def test_script_hook(self):
        host = ('#include "retail_thing.h"\nclass RetailMissionScriptHost final : public ThingHost {\n'
                '    void run(int n) override { need(m().walk, "Thing::run")(n); }\n};\n')
        bind = 'void bind(Hooks &hooks) { hooks.walk = [](int) {}; }\n'
        for city, want in (('int unused() { return 0; }\n', 'unported'), (bind, 'undecided')):
            port = Port(city=None, extra={'retail_mission.cpp': host, 'city_bind.cpp': city})
            self.assertEqual(port.status("cityrender")[1], want)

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
        self.assertEqual(port(' /* done by the caller */ ').status(), ('documented-noop', None))

    def test_counted_call(self):
        def city(body):
            return Port(city=None, extra={'city_thing.cpp': '#include "retail_thing.h"\nclass CityThing final : public ThingHost {\n'
                                          '    void run(int n) override { ' + body + ' }\n'
                                          '    void unbound(const char *what) { ++city.missionUnboundCalls[what]; }\n};\n'})
        self.assertEqual(city('unbound("Thing::run");').status('cityrender'), ('strict', 'unported'))
        self.assertEqual(city('if (!node) return unbound("Thing::run"); total += n;').status('cityrender'), ('partial', 'unported'))
        self.assertEqual(city('++city.missionUnboundCalls["Thing::run"];').status('cityrender'), ('strict', 'unported'))
        self.assertEqual(city('total += n;').status('cityrender'), ('routed', None))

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
        self.assertEqual(self.found(vulkan_cpp='void f() { render->player = std::make_unique<Player>(*render->radio); }\n'),
                         ['Radio::node'])

    def test_bound(self):
        self.assertEqual(self.found(world_host_radio_cpp='void f(Radio &r) { r.attach(nullptr); }\n'), [])
        self.assertEqual(self.found(vulkan_cpp='void f() { player = std::make_unique<Player>(*radio); }\n'), [])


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
    def test_both_shown(self):
        port = Port(city='throw std::logic_error("CityRender: Thing::run is not ported.");')
        p = port.paths()
        self.assertEqual((p['session']['status'], p['cityrender']['status']), ('routed', 'strict'))
        self.assertEqual(H.combined(p), ('partial', 'unported'))

    def test_missing_bodies(self):
        self.assertEqual(Port(city=None).status('cityrender')[0], 'none')
        port = Port(extra={'city_part.cpp': '#include "retail_thing.h"\nclass CityPart final : public PartHost {\n'
                                            '    void part(int n) override { total += n; }\n    int total = 0;\n};\n'})
        self.assertEqual(port.status('session', 'part')[0], 'unbound')
        self.assertEqual(port.status('cityrender', 'part')[0], 'routed')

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
        self.assertRegex(self.errors(row('guard', self.hash, path='cityrender'))[0], 'not a body of the cityrender path')
        port = Port(session=THROWS, evidence=[row('guard', self.hash)] * 2)
        self.assertRegex(port.build()['evidence_errors'][0], 'already has a mark')

    def test_anchor(self):
        deep = Port(session=THROWS).hash('Deep::part')
        r = row('guard', self.hash, anchors=f'world_host_part.h Deep::part={deep}')
        self.assertEqual(self.errors(r), [])
        self.assertRegex(self.errors(r, deep='total -= n;')[0], 'anchor .* changed')

    LISTS = """std::vector<int> route() {
    for (const auto expected : {21u, 70u, 25u, 89u}) {
        auto payload = read(expected);
        if (expected == 25) {
            skip();
            continue;
        }
        if (expected == 21) {
            place();
        } else {
            route.driveCommands.emplace_back(expected, std::move(payload));
        }
    }
    route.driveCommands.emplace_back(66, payload);
}
"""
    PROGRAMS = """void start() {
    script.emplace(CityScriptProgram{{{64, route.wait}, {%s, route.next}}});
    CityScriptProgram program(1);
    for (const auto& [opcode, payload] : route.%s)
        program.front().push_back({opcode, payload});
}
"""

    def opcodes(self, assets=LISTS, second='105', filled='driveCommands'):
        port = Port(extra={'city_assets.cpp': assets, 'vulkan.cpp': self.PROGRAMS % (second, filled)})
        port.build()
        return H.script_opcodes(port.P)

    def test_script_opcodes(self):
        self.assertEqual(self.opcodes(), ([64, 66, 70, 89, 105], []))  # 21 and 25 are handled outside the programs

    def test_script_opcodes_not_read(self):
        self.assertEqual(self.opcodes(second='next')[1], ['vulkan.cpp:2'])
        self.assertEqual(self.opcodes(filled='tail')[1], ['vulkan.cpp:4'])
        whole = 'void start2() { run(loadCityScriptProgram(assets)); }\n'
        self.assertIn('start2 (1)', self.opcodes(assets=self.LISTS + whole)[0])

    def test_opcodes_anchor(self):
        r = row('guard', self.hash, anchors=H.opcodes_anchor(self.opcodes()[0]))

        def errors(**kw):
            extra = {'city_assets.cpp': kw.get('assets', self.LISTS),
                     'vulkan.cpp': self.PROGRAMS % (kw.get('second', '105'), 'driveCommands')}
            return self.errors(r, extra=extra)
        self.assertEqual(errors(), [])
        self.assertEqual(errors(assets=self.LISTS.replace('{21u, 70u,', '{70u, 21u, 70u,')), [])  # the same opcodes
        self.assertRegex(errors(second='114')[0], r'opcodes .* changed; .*\(now 64, 66, 70, 89, 114\)')
        self.assertRegex(errors(assets=self.LISTS.replace('89u', '89u, 5u'))[0], 'opcodes .* changed')
        self.assertRegex(errors(second='next')[0], 'cannot be read: vulkan.cpp:2')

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


if __name__ == '__main__':
    warnings.simplefilter('ignore', ResourceWarning)  # the tool leaves closing its input files to the interpreter
    unittest.main(warnings='ignore')
