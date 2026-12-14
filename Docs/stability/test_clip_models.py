"""Exercise the count audit with invented metadata and coordinate triples only."""
from struct import pack
from unittest import TestCase
import zlib

from ssm_counts import predict, source


def sample(kind, mode, marked):
    header = pack('<4s9h', b'SSMO', kind, int(mode != 'plain'), 4, 1, 1, 2, 1, 1, 1)
    body = pack('<3h26xh2x', 0, 1, 2, 0) + pack('<Ih', 0, 0)
    for last in (0, 1):
        # Only vertices 0 and 1 coincide throughout. Vertex 3 moves in frame two.
        body += pack('<IIhb', 0, 0, 0, 1)
        body += pack('<12f' if kind == 1 else '<12h', 0,0,0, 0,0,0, 1,0,0, 0,last,0)
    body += pack('<IIhhhI', 0, 0, 1, 0, 0, 0)
    body += pack('<IIhhh', 0x400 if marked else 0, 0, 0, 0, 0)
    body += pack('<Bh8sh', 0, 8, b'PreShell', 0)
    if mode == 'plain':
        return header + body
    stored = zlib.compress(body) if mode == 'packed' else body
    return header + pack('<II', len(body), len(stored)) + stored


class ModelCounts(TestCase):
    def test_merge_then_duplicate_only_selected_vertices(self):
        for mode in ('plain', 'packed', 'equal'):
            for kind in (1, 2):
                for marked in (False, True):
                    data = sample(kind, mode, marked)
                    raw, errors, faces, cursor = source(data)
                    self.assertEqual((raw, errors), ((4, 1), 0))
                    self.assertEqual(predict(data, faces, cursor),
                                     ((5, 2) if marked else (3, 1), marked))

    def test_reject_bad_lengths_and_flag_negative_index(self):
        data = sample(1, 'plain', True)
        self.assertEqual(source(data[:22]+b'\xff\xff'+data[24:])[1], 1)
        for broken in (data[:-1], data+b'x'):
            _, _, faces, cursor = source(broken)
            with self.assertRaises(ValueError):
                predict(broken, faces, cursor)
        with self.assertRaises(ValueError):
            source(sample(2, 'packed', True)[:-1])


class OwnerChecks(TestCase):
    def test_order_after_merge_and_shell(self):
        from ssm_counts import prepare
        data = sample(1, 'plain', True)
        # Last vertex becomes a distinct trajectory in frame two.
        data = data[:22] + pack('<3h', 3, 1, 2) + data[28:]
        _, _, faces, cursor = source(data)
        self.assertEqual(prepare(data, faces, cursor),
                         ((6, 2), True, [[(2, 0, 1)], [(3, 5, 4)]]))

    def test_conditional_boundary_and_exact_indices(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        # Five positive visits. Earlier model repeats four times.
        records = {'large': ((90, 153), [a*152, a]), 'small': ((12, 20), [a*20])}
        self.assertEqual(list(owners(records)), [('small', 0, 0, 608, 1 << 360)])
        self.assertTrue(list(owners(records, (360, 361, 362))))
        self.assertFalse(list(owners(records, (361, 360, 362))))
        self.assertFalse(list(owners(records, (359, 360, 361))))
        records['large'] = ((90, 153), [a*153])
        self.assertFalse(list(owners(records)))

    def test_last_24_and_chain_inside_group(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        b = [(2, 3, 4)]
        c = [(4, 5, 0)]
        records = {'one': ((372, 632), [a*607+b+c*20, a*4])}
        self.assertFalse(list(owners(records)))
        records['one'] = ((372, 632), [a*607+b+[(4, 5, 6)]*20, a*4])
        self.assertEqual(list(owners(records)), [('one', 0, 608, 0, 1)])

    def test_omitted_earlier_group_and_suffix_cursor(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        # The sole removable group connects the corners if left in.
        records = {'start': ((340, 608), [a*608]),
                   'owner': ((18, 12), [a*4, a*8]),
                   'last': ((14, 12), [a*12])}
        self.assertEqual(list(owners(records, (340, 341, 342))),
                         [('owner', 1, 0, 608, 1 << 340), ('last', 0, 0, 608, 1 << 340)])

    def test_two_visits_fix_the_root_cursor_and_leave_no_suffix(self):
        from clip_owner import paired_children
        a = [(0, 1, 2)]
        records = {'root': ((360, 610), [a*608, a*2]),
                   'leaf': ((12, 22), [a*2, a*20])}
        expected = [('root', 'leaf', 1, 0, 608, (360, 361, 362))]
        self.assertEqual(list(paired_children(records)), expected)
        self.assertEqual(list(paired_children(records, (360, 361, 362))), expected)
        self.assertFalse(list(paired_children(records, (359, 360, 361))))
        # Moving both omitted faces to the root would require splitting
        # the group of 608, which the emission loop cannot do.
        records['leaf'] = ((12, 22), [a*22])
        self.assertFalse(list(paired_children(records)))
        records['root'] = ((360, 610), [a*606, a*4])
        records['leaf'] = ((12, 22), [[(3, 4, 5)]*2+a*20])
        self.assertEqual(list(paired_children(records)),
                         [('root', 'leaf', 0, 2, 606, (360, 361, 362))])


class OmissionTests(TestCase):
    def test_multiple_paths_share_one_budget(self):
        from clip_owner import prefix_possible
        target = [(0, 1, 2)]
        # Each group can be omitted by itself. Keeping either one forces
        # a crossing before 608. The full omission budget is four faces.
        bridge = [(0, 2, 3)]
        self.assertFalse(prefix_possible([bridge*3, bridge*3, [(4, 5, 6)]], target, 4))
        self.assertTrue(prefix_possible([bridge*2, bridge*2], target, 4))
        # One group can also break two chains with a single omission.
        self.assertTrue(prefix_possible([[(2, 3, 4)], [(3, 0, 5)], [(4, 1, 6)]], target, 1))

    def test_synthetic_owners_exclude_impossible_four_omissions(self):
        from clip_owner import owners, paired_children
        bridge = [(0, 2, 3)]
        groups = [bridge*3, bridge*3, [(4, 5, 6)], [(0, 1, 2)]*20]
        records = {'root': ((365, 605), [[(0, 1, 2)]*605]),
                   'leaf': ((7, 27), groups)}
        self.assertFalse(list(owners(records, (365, 366, 367))))
        self.assertFalse(list(paired_children(records, (365, 366, 367))))

    def test_omissions_against_enumerated_masks_and_x_assignments(self):
        import random
        from itertools import product
        from clip_owner import prefix_possible
        from clip_replay import first_ordinal_read, POINTS
        rng = random.Random(608)
        fixed = tuple(p[0] for p in POINTS)
        choices = [fixed + rest for rest in product((126, 128), repeat=3)]
        def random_group(size):
            return [tuple(rng.choices(range(6), k=3)) for _ in range(size)]
        for _ in range(200):
            groups = [random_group(rng.randrange(4)) for _ in range(rng.randrange(7))]
            current = random_group(rng.randrange(3)) + [(0, 1, 2)]
            possible = set()
            for keep in product((False, True), repeat=len(groups)):
                dropped = sum(len(g) for g, k in zip(groups, keep) if not k)
                if dropped > 4 or dropped in possible:
                    continue
                earlier = [f for g, k in zip(groups, keep) if k for f in g] + current[:-1]
                if any(all(first_ordinal_read(tuple(x[v] for v in f), 127) is None
                           for f in earlier) for x in choices):
                    possible.add(dropped)
            self.assertEqual({k for k in range(5) if prefix_possible(groups, current, k)},
                             possible)


class PreviousFaceTests(TestCase):
    def test_intervening_omissions_and_indirect_high_connection(self):
        from clip_owner import with_previous
        target = [(0, 1, 2)]
        prior = [(3, 4, 5)]
        bridge = [(5, 6, 7), (6, 8, 0)]
        # The previous face is disjoint but has a path to the high X of corner one.
        self.assertFalse(with_previous([bridge], prior+target, 0))
        self.assertTrue(with_previous([bridge], prior+target, 2))
        self.assertFalse(with_previous([[(2, 4, 5)]], target, 0))
        self.assertFalse(with_previous([[(3, 3, 4)]], target, 0))
        # Skipping a whole trailing group changes which face is 607.
        self.assertTrue(with_previous([prior, [], [(2, 4, 5)]], target, 1))
        self.assertTrue(with_previous([[(2, 3, 4)]], prior+target, 0))

    def test_root_leaf_boundary_requires_distinct_final_root_ids(self):
        from clip_owner import paired_children
        a, repeated = [(0, 1, 2)], [(0, 0, 1)]
        records = {'root': ((360, 612), [a*607+repeated, a*4]),
                   'leaf': ((12, 20), [a*20])}
        self.assertTrue(list(paired_children(records)))
        self.assertFalse(list(paired_children(records, prior=True)))
        records['root'] = ((360, 612), [a*608, repeated*4])
        self.assertEqual(list(paired_children(records, prior=True)),
                         [('root', 'leaf', 0, 0, 608, (360, 361, 362))])

    def test_against_exact_previous_ids_and_ordered_gathers(self):
        import random
        from itertools import product
        from clip_owner import with_previous
        from clip_replay import first_ordinal_read, POINTS
        rng = random.Random(607)
        def group(size):
            return [tuple(rng.sample(range(8), 3)) for _ in range(size)]
        for _ in range(300):
            groups = [group(rng.randrange(4)) for _ in range(rng.randrange(6))]
            current = group(rng.randrange(3)) + [(0, 1, 2)]
            possible = set()
            for keep in product((False, True), repeat=len(groups)):
                dropped = sum(len(g) for g, k in zip(groups, keep) if not k)
                if dropped > 4 or dropped in possible:
                    continue
                earlier = [f for g, k in zip(groups, keep) if k for f in g] + current[:-1]
                if not earlier:
                    possible.add(dropped)  # root would supply 607
                    continue
                known = {i: p[0] for i, p in enumerate(POINTS)}
                known.update(zip(earlier[-1], (26, 25, 34)))
                if len(known) != 6:
                    continue
                free = set(range(8)) - known.keys()
                for xs in product((126, 128), repeat=len(free)):
                    values = {**known, **dict(zip(free, xs))}
                    if all(first_ordinal_read(tuple(values[v] for v in f), 127) is None
                           for f in earlier):
                        possible.add(dropped)
                        break
            self.assertEqual({k for k in range(5) if with_previous(groups, current, k)},
                             possible)


class RejectedPreviousTests(TestCase):
    def test_exact_root_omissions_and_child_start(self):
        from clip_owner import paired_children, rejected_previous
        ok, repeated = [(0, 1, 2)], [(0, 0, 1)]
        records = {'root': ((360, 610), [ok*606, repeated*4]),
                   'leaf': ((12, 22), [[(3, 4, 5)]*2 + ok*20])}
        pairs = set(paired_children(records))
        self.assertEqual(len(pairs), 1)
        self.assertEqual(rejected_previous(records, pairs), (pairs, pairs))
        # Moving four omissions before a repeated final corner cannot
        # preserve the published last nonempty polygon in this root.
        records['root'] = ((360, 610), [ok*4, ok*605+repeated])
        self.assertEqual(rejected_previous(records, paired_children(records)), (pairs, set()))
        records['leaf'] = ((12, 22), [ok*2, ok*20])
        records['root'] = ((360, 610), [ok*608, ok*2])
        self.assertTrue(list(paired_children(records)))
        self.assertEqual(rejected_previous(records, paired_children(records)), (set(), set()))

    def test_both_subsets_against_explicit_masks(self):
        from itertools import product
        import random
        from clip_owner import paired_children, rejected_previous
        rng = random.Random(606)
        for _ in range(200):
            root = [[(0, 1, 2)]*599]
            for n in (4, 3, 2, 1, 1):
                root.append([tuple(rng.choices(range(4), k=3)) for _ in range(n)])
            # Extra child faces can all be rejected above 127. Face 608
            # has the only distinct triple in the first three positions.
            cut = rng.randrange(3)
            child = [[(3, 3, 3)]*cut + [(0, 1, 2)]*20, [(4, 4, 4)]*(2-cut)]
            records = {'root': ((360, 610), root), 'leaf': ((12, 22), child)}
            rejected, separate = rejected_previous(records, paired_children(records))
            possibilities = []
            for mask in product((True, False), repeat=len(root)):
                kept = [f for g, use in zip(root, mask) if use for f in g]
                if len(kept) + cut == 608 and cut:
                    possibilities.append(len(set(kept[-1])) == 3)
            self.assertEqual((bool(rejected), bool(separate)),
                             (bool(possibilities), any(possibilities)))


def framed_model(vertices, sizes, masks):
    """Artificial plain SSMO with one distinct trajectory per point."""
    header = pack('<4s9h', b'SSMO', 1, 0, vertices, sum(sizes), 0, len(masks), 0, len(sizes), 0)
    faces = b''.join(pack('<3h26xh2x', 0, 1, 2, g)*size for g, size in enumerate(sizes))
    xyz = b''.join(pack('<3f', i, 0, 0) for i in range(vertices))
    frames = b''.join(pack('<IIh', 0, 0, 0) + bytes(mask) + xyz for mask in masks)
    return header + faces + frames + pack('<IIhhh', 2, 0, 0, 0, 0)*len(sizes)


class FrameVisibilityTests(TestCase):
    def test_frame_bytes_and_generated_groups(self):
        from clip_owner import frame_views
        from ssm_counts import prepare
        for kind in (1, 2):
            data = bytearray(sample(kind, 'plain', True))
            # Both frame visibility bytes zero, original group hidden.
            for offset in (74, 74 + 11 + (48 if kind == 1 else 24)):
                data[offset] = 0
            data = bytes(data)
            _, _, faces, cursor = source(data)
            masks = set()
            size, shell, groups = prepare(data, faces, cursor, hidden_masks=masks)
            self.assertTrue(shell)
            self.assertEqual(masks, {frozenset({0})})
            views = frame_views({'x': (size, groups)}, {'x': masks})
            self.assertEqual(list(views.values()), [(size, [(), groups[1]])])

    def test_disjoint_frames_and_charged_omissions(self):
        from clip_owner import frame_views, owners, paired_children
        a, b = [(0, 1, 2)], [(3, 4, 5)]
        records = {'root': ((360, 610), [a*608, a*2]),
                   'leaf': ((12, 22), [b*2, a*10, a*10])}
        masks = {'root': {frozenset({1})}, 'leaf': {frozenset({1}), frozenset({2})}}
        self.assertTrue(list(owners(records)))
        self.assertFalse(list(owners(frame_views(records, masks))))
        masks['leaf'].add(frozenset({0}))
        views = frame_views(records, masks)
        self.assertEqual(len(views), 2)
        self.assertEqual([r[1:] for r in owners(views)], [(1, 0, 608, 1 << 360)])
        self.assertEqual([r[2:] for r in paired_children(views, prior=True)],
                         [(1, 0, 608, (360, 361, 362))])
        masks['leaf'].add(frozenset())
        self.assertEqual(len(frame_views(records, masks)), 2)

    def test_possible_subsets_match_enumerated_frame_and_group_choices(self):
        from itertools import product
        import random
        from clip_owner import frame_views, omissions
        rng = random.Random(632)
        for _ in range(200):
            groups = [[(0, 1, 2)]*rng.randrange(7) for _ in range(6)]
            masks = {frozenset(g for g in range(6) if rng.randrange(3) == 0)
                     for _ in range(4)}
            n = sum(map(len, groups))
            expected = set()
            for keep in product((False, True), repeat=6):
                if not any(all(not keep[i] for i in hidden) for hidden in masks):
                    continue
                lost = sum(len(g) for g, use in zip(groups, keep) if not use)
                if lost <= 4:
                    expected.add(lost)
            views = frame_views({'m': ((3, n), groups)}, {'m': masks})
            self.assertEqual({d for _, visible in views.values() for d in omissions(n, visible)},
                             expected)

    def test_complete_archive_command(self):
        from pathlib import Path
        import hashlib
        import json
        import subprocess
        import sys
        from tempfile import TemporaryDirectory
        import zipfile
        with TemporaryDirectory() as path:
            lab = Path(path)
            for shared in (False, True):
                masks = [(1, 0), (0, 1)] + ([(2, 255)] if shared else [])
                files = {'root.ssm': framed_model(360, [608, 4], [(1, 0)]),
                         'leaf.ssm': framed_model(12, [10, 10], masks)}
                # Fill out the historical census with oversized artificial
                # entries that cannot fit in the 372 available vertices.
                for kind, n, total in (('animals', 29, 18609), ('other', 82, 28162-18609-632)):
                    for i in range(n):
                        nf = total//n + (i < total % n)
                        files[f'Home/{kind}/{i}.ssm'] = framed_model(373, [nf], [(1,)])
                with zipfile.ZipFile(lab/'original.zip', 'w') as archive:
                    for name, data in files.items():
                        archive.writestr(name, data)
                manifest = {k: hashlib.sha256(v).hexdigest().upper() for k, v in files.items()}
                (lab/'manifest.json').write_text(json.dumps(manifest))
                for extra in ([], ['--indices', '360', '361', '362']):
                    out = subprocess.check_output([sys.executable, '-B',
                         str(Path(__file__).with_name('model_counts.py')), path, *extra], text=True)
                    self.assertIn('113 incomplete predictions 0', out)
                    self.assertIn('match the historical census', out)
                    self.assertIn('Conditional two-visit child candidates 1', out)
                    self.assertEqual('Conditional two-visit child candidates 0' in out, not shared)
                    self.assertEqual(out.count('predicted IDs (360, 361, 362)'), 1 + shared)
                    self.assertEqual(out.count('Boundary ID prediction for 608 (360, 361, 362)'), 1 + shared)
                    self.assertEqual('visit boundary, possible owners 0' in out, not shared)

    def test_partial_archive_never_supports_exclusion(self):
        import hashlib
        import json
        from pathlib import Path
        import subprocess
        import sys
        from tempfile import TemporaryDirectory
        import zipfile
        with TemporaryDirectory() as path:
            lab = Path(path)
            member = framed_model(3, [1], [(1,)])
            with zipfile.ZipFile(lab/'original.zip', 'w') as archive:
                archive.writestr('one.ssm', member)
            sha = hashlib.sha256(member).hexdigest().upper()
            for manifest, reason in (({'one.ssm': sha}, 'coverage incomplete or different'),
                                     ({'two.ssm': sha}, 'archive and manifest differ'),
                                     ({'one.ssm': '00'*32}, 'member mismatch')):
                (lab/'manifest.json').write_text(json.dumps(manifest))
                run = subprocess.run([sys.executable, '-B', str(Path(__file__).with_name(
                    'model_counts.py')), path], capture_output=True, text=True)
                self.assertEqual(run.returncode, 1)
                self.assertIn(reason, run.stdout)
                self.assertIn('No candidate exclusion', run.stdout)


class VisitBoundaryTests(TestCase):
    def test_require_distinct_previous_and_first_emitted_owner_face(self):
        from clip_owner import owners
        a, repeated = [(0, 1, 2)], [(0, 0, 1)]
        records = {'large': ((90, 153), [a*151+repeated, a]), 'small': ((12, 20), [a*20])}
        self.assertTrue(list(owners(records)))
        self.assertFalse(list(owners(records, boundary=True)))
        records['large'] = ((90, 153), [a*152, repeated])
        self.assertEqual(list(owners(records, boundary=True)), [('small', 0, 0, 608, 1 << 360)])
        self.assertFalse(list(owners(records, (360, 362, 361), boundary=True)))
        records = {'only': ((372, 632), [a*608, [(3, 4, 5)]*20, repeated*4])}
        self.assertTrue(list(owners(records)))
        self.assertFalse(list(owners(records, boundary=True)))

    def test_include_empty_visits_hidden_groups_and_suffix(self):
        from clip_owner import owners
        a = [(0, 1, 2)]
        records = {'before': ((350, 610), [a*608, ()]),
                   'points': ((4, 0), []),
                   'at': ((8, 10), [(), a*8]),
                   'after': ((10, 12), [a*12])}
        self.assertIn(('at', 1, 0, 608, 1 << 354),
                      list(owners(records, (354, 355, 356), boundary=True)))
        records['before'] = ((350, 610), [a*607+[(1, 1, 2)], ()])
        self.assertFalse(list(owners(records, (354, 355, 356), boundary=True)))

    def test_prefix_against_explicit_visit_sequences(self):
        from itertools import product
        from random import Random
        from clip_owner import boundary_prefix, reachable
        rng = Random(608)
        for _ in range(50):
            # Each visit emits >= 199 faces. At most three fit. Independently
            # enumerate every ordered sequence, frame and group selection.
            records = {}
            choices = set()
            for name, big in enumerate((199, 200, 202, 203)):
                faces = [[(0, 1, rng.choice((1, 2)))]*n for n in (big, 1, 2)]
                hidden = rng.randrange(3)
                v = rng.randrange(80, 130)
                records[name] = ((v, big+3+hidden), faces)
                for flags in product((False, True), repeat=2):
                    sent = faces[0] + [f for g, use in zip(faces[1:], flags) if use for f in g]
                    choices.add((v, len(sent), big+3+hidden-len(sent), len(set(sent[-1])) == 3))
            expected = [0]*5
            for seq in product(choices, repeat=3):
                if seq[-1][-1] and sum(c[1] for c in seq) == 608:
                    v, d = sum(c[0] for c in seq), sum(c[2] for c in seq)
                    if v <= 372 and d <= 4:
                        expected[d] |= 1 << v
            self.assertEqual(boundary_prefix(records, reachable(records)), expected)
