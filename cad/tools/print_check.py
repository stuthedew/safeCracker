#!/usr/bin/env python3
"""Printability check for one part on the Bambu Lab X1C.

Reads a mesh (STL, 3MF, OBJ) or a STEP file, puts it in each resting
orientation (or only the one it was exported in), and reports what decides
whether it prints well: fit in the build volume, overhang area that needs
support, flat downward areas (bridges), thin walls, how much of it sits on
the bed, and, when the stretched direction is given, how it meets the layers.
It also draws four views with the problem faces coloured, so the part can be
looked at before slicing.

The limits and where each comes from are in cad/README.md ("What the check
looks for"). The check does not replace slicing: Bambu Studio has the last
word on supports, bridges and time.

Usage:
    python cad/tools/print_check.py part.stl
    python cad/tools/print_check.py part.step --stress 0,0,1 --views out/part.png
    python cad/tools/print_check.py part.3mf --as-exported --json
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from dataclasses import asdict, dataclass, field
from pathlib import Path

import numpy as np
import trimesh

# Bambu Lab X1C: 256 x 256 x 256 mm build volume (X1-Carbon Combo Quick Start
# Guide, "Specification"). Bambu Studio keeps the printable height at 250 mm
# and excludes an 18 x 28 mm area at the front left for the filament cutter
# (Bambu Lab wiki, "Print volume limitations").
BED_X_MM = 256.0
BED_Y_MM = 256.0
HEIGHT_MM = 250.0
CUTTER_CORNER_MM = (18.0, 28.0)

# Overhangs: 45 degrees from vertical prints without support in common
# guidance (Protolabs Network FDM guide; UZH FDM design guideline; Prusa:
# "between 45 and 60 degrees"). Bambu Studio adds support by default where a
# surface is within 30 degrees of horizontal (Bambu Lab wiki, "Support",
# threshold angle), that is more than 60 degrees from vertical.
OVERHANG_WARN_DEG = 45.0
OVERHANG_SUPPORT_DEG = 60.0

# Downward faces within this angle of horizontal are treated as flat roofs:
# a bridge if held at both ends, a support area if not.
FLAT_DOWN_DEG = 5.0
# Protolabs Network: sagging or marks are present "unless the bridge is less
# than 5mm".
BRIDGE_CLEAN_MM = 5.0

# Minimum wall: 1.0 mm (UZH FDM design guideline). Prusa gives about 0.9 mm
# for two perimeters with a 0.4 mm nozzle.
MIN_WALL_MM = 1.0

# Faces closer than this to the lowest point are on the bed.
BED_TOL_MM = 0.05

RNG_SEED = 1


@dataclass
class RoofRegion:
    area_mm2: float
    short_side_mm: float
    long_side_mm: float
    height_mm: float


@dataclass
class PoseReport:
    pose: str
    up_in_part: list[float]
    size_mm: list[float]
    fits: bool
    fit_note: str
    bed_contact_mm2: float
    overhang_45_60_mm2: float
    overhang_over_60_mm2: float
    roofs: list[RoofRegion] = field(default_factory=list)
    stress_to_layers_deg: float | None = None
    support_area_mm2: float = 0.0


@dataclass
class PartReport:
    file: str
    watertight: bool
    volume_mm3: float
    triangles: int
    thin_wall_area_mm2: float
    thinnest_wall_mm: float | None
    sampled_area_mm2: float
    poses: list[PoseReport]


def load_mesh(path: Path) -> trimesh.Trimesh:
    """Load a mesh; STEP files are tessellated with build123d."""
    if path.suffix.lower() in (".step", ".stp"):
        from build123d import import_step  # only needed for STEP

        shape = import_step(str(path))
        verts, faces = shape.tessellate(tolerance=0.01, angular_tolerance=0.1)
        mesh = trimesh.Trimesh(
            vertices=[(v.X, v.Y, v.Z) for v in verts], faces=faces, process=True
        )
    else:
        loaded = trimesh.load(str(path), force="mesh")
        mesh = (
            loaded
            if isinstance(loaded, trimesh.Trimesh)
            else loaded.dump(concatenate=True)
        )
    mesh.merge_vertices()
    return mesh


def fit_in_volume(size: np.ndarray) -> tuple[bool, str]:
    """Check the footprint and height against the X1C volume.

    The footprint may turn by 90 degrees on the bed. The cutter corner only
    matters when the footprint needs the whole bed in both directions.
    """
    x, y, z = (float(s) for s in size)
    if z > HEIGHT_MM:
        return False, f"height {z:.1f} mm is over {HEIGHT_MM:.0f} mm"
    for a, b in ((x, y), (y, x)):
        if a <= BED_X_MM and b <= BED_Y_MM:
            cx, cy = CUTTER_CORNER_MM
            if a > BED_X_MM - cx and b > BED_Y_MM - cy:
                return (
                    True,
                    "fits, but reaches the cutter corner: check the layout in Bambu Studio",
                )
            return True, "fits"
    return (
        False,
        f"footprint {x:.1f} x {y:.1f} mm is over {BED_X_MM:.0f} x {BED_Y_MM:.0f} mm",
    )


def face_angles_from_vertical(mesh: trimesh.Trimesh) -> np.ndarray:
    """Overhang angle of each face, in degrees from vertical.

    0 is a vertical wall, 90 is a flat downward face. Upward-facing faces
    get a negative value and never count as overhangs.
    """
    nz = mesh.face_normals[:, 2]
    return np.degrees(np.arcsin(np.clip(-nz, -1.0, 1.0)))


def on_bed_mask(mesh: trimesh.Trimesh) -> np.ndarray:
    zmin = mesh.bounds[0, 2]
    face_z = mesh.vertices[mesh.faces][:, :, 2]
    return np.all(face_z <= zmin + BED_TOL_MM, axis=1)


def roof_regions(mesh: trimesh.Trimesh, mask: np.ndarray) -> list[RoofRegion]:
    """Group flat downward faces into regions and measure each one."""
    idx = np.nonzero(mask)[0]
    if idx.size == 0:
        return []
    adj = mesh.face_adjacency
    keep = mask[adj[:, 0]] & mask[adj[:, 1]]
    groups = trimesh.graph.connected_components(adj[keep], nodes=idx, min_len=1)
    regions = []
    for g in groups:
        g = np.asarray(g)
        pts = mesh.vertices[mesh.faces[g]].reshape(-1, 3)
        xy = pts[:, :2]
        short, long_ = _min_rect_2d(xy)
        regions.append(
            RoofRegion(
                area_mm2=round(float(mesh.area_faces[g].sum()), 1),
                short_side_mm=round(short, 1),
                long_side_mm=round(long_, 1),
                height_mm=round(float(pts[:, 2].mean() - mesh.bounds[0, 2]), 1),
            )
        )
    regions.sort(key=lambda r: r.area_mm2, reverse=True)
    return regions


def _min_rect_2d(xy: np.ndarray) -> tuple[float, float]:
    """Sides of the smallest-width rectangle around a point set.

    Searches 180 directions in 1 degree steps; returns (short, long).
    """
    if len(xy) < 3:
        return 0.0, 0.0
    best = (math.inf, 0.0)
    for t in np.radians(np.arange(0, 180, 1.0)):
        d = xy @ np.array([math.cos(t), math.sin(t)])
        e = xy @ np.array([-math.sin(t), math.cos(t)])
        w = float(d.max() - d.min())
        if w < best[0]:
            best = (w, float(e.max() - e.min()))
    return best


def wall_thickness(
    mesh: trimesh.Trimesh, samples: int = 4000
) -> tuple[float, float | None, float]:
    """Sample the surface and cast a ray inward from each point.

    Returns the area below MIN_WALL_MM (scaled from the samples), the
    thinnest wall found, and the area the samples stand for.
    """
    if not mesh.is_watertight:
        return 0.0, None, 0.0
    rng = np.random.default_rng(RNG_SEED)
    n = min(samples, max(200, len(mesh.faces)))
    pts, fidx = trimesh.sample.sample_surface(mesh, n, seed=int(rng.integers(1 << 31)))
    normals = mesh.face_normals[fidx]
    origins = pts - normals * 1e-3
    locs, ray_idx, _ = mesh.ray.intersects_location(
        origins, -normals, multiple_hits=False
    )
    thick = np.full(n, np.inf)
    if len(ray_idx):
        thick[ray_idx] = np.linalg.norm(locs - origins[ray_idx], axis=1)
    finite = thick[np.isfinite(thick)]
    per_sample = mesh.area / n
    thin = float(np.sum(thick < MIN_WALL_MM) * per_sample)
    return (
        round(thin, 1),
        (round(float(finite.min()), 2) if finite.size else None),
        round(mesh.area, 1),
    )


def candidate_poses(mesh: trimesh.Trimesh, as_exported: bool, limit: int = 6):
    """Yield (name, transform) for each resting orientation to compare."""
    if as_exported:
        yield "as exported", np.eye(4)
        return
    transforms, probs = trimesh.poses.compute_stable_poses(
        mesh, n_samples=1, threshold=0.0
    )
    seen = []
    for t, p in zip(transforms, probs):
        up = np.linalg.inv(t[:3, :3]) @ np.array([0, 0, 1.0])
        if any(np.dot(up, s) > 0.999 for s in seen):
            continue
        seen.append(up)
        yield f"stable pose {len(seen)} (p={p:.2f})", t
        if len(seen) >= limit:
            break
    # Always include the exported orientation for comparison.
    if not any(np.dot(np.array([0, 0, 1.0]), s) > 0.999 for s in seen):
        yield "as exported", np.eye(4)


def check_pose(
    mesh: trimesh.Trimesh, name: str, transform: np.ndarray, stress: np.ndarray | None
) -> PoseReport:
    m = mesh.copy()
    m.apply_transform(transform)
    m.apply_translation(-m.bounds[0])
    size = m.extents
    fits, note = fit_in_volume(size)
    ang = face_angles_from_vertical(m)
    bed = on_bed_mask(m)
    area = m.area_faces
    over_45_60 = (ang > OVERHANG_WARN_DEG) & (ang <= OVERHANG_SUPPORT_DEG) & ~bed
    over_60 = (ang > OVERHANG_SUPPORT_DEG) & ~bed
    flat = (ang >= 90.0 - FLAT_DOWN_DEG) & ~bed
    up_in_part = np.linalg.inv(transform[:3, :3]) @ np.array([0, 0, 1.0])
    rep = PoseReport(
        pose=name,
        up_in_part=[round(float(v), 3) for v in up_in_part],
        size_mm=[round(float(v), 1) for v in size],
        fits=fits,
        fit_note=note,
        bed_contact_mm2=round(float(area[bed].sum()), 1),
        overhang_45_60_mm2=round(float(area[over_45_60].sum()), 1),
        overhang_over_60_mm2=round(float(area[over_60].sum()), 1),
        roofs=roof_regions(m, flat),
    )
    rep.support_area_mm2 = rep.overhang_over_60_mm2
    if stress is not None:
        # Angle between the stretched direction and the layer plane: 0 means
        # the material is stretched along the layers (strong), 90 means the
        # layers are pulled apart (weak).
        cosang = abs(float(np.dot(stress, up_in_part)))
        rep.stress_to_layers_deg = round(math.degrees(math.asin(min(1.0, cosang))), 1)
    return rep


def draw_views(
    mesh: trimesh.Trimesh, transform: np.ndarray, out: Path, title: str
) -> None:
    """Four views of one pose; red faces need support, orange are 45-60 deg."""
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from mpl_toolkits.mplot3d.art3d import Poly3DCollection

    m = mesh.copy()
    m.apply_transform(transform)
    m.apply_translation(-m.bounds[0])
    ang = face_angles_from_vertical(m)
    bed = on_bed_mask(m)
    colors = np.tile(np.array([0.75, 0.78, 0.82, 1.0]), (len(m.faces), 1))
    colors[(ang > OVERHANG_WARN_DEG) & ~bed] = [1.0, 0.65, 0.0, 1.0]
    colors[(ang > OVERHANG_SUPPORT_DEG) & ~bed] = [0.85, 0.1, 0.1, 1.0]
    colors[bed] = [0.2, 0.45, 0.85, 1.0]
    shade = 0.55 + 0.45 * np.clip(m.face_normals @ np.array([0.3, -0.5, 0.8]), 0, 1)
    colors[:, :3] *= shade[:, None]
    fig = plt.figure(figsize=(10, 10))
    views = [
        (25, -60, "iso front"),
        (25, 120, "iso back"),
        (-30, -60, "from below"),
        (0, -90, "side, build Z up"),
    ]
    span = float(m.extents.max())
    for i, (elev, azim, label) in enumerate(views, 1):
        ax = fig.add_subplot(2, 2, i, projection="3d")
        ax.add_collection3d(
            Poly3DCollection(m.triangles, facecolors=colors, edgecolor="none")
        )
        for setter, hi in zip((ax.set_xlim, ax.set_ylim, ax.set_zlim), m.extents):
            setter(0, span)
        ax.view_init(elev=elev, azim=azim)
        ax.set_title(label)
        ax.set_xlabel("X mm")
        ax.set_ylabel("Y mm")
        ax.set_zlabel("Z (build) mm")
    fig.suptitle(f"{title}\nblue on bed, orange 45-60 deg overhang, red needs support")
    out.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(out, dpi=110)
    plt.close(fig)


def run(
    path: Path, stress: np.ndarray | None, as_exported: bool, views: Path | None
) -> PartReport:
    mesh = load_mesh(path)
    thin_area, thinnest, sampled = wall_thickness(mesh)
    poses = []
    transforms = []
    for name, t in candidate_poses(mesh, as_exported):
        poses.append(check_pose(mesh, name, t, stress))
        transforms.append(t)
    if views is not None and poses:
        # Draw the pose with the least support area that fits.
        order = sorted(
            range(len(poses)),
            key=lambda i: (not poses[i].fits, poses[i].support_area_mm2),
        )
        best = order[0]
        draw_views(mesh, transforms[best], views, f"{path.name}: {poses[best].pose}")
    return PartReport(
        file=str(path),
        watertight=bool(mesh.is_watertight),
        volume_mm3=round(float(mesh.volume), 1) if mesh.is_watertight else 0.0,
        triangles=len(mesh.faces),
        thin_wall_area_mm2=thin_area,
        thinnest_wall_mm=thinnest,
        sampled_area_mm2=sampled,
        poses=poses,
    )


def format_text(rep: PartReport) -> str:
    lines = [f"File: {rep.file}"]
    lines.append(
        f"Closed solid (watertight): {'yes' if rep.watertight else 'NO, the slicer may fail or fill it wrongly'}"
    )
    if rep.watertight:
        lines.append(f"Volume: {rep.volume_mm3:.0f} mm3, {rep.triangles} triangles")
        wall = f"Walls under {MIN_WALL_MM} mm: about {rep.thin_wall_area_mm2:.0f} mm2 of {rep.sampled_area_mm2:.0f} mm2 surface"
        if rep.thinnest_wall_mm is not None:
            wall += f" (thinnest {rep.thinnest_wall_mm} mm)"
        lines.append(wall)
    for p in rep.poses:
        lines.append("")
        lines.append(f"{p.pose}: build up = part direction {p.up_in_part}")
        lines.append(
            f"  size {p.size_mm[0]} x {p.size_mm[1]} x {p.size_mm[2]} mm: {p.fit_note}"
        )
        lines.append(f"  on the bed: {p.bed_contact_mm2:.0f} mm2")
        lines.append(
            f"  overhang 45-60 deg: {p.overhang_45_60_mm2:.0f} mm2; over 60 deg, flat roofs included (Bambu Studio may add support): {p.overhang_over_60_mm2:.0f} mm2"
        )
        for r in p.roofs[:5]:
            if r.short_side_mm <= BRIDGE_CLEAN_MM:
                kind = f"a bridge across the {r.short_side_mm} mm side prints clean if both long edges are held"
            else:
                kind = f"any bridge here spans over {BRIDGE_CLEAN_MM:.0f} mm: expect sag or support marks"
            lines.append(
                f"  flat downward area {r.area_mm2:.0f} mm2, {r.short_side_mm} x {r.long_side_mm} mm, {r.height_mm} mm up: {kind}"
            )
        if p.stress_to_layers_deg is not None:
            lines.append(
                f"  stretched direction meets the layers at {p.stress_to_layers_deg} deg (0 = along the layers, 90 = pulls layers apart)"
            )
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("file", type=Path)
    ap.add_argument(
        "--stress",
        help="direction the material is stretched, in part coordinates, e.g. 0,0,1 "
        "(for a beam in bending, the beam's long axis; for a pulled boss, the pull axis)",
    )
    ap.add_argument(
        "--as-exported", action="store_true", help="check only the exported orientation"
    )
    ap.add_argument(
        "--views", type=Path, help="write a PNG with four views of the best pose"
    )
    ap.add_argument("--json", action="store_true", help="print JSON instead of text")
    args = ap.parse_args(argv)
    stress = None
    if args.stress:
        v = np.array([float(x) for x in args.stress.split(",")])
        stress = v / np.linalg.norm(v)
    rep = run(args.file, stress, args.as_exported, args.views)
    if args.json:
        print(json.dumps(asdict(rep), indent=2))
    else:
        print(format_text(rep))
    return 0 if rep.watertight and any(p.fits for p in rep.poses) else 1


if __name__ == "__main__":
    sys.exit(main())
