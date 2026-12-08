"""Tests of cad/tools/print_check.py on shapes with known answers."""

import sys
from pathlib import Path

import numpy as np
import pytest
import trimesh

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import print_check as pc


def box(x, y, z, at=(0, 0, 0)):
    """Box with its lowest corner at `at`."""
    m = trimesh.creation.box(extents=(x, y, z))
    m.apply_translation(np.array(at) + np.array([x, y, z]) / 2)
    return m


def save(tmp_path, mesh, name="part.stl"):
    p = tmp_path / name
    mesh.export(p)
    return p


@pytest.mark.parametrize(
    "size,fits",
    [
        ((100, 100, 100), True),
        ((256, 256, 250), True),
        ((300, 20, 10), False),
        ((20, 300, 10), False),
        ((100, 100, 251), False),
    ],
)
def test_fit_in_volume(size, fits):
    assert pc.fit_in_volume(np.array(size, float))[0] is fits


def test_cutter_corner_note():
    ok, note = pc.fit_in_volume(np.array([250.0, 250.0, 10.0]))
    assert ok and "cutter corner" in note


def test_cube_has_no_overhang(tmp_path):
    rep = pc.run(save(tmp_path, box(20, 20, 20)), None, True, None)
    p = rep.poses[0]
    assert rep.watertight
    assert p.fits
    assert p.overhang_45_60_mm2 == 0 and p.overhang_over_60_mm2 == 0
    assert p.bed_contact_mm2 == pytest.approx(400, abs=1)
    assert p.roofs == []


def test_tee_upright_needs_support_but_flat_does_not(tmp_path):
    # 10 x 10 stem, 20 high, carrying a 40 x 10 x 4 bar: 300 mm2 of roof
    # sticks out past the stem. The two boxes are joined without a boolean,
    # so the 100 mm2 where the bar sits on the stem counts too.
    tee = trimesh.util.concatenate(
        [box(10, 10, 20, (15, 0, 0)), box(40, 10, 4, (0, 0, 20))]
    )
    path = save(tmp_path, tee)
    upright = pc.run(path, None, True, None).poses[0]
    assert upright.overhang_over_60_mm2 == pytest.approx(400, abs=1)
    big_roofs = [r for r in upright.roofs if r.short_side_mm > pc.BRIDGE_CLEAN_MM]
    assert big_roofs, "the bar's underside spans more than 5 mm"
    # Lying on its side, the tee needs no support.
    side = np.eye(4)
    side[:3, :3] = trimesh.transformations.rotation_matrix(np.pi / 2, [1, 0, 0])[:3, :3]
    lying = pc.check_pose(pc.load_mesh(path), "side", side, None)
    assert lying.overhang_over_60_mm2 == 0


def test_45_degree_chamfer_is_not_support(tmp_path):
    # A wedge whose underside leans out at 40 degrees from vertical.
    h, run = 20.0, 20.0 * np.tan(np.radians(40))
    verts = np.array(
        [
            [0, 0, 0],
            [10, 0, 0],
            [0, 10, 0],
            [10, 10, 0],
            [0, 0, h],
            [10 + run, 0, h],
            [0, 10, h],
            [10 + run, 10, h],
        ]
    )
    wedge = trimesh.convex.convex_hull(verts)
    rep = pc.run(save(tmp_path, wedge), None, True, None).poses[0]
    assert rep.overhang_over_60_mm2 == 0
    assert rep.overhang_45_60_mm2 == 0


def test_thin_plate_is_flagged(tmp_path):
    rep = pc.run(save(tmp_path, box(30, 20, 0.6)), None, True, None)
    assert rep.thinnest_wall_mm == pytest.approx(0.6, abs=0.01)
    assert rep.thin_wall_area_mm2 > 0.8 * 2 * 600


def test_thick_block_is_not_flagged(tmp_path):
    rep = pc.run(save(tmp_path, box(30, 20, 5)), None, True, None)
    assert rep.thin_wall_area_mm2 == 0


def test_stress_angle(tmp_path):
    path = save(tmp_path, box(40, 10, 10))
    along = pc.run(path, np.array([1.0, 0, 0]), True, None).poses[0]
    across = pc.run(path, np.array([0, 0, 1.0]), True, None).poses[0]
    assert along.stress_to_layers_deg == pytest.approx(0)
    assert across.stress_to_layers_deg == pytest.approx(90)


def test_stable_poses_include_flat_tee(tmp_path):
    tee = trimesh.util.concatenate(
        [box(10, 10, 20, (15, 0, 0)), box(40, 10, 4, (0, 0, 20))]
    )
    rep = pc.run(save(tmp_path, tee), None, False, None)
    assert any(p.overhang_over_60_mm2 == 0 and p.fits for p in rep.poses)


def test_views_are_drawn(tmp_path):
    out = tmp_path / "views.png"
    pc.run(save(tmp_path, box(20, 20, 20)), None, True, out)
    assert out.stat().st_size > 10_000


def test_too_big_part_fails_exit_code(tmp_path):
    assert pc.main([str(save(tmp_path, box(300, 20, 10))), "--as-exported"]) == 1
    assert pc.main([str(save(tmp_path, box(30, 20, 10))), "--as-exported"]) == 0


def test_step_file(tmp_path):
    build123d = pytest.importorskip("build123d")
    part = build123d.Box(20, 10, 5)
    path = tmp_path / "part.step"
    build123d.export_step(part, str(path))
    rep = pc.run(path, None, True, None)
    assert rep.watertight
    assert rep.volume_mm3 == pytest.approx(1000, rel=1e-3)
