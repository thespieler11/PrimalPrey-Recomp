from unittest import TestCase, main

from hunt_mesh import Mesh
from hunt_receivers import Controls, build, cell_probe, expired, pairs, reachable, study
from hunt_shadows import LIMIT


def fixture(cells=((0, 1, 2), (0, 2))):
    # Face 0 touches the right probe and misses the left one. Face 1 has a
    # vertex on the left boundary. Face 2 would pass but has bit zero clear.
    vertices = ((.9, 0, .5), (1.25, 0, .45), (1.1, 0, .4),
                (.25, 0, .5), (.20, 0, .3), (.1, 0, .4))
    return Mesh((2, 1), 1., vertices, ((0, 1, 2), (3, 4, 5), (1, 2, 3)), cells,
                face_codes=(1, 7, 2))


class ReceiverTests(TestCase):
    def test_timer_threshold_is_strict_and_kind_specific(self):
        controls = Controls(0, 0, 0, 100)
        self.assertFalse(expired(0, 8, 8, controls))
        self.assertTrue(expired(0, 8, 9, controls))
        for kind in (1, 2):
            self.assertFalse(expired(kind, 8, 108, controls))
            self.assertTrue(expired(kind, 8, 109, controls))

    def test_signed_timer_wrap_and_invalid_inputs(self):
        controls = Controls(0, 0, 0, 100)
        self.assertTrue(expired(0, 0xffffffff, 0, controls))
        self.assertFalse(expired(1, 0xfffffff0, 84, controls))
        self.assertTrue(expired(1, 0xfffffff0, 85, controls))
        self.assertFalse(expired(0, 0, 0x80000000, controls))
        for args in ((3, 0, 1), (False, 0, 1), (0, -1, 1), (1, 0, 2**32)):
            with self.assertRaises(ValueError):
                expired(*args, controls)

    def test_mark_before_plane_rejection_and_explicit_reset(self):
        mesh = fixture()
        a, b = (cell_probe(mesh, i, 1.) for i in range(2))
        first = build(mesh, *a, prior=frozenset(), bypass=False)
        self.assertEqual(first.newly_marked, {0, 1})
        self.assertEqual(first.outside, {0})
        self.assertEqual(first.accepted, (1,))
        self.assertEqual(build(mesh, *b, prior=first.newly_marked, bypass=False).accepted, ())
        self.assertEqual(build(mesh, *b, prior=frozenset(), bypass=False).accepted, (0,))
        self.assertEqual(study(mesh), (2, 1, 1, 1, (1, 1, 1), (0, 1)))

    def test_bypass_ignores_only_planes(self):
        mesh = fixture()
        a = cell_probe(mesh, 0, 1.)
        result = build(mesh, *a, prior=frozenset({1}), bypass=True)
        self.assertEqual(result.newly_marked, {0})
        self.assertEqual(result.accepted, (0,))
        self.assertFalse(result.outside)

    def test_x_outer_z_inner_and_duplicate_suppression(self):
        mesh = Mesh((2, 2), 1., fixture().vertices, ((0, 1, 2),)*4,
                    ((0,), (1,), (0, 2), (3, 1)), face_codes=(1,)*4)
        _, planes = cell_probe(mesh, 0, 1.)
        result = build(mesh, (0, 0, 1, 1), planes, prior=frozenset(), bypass=True)
        self.assertEqual(result.accepted, (0, 2, 1, 3))

    def test_marking_continues_after_triangle_limit(self):
        n = LIMIT+2
        mesh = Mesh((1, 1), 1., fixture().vertices, ((3, 4, 5),)*n,
                    (tuple(range(n)),), face_codes=(1,)*n)
        a = cell_probe(mesh, 0, 1.)
        result = build(mesh, *a, prior=frozenset(), bypass=False)
        self.assertEqual(result.accepted, tuple(range(LIMIT)))
        self.assertEqual(result.over_limit, (LIMIT, LIMIT+1))
        self.assertEqual(len(result.newly_marked), n)
        carried = build(mesh, *a, prior=result.newly_marked, bypass=False)
        self.assertFalse(carried.accepted)

    def test_reject_ambiguous_state(self):
        mesh = fixture()
        box, planes = cell_probe(mesh, 0, 1.)
        empty = frozenset()
        for bounds, clip, old, bypass in (
                ((0, 0, 2, 0), planes, empty, False), (box, planes[:-1], empty, False),
                (box, ((0, 0, 0, 1),)+planes[1:], empty, False),
                (box, ((1, 0, 0, float("nan")),)+planes[1:], empty, False),
                (box, planes, None, False), (box, planes, frozenset({3}), True),
                (box, planes, empty, 0)):
            with self.assertRaises(ValueError):
                build(mesh, bounds, clip, prior=old, bypass=bypass)

    def test_directed_edge_coverage(self):
        self.assertEqual(list(pairs(1, 1)), [])
        self.assertEqual(set(pairs(2, 2)), {(0, 1), (1, 0), (0, 2), (2, 0),
                                            (1, 3), (3, 1), (2, 3), (3, 2)})

    def test_local_branch_cut_and_cycle(self):
        graph = {1: (2, 3), 2: (3,), 3: (2, 4), 4: ()}
        self.assertEqual(reachable(graph, 1), {1, 2, 3, 4})
        self.assertIn(4, reachable(graph, 1, 2))
        self.assertNotIn(4, reachable(graph, 1, 3))
        with self.assertRaises(ValueError):
            reachable({1: (2,)}, 1)


if __name__ == "__main__":
    main()
